#include <sstream>
#include <fstream>
#include <string>
#include <utility>
#include <algorithm>
#include <cmath>

#include "raylib.h"
#include "rlgl.h"
#include "glad.h"

#include "Geist/Globals.h"
#include "Geist/ResourceManager.h"
#include "Geist/Config.h"
#include "Geist/Engine.h"
#include "Geist/Logging.h"
#include "U7Globals.h"
#include "WeatherSystem.h"
#include "ShapeData.h"
#include "PathfindingSystem.h"

using namespace std;

namespace
{
	// Flag cloth shapes — instance yaw from weather wind (mast 713 excluded).
	bool IsFlagClothShape(int shape)
	{
		return shape == 222 || shape == 232 || shape == 248;
	}

	// Bed covers (696/1011 frames 3-16) are cut out of a texture whose alpha is
	// only 0 or 255. Drawn with the default shader, the empty texels still write
	// depth and blend, so the cover hides or tints whatever is drawn behind it
	// (the sleeper, the bed). Draw them as alpha cutouts instead.
	bool IsBedCoverMesh(int shape, int frame)
	{
		return (shape == 696 || shape == 1011) && frame >= 3 && frame <= 16;
	}

	// Glass counters: the glass is fully clear texels, so they must be cut out
	// or they would hide what is on display inside.
	bool IsGlassCounterMesh(int shape, int frame)
	{
		return shape == 518 && ((frame >= 0 && frame <= 9) || (frame >= 20 && frame <= 24));
	}

	// Yaw about the mast axis in the cloth glTF (StaticBone / base mesh XZ
	// center ≈ origin) — NOT FlagBone00, which is the cloth–pole seam and
	// made the pivot sit at the fabric join instead of the hinge center.
	constexpr Vector3 kFlagHingeCenterXZ = { 0.0f, 0.0f, 0.0f };
	constexpr float kFlagPostSearchRadius = 3.0f; // tiles — pair cloth to mast 713

	// ModTexture does not unload its CPU image. Drop it before replacing the owner.
	void ReleaseModTextureImage(ModTexture* texture)
	{
		if (texture == nullptr || texture->m_Image.data == nullptr)
		{
			return;
		}
		UnloadImage(texture->m_Image);
		texture->m_Image = { 0 };
		texture->m_OriginalImage = { 0 };
	}

	// World-only caltrops (756/0). Inventory keeps the VGA metal sprite.
	// Opaque texels become one neutral gray; unencoded holes stay clear.
	// Full light is visible if you look for it. Dark cells scale that gray and its alpha down.
	constexpr int kCaltropShape = 756;
	constexpr int kCaltropFrame = 0;
	constexpr int kCaltropGray = 160;
	constexpr int kCaltropAlpha = 112;

	Texture2D CaltropWorldTexture(const Image& src)
	{
		static Texture2D cached = { 0 };
		if (cached.id > 0)
			return cached;
		if (src.data == nullptr || src.width <= 0 || src.height <= 0)
			return cached;

		Image ghost = GenImageColor(src.width, src.height, Color{ 0, 0, 0, 0 });
		Color* pixels = LoadImageColors(src);
		if (pixels != nullptr)
		{
			const int count = src.width * src.height;
			for (int i = 0; i < count; ++i)
			{
				if (pixels[i].a < 128)
					continue;
				ImageDrawPixel(&ghost, i % src.width, i / src.width, WHITE);
			}
			UnloadImageColors(pixels);
		}
		cached = LoadTextureFromImage(ghost);
		SetTextureFilter(cached, TEXTURE_FILTER_POINT);
		UnloadImage(ghost);
		return cached;
	}

	Color CaltropWorldTint(Color light)
	{
		const int luma = (static_cast<int>(light.r) + static_cast<int>(light.g) + static_cast<int>(light.b)) / 3;
		const int gray = (kCaltropGray * luma) / 255;
		int alpha = (static_cast<int>(light.a) * kCaltropAlpha * luma) / (255 * 255);
		if (alpha > 255)
			alpha = 255;
		const unsigned char g = static_cast<unsigned char>(gray);
		return Color{ g, g, g, static_cast<unsigned char>(alpha) };
	}

	// Local hinge after LoadingState Decenter(): DrawModelEx rotates about local
	// origin (= AABB XZ center). Point is in authored space — subtract Decenter.
	Vector3 FlagHingeLocal(RaylibModel* mesh)
	{
		Vector3 hinge = kFlagHingeCenterXZ;
		if (mesh)
		{
			const Vector3 d = mesh->GetDecenterOffset();
			hinge.x -= d.x;
			hinge.z -= d.z;
		}
		return hinge;
	}

	Vector3 FlagHingeScaled(RaylibModel* mesh, Vector3 scale)
	{
		Vector3 hinge = FlagHingeLocal(mesh);
		hinge.x *= scale.x;
		hinge.y *= scale.y;
		hinge.z *= scale.z;
		return hinge;
	}

	// 8 pixels per tile. Top is width x depth, front is width x height, right is height x depth.
	void SetFaceRectToFootprint(Rectangle& rect, int shape, int face)
	{
		if (shape < 0 || shape >= static_cast<int>(g_objectDataTable.size()))
			return;
		const ObjectData& objectData = g_objectDataTable[static_cast<size_t>(shape)];
		const float w = objectData.m_width * 8.0f;
		const float h = objectData.m_height * 8.0f;
		const float d = objectData.m_depth * 8.0f;
		if (face == 0)
			rect = Rectangle{ 0.0f, 0.0f, w, d };
		else if (face == 1)
			rect = Rectangle{ 0.0f, 0.0f, w, h };
		else
			rect = Rectangle{ 0.0f, 0.0f, h, d };
	}

	// Atlas is twice the packed faces so hidden UVs (0.75–1) stay in cleared texels.
	void CuboidAtlasPixelSize(const Rectangle& top, const Rectangle& front, const Rectangle& right, int& outW, int& outH)
	{
		const int topW = std::max(1, static_cast<int>(top.width));
		const int topH = std::max(1, static_cast<int>(top.height));
		const int frontH = std::max(1, static_cast<int>(front.height));
		const int rightW = std::max(1, static_cast<int>(right.width));
		const int rightH = std::max(1, static_cast<int>(right.height));
		const int packedW = topW + 1 + rightW;
		const int packedH = std::max(topH + 1 + frontH, rightH);
		outW = packedW * 2;
		outH = packedH * 2;
	}

	// Nearest flag mast (shape 713) in neighboring chunks; nullptr if none in range.
	U7Object* FindNearestFlagPost(Vector3 flagPos)
	{
		const int cx = static_cast<int>(std::floor(flagPos.x / 16.0f));
		const int cz = static_cast<int>(std::floor(flagPos.z / 16.0f));
		U7Object* best = nullptr;
		float bestDistSq = kFlagPostSearchRadius * kFlagPostSearchRadius;
		for (int dz = -1; dz <= 1; ++dz)
		{
			for (int dx = -1; dx <= 1; ++dx)
			{
				const int x = cx + dx;
				const int z = cz + dz;
				if (x < 0 || x >= 192 || z < 0 || z >= 192)
				{
					continue;
				}
				for (U7Object* obj : g_chunkObjectMap[x][z])
				{
					if (!obj || obj->m_ObjectType != 713 || !obj->m_Visible)
					{
						continue;
					}
					const float ddx = obj->m_Pos.x - flagPos.x;
					const float ddz = obj->m_Pos.z - flagPos.z;
					const float distSq = ddx * ddx + ddz * ddz;
					if (distSq < bestDistSq)
					{
						bestDistSq = distSq;
						best = obj;
					}
				}
			}
		}
		return best;
	}

	// Yaw about world mast axis when a 713 is nearby; else keep hinge at finalPos+bone.
	Vector3 FlagHingeDrawPos(Vector3 objectPos, Vector3 finalPos, float yawDeg,
		RaylibModel* mesh, Vector3 scale)
	{
		const Vector3 hinge = FlagHingeScaled(mesh, scale);
		const Vector3 rotated = Vector3Transform(
			hinge, MatrixRotate(Vector3{ 0, 1, 0 }, yawDeg * DEG2RAD));

		if (U7Object* post = FindNearestFlagPost(objectPos))
		{
			Vector3 pole = post->m_Pos;
			if (post->m_shapeData)
			{
				pole = Vector3Add(pole, post->m_shapeData->m_TweakPos);
			}
			Vector3 drawPos = finalPos;
			drawPos.x = pole.x - rotated.x;
			drawPos.z = pole.z - rotated.z;
			return drawPos;
		}

		// No mast: rotate about hinge center relative to placed finalPos.
		return Vector3Add(finalPos, Vector3Subtract(hinge, rotated));
	}
}

ShapeData::ShapeData()
{
	m_isValid = false;
	m_shape = 150;
	m_frame = 0;
	m_numFrames = 1;

	for (int i = 0; i < 6; ++i)
	{
		m_sideTextures[i] = CuboidTexture::CUBOID_INVALID;
	}

	m_Scaling = Vector3{ 1, 1, 1 };
	m_TweakPos = Vector3{ 0, 0, 0 };
	m_rotation = 0;
	m_customMeshName = "Models/3dmodels/zzwrongcube.obj";
	m_meshOutline = true;
	m_useShapePointer = false;
	m_luaScript = "default";
	m_cuboidTexturePath = "";
	m_texture = nullptr;
	m_cuboidTexture = nullptr;
	m_cuboidSourceTexture = nullptr;
}

void ShapeData::Init(int shape, int frame, bool shouldreset)
{
	m_shape = shape;
	m_frame = frame;

	//  A 1-pixel texture denotes a default texture that was never loaded
	if (m_texture == nullptr || (m_texture.get()->width == 1 && m_texture.get()->height == 1) ||
		m_texture->m_Image.width <= 0 || m_texture->m_Image.height <= 0)
	{
		m_isValid = false;
	}
	else
	{
		LoadCuboidSource();
		RebuildCuboidAtlas();

		m_isValid = (m_cuboidTexture != nullptr);

		ObjectData* objectData = &g_objectDataTable[m_shape];

		for (int i = 0; i < 6; ++i)
		{
			if (m_sideTextures[i] == CuboidTexture::CUBOID_INVALID)
			{
				switch (static_cast<CuboidSides>(i))
				{
				case CuboidSides::CUBOID_TOP:
				case CuboidSides::CUBOID_BOTTOM:
					m_sideTextures[i] = CuboidTexture::CUBOID_DRAW_TOP;
					break;
				case CuboidSides::CUBOID_LEFT:
				case CuboidSides::CUBOID_RIGHT:
					m_sideTextures[i] = CuboidTexture::CUBOID_DRAW_RIGHT;
					break;
				case CuboidSides::CUBOID_BACK:
				case CuboidSides::CUBOID_FRONT:
					m_sideTextures[i] = CuboidTexture::CUBOID_DRAW_FRONT;
					break;
				}
			}
		}

		SetupDrawTypes();
	}

	m_customMesh = g_ResourceManager->GetModel(m_customMeshName);
	if (m_customMesh)
		UseWorldDefaultShader(m_customMesh->GetModel());
	BuildCuboidMesh();
}

void ShapeData::SetDefaultTexture(Image image)
{
	if (m_texture == nullptr)
	{
		m_texture = std::make_unique<ModTexture>(image);
	}
	else
	{
		m_texture->AssignImage(image);
	}
}

void ShapeData::SetIndexTexture(Image indexImage)
{
	if (m_indexTexture.id > 0)
	{
		UnloadTexture(m_indexTexture);
		m_indexTexture = { 0 };
	}
	m_indexTexture = LoadTextureFromImage(indexImage);
	SetTextureFilter(m_indexTexture, TEXTURE_FILTER_POINT);
	m_hasPaletteAnim = (m_indexTexture.id > 0);
	UnloadImage(indexImage);
}

void ShapeData::ResetModelPaletteIndexCache()
{
	m_modelPaletteIndexAttempted = false;
	m_hasModelPaletteAnim = false;
	if (m_modelIndexTexture.id > 0)
	{
		UnloadTexture(m_modelIndexTexture);
		m_modelIndexTexture = { 0 };
	}
}

