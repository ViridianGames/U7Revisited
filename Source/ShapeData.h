///////////////////////////////////////////////////////////////////////////
//
// Name:     SHAPEDATA.H
// Author:   Anthony Salter
// Date:     3/2/2024
// Purpose:  Defines the drawing data for each shape and can be modified
//				 and serialized/deserialized.
///////////////////////////////////////////////////////////////////////////

#ifndef _SHAPEDATA_H_
#define _SHAPEDATA_H_

#include <vector>
#include "Geist/RaylibModel.h"

struct Texture;

struct coords;

constexpr const char* ShapeDrawTypeStrings[5] = {"Bboard", "Cuboid", "Flat", "Mesh", "Character"};

enum class CuboidTexture
{
	CUBOID_DONT_DRAW = 0,
	CUBOID_DRAW_TOP,
	CUBOID_DRAW_FRONT,
	CUBOID_DRAW_RIGHT,
	CUBOID_DRAW_TOP_INVERTED,
	CUBOID_DRAW_FRONT_INVERTED,
	CUBOID_DRAW_RIGHT_INVERTED,
	// 7 is unused in shapetable.dat. 8 stays CUBOID_INVALID (saved on many frames).
	CUBOID_DRAW_BLACK = 7,
	CUBOID_INVALID = 8,
	CUBOID_DRAW_LAST = 9,
};

enum class ShapeDrawType
{
	OBJECT_DRAW_BILLBOARD = 0,
	OBJECT_DRAW_CUBOID,
	OBJECT_DRAW_FLAT,
	OBJECT_DRAW_CUSTOM_MESH,
	OBJECT_DRAW_CUSTOM_MESH_DEFER,
	OBJECT_DRAW_ANIMFLAT,
	OBJECT_DRAW_DONT_DRAW,
	//OBJECT_DRAW_UPRIGHTFLAT,
	OBJECT_DRAW_LAST
};

enum class CuboidSides
{
	CUBOID_TOP = 0,
	CUBOID_FRONT,
	CUBOID_RIGHT,
	CUBOID_BOTTOM,
	CUBOID_BACK,
	CUBOID_LEFT,
	CUBOID_LAST
};

// Clicks test the picture, not its rectangle. (u, v) runs 0..1 from the picture's
// top left; `pad` counts a solid pixel this many pixels away as a hit too.
bool ImageSolidAt(const Image& image, float u, float v, int pad = 0);
// The same for a picture that is only on the graphics card. Its solid pixels are
// read back once, the first time it is asked for.
bool TextureSolidAt(const Texture& texture, float u, float v, int pad = 0);

// Where a ray crosses a card drawn by raylib 5.0's DrawBillboardPro (up = +Y,
// origin 0,0). False if it misses the card by more than `pad` tiles.
bool RayHitsBillboard(const Ray& ray, const Vector3& center, const Vector2& size, float rotation,
	int pictureWidth, int pictureHeight, float pad, float& distance, float& u, float& v);

class ShapeData
{
public:
	ShapeData();
	~ShapeData()
	{
		m_palettePixels.clear();
		if (m_indexTexture.id > 0)
		{
			UnloadTexture(m_indexTexture);
			m_indexTexture = { 0 };
		}
		if (m_modelIndexTexture.id > 0)
		{
			UnloadTexture(m_modelIndexTexture);
			m_modelIndexTexture = { 0 };
		}
	}

	void Init(int shape, int frame, bool shouldreset = true);

	void SetupDrawTypes();
	void UpdateTextures();

	// Image the cuboid face rects are cut from. A loaded custom texture wins;
	// otherwise this is the shape/frame sprite.
	ModTexture* GetCuboidSource();
	Texture* GetCuboidSourceTexture();

	// Empty path restores the sprite and clamps the face rects to it.
	// A loaded texture sets each face to the footprint in that direction, 8 pixels
	// per tile, from the texture origin. A 1x5x1 is top 8x8, front 8x40, right 40x8.
	// Returns false when a non-empty path cannot be loaded (the previous path stays).
	bool SetCuboidTexturePath(const std::string& path);
	bool LoadCuboidSource();
	void RebuildCuboidAtlas();