bool ShapeData::EnsureModelPaletteIndexTexture()
{
	if (!m_modelPaletteCycle)
		return false;

	if (m_modelPaletteIndexAttempted)
		return m_hasModelPaletteAnim;
	m_modelPaletteIndexAttempted = true;

	if (!g_paletteSystemReady || m_customMeshName.empty())
		return false;

	// Companion PNG next to the mesh (water_trough_719x00.obj → .png)
	std::string pngPath = m_customMeshName;
	const size_t dot = pngPath.find_last_of('.');
	if (dot == std::string::npos)
		return false;
	pngPath = pngPath.substr(0, dot) + ".png";
	if (!FileExists(pngPath.c_str()))
		return false;

	Image rgbImage = LoadImage(pngPath.c_str());
	if (rgbImage.data == nullptr || rgbImage.width <= 0 || rgbImage.height <= 0)
		return false;

	ImageFormat(&rgbImage, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
	Image indexImage = GenImageColor(rgbImage.width, rgbImage.height, Color{ 0, 0, 0, 0 });

	const bool shapeIsTranslucent =
		(m_shape >= 0 && m_shape < 1024 && g_objectDataTable[m_shape].m_isTranslucent);

	bool anyGlisten = false;
	auto* src = static_cast<Color*>(rgbImage.data);
	auto* dst = static_cast<Color*>(indexImage.data); // GenImageColor makes RGBA8, all clear
	const int count = rgbImage.width * rgbImage.height;
	// The palette search is slow and these textures repeat a few thousand
	// colors at most, so look each color up once.
	std::unordered_map<unsigned int, int> indexOfColor;
	for (int i = 0; i < count; ++i)
	{
		const Color c = src[i];
		if (c.a < 128)
			continue;
		const unsigned int key = (unsigned(c.r) << 16) | (unsigned(c.g) << 8) | unsigned(c.b);
		auto found = indexOfColor.find(key);
		if (found == indexOfColor.end())
			found = indexOfColor.emplace(key, FindNearestU7PaletteIndex(c.r, c.g, c.b)).first;
		const int idx = found->second;
		dst[i] = Color{ static_cast<unsigned char>(idx), 0, 0, 255 };
		if (IsU7PaletteGlistenIndex(idx, shapeIsTranslucent))
			anyGlisten = true;
	}

	UnloadImage(rgbImage);

	if (!anyGlisten)
	{
		// No cycling water/fire/etc. — keep baked RGB path (wood-only models).
		UnloadImage(indexImage);
		m_hasModelPaletteAnim = false;
		return false;
	}

	if (m_modelIndexTexture.id > 0)
		UnloadTexture(m_modelIndexTexture);
	m_modelIndexTexture = LoadTextureFromImage(indexImage);
	SetTextureFilter(m_modelIndexTexture, TEXTURE_FILTER_POINT);
	SetTextureWrap(m_modelIndexTexture, TEXTURE_WRAP_CLAMP);
	UnloadImage(indexImage);
	m_hasModelPaletteAnim = (m_modelIndexTexture.id > 0);
	return m_hasModelPaletteAnim;
}

void ShapeData::SetPixelOffset(int offsetX, int offsetY)
{
	m_xleft = offsetX;
	m_yabove = offsetY;
	// Bake/strip path historically used origin+1 for placement into a tile cell.
	m_pixelOffsetX = offsetX + 1;
	m_pixelOffsetY = offsetY + 1;
	m_hasHotspot = true;
}

Vector3 ShapeData::GetFlatModelPosition(const Vector3& objectPos) const
{
	// flat.obj: local XY origin is texture bottom-left; texture top is at local z = -1.
	// DrawModelEx(finalPos, scale) covers:
	//   x: [finalPos.x, finalPos.x + m_Dims.x]
	//   z: [finalPos.z - m_Dims.z, finalPos.z]
	// so texture top-left is (finalPos.x, finalPos.z - m_Dims.z).

	// Lift flats above coplanar wall-tops/floors. The old y*1.01 lift was only
	// ~0.04 at roof height and still lost depth tests along alpha-tested edges
	// in locked isometric view (see-through cracks that shift while orbiting).
	// Ground-level flats (surf, delta, paths) sit almost on the terrain. The
	// flats pass draws with polygon offset and no depth write, so a hair of lift
	// is enough, and the old 0.14 lift showed as parallax against the ground
	// tiles when the camera turned.
	float y = objectPos.y;
	if (y <= 0.0f)
	{
		y = 0.01f;
	}
	else if (PathfindingSystem::IsMountainTopShape(m_shape))
	{
		// Mountain tops (dungeon ceilings) sit on mountain and cave-wall
		// models whose tops are exactly at this lift; the 0.12 below opened
		// a dark seam between the two along every edge. The flats pass's
		// polygon offset already wins over the coplanar model tops.
		y += 0.0f;
	}
	else
	{
		y += 0.12f;
	}
	y += m_TweakPos.y;

	if (!m_hasHotspot)
	{
		// Legacy size-based anchor (shifts when frame canvas size changes).
		return Vector3{
			objectPos.x + m_TweakPos.x + (-m_Dims.x + 1.0f),
			y,
			objectPos.z + m_TweakPos.z + 1.0f
		};
	}

	// Hotspot-stable upper-left: same xleft/yabove => same texture top-left in world XZ.
	// The hotspot pixel is the last pixel of the object's tile, so it spans
	// [tile + 7/8, tile + 1) and the canvas's left edge lies xleft + 1 pixels
	// before tile + 1. Using xleft alone drew every flat one pixel east and
	// south of the ground tiles (an 8x8 tile came out at [x + 1/8, x + 9/8)).
	// This matches the legacy size-based anchor for full-canvas frames.
	constexpr float kPx = 1.0f / 8.0f;
	const float hotWorldX = objectPos.x + m_TweakPos.x + 1.0f;
	const float hotWorldZ = objectPos.z + m_TweakPos.z + 1.0f;
	const float topLeftX = hotWorldX - static_cast<float>(m_xleft + 1) * kPx;
	const float topLeftZ = hotWorldZ - static_cast<float>(m_yabove + 1) * kPx;

	return Vector3{
		topLeftX,
		y,
		topLeftZ + m_Dims.z // model origin is texture bottom-left
	};
}

void ShapeData::GetFlatDrawTransform(const Vector3& pos, float angle, Vector3 scaling,
                                     Vector3& outPos, Vector3& outScale, float& outRotation) const
{
	outPos = GetFlatModelPosition(pos);

	// Planar size: texture dims × shape tweak scale × per-draw scale.
	// Y scale is unused for thickness (plane stays flat); editor W→X, D→Z.
	outScale = Vector3{
		m_Dims.x * m_Scaling.x * scaling.x,
		1.0f,
		m_Dims.z * m_Scaling.z * scaling.z
	};

	// flat.obj spans z in [-scale.z, 0] from the model origin (texture bottom-left).
	// GetFlatModelPosition places that origin using unscaled m_Dims.z, so increasing D
	// would grow toward -Z (texture top / screen "up"). Re-anchor so the texture
	// top-left stays fixed and depth grows in +Z (texture bottom / "down"), matching
	// width which already grows +X (to the right) from a fixed left edge.
	outPos.z += (outScale.z - m_Dims.z);

	outRotation = m_rotation + angle;
}

void ShapeData::GetCenteredFlatTransform(const Vector3& pos, Vector3 scaling,
                                         Vector3& outPos, Vector3& outScale) const
{
	// Same lift as GetFlatModelPosition so the cel clears the terrain.
	float y = pos.y;
	if (y <= 0.0f)
	{
		y = 0.02f;
	}
	y += 0.12f;
	y += m_TweakPos.y;

	outScale = Vector3{
		m_Dims.x * m_Scaling.x * scaling.x,
		1.0f,
		m_Dims.z * m_Scaling.z * scaling.z
	};
	// flat.obj covers x [0, scale.x] and z [-scale.z, 0]. Center that on pos.
	outPos = Vector3{
		pos.x + m_TweakPos.x - outScale.x * 0.5f,
		y,
		pos.z + m_TweakPos.z + outScale.z * 0.5f
	};
}

void ShapeData::CaptureSpecialPaletteReferences(int posX, int posY, int paletteRef)
{
	// Caller decides which indices are glisten for this shape (see IsU7PaletteGlistenIndex).
	if (paletteRef >= kU7PaletteCycleMin && paletteRef <= kU7PaletteXformMaxInclusive)
	{
		m_palettePixels.push_back({ posX, posY, paletteRef });
	}
}

void ShapeData::CreateDefaultTexture()
{
	if (m_texture == nullptr)
	{
		m_texture = std::make_unique<ModTexture>();
	}
}

void ShapeData::SetupTextures()
{
}

void ShapeData::Serialize(ofstream& outStream)
{
	outStream << m_shape << " ";
	outStream << m_frame << " ";
	outStream << int(m_topTextureRect.x) << " ";
	outStream << int(m_topTextureRect.y) << " ";
	outStream << int(m_topTextureRect.width) << " ";
	outStream << int(m_topTextureRect.height) << " ";

	outStream << int(m_frontTextureRect.x) << " ";
	outStream << int(m_frontTextureRect.y) << " ";
	outStream << int(m_frontTextureRect.width) << " ";
	outStream << int(m_frontTextureRect.height) << " ";

	outStream << int(m_rightTextureRect.x) << " ";
	outStream << int(m_rightTextureRect.y) << " ";
	outStream << int(m_rightTextureRect.width) << " ";
	outStream << int(m_rightTextureRect.height) << " ";

	outStream << static_cast<int>(m_drawType) << " ";
	outStream << m_Scaling.x << " ";
	outStream << m_Scaling.y << " ";
	outStream << m_Scaling.z << " ";
	outStream << m_TweakPos.x << " ";
	outStream << m_TweakPos.y << " ";
	outStream << m_TweakPos.z << " ";
	outStream << m_rotation << " ";
	outStream << static_cast<int>(m_sideTextures[0]) << " ";
	outStream << static_cast<int>(m_sideTextures[1]) << " ";
	outStream << static_cast<int>(m_sideTextures[2]) << " ";
	outStream << static_cast<int>(m_sideTextures[3]) << " ";
	outStream << static_cast<int>(m_sideTextures[4]) << " ";
	outStream << static_cast<int>(m_sideTextures[5]) << " ";
	std::replace(m_customMeshName.begin(), m_customMeshName.end(), '\\', '/');
	outStream << m_customMeshName << " ";
	outStream << m_meshOutline << " ";
	outStream << m_useShapePointer << " ";
	outStream << m_pointerShape << " ";
	outStream << m_pointerFrame << " ";
	outStream << m_luaScript << " ";
	// Optional trailing fields (older shapetable.dat lines omit these).
	// modelPaletteCycle defaults true. The cuboid texture path is written only when set,
	// so a full save does not add a token to every line.
	outStream << (m_modelPaletteCycle ? 1 : 0) << " ";
	if (!m_cuboidTexturePath.empty())
	{
		std::replace(m_cuboidTexturePath.begin(), m_cuboidTexturePath.end(), '\\', '/');
		outStream << m_cuboidTexturePath << " ";
	}
	// Optional mesh spin, only when an axis is on or a speed has been changed.
	const std::string spin = SpinToken();
	if (!spin.empty())
		outStream << spin << " ";
	outStream << endl;

	outStream.flush();
}

void ShapeData::Deserialize(ifstream& inStream)
{
	inStream >> m_shape;
	inStream >> m_frame;
	inStream >> m_topTextureRect.x;
	inStream >> m_topTextureRect.y;
	inStream >> m_topTextureRect.width;
	inStream >> m_topTextureRect.height;

	inStream >> m_frontTextureRect.x;
	inStream >> m_frontTextureRect.y;
	inStream >> m_frontTextureRect.width;
	inStream >> m_frontTextureRect.height;

	inStream >> m_rightTextureRect.x;
	inStream >> m_rightTextureRect.y;
	inStream >> m_rightTextureRect.width;
	inStream >> m_rightTextureRect.height;

	int drawType;
	inStream >> drawType;
	m_drawType = static_cast<ShapeDrawType>(drawType);
	inStream >> m_Scaling.x;
	if (abs(m_Scaling.x) < .01f) { m_Scaling.x = 0; }
	inStream >> m_Scaling.y;
	if (abs(m_Scaling.y) < .01f) { m_Scaling.y = 0; }
	inStream >> m_Scaling.z;
	if (abs(m_Scaling.z) < .01f) { m_Scaling.z = 0; }
	inStream >> m_TweakPos.x;
	if (abs(m_TweakPos.x) < .01f) { m_TweakPos.x = 0; }
	inStream >> m_TweakPos.y;
	if (abs(m_TweakPos.y) < .01f) { m_TweakPos.y = 0; }
	inStream >> m_TweakPos.z;
	if (abs(m_TweakPos.z) < .01f) { m_TweakPos.z = 0; }
	inStream >> m_rotation;
	int sideTexture;
	inStream >> sideTexture;
	m_sideTextures[0] = static_cast<CuboidTexture>(sideTexture);
	inStream >> sideTexture;
	m_sideTextures[1] = static_cast<CuboidTexture>(sideTexture);
	inStream >> sideTexture;
	m_sideTextures[2] = static_cast<CuboidTexture>(sideTexture);
	inStream >> sideTexture;
	m_sideTextures[3] = static_cast<CuboidTexture>(sideTexture);
	inStream >> sideTexture;
	m_sideTextures[4] = static_cast<CuboidTexture>(sideTexture);
	inStream >> sideTexture;
	m_sideTextures[5] = static_cast<CuboidTexture>(sideTexture);

	if (m_shape == 191)
	{
		int stopper = 0;
	}

	inStream >> m_customMeshName;
	std::replace(m_customMeshName.begin(), m_customMeshName.end(), '\\', '/');
	inStream >> m_meshOutline;

	inStream >> m_useShapePointer;
	inStream >> m_pointerShape;
	inStream >> m_pointerFrame;

	inStream >> m_luaScript;

	// Optional trailing tokens: model palette cycle (default true), an optional
	// cuboid texture path, and an optional "spin:" token.
	m_modelPaletteCycle = true;
	m_cuboidTexturePath.clear();
	for (int axis = 0; axis < 3; ++axis)
	{
		m_spinEnabled[axis] = false;
		m_spinSpeed[axis] = kDefaultSpinSpeed;
	}
	{
		std::string trailing;
		std::getline(inStream, trailing);
		std::istringstream rest(trailing);
		std::string token;
		bool first = true;
		while (rest >> token)
		{
			if (token.rfind("spin:", 0) == 0)
				ParseSpinToken(token);
			else if (first && token.find_first_not_of("-0123456789") == std::string::npos)
				m_modelPaletteCycle = (std::atoi(token.c_str()) != 0);
			else if (m_cuboidTexturePath.empty())
			{
				std::replace(token.begin(), token.end(), '\\', '/');
				m_cuboidTexturePath = token;
			}
			first = false;
		}
	}

	Init(m_shape, m_frame, false);
}

bool ShapeData::HasSpin() const
{
	return m_spinEnabled[0] || m_spinEnabled[1] || m_spinEnabled[2];
}

Matrix ShapeData::GetSpinMatrix(const Model& model)
{
	// Pivot on the center of the mesh's own vertices, so a tilted spin turns in
	// place instead of swinging around the model's origin.
	if (m_spinCenterModel != &model)
	{
		BoundingBox box = { { 0, 0, 0 }, { 0, 0, 0 } };
		for (int i = 0; i < model.meshCount; ++i)
		{
			const BoundingBox meshBox = GetMeshBoundingBox(model.meshes[i]);
			if (i == 0)
				box = meshBox;
			else
			{
				box.min = Vector3Min(box.min, meshBox.min);
				box.max = Vector3Max(box.max, meshBox.max);
			}
		}
		m_spinCenter = Vector3Scale(Vector3Add(box.min, box.max), 0.5f);
		m_spinCenterModel = &model;
	}

	// Every object of this shape turns in step, from the same clock.
	const double seconds = GetTime();
	const Vector3 axes[3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
	Matrix spin = MatrixIdentity();
	for (int axis = 0; axis < 3; ++axis)
	{
		if (!m_spinEnabled[axis])
			continue;
		const float degrees = static_cast<float>(std::fmod(m_spinSpeed[axis] * seconds, 360.0));
		spin = MatrixMultiply(spin, MatrixRotate(axes[axis], degrees * DEG2RAD));
	}

	const Matrix toCenter = MatrixTranslate(-m_spinCenter.x, -m_spinCenter.y, -m_spinCenter.z);
	const Matrix fromCenter = MatrixTranslate(m_spinCenter.x, m_spinCenter.y, m_spinCenter.z);
	return MatrixMultiply(MatrixMultiply(toCenter, spin), fromCenter);
}

std::string ShapeData::SpinToken() const
{
	bool changed = HasSpin();
	for (int axis = 0; axis < 3; ++axis)
	{
		if (m_spinSpeed[axis] != kDefaultSpinSpeed)
			changed = true;
	}
	if (!changed)
		return "";

	std::ostringstream out;
	out << "spin:";
	for (int axis = 0; axis < 3; ++axis)
	{
		if (axis > 0)
			out << ",";
		out << (m_spinEnabled[axis] ? 1 : 0) << "," << m_spinSpeed[axis];
	}
	return out.str();
}

void ShapeData::ParseSpinToken(const std::string& token)
{
	std::string values = token.substr(5);
	std::replace(values.begin(), values.end(), ',', ' ');
	std::istringstream in(values);
	for (int axis = 0; axis < 3; ++axis)
	{
		int enabled = 0;
		float speed = kDefaultSpinSpeed;
		if (!(in >> enabled >> speed))
			break;
		m_spinEnabled[axis] = (enabled != 0);
		m_spinSpeed[axis] = speed;
	}
}

void ShapeData::ResetTopTextureRect()
{
	if (!m_cuboidTexturePath.empty())
	{
		SetFaceRectToFootprint(m_topTextureRect, m_shape, 0);
		SafeAndSane();
		return;
	}

	ObjectData* objectData = &g_objectDataTable[m_shape];

	m_topTextureRect.x = 0;
	m_topTextureRect.y = 0;
	m_topTextureRect.width = objectData->m_width * 8;
	m_topTextureRect.height = objectData->m_depth * 8;

	SafeAndSane();
}

void ShapeData::ResetFrontTextureRect()
{
	if (!m_cuboidTexturePath.empty())
	{
		SetFaceRectToFootprint(m_frontTextureRect, m_shape, 1);
		SafeAndSane();
		return;
	}

	ObjectData* objectData = &g_objectDataTable[m_shape];
	ModTexture* source = GetCuboidSource();
	if (source == nullptr)
	{
		return;
	}

	m_frontTextureRect.x = 0;
	m_frontTextureRect.y = objectData->m_depth * 8;
	m_frontTextureRect.width = objectData->m_width * 8;
	m_frontTextureRect.height = source->height - objectData->m_depth * 8;

	SafeAndSane();
}

void ShapeData::ResetRightTextureRect()
{
	if (!m_cuboidTexturePath.empty())
	{
		SetFaceRectToFootprint(m_rightTextureRect, m_shape, 2);
		SafeAndSane();
		return;
	}

	ObjectData* objectData = &g_objectDataTable[m_shape];
	ModTexture* source = GetCuboidSource();
	if (source == nullptr)
	{
		return;
	}

	m_rightTextureRect.x = objectData->m_width * 8;
	m_rightTextureRect.y = 0;
	m_rightTextureRect.width = source->width - objectData->m_width * 8;
	m_rightTextureRect.height = objectData->m_depth * 8;

	SafeAndSane();
}

ModTexture* ShapeData::GetCuboidSource()
{
	if (m_cuboidSourceTexture != nullptr
		&& m_cuboidSourceTexture->m_Image.data != nullptr
		&& m_cuboidSourceTexture->width > 0
		&& m_cuboidSourceTexture->height > 0)
	{
		return m_cuboidSourceTexture.get();
	}
	return m_texture.get();
}

Texture* ShapeData::GetCuboidSourceTexture()
{
	ModTexture* source = GetCuboidSource();
	if (source == nullptr)
	{
		return nullptr;
	}
	return &source->m_Texture;
}

bool ShapeData::LoadCuboidSource()
{
	if (m_cuboidSourceTexture)
	{
		ReleaseModTextureImage(m_cuboidSourceTexture.get());
		m_cuboidSourceTexture.reset();
	}

	if (m_cuboidTexturePath.empty())
	{
		return true;
	}

	if (!FileExists(m_cuboidTexturePath.c_str()))
	{
		Log("Cuboid texture not found: " + m_cuboidTexturePath);
		return false;
	}

	Image image = LoadImage(m_cuboidTexturePath.c_str());
	if (image.data == nullptr || image.width <= 0 || image.height <= 0)
	{
		if (image.data != nullptr)
		{
			UnloadImage(image);
		}
		Log("Cuboid texture failed to load: " + m_cuboidTexturePath);
		return false;
	}

	ImageFormat(&image, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
	m_cuboidSourceTexture = std::make_unique<ModTexture>(image);
	return m_cuboidSourceTexture != nullptr && m_cuboidSourceTexture->m_Image.data != nullptr;
}

void ShapeData::RebuildCuboidAtlas()
{
	ModTexture* source = GetCuboidSource();
	if (source == nullptr || source->m_Image.width <= 0 || source->m_Image.height <= 0)
	{
		return;
	}

	if (m_cuboidTexture)
	{
		ReleaseModTextureImage(m_cuboidTexture.get());
	}

	int atlasW = 1;
	int atlasH = 1;
	CuboidAtlasPixelSize(m_topTextureRect, m_frontTextureRect, m_rightTextureRect, atlasW, atlasH);
	Image image = GenImageColor(atlasW, atlasH, Color{ 0, 0, 0, 0 });
	m_cuboidTexture = std::make_unique<ModTexture>(image);
}

bool ShapeData::SetCuboidTexturePath(const std::string& path)
{
	std::string cleaned = path;
	std::replace(cleaned.begin(), cleaned.end(), '\\', '/');

	const std::string previous = m_cuboidTexturePath;
	m_cuboidTexturePath = cleaned;
	if (!LoadCuboidSource())
	{
		m_cuboidTexturePath = previous;
		LoadCuboidSource();
		return false;
	}

	// Each face covers the footprint in that direction, not the whole image.
	if (!m_cuboidTexturePath.empty())
	{
		SetFaceRectToFootprint(m_topTextureRect, m_shape, 0);
		SetFaceRectToFootprint(m_frontTextureRect, m_shape, 1);
		SetFaceRectToFootprint(m_rightTextureRect, m_shape, 2);
	}

	SafeAndSane();
	RebuildCuboidAtlas();
	if (m_cuboidTexture != nullptr)
	{
		UpdateTextures();
	}
	return true;
}

void ShapeData::SafeAndSane()
{
	ModTexture* textureToUse = GetCuboidSource();
	if (textureToUse == nullptr || textureToUse->width < 1 || textureToUse->height < 1)
	{
		return;
	}

	if (m_topTextureRect.width > textureToUse->width) { m_topTextureRect.width = textureToUse->width; }
	if (m_topTextureRect.height > textureToUse->height) { m_topTextureRect.height = textureToUse->height; }
	if (m_frontTextureRect.width > textureToUse->width) { m_frontTextureRect.width = textureToUse->width; }
	if (m_frontTextureRect.height > textureToUse->height) { m_frontTextureRect.height = textureToUse->height; }
	if (m_rightTextureRect.width > textureToUse->width) { m_rightTextureRect.width = textureToUse->width; }
	if (m_rightTextureRect.height > textureToUse->height) { m_rightTextureRect.height = textureToUse->height; }

	if (m_topTextureRect.width < 1) { m_topTextureRect.width = 1; }
	if (m_topTextureRect.height < 1) { m_topTextureRect.height = 1; }
	if (m_frontTextureRect.width < 1) { m_frontTextureRect.width = 1; }
	if (m_frontTextureRect.height < 1) { m_frontTextureRect.height = 1; }
	if (m_rightTextureRect.width < 1) { m_rightTextureRect.width = 1; }
	if (m_rightTextureRect.height < 1) { m_rightTextureRect.height = 1; }


	if (m_topTextureRect.x + m_topTextureRect.width > textureToUse->width)
	{
		m_topTextureRect.x = textureToUse->width - m_topTextureRect.width;
	}

	if (m_topTextureRect.y + m_topTextureRect.height > textureToUse->height)
	{
		m_topTextureRect.y = textureToUse->height - m_topTextureRect.height;
	}

	if (m_frontTextureRect.x + m_frontTextureRect.width > textureToUse->width)
	{
		m_frontTextureRect.x = textureToUse->width - m_frontTextureRect.width;
	}

	if (m_frontTextureRect.y + m_frontTextureRect.height > textureToUse->height)
	{
		m_frontTextureRect.y = textureToUse->height - m_frontTextureRect.height;
	}

	if (m_rightTextureRect.x + m_rightTextureRect.width > textureToUse->width)
	{
		m_rightTextureRect.x = textureToUse->width - m_rightTextureRect.width;
	}

	if (m_rightTextureRect.y + m_rightTextureRect.height > textureToUse->height)
	{
		m_rightTextureRect.y = textureToUse->height - m_rightTextureRect.height;
	}

	if (m_topTextureRect.x < 0) { m_topTextureRect.x = 0; }
	if (m_topTextureRect.y < 0) { m_topTextureRect.y = 0; }

	if (m_frontTextureRect.x < 0) { m_frontTextureRect.x = 0; }
	if (m_frontTextureRect.y < 0) { m_frontTextureRect.y = 0; }

	if (m_rightTextureRect.x < 0) { m_rightTextureRect.x = 0; }
	if (m_rightTextureRect.y < 0) { m_rightTextureRect.y = 0; }
}

void ShapeData::SetupDrawTypes()
{
	ObjectData* objectData = &g_objectDataTable[m_shape];

	m_Dims = Vector3{ objectData->m_width, objectData->m_height, objectData->m_depth };

	if (m_drawType == ShapeDrawType::OBJECT_DRAW_BILLBOARD)
	{
		m_Dims = Vector3{ float(m_texture->width) / 8.0f, float(m_texture->height) / 8.0f, 1 };
	}
	else if (m_drawType == ShapeDrawType::OBJECT_DRAW_FLAT)
	{
		m_Dims = Vector3{ float(m_texture->width) / 8.0f, 0, float(m_texture->height) / 8.0f };
	}
	else if (m_drawType == ShapeDrawType::OBJECT_DRAW_ANIMFLAT)
	{
		// Palette-animated ANIMFLAT uses a single frame (index map), so size from that texture.
		// Multi-frame UV strips keep objectData width/depth and only force y flat.
		if (m_hasPaletteAnim && m_texture != nullptr)
		{
			m_Dims = Vector3{ float(m_texture->width) / 8.0f, 0, float(m_texture->height) / 8.0f };
		}
		else
		{
			m_Dims.y = 0.0f;
		}
	}
	else
	{
		m_Dims = Vector3{ objectData->m_width, objectData->m_height, objectData->m_depth };
	}

	//m_CenterPoint = Vector3{ m_Dims.x / 2, m_Dims.y / 2, m_Dims.z / 2 };

	//  FLAT DRAWING
	m_flatModel = g_ResourceManager->GetModel("Models/3dmodels/flat.obj");
	if (m_flatModel)
		UseWorldDefaultShader(m_flatModel->GetModel());
	//m_flatModel = g_ResourceManager->GetModel("Models/3dmodels/uprightflat.obj");

	//  CUBOID DRAWING

	//m_cuboidModel = g_ResourceManager->GetModel("Models/3dmodels/cuboidmodel.obj");

	//  CUSTOM MESH
	m_customMesh = g_ResourceManager->GetModel(m_customMeshName);
	if (m_customMesh)
		UseWorldDefaultShader(m_customMesh->GetModel());

	UpdateTextures();
};

void ShapeData::UpdateTextures()
{
	if (!g_shapeTable[m_shape][m_frame].IsValid())
		return;

	SafeAndSane();

	// Grow the atlas when a face rect no longer fits. Hidden UVs need the doubled size.
	int needW = 1;
	int needH = 1;
	CuboidAtlasPixelSize(m_topTextureRect, m_frontTextureRect, m_rightTextureRect, needW, needH);
	if (m_cuboidTexture == nullptr
		|| m_cuboidTexture->m_Image.width < needW
		|| m_cuboidTexture->m_Image.height < needH)
	{
		RebuildCuboidAtlas();
	}

	// If cuboid texture hasn't been created yet, skip update
	if (m_cuboidTexture == nullptr)
		return;

	//  Fixup the texture for this object.
	ModTexture* source = GetCuboidSource();
	if (source == nullptr || source->m_Image.data == nullptr)
	{
		return;
	}

	int startx = 0;
	int starty = 0;

	ImageClearBackground(&m_cuboidTexture->m_Image, { 0, 0, 0, 0 });

	ImageDraw(&m_cuboidTexture->m_Image, source->m_Image, m_topTextureRect,
		{ 0, 0, m_topTextureRect.width, m_topTextureRect.height }, WHITE);

	//  Front face unslant
	int counter = 0;
	for (int i = m_frontTextureRect.y; i < m_frontTextureRect.y + m_frontTextureRect.height; ++i)
	{
		//  Count empty pixels at the beginning of this line
		int offset = 0;
		for (int j = m_frontTextureRect.x; j < source->width; ++j)
		{
			Color thisPixel = GetImageColor(source->m_Image, j, i);
			if (thisPixel.a == 0 && thisPixel.r == 0 && thisPixel.g == 0 && thisPixel.b == 0)
				++offset;
			else
				break;
		}

		if (offset == source->width)
		{
			//  There were no pixels to copy on this line
			continue;
		}

		float finalwidth = m_frontTextureRect.width;
		if (m_frontTextureRect.x + offset + m_frontTextureRect.width >= source->width)
		{
			finalwidth = source->width - (m_frontTextureRect.x + offset);
		}

		ImageDraw(&m_cuboidTexture->m_Image, source->m_Image,
			{ m_frontTextureRect.x + offset, m_frontTextureRect.y + counter, finalwidth, 1 }, //  Source rect
			{ 0, m_topTextureRect.height + counter + 1, finalwidth, 1 }, //  Dest rect
			WHITE
		);

		++counter;
	}

	//  Right face unslant
	counter = 0;
	for (int i = m_rightTextureRect.x; i < m_rightTextureRect.x + m_rightTextureRect.width; ++i)
	{
		//  Count empty pixels at the beginning of this line
		int offset = 0;
		for (int j = m_rightTextureRect.y; j < source->height; ++j)
		{
			Color thisPixel = GetImageColor(source->m_Image, i, j);
			if (thisPixel.a == 0 && thisPixel.r == 0 && thisPixel.g == 0 && thisPixel.b == 0)
				++offset;
			else
				break;
		}

		if (offset == source->height)
		{
			//  There were no pixels to copy on this line
			continue;
		}

		float finalheight = m_rightTextureRect.height;
		if (m_rightTextureRect.y + offset + m_rightTextureRect.height >= source->height)
		{
			finalheight = source->height - (m_rightTextureRect.y + offset);
		}

		ImageDraw(&m_cuboidTexture->m_Image, source->m_Image,
		{ m_rightTextureRect.x + counter, m_rightTextureRect.y + offset, 1, finalheight }, //  Source rect
		{ m_topTextureRect.width + counter + 1, 0, 1, finalheight }, //  Dest rect (atlas row 0; UVs start there)
			WHITE
		);

		++counter;
	}

	// Solid black for the Black side option. Last column, top row: the don't-draw
	// corner is the bottom-right, and face rects are packed from the top-left.
	if (m_cuboidTexture->m_Image.width > 0 && m_cuboidTexture->m_Image.height > 0)
	{
		ImageDrawPixel(&m_cuboidTexture->m_Image, m_cuboidTexture->m_Image.width - 1, 0, Color{ 0, 0, 0, 255 });
	}

	m_cuboidTexture->UpdateTexture();
	UpdateTextureCoordinates();

}

void ShapeData::UpdateTextureCoordinates()
{
	if (g_CuboidModel == nullptr)
		return;

	//  Top face
	float topUVCoords[6 * 2] =
	{
		0.0,	0.0f,
		m_topTextureRect.width / m_cuboidTexture.get()->width,	0.0f,
		0.0f, m_topTextureRect.height / m_cuboidTexture.get()->height,

		m_topTextureRect.width / m_cuboidTexture.get()->width, m_topTextureRect.height / m_cuboidTexture.get()->height,
		0.0f, m_topTextureRect.height / m_cuboidTexture.get()->height,
		m_topTextureRect.width / m_cuboidTexture.get()->width,	0.0f,
	};

	//  Front face
	float frontUVCoords[6 * 2] =
	{
		0, (m_topTextureRect.height + 1) / m_cuboidTexture.get()->height,
		m_frontTextureRect.width / m_cuboidTexture.get()->width, (m_topTextureRect.height + 1) / m_cuboidTexture.get()->height,
		0, (m_topTextureRect.height + 1 + m_frontTextureRect.height) / m_cuboidTexture.get()->height,

		m_frontTextureRect.width / m_cuboidTexture.get()->width, (m_topTextureRect.height + 1 + m_frontTextureRect.height) / m_cuboidTexture.get()->height,
		0, (m_topTextureRect.height + 1 + m_frontTextureRect.height) / m_cuboidTexture.get()->height,
		m_frontTextureRect.width / m_cuboidTexture.get()->width, (m_topTextureRect.height + 1) / m_cuboidTexture.get()->height,
	};

	//  Right face
	float rightUVCoords[6 * 2] =
	{
		(m_topTextureRect.width + 1) / m_cuboidTexture.get()->width, 	m_rightTextureRect.height / m_cuboidTexture.get()->height,
		(m_topTextureRect.width + 1) / m_cuboidTexture.get()->width,	0,
		(m_topTextureRect.width + 1 + m_rightTextureRect.width) / m_cuboidTexture.get()->width, m_rightTextureRect.height / m_cuboidTexture.get()->height,

		(m_topTextureRect.width + 1 + m_rightTextureRect.width) / m_cuboidTexture.get()->width,	0.0f,
		(m_topTextureRect.width + 1 + m_rightTextureRect.width) / m_cuboidTexture.get()->width, m_rightTextureRect.height / m_cuboidTexture.get()->height,
		(m_topTextureRect.width + 1) / m_cuboidTexture.get()->width,	0,
	};

	//  Top inverted
	float topInvertedUVCoords[6 * 2] =
	{
		m_topTextureRect.width / m_cuboidTexture.get()->width, 0.0f,
		0.0f, 0.0f,
		m_topTextureRect.width / m_cuboidTexture.get()->width, m_topTextureRect.height / m_cuboidTexture.get()->height,

		0.0f, m_topTextureRect.height / m_cuboidTexture.get()->height,
		m_topTextureRect.width / m_cuboidTexture.get()->width, m_topTextureRect.height / m_cuboidTexture.get()->height,
		0.0f, 0.0f,
	};

	//  Front inverted
	float frontInvertedUVCoords[6 * 2] =
	{
		m_frontTextureRect.width / m_cuboidTexture.get()->width, (m_topTextureRect.height + 1) / m_cuboidTexture.get()->height,
		0, (m_topTextureRect.height + 1) / m_cuboidTexture.get()->height,
		m_frontTextureRect.width / m_cuboidTexture.get()->width, (m_topTextureRect.height + 1 + m_frontTextureRect.height) / m_cuboidTexture.get()->height,

		0, (m_topTextureRect.height + 1 + m_frontTextureRect.height) / m_cuboidTexture.get()->height,
		m_frontTextureRect.width / m_cuboidTexture.get()->width, (m_topTextureRect.height + 1 + m_frontTextureRect.height) / m_cuboidTexture.get()->height,
		0, (m_topTextureRect.height + 1) / m_cuboidTexture.get()->height,
	};

	//  Right inverted
	float rightInvertedUVCoords[6 * 2] =
	{
		(m_topTextureRect.width + 1) / m_cuboidTexture.get()->width, 	0,
		(m_topTextureRect.width + 1) / m_cuboidTexture.get()->width,	m_rightTextureRect.height / m_cuboidTexture.get()->height,
		(m_topTextureRect.width + 1 + m_rightTextureRect.width) / m_cuboidTexture.get()->width, 0,

		(m_topTextureRect.width + 1 + m_rightTextureRect.width) / m_cuboidTexture.get()->width,m_rightTextureRect.height / m_cuboidTexture.get()->height,
		(m_topTextureRect.width + 1 + m_rightTextureRect.width) / m_cuboidTexture.get()->width, 0,
		(m_topTextureRect.width + 1) / m_cuboidTexture.get()->width,m_rightTextureRect.height / m_cuboidTexture.get()->height,
	};

	float dontdrawUVCoords[6 * 2] = {
	.75f,	.75f,
	1.0f,	.75f,
	.75f,	1.0f,
	1.0f,	1.0f,
	.75f,	1.0f,
	1.0f,	.75f,
	};

	// Center of the opaque black texel stamped in UpdateTextures.
	const float blackU = (static_cast<float>(m_cuboidTexture->width) - 0.5f) / static_cast<float>(m_cuboidTexture->width);
	const float blackV = 0.5f / static_cast<float>(m_cuboidTexture->height);
	float blackUVCoords[6 * 2] = {
		blackU, blackV,
		blackU, blackV,
		blackU, blackV,
		blackU, blackV,
		blackU, blackV,
		blackU, blackV,
	};

    float shaderUVCoords[72];
	for (int i = 0; i < 6; ++i)
	{
		switch (GetTextureForSide(CuboidSides(i)))
		{
		case CuboidTexture::CUBOID_DRAW_TOP:
		{
            memcpy(&shaderUVCoords[i * 6 * 2], topUVCoords, 6 * 2 * sizeof(float));
			break;
		}
		case CuboidTexture::CUBOID_DRAW_FRONT:
		{
            memcpy(&shaderUVCoords[i * 6 * 2], frontUVCoords, 6 * 2 * sizeof(float));
			break;
		}
		case CuboidTexture::CUBOID_DRAW_RIGHT:
		{
            memcpy(&shaderUVCoords[i * 6 * 2], rightUVCoords, 6 * 2 * sizeof(float));
			break;
		}
		case CuboidTexture::CUBOID_DRAW_FRONT_INVERTED:
		{
            memcpy(&shaderUVCoords[i * 6 * 2], frontInvertedUVCoords, 6 * 2 * sizeof(float));
			break;
		}
		case CuboidTexture::CUBOID_DRAW_RIGHT_INVERTED:
		{
            memcpy(&shaderUVCoords[i * 6 * 2], rightInvertedUVCoords, 6 * 2 * sizeof(float));
			break;
		}
		case CuboidTexture::CUBOID_DRAW_TOP_INVERTED:
		{
            memcpy(&shaderUVCoords[i * 6 * 2], topInvertedUVCoords, 6 * 2 * sizeof(float));
			break;
		}
		case CuboidTexture::CUBOID_DONT_DRAW:
		{
            memcpy(&shaderUVCoords[i * 6 * 2], dontdrawUVCoords, 6 * 2 * sizeof(float));
			break;
		}
		case CuboidTexture::CUBOID_DRAW_BLACK:
		{
            memcpy(&shaderUVCoords[i * 6 * 2], blackUVCoords, 6 * 2 * sizeof(float));
			break;
		}
		}
	}
    SetShaderValueV(g_CuboidModel.get()->materials[0].shader, g_cuboidTexCoordsLoc, shaderUVCoords, SHADER_UNIFORM_VEC2, 36);
    
}

BoundingBox ShapeData::GetAsFlatBoundingBox(const Vector3& pos, float height, Vector3 scaling, bool centerOnPos)
{
	BoundingBox box{};
	const bool hasRgb = (m_texture != nullptr && m_texture->m_Texture.id > 0);
	const bool hasIndex = (m_hasPaletteAnim && m_indexTexture.id > 0);
	if (!hasRgb && !hasIndex)
	{
		box.min = pos;
		box.max = Vector3{ pos.x + 1.0f, pos.y + height, pos.z + 1.0f };
		return box;
	}

	// Same temporary texture dims as DrawAsFlat (billboard shapes store upright dims).
	const Vector3 savedDims = m_Dims;
	if (hasRgb)
		m_Dims = Vector3{ float(m_texture->width) / 8.0f, 0.0f, float(m_texture->height) / 8.0f };
	else
		m_Dims = Vector3{ float(m_indexTexture.width) / 8.0f, 0.0f, float(m_indexTexture.height) / 8.0f };

	Vector3 finalPos{};
	Vector3 flatScaling{};
	float flatRotation = 0.0f;
	if (centerOnPos)
	{
		GetCenteredFlatTransform(pos, scaling, finalPos, flatScaling);
	}
	else
	{
		GetFlatDrawTransform(pos, 0.0f, scaling, finalPos, flatScaling, flatRotation);
	}
	m_Dims = savedDims;

	// flat.obj spans x in [0, scale.x] and z in [-scale.z, 0] from the model origin.
	// centerOnPos keeps yaw at 0, so this AABB is the quad.
	box.min = Vector3{ finalPos.x, pos.y, finalPos.z - flatScaling.z };
	box.max = Vector3{ finalPos.x + flatScaling.x, pos.y + height, finalPos.z };
	return box;
}

void ShapeData::DrawFlatModel(const Vector3& finalPos, float rotation, const Vector3& scale, Color color)
{
	const bool hasRgb = (m_texture != nullptr && m_texture->m_Texture.id > 0);
	const bool hasIndex = (m_hasPaletteAnim && m_indexTexture.id > 0);
	const Vector3 flatScaling = scale;
	const float flatRotation = rotation;
	if (hasIndex && g_paletteSystemReady)
	{
		Material& mat = m_flatModel->GetModel().materials[0];
		Shader prevShader = mat.shader;
		Texture prevSpecular = mat.maps[MATERIAL_MAP_SPECULAR].texture;
		BindPaletteMaterial(&mat, m_indexTexture);
		m_flatModel->UpdateFlatUV(0.0f, 1.0f, 0.0f, 1.0f);
		DrawModelEx(m_flatModel->GetModel(), finalPos, { 0, 1, 0 }, flatRotation, flatScaling, color);
		mat.shader = prevShader;
		SetMaterialTexture(&mat, MATERIAL_MAP_SPECULAR, prevSpecular);
	}
	else if (hasRgb)
	{
		// DrawModelEx binds material.shader and ignores BeginShaderMode.
		// Without alphaDiscard, the frame's transparent texels still write depth
		// and the empty rectangle of one corpse hides the next.
		Material& mat = m_flatModel->GetModel().materials[0];
		const Shader prevShader = mat.shader;
		mat.shader = g_alphaDiscard;
		if (g_alphaDiscardCutoffLoc >= 0)
		{
			float cutoff = 0.5f;
			SetShaderValue(g_alphaDiscard, g_alphaDiscardCutoffLoc, &cutoff, SHADER_UNIFORM_FLOAT);
		}
		SetMaterialTexture(&mat, MATERIAL_MAP_DIFFUSE, m_texture->m_Texture);
		m_flatModel->UpdateFlatUV(0.0f, 1.0f, 0.0f, 1.0f);
		DrawModelEx(m_flatModel->GetModel(), finalPos, { 0, 1, 0 }, flatRotation, flatScaling, color);
		mat.shader = prevShader;
	}
}

bool ShapeData::CanDrawCellLitFlat() const
{
	if (m_drawType != ShapeDrawType::OBJECT_DRAW_FLAT && m_drawType != ShapeDrawType::OBJECT_DRAW_ANIMFLAT)
		return false;
	if (m_hasPaletteAnim && g_paletteSystemReady)
		return true;
	// RGB art: plain flats only (the animflat UV strip and the caltrop ghost
	// keep their own paths), and only once the texture is loaded.
	return m_drawType == ShapeDrawType::OBJECT_DRAW_FLAT
		&& m_texture != nullptr
		&& !(m_shape == kCaltropShape && m_frame == kCaltropFrame);
}

bool ShapeData::GetMeshWorldBounds(const Vector3& pos, BoundingBox& out)
{
	if (!m_isValid || m_customMesh == nullptr ||
		(m_drawType != ShapeDrawType::OBJECT_DRAW_CUSTOM_MESH &&
		 m_drawType != ShapeDrawType::OBJECT_DRAW_CUSTOM_MESH_DEFER))
		return false;

	const BoundingBox local = GetModelBoundingBox(m_customMesh->GetModel());
	const Vector3 origin = Vector3Add(pos, m_TweakPos);
	const float t = m_rotation * DEG2RAD;
	out.min = Vector3{ 1e30f, 1e30f, 1e30f };
	out.max = Vector3{ -1e30f, -1e30f, -1e30f };
	for (int i = 0; i < 8; ++i)
	{
		const Vector3 c{
			((i & 1) ? local.max.x : local.min.x) * m_Scaling.x,
			((i & 2) ? local.max.y : local.min.y) * m_Scaling.y,
			((i & 4) ? local.max.z : local.min.z) * m_Scaling.z
		};
		// DrawModelEx's turn about +Y: x' = x cos + z sin, z' = -x sin + z cos.
		const Vector3 w{
			origin.x + c.x * cosf(t) + c.z * sinf(t),
			origin.y + c.y,
			origin.z - c.x * sinf(t) + c.z * cosf(t)
		};
		out.min = Vector3Min(out.min, w);
		out.max = Vector3Max(out.max, w);
	}
	return true;
}

Vector2 ShapeData::GetFlatSize() const
{
	if (m_texture != nullptr && m_texture->m_Texture.id > 0)
		return Vector2{ float(m_texture->width) / 8.0f, float(m_texture->height) / 8.0f };
	if (m_hasPaletteAnim && m_indexTexture.id > 0)
		return Vector2{ float(m_indexTexture.width) / 8.0f, float(m_indexTexture.height) / 8.0f };
	return Vector2{ 0.0f, 0.0f };
}

void ShapeData::DrawAsFlatTurned(const Vector3& center, float yawDegrees, Color color)
{
	if (!m_isValid || m_flatModel == nullptr)
		return;
	const Vector2 size = GetFlatSize();
	if (size.x <= 0.0f || size.y <= 0.0f)
		return;

	// flat.obj spans x [0, 1] and z [-1, 0], so scaled its centre is at
	// (w/2, 0, -h/2). DrawModelEx turns about the model origin; place the origin
	// so the turned centre lands on `center`. raylib's turn about +Y:
	// x' = x cos + z sin, z' = -x sin + z cos.
	const float t = yawDegrees * DEG2RAD;
	const float cx = size.x * 0.5f;
	const float cz = -size.y * 0.5f;
	const float rx = cx * cosf(t) + cz * sinf(t);
	const float rz = -cx * sinf(t) + cz * cosf(t);
	const Vector3 origin{ center.x - rx, center.y, center.z - rz };
	DrawFlatModel(origin, yawDegrees, Vector3{ size.x, 1.0f, size.y }, color);
}

void ShapeData::DrawAsFlat(const Vector3& pos, Color color, Vector3 scaling, bool centerOnPos)
{
	if (!m_isValid || m_flatModel == nullptr)
		return;

	const bool hasRgb = (m_texture != nullptr && m_texture->m_Texture.id > 0);
	const bool hasIndex = (m_hasPaletteAnim && m_indexTexture.id > 0);
	if (!hasRgb && !hasIndex)
		return;

	// Size from this frame's texture (billboard shapes store upright dims).
	const Vector3 savedDims = m_Dims;
	if (hasRgb)
		m_Dims = Vector3{ float(m_texture->width) / 8.0f, 0.0f, float(m_texture->height) / 8.0f };
	else
		m_Dims = Vector3{ float(m_indexTexture.width) / 8.0f, 0.0f, float(m_indexTexture.height) / 8.0f };

	Vector3 finalPos{};
	Vector3 flatScaling{};
	float flatRotation = 0.0f;
	if (centerOnPos)
	{
		GetCenteredFlatTransform(pos, scaling, finalPos, flatScaling);
	}
	else
	{
		GetFlatDrawTransform(pos, 0.0f, scaling, finalPos, flatScaling, flatRotation);
	}

	DrawFlatModel(finalPos, flatRotation, flatScaling, color);

	m_Dims = savedDims;
}

void ShapeData::DrawMeshId(const Vector3& pos, float angle, Color idColor, Vector3 scaling,
	float instanceYaw)
{
	if (!m_isValid || !m_customMesh)
		return;
	if (m_drawType != ShapeDrawType::OBJECT_DRAW_CUSTOM_MESH &&
		m_drawType != ShapeDrawType::OBJECT_DRAW_CUSTOM_MESH_DEFER)
		return;
	if (!g_meshOutlineSystemReady)
		return;

	Vector3 finalPos = Vector3Add(pos, m_TweakPos);
	Vector3 finalScale = Vector3{
		m_Scaling.x * scaling.x,
		m_Scaling.y * scaling.y,
		m_Scaling.z * scaling.z
	};
	// Match the color-pass custom-mesh draw (shape m_rotation + flag cloth yaw).
	float yaw = m_rotation + instanceYaw;
	if (IsFlagClothShape(m_shape))
	{
		yaw += angle;
		finalPos = FlagHingeDrawPos(pos, finalPos, yaw, m_customMesh, finalScale);
	}

	Model& model = m_customMesh->GetModel();
	// ID pass: do not advance skeletal time — pose was set by the color Draw.
	struct MatBackup { Shader shader{}; };
	std::vector<MatBackup> backup(static_cast<size_t>(std::max(0, model.materialCount)));
	for (int mi = 0; mi < model.materialCount; ++mi)
	{
		backup[static_cast<size_t>(mi)].shader = model.materials[mi].shader;
		model.materials[mi].shader = g_meshIdShader;
	}

	// Translucent/glass: fill ID across low-alpha panes so the outline doesn't
	// trace every lead-came hole as black lines through the window. Also treat
	// glTF glass materials (baseColor alpha < 1, e.g. potions) like translucent
	// for cutoff purposes when their textures are fully opaque.
	const bool translucent =
		(m_shape >= 0 && m_shape < 1024 && g_objectDataTable[m_shape].m_isTranslucent);
	bool hasGlassFactorMat = false;
	for (int mi = 0; mi < model.materialCount; ++mi)
	{
		if (model.materials[mi].maps[MATERIAL_MAP_DIFFUSE].color.a < 250)
		{
			hasGlassFactorMat = true;
			break;
		}
	}
	float cutoff = (translucent || hasGlassFactorMat) ? 0.01f : 0.5f;
	if (g_meshIdAlphaCutoffLoc >= 0)
		SetShaderValue(g_meshIdShader, g_meshIdAlphaCutoffLoc, &cutoff, SHADER_UNIFORM_FLOAT);

	// Same spin as the color pass, so clicks land on the turning model.
	const Matrix unspunTransform = model.transform;
	if (HasSpin())
		model.transform = MatrixMultiply(GetSpinMatrix(model), model.transform);
	DrawModelEx(model, finalPos, { 0, 1, 0 }, yaw, finalScale, idColor);
	model.transform = unspunTransform;

	cutoff = 0.5f;
	if (g_meshIdAlphaCutoffLoc >= 0)
		SetShaderValue(g_meshIdShader, g_meshIdAlphaCutoffLoc, &cutoff, SHADER_UNIFORM_FLOAT);

	for (int mi = 0; mi < model.materialCount; ++mi)
		model.materials[mi].shader = backup[static_cast<size_t>(mi)].shader;
}

void ShapeData::DrawFlatIdClear(const Vector3& pos, float angle, Vector3 scaling)
{
	if (!m_isValid || !m_flatModel || !g_meshOutlineSystemReady)
		return;
	if (m_drawType != ShapeDrawType::OBJECT_DRAW_FLAT &&
		m_drawType != ShapeDrawType::OBJECT_DRAW_ANIMFLAT)
		return;

	// Match ShapeData::Draw flat placement / scale / rotation (incl. seam overlap).
	Vector3 finalPos{};
	Vector3 flatScaling{};
	float flatRotation = 0.f;
	GetFlatDrawTransform(pos, angle, scaling, finalPos, flatScaling, flatRotation);

	Texture2D* alphaTex = nullptr;
	if (m_hasPaletteAnim && m_indexTexture.id > 0)
		alphaTex = &m_indexTexture;
	else if (m_texture)
		alphaTex = &m_texture->m_Texture;
	if (!alphaTex || alphaTex->id == 0)
		return;

	Model& model = m_flatModel->GetModel();
	if (model.materialCount <= 0)
		return;

	Material& mat = model.materials[0];
	const Shader prevShader = mat.shader;
	const Texture2D prevDiffuse = mat.maps[MATERIAL_MAP_DIFFUSE].texture;

	mat.shader = g_meshIdShader;
	SetMaterialTexture(&mat, MATERIAL_MAP_DIFFUSE, *alphaTex);
	m_flatModel->UpdateFlatUV(0.0f, 1.0f, 0.0f, 1.0f);
	// Flat sentinel: rgb=0, a=128. Outline shader treats mid-alpha as "flat cover"
	// and will not draw presence edges against it (flats already have baked borders).
	// meshId.fs discards transparent texels so only the sprite silhouette is marked.
	constexpr Color kFlatIdSentinel{ 0, 0, 0, 128 };
	DrawModelEx(model, finalPos, { 0, 1, 0 }, flatRotation, flatScaling, kFlatIdSentinel);

	mat.shader = prevShader;
	SetMaterialTexture(&mat, MATERIAL_MAP_DIFFUSE, prevDiffuse);
}

void ShapeData::DrawInventoryIcon(int x, int y, Color tint)
{
	if (m_isValid == false)
	{
		return;
	}

	// GPU palette path: index map R channel + g_paletteTexture LUT (same as flats/billboards).
	// Covers gems, fire, water, etc. even when world draw type is cuboid/mesh.
	if (m_hasPaletteAnim && g_paletteSystemReady && m_indexTexture.id > 0)
	{
		BeginShaderMode(g_paletteShader);
		BindPaletteShader();
		DrawTexture(m_indexTexture, x, y, tint);
		EndShaderMode();
		return;
	}

	if (m_texture != nullptr)
	{
		DrawTexture(m_texture->m_Texture, x, y, tint);
	}
}

void ShapeData::Draw(const Vector3& pos, float angle, Color color, Vector3 scaling,
	bool playSkeletalAnim, int freezeFrame, const Color* cuboidFaceLights,
	const char* skeletalAnimName, Vector3 instanceScale, float instanceYaw)
{
	if (m_isValid == false)
	{
		return;
	}

	ObjectData* objectData = &g_objectDataTable[m_shape];

	Vector3 cuboidScaling = m_Scaling;
	cuboidScaling.x = m_Scaling.x * scaling.x;
	cuboidScaling.y = m_Scaling.y * scaling.y;
	cuboidScaling.z = m_Scaling.z * scaling.z;

	Vector3 finalPos = Vector3Add(pos, m_TweakPos);

	switch (m_drawType)
	{
	case ShapeDrawType::OBJECT_DRAW_CUBOID:
	{
		Vector3 thisPos = pos;

		thisPos = Vector3Add(thisPos, m_TweakPos);
		thisPos = Vector3Add(thisPos, Vector3{ -m_Dims.x + 1, 0, -m_Dims.z + 1 });

		// Per-instance size and turn. The cube spans [0,1] from thisPos, so
		// a turn about thisPos would swing it around a corner: keep the
		// footprint center where the original turn put it instead.
		const Vector3 cuboidSize = {
			m_Dims.x * m_Scaling.x * instanceScale.x,
			m_Dims.y * m_Scaling.y * instanceScale.y,
			m_Dims.z * m_Scaling.z * instanceScale.z
		};
		float cuboidYaw = angle;
		if (instanceYaw != 0.0f)
		{
			const Vector3 half = { cuboidSize.x * 0.5f, 0.0f, cuboidSize.z * 0.5f };
			const Vector3 center = Vector3Add(thisPos,
				Vector3RotateByAxisAngle(half, Vector3{ 0, 1, 0 }, angle * DEG2RAD));
			cuboidYaw = angle + instanceYaw;
			thisPos = Vector3Subtract(center,
				Vector3RotateByAxisAngle(half, Vector3{ 0, 1, 0 }, cuboidYaw * DEG2RAD));
		}

		SetMaterialTexture(&g_CuboidModel.get()->materials[0], MATERIAL_MAP_DIFFUSE, m_cuboidTexture->m_Texture);
		UpdateTextureCoordinates();

		// Per-face lighting (or flat `color` on every face). colDiffuse stays white
		// so the face uniform is the only tint (default FS: texel*colDiffuse*fragColor).
		float faceLight[24];
		for (int i = 0; i < 6; ++i)
		{
			const Color& fc = cuboidFaceLights ? cuboidFaceLights[i] : color;
			faceLight[i * 4 + 0] = fc.r / 255.0f;
			faceLight[i * 4 + 1] = fc.g / 255.0f;
			faceLight[i * 4 + 2] = fc.b / 255.0f;
			faceLight[i * 4 + 3] = fc.a / 255.0f;
		}
		if (g_cuboidFaceLightLoc >= 0)
		{
			SetShaderValueV(g_CuboidModel.get()->materials[0].shader, g_cuboidFaceLightLoc,
				faceLight, SHADER_UNIFORM_VEC4, 6);
		}

		DrawModelEx(*g_CuboidModel.get(), thisPos, Vector3{ 0, 1, 0 }, cuboidYaw, cuboidSize, WHITE);

		break;
	}

	case ShapeDrawType::OBJECT_DRAW_ANIMFLAT:
	case ShapeDrawType::OBJECT_DRAW_FLAT:
	{
		Vector3 flatScaling{};
		float flatRotation = 0.f;
		const Vector3 flatScale = { scaling.x * instanceScale.x, scaling.y * instanceScale.y, scaling.z * instanceScale.z };
		GetFlatDrawTransform(pos, angle + instanceYaw, flatScale, finalPos, flatScaling, flatRotation);

		// Ground flats lit per tile: the shader looks up the terrain light cell
		// under each pixel, so a rug or delta gets the same falloff as the ground.
		// The caller passes color without lighting while g_flatCellLighting is set.
		const bool paletteArt = m_hasPaletteAnim && g_paletteSystemReady;
		const Shader litShader = paletteArt ? g_flatLitPaletteShader : g_flatLitShader;
		if (g_flatCellLighting && g_Terrain && g_Terrain->m_lightTexture.id > 0
			&& litShader.id > 0 && CanDrawCellLitFlat())
		{
			Material& mat = m_flatModel->GetModel().materials[0];
			const Shader prevShader = mat.shader;
			const Texture2D prevDiffuse = mat.maps[MATERIAL_MAP_DIFFUSE].texture;
			const Texture2D prevSpecular = mat.maps[MATERIAL_MAP_SPECULAR].texture;
			const Texture2D prevNormal = mat.maps[MATERIAL_MAP_NORMAL].texture;

			mat.shader = litShader;
			if (paletteArt)
			{
				mat.maps[MATERIAL_MAP_DIFFUSE].texture = m_indexTexture;
				mat.maps[MATERIAL_MAP_SPECULAR].texture = g_paletteTexture;
			}
			else
			{
				mat.maps[MATERIAL_MAP_DIFFUSE].texture = m_texture->m_Texture;
			}
			mat.maps[MATERIAL_MAP_NORMAL].texture = g_Terrain->m_lightTexture;
			g_Terrain->SetFlatLightUniforms(litShader);

			m_flatModel->UpdateFlatUV(0.0f, 1.0f, 0.0f, 1.0f);
			DrawModelEx(m_flatModel->GetModel(), finalPos, { 0, 1, 0 }, flatRotation, flatScaling, color);

			mat.shader = prevShader;
			mat.maps[MATERIAL_MAP_DIFFUSE].texture = prevDiffuse;
			mat.maps[MATERIAL_MAP_SPECULAR].texture = prevSpecular;
			mat.maps[MATERIAL_MAP_NORMAL].texture = prevNormal;
			break;
		}

		if (m_drawType == ShapeDrawType::OBJECT_DRAW_ANIMFLAT
			&& m_hasPaletteAnim && g_paletteSystemReady)
		{
			Material& mat = m_flatModel->GetModel().materials[0];
			Shader prevShader = mat.shader;
			Texture prevSpecular = mat.maps[MATERIAL_MAP_SPECULAR].texture;
			BindPaletteMaterial(&mat, m_indexTexture);
			m_flatModel->UpdateFlatUV(0.0f, 1.0f, 0.0f, 1.0f);
			DrawModelEx(m_flatModel->GetModel(), finalPos, { 0, 1, 0 }, flatRotation, flatScaling, color);
			mat.shader = prevShader;
			SetMaterialTexture(&mat, MATERIAL_MAP_SPECULAR, prevSpecular);
			break;
		}

		if (m_drawType == ShapeDrawType::OBJECT_DRAW_ANIMFLAT)
		{
			// Legacy UV-strip path (rarely used). Phase from world pos so tiles desync.
			float timePerFrame = 1.0f / 8.0f;
			const unsigned ix = (unsigned)floorf(pos.x);
			const unsigned iz = (unsigned)floorf(pos.z);
			const unsigned phase = (ix * 73856093u ^ iz * 19349663u) % (unsigned)m_numFrames;
			int currentFrame = (static_cast<unsigned int>(float(GetTime()) / timePerFrame)
				+ phase) % (unsigned)m_numFrames;
			float uvPerFrame = 1.0f / static_cast<float>(m_numFrames);
			float frameUV = uvPerFrame * static_cast<float>(currentFrame);

			BeginShaderMode(g_alphaDiscard);
			SetMaterialTexture(&m_flatModel->GetModel().materials[0], MATERIAL_MAP_DIFFUSE, m_texture->m_Texture);
			m_flatModel->UpdateFlatUV(frameUV, frameUV + uvPerFrame, 0.0f, 1.0f);
			DrawModelEx(m_flatModel->GetModel(), finalPos, { 0, 1, 0 }, flatRotation, flatScaling, color);
			EndShaderMode();
			break;
		}

		// OBJECT_DRAW_FLAT
		if (m_hasPaletteAnim && g_paletteSystemReady)
		{
			// paletteLookup.fs already discards low-alpha index samples.
			Material& mat = m_flatModel->GetModel().materials[0];
			Shader prevShader = mat.shader;
			Texture prevSpecular = mat.maps[MATERIAL_MAP_SPECULAR].texture;
			BindPaletteMaterial(&mat, m_indexTexture);
			m_flatModel->UpdateFlatUV(0.0, 1.0, 0.0, 1.0);
			DrawModelEx(m_flatModel->GetModel(), finalPos, { 0, 1, 0 }, flatRotation, flatScaling, color);
			mat.shader = prevShader;
			SetMaterialTexture(&mat, MATERIAL_MAP_SPECULAR, prevSpecular);
		}
		else
		{
			// Same as billboards: discard transparent texels (roofs, floors, etc.).
			Texture2D diffuse = m_texture->m_Texture;
			Color drawColor = color;
			if (m_shape == kCaltropShape && m_frame == kCaltropFrame && m_texture->m_Image.data != nullptr)
			{
				const Texture2D ghost = CaltropWorldTexture(m_texture->m_Image);
				if (ghost.id > 0)
				{
					diffuse = ghost;
					drawColor = CaltropWorldTint(color);
				}
			}
			BeginShaderMode(g_alphaDiscard);
			SetMaterialTexture(&m_flatModel->GetModel().materials[0], MATERIAL_MAP_DIFFUSE, diffuse);
			m_flatModel->UpdateFlatUV(0.0, 1.0, 0.0, 1.0);
			DrawModelEx(m_flatModel->GetModel(), finalPos, { 0, 1, 0 }, flatRotation, flatScaling, drawColor);
			EndShaderMode();
		}
		break;
	}

	case ShapeDrawType::OBJECT_DRAW_BILLBOARD:
	{
		// Base placement, then per-shape/frame tweak (same m_TweakPos as meshes/flats).
		finalPos = pos;
		finalPos.x += .5f;
		finalPos.z += .5f;
		finalPos.y += m_Dims.y * .60f;
		finalPos = Vector3Add(finalPos, m_TweakPos);

		// Stored Rot is an offset. 0 is the default. The isometric facing (315°)
		// is added only here, so flats and meshes keep the number as written.
		const float billboardAngle = 315.0f + m_rotation;

		// W/H scale tweaks (D unused for upright billboards).
		const Vector2 billboardSize = {
			m_Dims.x * m_Scaling.x * scaling.x * instanceScale.x,
			m_Dims.y * m_Scaling.y * scaling.y * instanceScale.y
		};

		if (m_hasPaletteAnim && g_paletteSystemReady)
		{
			BeginShaderMode(g_paletteShader);
			BindPaletteShader();
			DrawBillboardPro(g_camera, m_indexTexture, Rectangle{ 0, 0, float(m_indexTexture.width), float(m_indexTexture.height) }, finalPos, Vector3{ 0, 1, 0 },
				billboardSize, Vector2{ 0, 0 }, billboardAngle, color);
			EndShaderMode();
		}
		else
		{
			BeginShaderMode(g_alphaDiscard);
			DrawBillboardPro(g_camera, m_texture->m_Texture, Rectangle{ 0, 0, float(m_texture->m_Texture.width), float(m_texture->m_Texture.height) }, finalPos, Vector3{ 0, 1, 0 },
				billboardSize, Vector2{ 0, 0 }, billboardAngle, color);
			EndShaderMode();
		}
		break;
	}

	case ShapeDrawType::OBJECT_DRAW_CUSTOM_MESH:
	case ShapeDrawType::OBJECT_DRAW_CUSTOM_MESH_DEFER:
	{
		// Most custom meshes ignore object angle (shape m_rotation only). Flag
		// cloth 222/232/248: yaw about FlagBone00 hinge (post-Decenter local);
		// mast 713 excluded.
		float yaw = m_rotation + instanceYaw;
		Vector3 drawPos = finalPos;
		const Vector3 meshScale = {
			m_Scaling.x * instanceScale.x,
			m_Scaling.y * instanceScale.y,
			m_Scaling.z * instanceScale.z
		};
		if (IsFlagClothShape(m_shape))
		{
			yaw += angle;
			drawPos = FlagHingeDrawPos(pos, finalPos, yaw, m_customMesh, meshScale);
		}

		if (m_customMesh->CanApplySkeletalAnimation())
		{
			const char* clip = (skeletalAnimName && skeletalAnimName[0] != '\0')
				? skeletalAnimName
				: "idle";
			if (IsFlagClothShape(m_shape))
			{
				// Wind-scaled idle ONLY for flag cloth — never other shapes.
				if (playSkeletalAnim)
				{
					const float animSpeed = g_WeatherSystem
						? g_WeatherSystem->FlagAnimSpeedScale()
						: 0.55f;
					m_customMesh->UpdateAnim("idle", animSpeed);
				}
				else
				{
					m_customMesh->SetAnimationFrame("idle", freezeFrame < 0 ? 0 : freezeFrame);
				}
			}
			else if (playSkeletalAnim)
			{
				m_customMesh->UpdateAnim(clip);
			}
			else
			{
				m_customMesh->SetAnimationFrame(clip, freezeFrame < 0 ? 0 : freezeFrame);
			}
		}
		Model& model = m_customMesh->GetModel();

		// Mesh spin turns the model in its own space for this draw only; every
		// pass below (fill, glass, outline) picks it up from model.transform.
		const Matrix unspunTransform = model.transform;
		if (HasSpin())
			model.transform = MatrixMultiply(GetSpinMatrix(model), model.transform);

		// Remap authored model PNG → palette index map so water/fire glisten via
		// the same runtime LUT as 2D flats (shape 719 trough, etc.).
		// Shape editor can disable m_modelPaletteCycle when remap looks wrong.
		const bool usePalette = EnsureModelPaletteIndexTexture();

		// Save material state so we can restore after palette bind / outline.
		struct MatBackup
		{
			Shader shader{};
			Texture2D diffuse{};
			//Texture2D specular{};
		};
		std::vector<MatBackup> matBackup;
		if (usePalette && model.materialCount > 0)
		{
			matBackup.resize(model.materialCount);
			for (int mi = 0; mi < model.materialCount; ++mi)
			{
				matBackup[mi].shader = model.materials[mi].shader;
				matBackup[mi].diffuse = model.materials[mi].maps[MATERIAL_MAP_DIFFUSE].texture;
				//matBackup[mi].specular = model.materials[mi].maps[MATERIAL_MAP_SPECULAR].texture;
				BindPaletteMaterial(&model.materials[mi], m_modelIndexTexture);
			}
		}

		auto restoreMaterials = [&]() {
			if (matBackup.empty())
				return;
			for (int mi = 0; mi < model.materialCount; ++mi)
			{
				model.materials[mi].shader = matBackup[mi].shader;
				SetMaterialTexture(&model.materials[mi], MATERIAL_MAP_DIFFUSE, matBackup[mi].diffuse);
				//SetMaterialTexture(&model.materials[mi], MATERIAL_MAP_SPECULAR, matBackup[mi].specular);
			}
		};

		const bool translucent =
			(m_shape >= 0 && m_shape < 1024 && g_objectDataTable[m_shape].m_isTranslucent);

		// glTF lamps/cases often mark glass via material baseColor alpha (<1), while
		// the texture itself stays opaque. Windows usually use texture alpha instead.
		auto materialHasGlassFactor = [](const Material& mat) {
			return mat.maps[MATERIAL_MAP_DIFFUSE].color.a < 250;
		};
		bool hasGlassFactorMat = false;
		for (int mi = 0; mi < model.materialCount; ++mi)
		{
			if (materialHasGlassFactor(model.materials[mi]))
			{
				hasGlassFactorMat = true;
				break;
			}
		}

		const bool useGlassPipeline =
			g_u7GlassShader.id > 0 && g_alphaDiscard.id > 0 &&
			(translucent || hasGlassFactorMat);

		auto setGlassUniforms = [&]() {
			if (g_u7GlassSaturationLoc >= 0)
			{
				float sat = kU7GlassSaturation;
				SetShaderValue(g_u7GlassShader, g_u7GlassSaturationLoc, &sat, SHADER_UNIFORM_FLOAT);
			}
			if (g_u7GlassCoverageLoc >= 0)
			{
				float cov = kU7GlassCoverage;
				SetShaderValue(g_u7GlassShader, g_u7GlassCoverageLoc, &cov, SHADER_UNIFORM_FLOAT);
			}
			if (g_u7GlassBrightnessLoc >= 0)
			{
				float bright = kU7GlassBrightness;
				SetShaderValue(g_u7GlassShader, g_u7GlassBrightnessLoc, &bright, SHADER_UNIFORM_FLOAT);
			}
		};

		// Model-space transform matching DrawModelEx(drawPos, +Y, yaw, meshScale).
		auto makeModelTransform = [&]() {
			Matrix matScale = MatrixScale(meshScale.x, meshScale.y, meshScale.z);
			Matrix matRotation = MatrixRotate(Vector3{ 0, 1, 0 }, yaw * DEG2RAD);
			Matrix matTranslation = MatrixTranslate(drawPos.x, drawPos.y, drawPos.z);
			Matrix local = MatrixMultiply(MatrixMultiply(matScale, matRotation), matTranslation);
			return MatrixMultiply(model.transform, local);
		};

		auto drawMeshFill = [&]() {
			if (!useGlassPipeline)
			{
				// Cutout meshes: discard empty texels so they write no depth and
				// blend nothing. Palette-bound materials keep the palette shader.
				const bool cutout = matBackup.empty() && g_alphaDiscard.id > 0 &&
					(IsBedCoverMesh(m_shape, m_frame) || IsGlassCounterMesh(m_shape, m_frame));
				std::vector<Shader> cutoutBackup;
				if (cutout)
				{
					cutoutBackup.resize(static_cast<size_t>(std::max(0, model.materialCount)));
					for (int mi = 0; mi < model.materialCount; ++mi)
					{
						cutoutBackup[static_cast<size_t>(mi)] = model.materials[mi].shader;
						model.materials[mi].shader = g_alphaDiscard;
					}
					if (g_alphaDiscardCutoffLoc >= 0)
					{
						float cutoff = 0.5f;
						SetShaderValue(g_alphaDiscard, g_alphaDiscardCutoffLoc, &cutoff, SHADER_UNIFORM_FLOAT);
					}
				}

				DrawModelEx(model, drawPos, { 0, 1, 0 }, yaw, meshScale, color);

				if (cutout)
				{
					for (int mi = 0; mi < model.materialCount; ++mi)
						model.materials[mi].shader = cutoutBackup[static_cast<size_t>(mi)];
				}
				restoreMaterials();
				return;
			}

			// Use authored albedo, not palette index map (alpha must be real).
			restoreMaterials();
			struct GlassBackup { Shader shader{}; };
			std::vector<GlassBackup> glassBackup(static_cast<size_t>(std::max(0, model.materialCount)));
			for (int mi = 0; mi < model.materialCount; ++mi)
				glassBackup[static_cast<size_t>(mi)].shader = model.materials[mi].shader;

			// DrawMesh has no tint arg — bake tile lighting into material RGB
			// (keep alpha so glass factor / coverage still work).
			auto tintMaterialLighting = [&](Material& mat) -> Color {
				const Color prev = mat.maps[MATERIAL_MAP_DIFFUSE].color;
				mat.maps[MATERIAL_MAP_DIFFUSE].color = Color{
					static_cast<unsigned char>((int)prev.r * color.r / 255),
					static_cast<unsigned char>((int)prev.g * color.g / 255),
					static_cast<unsigned char>((int)prev.b * color.b / 255),
					prev.a
				};
				return prev;
			};

			if (hasGlassFactorMat)
			{
				// Lamp / display-case style: separate glass materials (factor alpha).
				const Matrix transform = makeModelTransform();

				// Solid materials first (depth write on).
				for (int i = 0; i < model.meshCount; ++i)
				{
					const int mi = model.meshMaterial[i];
					if (mi < 0 || mi >= model.materialCount)
						continue;
					if (materialHasGlassFactor(model.materials[mi]))
						continue;
					model.materials[mi].shader = g_alphaDiscard;
					if (g_alphaDiscardCutoffLoc >= 0)
					{
						float solidCutoff = kU7GlassOpaqueCutoff;
						SetShaderValue(g_alphaDiscard, g_alphaDiscardCutoffLoc, &solidCutoff, SHADER_UNIFORM_FLOAT);
					}
					const Color prevCol = tintMaterialLighting(model.materials[mi]);
					DrawMesh(model.meshes[i], model.materials[mi], transform);
					model.materials[mi].maps[MATERIAL_MAP_DIFFUSE].color = prevCol;
				}

				// Glass materials: u7Glass tint (depth write off), same tile lighting.
				setGlassUniforms();
				rlDisableDepthMask();
				BeginBlendMode(BLEND_ALPHA);
				for (int i = 0; i < model.meshCount; ++i)
				{
					const int mi = model.meshMaterial[i];
					if (mi < 0 || mi >= model.materialCount)
						continue;
					if (!materialHasGlassFactor(model.materials[mi]))
						continue;
					model.materials[mi].shader = g_u7GlassShader;
					const Color prevCol = tintMaterialLighting(model.materials[mi]);
					DrawMesh(model.meshes[i], model.materials[mi], transform);
					model.materials[mi].maps[MATERIAL_MAP_DIFFUSE].color = prevCol;
				}
				EndBlendMode();
				rlEnableDepthMask();

				if (g_alphaDiscardCutoffLoc >= 0)
				{
					float defaultCutoff = 0.5f;
					SetShaderValue(g_alphaDiscard, g_alphaDiscardCutoffLoc, &defaultCutoff, SHADER_UNIFORM_FLOAT);
				}
			}
			else
			{
				// Window style: one material, glass is low/mid texture alpha.
				for (int mi = 0; mi < model.materialCount; ++mi)
					model.materials[mi].shader = g_alphaDiscard;
				if (g_alphaDiscardCutoffLoc >= 0)
				{
					float solidCutoff = kU7GlassOpaqueCutoff;
					SetShaderValue(g_alphaDiscard, g_alphaDiscardCutoffLoc, &solidCutoff, SHADER_UNIFORM_FLOAT);
				}
				DrawModelEx(model, drawPos, { 0, 1, 0 }, yaw, meshScale, color);
				if (g_alphaDiscardCutoffLoc >= 0)
				{
					float defaultCutoff = 0.5f;
					SetShaderValue(g_alphaDiscard, g_alphaDiscardCutoffLoc, &defaultCutoff, SHADER_UNIFORM_FLOAT);
				}

				for (int mi = 0; mi < model.materialCount; ++mi)
					model.materials[mi].shader = g_u7GlassShader;
				setGlassUniforms();
				rlDisableDepthMask();
				BeginBlendMode(BLEND_ALPHA);
				// Same cell lighting as the opaque pass (was WHITE — ignored night).
				DrawModelEx(model, drawPos, { 0, 1, 0 }, yaw, meshScale, color);
				EndBlendMode();
				rlEnableDepthMask();
			}

			for (int mi = 0; mi < model.materialCount; ++mi)
				model.materials[mi].shader = glassBackup[static_cast<size_t>(mi)].shader;
		};

		// F6 toggles screen-space post outlines vs legacy stencil inflate.
		if (m_meshOutline && !g_pixelated && !g_useScreenSpaceMeshOutline)
		{
			glClearStencil(0);
			glClear(GL_STENCIL_BUFFER_BIT);
			glEnable(GL_STENCIL_TEST);

			// Step 1: Draw the original model, mark stencil with 1
			glStencilFunc(GL_ALWAYS, 1, 0xFF);
			glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
			drawMeshFill();

			// Outline uses solid black — must not use palette index sampling.
			restoreMaterials();

			// Step 2: Draw the outline where stencil is not 1
			glStencilFunc(GL_NOTEQUAL, 1, 0xFF);
			glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);

			BoundingBox boundingBox = GetModelBoundingBox(model);
			Vector3 size = Vector3{
				fabsf(boundingBox.max.x - boundingBox.min.x),
				fabsf(boundingBox.max.y - boundingBox.min.y),
				fabsf(boundingBox.max.z - boundingBox.min.z) };
			size.x = std::max(size.x, 0.001f);
			size.y = std::max(size.y, 0.001f);
			size.z = std::max(size.z, 0.001f);
			Vector3 localCenter = Vector3{
				(boundingBox.min.x + boundingBox.max.x) / 2.0f,
				(boundingBox.min.y + boundingBox.max.y) / 2.0f,
				(boundingBox.min.z + boundingBox.max.z) / 2.0f };

			const float outlineThickness = 0.075f;
			Vector3 outlineScale = Vector3{
				meshScale.x + (outlineThickness / size.x) * 2.0f,
				meshScale.y + (outlineThickness / size.y) * 2.0f,
				meshScale.z + (outlineThickness / size.z) * 2.0f };

			Vector3 scaledCenter = Vector3{
				localCenter.x * meshScale.x,
				localCenter.y * meshScale.y,
				localCenter.z * meshScale.z };
			Vector3 outlineScaledCenter = Vector3{
				localCenter.x * outlineScale.x,
				localCenter.y * outlineScale.y,
				localCenter.z * outlineScale.z };
			Vector3 centerOffset = Vector3Subtract(scaledCenter, outlineScaledCenter);
			Vector3 outlinePos = Vector3Add(drawPos, centerOffset);

			glDepthMask(GL_FALSE);
			DrawModelEx(model, outlinePos, { 0, 1, 0 }, yaw, outlineScale, BLACK);
			glDepthMask(GL_TRUE);

			glDisable(GL_STENCIL_TEST);
		}
		else
		{
			// Screen-space mode: fill only; borders come from the ID post-pass.
			drawMeshFill();
		}
		model.transform = unspunTransform;
		break;
	}

	default:
	{
		break;
	}
	}
}

///////////////////////////////////////////////////////////////////////////
//  CLICKING ON WHAT IS DRAWN
//  Each test undoes the placement the matching case of Draw uses.
///////////////////////////////////////////////////////////////////////////

namespace
{
	// Below this the world shaders throw a pixel away (alphaDiscard's cutoff).
	constexpr int kSolidAlpha = 128;

	// `solid(x, y)` tells whether a pixel is drawn.
	template <typename Solid>
	bool SolidNear(int width, int height, float u, float v, int pad, Solid solid)
	{
		const int px = static_cast<int>(floorf(u * width));
		const int py = static_cast<int>(floorf(v * height));
		for (int y = std::max(0, py - pad); y <= std::min(height - 1, py + pad); ++y)
			for (int x = std::max(0, px - pad); x <= std::min(width - 1, px + pad); ++x)
				if (solid(x, y))
					return true;
		return false;
	}

	// Distance along the ray to a triangle, or a negative number. raylib's own test
	// gives up on very small triangles, and big models are often small ones scaled up.
	// `u` and `v` are how far along ab and ac the point is.
	float RayTriangle(const Vector3& origin, const Vector3& dir, const Vector3& a, const Vector3& b, const Vector3& c,
		float& u, float& v)
	{
		const Vector3 e1 = Vector3Subtract(b, a);
		const Vector3 e2 = Vector3Subtract(c, a);
		const Vector3 p = Vector3CrossProduct(dir, e2);
		const float det = Vector3DotProduct(e1, p);
		if (fabsf(det) < 1e-12f)
			return -1.0f;
		const float inv = 1.0f / det;
		const Vector3 t = Vector3Subtract(origin, a);
		u = Vector3DotProduct(t, p) * inv;
		if (u < 0.0f || u > 1.0f)
			return -1.0f;
		const Vector3 q = Vector3CrossProduct(t, e1);
		v = Vector3DotProduct(dir, q) * inv;
		if (v < 0.0f || u + v > 1.0f)
			return -1.0f;
		return Vector3DotProduct(e2, q) * inv;
	}

	bool RayMeetsBox(const Vector3& origin, const Vector3& dir, const BoundingBox& box)
	{
		const float o[3] = { origin.x, origin.y, origin.z };
		const float d[3] = { dir.x, dir.y, dir.z };
		const float lo[3] = { box.min.x, box.min.y, box.min.z };
		const float hi[3] = { box.max.x, box.max.y, box.max.z };
		float t0 = 0.0f;
		float t1 = 1e30f;
		for (int i = 0; i < 3; ++i)
		{
			if (fabsf(d[i]) < 1e-12f)
			{
				if (o[i] < lo[i] || o[i] > hi[i])
					return false;
				continue;
			}
			float a = (lo[i] - o[i]) / d[i];
			float b = (hi[i] - o[i]) / d[i];
			if (a > b)
				std::swap(a, b);
			t0 = std::max(t0, a);
			t1 = std::min(t1, b);
			if (t0 > t1)
				return false;
		}
		return true;
	}
}

bool ImageSolidAt(const Image& image, float u, float v, int pad)
{
	if (image.data == nullptr || image.width <= 0 || image.height <= 0)
		return true; // Nothing to look at: count the whole card.
	return SolidNear(image.width, image.height, u, v, pad,
		[&](int x, int y) { return GetImageColor(image, x, y).a >= kSolidAlpha; });
}

bool TextureSolidAt(const Texture& texture, float u, float v, int pad)
{
	struct Mask
	{
		int width = 0;
		int height = 0;
		std::vector<bool> solid;
	};
	static std::unordered_map<unsigned int, Mask> s_masks;

	if (texture.id == 0 || texture.width <= 0 || texture.height <= 0)
		return true;
	Mask& mask = s_masks[texture.id];
	if (mask.width != texture.width || mask.height != texture.height)
	{
		mask.width = texture.width;
		mask.height = texture.height;
		mask.solid.assign(static_cast<size_t>(texture.width) * texture.height, true);
		Image image = LoadImageFromTexture(texture);
		if (image.data != nullptr)
		{
			for (int y = 0; y < image.height; ++y)
				for (int x = 0; x < image.width; ++x)
					mask.solid[static_cast<size_t>(y) * image.width + x] = GetImageColor(image, x, y).a >= kSolidAlpha;
			UnloadImage(image);
		}
	}
	return SolidNear(mask.width, mask.height, u, v, pad,
		[&](int x, int y) { return mask.solid[static_cast<size_t>(y) * mask.width + x]; });
}

bool RayHitsBillboard(const Ray& ray, const Vector3& center, const Vector2& size, float rotation,
	int pictureWidth, int pictureHeight, float pad, float& distance, float& u, float& v)
{
	if (pictureWidth <= 0 || pictureHeight <= 0)
		return false;
	// raylib 5.0 draws the card size.x times the picture's width/height wide.
	const float width = size.x * static_cast<float>(pictureWidth) / static_cast<float>(pictureHeight);
	const float height = size.y;
	if (width <= 0.0f || height <= 0.0f)
		return false;

	const Matrix view = GetCameraMatrix(g_camera);
	const Vector3 right = Vector3Normalize(Vector3{ view.m0, view.m4, view.m8 });
	const Vector3 up{ 0, 1, 0 };
	const Vector3 normal = Vector3CrossProduct(right, up);
	const float along = Vector3DotProduct(ray.direction, normal);
	if (fabsf(along) < 1e-5f)
		return false;
	const float t = Vector3DotProduct(Vector3Subtract(center, ray.position), normal) / along;
	if (t < 0.0f)
		return false;

	const Vector3 hit = Vector3Subtract(Vector3Add(ray.position, Vector3Scale(ray.direction, t)), center);
	const float hx = Vector3DotProduct(hit, right);
	const float hy = hit.y;
	// The card is turned anticlockwise by `rotation`: turn the point back.
	const float turn = rotation * DEG2RAD;
	const float x = hx * cosf(turn) + hy * sinf(turn);
	const float y = -hx * sinf(turn) + hy * cosf(turn);
	if (fabsf(x) > width * 0.5f + pad || fabsf(y) > height * 0.5f + pad)
		return false;
	u = x / width + 0.5f;
	v = 0.5f - y / height;
	distance = t;
	return true;
}

bool ShapeData::RayHitsFlatModel(const Ray& ray, const Vector3& finalPos, float rotation, const Vector3& scale,
	int padPixels, float& distance) const
{
	if (scale.x <= 0.0f || scale.z <= 0.0f || fabsf(ray.direction.y) < 1e-5f)
		return false;
	const float t = (finalPos.y - ray.position.y) / ray.direction.y;
	if (t < 0.0f)
		return false;
	const float dx = ray.position.x + ray.direction.x * t - finalPos.x;
	const float dz = ray.position.z + ray.direction.z * t - finalPos.z;
	// DrawModelEx turns about +Y: x' = x cos + z sin, z' = -x sin + z cos. Undo it.
	const float turn = rotation * DEG2RAD;
	const float x = dx * cosf(turn) - dz * sinf(turn);
	const float z = dx * sinf(turn) + dz * cosf(turn);
	// flat.obj covers x [0, scale.x] and z [-scale.z, 0], the picture's top at -scale.z.
	const float u = x / scale.x;
	const float v = 1.0f + z / scale.z;
	const float pad = padPixels / 8.0f;
	if (u < -pad / scale.x || u > 1.0f + pad / scale.x || v < -pad / scale.z || v > 1.0f + pad / scale.z)
		return false;
	if (m_texture != nullptr && m_drawType != ShapeDrawType::OBJECT_DRAW_ANIMFLAT
		&& !ImageSolidAt(m_texture->m_Image, u, v, padPixels))
		return false;
	distance = t;
	return true;
}

bool ShapeData::RayHitsAsFlat(const Ray& ray, const Vector3& pos, bool centerOnPos, int padPixels, float& distance)
{
	// Same sizes and placement as DrawAsFlat.
	const Vector2 size = GetFlatSize();
	if (size.x <= 0.0f || size.y <= 0.0f)
		return false;
	const Vector3 savedDims = m_Dims;
	m_Dims = Vector3{ size.x, 0.0f, size.y };
	Vector3 finalPos{};
	Vector3 scale{};
	float rotation = 0.0f;
	if (centerOnPos)
		GetCenteredFlatTransform(pos, Vector3{ 1, 1, 1 }, finalPos, scale);
	else
		GetFlatDrawTransform(pos, 0.0f, Vector3{ 1, 1, 1 }, finalPos, scale, rotation);
	m_Dims = savedDims;
	return RayHitsFlatModel(ray, finalPos, rotation, scale, padPixels, distance);
}

bool ShapeData::RayHitsMesh(const Ray& ray, const Vector3& pos, const Vector3& instanceScale, float instanceYaw,
	float& distance)
{
	Model& model = m_customMesh->GetModel();

	// A skinned model's current pose is in animVertices.
	auto verticesOf = [](const Mesh& mesh) { return mesh.animVertices != nullptr ? mesh.animVertices : mesh.vertices; };

	if (m_pickMeshModel != &model)
	{
		bool any = false;
		for (int i = 0; i < model.meshCount; ++i)
		{
			if (model.meshes[i].vertices == nullptr)
				continue;
			const BoundingBox box = GetMeshBoundingBox(model.meshes[i]);
			m_pickMeshBox.min = any ? Vector3Min(m_pickMeshBox.min, box.min) : box.min;
			m_pickMeshBox.max = any ? Vector3Max(m_pickMeshBox.max, box.max) : box.max;
			any = true;
		}
		// Room for an animated model to move in.
		const Vector3 size = Vector3Subtract(m_pickMeshBox.max, m_pickMeshBox.min);
		const float room = std::max({ size.x, size.y, size.z }) * (m_customMesh->CanApplySkeletalAnimation() ? 0.5f : 0.01f);
		m_pickMeshBox.min = Vector3SubtractValue(m_pickMeshBox.min, room);
		m_pickMeshBox.max = Vector3AddValue(m_pickMeshBox.max, room);
		m_pickMeshModel = &model;
	}

	// The matrix DrawModelEx uses. The ray goes the other way, into the model's
	// own space; its direction isn't normalized there, so distances along it stay
	// world distances.
	const Vector3 scale{ m_Scaling.x * instanceScale.x, m_Scaling.y * instanceScale.y, m_Scaling.z * instanceScale.z };
	if (scale.x == 0.0f || scale.y == 0.0f || scale.z == 0.0f)
		return false;
	const Vector3 at = Vector3Add(pos, m_TweakPos);
	Matrix place = MatrixMultiply(
		MatrixMultiply(MatrixScale(scale.x, scale.y, scale.z),
			MatrixRotate(Vector3{ 0, 1, 0 }, (m_rotation + instanceYaw) * DEG2RAD)),
		MatrixTranslate(at.x, at.y, at.z));
	Matrix own = model.transform;
	if (HasSpin())
		own = MatrixMultiply(GetSpinMatrix(model), own);
	const Matrix back = MatrixInvert(MatrixMultiply(own, place));
	const Vector3 origin = Vector3Transform(ray.position, back);
	const Vector3 dir = Vector3Subtract(Vector3Transform(Vector3Add(ray.position, ray.direction), back), origin);
	if (!RayMeetsBox(origin, dir, m_pickMeshBox))
		return false;

	// These have clear texels that show what is behind them: a click goes through too.
	const bool cutout = IsGlassCounterMesh(m_shape, m_frame) || IsBedCoverMesh(m_shape, m_frame);

	float best = -1.0f;
	for (int i = 0; i < model.meshCount; ++i)
	{
		const Mesh& mesh = model.meshes[i];
		const float* vertices = verticesOf(mesh);
		if (vertices == nullptr)
			continue;
		auto index = [&](int n) { return mesh.indices != nullptr ? static_cast<int>(mesh.indices[n]) : n; };
		auto vertex = [&](int n) {
			const int k = index(n);
			return Vector3{ vertices[k * 3], vertices[k * 3 + 1], vertices[k * 3 + 2] };
		};
		auto isClear = [&](int n, float u, float v) {
			if (!cutout || mesh.texcoords == nullptr || model.meshMaterial == nullptr)
				return false;
			const float* a = &mesh.texcoords[index(n * 3) * 2];
			const float* b = &mesh.texcoords[index(n * 3 + 1) * 2];
			const float* c = &mesh.texcoords[index(n * 3 + 2) * 2];
			const float tx = a[0] + (b[0] - a[0]) * u + (c[0] - a[0]) * v;
			const float ty = a[1] + (b[1] - a[1]) * u + (c[1] - a[1]) * v;
			const Texture& texture = model.materials[model.meshMaterial[i]].maps[MATERIAL_MAP_DIFFUSE].texture;
			return !TextureSolidAt(texture, tx - floorf(tx), ty - floorf(ty));
		};
		for (int n = 0; n < mesh.triangleCount; ++n)
		{
			float u = 0.0f;
			float v = 0.0f;
			const float t = RayTriangle(origin, dir, vertex(n * 3), vertex(n * 3 + 1), vertex(n * 3 + 2), u, v);
			if (t > 0.0f && (best < 0.0f || t < best) && !isClear(n, u, v))
				best = t;
		}
	}
	if (best < 0.0f)
		return false;
	distance = best;
	return true;
}

bool ShapeData::RayHitsDrawn(const Ray& ray, const Vector3& pos, float angle, const Vector3& instanceScale,
	float instanceYaw, const BoundingBox& box, float& distance)
{
	if (!m_isValid)
		return false;

	switch (m_drawType)
	{
	case ShapeDrawType::OBJECT_DRAW_ANIMFLAT:
	case ShapeDrawType::OBJECT_DRAW_FLAT:
	{
		Vector3 finalPos{};
		Vector3 scale{};
		float rotation = 0.0f;
		GetFlatDrawTransform(pos, angle + instanceYaw, instanceScale, finalPos, scale, rotation);
		return RayHitsFlatModel(ray, finalPos, rotation, scale, 0, distance);
	}

	case ShapeDrawType::OBJECT_DRAW_BILLBOARD:
	{
		if (m_texture == nullptr)
			return false;
		Vector3 center = Vector3Add(pos, m_TweakPos);
		center.x += 0.5f;
		center.y += m_Dims.y * 0.60f;
		center.z += 0.5f;
		const Vector2 size{ m_Dims.x * m_Scaling.x * instanceScale.x, m_Dims.y * m_Scaling.y * instanceScale.y };
		float u = 0.0f;
		float v = 0.0f;
		return RayHitsBillboard(ray, center, size, 315.0f + m_rotation,
				m_texture->m_Texture.width, m_texture->m_Texture.height, 0.0f, distance, u, v)
			&& ImageSolidAt(m_texture->m_Image, u, v);
	}

	case ShapeDrawType::OBJECT_DRAW_CUSTOM_MESH:
	case ShapeDrawType::OBJECT_DRAW_CUSTOM_MESH_DEFER:
		if (m_customMesh != nullptr && !IsFlagClothShape(m_shape))
			return RayHitsMesh(ray, pos, instanceScale, instanceYaw, distance);
		break;

	case ShapeDrawType::OBJECT_DRAW_CUBOID:
		break;

	default:
		return false;
	}

	const RayCollision hit = GetRayCollisionBox(ray, box);
	if (!hit.hit)
		return false;
	distance = hit.distance;
	return true;
}

void ShapeData::SetTextureForMeshFromSideData(CuboidSides side)
{
	switch (m_sideTextures[static_cast<int>(side)])
	{
	case CuboidTexture::CUBOID_INVALID:
	{
		return;
	}
	case CuboidTexture::CUBOID_DRAW_TOP:
	case CuboidTexture::CUBOID_DRAW_FRONT:
	case CuboidTexture::CUBOID_DRAW_RIGHT:
	case CuboidTexture::CUBOID_DRAW_TOP_INVERTED:
	case CuboidTexture::CUBOID_DRAW_FRONT_INVERTED:
	case CuboidTexture::CUBOID_DRAW_RIGHT_INVERTED:
	case CuboidTexture::CUBOID_DRAW_BLACK:
	{
		SetMaterialTexture(&g_CuboidModel.get()->materials[0], MATERIAL_MAP_DIFFUSE, m_cuboidTexture->m_Texture);
		break;
	}
	}
}

void ShapeData::BuildCuboidMesh()
{
	if (g_CuboidModel != nullptr)
		return;

	Mesh mesh = { 0 };
	mesh.triangleCount = 12;
	mesh.vertexCount = mesh.triangleCount * 3;
	mesh.vertices = (float*)MemAlloc(mesh.vertexCount * 3 * sizeof(float));
	mesh.texcoords = (float*)MemAlloc(mesh.vertexCount * 2 * sizeof(float));
	mesh.normals = (float*)MemAlloc(mesh.vertexCount * 3 * sizeof(float));

	mesh.colors = (unsigned char*)MemAlloc(mesh.vertexCount * 4 * sizeof(unsigned char));
	mesh.animNormals = nullptr;
	mesh.animVertices = nullptr;
	mesh.boneIds = nullptr;
	mesh.boneWeights = nullptr;
	mesh.tangents = nullptr;
	mesh.indices = nullptr;
	mesh.texcoords2 = nullptr;
	//  Vertices

	//  Top
	int vertexCount = 0;
	mesh.vertices[vertexCount + 0] = 0; mesh.vertices[vertexCount + 1] = 1;	mesh.vertices[vertexCount + 2] = 0;
	mesh.vertices[vertexCount + 3] = 1; mesh.vertices[vertexCount + 4] = 1;	mesh.vertices[vertexCount + 5] = 0;
	mesh.vertices[vertexCount + 6] = 0; mesh.vertices[vertexCount + 7] = 1;	mesh.vertices[vertexCount + 8] = 1;
	mesh.vertices[vertexCount + 9] = 1; mesh.vertices[vertexCount + 10] = 1;	mesh.vertices[vertexCount + 11] = 1;
	mesh.vertices[vertexCount + 12] = 0; mesh.vertices[vertexCount + 13] = 1;	mesh.vertices[vertexCount + 14] = 1;
	mesh.vertices[vertexCount + 15] = 1; mesh.vertices[vertexCount + 16] = 1;	mesh.vertices[vertexCount + 17] = 0;

	//  Front
	vertexCount = 18;
	mesh.vertices[vertexCount + 0] = 0; mesh.vertices[vertexCount + 1] = 1;	mesh.vertices[vertexCount + 2] = 1;
	mesh.vertices[vertexCount + 3] = 1; mesh.vertices[vertexCount + 4] = 1;	mesh.vertices[vertexCount + 5] = 1;
	mesh.vertices[vertexCount + 6] = 0; mesh.vertices[vertexCount + 7] = 0;	mesh.vertices[vertexCount + 8] = 1;
	mesh.vertices[vertexCount + 9] = 1; mesh.vertices[vertexCount + 10] = 0;	mesh.vertices[vertexCount + 11] = 1;
	mesh.vertices[vertexCount + 12] = 0; mesh.vertices[vertexCount + 13] = 0;	mesh.vertices[vertexCount + 14] = 1;
	mesh.vertices[vertexCount + 15] = 1; mesh.vertices[vertexCount + 16] = 1;	mesh.vertices[vertexCount + 17] = 1;

	//  Right
	vertexCount = 36;
	mesh.vertices[vertexCount + 0] = 1; mesh.vertices[vertexCount + 1] = 1;	mesh.vertices[vertexCount + 2] = 1;
	mesh.vertices[vertexCount + 3] = 1; mesh.vertices[vertexCount + 4] = 1;	mesh.vertices[vertexCount + 5] = 0;
	mesh.vertices[vertexCount + 6] = 1; mesh.vertices[vertexCount + 7] = 0;	mesh.vertices[vertexCount + 8] = 1;
	mesh.vertices[vertexCount + 9] = 1; mesh.vertices[vertexCount + 10] = 0;	mesh.vertices[vertexCount + 11] = 0;
	mesh.vertices[vertexCount + 12] = 1; mesh.vertices[vertexCount + 13] = 0;	mesh.vertices[vertexCount + 14] = 1;
	mesh.vertices[vertexCount + 15] = 1; mesh.vertices[vertexCount + 16] = 1;	mesh.vertices[vertexCount + 17] = 0;

	//  Bottom
	vertexCount = 54;
	mesh.vertices[vertexCount + 0] = 0; mesh.vertices[vertexCount + 1] = 0;	mesh.vertices[vertexCount + 2] = 0;
	mesh.vertices[vertexCount + 3] = 1; mesh.vertices[vertexCount + 4] = 0;	mesh.vertices[vertexCount + 5] = 0;
	mesh.vertices[vertexCount + 6] = 0; mesh.vertices[vertexCount + 7] = 0;	mesh.vertices[vertexCount + 8] = 1;
	mesh.vertices[vertexCount + 9] = 1; mesh.vertices[vertexCount + 10] = 0;	mesh.vertices[vertexCount + 11] = 1;
	mesh.vertices[vertexCount + 12] = 0; mesh.vertices[vertexCount + 13] = 0;	mesh.vertices[vertexCount + 14] = 1;
	mesh.vertices[vertexCount + 15] = 1; mesh.vertices[vertexCount + 16] = 0;	mesh.vertices[vertexCount + 17] = 0;

	////  Back
	vertexCount = 72;
	mesh.vertices[vertexCount + 0] = 1; mesh.vertices[vertexCount + 1] = 1;	mesh.vertices[vertexCount + 2] = 0;
	mesh.vertices[vertexCount + 3] = 0; mesh.vertices[vertexCount + 4] = 1;	mesh.vertices[vertexCount + 5] = 0;
	mesh.vertices[vertexCount + 6] = 1; mesh.vertices[vertexCount + 7] = 0;	mesh.vertices[vertexCount + 8] = 0;
	mesh.vertices[vertexCount + 9] = 0; mesh.vertices[vertexCount + 10] = 0;	mesh.vertices[vertexCount + 11] = 0;
	mesh.vertices[vertexCount + 12] = 1; mesh.vertices[vertexCount + 13] = 0;	mesh.vertices[vertexCount + 14] = 0;
	mesh.vertices[vertexCount + 15] = 0; mesh.vertices[vertexCount + 16] = 1;	mesh.vertices[vertexCount + 17] = 0;

	//  Left
	vertexCount = 90;
	mesh.vertices[vertexCount + 0] = 0; mesh.vertices[vertexCount + 1] = 1;	mesh.vertices[vertexCount + 2] = 0;
	mesh.vertices[vertexCount + 3] = 0; mesh.vertices[vertexCount + 4] = 1;	mesh.vertices[vertexCount + 5] = 1;
	mesh.vertices[vertexCount + 6] = 0; mesh.vertices[vertexCount + 7] = 0;	mesh.vertices[vertexCount + 8] = 0;
	mesh.vertices[vertexCount + 9] = 0; mesh.vertices[vertexCount + 10] = 0;	mesh.vertices[vertexCount + 11] = 1;
	mesh.vertices[vertexCount + 12] = 0; mesh.vertices[vertexCount + 13] = 0;	mesh.vertices[vertexCount + 14] = 0;
	mesh.vertices[vertexCount + 15] = 0; mesh.vertices[vertexCount + 16] = 1;	mesh.vertices[vertexCount + 17] = 1;

	//  Normals
	for (int i = 0; i < 36; ++i)
	{
		int start = i * 3;
		mesh.normals[start] = 0;
		mesh.normals[start + 1] = 1;
		mesh.normals[start + 2] = 0;
	}

	//  Colors
	for (int i = 0; i < 6; ++i) // faces
	{
		for (int j = 0; j < 6; ++j) // verts
		{
			int start = ((i * 6) + j) * 4;
			mesh.colors[start] = WHITE.r;
			mesh.colors[start + 1] = WHITE.g;
			mesh.colors[start + 2] = WHITE.b;
			mesh.colors[start + 3] = WHITE.a;
			continue;

			switch (i)
			{
			case 0: // Top
			{
				int start = ((i * 6) + j) * 4;
				mesh.colors[start] = RED.r;
				mesh.colors[start + 1] = RED.g;
				mesh.colors[start + 2] = RED.b;
				mesh.colors[start + 3] = RED.a;
				break;
			}
			case 1: // Front
			{
				int start = ((i * 6) + j) * 4;
				mesh.colors[start] = GREEN.r;
				mesh.colors[start + 1] = GREEN.g;
				mesh.colors[start + 2] = GREEN.b;
				mesh.colors[start + 3] = GREEN.a;
				break;
			}

			case 2: // Right
			{
				int start = ((i * 6) + j) * 4;
				mesh.colors[start] = BLUE.r;
				mesh.colors[start + 1] = BLUE.g;
				mesh.colors[start + 2] = BLUE.b;
				mesh.colors[start + 3] = BLUE.a;
				break;
			}

			case 3: // Bottom
			{
				int start = ((i * 6) + j) * 4;
				mesh.colors[start] = YELLOW.r;
				mesh.colors[start + 1] = YELLOW.g;
				mesh.colors[start + 2] = YELLOW.b;
				mesh.colors[start + 3] = YELLOW.a;
				break;
			}

			case 4: // Back
			{
				int start = ((i * 6) + j) * 4;
				mesh.colors[start] = PURPLE.r;
				mesh.colors[start + 1] = PURPLE.g;
				mesh.colors[start + 2] = PURPLE.b;
				mesh.colors[start + 3] = PURPLE.a;
				break;
			}

			case 5: // Left
			{
				int start = ((i * 6) + j) * 4;
				mesh.colors[start] = ORANGE.r;
				mesh.colors[start + 1] = ORANGE.g;
				mesh.colors[start + 2] = ORANGE.b;
				mesh.colors[start + 3] = ORANGE.a;
				break;
			}

			}
		}
	}

	//  Texture Coords
	for (int i = 0; i < 6; ++i)
	{
		int start = i * 12;
		mesh.texcoords[start] = 0; mesh.texcoords[start + 1] = 0;
		mesh.texcoords[start + 2] = 1; mesh.texcoords[start + 3] = 0;
		mesh.texcoords[start + 4] = 0; mesh.texcoords[start + 5] = 1;
		mesh.texcoords[start + 6] = 1; mesh.texcoords[start + 7] = 1;
		mesh.texcoords[start + 8] = 0; mesh.texcoords[start + 9] = 1;
		mesh.texcoords[start + 10] = 1; mesh.texcoords[start + 11] = 0;
	}

	UploadMesh(&mesh, false);

	g_CuboidModel = make_unique<Model>(LoadModelFromMesh(mesh));
    g_CuboidModel.get()->materials[0].shader = g_cuboidShader;
}