	void Serialize(std::ofstream& outputStream );
	void Deserialize(std::ifstream& inputStream);

	// playSkeletalAnim: when false, custom meshes hold freezeFrame of skeletalAnimName
	// (use-while-busy rest pose / Triples stop / extinguish end). Default true loops.
	// skeletalAnimName: null or empty → "idle". Used for Extinguish-armatureAction one-shots.
	// cuboidFaceLights: optional 6 tints (TOP,FRONT,RIGHT,BOTTOM,BACK,LEFT). When null,
	// all cuboid faces use `color`.
	// instanceScale / instanceYaw: per-object tweaks from the Object Editor
	// (U7Object::m_instanceScale / m_instanceYaw). Identity draws as before.
	// Yaw turns cuboids about their footprint center, meshes about their
	// origin and flats about their corner; billboards always face the camera.
	void Draw(const Vector3& pos, float angle, Color color = Color{ 255, 255, 255, 255 },
		Vector3 scaling = Vector3{ 1, 1, 1 }, bool playSkeletalAnim = true, int freezeFrame = 0,
		const Color* cuboidFaceLights = nullptr, const char* skeletalAnimName = nullptr,
		Vector3 instanceScale = Vector3{ 1, 1, 1 }, float instanceYaw = 0.0f);

	// Draw this shape's texture as a ground flat regardless of m_drawType
	// (dead NPC/monster corpses lie on the ground).
	// centerOnPos: quad centered on pos, yaw 0. Sleep/KO billboards use this
	// so the cel sits in the middle of the box. The 315° billboard facing is
	// applied only by the billboard draw.
	void DrawAsFlat(const Vector3& pos, Color color = Color{ 255, 255, 255, 255 },
		Vector3 scaling = Vector3{ 1, 1, 1 }, bool centerOnPos = false);

	// Lay this frame flat, centred on `center`, turned `yawDegrees` about the
	// vertical axis. 0 lies it as DrawAsFlat does (top of the image to the
	// north); 90 turns the top to the west, 180 to the south.
	void DrawAsFlatTurned(const Vector3& center, float yawDegrees,
		Color color = Color{ 255, 255, 255, 255 });

	// Does a ray hit what Draw shows for the same placement? Pictures count only
	// where they are solid, and models by their triangles. `box` stands in for
	// what is drawn as a plain box anyway (cuboids) or moves too freely (flags).
	bool RayHitsDrawn(const Ray& ray, const Vector3& pos, float angle, const Vector3& instanceScale,
		float instanceYaw, const BoundingBox& box, float& distance);
	// The same for DrawAsFlat. `padPixels` as in ImageSolidAt.
	bool RayHitsAsFlat(const Ray& ray, const Vector3& pos, bool centerOnPos, int padPixels, float& distance);

	// Size of this frame laid flat, in tiles: x = image width, y = image height.
	Vector2 GetFlatSize() const;

	// World box of this frame's custom mesh drawn at `pos` (offset, turn and
	// scale applied as Draw applies them). False for other draw types.
	bool GetMeshWorldBounds(const Vector3& pos, BoundingBox& out);

	// World AABB matching DrawAsFlat coverage (texture dims + hotspot + scale re-anchor).
	// height is the pick-box thickness in Y (flats are visually coplanar with the ground).
	BoundingBox GetAsFlatBoundingBox(const Vector3& pos, float height = 0.15f,
		Vector3 scaling = Vector3{ 1, 1, 1 }, bool centerOnPos = false);

	// Flat object-ID draw for the screen-space outline mask pass (custom meshes only).
	void DrawMeshId(const Vector3& pos, float angle, Color idColor, Vector3 scaling = Vector3{ 1, 1, 1 },
		float instanceYaw = 0.0f);

	// Mark flat sprite coverage in the ID mask (rgb=0, a=128 sentinel) after mesh
	// ID writes. Outline ignores mesh↔flat edges; flats keep their baked U7 borders.
	void DrawFlatIdClear(const Vector3& pos, float angle, Vector3 scaling = Vector3{ 1, 1, 1 });

	// 2D inventory / gump icon (screen-space). Uses palette index + runtime LUT when
	// the shape has glisten pixels so gems/fire/water cycle like world flats/models.
	void DrawInventoryIcon(int x, int y, Color tint = Color{ 255, 255, 255, 255 });

	// Flat mesh origin for DrawModelEx so texture top-left stays hotspot-stable across frames.
	Vector3 GetFlatModelPosition(const Vector3& objectPos) const;

	// Final flat DrawModelEx transform: hotspot placement + scaling re-anchor.
	void GetFlatDrawTransform(const Vector3& pos, float angle, Vector3 scaling,
	                          Vector3& outPos, Vector3& outScale, float& outRotation) const;

	// Ground quad centered on pos. Yaw stays 0 so the cel matches its AABB.
	void GetCenteredFlatTransform(const Vector3& pos, Vector3 scaling,
	                              Vector3& outPos, Vector3& outScale) const;

	bool IsValid() { return m_isValid; }
	void SetPixelOffset(int offsetX, int offsetY);
	void CaptureSpecialPaletteReferences(int posX, int posY, int paletteRef);
	void CreateDefaultTexture();

	void SetDefaultTexture(Image image);
	void SetIndexTexture(Image indexImage);
	bool HasPaletteAnimation() const { return m_hasPaletteAnim; }
	// Flat or animflat art the flatLit shaders can draw (lit per terrain tile).
	bool CanDrawCellLitFlat() const;
	Texture2D* GetIndexTexture() { return m_hasPaletteAnim ? &m_indexTexture : nullptr; }

	Image GetDefaultTextureImage() { return m_texture->m_Image; }
	void SetupTextures();
	Texture* GetTexture() { return &m_texture->m_Texture; }
	Texture* GetCuboidTexture() { return &m_cuboidTexture->m_Texture; }

	void SetDrawType(ShapeDrawType drawType) { m_drawType = drawType; }
	ShapeDrawType GetDrawType() { return m_drawType; }

	void SafeAndSane();
	void ResetTopTextureRect();
	void ResetFrontTextureRect();
	void ResetRightTextureRect();

	int GetShape() { return m_shape; }
	int GetFrame() { return m_frame; }

	CuboidTexture GetTextureForSide(CuboidSides side) { return m_sideTextures[static_cast<int>(side)]; }
	void SetTextureForMeshFromSideData(CuboidSides side);
	void SetTextureForSide(CuboidSides side, CuboidTexture texture) { m_sideTextures[static_cast<int>(side)] = texture; }
	void UpdateTextureCoordinates();
	void BuildCuboidMesh();

	// In original pixels
	Rectangle m_topTextureRect;
	Rectangle m_frontTextureRect;
	Rectangle m_rightTextureRect;

	// U7 frame hotspot extents (pixels from origin toward left/above of the bitmap).
	// Stored as passed from SHAPES.VGA (xleft / yabove); bake path uses +1 via m_pixelOffset*.
	int m_xleft = 0;
	int m_yabove = 0;
	int m_pixelOffsetX = 0;
	int m_pixelOffsetY = 0;
	bool m_hasHotspot = false;
	// Sparse list of glisten/cycle pixels 224-243 (terrain/cuboid CPU recolor); full index map is m_indexTexture
	std::vector<std::tuple<int, int, int>> m_palettePixels;

	bool m_isValid;

	int m_shape;
	int m_frame;
	int m_numFrames;

	int m_pointerShape;
	int m_pointerFrame;
	bool m_useShapePointer;

	ShapeDrawType m_drawType;

	Vector3 m_Dims;

	Vector3 m_TweakPos;

	Vector3 m_Scaling;

	Vector3 m_CenterPoint;

	float m_rotation;

	//  Texture for billboard/flat mode; base texture for cuboid mode
	std::unique_ptr<ModTexture> m_texture;
	std::unique_ptr<ModTexture> m_cuboidTexture;

	// Palette-index map (R = index, A = opacity) for GPU palette animation (2D flats/billboards)
	Texture2D m_indexTexture = { 0 };
	bool m_hasPaletteAnim = false;

	// Same idea for CUSTOM_MESH diffuse atlases (e.g. water trough): RGB PNG remapped to
	// palette indices so g_runtimePalette glisten (224-243) animates on the model.
	// Shape editor can disable per shape/frame when nearest-index remap looks wrong.
	Texture2D m_modelIndexTexture = { 0 };
	bool m_hasModelPaletteAnim = false;
	bool m_modelPaletteIndexAttempted = false;
	bool m_modelPaletteCycle = true; // false = always use baked RGB mesh texture

	// Build m_modelIndexTexture from the mesh's .png (if it contains glisten indices).
	bool EnsureModelPaletteIndexTexture();
	void ResetModelPaletteIndexCache();

	std::vector<coords> m_topFaceMods;
	std::vector<coords> m_frontFaceMods;
	std::vector<coords> m_rightFaceMods;

	std::unordered_map<CuboidSides, Vector3> m_faceCenterPoints;

	CuboidTexture m_sideTextures[static_cast<int>(CuboidSides::CUBOID_LAST)];

	std::string m_customMeshName;

	RaylibModel* m_customMesh = nullptr;

	bool m_meshOutline = true;

	// Mesh spin: each axis (X, Y, Z) can turn on its own, in degrees per second
	// (negative turns the other way). It turns around the center of the mesh,
	// in the game and in the shape editor. Saved as an optional "spin:" token.
	static constexpr float kDefaultSpinSpeed = 90.0f;
	bool m_spinEnabled[3] = { false, false, false };
	float m_spinSpeed[3] = { kDefaultSpinSpeed, kDefaultSpinSpeed, kDefaultSpinSpeed };

	bool HasSpin() const;
	// The spin for this moment, in the mesh's own space (applied before model.transform).
	Matrix GetSpinMatrix(const Model& model);
	// "spin:<on>,<speed>,<on>,<speed>,<on>,<speed>" for X, Y, Z.
	std::string SpinToken() const;
	void ParseSpinToken(const std::string& token);

	// Ray against the model as Draw places it.
	bool RayHitsMesh(const Ray& ray, const Vector3& pos, const Vector3& instanceScale, float instanceYaw,
		float& distance);
	// Ray against flat.obj placed and turned as DrawFlatModel does.
	bool RayHitsFlatModel(const Ray& ray, const Vector3& finalPos, float rotation, const Vector3& scale,
		int padPixels, float& distance) const;
	BoundingBox m_pickMeshBox = { { 0, 0, 0 }, { 0, 0, 0 } }; // the model's own space
	const Model* m_pickMeshModel = nullptr;                   // the model m_pickMeshBox was measured from

	Vector3 m_spinCenter = { 0, 0, 0 };
	const Model* m_spinCenterModel = nullptr; // the model m_spinCenter was measured from

	std::string m_luaScript;

	// Optional cuboid face source. Empty means the shape/frame sprite.
	// Stored as one shapetable token after modelPaletteCycle, relative to Redist
	// (for example Models/3dmodels/dirtwall.png).
	std::string m_cuboidTexturePath;
	std::unique_ptr<ModTexture> m_cuboidSourceTexture;

	RaylibModel* m_flatModel = nullptr;
	// Draw m_flatModel with this frame's texture (palette-animated or RGB).
	void DrawFlatModel(const Vector3& finalPos, float rotation, const Vector3& scale, Color color);
	RaylibModel* m_uprightFlatModel = nullptr;

};

#endif