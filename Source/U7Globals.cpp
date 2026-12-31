#include "U7Globals.h"
#include "U7SpriteEffects.h"
#include "U7Object.h"
#include "WeatherSystem.h"
#include "Geist/Engine.h"
#include "Geist/Gui.h"
#include "Geist/Logging.h"
#include "Geist/ResourceManager.h"
#include "Geist/ScriptingSystem.h"
#include "ConversationState.h"
#include "PathfindingSystem.h"
#include "RoofMeshes.h"
#include "CombatState.h"
#include "CombatMode.h"
#include "MainState.h"
#include "PerfTelemetry.h"
#include "SoundSystem.h"
#include "lua.hpp"
#include "../ThirdParty/raylib/include/rlgl.h"
#include "../ThirdParty/nlohmann/json.hpp"
#include <algorithm>
#include <fstream>
#include <sstream>
#include <iterator>
#include <utility>
#include <iomanip>
#include <iostream>
#include <cassert>
#include <mutex>
#include <vector>
#include <functional>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <cmath>
#include <cstring>
#include <cctype>
#include <cstdint>
#include <random>

#include "InputSystem.h"
#include "raylib.h"
#include "rlgl.h"
#include "glad.h"
#include "VRSystem.h"
#include <cstdio>
using namespace std;

std::string BuildU7SfxPath(int soundId)
{
	string bank = "mt32";
	if (g_Engine)
	{
		const string configured = g_Engine->m_EngineConfig.GetString("sfx_bank");
		if (!configured.empty())
		{
			bank = configured;
		}
	}

	char path[128];
	snprintf(path, sizeof(path), "Audio/SFX/%s/U7BG_SFX_%s_%03d.wav", bank.c_str(), bank.c_str(), soundId);
	return path;
}

void PlayFireworkBurstSound(Vector3 worldPos)
{
	if (!g_SoundSystem)
		return;
	const float pitch = 0.94f + 0.12f * (GetRandomValue(0, 1000) / 1000.0f);
	g_SoundSystem->PlaySoundAtPosition("Audio/SFX/firework_splash.ogg", worldPos, -1.0f, pitch);
}

std::string BuildU7VoicePath(int voiceId)
{
	char path[128];
	snprintf(path, sizeof(path), "Audio/Voice/U7BG_voice_%03d.wav", voiceId);
	return path;
}

int SpeechClipIndex(int speechNumber)
{
	// Ordinal of each non-empty member of U7SPEECH.SPC. Speech 31 is file 023.
	static const int kClip[34] = {
		-1, 0, 1, 2, 3, 4, 5, 6, 7, -1,
		-1, 8, -1, 9, 10, -1, -1, -1, 11, 12,
		-1, 13, 14, 15, 16, 17, 18, 19, 20, 21,
		22, 23, 24, -1
	};
	if (speechNumber < 0 || speechNumber >= 34)
		return -1;
	return kClip[speechNumber];
}

std::string BuildU7MusicPath(int trackId)
{
	char path[128];
	snprintf(path, sizeof(path), "Audio/Music/%02dbg.ogg", trackId);
	return path;
}

std::string g_version;

std::unordered_map<int, std::unique_ptr<U7Object>> g_objectList;

extern Texture* g_Cursor; // Defined in StateMachine.cpp
Texture* g_defaultCursor = nullptr;
Texture* g_combatCursor = nullptr;
Texture* g_objectSelectCursor;
Texture* g_EmptyTexture;
Texture* g_Minimap;
bool g_minimapClicksEnabled = true;

std::shared_ptr<Font> g_Font;
std::shared_ptr<Font> g_SmallFont;
std::shared_ptr<Font> g_ConversationFont;
std::shared_ptr<Font> g_ConversationSmallFont;
std::shared_ptr<Font> g_guiFont;
std::shared_mutex g_chunkMapMutex;

//float g_smallFontSize = 8;
float g_fontSize = 16;
float g_guiFontSize = 8;

std::unique_ptr<RNG> g_VitalRNG;
std::unique_ptr<RNG> g_NonVitalRNG;

std::unique_ptr<Terrain> g_Terrain;

std::array<std::array<ShapeData, 32>, 1024> g_shapeTable;
std::array<ObjectData, 1024> g_objectDataTable;


// Weather/effect sprite data
std::array<std::vector<SpriteFrame>, 32> g_spriteTable;
std::vector<SpriteFrame> g_pointerFrames;
std::unique_ptr<U7SpriteEffectSystem> g_SpriteEffectSystem = std::make_unique<U7SpriteEffectSystem>();

// Misc names from TEXT.FLX for frame-specific item names
std::vector<std::string> g_miscNames;

std::unordered_map<int, unique_ptr<NPCData>> g_NPCData;
std::vector<MonsterData> g_monsterData;   // Loaded from STATIC/MONSTERS.DAT (65 entries, 25 bytes each) - see wiki for format

// MONSTERS.DAT walkers created by usecode (shape 154 mage, golems, dragon).
// They are UNIT_TYPE_OBJECT, not npc.dat, so schedule helpers need this gate.
bool IsWaterTile(int x, int z)
{
	if (z < 0 || z >= (int)g_World.size() || x < 0 || x >= (int)g_World[z].size())
		return false;
	return g_objectDataTable[g_World[z][x] & 0x3ff].m_isWater;
}

bool IsMonsterShape(int shape)
{
	if (shape <= 0)
		return false;
	for (const MonsterData& md : g_monsterData)
	{
		if (static_cast<int>(md.m_shape) == shape)
			return true;
	}
	return false;
}

// Spell system data
std::vector<ReagentData> g_reagentData;
std::vector<SpellCircle> g_spellCircles;
std::unordered_map<int, SpellData*> g_spellMap;

std::unique_ptr<PathfindingSystem> g_pathfindingSystem;

ConversationState* g_ConversationState;
MainState* g_mainState;

bool g_CameraMoved;

unsigned int g_CurrentUpdate;

unsigned int g_minimapSize;

std::vector< std::vector<unsigned short> > g_World;

Vector3 g_Gravity = Vector3{ 0, .1f, 0 };
// Default first-person settings
constexpr float DEFAULT_FIRSTPERSON_HEIGHT = 3.5f;
constexpr float DEFAULT_FIRSTPERSON_PITCH = 0.0f;

float g_CameraRotateSpeed = 0;   // radians a second

Vector3 g_CameraMovementSpeed = Vector3{ 0, 0, 0 };   // tiles a second, before the camera's angle

std::string g_gameStateStrings[] = { "LoadingState", "TitleState", "MainState", "OptionsState", "ObjectEditorState", "WorldEditorState" };

std::string g_objectDrawTypeStrings[] = { "Billboard", "Cuboid", "Flat", "Custom Mesh" };

std::string g_objectTypeStrings[] = { "Static", "Creature", "Weapon", "Armor", "Container", "Quest Item", "Key", "Item" };

int g_selectedShape = 150;
int g_selectedFrame = 0;

std::unordered_map<int, int[16][16]> g_ChunkTypeList;  // The 16x16 tiles for each chunk type
int g_chunkTypeMap[192][192]; // The type of each chunk in the map

std::vector<U7Object*> g_chunkObjectMap[192][192]; // The objects in each chunk

std::vector<U7Object*> g_sortedVisibleObjects;

const NPCSchedule* FindActiveScheduleEntry(
	const std::vector<NPCSchedule>& schedules, int scheduleTime)
{
	if (schedules.empty())
	{
		return nullptr;
	}

	const int slot = ((scheduleTime % 8) + 8) % 8;

	const NPCSchedule* exact = nullptr;
	const NPCSchedule* bestAtOrBefore = nullptr;
	const NPCSchedule* latestOverall = nullptr;

	for (const auto& s : schedules)
	{
		const int t = static_cast<int>(s.m_time) % 8;
		if (t == slot)
		{
			exact = &s;
			break;
		}
		if (t <= slot &&
		    (bestAtOrBefore == nullptr ||
		     static_cast<int>(bestAtOrBefore->m_time) % 8 < t))
		{
			bestAtOrBefore = &s;
		}
		if (latestOverall == nullptr ||
		    static_cast<int>(latestOverall->m_time) % 8 < t)
		{
			latestOverall = &s;
		}
	}

	if (exact)
	{
		return exact;
	}
	if (bestAtOrBefore)
	{
		return bestAtOrBefore;
	}
	return latestOverall;
}

// Interest spheres (see U7Globals.h)
// ~16 chunks. Covers Trinsic plus the passion-play stage just north (~204 tiles
// from the demo start — 192 left Paul/Meryl/Dustin frozen until you walked up).
float g_interestRadiusTiles = 256.0f;
int g_interestCenterCount = 0;
int g_interestChunkCount = 0;
int g_interestObjectsUpdated = 0;
std::vector<int> g_interestChunkList;

namespace
{
	std::vector<Vector3> g_interestCenters;
	// Generation stamp so overlapping spheres don't double-process chunks.
	uint32_t g_interestChunkStamp[192][192] = {};
	uint32_t g_interestGeneration = 1;
}

void ClearInterestCenters()
{
	g_interestCenters.clear();
	g_interestCenterCount = 0;
}

void AddInterestCenter(Vector3 worldPos)
{
	g_interestCenters.push_back(worldPos);
	g_interestCenterCount = static_cast<int>(g_interestCenters.size());
}

void RebuildInterestCentersFromLocalPlayers()
{
	ClearInterestCenters();

	if (g_Player)
	{
		if (U7Object* avatar = g_Player->GetAvatarObject())
		{
			// Primary bubble: moves with the Avatar as they walk the world.
			AddInterestCenter(avatar->GetPos());
		}
		// Party members each get a sphere (multiplayer-ready: remote players use AddInterestCenter).
		for (int npcId : g_Player->GetPartyMemberIds())
		{
			if (npcId == 0)
			{
				continue; // avatar already added
			}
			auto npcIt = g_NPCData.find(npcId);
			if (npcIt == g_NPCData.end() || !npcIt->second)
			{
				continue;
			}
			U7Object* member = GetObjectFromID(npcIt->second->m_objectID);
			if (member)
			{
				AddInterestCenter(member->GetPos());
			}
		}
	}

	// Freecam only: also sim around the look-at. When the camera is locked to the
	// Avatar the bubble must stay on the party, not drift with scroll/zoom target.
	if (!IsCameraLockedToAvatar())
	{
		AddInterestCenter(g_camera.target);
	}
}

void RebuildInterestChunkSet()
{
	++g_interestGeneration;
	if (g_interestGeneration == 0)
	{
		// Wrap: clear stamps (rare).
		std::memset(g_interestChunkStamp, 0, sizeof(g_interestChunkStamp));
		g_interestGeneration = 1;
	}

	g_interestChunkCount = 0;
	g_interestChunkList.clear();
	g_interestChunkList.reserve(256);
	const float radius = std::max(16.0f, g_interestRadiusTiles);
	const int radiusChunks = static_cast<int>(std::ceil(radius / 16.0f)) + 1;

	auto stampChunk = [](int cx, int cz) {
		if (cx < 0 || cx >= 192 || cz < 0 || cz >= 192)
		{
			return;
		}
		if (g_interestChunkStamp[cx][cz] != g_interestGeneration)
		{
			g_interestChunkStamp[cx][cz] = g_interestGeneration;
			++g_interestChunkCount;
			g_interestChunkList.push_back(cx | (cz << 16));
		}
	};

	for (const Vector3& c : g_interestCenters)
	{
		const int ccx = static_cast<int>(std::floor(c.x / 16.0f));
		const int ccz = static_cast<int>(std::floor(c.z / 16.0f));
		for (int dz = -radiusChunks; dz <= radiusChunks; ++dz)
		{
			for (int dx = -radiusChunks; dx <= radiusChunks; ++dx)
			{
				// Circle test in chunk space (approx).
				if (dx * dx + dz * dz > radiusChunks * radiusChunks)
				{
					continue;
				}
				stampChunk(ccx + dx, ccz + dz);
			}
		}
	}

	// Union camera frustum so zoomed-out views still tick everything on screen.
	int minCX = 0, maxCX = 0, minCZ = 0, maxCZ = 0;
	GetCameraVisibleChunkRange(minCX, maxCX, minCZ, maxCZ);
	for (int cz = minCZ; cz <= maxCZ; ++cz)
	{
		for (int cx = minCX; cx <= maxCX; ++cx)
		{
			stampChunk(cx, cz);
		}
	}
}

bool IsChunkInInterest(int chunkX, int chunkZ)
{
	if (chunkX < 0 || chunkX >= 192 || chunkZ < 0 || chunkZ >= 192)
	{
		return false;
	}
	return g_interestChunkStamp[chunkX][chunkZ] == g_interestGeneration;
}

// True when the object's footprint (SE-origin, TFA width/depth) covers any tile
// of the given building (PathfindingSystem::GetViewGroupAt).
static bool IsObjectOverBuilding(const U7Object* object, int buildingGroup)
{
	if (!g_pathfindingSystem || !object->m_objectData)
		return false;
	const int width = std::max(1, static_cast<int>(object->m_objectData->m_width));
	const int depth = std::max(1, static_cast<int>(object->m_objectData->m_depth));
	const int maxTX = static_cast<int>(std::floor(object->m_Pos.x));
	const int maxTZ = static_cast<int>(std::floor(object->m_Pos.z));
	for (int tz = maxTZ - depth + 1; tz <= maxTZ; ++tz)
	{
		for (int tx = maxTX - width + 1; tx <= maxTX; ++tx)
		{
			if (g_pathfindingSystem->GetViewGroupAt(tx, tz) == buildingGroup)
				return true;
		}
	}
	return false;
}

static bool IsObjectOverAnyBuilding(const U7Object* object)
{
	if (!g_pathfindingSystem || !object->m_objectData)
		return false;
	const int width = std::max(1, static_cast<int>(object->m_objectData->m_width));
	const int depth = std::max(1, static_cast<int>(object->m_objectData->m_depth));
	const int maxTX = static_cast<int>(std::floor(object->m_Pos.x));
	const int maxTZ = static_cast<int>(std::floor(object->m_Pos.z));
	for (int tz = maxTZ - depth + 1; tz <= maxTZ; ++tz)
	{
		for (int tx = maxTX - width + 1; tx <= maxTX; ++tx)
		{
			if (g_pathfindingSystem->GetViewGroupAt(tx, tz) >= 0)
				return true;
		}
	}
	return false;
}

float FindRoofCutoffAt(Vector3 position, const U7Object* ignore)
{
	constexpr float kNoRoof = 16.0f;
	if (!g_pathfindingSystem)
		return kNoRoof;

	const int tx = static_cast<int>(floorf(position.x));
	const int tz = static_cast<int>(floorf(position.z));
	const float roofBand = floorf(position.y + 0.001f) + 4.0f;
	float roof = 1e9f;
	for (const auto& ov : g_pathfindingSystem->GetOverlappingObjects(tx, tz))
	{
		U7Object* o = ov.obj;
		if (!o || o == ignore || o->m_isContained || o->GetIsDead())
			continue;
		const float top = PathfindingSystem::GetObjectSurfaceY(o);
		if (top <= roofBand)
			continue;
		roof = std::min(roof, std::max(o->m_Pos.y, roofBand));
	}
	return roof < 1e8f ? roof - 0.001f : kNoRoof;
}

std::vector<OpenBuilding> g_openBuildings;
bool g_allRoofsOpen = false;

bool OpenBuildingRoof(int tileX, int tileZ, float floorY)
{
	const int group = g_pathfindingSystem ? g_pathfindingSystem->GetViewGroupAt(tileX, tileZ) : -1;
	if (group < 0)
		return false;

	OpenBuilding building;
	building.group = group;
	building.cutoff = FindRoofCutoffAt({ tileX + 0.5f, floorY, tileZ + 0.5f });
	if (building.cutoff >= 16.0f)
		building.cutoff = floorf(floorY + 0.001f) + 4.0f - 0.001f;

	CloseBuildingRoof(tileX, tileZ);  // Already open on another floor
	g_openBuildings.push_back(building);
	return true;
}

bool CloseBuildingRoof(int tileX, int tileZ)
{
	const int group = g_pathfindingSystem ? g_pathfindingSystem->GetViewGroupAt(tileX, tileZ) : -1;
	for (size_t i = 0; i < g_openBuildings.size(); ++i)
	{
		if (g_openBuildings[i].group == group)
		{
			g_openBuildings.erase(g_openBuildings.begin() + i);
			return true;
		}
	}
	return false;
}

void ApplyObjectDrawVisibility(U7Object* object, float heightCutoff, int buildingGroup, float buildingCutoff)
{
	if (!object)
	{
		return;
	}

	if (object->m_Pos.y > heightCutoff)
	{
		object->m_Visible = false;
		return;
	}

	// Upper storeys and roof of the building the Avatar is in.
	if (buildingGroup >= 0 && object->m_Pos.y > buildingCutoff && IsObjectOverBuilding(object, buildingGroup))
	{
		object->m_Visible = false;
		return;
	}
	for (const OpenBuilding& building : g_openBuildings)
	{
		if (object->m_Pos.y > building.cutoff && IsObjectOverBuilding(object, building.group))
		{
			object->m_Visible = false;
			return;
		}
	}
	// Everything above the ground floor of any building (g_allRoofsOpen). The
	// ground floor's ceiling is 4 up, as in OpenBuildingRoof without a roof.
	if (g_allRoofsOpen && object->m_Pos.y > 4.0f - 0.001f && IsObjectOverAnyBuilding(object))
	{
		object->m_Visible = false;
		return;
	}

	if (!object->GetIsDead())
	{
		object->m_Visible = true;
	}
	if (object->m_drawType == ShapeDrawType::OBJECT_DRAW_DONT_DRAW)
	{
		object->m_Visible = false;
	}

	// Dungeon: hide mountain tops and exterior (Exult skip_lift + blackness).
	if (g_dungeonViewActive && object->m_Visible && g_pathfindingSystem)
	{
		if (PathfindingSystem::IsMountainTopShape(object->m_ObjectType))
		{
			object->m_Visible = false;
		}
		else
		{
			const int ox = static_cast<int>(std::floor(object->m_Pos.x));
			const int oz = static_cast<int>(std::floor(object->m_Pos.z));
			if (!g_pathfindingSystem->IsDungeonTile(ox, oz))
			{
				object->m_Visible = false;
			}
		}
	}

	// Outside a dungeon, the people and creatures inside it aren't drawn: tall
	// ones would poke up through the flat mountain-top roof.
	if (!g_dungeonViewActive && object->m_Visible && g_pathfindingSystem
		&& (object->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC
			|| object->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_MONSTER))
	{
		const int ox = static_cast<int>(std::floor(object->m_Pos.x));
		const int oz = static_cast<int>(std::floor(object->m_Pos.z));
		if (g_pathfindingSystem->IsDungeonTile(ox, oz))
		{
			const int ceilLift = g_pathfindingSystem->GetDungeonCeilingAt(ox, oz);
			if (ceilLift < 0 || object->m_Pos.y < static_cast<float>(ceilLift))
				object->m_Visible = false;
		}
	}
}

float g_cameraDistance; // distance from target
float g_cameraRotation = 0; // angle around target
float g_cameraRotationTarget = 0;
Vector3 g_cameraDestination = g_camera.target;
float g_cameraSpeed = 25.0f;
bool g_shouldCameraMoveToDestination = false;

Shader g_alphaDiscard;
int g_alphaDiscardCutoffLoc = -1;
Shader g_u7GlassShader{};
int g_u7GlassSaturationLoc = -1;
int g_u7GlassCoverageLoc = -1;
int g_u7GlassBrightnessLoc = -1;
Shader g_cuboidShader;
int g_cuboidTexCoordsLoc;
int g_cuboidFaceLightLoc;

Shader g_worldDefaultShader{};
bool g_cutawayEnabled = true;
Shader g_meshIdShader{};
int g_meshIdAlphaCutoffLoc = -1;
Shader g_meshOutlineShader{};
int g_meshOutlineIdSamplerLoc = -1;
int g_meshOutlineResolutionLoc = -1;
int g_meshOutlineThicknessLoc = -1;
float g_meshOutlineThickness = 0.85f;
RenderTexture2D g_meshIdTarget{};
bool g_meshOutlineSystemReady = false;

std::array<Color, 256> g_basePalette{};
std::array<Color, 256> g_runtimePalette{};
Texture2D g_paletteTexture{};
Shader g_paletteShader{};
Shader g_flatLitShader{};
Shader g_flatLitPaletteShader{};
bool g_flatCellLighting = false;
int g_paletteSamplerLoc = -1;
bool g_paletteSystemReady = false;

namespace
{
	void RotatePaletteBand(int start, int count, int step)
	{
		if (count <= 0)
		{
			return;
		}
		step %= count;
		if (step < 0)
		{
			step += count;
		}
		// Pixel at offset k shows color from (k - step) mod count (U7 band rotation)
		for (int i = 0; i < count; ++i)
		{
			int src = start + ((i - step) % count + count) % count;
			g_runtimePalette[start + i] = g_basePalette[src];
		}
	}

	// Baked RGBA for translucent (TFA) shapes only — not used in the runtime LUT.
	const Color kU7XformBakeColors[11] = {
		Color{ 144, 40, 192, 128 }, // 244
		Color{ 96, 40, 16, 128 },   // 245
		Color{ 100, 108, 116, 192 },// 246
		Color{ 68, 132, 28, 128 },  // 247
		Color{ 255, 208, 48, 64 },  // 248
		Color{ 28, 52, 255, 128 },  // 249
		Color{ 8, 68, 0, 128 },     // 250
		Color{ 255, 8, 8, 118 },    // 251
		Color{ 255, 244, 248, 128 },// 252
		Color{ 56, 40, 32, 128 },   // 253
		Color{ 228, 224, 214, 82 }, // 254
	};
}

Color GetU7XformBakeColor(int paletteIndex)
{
	if (paletteIndex < kU7PaletteXformMin || paletteIndex > kU7PaletteXformMaxInclusive)
	{
		return Color{ 0, 0, 0, 0 };
	}
	return kU7XformBakeColors[paletteIndex - kU7PaletteXformMin];
}

Color GetU7ShapePixelColor(const std::array<Color, 256>& palette, int paletteIndex, bool shapeIsTranslucent)
{
	if (paletteIndex < 0 || paletteIndex > 255)
	{
		return Color{ 0, 0, 0, 0 };
	}
	if (paletteIndex == 255)
	{
		return Color{ 0, 0, 0, 0 };
	}
	// Translucent shapes use fixed xform bake colors for 244-254 (blood/glass).
	// Opaque shapes (gems, etc.) keep original palette RGB so glisten looks correct.
	if (shapeIsTranslucent && paletteIndex >= kU7PaletteXformMin && paletteIndex <= kU7PaletteXformMaxInclusive)
	{
		return GetU7XformBakeColor(paletteIndex);
	}
	return palette[paletteIndex];
}

void InitRuntimePalette(const std::array<Color, 256>& basePalette)
{
	g_basePalette = basePalette;
	g_runtimePalette = basePalette;

	Image paletteImage = GenImageColor(256, 1, BLACK);
	for (int i = 0; i < 256; ++i)
	{
		ImageDrawPixel(&paletteImage, i, 0, g_runtimePalette[i]);
	}

	if (g_paletteTexture.id > 0)
	{
		UnloadTexture(g_paletteTexture);
	}
	g_paletteTexture = LoadTextureFromImage(paletteImage);
	SetTextureFilter(g_paletteTexture, TEXTURE_FILTER_POINT);
	SetTextureWrap(g_paletteTexture, TEXTURE_WRAP_CLAMP);
	UnloadImage(paletteImage);

	g_paletteSystemReady = (g_paletteShader.id > 0 && g_paletteTexture.id > 0);

	// Clouds track the stable day/weather base — not the glisten-rotated runtime LUT.
	RefreshLivePaletteSprites();
}

void RefreshLivePaletteSprites()
{
	// BG cloud shadows: weather.c shape 1026 → SPRITES.VGA entry 2.
	// Bake as translucent xform (U7 shadow index 253) so they darken the world
	// instead of looking like opaque orange/gray blobs. Never use glisten LUT.
	constexpr int kCloudSprite = 2;
	if (kCloudSprite < 0 || kCloudSprite >= static_cast<int>(g_spriteTable.size()))
	{
		return;
	}

	for (SpriteFrame& frame : g_spriteTable[kCloudSprite])
	{
		if (frame.paletteIndices.empty() || frame.image.data == nullptr)
		{
			continue;
		}
		const int w = frame.width;
		const int h = frame.height;
		if (w <= 0 || h <= 0 || static_cast<int>(frame.paletteIndices.size()) != w * h)
		{
			continue;
		}

		for (int y = 0; y < h; ++y)
		{
			for (int x = 0; x < w; ++x)
			{
				const int16_t idx = frame.paletteIndices[y * w + x];
				if (idx < 0)
				{
					ImageDrawPixel(&frame.image, x, y, Color{ 0, 0, 0, 0 });
					continue;
				}
				const int pi = idx & 255;
				// Prefer native xform indices (244-254); everything else → shadow 253.
				Color pixel = (pi >= kU7PaletteXformMin && pi <= kU7PaletteXformMaxInclusive)
					? GetU7XformBakeColor(pi)
					: GetU7XformBakeColor(253);
				ImageDrawPixel(&frame.image, x, y, pixel);
			}
		}
		if (frame.texture.id > 0)
		{
			::UpdateTexture(frame.texture, frame.image.data);
		}
	}
}

void UpdateRuntimePalette()
{
	if (!g_paletteSystemReady)
	{
		return;
	}

	// Glisten bands cycle at 8 steps/sec; shorter bands share the same clock.
	// Includes 244-254 so opaque gems (shape 760 frames 7-11) sparkle with original colors.
	// Translucent shapes never sample this LUT for 244-254 — they use static xform bake colors.
	const int step = static_cast<int>(GetTime() * 8.0) % 8;

	g_runtimePalette = g_basePalette;
	RotatePaletteBand(224, 8, step); // 224-231
	RotatePaletteBand(232, 8, step); // 232-239
	RotatePaletteBand(240, 4, step); // 240-243
	RotatePaletteBand(244, 4, step); // 244-247 (opaque gem glisten; translucent shapes use bake path)
	RotatePaletteBand(248, 4, step); // 248-251
	RotatePaletteBand(252, 3, step); // 252-254

	UpdateTexture(g_paletteTexture, g_runtimePalette.data());

	if (g_Terrain)
	{
		g_Terrain->ApplyPaletteToTerrainAtlas();
	}

	// Cuboids still sample RGB face atlases; recolor cycling pixels from the LUT.
	// Only touch shape/frames that are actually on-screen — full 150–1023×32 scans
	// plus UpdateTextures() (full face-atlas rebuild) were a major hitch at 8 Hz.
	static int lastCuboidPaletteStep = -1;
	if (step != lastCuboidPaletteStep)
	{
		lastCuboidPaletteStep = step;

		// Collect unique (shape, frame) pairs for visible cuboids with glisten pixels.
		// Key: shape * 32 + frame (shape < 1024, frame < 32).
		static thread_local std::vector<int> visibleCuboidKeys;
		visibleCuboidKeys.clear();
		for (U7Object* obj : g_sortedVisibleObjects)
		{
			if (!obj || !obj->m_shapeData)
			{
				continue;
			}
			ShapeData* sd = obj->m_shapeData;
			if (sd->GetDrawType() != ShapeDrawType::OBJECT_DRAW_CUBOID || sd->m_palettePixels.empty())
			{
				continue;
			}
			const int key = sd->GetShape() * 32 + sd->GetFrame();
			visibleCuboidKeys.push_back(key);
		}
		std::sort(visibleCuboidKeys.begin(), visibleCuboidKeys.end());
		visibleCuboidKeys.erase(std::unique(visibleCuboidKeys.begin(), visibleCuboidKeys.end()), visibleCuboidKeys.end());

		for (int key : visibleCuboidKeys)
		{
			const int shape = key / 32;
			const int frame = key % 32;
			if (shape < 150 || shape >= 1024 || frame < 0 || frame >= 32)
			{
				continue;
			}
			ShapeData& shapeData = g_shapeTable[shape][frame];
			if (!shapeData.IsValid() || shapeData.m_palettePixels.empty())
			{
				continue;
			}
			if (shapeData.m_texture == nullptr || shapeData.m_texture->m_Image.data == nullptr)
			{
				continue;
			}

			for (const auto& pixel : shapeData.m_palettePixels)
			{
				const int pX = std::get<0>(pixel);
				const int pY = std::get<1>(pixel);
				const int pRef = std::get<2>(pixel);
				if (pRef < 0 || pRef > 255)
				{
					continue;
				}
				if (pX < 0 || pY < 0 || pX >= shapeData.m_texture->width || pY >= shapeData.m_texture->height)
				{
					continue;
				}
				ImageDrawPixel(&shapeData.m_texture->m_Image, pX, pY, g_runtimePalette[pRef]);
			}
			// In-place GPU update (avoids leaking a new texture each tick)
			::UpdateTexture(shapeData.m_texture->m_Texture, shapeData.m_texture->m_Image.data);
			// Rebuild cuboid face atlas so world draws see the new colors.
			shapeData.UpdateTextures();
		}
	}
}

void BindPaletteShader()
{
	if (!g_paletteSystemReady)
	{
		return;
	}
	// Bind palette LUT to texture1 for BeginShaderMode paths (billboards).
	// Model draws also set MATERIAL_MAP_SPECULAR so DrawMesh rebinds it.
	if (g_paletteSamplerLoc >= 0)
	{
		SetShaderValueTexture(g_paletteShader, g_paletteSamplerLoc, g_paletteTexture);
	}
}

void BindPaletteMaterial(Material* material, Texture2D indexTexture)
{
	if (!g_paletteSystemReady || material == nullptr)
	{
		return;
	}
	material->shader = g_paletteShader;
	SetMaterialTexture(material, MATERIAL_MAP_DIFFUSE, indexTexture);
	SetMaterialTexture(material, MATERIAL_MAP_SPECULAR, g_paletteTexture);
}

int FindNearestU7PaletteIndex(unsigned char r, unsigned char g, unsigned char b)
{
	// Custom-mesh PNGs often reuse the same RGB at a static index and again in the
	// glisten bands (e.g. #FCFCFC at 15 and water cycle 224). Prefer animated
	// indices so palette cycling is not lost (GitHub #74).
	auto exactMatch = [&](int lo, int hiExclusive) -> int {
		for (int i = lo; i < hiExclusive; ++i)
		{
			if (g_basePalette[i].r == r && g_basePalette[i].g == g && g_basePalette[i].b == b)
				return i;
		}
		return -1;
	};

	if (const int hit = exactMatch(kU7PaletteCycleMin, kU7PaletteCycleMaxExclusive); hit >= 0)
		return hit;
	if (const int hit = exactMatch(kU7PaletteXformMin, kU7PaletteXformMaxInclusive + 1); hit >= 0)
		return hit;

	int best = 0;
	int bestDist = 0x7fffffff;
	for (int i = 0; i < 255; ++i)
	{
		const int dr = int(r) - int(g_basePalette[i].r);
		const int dg = int(g) - int(g_basePalette[i].g);
		const int db = int(b) - int(g_basePalette[i].b);
		const int dist = dr * dr + dg * dg + db * db;
		if (dist > bestDist)
			continue;

		const bool iGlisten = IsU7PaletteCycleIndex(i)
			|| (i >= kU7PaletteXformMin && i <= kU7PaletteXformMaxInclusive);
		const bool bestGlisten = IsU7PaletteCycleIndex(best)
			|| (best >= kU7PaletteXformMin && best <= kU7PaletteXformMaxInclusive);

		// Strictly closer always wins; on a tie prefer glisten indices.
		if (dist < bestDist || (dist == bestDist && iGlisten && !bestGlisten))
		{
			bestDist = dist;
			best = i;
			if (dist == 0 && iGlisten)
				break;
		}
	}
	return best;
}

bool g_pixelated = false;
// Default: screen-space outlines (F6 falls back to stencil inflate).
bool g_useScreenSpaceMeshOutline = true;
RenderTexture2D g_renderTarget;
RenderTexture2D g_pixelRenderTarget;
RenderTexture2D g_guiRenderTarget;

RenderTexture2D& GetWorldRenderTarget()
{
	return g_pixelated ? g_pixelRenderTarget : g_renderTarget;
}

std::unique_ptr<U7Player> g_Player;

bool g_LuaDebug = false;  // Toggle with F8 key
bool g_showScriptedObjects = false;  // Toggle with F11 key - highlights objects with scripts
bool g_showEggs = false;  // Toggle with Ctrl+G

std::unique_ptr<Model> g_CuboidModel;

std::vector< std::vector<Texture> > g_walkFrames;


Color g_dayNightColor = WHITE;
bool g_isDay = true;
float g_spellLightRemaining = 0.f;
int64_t g_seanceExpireAtMinute = -1;
int64_t g_usecodeTimers[kUsecodeTimerCount] = {};

void ResetUsecodeTimers()
{
	for (int64_t& timer : g_usecodeTimers)
		timer = 0;
}

int64_t GameAbsoluteMinute()
{
	return static_cast<int64_t>(g_britannianDayIndex) * 1440
		+ static_cast<int64_t>(g_hour) * 60
		+ static_cast<int64_t>(g_minute);
}

void EndSeance()
{
	g_seanceExpireAtMinute = -1;
	if (!g_ScriptingSystem)
	{
		return;
	}
	for (int flag = 434; flag <= 443; ++flag)
	{
		g_ScriptingSystem->SetFlag(flag, false);
	}
}

void ArmSeanceDeadline()
{
	const int64_t dayBase = static_cast<int64_t>(g_britannianDayIndex) * 1440;
	if (g_hour < 6)
	{
		g_seanceExpireAtMinute = dayBase + 7 * 60;
	}
	else
	{
		g_seanceExpireAtMinute = dayBase + 24 * 60;
	}
}

void UpdateSeanceDeadline()
{
	if (g_seanceExpireAtMinute < 0)
	{
		return;
	}
	if (GameAbsoluteMinute() >= g_seanceExpireAtMinute)
	{
		EndSeance();
	}
}

float GetSmoothClockHours()
{
	float fracMin = 0.0f;
	if (g_secsPerMinute > 0.0001f)
	{
		fracMin = std::clamp(
			(static_cast<float>(GetTime()) - g_lastTime) / g_secsPerMinute, 0.0f, 1.0f);
	}
	return static_cast<float>(g_hour)
		+ static_cast<float>(g_minute) / 60.0f
		+ fracMin / 60.0f;
}

float GetDayNightAmount()
{
	float h = std::fmod(GetSmoothClockHours(), 24.0f);
	if (h < 0.0f)
	{
		h += 24.0f;
	}

	if (h >= kDuskStartHour && h < kDuskEndHour)
	{
		const float span = kDuskEndHour - kDuskStartHour;
		return std::clamp(1.0f - (h - kDuskStartHour) / span, 0.0f, 1.0f);
	}
	if (h >= kDawnStartHour && h < kDawnEndHour)
	{
		const float span = kDawnEndHour - kDawnStartHour;
		return std::clamp((h - kDawnStartHour) / span, 0.0f, 1.0f);
	}
	if (h >= kDuskEndHour || h < kDawnStartHour)
	{
		return 0.0f;
	}
	return 1.0f;
}

Color GetDayNightColorFromAmount(float amount)
{
	amount = std::clamp(amount, 0.0f, 1.0f);
	constexpr float kNightR = 32.0f;
	constexpr float kNightG = 32.0f;
	constexpr float kNightB = 64.0f;
	constexpr float kDayRGB = 255.0f;
	return Color{
		static_cast<unsigned char>(kNightR + (kDayRGB - kNightR) * amount),
		static_cast<unsigned char>(kNightG + (kDayRGB - kNightG) * amount),
		static_cast<unsigned char>(kNightB + (kDayRGB - kNightB) * amount),
		255
	};
}

float g_wizardEyeUntil = 0.f;
bool g_wizardEyeWasLockedToAvatar = false;

float g_earthquakeUntil = 0.f;
// Last shake added to the camera. Removed at the start of the next update
// so follow does not keep the offset and drift.
static Vector3 g_earthquakeOffset = { 0.f, 0.f, 0.f };

float g_lastTime;
unsigned int g_hour;
unsigned int g_minute;
unsigned int g_scheduleTime;
float g_secsPerMinute = 5;
unsigned int g_dayOfMonth = 1;
unsigned int g_month = 1;
unsigned int g_britannianYear = 361;
uint64_t g_britannianDayIndex = 0;
bool g_autoRotate = false;

void SyncBritannianDayIndexFromCalendar()
{
	const unsigned int month = std::clamp(g_month, 1u, 12u);
	const unsigned int day = std::clamp(g_dayOfMonth, 1u, 28u);
	g_britannianDayIndex =
		static_cast<uint64_t>(month - 1u) * 28u + static_cast<uint64_t>(day - 1u);
}

void AdvanceBritannianCalendarDay()
{
	++g_dayOfMonth;
	if (g_dayOfMonth > 28)
	{
		g_dayOfMonth = 1;
		++g_month;
		if (g_month > 12)
		{
			g_month = 1;
			++g_britannianYear;
		}
	}
	++g_britannianDayIndex;
}

static void RollGameHour()
{
	++g_hour;
	if (g_hour >= 24)
	{
		g_hour = 0;
		AdvanceBritannianCalendarDay();
	}
}

void AdvanceGameHour()
{
	RollGameHour();
	UpdateNpcStatusHourly();
}

bool GetAutoEatOnRest()
{
	return g_Engine && g_Engine->m_EngineConfig.HasNumber("auto_eat_on_rest")
		&& g_Engine->m_EngineConfig.GetNumber("auto_eat_on_rest") != 0.0f;
}

void SetAutoEatOnRest(bool enabled)
{
	if (!g_Engine)
		return;
	g_Engine->m_EngineConfig.SetNumber("auto_eat_on_rest", enabled ? 1.0f : 0.0f);
	g_Engine->m_EngineConfig.Save();
}

void SkipGameMinutes(int minutes)
{
	for (int i = 0; i < minutes; ++i)
	{
		if (++g_minute >= 60)
		{
			g_minute = 0;
			RollGameHour();
		}
		if (g_WeatherSystem)
			g_WeatherSystem->UpdateGameMinute();
	}
	if (minutes > 0 && g_spellLightRemaining > 0.0f)
	{
		g_spellLightRemaining = std::max(0.0f, g_spellLightRemaining - static_cast<float>(minutes));
		if (g_spellLightRemaining <= 0.0f && g_Terrain)
			g_Terrain->MarkDirty();
	}
	g_scheduleTime = g_hour / 3;
	g_lastTime = static_cast<float>(GetTime());
}

int g_lastScheduleTimeCheck = -1;

#ifdef DEBUG_NPC_PATHFINDING
std::unordered_map<int, NPCPathStats> g_npcMaxPathStats;
#endif

Vector3 g_terrainUnderMousePointer = Vector3{ 0, 0, 0 };

U7Object* g_mouseOverObject = nullptr;

std::unique_ptr<GumpManager> g_gumpManager;

U7Object* g_objectUnderMousePointer;
bool g_mouseOverUI = false;

U7Object* g_doubleClickedObject;

bool g_allowInput = true;
bool g_dungeonViewActive = false;

int g_cameraLockObjectId = -1;

namespace
{
	// Stable storage so returned Image* stays valid across calls (unique_ptr, not map-by-value).
	std::unordered_map<std::string, std::unique_ptr<Image>> g_guiImageCache;
}

const Image* GetCachedGuiImage(const std::string& resourcePath)
{
	auto it = g_guiImageCache.find(resourcePath);
	if (it != g_guiImageCache.end() && it->second && it->second->data != nullptr)
	{
		return it->second.get();
	}

	if (!g_ResourceManager)
	{
		return nullptr;
	}

	Texture* tex = g_ResourceManager->GetTexture(resourcePath, false);
	if (tex == nullptr || tex->id == 0)
	{
		return nullptr;
	}

	// One GPU→CPU read per texture for the lifetime of the process.
	Image img = LoadImageFromTexture(*tex);
	if (img.data == nullptr)
	{
		return nullptr;
	}

	auto stored = std::make_unique<Image>(img);
	Image* raw = stored.get();
	g_guiImageCache[resourcePath] = std::move(stored);
	return raw;
}

bool IsCameraLocked()
{
	return g_cameraLockObjectId >= 0;
}

bool IsCameraLockedToAvatar()
{
	if (!IsCameraLocked() || !g_Player)
		return false;

	U7Object* avatar = g_Player->GetAvatarObject();
	return avatar && g_cameraLockObjectId == avatar->m_ID;
}

bool IsCameraLockedToObject(int objectId)
{
	return g_cameraLockObjectId == objectId;
}

void LockCameraToObject(int objectId)
{
	auto it = g_objectList.find(objectId);
	if (it == g_objectList.end() || !it->second || it->second->GetIsDead())
	{
		AddConsoleString("Cannot lock camera to that unit.", RED);
		return;
	}

	g_cameraLockObjectId = objectId;
	U7Object* obj = it->second.get();
	AddConsoleString("Camera locked to " + obj->m_name + ".", SKYBLUE);
	g_firstPersonHeight = DEFAULT_FIRSTPERSON_HEIGHT;
	g_firstPersonPitch = DEFAULT_FIRSTPERSON_PITCH;
}

void LockCameraToAvatar()
{
	if (!g_Player)
		return;

	U7Object* avatar = g_Player->GetAvatarObject();
	if (!avatar)
		return;

	g_cameraLockObjectId = avatar->m_ID;
	g_firstPersonHeight = DEFAULT_FIRSTPERSON_HEIGHT;
	g_firstPersonPitch = DEFAULT_FIRSTPERSON_PITCH;
}

void UnlockCamera()
{
	if (!IsCameraLocked())
		return;

	g_cameraLockObjectId = -1;
	AddConsoleString("Camera unlocked.", SKYBLUE);
	g_firstPersonHeight = DEFAULT_FIRSTPERSON_HEIGHT;
	g_firstPersonPitch = DEFAULT_FIRSTPERSON_PITCH;
}

void LockCamera()
{
	LockCameraToAvatar();
}

void StartWizardEye(int ticks)
{
	// Exult: ticks * (3 * std_delay) / 2 with std_delay≈200 → ticks * 0.3 seconds.
	const float secs = static_cast<float>(ticks > 0 ? ticks : 45) * 0.30f;
	g_wizardEyeWasLockedToAvatar = IsCameraLockedToAvatar();
	UnlockCamera();
	g_wizardEyeUntil = GetTime() + secs;
	AddConsoleString("Wizard Eye — WASD to scout, Esc to end", SKYBLUE);
}

void UpdateWizardEye()
{
	if (g_wizardEyeUntil <= 0.f)
		return;

	if (IsKeyPressed(KEY_ESCAPE) || GetTime() >= g_wizardEyeUntil)
	{
		g_wizardEyeUntil = 0.f;
		if (g_wizardEyeWasLockedToAvatar)
			LockCameraToAvatar();
		CameraUpdate(true);
		AddConsoleString("Wizard Eye ends.", SKYBLUE);
	}
}

namespace
{
	// XZ extent of a creature's body: its bounding box less half a tile per side.
	void CombatBodyRect(const U7Object* obj, float& minX, float& maxX, float& minZ, float& maxZ)
	{
		minX = maxX = obj->m_Pos.x;
		minZ = maxZ = obj->m_Pos.z;
		const BoundingBox& box = obj->m_boundingBox;
		const float bx0 = box.min.x + 0.5f;
		const float bx1 = box.max.x - 0.5f;
		const float bz0 = box.min.z + 0.5f;
		const float bz1 = box.max.z - 0.5f;
		if (bx1 > bx0)
		{
			minX = bx0;
			maxX = bx1;
		}
		if (bz1 > bz0)
		{
			minZ = bz0;
			maxZ = bz1;
		}
	}
}

Vector3 CombatBodyNearestPoint(const U7Object* target, float x, float z)
{
	if (!target)
		return Vector3{ x, 0.0f, z };
	float minX, maxX, minZ, maxZ;
	CombatBodyRect(target, minX, maxX, minZ, maxZ);
	return Vector3{ std::clamp(x, minX, maxX), target->m_Pos.y, std::clamp(z, minZ, maxZ) };
}

float CombatBodyDistanceSqr(const U7Object* attacker, const U7Object* target)
{
	if (!attacker || !target)
		return 0.0f;
	float aMinX, aMaxX, aMinZ, aMaxZ;
	float tMinX, tMaxX, tMinZ, tMaxZ;
	CombatBodyRect(attacker, aMinX, aMaxX, aMinZ, aMaxZ);
	CombatBodyRect(target, tMinX, tMaxX, tMinZ, tMaxZ);
	const float dx = std::max(0.0f, std::max(aMinX - tMaxX, tMinX - aMaxX));
	const float dz = std::max(0.0f, std::max(aMinZ - tMaxZ, tMinZ - aMaxZ));
	return dx * dx + dz * dz;
}

Vector3 GetStandoffPosition(const Vector3& attackerPos, const Vector3& targetPos, float standOffRange)
{
	Vector3 delta = Vector3Subtract(attackerPos, targetPos);
	delta.y = 0.0f;

	float dist = Vector3Length(delta);
	if (dist < 0.001f)
		return attackerPos;

	Vector3 dir = Vector3Scale(delta, 1.0f / dist);
	return Vector3{
		targetPos.x + dir.x * standOffRange,
		attackerPos.y,
		targetPos.z + dir.z * standOffRange
	};
}

Vector3 GetScreenCenterWorldPoint()
{
	Ray ray = GetMouseRay({ (float)GetScreenWidth() / 2.0f, (float)GetScreenHeight() / 2.0f }, g_camera);

	float t = 0.0f;
	bool hit = false;


	U7Object* avatar = g_Player ? g_Player->GetAvatarObject() : nullptr;
	float avatarY = avatar ? avatar->m_centerPoint.y : 0.0f;


	if (ray.direction.y != 0.0f)
	{
		t = (avatarY - ray.position.y) / ray.direction.y;
		if (t > 0.0f)
			hit = true;
	}

	if (!hit || t < 0.5f)
	{
		if (ray.direction.y != 0.0f)
		{
			t = (0.0f - ray.position.y) / ray.direction.y;
			if (t > 0.0f)
				hit = true;
		}
	}

	if (hit)
		return Vector3Add(ray.position, Vector3Scale(ray.direction, t));

	return g_camera.target; // ultimate fallback
}

// What the player asks of the overhead camera this frame, for CameraUpdate():
// turning (1 = Q, -1 = E) and moving (a direction, before the camera's angle).
static float g_cameraTurnInput = 0.0f;
static Vector3 g_cameraMoveInput = { 0.0f, 0.0f, 0.0f };

// The camera sliders in Options, in percent.
static float CameraSpeedPercent(const char* setting)
{
	if (!g_Engine || !g_Engine->m_EngineConfig.HasNumber(setting))
		return 100.0f;
	return std::clamp(g_Engine->m_EngineConfig.GetNumber(setting), float(kCameraSpeedMin), float(kCameraSpeedMax));
}

float GetCameraTurnPercent()
{
	return CameraSpeedPercent("camera_turn_percent");
}

float GetCameraMovePercent()
{
	return CameraSpeedPercent("camera_move_percent");
}

// Radians a second while Q or E is held.
static float CameraTurnSpeed()
{
	return 150.0f * DEG2RAD * GetCameraTurnPercent() / 100.0f;
}

void CameraInput()
{
	g_CameraMoved = false;
	g_cameraTurnInput = 0.0f;
	g_cameraMoveInput = Vector3{ 0.0f, 0.0f, 0.0f };

	// Drop mouselook when FP is off or input is blocked (cutscenes, etc.).
	if ((!g_firstPersonEnabled || !g_allowInput) && g_firstPersonMouseLookActive)
		SetFirstPersonMouseLook(false);

	// Toggle first-person: Left Ctrl + P
	// Toggle look style: P while first-person is active (free-mouse <-> locked mouse look)
	if (g_allowInput)
	{
		if (IsKeyDown(KEY_LEFT_CONTROL) && IsKeyPressed(KEY_P))
		{
			g_firstPersonEnabled = !g_firstPersonEnabled;

			// Reset first-person height and pitch to defaults whenever we toggle first-person mode
			g_firstPersonHeight = DEFAULT_FIRSTPERSON_HEIGHT;
			g_firstPersonPitch = DEFAULT_FIRSTPERSON_PITCH;

			// Initialize yaw depending on whether camera is locked to avatar or free
			if (g_firstPersonEnabled && g_Player)
			{
				U7Object* avatar = g_Player->GetAvatarObject();

				// If camera is locked to the avatar, derive yaw from the avatar's facing direction
				if (IsCameraLockedToAvatar())
				{
					Vector3 dir = avatar->m_Direction;
					if (Vector3Length(dir) >= 0.0001f)
						g_firstPersonYaw = atan2f(dir.z, dir.x);
				}
				else
				{
					Vector3 centerPoint = GetScreenCenterWorldPoint();
					Vector3 camForward = Vector3Subtract(centerPoint, g_camera.position);
					camForward.y = 0.0f;


					const float EPS = 0.0005f;
					if (Vector3Length(camForward) >= EPS)
					{
						Vector3 normalizedForward = Vector3Normalize(camForward);
						g_firstPersonYaw = atan2f(normalizedForward.z, normalizedForward.x);

						float backupDistance = 16.0F;

						g_camera.position.x = centerPoint.x - (normalizedForward.x * backupDistance);
						g_camera.position.z = centerPoint.z - (normalizedForward.z * backupDistance);
					}
					// else: keep existing yaw to avoid jumps
				}
			}

			// Locked FP skips the followed unit's sprite in DrawWalkBillboard (shadow stays).

			AddConsoleString(std::string("First-person view ") + (g_firstPersonEnabled ? "enabled" : "disabled"), WHITE);

			// Mouselook locks the cursor while FP is active; release on exit.
			SetFirstPersonMouseLook(g_firstPersonEnabled && g_firstPersonMouseLookMode);

			// Update camera once so position/target reflect the new first-person yaw/height without changing X/Z
			CameraUpdate(true);

			// Debug: camera state after toggle
			Vector3 afterPos = g_camera.position;
			Vector3 afterTarget = g_camera.target;
			std::ostringstream ossAfter;
			ossAfter << "CAM_TOGGLE AFTER  pos=(" << afterPos.x << "," << afterPos.y << "," << afterPos.z << ") tgt=("
				<< afterTarget.x << "," << afterTarget.y << "," << afterTarget.z << ")";
			AddConsoleString(ossAfter.str(), WHITE);
		}
		else if (g_firstPersonEnabled && !IsKeyDown(KEY_LEFT_CONTROL) && !IsKeyDown(KEY_RIGHT_CONTROL) && IsKeyPressed(KEY_P))
		{
			g_firstPersonMouseLookMode = !g_firstPersonMouseLookMode;
			SetFirstPersonMouseLook(g_firstPersonMouseLookMode);
			AddConsoleString(std::string("First-person look: ") + (g_firstPersonMouseLookMode ? "mouse look" : "free mouse"), WHITE);
		}
	}

	// If first-person enabled, compute camera-relative forward/right once and use them both for locked and free movement
	if (g_firstPersonEnabled && g_Player && g_allowInput)
	{
		U7Object* avatar = g_Player->GetAvatarObject();
		if (!avatar) return;

		float dt = g_Engine->LastFrameInSeconds();
		const float maxPitch = PI * 0.45f; // ~81 deg limit
		const float minPitch = -PI * 0.45f;

		// Pause mouselook while gumps are open so inventory/UI stays clickable.
		const bool gumpsOpen = g_gumpManager && !g_gumpManager->m_GumpList.empty();
		if (!g_firstPersonMouseLookMode || gumpsOpen)
		{
			SetFirstPersonMouseLook(false);
		}
		else
		{
			if (!g_firstPersonMouseLookActive)
				SetFirstPersonMouseLook(true);

			Vector2 mouseDelta = GetMouseDelta();
			g_firstPersonYaw += mouseDelta.x * g_firstPersonMouseSensitivity;
			// Screen Y increases downward; mouse-up should look up.
			g_firstPersonPitch += -mouseDelta.y * g_firstPersonMouseSensitivity;
			if (g_firstPersonPitch > maxPitch) g_firstPersonPitch = maxPitch;
			if (g_firstPersonPitch < minPitch) g_firstPersonPitch = minPitch;
		}

		bool userRotated = false;
		const float CARDINAL = PI / 2.0f;

		if (IsKeyDown(KEY_LEFT_CONTROL))
		{
			Vector3 snapForward = Vector3Subtract(g_camera.target, g_camera.position);
			snapForward.y = 0.0f;
			float angle;
			if (Vector3Length(snapForward) < 0.0001f)
			{
				angle = g_firstPersonYaw;
			}
			else
			{
				snapForward = Vector3Normalize(snapForward);
				angle = atan2f(snapForward.z, snapForward.x);
			}
			while (angle < 0.0f) angle += 2.0f * PI;
			while (angle >= 2.0f * PI) angle -= 2.0f * PI;
			int idx = static_cast<int>(std::round(angle / CARDINAL)) % 4;

			if (IsKeyPressed(KEY_Q))
			{
				int targetIdx = (idx + 3) % 4;
				float targetAngle = float(targetIdx) * CARDINAL;

				g_firstPersonYaw = targetAngle;
				g_CameraMoved = true;
				userRotated = true;
			}
			else if (IsKeyPressed(KEY_E))
			{
				int targetIdx = (idx + 1) % 4;
				float targetAngle = float(targetIdx) * CARDINAL;

				g_firstPersonYaw = targetAngle;
				g_CameraMoved = true;
				userRotated = true;
			}
		}
		else
		{
			if (!IsKeyDown(KEY_LEFT_SHIFT) && IsKeyDown(KEY_Q))
			{
				g_firstPersonYaw -= dt * CameraTurnSpeed();
				userRotated = true;
			}
			if (!IsKeyDown(KEY_LEFT_SHIFT) && IsKeyDown(KEY_E))
			{
				g_firstPersonYaw += dt * CameraTurnSpeed();
				userRotated = true;
			}
		}

		const float heightSpeed = 2.5f;    // units per second for raising/lowering
		const float pitchSpeed = 1.5f;     // radians per second for looking up/down
		const float minHeight = -1.0f;
		const float maxHeight = 20.0f;

		if (!IsCameraLocked())
		{
			// Free first-person: change eye height
			if (IsKeyDown(KEY_LEFT_SHIFT) && IsKeyDown(KEY_Q))
			{
				g_firstPersonHeight -= heightSpeed * dt;
				if (g_firstPersonHeight < minHeight) g_firstPersonHeight = minHeight;
			}
			if (IsKeyDown(KEY_LEFT_SHIFT) && IsKeyDown(KEY_E))
			{
				g_firstPersonHeight += heightSpeed * dt;
				if (g_firstPersonHeight > maxHeight) g_firstPersonHeight = maxHeight;
			}
		}
		else
		{
			// Locked-first-person: change pitch (look up/down) but keep eye height anchored to avatar
			if (IsKeyDown(KEY_LEFT_SHIFT) && IsKeyDown(KEY_Q))
			{
				g_firstPersonPitch -= pitchSpeed * dt; // look down
				if (g_firstPersonPitch < minPitch) g_firstPersonPitch = minPitch;
			}
			if (IsKeyDown(KEY_LEFT_SHIFT) && IsKeyDown(KEY_E))
			{
				g_firstPersonPitch += pitchSpeed * dt; // look up
				if (g_firstPersonPitch > maxPitch) g_firstPersonPitch = maxPitch;
			}
		}

		// normalize yaw
		while (g_firstPersonYaw < 0.0f) g_firstPersonYaw += 2 * PI;
		while (g_firstPersonYaw >= 2 * PI) g_firstPersonYaw -= 2 * PI;

		if (IsCameraLockedToObject(g_cameraLockObjectId) && !IsCameraLockedToAvatar() && !userRotated)
		{
			U7Object* lockedObj = GetObjectFromID(g_cameraLockObjectId);
			if (lockedObj)
			{
				Vector3 dir = lockedObj->m_Direction;
				if (Vector3Length(dir) >= 0.0001f)
				{
					float desiredYaw = atan2f(dir.z, dir.x);

					float delta = desiredYaw - g_firstPersonYaw;
					while (delta > PI) delta -= 2 * PI;
					while (delta < -PI) delta += 2 * PI;
					float maxDelta = 3.5f * dt;
					if (fabsf(delta) > maxDelta)
						delta = (delta > 0.0f) ? maxDelta : -maxDelta;
					g_firstPersonYaw += delta;
				}
			}
		}

		// Ensure camera uses latest yaw/pitch/height
		CameraUpdate(true);

		// Derive a horizontal forward vector from the camera look direction (flat on XZ)
		Vector3 camForward = Vector3Subtract(g_camera.target, g_camera.position);
		Vector3 flatForward = camForward;
		flatForward.y = 0.0f;
		if (Vector3Length(flatForward) < 0.0001f)
		{
			flatForward = Vector3{ cosf(g_firstPersonYaw), 0.0f, sinf(g_firstPersonYaw) };
		}
		flatForward = Vector3Normalize(flatForward);

		// Right vector on XZ plane (camera-right)
		Vector3 right = Vector3{ flatForward.z, 0.0f, -flatForward.x };
		right = Vector3Normalize(right);

		// Movement relative to camera (horizontal only)
		Vector3 move = { 0.0f, 0.0f, 0.0f };
		const float moveStep = g_firstPersonMoveSpeed * GetCameraMovePercent() / 100.0f * dt;
		if (IsKeyDown(KEY_W)) move = Vector3Add(move, Vector3Scale(flatForward, moveStep));
		if (IsKeyDown(KEY_S)) move = Vector3Add(move, Vector3Scale(flatForward, -moveStep));
		if (IsKeyDown(KEY_D)) move = Vector3Add(move, Vector3Scale(right, -moveStep));
		if (IsKeyDown(KEY_A)) move = Vector3Add(move, Vector3Scale(right, moveStep));

		if (move.x != 0.0f || move.z != 0.0f)
		{
			if (!IsCameraLocked())
			{
				// Free camera: move both camera position and target by the same vector
				Vector3 newCamPos = Vector3Add(g_camera.position, move);
				Vector3 newCamTarget = Vector3Add(g_camera.target, move);

				// Keep camera within world bounds in X/Z
				if (newCamPos.x < 0.0f) newCamPos.x = 0.0f;
				if (newCamPos.x > 3072.0f) newCamPos.x = 3072.0f;
				if (newCamPos.z < 0.0f) newCamPos.z = 0.0f;
				if (newCamPos.z > 3072.0f) newCamPos.z = 3072.0f;

				g_camera.position = newCamPos;
				g_camera.target = newCamTarget;
				g_hasCameraChanged = true;
				g_CameraMoved = true;
			}
			// else: locked camera shouldn't move the avatar here
		}
		else
		{
			// no movement, but allow rotation-only to update camera
			g_CameraMoved = true;
		}

		// Done handling first-person input — don't fall through to third-person controls
		return;
	}

	// --- existing third-person controls (unchanged) ---
	if (!IsCameraLocked() && g_allowInput)
	{
		// Along the screen's axes: the view looks down the diagonal.
		const float right = float(IsKeyDown(KEY_D)) - float(IsKeyDown(KEY_A));
		const float down = float(IsKeyDown(KEY_S)) - float(IsKeyDown(KEY_W));
		g_cameraMoveInput = Vector3{ right + down, 0, down - right };
		if (right != 0.0f || down != 0.0f)
			g_CameraMoved = true;
	}

	if (IsCameraLockedToObject(g_cameraLockObjectId) && !IsCameraLockedToAvatar() && g_firstPersonEnabled)
	{
		U7Object* lockedObj = GetObjectFromID(g_cameraLockObjectId);
		if (lockedObj)
		{
			Vector3 dir = lockedObj->m_Direction;
			if (Vector3Length(dir) >= 0.0001f)
			{
				float desiredYaw = atan2f(dir.z, dir.x);
				float dt = g_Engine->LastFrameInSeconds();
				float delta = desiredYaw - g_cameraRotation;
				while (delta > PI) delta -= 2 * PI;
				while (delta < -PI) delta += 2 * PI;
				float maxDelta = 3.5f * dt;
				if (fabsf(delta) > maxDelta)
					delta = (delta > 0.0f) ? maxDelta : -maxDelta;
				g_cameraRotation += delta;
				while (g_cameraRotation < 0) g_cameraRotation += 2 * PI;
				while (g_cameraRotation >= 2 * PI) g_cameraRotation -= 2 * PI;
				g_CameraMoved = true;
			}
		}
	}

	else if (g_allowInput)
	{
		const float CARDINAL = PI / 2.0f;
		const float CARDINAL_OFFSET = -PI / 4.0f;
		float cur = g_cameraRotation;

		cur += CARDINAL_OFFSET;

		while (cur < 0.0f) cur += 2.0f * PI;
		while (cur >= 2.0f * PI) cur -= 2.0f * PI;

		int idx = static_cast<int>(std::round(cur / CARDINAL)) % 4;
		if (idx < 0) idx += 4;

		if (IsKeyDown(KEY_LEFT_CONTROL) && IsKeyPressed(KEY_E))
		{
			int targetIdx = (idx + 3) % 4;
			float target = targetIdx * CARDINAL - CARDINAL_OFFSET;

			while (target < 0.0f) target += 2.0f * PI;
			while (target >= 2.0f * PI) target -= 2.0f * PI;

			g_cameraRotationTarget = target;
			g_autoRotate = true;
			g_CameraRotateSpeed = 0.0f;
			g_CameraMoved = true;
		}
		else if (IsKeyDown(KEY_LEFT_CONTROL) && IsKeyPressed(KEY_Q))
		{
			int targetIdx = (idx + 1) % 4;
			float target = targetIdx * CARDINAL - CARDINAL_OFFSET;

			while (target < 0.0f) target += 2.0f * PI;
			while (target >= 2.0f * PI) target -= 2.0f * PI;

			g_cameraRotationTarget = target;
			g_autoRotate = true;
			g_CameraRotateSpeed = 0.0f;
			g_CameraMoved = true;
		}
		else
		{
			// A turn under way (Ctrl+Q / Ctrl+E, or a script's) goes on until a key is
			// pressed anew: the Q or E that started it may still be down.
			const bool pressed = IsKeyPressed(KEY_Q) || IsKeyPressed(KEY_E);
			const float turn = float(IsKeyDown(KEY_Q)) - float(IsKeyDown(KEY_E));
			if (turn != 0.0f && !IsKeyDown(KEY_LEFT_CONTROL) && (pressed || !g_autoRotate))
			{
				g_autoRotate = false;
				g_cameraTurnInput = turn;
				g_CameraMoved = true;
			}
		}
	}

	float newDistance = g_cameraDistance;
	bool mouseWheel = false;
	float mouseDelta = 1;

	// The combat log uses the wheel to scroll. Leave the camera distance alone
	// while the cursor is over that box.
	if (g_allowInput && !CombatConsoleHasPointer())
	{
		if (GetMouseWheelMove() < 0)
		{
			newDistance = g_cameraDistance + mouseDelta;
			mouseWheel = true;
		}

		if (GetMouseWheelMove() > 0)
		{
			newDistance = g_cameraDistance - mouseDelta;
			mouseWheel = true;
		}
	}

	if (mouseWheel)
	{
		if (newDistance > g_Engine->m_EngineConfig.GetNumber("camera_far_limit"))
		{
			newDistance = g_Engine->m_EngineConfig.GetNumber("camera_far_limit");
		}

		if (newDistance < g_Engine->m_EngineConfig.GetNumber("camera_close_limit"))
		{
			newDistance = g_Engine->m_EngineConfig.GetNumber("camera_close_limit");
		}

		g_cameraDistance = newDistance;

		g_CameraMoved = true;
	}

	if (g_allowInput && g_minimapClicksEnabled && g_gumpManager && !g_gumpManager->IsAnyGumpBeingDragged())
	{
		const int miniX0 = g_Engine->m_ScreenWidth - (int)(g_minimapSize * g_DrawScale);
		const int miniY0 = 0;
		const int miniX1 = g_Engine->m_ScreenWidth;
		const int miniY1 = (int)(g_minimapSize * g_DrawScale);
		const float miniW = float(g_minimapSize * g_DrawScale);

		const bool sandboxLocked =
			g_mainState &&
			g_mainState->m_gameMode == MainStateModes::MAIN_STATE_MODE_SANDBOX &&
			IsCameraLockedToAvatar();

		if (sandboxLocked)
		{
			// Sandbox + camera locked to Avatar: click minimap to teleport the party.
			if (g_InputSystem->WasLButtonClickedInRegion(miniX0, miniY0, miniX1, miniY1) &&
			    g_Player && miniW > 0.0f)
			{
				const float worldX = float(GetMouseX() - miniX0) / miniW * 3072.0f;
				const float worldZ = float(GetMouseY() - miniY0) / miniW * 3072.0f;
				const int tileX = (int)floorf(worldX);
				const int tileZ = (int)floorf(worldZ);

				TeleportPartyTo(tileX, tileZ);
				// Interest rebuild runs after CameraInput in MainState::Update, so the
				// same frame's sim pass already uses the new avatar/party centers.
			}
		}
		else if (g_InputSystem->IsLButtonDownInRegion(miniX0, miniY0, miniX1, miniY1) &&
		         miniW > 0.0f)
		{
			float minimapx = float(GetMouseX() - miniX0) / miniW * 3072.0f;
			float minimapy = float(GetMouseY() - miniY0) / miniW * 3072.0f;

			g_camera.target = Vector3{ minimapx, 0, minimapy };
			g_CameraMoved = true;
		}
	}
}

void TeleportPartyToPosition(float worldX, float worldY, float worldZ)
{
	auto teleportUnit = [](U7Object* unit, Vector3 pos)
	{
		if (!unit)
			return;
		unit->ClearPendingUsecode();
		unit->m_pathWaypoints.clear();
		unit->m_currentWaypointIndex = 0;
		unit->m_pathfindingPending = false;
		unit->m_isMoving = false;
		unit->m_isSchedulePath = false;
		unit->SetPos(pos);
		unit->SetDest(pos);
	};

	if (!g_Player)
		return;

	U7Object* avatar = g_Player->GetAvatarObject();
	const Vector3 avatarPos{ worldX, worldY, worldZ };
	teleportUnit(avatar, avatarPos);

	int counter = 1;
	for (int id : g_Player->GetPartyMemberIds())
	{
		if (id == 0)
			continue; // Avatar already placed
		auto nit = g_NPCData.find(id);
		if (nit == g_NPCData.end() || !nit->second)
			continue;
		U7Object* member = GetObjectFromID(nit->second->m_objectID);
		if (!member)
			continue;
		Vector3 memberPos = avatarPos;
		if (id % 2 == 0)
		{
			memberPos.x += float(counter);
			memberPos.z += float(counter);
		}
		else
		{
			memberPos.x += float(counter);
			memberPos.z -= float(counter);
		}
		teleportUnit(member, memberPos);
		++counter;
	}

	const int tileX = (int)floorf(worldX);
	const int tileZ = (int)floorf(worldZ);
	AddConsoleString(
		"Teleported party to (" + std::to_string(tileX) + ", " +
		std::to_string(tileZ) + ").", SKYBLUE);
	g_CameraMoved = true; // snap follow on next CameraUpdate
}

void TeleportPartyTo(int tileX, int tileZ)
{
	float goalY = 0.0f;
	if (g_pathfindingSystem &&
	    tileX >= 0 && tileX < 3072 && tileZ >= 0 && tileZ < 3072)
	{
		auto heights = g_pathfindingSystem->GetWalkableSurfaceHeights(tileX, tileZ);
		if (!heights.empty())
			goalY = heights.front(); // lowest surface (ground preference)
	}

	TeleportPartyToPosition(tileX + 0.5f, goalY, tileZ + 0.5f);
}

void CameraSetDestination(Vector3 destination)
{
	g_shouldCameraMoveToDestination = true;
	g_cameraDestination = destination;
}

void JumpCameraTo(Vector3 position)
{
	UnlockCamera();  // A locked camera would snap back to what it follows
	g_camera.position = Vector3Add(position, Vector3Subtract(g_camera.position, g_camera.target));  // First person keeps the position
	g_camera.target = position;
	g_CameraMoved = true;
}

struct CameraFlight
{
	bool active = false;
	double startTime = 0.0;
	double seconds = 0.0;
	Vector3 fromTarget = { 0.f, 0.f, 0.f };
	Vector3 toTarget = { 0.f, 0.f, 0.f };
	float fromDistance = 0.f;
	float toDistance = 0.f;
	float fromRotation = 0.f;
	float rotationDelta = 0.f;  // Shortest way around, except in an orbit
	bool orbit = false;         // Even speed: most of a long turn would rush by otherwise
	int followObjectId = -1;    // Keeps toTarget on this object
	double followTime = 0.0;
	// StartCameraPath: views along the way, sampled evenly by ground distance.
	std::vector<CameraPathKey> pathSamples;
	std::vector<float> pathLengths;   // ground distance to each sample
};
static CameraFlight g_cameraFlight;

static void ApplyCameraFlight();
static void UndoEarthquakeOffset();

// The time camera moves go by: one value for the whole frame, moving on evenly
// from frame to frame. GetTime() depends on how much work the frame has done so
// far, and those few milliseconds are enough to make a turning view stutter.
static double CameraClock()
{
	static double clock = 0.0;
	static double frameSeconds = 1.0 / 60.0;
	static int frame = -1;

	if (frame == g_Engine->m_GameUpdates)
		return clock;
	frame = g_Engine->m_GameUpdates;

	const double now = GetTime();
	frameSeconds += 0.05 * (std::clamp(static_cast<double>(GetFrameTime()), 0.002, 0.05) - frameSeconds);
	clock += frameSeconds;
	// Drift gently towards the real time, or catch up at once after a long frame.
	if (fabs(now - clock) > 0.05)
		clock = now;
	else
		clock += 0.05 * (now - clock);
	return clock;
}

// Seconds since the camera was last moved: 0 when it already was in this frame.
// The game calls CameraUpdate() twice a frame, the second time to follow whoever
// has walked in between, and that must not turn or slide the view twice.
static float CameraStepSeconds()
{
	static double last = 0.0;
	const double now = CameraClock();
	const double step = std::clamp(now - last, 0.0, 0.1);
	last = now;
	return static_cast<float>(step);
}

// Turns and slides the overhead camera as the keys ask. When they are let go it
// glides to a stop. Returns how far to slide.
static Vector3 StepCameraMotion(float seconds)
{
	if (seconds <= 0.0f)
		return Vector3{ 0.0f, 0.0f, 0.0f };

	// Speed falls to about a third in this time.
	constexpr float kTurnGlideSeconds = 0.1f;
	constexpr float kMoveGlideSeconds = 0.06f;
	constexpr float kStopTurning = 0.03f;        // radians a second
	constexpr float kStopMoving = 0.3f;          // tiles a second
	constexpr float kMoveTilesPerSecond = 60.0f; // along each axis, at 100%

	if (g_cameraTurnInput != 0.0f)
		g_CameraRotateSpeed = g_cameraTurnInput * CameraTurnSpeed();
	else
		g_CameraRotateSpeed *= expf(-seconds / kTurnGlideSeconds);
	if (fabsf(g_CameraRotateSpeed) < kStopTurning)
		g_CameraRotateSpeed = 0.0f;

	if (IsCameraLocked())
		g_CameraMovementSpeed = Vector3{ 0.0f, 0.0f, 0.0f };
	else if (g_cameraMoveInput.x != 0.0f || g_cameraMoveInput.z != 0.0f)
		g_CameraMovementSpeed = Vector3Scale(g_cameraMoveInput, kMoveTilesPerSecond * GetCameraMovePercent() / 100.0f);
	else
		g_CameraMovementSpeed = Vector3Scale(g_CameraMovementSpeed, expf(-seconds / kMoveGlideSeconds));
	if (Vector3Length(g_CameraMovementSpeed) < kStopMoving)
		g_CameraMovementSpeed = Vector3{ 0.0f, 0.0f, 0.0f };

	g_cameraTurnInput = 0.0f;
	g_cameraMoveInput = Vector3{ 0.0f, 0.0f, 0.0f };

	g_cameraRotation += g_CameraRotateSpeed * seconds;

	// A turn to a set angle (Ctrl+Q / Ctrl+E or a script): the short way round.
	if (g_autoRotate)
	{
		constexpr float kAutoTurnSpeed = 1.5f;  // radians a second
		const float left = remainderf(g_cameraRotationTarget - g_cameraRotation, 2.0f * PI);
		const float step = kAutoTurnSpeed * seconds;
		if (fabsf(left) <= step)
		{
			g_cameraRotation = g_cameraRotationTarget;
			g_autoRotate = false;
		}
		else
		{
			g_cameraRotation += left > 0.0f ? step : -step;
		}
	}

	g_cameraRotation = fmodf(g_cameraRotation, 2.0f * PI);
	if (g_cameraRotation < 0.0f)
		g_cameraRotation += 2.0f * PI;

	return Vector3Scale(g_CameraMovementSpeed, seconds);
}

void StartCameraFlight(Vector3 target, float distance, float rotation, float seconds)
{
	UnlockCamera();
	UndoEarthquakeOffset();  // Don't start from a shaken position
	g_firstPersonEnabled = false;
	g_autoRotate = false;
	g_CameraRotateSpeed = 0.f;
	g_CameraMovementSpeed = { 0.f, 0.f, 0.f };

	g_cameraFlight.active = true;
	g_cameraFlight.followObjectId = -1;
	g_cameraFlight.orbit = false;
	g_cameraFlight.pathSamples.clear();
	g_cameraFlight.pathLengths.clear();
	g_cameraFlight.startTime = CameraClock();
	g_cameraFlight.seconds = std::max(0.f, seconds);
	g_cameraFlight.fromTarget = g_camera.target;
	g_cameraFlight.toTarget = target;
	g_cameraFlight.fromDistance = g_cameraDistance;
	g_cameraFlight.toDistance = distance;
	g_cameraFlight.fromRotation = g_cameraRotation;
	g_cameraFlight.rotationDelta = remainderf(rotation - g_cameraRotation, 2.f * PI);

	// A jump happens now. A script may start its next move before another frame
	// is drawn, and that move has to begin from here.
	if (g_cameraFlight.seconds <= 0.0)
		ApplyCameraFlight();
}

void StartCameraOrbit(Vector3 target, float distance, float turn, float seconds)
{
	StartCameraFlight(target, distance, g_cameraRotation + turn, seconds);
	g_cameraFlight.rotationDelta = turn;
	g_cameraFlight.orbit = true;
}

void StartCameraFollow(int objectId, float distance, float rotation, float seconds)
{
	const U7Object* object = GetObjectFromID(objectId);
	if (!object)
		return;

	StartCameraFlight({ object->m_Pos.x, 0.f, object->m_Pos.z }, distance, rotation, seconds);
	g_cameraFlight.active = true;  // Stays on after the move itself is done
	g_cameraFlight.followObjectId = objectId;
	g_cameraFlight.followTime = CameraClock();
}

void StartCameraPath(const std::vector<CameraPathKey>& keys, float seconds)
{
	if (keys.empty())
		return;
	StartCameraFlight(keys.back().target, keys.back().distance, keys.back().rotation, seconds);

	// The views to pass through, from here; each turn the short way round.
	std::vector<CameraPathKey> points;
	points.push_back({ g_camera.target, g_cameraDistance, g_cameraRotation });
	for (const CameraPathKey& key : keys)
	{
		CameraPathKey k = key;
		k.target.y = 0.f;
		k.rotation = points.back().rotation + remainderf(key.rotation - points.back().rotation, 2.f * PI);
		points.push_back(k);
	}
	points[0].target.y = 0.f;

	// Catmull-Rom through them, sampled finely, with the ground distance run
	// so far at each sample: the flight moves at an even speed along it.
	constexpr int kSamplesPerLeg = 64;
	auto at = [&](int i) { return points[std::clamp(i, 0, static_cast<int>(points.size()) - 1)]; };
	auto spline = [](float p0, float p1, float p2, float p3, float u) {
		return 0.5f * ((2.f * p1) + (-p0 + p2) * u + (2.f * p0 - 5.f * p1 + 4.f * p2 - p3) * u * u
			+ (-p0 + 3.f * p1 - 3.f * p2 + p3) * u * u * u);
	};
	std::vector<CameraPathKey>& samples = g_cameraFlight.pathSamples;
	std::vector<float>& lengths = g_cameraFlight.pathLengths;
	for (int leg = 0; leg + 1 < static_cast<int>(points.size()); ++leg)
	{
		const CameraPathKey p0 = at(leg - 1), p1 = at(leg), p2 = at(leg + 1), p3 = at(leg + 2);
		for (int s = (leg == 0 ? 0 : 1); s <= kSamplesPerLeg; ++s)
		{
			const float u = static_cast<float>(s) / kSamplesPerLeg;
			CameraPathKey k;
			k.target = { spline(p0.target.x, p1.target.x, p2.target.x, p3.target.x, u), 0.f,
				spline(p0.target.z, p1.target.z, p2.target.z, p3.target.z, u) };
			// Zoom and turn don't overshoot: smoothstep within the leg.
			const float e = u * u * (3.f - 2.f * u);
			k.distance = Lerp(p1.distance, p2.distance, e);
			k.rotation = Lerp(p1.rotation, p2.rotation, e);
			const float run = samples.empty() ? 0.f
				: lengths.back() + Vector3Distance(samples.back().target, k.target)
				  + 0.25f * fabsf(k.distance - samples.back().distance);
			samples.push_back(k);
			lengths.push_back(run);
		}
	}
	if (lengths.empty() || lengths.back() <= 0.f)
	{
		samples.clear();
		lengths.clear();
	}
	if (g_cameraFlight.seconds <= 0.0)
		ApplyCameraFlight();
}

void StopCameraFlight()
{
	g_cameraFlight.active = false;
}

bool IsCameraFlying()
{
	return g_cameraFlight.active;
}

// Safe to call more than once a frame: the pose depends only on the clock.
static void ApplyCameraFlight()
{
	if (!g_cameraFlight.active)
		return;

	const bool following = g_cameraFlight.followObjectId >= 0;
	if (following)
	{
		// Trail a little behind, so short steps back and forth don't jerk the view.
		constexpr float kFollowRate = 2.5f;
		const double now = CameraClock();
		const float blend = 1.f - expf(-kFollowRate * static_cast<float>(now - g_cameraFlight.followTime));
		g_cameraFlight.followTime = now;
		if (const U7Object* object = GetObjectFromID(g_cameraFlight.followObjectId))
			g_cameraFlight.toTarget = Vector3Lerp(g_cameraFlight.toTarget, { object->m_Pos.x, 0.f, object->m_Pos.z }, blend);
	}

	float t = 1.f;
	if (g_cameraFlight.seconds > 0.0)
		t = std::clamp(static_cast<float>((CameraClock() - g_cameraFlight.startTime) / g_cameraFlight.seconds), 0.f, 1.f);
	float eased = t * t * (3.f - 2.f * t);
	if (g_cameraFlight.orbit)
	{
		// Gets up to speed in the first fifth, slows down in the last.
		constexpr float kEase = 0.2f;
		if (t < kEase)
			eased = t * t / (2.f * kEase);
		else if (t > 1.f - kEase)
			eased = 1.f - kEase - (1.f - t) * (1.f - t) / (2.f * kEase);
		else
			eased = t - kEase / 2.f;
		eased /= 1.f - kEase;
	}

	if (!g_cameraFlight.pathSamples.empty())
	{
		// Along the path, by ground distance.
		const std::vector<float>& lengths = g_cameraFlight.pathLengths;
		const std::vector<CameraPathKey>& samples = g_cameraFlight.pathSamples;
		const float want = eased * lengths.back();
		const size_t hi = std::min<size_t>(samples.size() - 1,
			static_cast<size_t>(std::lower_bound(lengths.begin(), lengths.end(), want) - lengths.begin()));
		const size_t lo = hi > 0 ? hi - 1 : 0;
		const float span = lengths[hi] - lengths[lo];
		const float f = span > 1e-5f ? (want - lengths[lo]) / span : 0.f;
		g_camera.target = Vector3Lerp(samples[lo].target, samples[hi].target, f);
		g_cameraDistance = Lerp(samples[lo].distance, samples[hi].distance, f);
		g_cameraRotation = Lerp(samples[lo].rotation, samples[hi].rotation, f);
	}
	else
	{
		g_camera.target = Vector3Lerp(g_cameraFlight.fromTarget, g_cameraFlight.toTarget, eased);
		g_cameraDistance = Lerp(g_cameraFlight.fromDistance, g_cameraFlight.toDistance, eased);
		g_cameraRotation = g_cameraFlight.fromRotation + g_cameraFlight.rotationDelta * eased;
	}
	g_cameraRotation = fmodf(g_cameraRotation, 2.f * PI);
	if (g_cameraRotation < 0.f)
		g_cameraRotation += 2.f * PI;
	if (g_cameraRotation >= 2.f * PI)
		g_cameraRotation -= 2.f * PI;

	if (t >= 1.f && !following)
		g_cameraFlight.active = false;
}

void StartEarthquake(int count)
{
	if (count < 1)
		count = 1;
	const bool alreadyRunning = GetTime() < g_earthquakeUntil;
	// Forge's Earthquake event passes a "count" of 18. The party dialogue line opens 4 seconds later,
	// so the earthquake duration is scaled relative to this: count = 18 ⇒ 4 seconds of quake before the party dialogue triggers.
	// call shakes until the dialogue. Smaller counts stay shorter.
	const float until = GetTime() + 4.f * (static_cast<float>(count) / 18.f);
	if (until > g_earthquakeUntil)
		g_earthquakeUntil = until;
	// Exult plays Black Gate sfx 60 once when a quake starts.
	if (!alreadyRunning && g_SoundSystem)
		g_SoundSystem->PlaySound(BuildU7SfxPath(60));
}

static void UndoEarthquakeOffset()
{
	if (g_earthquakeOffset.x == 0.f && g_earthquakeOffset.z == 0.f)
		return;
	g_camera.target = Vector3Subtract(g_camera.target, g_earthquakeOffset);
	g_camera.position = Vector3Subtract(g_camera.position, g_earthquakeOffset);
	g_earthquakeOffset = { 0.f, 0.f, 0.f };
}

static void ApplyEarthquakeOffset()
{
	if (g_earthquakeUntil <= 0.f)
		return;
	if (GetTime() >= g_earthquakeUntil)
	{
		g_earthquakeUntil = 0.f;
		return;
	}

	// Stronger than a few pixels, still under a full tile.
	constexpr float kAmplitude = 0.80f;
	const float ox = (static_cast<float>(GetRandomValue(-1000, 1000)) / 1000.f) * kAmplitude;
	const float oz = (static_cast<float>(GetRandomValue(-1000, 1000)) / 1000.f) * kAmplitude;
	g_earthquakeOffset = { ox, 0.f, oz };
	g_camera.target = Vector3Add(g_camera.target, g_earthquakeOffset);
	g_camera.position = Vector3Add(g_camera.position, g_earthquakeOffset);
}

// --- Replace CameraUpdate() to honor first-person yaw when enabled ---
void CameraUpdate(bool forcemove)
{
	// Drop last frame's shake before follow reads the camera.
	UndoEarthquakeOffset();
	VR::UndoHeadOffset();

	// First-person: position camera at avatar eye when locked, or keep X/Z and apply first-person angle/height when not locked
	if (g_firstPersonEnabled && g_Player)
	{
		U7Object* avatar = g_Player->GetAvatarObject();
		if (avatar)
		{
			// If camera is locked to avatar, use avatar center as base (previous behavior)
			if (IsCameraLocked())
			{
				U7Object* lockObj = GetObjectFromID(g_cameraLockObjectId);
				Vector3 basePos = lockObj ? lockObj->m_Pos : avatar->m_Pos;
				Vector3 eyePos = Vector3Add(basePos, Vector3{ 0.0f, g_firstPersonHeight, 0.0f });

				// forward now respects pitch
				float cp = cosf(g_firstPersonPitch);
				Vector3 forward = { cosf(g_firstPersonYaw) * cp, sinf(g_firstPersonPitch), sinf(g_firstPersonYaw) * cp };
				Vector3 target = Vector3Add(eyePos, Vector3Scale(forward, 10.0f)); // look 10 units ahead

				g_camera.position = eyePos;
				g_camera.target = target;
				g_camera.up = Vector3{ 0.0f, 1.0f, 0.0f };
				g_camera.projection = CAMERA_PERSPECTIVE;
				g_camera.fovy = g_firstPersonFOV;
				g_hasCameraChanged = true;
			}
			else
			{
				// Camera not locked to avatar: preserve current X/Z, set Y to avatar height + eye offset,
				// then orient by first-person yaw/pitch (mouselook).
				Vector3 prevPos = g_camera.position; // preserve X/Z
				Vector3 eyePos = prevPos;
				eyePos.y = g_firstPersonHeight;

				float cp = cosf(g_firstPersonPitch);
				Vector3 forward = { cosf(g_firstPersonYaw) * cp, sinf(g_firstPersonPitch), sinf(g_firstPersonYaw) * cp };
				Vector3 target = Vector3Add(eyePos, Vector3Scale(forward, 10.0f));

				g_camera.position = eyePos;
				g_camera.target = target;
				g_camera.up = Vector3{ 0.0f, 1.0f, 0.0f };
				g_camera.projection = CAMERA_PERSPECTIVE;
				g_camera.fovy = g_firstPersonFOV;
				g_hasCameraChanged = true;
			}
		}
		VR::ApplyHeadOffset();
		ApplyEarthquakeOffset();
		return; // skip third-person updates
	}

	if (IsCameraLocked())
	{
		U7Object* lockObj = GetObjectFromID(g_cameraLockObjectId);
		if (lockObj && !lockObj->GetIsDead())
		{
			const Vector3 lockPosition = lockObj->m_Pos;

			// Follow XZ tightly so pan still feels locked to the unit.
			g_camera.target.x = lockPosition.x;
			g_camera.target.z = lockPosition.z;

			// Smooth vertical follow so stepping onto crates/stairs does not pop the ortho camera.
			// forcemove snaps (teleport / mode toggles / scripted camera).
			if (forcemove)
			{
				g_camera.target.y = lockPosition.y;
			}
			else
			{
				float dt = g_Engine->LastFrameInSeconds();
				if (dt < 1e-4f)
				{
					dt = 1e-4f;
				}
				// Higher = snappier. ~5-8 feels like existing rotate/pan decay.
				constexpr float kCameraYSmoothSpeed = 6.0f;
				const float dy = lockPosition.y - g_camera.target.y;
				if (fabsf(dy) < 0.005f)
				{
					g_camera.target.y = lockPosition.y;
				}
				else
				{
					const float t = 1.0f - expf(-kCameraYSmoothSpeed * dt);
					g_camera.target.y += dy * t;
				}
			}

			// Always refresh camera pose while locked (Y may still be lerping).
			g_CameraMoved = true;
		}
		else
		{
			UnlockCamera();
		}
	}

	const Vector3 slide = StepCameraMotion(CameraStepSeconds());
	ApplyCameraFlight();

	Vector3 current = g_camera.target;

	Vector3 finalmovement = Vector3RotateByAxisAngle(slide, Vector3{ 0, 1, 0 }, g_cameraRotation);

	current = Vector3Add(current, finalmovement);

	if (current.x < 0) current.x = 0;
	if (current.x > 3072) current.x = 3072;
	if (current.z < 0) current.z = 0;
	if (current.z > 3072) current.z = 3072;

	Vector3 camPos = { g_cameraDistance, g_cameraDistance, g_cameraDistance };
	camPos = Vector3RotateByAxisAngle(camPos, Vector3{ 0, 1, 0 }, g_cameraRotation);

	g_camera.target = current;
	g_camera.position = Vector3Add(current, camPos);
	g_camera.fovy = OverheadViewHeight();
	g_camera.projection = CAMERA_ORTHOGRAPHIC;
	VR::AimTableCamera();
	ApplyEarthquakeOffset();
}

U7Object* GetObjectFromID(int unitID)
{
	auto it = g_objectList.find(unitID);
	if (it != g_objectList.end())
	{
		return it->second.get(); // Returns raw pointer to U7Object
	}
	return nullptr;
}

U7Object* GetRootNPCFromContainer(U7Object* container)
{
	if (container == nullptr)
		return nullptr;

	// If this container is already an NPC, return it
	if (container->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC)
		return container;

	// Follow the parent chain up to find an NPC
	int currentId = container->m_containingObjectId;
	while (currentId != -1)
	{
		U7Object* parent = GetObjectFromID(currentId);
		if (parent == nullptr)
			break;

		if (parent->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC)
			return parent;

		currentId = parent->m_containingObjectId;
	}

	return nullptr;
}

U7Object* GetOutermostContainer(U7Object* object)
{
	while (object != nullptr && object->m_isContained)
	{
		object = GetObjectFromID(object->m_containingObjectId);
	}

	//  Scripts park some objects off the map at (-1000, -1000)
	bool inWorld = object != nullptr && !object->GetIsDead() && object->m_Pos.x >= 0 && object->m_Pos.z >= 0;
	return inWorld ? object : nullptr;
}

float GetMaxWeightFromStrength(int strength)
{
	return 2.0f * strength;
}

// Intersect a ray with a horizontal plane at planeY. Returns false if ray is parallel.
static bool RayHitPlaneY(const Ray& ray, float planeY, Vector3& outHit)
{
	if (fabsf(ray.direction.y) < 1e-8f)
		return false;
	const float t = (planeY - ray.position.y) / ray.direction.y;
	outHit = Vector3Add(ray.position, Vector3Scale(ray.direction, t));
	return true;
}

// Unpadded ground AABB of the current view. Chunk loading adds its own pad.
static bool ComputeCameraViewAabb(float& minX, float& maxX, float& minZ, float& maxZ)
{
	// First-person: eye-centered box at g_firstPersonDrawRange (not the 10-unit
	// look-at, and not the old ~48-tile FP clamp).
	if (g_firstPersonEnabled)
	{
		const float range = std::max(16.0f, g_firstPersonDrawRange);
		const float eyeX = g_camera.position.x;
		const float eyeZ = g_camera.position.z;
		minX = eyeX - range;
		maxX = eyeX + range;
		minZ = eyeZ - range;
		maxZ = eyeZ + range;
		return true;
	}

	// VR tabletop: what fits on the table, whichever way the player leans.
	float tableRadius = 0.0f;
	if (VR::TableView(tableRadius))
	{
		minX = g_camera.target.x - tableRadius;
		maxX = g_camera.target.x + tableRadius;
		minZ = g_camera.target.z - tableRadius;
		maxZ = g_camera.target.z + tableRadius;
		return true;
	}

	// Third-person: unproject the four screen corners onto horizontal planes.
	// Using ground (y=0) plus a tall-object plane expands the range so rooftops and
	// multi-story walls near the frustum edge still pull in their home chunks.
	// This tracks zoom, aspect ratio, and camera rotation — unlike a fixed ±N radius
	// around the look-at point, which drops objects when zoomed out.

	const float screenW = static_cast<float>(GetScreenWidth());
	const float screenH = static_cast<float>(GetScreenHeight());
	const Vector2 corners[4] = {
		{ 0.0f, 0.0f },
		{ screenW, 0.0f },
		{ screenW, screenH },
		{ 0.0f, screenH }
	};

	// m_heightCutoff for "inside" drawing is 16; sample a bit above for safety.
	const float planes[] = { 0.0f, 8.0f, 16.0f };

	minX = 1e9f;
	maxX = -1e9f;
	minZ = 1e9f;
	maxZ = -1e9f;
	int hitCount = 0;

	for (float planeY : planes)
	{
		for (const Vector2& c : corners)
		{
			const Ray ray = GetMouseRay(c, g_camera);
			Vector3 hit{};
			if (!RayHitPlaneY(ray, planeY, hit))
				continue;

			// Discard absurd hits (e.g. looking nearly parallel to the ground).
			if (hit.x < -512.0f || hit.x > 3072.0f + 512.0f ||
			    hit.z < -512.0f || hit.z > 3072.0f + 512.0f)
				continue;

			minX = std::min(minX, hit.x);
			maxX = std::max(maxX, hit.x);
			minZ = std::min(minZ, hit.z);
			maxZ = std::max(maxZ, hit.z);
			++hitCount;
		}
	}

	if (hitCount < 4)
	{
		// Fallback: distance-based radius (ortho fovy ≈ world height in tiles).
		const float halfExtent = std::max(g_cameraDistance, 18.0f) * 1.25f;
		minX = g_camera.target.x - halfExtent;
		maxX = g_camera.target.x + halfExtent;
		minZ = g_camera.target.z - halfExtent;
		maxZ = g_camera.target.z + halfExtent;
	}

	return true;
}

float OverheadViewHeight()
{
	// On screens taller than 16:9 show more of the world above and below, instead of
	// making everything bigger and cutting off the sides.
	return g_cameraDistance * g_Engine->m_RenderHeight / std::max(1.0f, g_Engine->m_LayoutHeight);
}

float GetCameraViewReachTiles()
{
	float minX = 0.0f;
	float maxX = 0.0f;
	float minZ = 0.0f;
	float maxZ = 0.0f;
	ComputeCameraViewAabb(minX, maxX, minZ, maxZ);
	const float cx = g_camera.target.x;
	const float cz = g_camera.target.z;
	return std::max({ std::fabs(minX - cx), std::fabs(maxX - cx), std::fabs(minZ - cz), std::fabs(maxZ - cz) });
}

void GetCameraVisibleChunkRange(int& outMinCX, int& outMaxCX, int& outMinCZ, int& outMaxCZ)
{
	auto toChunk = [](float world) -> int {
		return static_cast<int>(std::floor(world / 16.0f));
	};

	float minX = 0.0f;
	float maxX = 0.0f;
	float minZ = 0.0f;
	float maxZ = 0.0f;
	ComputeCameraViewAabb(minX, maxX, minZ, maxZ);

	// Pad for multi-tile objects whose m_Pos chunk is outside the pure ground AABB
	// but whose art still reaches into the frustum (SE-origin footprints, billboards).
	const float padTiles = 12.0f;
	minX -= padTiles;
	maxX += padTiles;
	minZ -= padTiles;
	maxZ += padTiles;

	outMinCX = std::max(0, toChunk(minX));
	outMaxCX = std::min(191, toChunk(maxX));
	outMinCZ = std::max(0, toChunk(minZ));
	outMaxCZ = std::min(191, toChunk(maxZ));

	// Safety: never return an inverted range.
	if (outMinCX > outMaxCX) std::swap(outMinCX, outMaxCX);
	if (outMinCZ > outMaxCZ) std::swap(outMinCZ, outMaxCZ);
}

bool IsWorldPointOnEnlargedScreen(float worldX, float worldZ)
{
	float minX = 0.0f;
	float maxX = 0.0f;
	float minZ = 0.0f;
	float maxZ = 0.0f;
	ComputeCameraViewAabb(minX, maxX, minZ, maxZ);
	if (minX > maxX)
		std::swap(minX, maxX);
	if (minZ > maxZ)
		std::swap(minZ, maxZ);

	// Exult: winrect.enlarge(winrect.w / 4) — same delta on both axes.
	const float extra = std::max(0.0f, (maxX - minX) * 0.25f);
	return worldX >= minX - extra && worldX <= maxX + extra
		&& worldZ >= minZ - extra && worldZ <= maxZ + extra;
}

namespace
{
	constexpr int kGlassCounterShape = 518;

	void SeFootprint(const U7Object* obj, int& minX, int& maxX, int& minZ, int& maxZ)
	{
		const int w = std::max(1, static_cast<int>(obj->m_objectData->m_width));
		const int d = std::max(1, static_cast<int>(obj->m_objectData->m_depth));
		maxX = static_cast<int>(std::floor(obj->m_Pos.x));
		maxZ = static_cast<int>(std::floor(obj->m_Pos.z));
		minX = maxX - w + 1;
		minZ = maxZ - d + 1;
	}

	bool FootprintsOverlap(int aMinX, int aMaxX, int aMinZ, int aMaxZ,
		int bMinX, int bMaxX, int bMinZ, int bMaxZ)
	{
		return aMinX <= bMaxX && aMaxX >= bMinX && aMinZ <= bMaxZ && aMaxZ >= bMinZ;
	}

	bool NameHasFurnitureHint(const std::string& name)
	{
		auto has = [&](const char* needle) -> bool
		{
			if (!needle || !*needle || name.empty())
				return false;
			const size_t nlen = std::strlen(needle);
			if (name.size() < nlen)
				return false;
			for (size_t i = 0; i + nlen <= name.size(); ++i)
			{
				bool match = true;
				for (size_t j = 0; j < nlen; ++j)
				{
					const char a = name[i + j];
					const char b = needle[j];
					const char al = (a >= 'A' && a <= 'Z') ? static_cast<char>(a - 'A' + 'a') : a;
					const char bl = (b >= 'A' && b <= 'Z') ? static_cast<char>(b - 'A' + 'a') : b;
					if (al != bl) { match = false; break; }
				}
				if (match)
					return true;
			}
			return false;
		};
		return has("table") || has("desk") || has("counter") || has("bookshelf");
	}

	bool IsGlassCounterFurniture(const U7Object* obj, const U7Object* glassCase)
	{
		if (!obj || obj == glassCase || !obj->m_objectData || !obj->m_shapeData)
			return false;
		if (obj->m_isContained)
			return false;
		const int shape = obj->m_shapeData->GetShape();
		if (shape == kGlassCounterShape)
			return false;
		if (PathfindingSystem::IsStandableObjectTop(obj))
			return true;
		// Some small tables are OW_BLOCKING in CSV — still skip named furniture.
		return NameHasFurnitureHint(obj->m_objectData->m_name);
	}

	bool IsGlassCounterDisplayGood(const U7Object* obj, const U7Object* glassCase)
	{
		if (!obj || obj == glassCase || !obj->m_objectData || !obj->m_shapeData)
			return false;
		if (obj->m_isContained)
			return false;
		if (obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC ||
			obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_MONSTER ||
			obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_EGG)
		{
			return false;
		}
		const int shape = obj->m_shapeData->GetShape();
		if (shape == kGlassCounterShape)
			return false;
		if (obj->m_objectData->m_isDoor)
			return false;
		if (PathfindingSystem::IsPassThroughObject(shape) ||
			PathfindingSystem::IsRoofShape(shape) ||
			PathfindingSystem::IsMountainTopShape(shape))
		{
			return false;
		}
		if (IsGlassCounterFurniture(obj, glassCase))
			return false;
		if (NameHasFurnitureHint(obj->m_objectData->m_name))
			return false;

		const float h = obj->m_objectData->m_height;
		const int w = std::max(1, static_cast<int>(obj->m_objectData->m_width));
		const int d = std::max(1, static_cast<int>(obj->m_objectData->m_depth));
		// Typical shop goods: short and compact. Skip large blockers/walls.
		if (h > 2.0f)
			return false;
		if (w * d > 6)
			return false;
		return true;
	}
}

void RestackGlassCounterDisplays()
{
	std::vector<U7Object*> cases;
	cases.reserve(64);
	for (auto& [id, up] : g_objectList)
	{
		(void)id;
		U7Object* obj = up.get();
		if (!obj || obj->m_isContained || !obj->m_shapeData || !obj->m_objectData)
			continue;
		if (obj->m_shapeData->GetShape() == kGlassCounterShape)
			cases.push_back(obj);
	}
	if (cases.empty())
		return;

	int raised = 0;
	for (U7Object* glassCase : cases)
	{
		int cMinX = 0, cMaxX = 0, cMinZ = 0, cMaxZ = 0;
		SeFootprint(glassCase, cMinX, cMaxX, cMinZ, cMaxZ);

		// Shelf is the base of the glass case (right under the translucent top),
		// not the supporting table's standable surface — that often matches the
		// case lid when table and 518 share the same lift.
		const float shelfY = glassCase->m_Pos.y;

		const int chunkMinX = std::max(0, cMinX / 16 - 1);
		const int chunkMaxX = std::min(191, cMaxX / 16 + 1);
		const int chunkMinZ = std::max(0, cMinZ / 16 - 1);
		const int chunkMaxZ = std::min(191, cMaxZ / 16 + 1);

		// Collect then SetPos (chunk vectors can reassign).
		std::vector<U7Object*> toRaise;
		for (int cz = chunkMinZ; cz <= chunkMaxZ; ++cz)
		{
			for (int cx = chunkMinX; cx <= chunkMaxX; ++cx)
			{
				for (U7Object* obj : g_chunkObjectMap[cx][cz])
				{
					if (!IsGlassCounterDisplayGood(obj, glassCase))
						continue;
					int oMinX = 0, oMaxX = 0, oMinZ = 0, oMaxZ = 0;
					SeFootprint(obj, oMinX, oMaxX, oMinZ, oMaxZ);
					if (!FootprintsOverlap(cMinX, cMaxX, cMinZ, cMaxZ, oMinX, oMaxX, oMinZ, oMaxZ))
						continue;
					// Only raise buried goods up to the shelf — never pull objects down
					// that already sit on / above the glass case.
					if (obj->m_Pos.y >= shelfY - 0.05f)
						continue;
					toRaise.push_back(obj);
				}
			}
		}
		for (U7Object* obj : toRaise)
		{
			Vector3 pos = obj->m_Pos;
			pos.y = shelfY;
			obj->SetPos(pos);
			++raised;
		}
	}

	if (raised > 0)
		Log("RestackGlassCounterDisplays: raised " + std::to_string(raised) +
			" object(s) under " + std::to_string(cases.size()) + " glass counter(s)");
}

// Team-2 summons (Swarm and the like) are friendly and not a combat target.
// Their box must not hide the enemy, party member, or prop under the cursor.
static bool CombatPickSkipsAlly(const U7Object* obj)
{
	if (!g_isCombatMode || !obj || obj->m_Team != 2)
		return false;
	return obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC
		|| obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_MONSTER;
}

// The see-through hole in scenery that hides the Avatar (SetAvatarCutawayUniforms).
static bool s_cutawayActive = false;
static Vector3 s_cutawayFocusCenter{ 0, 0, 0 };
static Vector3 s_cutawayForward{ 0, 0, 1 };
static const U7Object* s_cutawayFocus = nullptr;
// The hole as last drawn, kept for clicks: s_cutawayActive is only on while the
// world is being drawn.
struct CutawayHole
{
	bool open;
	const U7Object* focus;
	Vector2 center;     // framebuffer pixels, from the bottom left
	float radius;
	float fade;         // width of the dithered edge
	float aspect;       // height / width
	float bufferWidth;
	float bufferHeight;
	float feetY;
};
static CutawayHole s_cutawayHole{};

// Does this object stand in front of the unit the hole is for?
static bool StandsBeforeCutawayFocus(const U7Object* object, const U7Object* focus)
{
	// An object must be at least this far nearer the camera than the focus.
	constexpr float kObjectFrontMargin = 0.5f;
	if (!object || object == focus)
		return false;
	if (object->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC ||
		object->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_MONSTER)
		return false;
	const BoundingBox& b = object->m_boundingBox;
	const Vector3 center{ (b.min.x + b.max.x) * 0.5f, (b.min.y + b.max.y) * 0.5f, (b.min.z + b.max.z) * 0.5f };
	return Vector3DotProduct(Vector3Subtract(center, s_cutawayFocusCenter), s_cutawayForward) < -kObjectFrontMargin;
}

// Is this point of an object cut away by the hole, so that you see what is
// behind it? The same sums as CutawayFade in the world shaders.
static bool CutawayHidesPoint(const U7Object* object, const Vector3& point, const Vector2& screen)
{
	if (!s_cutawayHole.open || point.y < s_cutawayHole.feetY + 0.25f
		|| !StandsBeforeCutawayFocus(object, s_cutawayHole.focus))
		return false;
	const float dx = screen.x / GetScreenWidth() * s_cutawayHole.bufferWidth - s_cutawayHole.center.x;
	const float dy = ((1.0f - screen.y / GetScreenHeight()) * s_cutawayHole.bufferHeight - s_cutawayHole.center.y)
		/ s_cutawayHole.aspect;
	// Halfway into the dithered edge, half the wall is gone.
	return sqrtf(dx * dx + dy * dy) < s_cutawayHole.radius - s_cutawayHole.fade * 0.5f;
}

// What the mouse points at in the world. In order:
//  1. What is drawn under the pointer, the nearest first. Flat scenery that does
//     nothing (blood, carpets, a body) gives way to anything lying on it.
//  2. When that is nothing you can use: something to pick up a few pixels away,
//     so that keys and coins don't need a perfect aim.
//  3. When nothing at all is drawn there: the box of something you can use.
static U7Object* PickWorldObject()
{
	const Vector2 mouse = GetWorldPickScreenPosition();
	const Ray ray = GetMouseRay(mouse, g_camera);
	const bool skipLockedObject = g_firstPersonEnabled && IsCameraLocked();
	const U7Object* avatar = g_Player ? g_Player->GetAvatarObject() : nullptr;

	auto canPick = [&](const U7Object* obj) {
		if (obj == nullptr || !obj->m_Visible)
			return false;
		if (skipLockedObject && (obj->m_ID == g_cameraLockObjectId || obj == avatar))
			return false;
		// Hidden eggs (Ctrl+G off) must not steal clicks from objects on top of them.
		return obj->m_UnitType != U7Object::UnitTypes::UNIT_TYPE_EGG || g_showEggs;
	};
	auto boxSize = [](const U7Object* obj) {
		const Vector3 size = Vector3Subtract(obj->m_boundingBox.max, obj->m_boundingBox.min);
		return size.x * size.z;
	};

	// How far something may lie behind (under) flat scenery and still win, in tiles.
	constexpr float kSceneryGivesWay = 1.0f;
	// Closer together than this counts as the same spot; then the smaller one wins.
	constexpr float kSameSpot = 0.1f;

	U7Object* best = nullptr;
	float bestDepth = 0.0f;
	U7Object* ally = nullptr;
	// g_sortedVisibleObjects runs from far to near.
	for (auto node = g_sortedVisibleObjects.rbegin(); node != g_sortedVisibleObjects.rend(); ++node)
	{
		U7Object* obj = *node;
		float distance = 0.0f;
		if (!canPick(obj) || !obj->RayHitsDrawn(ray, distance))
			continue;
		if (CutawayHidesPoint(obj, Vector3Add(ray.position, Vector3Scale(ray.direction, distance)), mouse))
			continue;
		if (CombatPickSkipsAlly(obj))
		{
			if (!ally)
				ally = obj;
			continue;
		}
		const float depth = distance + (obj->IsFlatInertScenery() ? kSceneryGivesWay : 0.0f);
		if (best == nullptr || depth < bestDepth - kSameSpot
			|| (depth < bestDepth + kSameSpot && boxSize(obj) < boxSize(best)))
		{
			best = obj;
			bestDepth = depth;
		}
	}
	if (best != nullptr && best->IsWorthClicking())
		return best;

	// Not while carrying something: then the pointer chooses where to put it.
	if (!g_gumpManager->m_draggingObject)
	{
		constexpr float kMargin = 2.5f; // pixels of the original art
		// Only what is close enough to be worth the closer tests.
		std::vector<U7Object*> items;
		for (U7Object* obj : g_sortedVisibleObjects)
		{
			if (!canPick(obj) || !obj->CanBePickedUp())
				continue;
			const Vector3 center = Vector3Scale(Vector3Add(obj->m_boundingBox.min, obj->m_boundingBox.max), 0.5f);
			const Vector3 to = Vector3Subtract(center, ray.position);
			const float along = Vector3DotProduct(to, ray.direction);
			const float reach = Vector3Distance(obj->m_boundingBox.min, obj->m_boundingBox.max) * 0.5f + 1.0f;
			if (Vector3LengthSqr(to) - along * along <= reach * reach)
				items.push_back(obj);
		}
		// Halfway out first, then all the way.
		for (int ring = 1; ring <= 2 && !items.empty(); ++ring)
		{
			U7Object* item = nullptr;
			float itemDistance = 0.0f;
			for (int i = 0; i < 8; ++i)
			{
				const float turn = i * PI / 4.0f;
				const float out = kMargin * g_DrawScale * ring * 0.5f;
				const Vector2 beside{ mouse.x + cosf(turn) * out, mouse.y + sinf(turn) * out };
				const Ray besideRay = GetMouseRay(beside, g_camera);
				for (U7Object* obj : items)
				{
					float distance = 0.0f;
					if (!obj->RayHitsDrawn(besideRay, distance))
						continue;
					// Not through a wall or a table top.
					if (best != nullptr && distance > bestDepth + kSceneryGivesWay)
						continue;
					if (item == nullptr || distance < itemDistance)
					{
						item = obj;
						itemDistance = distance;
					}
				}
			}
			if (item != nullptr)
				return item;
		}
	}
	if (best != nullptr)
		return best;

	for (auto node = g_sortedVisibleObjects.rbegin(); node != g_sortedVisibleObjects.rend(); ++node)
	{
		U7Object* obj = *node;
		Vector3 point = { 0, 0, 0 };
		if (!canPick(obj) || !obj->IsWorthClicking() || obj->PickXYZ(point) == -1)
			continue;
		if (CutawayHidesPoint(obj, point, mouse))
			continue;
		if (!CombatPickSkipsAlly(obj))
			return obj;
		if (!ally)
			ally = obj;
	}
	return ally;
}

void UpdateSortedVisibleObjects()
{
	int minCX = 0, maxCX = 0, minCZ = 0, maxCZ = 0;
	GetCameraVisibleChunkRange(minCX, maxCX, minCZ, maxCZ);

	g_sortedVisibleObjects.clear();

	const bool fpCull = g_firstPersonEnabled;
	const float fpRange = std::max(16.0f, g_firstPersonDrawRange);
	const float fpRangePad = 8.0f;   // multi-tile / billboard reach past range
	const float fpRearPad = 12.0f;  // keep nearby props slightly behind the camera
	const float fpMaxDist = fpRange + fpRangePad;
	const float fpMaxDistSqr = fpMaxDist * fpMaxDist;
	Vector3 flatForward = { 0.0f, 0.0f, 1.0f };
	if (fpCull)
	{
		flatForward = Vector3{ cosf(g_firstPersonYaw), 0.0f, sinf(g_firstPersonYaw) };
	}

	for (int x = minCX; x <= maxCX; x++)
	{
		for (int y = minCZ; y <= maxCZ; y++)
		{
			for (auto object : g_chunkObjectMap[x][y])
			{
				// Skip null, dead, or contained objects
				if (!object || object->GetIsDead() || object->m_isContained || !object->m_Visible)
				{
					continue;
				}

				// Invisible non-party actors are not drawn and cannot be picked.
				// Objects with the flag stay in the list and draw with the ghost tint.
				if (object->IsHiddenByInvisibility())
				{
					continue;
				}

				if (fpCull)
				{
					const float dx = object->m_centerPoint.x - g_camera.position.x;
					const float dz = object->m_centerPoint.z - g_camera.position.z;
					const float distSqr = dx * dx + dz * dz;
					if (distSqr > fpMaxDistSqr)
						continue;

					const float dist = sqrtf(distSqr);
					if (dist > fpRearPad)
					{
						const float along = dx * flatForward.x + dz * flatForward.z;
						// Far behind the look direction: skip (keep a small rear pad).
						if (along < -fpRearPad)
							continue;
					}
				}

				object->m_distanceFromCamera = Vector3DistanceSqr(object->m_centerPoint, g_camera.position);
				g_sortedVisibleObjects.push_back(object);
				// Multi-frame FX use TFA isAnimated + native SetFrame cycling in InteractiveDraw.
			}
		}
	}

	std::sort(g_sortedVisibleObjects.begin(), g_sortedVisibleObjects.end(), [](U7Object* a, U7Object* b) { return a->m_distanceFromCamera > b->m_distanceFromCamera; });

	g_objectUnderMousePointer = nullptr;

	// A VR hand at work points for itself; the mouse is parked meanwhile.
	if (VR::HandPick(g_objectUnderMousePointer))
		return;

	// Don't pick objects if mouse is over UI elements
	if (g_mouseOverUI)
	{
		return;
	}

	//  Is a gump open?  Are we over it?  See if there's an object under our mouse.
	if (!g_gumpManager->m_GumpList.empty() && g_gumpManager->IsMouseOverGump() && g_gumpManager->m_gumpUnderMouse != nullptr)
	{
		g_objectUnderMousePointer = g_gumpManager->m_gumpUnderMouse->GetObjectUnderMousePointer();
	}
	else
	{
		g_objectUnderMousePointer = PickWorldObject();
	}

	// Pick cell under mouse pointer
	Ray ray = GetMouseRay(GetWorldPickScreenPosition(), g_camera);
	float pickx = 0.0f;
	float picky = 0.0f;

	Vector3 planeNormal = { 0.0f, 1.0f, 0.0f };
	Vector3 planePoint = { 0.0f, 0.0f, 0.0f };
	float denominator = Vector3DotProduct(ray.direction, planeNormal);

	if (fabsf(denominator) > 0.0001f)
	{
		Vector3 pointToPlane = Vector3Subtract(planePoint, ray.position);
		float t = Vector3DotProduct(pointToPlane, planeNormal) / denominator;
		if (t >= 0.0f)
		{
			Vector3 hitPoint = Vector3Add(ray.position, Vector3Scale(ray.direction, t));
			int x = static_cast<int>(floorf(hitPoint.x));
			int y = static_cast<int>(floorf(hitPoint.z));
			if (x >= 0 && x < 3072 && y >= 0 && y < 3072)
			{
				pickx = static_cast<float>(x);
				picky = static_cast<float>(y);
			}
		}
	}

	g_terrainUnderMousePointer = { pickx, 0.0f, picky };
	g_terrainUnderMousePointer.x = roundf(g_terrainUnderMousePointer.x);
	g_terrainUnderMousePointer.y = roundf(g_terrainUnderMousePointer.y);
	g_terrainUnderMousePointer.z = roundf(g_terrainUnderMousePointer.z);
}

static void ForEachCutawayShader(const std::function<void(Shader&)>& fn)
{
	Shader* shaders[] = {
		&g_worldDefaultShader, &g_cuboidShader, &g_alphaDiscard, &g_u7GlassShader, &g_paletteShader,
		&g_flatLitShader, &g_flatLitPaletteShader, &g_meshIdShader
	};
	for (Shader* shader : shaders)
	{
		if (shader->id > 0)
			fn(*shader);
	}
}

void SetTableClip(float radius, const Matrix& toTable, float width, float height)
{
	const float viewport[2] = { width, height };
	ForEachCutawayShader([&](Shader& shader) {
		SetShaderValue(shader, GetShaderLocation(shader, "tableRadius"), &radius, SHADER_UNIFORM_FLOAT);
		if (radius <= 0.0f)
			return;
		SetShaderValue(shader, GetShaderLocation(shader, "tableViewport"), viewport, SHADER_UNIFORM_VEC2);
		SetShaderValueMatrix(shader, GetShaderLocation(shader, "tableInvViewProj"), toTable);
	});
}

static int s_cutawayExemptState = -1; // last value sent; -1 = unknown

bool AvatarCutawayCutsObject(const U7Object* object)
{
	return s_cutawayActive && StandsBeforeCutawayFocus(object, s_cutawayFocus);
}

void SetAvatarCutawayExempt(bool exempt)
{
	if (!s_cutawayActive)
		return;
	if (s_cutawayExemptState == (exempt ? 1 : 0))
		return;
	s_cutawayExemptState = exempt ? 1 : 0;
	const float value = exempt ? 1.0f : 0.0f;
	ForEachCutawayShader([&](Shader& shader) {
		const int loc = GetShaderLocation(shader, "cutawayExempt");
		if (loc >= 0)
			SetShaderValue(shader, loc, &value, SHADER_UNIFORM_FLOAT);
	});
}

void DisableAvatarCutaway()
{
	SetAvatarCutawayExempt(false);
	s_cutawayActive = false;
	s_cutawayExemptState = -1;
	s_cutawayFocus = nullptr;
	const float off[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	ForEachCutawayShader([&](Shader& shader) {
		const int loc = GetShaderLocation(shader, "cutawayScreen");
		if (loc >= 0)
			SetShaderValue(shader, loc, off, SHADER_UNIFORM_VEC4);
	});
}

// True when every line of sight from the camera to the focus unit passes
// through scenery. Rays go to the center and four inset corners, all at
// waist height; scenery that is hidden (popped roofs), people and creatures,
// floors at or below the unit's feet, and anything a ray starts inside
// (what the unit stands in) never block.
static bool IsCutawayFocusObscured(U7Object* focus, const Vector3& cam)
{
	const BoundingBox& fb = focus->m_boundingBox;
	const Vector3 feet = focus->GetPos();
	const float top = std::max(fb.max.y, feet.y + 1.0f);
	// Waist: a bit below the middle of the figure.
	const float midY = feet.y + (top - feet.y) * 0.45f;
	const float insetX = (fb.max.x - fb.min.x) * 0.25f;
	const float insetZ = (fb.max.z - fb.min.z) * 0.25f;
	const float x0 = fb.min.x + insetX;
	const float x1 = fb.max.x - insetX;
	const float z0 = fb.min.z + insetZ;
	const float z1 = fb.max.z - insetZ;
	constexpr int kRayCount = 5;
	const Vector3 targets[kRayCount] = {
		Vector3{ feet.x, midY, feet.z },
		Vector3{ x0, midY, z0 },
		Vector3{ x1, midY, z0 },
		Vector3{ x0, midY, z1 },
		Vector3{ x1, midY, z1 }
	};

	// Nothing stands much above lift 16: clip each ray there to bound the walk.
	constexpr float kMaxWorldY = 17.0f;
	Ray rays[kRayCount];
	float lens[kRayCount];
	float minX = feet.x;
	float maxX = feet.x;
	float minZ = feet.z;
	float maxZ = feet.z;
	for (int i = 0; i < kRayCount; ++i)
	{
		Vector3 end = cam;
		if (cam.y > kMaxWorldY && cam.y > targets[i].y)
		{
			const float t = (kMaxWorldY - targets[i].y) / (cam.y - targets[i].y);
			if (t < 1.0f)
				end = Vector3Lerp(targets[i], cam, std::max(t, 0.0f));
		}
		const Vector3 d = Vector3Subtract(end, targets[i]);
		lens[i] = Vector3Length(d);
		if (lens[i] < 0.001f)
			return false;
		rays[i] = Ray{ targets[i], Vector3Scale(d, 1.0f / lens[i]) };
		minX = std::min(minX, end.x);
		maxX = std::max(maxX, end.x);
		minZ = std::min(minZ, end.z);
		maxZ = std::max(maxZ, end.z);
	}

	bool blocked[kRayCount] = { false, false, false, false, false };
	int blockedCount = 0;
	const int cx0 = std::clamp(static_cast<int>(floorf((minX - 2.0f) / 16.0f)), 0, 191);
	const int cx1 = std::clamp(static_cast<int>(floorf((maxX + 2.0f) / 16.0f)), 0, 191);
	const int cz0 = std::clamp(static_cast<int>(floorf((minZ - 2.0f) / 16.0f)), 0, 191);
	const int cz1 = std::clamp(static_cast<int>(floorf((maxZ + 2.0f) / 16.0f)), 0, 191);
	for (int cx = cx0; cx <= cx1; ++cx)
	{
		for (int cz = cz0; cz <= cz1; ++cz)
		{
			for (U7Object* object : g_chunkObjectMap[cx][cz])
			{
				if (!object || object == focus || !object->m_Visible || object->m_isContained)
					continue;
				if (object->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC ||
					object->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_MONSTER ||
					object->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_EGG)
					continue;
				const BoundingBox& ob = object->m_boundingBox;
				if (ob.max.y <= feet.y + 0.2f)
					continue;
				for (int i = 0; i < kRayCount; ++i)
				{
					if (blocked[i])
						continue;
					const RayCollision hit = GetRayCollisionBox(rays[i], ob);
					if (hit.hit && hit.distance > 0.05f && hit.distance <= lens[i])
					{
						blocked[i] = true;
						if (++blockedCount == kRayCount)
							return true;
					}
				}
			}
		}
	}
	return false;
}

void SetAvatarCutawayUniforms()
{
	s_cutawayHole.open = false; // Until it is worked out below.
	U7Object* avatar = g_Player ? g_Player->GetAvatarObject() : nullptr;
	// Turn-based combat: the hole follows whoever's turn it is.
	if (g_isCombatMode && g_mainState)
	{
		CombatMode* mode = g_mainState->GetActiveCombatMode();
		if (mode && mode->GetStyle() == CombatStyle::TurnBased)
		{
			const int activeId = static_cast<const TurnBasedCombatMode*>(mode)->GetActiveUnitId();
			if (activeId >= 0)
			{
				U7Object* active = GetObjectFromID(activeId);
				if (active && !active->GetIsDead())
					avatar = active;
			}
		}
	}
	if (!g_cutawayEnabled || g_firstPersonEnabled || !avatar || !avatar->m_Visible)
	{
		DisableAvatarCutaway();
		return;
	}

	// Only cut when the unit can't be seen at all. Stay on briefly after it
	// clears so the hole doesn't flicker at wall edges.
	constexpr double kCutawayHoldSeconds = 0.3;
	static double s_lastObscuredTime = -1000.0;
	static U7Object* s_lastFocus = nullptr;
	if (avatar != s_lastFocus)
	{
		s_lastFocus = avatar;
		s_lastObscuredTime = -1000.0;
	}
	const double now = GetTime();
	if (IsCutawayFocusObscured(avatar, g_camera.position))
		s_lastObscuredTime = now;
	if (now - s_lastObscuredTime > kCutawayHoldSeconds)
	{
		DisableAvatarCutaway();
		return;
	}

	// Tunables.
	constexpr float kWorldRadius = 4.0f;   // hole half-width in tiles
	constexpr float kHoleAspect = 1.6f;    // hole height / width
	constexpr float kFadeFraction = 0.4f;  // outer part of the radius that dithers
	constexpr float kFrontMargin = 0.75f;  // must be this far nearer the camera than the Avatar

	const Matrix view = rlGetMatrixModelview();
	const Matrix proj = rlGetMatrixProjection();
	const Matrix viewProj = MatrixMultiply(view, proj);
	const Matrix invViewProj = MatrixInvert(viewProj);
	const float fbW = static_cast<float>(rlGetFramebufferWidth());
	const float fbH = static_cast<float>(rlGetFramebufferHeight());

	const BoundingBox& ab = avatar->m_boundingBox;
	const Vector3 feet = avatar->GetPos();
	const float top = std::max(ab.max.y, feet.y + 1.0f);
	const Vector3 center{ feet.x, (feet.y + top) * 0.5f, feet.z };

	// World point → framebuffer pixel (origin bottom-left, like gl_FragCoord).
	bool behindCamera = false;
	auto toScreen = [&](Vector3 p) -> Vector2 {
		const Matrix& m = viewProj;
		const float cx = m.m0 * p.x + m.m4 * p.y + m.m8 * p.z + m.m12;
		const float cy = m.m1 * p.x + m.m5 * p.y + m.m9 * p.z + m.m13;
		const float cw = m.m3 * p.x + m.m7 * p.y + m.m11 * p.z + m.m15;
		if (cw <= 0.0001f)
		{
			behindCamera = true;
			return Vector2{ 0, 0 };
		}
		return Vector2{ (cx / cw * 0.5f + 0.5f) * fbW, (cy / cw * 0.5f + 0.5f) * fbH };
	};

	const Vector3 forward = Vector3Normalize(Vector3Subtract(g_camera.target, g_camera.position));
	Vector3 right = Vector3CrossProduct(forward, g_camera.up);
	if (Vector3Length(right) < 0.001f)
		right = Vector3{ 1, 0, 0 };
	right = Vector3Normalize(right);

	const Vector2 c = toScreen(center);
	const Vector2 edge = toScreen(Vector3Add(center, Vector3Scale(right, kWorldRadius)));
	if (behindCamera)
	{
		DisableAvatarCutaway();
		return;
	}
	const float radiusPx = Vector2Distance(c, edge);

	const float screen[4] = { c.x, c.y, radiusPx, radiusPx * kFadeFraction };
	const float avatarVals[4] = { center.x, center.y, center.z, feet.y };
	const float viewVals[4] = { forward.x, forward.y, forward.z, kFrontMargin };
	// Dither cells scale with the draw scale so the pattern stays chunky.
	const float viewport[4] = { fbW, fbH, std::max(1.0f, floorf(g_DrawScale * g_Engine->m_WorldDetail)), kHoleAspect };

	s_cutawayActive = true;
	s_cutawayFocus = avatar;
	s_cutawayFocusCenter = center;
	s_cutawayForward = forward;
	s_cutawayHole = { true, avatar, c, radiusPx, radiusPx * kFadeFraction, kHoleAspect, fbW, fbH, feet.y };
	s_cutawayExemptState = -1;
	// Draws that don't go through U7Object::Draw (terrain, 3D roofs) stay uncut.
	SetAvatarCutawayExempt(true);
	ForEachCutawayShader([&](Shader& shader) {
		int loc = GetShaderLocation(shader, "cutawayScreen");
		if (loc < 0)
			return;
		SetShaderValue(shader, loc, screen, SHADER_UNIFORM_VEC4);
		loc = GetShaderLocation(shader, "cutawayAvatar");
		if (loc >= 0)
			SetShaderValue(shader, loc, avatarVals, SHADER_UNIFORM_VEC4);
		loc = GetShaderLocation(shader, "cutawayView");
		if (loc >= 0)
			SetShaderValue(shader, loc, viewVals, SHADER_UNIFORM_VEC4);
		loc = GetShaderLocation(shader, "cutawayViewport");
		if (loc >= 0)
			SetShaderValue(shader, loc, viewport, SHADER_UNIFORM_VEC4);
		loc = GetShaderLocation(shader, "cutawayInvViewProj");
		if (loc >= 0)
			SetShaderValueMatrix(shader, loc, invViewProj);
	});
}

void UseWorldDefaultShader(Model& model)
{
	if (g_worldDefaultShader.id == 0)
		return;
	const unsigned int defaultId = rlGetShaderIdDefault();
	for (int mi = 0; mi < model.materialCount; ++mi)
	{
		if (model.materials[mi].shader.id == defaultId)
			model.materials[mi].shader = g_worldDefaultShader;
	}
}

void DrawGameWorld(bool drawObjects)
{
	// Before anything draws: every world shader needs this frame's hole.
	SetAvatarCutawayUniforms();

	const double tTerrain0 = GetTime();
	if (g_Terrain)
		g_Terrain->Draw();
	g_perf.msDrawTerrain += (GetTime() - tTerrain0) * 1000.0;

	if (!drawObjects)
		return;

	const double tObj0 = GetTime();

	// Flats are coplanar: camera-distance sort makes draw order flip when you rotate
	// (z-fight flicker). Use fixed world keys for a stable order at any angle.
	// Rugs (object name "rug") must sit under everything else, so they draw first
	// after terrain; other flats still draw after non-flats.
	auto stableFlatLess = [](const U7Object* a, const U7Object* b) {
		if (a->m_Pos.y != b->m_Pos.y)
			return a->m_Pos.y < b->m_Pos.y;
		if (a->m_Pos.z != b->m_Pos.z)
			return a->m_Pos.z < b->m_Pos.z;
		if (a->m_Pos.x != b->m_Pos.x)
			return a->m_Pos.x < b->m_Pos.x;
		return a->m_ID < b->m_ID;
	};

	auto isFlatDraw = [](const U7Object* object) {
		if (!object)
			return false;
		// Prefer the shape's draw type so sorting matches ShapeData::Draw.
		const ShapeDrawType t = object->m_shapeData
			? object->m_shapeData->GetDrawType()
			: object->m_drawType;
		return t == ShapeDrawType::OBJECT_DRAW_FLAT ||
			t == ShapeDrawType::OBJECT_DRAW_ANIMFLAT;
	};

	auto isRugFlat = [](const U7Object* object) {
		if (!object || !object->m_objectData)
			return false;
		// TEXT.FLX labels these "rug" (shapes 188, 483, …).
		const std::string& name = object->m_objectData->m_name;
		return name.size() == 3 &&
			(name[0] == 'r' || name[0] == 'R') &&
			(name[1] == 'u' || name[1] == 'U') &&
			(name[2] == 'g' || name[2] == 'G');
	};

	// TEXT.FLX: "wood roof", "slate roof", "tile roof", "broken roof", etc.
	auto isRoofFlat = [](const U7Object* object) {
		if (!object || !object->m_objectData)
			return false;
		const std::string& name = object->m_objectData->m_name;
		for (size_t i = 0; i + 3 < name.size(); ++i)
		{
			const char c0 = name[i];
			const char c1 = name[i + 1];
			const char c2 = name[i + 2];
			const char c3 = name[i + 3];
			if ((c0 == 'r' || c0 == 'R') &&
				(c1 == 'o' || c1 == 'O') &&
				(c2 == 'o' || c2 == 'O') &&
				(c3 == 'f' || c3 == 'F'))
				return true;
		}
		return false;
	};

	auto nameContainsChimney = [](const U7Object* object) {
		if (!object || !object->m_objectData)
			return false;
		const std::string& name = object->m_objectData->m_name;
		if (name.size() < 7)
			return false;
		for (size_t i = 0; i + 7 <= name.size(); ++i)
		{
			if (std::tolower(static_cast<unsigned char>(name[i])) == 'c' &&
				std::tolower(static_cast<unsigned char>(name[i + 1])) == 'h' &&
				std::tolower(static_cast<unsigned char>(name[i + 2])) == 'i' &&
				std::tolower(static_cast<unsigned char>(name[i + 3])) == 'm' &&
				std::tolower(static_cast<unsigned char>(name[i + 4])) == 'n' &&
				std::tolower(static_cast<unsigned char>(name[i + 5])) == 'e' &&
				std::tolower(static_cast<unsigned char>(name[i + 6])) == 'y')
				return true;
		}
		return false;
	};

	auto overlapXZ = [](const BoundingBox& a, const BoundingBox& b) {
		return a.min.x < b.max.x && a.max.x > b.min.x &&
			a.min.z < b.max.z && a.max.z > b.min.z;
	};

	std::vector<U7Object*> rugs;
	std::vector<U7Object*> roofFlats;
	std::vector<U7Object*> otherFlats;
	std::vector<U7Object*> meshes;
	std::vector<U7Object*> rooftopProps;
	std::unordered_set<U7Object*> rooftopPropSet;
	std::vector<U7Object*> meshRoofTiles;
	rugs.reserve(16);
	roofFlats.reserve(64);
	otherFlats.reserve(64);
	meshes.reserve(16);
	rooftopProps.reserve(16);

	for (U7Object* object : g_sortedVisibleObjects)
	{
		if (!object)
			continue;
		if (isFlatDraw(object))
		{
			if (RoofMeshes::OwnsTile(object))
				// Drawn as part of its 3D roof (RoofMeshes), not as a flat.
				meshRoofTiles.push_back(object);
			else if (isRugFlat(object))
				rugs.push_back(object);
			else if (isRoofFlat(object) && !g_firstPersonEnabled)
				// Third-person: roofs use a separate painter pass (depth-test off).
				// First-person: treat roofs like other flats so depth order is correct.
				roofFlats.push_back(object);
			else
				otherFlats.push_back(object);
		}
		else if (object->m_drawType == ShapeDrawType::OBJECT_DRAW_CUSTOM_MESH_DEFER)
			meshes.push_back(object);
	}

	std::sort(rugs.begin(), rugs.end(), stableFlatLess);
	std::sort(otherFlats.begin(), otherFlats.end(), stableFlatLess);
	std::sort(roofFlats.begin(), roofFlats.end(), stableFlatLess);

	// Third-person roof pass paints with depth-test off, so anything that should
	// sit on the deck (chimneys, Avatar/NPCs on the roof, etc.) must draw after
	// roofs. Characters use a padded feet-vs-roof test — tight bbox overlap
	// misses tile-edge stands on the blacksmith and similar decks.
	auto isRooftopProp = [&](const U7Object* object) -> bool {
		if (!object || roofFlats.empty())
			return false;
		if (nameContainsChimney(object))
			return true;

		const bool isCharacter =
			object->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC ||
			object->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_MONSTER;
		// Expand roof footprint so feet near a diamond edge still count.
		constexpr float kCharacterRoofMargin = 1.25f;

		for (const U7Object* roof : roofFlats)
		{
			if (!roof)
				continue;
			// Characters: allow a little feet-below-deck slop from climb snap.
			const float ySlop = isCharacter ? 0.2f : 0.05f;
			if (object->m_Pos.y + ySlop < roof->m_Pos.y)
				continue;

			if (isCharacter)
			{
				const BoundingBox& rb = roof->m_boundingBox;
				const float x = object->m_Pos.x;
				const float z = object->m_Pos.z;
				if (x >= rb.min.x - kCharacterRoofMargin &&
					x <= rb.max.x + kCharacterRoofMargin &&
					z >= rb.min.z - kCharacterRoofMargin &&
					z <= rb.max.z + kCharacterRoofMargin)
					return true;
			}
			else if (overlapXZ(object->m_boundingBox, roof->m_boundingBox))
			{
				return true;
			}
		}
		return false;
	};

	if (!roofFlats.empty())
	{
		for (U7Object* object : g_sortedVisibleObjects)
		{
			if (!object || isFlatDraw(object))
				continue;
			if (object->m_drawType == ShapeDrawType::OBJECT_DRAW_CUSTOM_MESH_DEFER)
				continue;
			if (isRooftopProp(object))
			{
				rooftopProps.push_back(object);
				rooftopPropSet.insert(object);
			}
		}
	}

	// Rugs first (under furniture, other flats, etc.). Write depth so later
	// geometry occludes them correctly. Polygon offset is for flats only —
	// leaving it on for cuboids/meshes opened seam cracks in-game that the
	// Shape Editor never showed (it does not use DrawGameWorld).
	glEnable(GL_POLYGON_OFFSET_FILL);
	glPolygonOffset(-1.0f, -1.0f);
	for (U7Object* object : rugs)
		object->Draw();
	glDisable(GL_POLYGON_OFFSET_FILL);

	// Non-flats (write depth) — no polygon offset. Skip deferred rooftop props.
	for (U7Object* object : g_sortedVisibleObjects)
	{
		if (!object)
			continue;
		if (isFlatDraw(object))
			continue;
		if (object->m_drawType == ShapeDrawType::OBJECT_DRAW_CUSTOM_MESH_DEFER)
			continue;
		if (rooftopPropSet.count(object))
			continue;
		object->Draw();
	}

	// 3D roofs: real geometry, so normal depth testing and writing.
	RoofMeshes::Draw(meshRoofTiles);

	// Non-roof flats (floors, tables, etc.): depth-test ON so walls/buildings
	// correctly occlude them; depth-write OFF so coplanar flats don't fight.
	glEnable(GL_POLYGON_OFFSET_FILL);
	glPolygonOffset(-1.0f, -1.0f);
	rlDisableDepthMask();
	for (U7Object* object : otherFlats)
		object->Draw();
	rlEnableDepthMask();
	glDisable(GL_POLYGON_OFFSET_FILL);

	// Third-person roofs only: painter's algorithm (depth-test off). Wall-top
	// depth tests punch see-through cracks through alpha-tested diamond edges
	// in isometric view. In first-person, roofs already went into otherFlats.
	if (!roofFlats.empty())
	{
		glEnable(GL_POLYGON_OFFSET_FILL);
		glPolygonOffset(-2.0f, -8.0f);
		rlDisableDepthMask();
		rlDisableDepthTest();
		for (U7Object* object : roofFlats)
			object->Draw();
		rlEnableDepthTest();
		rlEnableDepthMask();
		glDisable(GL_POLYGON_OFFSET_FILL);
	}

	// Rooftop props after the depth-bypass roof pass so chimneys aren't buried.
	for (U7Object* object : rooftopProps)
		object->Draw();

	if (!meshes.empty())
	{
		BeginShaderMode(g_alphaDiscard);
		for (U7Object* object : meshes)
			object->Draw();
		EndShaderMode();
	}

	const double drawObjMs = (GetTime() - tObj0) * 1000.0;
	g_perf.AddMs(g_perf.msDrawObjects, g_perf.maxMsDrawObjects, drawObjMs);
}
Color MakeMeshOutlineIdColor(int objectId)
{
	// Reserve RGB(0,0,0) as "no mesh" in the ID buffer.
	unsigned id = static_cast<unsigned>(objectId) + 1u;
	if (id == 0 || id > 0x00FFFFFFu)
		id = (id % 0x00FFFFFFu) + 1u;
	return Color{
		static_cast<unsigned char>(id & 0xFFu),
		static_cast<unsigned char>((id >> 8) & 0xFFu),
		static_cast<unsigned char>((id >> 16) & 0xFFu),
		255
	};
}

bool ObjectWantsScreenSpaceOutline(U7Object* object)
{
	if (!object || !object->m_shapeData || g_pixelated || !g_meshOutlineSystemReady)
		return false;
	if (!g_useScreenSpaceMeshOutline)
		return false;
	if (!object->m_shapeData->m_meshOutline)
		return false;
	const ShapeDrawType dt = object->m_drawType;
	return dt == ShapeDrawType::OBJECT_DRAW_CUSTOM_MESH ||
		dt == ShapeDrawType::OBJECT_DRAW_CUSTOM_MESH_DEFER;
}

void DrawMeshOutlineIdPass(bool drawObjects)
{
	if (!g_meshOutlineSystemReady || g_pixelated || !g_useScreenSpaceMeshOutline || !drawObjects)
		return;

	auto isRugFlat = [](const U7Object* object) {
		if (!object || !object->m_objectData)
			return false;
		const std::string& name = object->m_objectData->m_name;
		return name.size() == 3 &&
			(name[0] == 'r' || name[0] == 'R') &&
			(name[1] == 'u' || name[1] == 'U') &&
			(name[2] == 'g' || name[2] == 'G');
	};

	auto isFlatDraw = [](const U7Object* object) {
		if (!object)
			return false;
		return object->m_drawType == ShapeDrawType::OBJECT_DRAW_FLAT ||
			object->m_drawType == ShapeDrawType::OBJECT_DRAW_ANIMFLAT;
	};

	BeginTextureMode(g_meshIdTarget);
	ClearBackground(BLANK); // true empty (a=0)
	BeginWorldMode3D(g_camera);

	// ID buffer must replace, not alpha-blend — flat sentinel a=128 has to overwrite
	// mesh a=255, and mesh IDs must not soft-blend into each other.
	rlDisableColorBlend();

	int eyeWidth = 0;
	int eyeHeight = 0;
	const bool drawingEye = VR::DrawingEye(eyeWidth, eyeHeight);
	if (drawingEye)
	{
		// VR can't afford to draw everything again for its depth. The color pass
		// just made the same depth for this eye, so copy that. It has the outlined
		// meshes in it too: pull their IDs a hair closer so they win the tie.
		glBindFramebuffer(GL_READ_FRAMEBUFFER, GetWorldRenderTarget().id);
		glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_meshIdTarget.id);
		glBlitFramebuffer(0, 0, eyeWidth, eyeHeight, 0, 0, eyeWidth, eyeHeight, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
		glBindFramebuffer(GL_FRAMEBUFFER, g_meshIdTarget.id);
		glEnable(GL_POLYGON_OFFSET_FILL);
		glPolygonOffset(-1.0f, -1.0f);
	}
	else
	{
		// Depth occluders so outlines don't bleed through nearer non-outlined geometry.
		// Skip flats here: the color pass draws flats after meshes (roofs with depth
		// bypass), so treating them as solid occluders here leaves mesh IDs under
		// pixels that actually show flat art.
		// 3D roofs are flat-typed tiles drawn as real geometry (RoofMeshes), so
		// they must be occluders too or meshes under/behind a roof get outlined.
		// Deferred meshes use alphaDiscard like the color pass so see-through
		// texels don't hide outlines behind them.
		rlDrawRenderBatchActive();
		glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
		if (g_Terrain)
			g_Terrain->Draw();
		std::vector<U7Object*> occluderRoofTiles;
		std::vector<U7Object*> occluderDeferred;
		for (U7Object* object : g_sortedVisibleObjects)
		{
			if (!object || ObjectWantsScreenSpaceOutline(object))
				continue;
			if (isFlatDraw(object))
			{
				if (RoofMeshes::OwnsTile(object))
					occluderRoofTiles.push_back(object);
				continue;
			}
			if (object->m_drawType == ShapeDrawType::OBJECT_DRAW_CUSTOM_MESH_DEFER)
			{
				occluderDeferred.push_back(object);
				continue;
			}
			object->Draw();
		}
		RoofMeshes::Draw(occluderRoofTiles);
		if (!occluderDeferred.empty())
		{
			BeginShaderMode(g_alphaDiscard);
			for (U7Object* object : occluderDeferred)
				object->Draw();
			EndShaderMode();
		}
		// Flush batched geometry while color writes are still masked.
		rlDrawRenderBatchActive();
		glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	}

	// Collect outlined meshes, then union adjacent same-shape pieces so a
	// multi-part bench (etc.) writes one silhouette ID and doesn't ink seams.
	std::vector<U7Object*> outlined;
	outlined.reserve(64);
	for (U7Object* object : g_sortedVisibleObjects)
	{
		if (!object || !ObjectWantsScreenSpaceOutline(object))
			continue;
		if (!object->m_Visible || object->m_isContained || !object->m_ShouldDraw || !object->m_shapeData)
			continue;
		outlined.push_back(object);
	}

	const int n = static_cast<int>(outlined.size());
	std::vector<int> parent(static_cast<size_t>(n));
	for (int i = 0; i < n; ++i)
		parent[static_cast<size_t>(i)] = i;

	auto findRoot = [&](int i) {
		while (parent[static_cast<size_t>(i)] != i)
		{
			parent[static_cast<size_t>(i)] = parent[static_cast<size_t>(parent[static_cast<size_t>(i)])];
			i = parent[static_cast<size_t>(i)];
		}
		return i;
	};
	auto unite = [&](int a, int b) {
		a = findRoot(a);
		b = findRoot(b);
		if (a == b)
			return;
		// Prefer the lower object id as the canonical outline id.
		if (outlined[static_cast<size_t>(a)]->m_ID <= outlined[static_cast<size_t>(b)]->m_ID)
			parent[static_cast<size_t>(b)] = a;
		else
			parent[static_cast<size_t>(a)] = b;
	};

	auto shapeOf = [](const U7Object* o) -> int {
		if (o->m_shapeData)
			return o->m_shapeData->GetShape();
		return o->m_ObjectType;
	};

	// Multi-piece props that use more than one shape id must share an outline
	// family or seams ink (benches; pole + flag).
	auto outlineFamily = [](int shape) -> int {
		if (shape == 292 || shape == 897)
			return 292; // seat / bench family
		if (shape == 713 || shape == 222 || shape == 232 || shape == 248)
			return 713; // pole + flag family
		return shape;
	};

	// Neighbors: horizontal (XZ touch, similar lift) or vertical stack
	// (shared XZ column — posts with flags mounted above).
	constexpr float kAdjPadXZ = 0.2f;
	constexpr float kAdjMaxDySide = 0.75f;
	constexpr float kAdjMaxYGapStack = 3.0f;
	auto adjacentOutlineFamily = [&](const U7Object* a, const U7Object* b) -> bool {
		if (outlineFamily(shapeOf(a)) != outlineFamily(shapeOf(b)))
			return false;
		const BoundingBox& aa = a->m_boundingBox;
		const BoundingBox& bb = b->m_boundingBox;
		const bool xzNear =
			aa.min.x - kAdjPadXZ < bb.max.x && aa.max.x + kAdjPadXZ > bb.min.x &&
			aa.min.z - kAdjPadXZ < bb.max.z && aa.max.z + kAdjPadXZ > bb.min.z;
		if (!xzNear)
			return false;

		// Side-by-side (benches, twin posts).
		if (fabsf(a->m_Pos.y - b->m_Pos.y) <= kAdjMaxDySide)
			return true;

		// Vertical stack: gap between Y extents (flag above post, etc.).
		float yGap = 0.0f;
		if (aa.max.y < bb.min.y)
			yGap = bb.min.y - aa.max.y;
		else if (bb.max.y < aa.min.y)
			yGap = aa.min.y - bb.max.y;
		return yGap <= kAdjMaxYGapStack;
	};

	for (int i = 0; i < n; ++i)
	{
		for (int j = i + 1; j < n; ++j)
		{
			if (adjacentOutlineFamily(outlined[static_cast<size_t>(i)], outlined[static_cast<size_t>(j)]))
				unite(i, j);
		}
	}

	for (int i = 0; i < n; ++i)
	{
		U7Object* object = outlined[static_cast<size_t>(i)];
		const int root = findRoot(i);
		const int outlineId = outlined[static_cast<size_t>(root)]->m_ID;
		Color idColor = MakeMeshOutlineIdColor(outlineId);
		// FP distance fade: meshId.fs writes fragColor.a into the ID buffer so
		// meshOutline.fs can soft-ink the ring with the mesh.
		const float fade = GetFirstPersonViewFade(object->m_centerPoint);
		if (fade <= 0.02f)
			continue;
		idColor.a = static_cast<unsigned char>(std::clamp(
			static_cast<int>(std::lround(255.0f * fade)), 0, 255));
		object->m_shapeData->DrawMeshId(
			Vector3Add(object->m_Pos, object->m_instanceOffset), object->m_Angle, idColor,
			object->m_instanceScale, object->m_instanceYaw);
	}

	if (drawingEye)
	{
		rlDrawRenderBatchActive();
		glDisable(GL_POLYGON_OFFSET_FILL);
	}

	// Mark non-rug flat coverage with mid-alpha sentinel (not true empty). Presence
	// edges ignore mesh↔flat so we don't double-ink sprites that already have borders.
	glDepthMask(GL_FALSE);
	glEnable(GL_POLYGON_OFFSET_FILL);
	glPolygonOffset(-1.0f, -1.0f);
	for (U7Object* object : g_sortedVisibleObjects)
	{
		if (!object || !object->m_shapeData || !isFlatDraw(object) || isRugFlat(object))
			continue;
		if (!object->m_Visible || object->m_isContained || !object->m_ShouldDraw)
			continue;
		object->m_shapeData->DrawFlatIdClear(Vector3Add(object->m_Pos, object->m_instanceOffset),
			object->m_Angle + object->m_instanceYaw, object->m_instanceScale);
	}
	glDisable(GL_POLYGON_OFFSET_FILL);
	glDepthMask(GL_TRUE);

	rlEnableColorBlend();

	EndMode3D();
	EndTextureMode();
}

void BlitWorldWithMeshOutline()
{
	RenderTexture2D& worldRT = GetWorldRenderTarget();
	const Rectangle src{
		0, 0,
		float(worldRT.texture.width),
		float(worldRT.texture.height)
	};
	// The window, or one eye's picture in VR.
	int outWidth = int(g_Engine->m_ScreenWidth);
	int outHeight = int(g_Engine->m_ScreenHeight);
	const bool drawingEye = VR::DrawingEye(outWidth, outHeight);
	const Rectangle dest{
		0, float(outHeight),
		float(outWidth),
		-float(outHeight)
	};

	const bool doScreenSpace = g_meshOutlineSystemReady && g_useScreenSpaceMeshOutline && !g_pixelated;
	if (!doScreenSpace)
	{
		DrawTexturePro(worldRT.texture, src, dest, { 0, 0 }, 0, WHITE);
		DisableAvatarCutaway();
		return;
	}

	const float res[2] = {
		float(worldRT.texture.width),
		float(worldRT.texture.height)
	};
	// Thickness = base × drawScale at closest zoom; shrinks as camera zooms out
	// so borders don't look heavier in screen space when the world shrinks.
	float closeLimit = 18.0f;
	if (g_Engine)
	{
		const float cfgClose = g_Engine->m_EngineConfig.GetNumber("camera_close_limit");
		if (cfgClose > 0.0f)
			closeLimit = cfgClose;
	}
	const float zoomFactor = closeLimit / std::max(g_cameraDistance, closeLimit);
	// Two-sided ring (mesh rim + true-empty exterior); flat sentinel blocks flat pixels.
	const float scaledThickness = drawingEye
		? g_meshOutlineThickness * outHeight / 1080.0f
		: g_meshOutlineThickness * g_DrawScale * g_Engine->m_WorldDetail * zoomFactor;
	SetShaderValue(g_meshOutlineShader, g_meshOutlineResolutionLoc, res, SHADER_UNIFORM_VEC2);
	SetShaderValue(g_meshOutlineShader, g_meshOutlineThicknessLoc, &scaledThickness, SHADER_UNIFORM_FLOAT);

	BeginShaderMode(g_meshOutlineShader);
	if (g_meshOutlineIdSamplerLoc >= 0)
		SetShaderValueTexture(g_meshOutlineShader, g_meshOutlineIdSamplerLoc, g_meshIdTarget.texture);
	DrawTexturePro(worldRT.texture, src, dest, { 0, 0 }, 0, WHITE);
	EndShaderMode();
	DisableAvatarCutaway();
}

void DrawGameWorldFrame(bool drawObjects, bool skyDome)
{
	if (VR::ImmersiveView())
	{
		VR::DrawEyes([&]()
		{
			// Always the dome: the flat sky panel only covers one direction.
			if (g_WeatherSystem)
				g_WeatherSystem->DrawSkyLayer(g_camera, true);
			DrawGameWorld(drawObjects);
		}, drawObjects);
		return;
	}

	const bool worldToRT = g_useScreenSpaceMeshOutline || g_pixelated;
	if (worldToRT)
		BeginTextureMode(GetWorldRenderTarget());

	// FP horizon stop (sky clear); third-person stays black via GetSkyClearColor.
	ClearBackground(g_WeatherSystem ? g_WeatherSystem->GetSkyClearColor() : Color{ 0, 0, 0, 255 });
	BeginWorldMode3D(g_camera);
	// FP-only sky fill + high clouds (Weather 07); no-op in third-person.
	if (g_WeatherSystem)
	{
		g_WeatherSystem->DrawSkyLayer(g_camera, skyDome);
	}
	DrawGameWorld(drawObjects);
	EndMode3D();

	if (worldToRT)
	{
		EndTextureMode();
		DrawMeshOutlineIdPass(drawObjects);
		BlitWorldWithMeshOutline();
	}
}

Vector3 GetRadialVector(float partitions, float thispartition)
{
	float finalpartition = ((PI * 2) / partitions) * thispartition;

	return Vector3{ cos(finalpartition), 0, sin(finalpartition) };
}

unsigned int g_CurrentUnitID = 0;

unsigned int GetNextID() { return g_CurrentUnitID++; }

U7Object* AddObject(int shapenum, int framenum, int id, float x, float y, float z)
{
	if (shapenum == 739 && x == 968 && z == 2292)
	{
		Log("Stop here.");
	}

	g_objectList.emplace(id, make_unique<U7Object>());

	U7Object* temp = g_objectList[id].get();
	// Object base class defaults m_ID to -1. Set the real id BEFORE Init/SetPos
	// so any code that reads m_ID during setup never sees the sentinel.
	temp->m_ID = id;
	temp->Init("Data/Units/Walker.cfg", shapenum, framenum);
	temp->m_ID = id; // Init must not clear it; keep explicit in case subclasses change
	// SetInitialPos → SetPos → UpdateObjectChunk already registers the object.
	// A second AssignObjectChunk here duplicated every unit in its spawn chunk;
	// after the first chunk cross a stale ghost stayed behind and interest sim
	// ran Update() twice (~2x walk speed) until that chunk left the interest radius.
	temp->SetInitialPos(Vector3{ x, y, z });

	// Notify pathfinding grid if this is a non-walkable object
	if (temp->m_objectData && temp->m_objectData->m_isNotWalkable)
	{
		NotifyPathfindingGridUpdate((int)x, (int)z);
	}

	return g_objectList[id].get();
}

void HideObject(int shapenum, int framenum, float x, float y, float z)
{
	int hideCount = 0;

	bool matched = false;
	int xInt = int(x);
	int yInt = int(z);
	int xPos = 0;
	int yPos = 0;
	int xMax = 192;
	int yMax = 192;
	xPos = (xInt - (xInt % 16)) / 16;
	yPos = (yInt - (yInt % 16)) / 16;
	if (xPos >= 0 && xPos < xMax && yPos >= 0 && yPos < yMax)
	{
		for (auto object : g_chunkObjectMap[int(xPos)][int(yPos)])
		{
			if (object->m_Pos.x == x && object->m_Pos.y == y && object->m_Pos.z == z)
			{
				object->Hide();
				hideCount++;
				matched = true;
				break;
			}
		}
	}
}

void MorphObject(int shapenum, int framenum, float x, float y, float z, float nux, float nuy, float nuz, const std::string& modelName, const std::string& imageName, ShapeDrawType drawType)
{
	int hideCount = 0;

	bool matched = false;
	int xInt = int(x);
	int yInt = int(z);
	int xPos = 0;
	int yPos = 0;
	int xMax = 192;
	int yMax = 192;
	xPos = (xInt - (xInt % 16)) / 16;
	yPos = (yInt - (yInt % 16)) / 16;
	if (xPos >= 0 && xPos < xMax && yPos >= 0 && yPos < yMax)
	{
		for (auto object : g_chunkObjectMap[int(xPos)][int(yPos)])
		{
			if (object->m_Pos.x == x && object->m_Pos.y == y && object->m_Pos.z == z)
			{
				object->m_customMeshName = modelName;
				// draw pos of roof object is offset from the top left sooo I should fix that or something
				object->m_anchorPos = Vector3{ -4.125f + nux, 0.0f + nuy, -4.125f - nuz };
				object->Morph(ShapeDrawType::OBJECT_DRAW_CUSTOM_MESH_DEFER);
				hideCount++;
				matched = true;
				break;
			}
		}
	}
	//AddConsoleString("Morphed " + std::to_string(hideCount) + " objects in the Trinsic area.", GREEN);
}

void MorphAnimFlat(int shapeNum, int frameNum, int numFrames) {
	// Legacy entry point from roofimages.csv morphanim rows.
	// Animation is native SetFrame cycling for TFA isAnimated shapes — no shapesprite strips.
	(void)frameNum;
	if (shapeNum < 0 || shapeNum >= 1024 || numFrames < 2)
	{
		return;
	}
	// Ensure frame count is available if load-time count was missing.
	if (g_shapeTable[shapeNum][0].m_numFrames < numFrames)
	{
		const int count = std::min(numFrames, 32);
		for (int f = 0; f < count; ++f)
		{
			if (g_shapeTable[shapeNum][f].m_texture != nullptr)
			{
				g_shapeTable[shapeNum][f].m_numFrames = count;
			}
		}
	}
}

void MorphRoof(int roofId, int shapeNum, int frameNum, float x, float y, float z, float nux, float nuy, float nuz)
{
	int hideCount = 0;
	bool matched = false;
	int xInt = int(x);
	int yInt = int(z);
	int xPos = 0;
	int yPos = 0;
	int xMax = 192;
	int yMax = 192;
	xPos = (xInt - (xInt % 16)) / 16;
	yPos = (yInt - (yInt % 16)) / 16;
	if (xPos >= 0 && xPos < xMax && yPos >= 0 && yPos < yMax)
	{
		for (auto object : g_chunkObjectMap[int(xPos)][int(yPos)])
		{
			if (object->m_Pos.x == x && object->m_Pos.y == y && object->m_Pos.z == z)
			{
				object->m_customMeshName = "Models/3dmodels/roof_" + std::to_string(roofId) + ".glb";
				std::string imagePath = "Images/roof/roof_" + std::to_string(roofId) + ".png";
				// draw pos of roof object is offset from the top left sooo I should fix that or something
				object->m_anchorPos = Vector3{ -4.125f + nux, 0.0f + nuy, -4.125f - nuz };
				object->Morph(imagePath.c_str(), ShapeDrawType::OBJECT_DRAW_CUSTOM_MESH_DEFER);
				//AddConsoleString("It's morphing time! " + object->m_customMeshName, GREEN);
				hideCount++;
				matched = true;
				break;
			}
		}
	}
	//AddConsoleString("Morphed " + std::to_string(hideCount) + " roof objects in the area.", GREEN);
}

void BakeImageShapeFrames(int shapeNum, int startFrame, int maxFrames, int tileSizeX, int tileSizeY) {
	//AddConsoleString("Baking sprite images... ", GREEN);
	std::string objType = "shapesprite";
	std::string s_objId = std::to_string(shapeNum);
	std::string s_objFrame = std::to_string(startFrame);
	std::string objFolder = "Images/" + objType;
	std::filesystem::create_directories(objFolder.c_str());
	std::string imagePath = "Images/" + objType + "/" + objType + "_" + s_objId + "_" + s_objFrame + ".png";
	int borderSize = 0;
	int tileCountX = maxFrames - startFrame;
	int tileCountY = 1;
	if (FileExists(imagePath.c_str())) {
		Log("sprite image " + imagePath + " already exists, skipping generation.");
	}
	else {
		Log("sprite image " + imagePath + " does not exist, generating.");
		int imgSzeX = (tileSizeX * tileCountX);
		int imgSzeY = (tileSizeY * tileCountY);
		Image frameImage = GenImageColor(imgSzeX, imgSzeY, Color{ 0, 0, 0, 0 });
		float x = 0.0f;
		float z = 0.0f;
		float thisx = x;
		float thisz = z;
		int xInt = int(x);
		int yInt = int(z);
		int xPx = 0;
		int yPx = 0;
		int j = 0;
		int i = startFrame;
		thisz = z + (j * tileSizeY);
		i = 0;
		while (i < maxFrames) {
			thisx = x + ((i-startFrame) * tileSizeX);
			xInt = int(thisx);
			yInt = int(thisz);
			int framenum = i;
			ShapeData& m_shapeData = g_shapeTable[shapeNum][framenum];
			//xPx = (i * tileSizeX * borderSize) + borderSize * (tileSizeX + 1);
			//yPx = (j * tileSizeY * borderSize) + borderSize * (tileSizeY + 1);
			xPx = (i * tileSizeX) + (tileSizeX);
			yPx = (j * tileSizeY) + (tileSizeY);
			//float dstPosX = float(xPx - m_shapeData.m_pixelOffsetX);
			//float dstPosY = float(yPx - m_shapeData.m_pixelOffsetY);
			float dstPosX = float(xPx - m_shapeData.m_pixelOffsetX);
			float dstPosY = float(yPx - m_shapeData.m_pixelOffsetY);
			//Log("Loading shape palette " + std::to_string(xPx) + ", " + std::to_string(yPx) + " | " + std::to_string(dstPosX) + ", " + std::to_string(dstPosY) + " to sprite image!" + std::to_string(m_shapeData.m_pixelOffsetX) + ", " + std::to_string(m_shapeData.m_pixelOffsetY) + " shapeFrame[" + std::to_string(shapeNum) + ":" + std::to_string(framenum) + "]", "anims.log");
			ImageDraw(&frameImage,
				m_shapeData.m_texture->m_OriginalImage,
				Rectangle{ 0, 0, float(m_shapeData.m_texture->width), float(m_shapeData.m_texture->height) },
				Rectangle{
					dstPosX,
					dstPosY,
					float(m_shapeData.m_texture->width),
					float(m_shapeData.m_texture->height) },
					WHITE);
			i++;
		}
		//Log("Exporting sprite image to " + imagePath, "anims.log");
		ExportImage(frameImage, imagePath.c_str());
	}
}

void BakeImageRoof(int objId, int xOfs, float y, int tileSizeX, int tileSizeY, int borderSize, int tileCountX, int tileCountY) {
	//AddConsoleString("Baking roof images... ", GREEN);
	std::string objType = "roof";
	std::string s_objId = std::to_string(objId);
	int posStart = objId + xOfs;
	std::string objFolder = "Images/" + objType;
	std::filesystem::create_directories(objFolder.c_str());
	std::string imagePath = "Images/" + objType + "/" + objType + "_" + s_objId + ".png";
	if (FileExists(imagePath.c_str())) {
		Log("Roof image " + imagePath + " already exists, skipping generation.");
	}
	else {
		Log("Roof image " + imagePath + " does not exist, generating.");
		int imgSzeX = (tileSizeX * borderSize * tileCountX) + (borderSize * 2);
		int imgSzeY = (tileSizeY * borderSize * tileCountY) + (borderSize * 2);
		Image frameImage = GenImageColor(imgSzeX, imgSzeY, Color{ 0, 0, 0, 0 });

		float x = float(posStart % 3072);
		float z = float(posStart - int(x)) / 3072;
		float thisx = x;
		float thisz = z;

		int hideCount = 0;

		bool matched = false;
		int xInt = int(x);
		int yInt = int(z);
		int xPos = 0;
		int yPos = 0;
		int xPx = 0;
		int yPx = 0;
		int xMax = 192;
		int yMax = 192;
		int j = 0;
		int i = 0;
		while (j < tileCountY) {
			thisz = z + (j * tileSizeY);
			i = 0;
			while (i < tileCountX) {
				thisx = x + (i * tileSizeX);
				xInt = int(thisx);
				yInt = int(thisz);
				xPos = (xInt - (xInt % 16)) / 16;
				yPos = (yInt - (yInt % 16)) / 16;
				if (xPos >= 0 && xPos < xMax && yPos >= 0 && yPos < yMax)
				{
					for (auto object : g_chunkObjectMap[int(xPos)][int(yPos)])
					{
						if (object->m_Pos.x == thisx && object->m_Pos.y == y && object->m_Pos.z == thisz)
						{
							int shapenum = object->m_ObjectType;
							int framenum = object->m_Frame;
							ShapeData& m_shapeData = g_shapeTable[shapenum][framenum];
							xPx = (i * tileSizeX * borderSize) + borderSize * (tileSizeX + 1);
							yPx = (j * tileSizeY * borderSize) + borderSize * (tileSizeY + 1);
							float dstPosX = float(xPx - m_shapeData.m_pixelOffsetX);
							float dstPosY = float(yPx - m_shapeData.m_pixelOffsetY);
							//Log("Loading shape frame " + std::to_string(xPx) + ", " + std::to_string(yPx) + " | " + std::to_string(dstPosX) + ", " + std::to_string(dstPosY) + " to roof image!" + std::to_string(m_shapeData.m_pixelOffsetX) + ", " + std::to_string(m_shapeData.m_pixelOffsetY) + " shapeFrame[" + std::to_string(shapenum) + ":" + std::to_string(framenum) + "]");
							ImageDraw(&frameImage,
								m_shapeData.m_texture->m_OriginalImage,
								Rectangle{ 0, 0, float(m_shapeData.m_texture->width), float(m_shapeData.m_texture->height) },
								Rectangle{
									dstPosX,
									dstPosY,
									float(m_shapeData.m_texture->width),
									float(m_shapeData.m_texture->height) },
									WHITE);
							//AddConsoleString("WARNING: Shape: " + std::to_string(shapenum) + ", Frame: " + std::to_string(framenum) + ", File: " + filename, YELLOW);
							matched = true;
						}
					}
				}
				i++;
			}
			j++;
		}
		ExportImage(frameImage, imagePath.c_str());
	}
}

void UpdateObjectChunk(U7Object* object, Vector3 fromPos)
{
	if (object == nullptr)
		return;

	Vector2 fromChunkPos = Vector2{ floor(fromPos.x / 16), floor(fromPos.z / 16) };
	Vector2 toChunkPos = object->GetChunkPos();

	const int fromX = static_cast<int>(fromChunkPos.x);
	const int fromY = static_cast<int>(fromChunkPos.y);
	const int toX = static_cast<int>(toChunkPos.x);
	const int toY = static_cast<int>(toChunkPos.y);

	auto inBounds = [](int x, int y) { return x >= 0 && x < 192 && y >= 0 && y < 192; };
	auto eraseAll = [](std::vector<U7Object*>& chunk, U7Object* obj) {
		chunk.erase(std::remove(chunk.begin(), chunk.end(), obj), chunk.end());
	};
	auto pushUnique = [](std::vector<U7Object*>& chunk, U7Object* obj) {
		if (std::find(chunk.begin(), chunk.end(), obj) == chunk.end())
			chunk.push_back(obj);
	};

	if (toX == fromX && toY == fromY)
	{
		// Same chunk: ensure exactly one registration (repairs prior duplicates).
		if (inBounds(toX, toY))
		{
			auto& chunk = g_chunkObjectMap[toX][toY];
			eraseAll(chunk, object);
			chunk.push_back(object);
		}
		return;
	}

	if (inBounds(fromX, fromY))
		eraseAll(g_chunkObjectMap[fromX][fromY], object);

	if (inBounds(toX, toY))
		pushUnique(g_chunkObjectMap[toX][toY], object);
}

void AssignObjectChunk(U7Object* object)
{
	if (object == nullptr)
		return;

	int i = static_cast<int>(object->m_Pos.x / 16);
	int j = static_cast<int>(object->m_Pos.z / 16);
	if (i < 0 || i >= 192 || j < 0 || j >= 192)
		return;

	auto& chunk = g_chunkObjectMap[i][j];
	if (std::find(chunk.begin(), chunk.end(), object) == chunk.end())
		chunk.push_back(object);
}

void UnassignObjectChunk(U7Object* object)
{
	if (object == nullptr)
		return;

	int i = static_cast<int>(object->m_Pos.x / 16);
	int j = static_cast<int>(object->m_Pos.z / 16);
	if (i < 0 || i >= 192 || j < 0 || j >= 192)
		return;

	auto& chunk = g_chunkObjectMap[i][j];
	chunk.erase(std::remove(chunk.begin(), chunk.end(), object), chunk.end());
}

std::vector<FlyingProjectile> g_flyingProjectiles;

namespace {
	void DestroyProjectileObject(int objectId)
	{
		U7Object* obj = GetObjectFromID(objectId);
		if (!obj)
			return;
		UnassignObjectChunk(obj);
		if (g_SoundSystem)
			g_SoundSystem->StopLoopingSoundEffect(objectId);
		obj->SetIsDead(true);
		obj->m_Visible = false;
	}
}

namespace
{
	// SHAPES.VGA frames 8–23: 16 compass facings (N … NNW).
	bool ShapeHasProjectileFacingBank(int shape)
	{
		if (shape <= 0 || shape >= 1024)
			return false;
		for (int f = 8; f <= 23; ++f)
		{
			if (!g_shapeTable[shape][f].IsValid())
				return false;
		}
		return true;
	}

	// Douse 540 / Poison 424 / Death Bolt 527: frames 1–7 empty, 8–23 facings.
	// Fire bolt 856 keeps frames 0–4 as a spin cycle (also has 8–23, but is not ammo).
	bool ShapeHasDirectionalProjectileFrames(int shape)
	{
		if (!ShapeHasProjectileFacingBank(shape))
			return false;
		int emptyMid = 0;
		for (int f = 1; f <= 7; ++f)
		{
			if (!g_shapeTable[shape][f].IsValid())
				++emptyMid;
		}
		return emptyMid >= 5;
	}

	// Arrows/bolts: inventory angles in 0–4, empty 5–7, flight facings in 8–23.
	// They fail the spell-bolt emptyMid test, so key off AMMO.DAT instead.
	bool IsAmmoProjectileShape(int shape)
	{
		return GetAmmoData(shape) != nullptr;
	}

	// Same compass basis as find_direction / UC_FACE_DIR: 0° = north (−Z),
	// clockwise, +X east. 16 sectors → SHAPES.VGA frames 8–23.
	int ProjectileDirectionalFrame(float dx, float dz)
	{
		if (dx * dx + dz * dz < 1e-8f)
			return 8; // N
		float degrees = atan2f(dx, -dz) * (180.0f / 3.14159265f);
		if (degrees < 0.0f)
			degrees += 360.0f;
		int dir16 = static_cast<int>((degrees + 11.25f) / 22.5f) % 16;
		if (dir16 < 0)
			dir16 += 16;
		return 8 + dir16;
	}

	// Facing bank, held ammo frame, or the spin cycle used by fire bolts.
	void ApplyProjectileAppearance(U7Object* bolt, FlyingProjectile& proj, int shape, float dx, float dz)
	{
		proj.directionalFrames = ShapeHasDirectionalProjectileFrames(shape)
			|| (IsAmmoProjectileShape(shape) && ShapeHasProjectileFacingBank(shape));
		proj.animFrameList.clear();
		proj.animIndex = 0;
		if (proj.directionalFrames)
		{
			bolt->SetFrame(ProjectileDirectionalFrame(dx, dz));
		}
		else if (IsAmmoProjectileShape(shape))
		{
			int frame = 0;
			for (int f = 0; f < 32; ++f)
			{
				if (g_shapeTable[shape][f].IsValid())
				{
					frame = f;
					break;
				}
			}
			proj.animFrameList.push_back(frame);
			bolt->SetFrame(frame);
		}
		else
		{
			const int declared = std::max(1, g_shapeTable[shape][0].m_numFrames);
			for (int f = 0; f < declared && f < 32; ++f)
			{
				ShapeData& sd = g_shapeTable[shape][f];
				if (!sd.IsValid())
				{
					if (!proj.animFrameList.empty())
						break;
					continue;
				}
				proj.animFrameList.push_back(f);
			}
			if (proj.animFrameList.empty())
				proj.animFrameList.push_back(0);
			bolt->SetFrame(proj.animFrameList[0]);
		}
	}
}

bool IsFireProjectileLightShape(int shape)
{
	// textflx: 9 fireball, 856 fire bolt (Vas Flam / Fire Blast), 857 dragon breath.
	return shape == 9 || shape == 856 || shape == 857;
}

bool ObjectEmitsDynamicLight(const U7Object* obj)
{
	if (!obj || !obj->m_objectData)
		return false;
	if (obj->m_objectData->m_isLightSource)
		return true;
	return obj->m_isProjectile && IsFireProjectileLightShape(obj->m_ObjectType);
}

bool SpawnFlyingProjectile(int shape, int fromId, int toId, float speed, int damage, int damageType,
	int weaponShape, int ammoShape)
{
	U7Object* from = GetObjectFromID(fromId);
	U7Object* to = GetObjectFromID(toId);
	if (!from || !to || shape <= 0 || shape >= 1024)
		return false;

	const int objectId = static_cast<int>(GetNextID());
	Vector3 spawnPos = from->m_Pos;
	// Launch near the caster billboard center (same lift DrawWalkBillboard uses).
	float casterLift = 1.4f;
	if (from->m_shapeData && from->m_shapeData->m_Dims.y > 0.1f)
		casterLift = from->m_shapeData->m_Dims.y * 0.62f;
	spawnPos.y += casterLift;
	Vector3 targetPos = to->m_Pos;
	float targetLift = 0.9f;
	if (to->m_shapeData && to->m_shapeData->m_Dims.y > 0.1f)
		targetLift = to->m_shapeData->m_Dims.y * 0.45f;
	targetPos.y += targetLift;

	U7Object* bolt = AddObject(shape, 0, objectId, spawnPos.x, spawnPos.y, spawnPos.z);
	if (!bolt)
		return false;

	bolt->m_isProjectile = true;
	bolt->m_Visible = true;
	bolt->m_ShouldDraw = true;
	bolt->m_isContained = false;
	// AddObject may have marked the spawn tile blocked; refresh so missiles don't stick.
	if (bolt->m_objectData && bolt->m_objectData->m_isNotWalkable)
		NotifyPathfindingGridUpdate(static_cast<int>(spawnPos.x), static_cast<int>(spawnPos.z));
	bolt->SetDest(targetPos);
	if (speed > 0.1f)
		bolt->m_speed = speed;

	FlyingProjectile proj;
	proj.objectId = objectId;
	proj.targetId = toId;
	proj.attackerId = fromId;
	proj.targetPos = targetPos;
	proj.damage = damage;
	proj.damageType = damageType;
	proj.weaponShape = weaponShape;
	proj.ammoShape = ammoShape;
	proj.speed = (speed > 0.1f) ? speed : 16.0f;
	proj.animAccum = 0.0f;
	proj.animIndex = 0;
	// Spell bolts with empty 1–7, or ammo arrows/bolts with a facing bank: orient
	// to flight heading. Ammo without that bank holds one frame.
	const float dx0 = targetPos.x - spawnPos.x;
	const float dz0 = targetPos.z - spawnPos.z;
	ApplyProjectileAppearance(bolt, proj, shape, dx0, dz0);
	g_flyingProjectiles.push_back(proj);
	return true;
}

bool SpawnTrapProjectile(int shape, int attackerId, Vector3 from, Vector3 dest, float speed,
	int weaponShape, int ammoShape, bool noBlocking)
{
	if (shape <= 0 || shape >= 1024 || attackerId < 0)
		return false;

	const int objectId = static_cast<int>(GetNextID());
	U7Object* bolt = AddObject(shape, 0, objectId, from.x, from.y, from.z);
	if (!bolt)
		return false;

	bolt->m_isProjectile = true;
	bolt->m_Visible = true;
	bolt->m_ShouldDraw = true;
	bolt->m_isContained = false;
	if (bolt->m_objectData && bolt->m_objectData->m_isNotWalkable)
		NotifyPathfindingGridUpdate(static_cast<int>(from.x), static_cast<int>(from.z));
	bolt->SetDest(dest);
	if (speed > 0.1f)
		bolt->m_speed = speed;

	FlyingProjectile proj;
	proj.objectId = objectId;
	proj.targetId = -1;
	proj.attackerId = attackerId;
	proj.targetPos = dest;
	proj.damage = 0;
	proj.damageType = 0;
	proj.weaponShape = weaponShape;
	proj.ammoShape = ammoShape;
	proj.speed = (speed > 0.1f) ? speed : 16.0f;
	proj.animAccum = 0.0f;
	proj.trapSeek = true;
	proj.noBlocking = noBlocking;
	ApplyProjectileAppearance(bolt, proj, shape, dest.x - from.x, dest.z - from.z);
	g_flyingProjectiles.push_back(proj);
	return true;
}

bool HasFlyingProjectileFrom(int attackerId)
{
	if (attackerId <= 0)
		return false;
	for (const FlyingProjectile& proj : g_flyingProjectiles)
	{
		if (proj.attackerId == attackerId)
			return true;
	}
	return false;
}

bool MarkNewestFlyingProjectilePauseCasterOnHit(int attackerId)
{
	for (int i = static_cast<int>(g_flyingProjectiles.size()) - 1; i >= 0; --i)
	{
		if (g_flyingProjectiles[static_cast<size_t>(i)].attackerId == attackerId)
		{
			g_flyingProjectiles[static_cast<size_t>(i)].pauseCasterOrdersOnHit = true;
			return true;
		}
	}
	return false;
}

namespace
{
	// Exult Explosion_effect: at frame (count / 4), radius = frame width / 16.
	// Sprite 4 frame 3 is 80px (5 tiles). Sprite 19 frame 1 is 23px (1 tile).
	int ExplosionRadiusTiles(int sprite, int fallback)
	{
		if (sprite >= 0 && sprite < static_cast<int>(g_spriteTable.size()))
		{
			const auto& frames = g_spriteTable[static_cast<size_t>(sprite)];
			if (!frames.empty())
			{
				const int fr = static_cast<int>(frames.size()) / 4;
				const int idx = std::min(fr, static_cast<int>(frames.size()) - 1);
				const int radius = frames[static_cast<size_t>(idx)].width / 16;
				if (radius > 0)
				{
					return radius;
				}
			}
		}
		return fallback;
	}

	int TileChebyshev(const U7Object* a, const U7Object* b)
	{
		const int dx = std::abs(static_cast<int>(std::floor(a->m_Pos.x)) - static_cast<int>(std::floor(b->m_Pos.x)));
		const int dz = std::abs(static_cast<int>(std::floor(a->m_Pos.z)) - static_cast<int>(std::floor(b->m_Pos.z)));
		const int dy = std::abs(static_cast<int>(std::floor(a->m_Pos.y)) - static_cast<int>(std::floor(b->m_Pos.y)));
		return std::max(dx, std::max(dz, dy));
	}

	// Shared Explosion_effect. explosion=true: no miss roll, no second detonation.
	// Armor can still soak the hit to 0. The attacker is included when in range.
	// Lightning (807) and other WEAPONS.DAT explodes bits stay single-target.
	// radiusFallback is used only when the sprite frames are not loaded.
	void DetonateExplosion(U7Object* attacker, U7Object* target,
		int weaponShape, int ammoShape, int sprite, int sfx, int radiusFallback)
	{
		if (!target)
			return;

		Vector3 pos = target->m_Pos;
		if (target->m_shapeData && target->m_shapeData->m_Dims.y > 0.1f)
		{
			pos.y += target->m_shapeData->m_Dims.y * 0.5f;
		}
		if (g_SpriteEffectSystem)
		{
			g_SpriteEffectSystem->Spawn(sprite, pos);
		}
		if (g_SoundSystem && sfx >= 0)
		{
			g_SoundSystem->PlaySoundAtObject(BuildU7SfxPath(sfx), static_cast<int>(target->m_ID));
		}

		const int radius = ExplosionRadiusTiles(sprite, radiusFallback);
		std::vector<U7Object*> victims;
		for (const auto& pair : g_objectList)
		{
			U7Object* obj = pair.second.get();
			if (!obj || obj->m_isContained || obj->m_isProjectile)
				continue;
			if (obj->GetIsDead() || obj->IsDeathStatus() || obj->IsInvisible())
				continue;
			const auto unit = obj->m_UnitType;
			if (unit != U7Object::UnitTypes::UNIT_TYPE_NPC
				&& unit != U7Object::UnitTypes::UNIT_TYPE_MONSTER)
			{
				continue;
			}
			if (TileChebyshev(obj, target) > radius)
				continue;
			victims.push_back(obj);
		}

		for (U7Object* victim : victims)
		{
			if (!victim || victim->GetIsDead() || victim->IsDeathStatus())
				continue;

			const int hits = FigureCombatHitPoints(attacker, victim, weaponShape, ammoShape);
			if (hits > 0)
			{
				BeginCombatLogSentence();
				ApplyCombatDamage(victim, static_cast<float>(hits), attacker);
				ApplyCombatWeaponPowers(attacker, victim, weaponShape, ammoShape, hits);
			}
			else
			{
				SpawnFloatingZeroDamageText(victim);
				if (attacker)
					victim->NotifyAttackedBy(attacker);
			}
			AddCombatLogString(
				FinishCombatLogSentence(FormatCombatAttackSentence(attacker, victim, weaponShape, hits)),
				CombatAttackLogColor(attacker, hits));
		}
	}

	// Shape 78 only: sprite 4, sfx 8, 16 fire, radius from that sprite (5 tiles).
	void DetonateExplosionSpell(U7Object* attacker, U7Object* target)
	{
		DetonateExplosion(attacker, target, 78, -1, 4, 8, 5);
	}

	// shape_info.txt explosions, keyed by the projectile shape.
	// Burst arrow 554 → sprite 19, sfx 7. Anything else uses the default sprite.
	void ExplosionArtForAmmo(int ammoShape, int& sprite, int& sfx)
	{
		if (ammoShape == 554)
		{
			sprite = 19;
			sfx = 7;
			return;
		}
		sprite = 5;
		sfx = -1;
	}

	void PauseCasterOrdersAfterCombatSpell(const FlyingProjectile& proj)
	{
		if (!proj.pauseCasterOrdersOnHit || !g_mainState || !g_isCombatMode)
			return;
		U7Object* attacker = GetObjectFromID(proj.attackerId);
		if (attacker)
			g_mainState->NotifyCombatantCannotContinue(attacker, "needs a new order!");
	}

	U7Object* ActorOnTile(int tileX, int tileZ, int boltY)
	{
		if (tileX < 0 || tileZ < 0 || tileX >= 3072 || tileZ >= 3072)
			return nullptr;
		const int cx = tileX / 16;
		const int cz = tileZ / 16;
		if (cx < 0 || cx >= 192 || cz < 0 || cz >= 192)
			return nullptr;
		for (U7Object* obj : g_chunkObjectMap[cx][cz])
		{
			if (!obj || obj->m_isContained || obj->m_isProjectile || obj->GetIsDead())
				continue;
			if (obj->IsDeathStatus() || obj->m_hp <= 0.0f)
				continue;
			const auto unit = obj->m_UnitType;
			if (unit != U7Object::UnitTypes::UNIT_TYPE_NPC
				&& unit != U7Object::UnitTypes::UNIT_TYPE_MONSTER)
			{
				continue;
			}
			if (static_cast<int>(std::floor(obj->m_Pos.x)) != tileX)
				continue;
			if (static_cast<int>(std::floor(obj->m_Pos.z)) != tileZ)
				continue;
			const int dy = std::abs(static_cast<int>(std::floor(obj->m_Pos.y)) - boltY);
			if (dy > 1)
				continue;
			return obj;
		}
		return nullptr;
	}

	// Tiles the bolt crosses this step, including both ends.
	U7Object* FindActorOnBoltSegment(Vector3 from, Vector3 to)
	{
		int x = static_cast<int>(std::floor(from.x));
		int z = static_cast<int>(std::floor(from.z));
		const int x1 = static_cast<int>(std::floor(to.x));
		const int z1 = static_cast<int>(std::floor(to.z));
		const int boltY = static_cast<int>(std::floor(from.y));
		const int dx = std::abs(x1 - x);
		const int dz = std::abs(z1 - z);
		const int sx = x < x1 ? 1 : -1;
		const int sz = z < z1 ? 1 : -1;
		int err = dx - dz;
		for (int guard = 0; guard < 16; ++guard)
		{
			if (U7Object* hit = ActorOnTile(x, z, boltY))
				return hit;
			if (x == x1 && z == z1)
				break;
			const int e2 = 2 * err;
			if (e2 > -dz)
			{
				err -= dz;
				x += sx;
			}
			if (e2 < dx)
			{
				err += dx;
				z += sz;
			}
		}
		return nullptr;
	}

	// Weapon 9 is the fire trap. Projectile 856 uses sprite 5 and sfx 65.
	// The Avatar is blamed so anyone caught in the blast can answer it.
	void DetonateTrapFireball(const FlyingProjectile& proj, U7Object* at)
	{
		if (!at)
			return;
		U7Object* blame = GetObjectFromID(proj.attackerId);
		if (!blame || blame->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_EGG)
		{
			if (g_Player)
				blame = g_Player->GetAvatarObject();
		}
		DetonateExplosion(blame, at, 9, -1, 5, 65, 2);
	}
}

// Delayed Blast (weapon 621). Sprite 4, sfx 9, five tiles, 30 fire from the row.
// Lightning (807) and other WEAPONS.DAT explodes bits stay single-target.
void DetonateDelayedBlast(U7Object* attacker, U7Object* at)
{
	DetonateExplosion(attacker, at, 621, -1, 4, 9, 5);
}

void UpdateFlyingProjectiles()
{
	if (g_flyingProjectiles.empty() || !g_Engine)
		return;

	const float dt = g_Engine->LastFrameInSeconds();
	constexpr float kHitRadius = 0.65f;
	constexpr float kAnimFps = 12.0f;

	for (size_t i = 0; i < g_flyingProjectiles.size(); )
	{
		FlyingProjectile& proj = g_flyingProjectiles[i];
		U7Object* bolt = GetObjectFromID(proj.objectId);
		if (!bolt || bolt->GetIsDead())
		{
			PauseCasterOrdersAfterCombatSpell(proj);
			g_flyingProjectiles.erase(g_flyingProjectiles.begin() + static_cast<long>(i));
			continue;
		}

		// Home toward a live target when possible.
		if (U7Object* target = GetObjectFromID(proj.targetId))
		{
			if (!target->GetIsDead())
			{
				proj.targetPos = target->m_Pos;
				float targetLift = 0.9f;
				if (target->m_shapeData && target->m_shapeData->m_Dims.y > 0.1f)
					targetLift = target->m_shapeData->m_Dims.y * 0.45f;
				proj.targetPos.y += targetLift;
			}
		}

		Vector3 delta = Vector3Subtract(proj.targetPos, bolt->m_Pos);
		float dist = Vector3Length(delta);

		// Missile eggs have no target until a person is standing on a tile they cross.
		if (proj.trapSeek && proj.targetId < 0)
		{
			Vector3 stepNext = proj.targetPos;
			if (dist > kHitRadius && dist >= 1e-4f)
			{
				const float step = proj.speed * dt;
				if (step < dist)
					stepNext = Vector3Add(bolt->m_Pos, Vector3Scale(Vector3Normalize(delta), step));
			}
			const float stepLen = Vector3Length(Vector3Subtract(stepNext, bolt->m_Pos));
			const bool blocked = stepLen > 0.05f
				&& !proj.noBlocking
				&& g_pathfindingSystem
				&& !g_pathfindingSystem->HasWallLineOfSight(bolt->m_Pos, stepNext);
			if (blocked)
			{
				if (proj.weaponShape == 9)
					DetonateTrapFireball(proj, bolt);
				PauseCasterOrdersAfterCombatSpell(proj);
				DestroyProjectileObject(proj.objectId);
				g_flyingProjectiles.erase(g_flyingProjectiles.begin() + static_cast<long>(i));
				continue;
			}
			if (U7Object* hit = FindActorOnBoltSegment(bolt->m_Pos, stepNext))
			{
				proj.targetId = static_cast<int>(hit->m_ID);
				float targetLift = 0.9f;
				if (hit->m_shapeData && hit->m_shapeData->m_Dims.y > 0.1f)
					targetLift = hit->m_shapeData->m_Dims.y * 0.45f;
				proj.targetPos = hit->m_Pos;
				proj.targetPos.y += targetLift;
				bolt->SetPos(proj.targetPos);
				delta = Vector3{ 0.0f, 0.0f, 0.0f };
				dist = 0.0f;
			}
		}

		if (dist <= kHitRadius || dist < 1e-4f)
		{
			// The marker is removed 0.4s after launch and may already be gone.
			// The bolt is at the blast point. Weapon 621 detonates here.
			if (proj.weaponShape == 621)
			{
				U7Object* attacker = GetObjectFromID(proj.attackerId);
				DetonateDelayedBlast(attacker, bolt);
				PauseCasterOrdersAfterCombatSpell(proj);
				DestroyProjectileObject(proj.objectId);
				g_flyingProjectiles.erase(g_flyingProjectiles.begin() + static_cast<long>(i));
				continue;
			}

			// Fire trap (weapon 9). The blast replaces the direct hit, including a miss into a wall's far side.
			if (proj.trapSeek && proj.weaponShape == 9)
			{
				U7Object* center = bolt;
				if (U7Object* tgt = GetObjectFromID(proj.targetId))
				{
					if (!tgt->GetIsDead() && !tgt->IsDeathStatus())
						center = tgt;
				}
				DetonateTrapFireball(proj, center);
				PauseCasterOrdersAfterCombatSpell(proj);
				DestroyProjectileObject(proj.objectId);
				g_flyingProjectiles.erase(g_flyingProjectiles.begin() + static_cast<long>(i));
				continue;
			}

			U7Object* target = GetObjectFromID(proj.targetId);
			if (target && !target->GetIsDead() && !target->IsDeathStatus())
			{
				U7Object* attacker = GetObjectFromID(proj.attackerId);

				// Explosion spell (weapon 78). The bolt art is 856; do not key off that.
				// Lightning (807) has the weapon explodes bit and stays single-target.
				if (proj.weaponShape == 78)
				{
					DetonateExplosionSpell(attacker, target);
				}
				// Swordstrike (287). Sprite 23, sfx 65. The bolt itself deals no
				// second hit; the blast applies the weapon row (35, lucky).
				else if (proj.weaponShape == 287)
				{
					DetonateExplosion(attacker, target, 287, -1, 23, 65, 3);
				}
				// Burst arrows: AMMO.DAT explodes replaces the direct hit with the blast.
				// Sprite, sound, and radius come from the ammo shape, damage from bow+ammo.
				else if (const AmmoData* ammo = (proj.ammoShape >= 0) ? GetAmmoData(proj.ammoShape) : nullptr;
					ammo && ammo->explodes)
				{
					int sprite = 5;
					int sfx = -1;
					ExplosionArtForAmmo(proj.ammoShape, sprite, sfx);
					const int radiusFallback = (proj.ammoShape == 554) ? 1 : 2;
					DetonateExplosion(attacker, target, proj.weaponShape, proj.ammoShape,
						sprite, sfx, radiusFallback);
				}
				// Douse bolt (weapon 540). Charm's art is also shape 540; that bolt
				// keeps weaponShape 80 and falls through to the weapon-power hit.
				else if (proj.weaponShape == 540
					|| (proj.weaponShape < 0 && bolt->m_ObjectType == 540))
				{
					if (g_ScriptingSystem)
					{
						g_ScriptingSystem->CallScript(
							"spell_dispel_fire_an_flam_0322",
							{ static_cast<lua_Integer>(4),
							  static_cast<lua_Integer>(proj.targetId) });
					}
				}
				else if (proj.weaponShape == 280 || bolt->m_ObjectType == 280)
				{
					// Ignite bolt (shape 280): spell usecode event 4 — light unlit sources.
					if (g_ScriptingSystem)
					{
						g_ScriptingSystem->CallScript(
							"spell_fireball_in_flam_0326",
							{ static_cast<lua_Integer>(4),
							  static_cast<lua_Integer>(proj.targetId) });
					}
				}
				else if (proj.weaponShape == 443 || bolt->m_ObjectType == 443)
				{
					// Telekinesis bolt (shape 443): spell usecode event 4 — remote use.
					if (g_ScriptingSystem)
					{
						g_ScriptingSystem->CallScript(
							"spell_telekinesis_ort_por_ylem_0342",
							{ static_cast<lua_Integer>(4),
							  static_cast<lua_Integer>(proj.targetId) });
					}
				}
				else if (proj.weaponShape == 424 || bolt->m_ObjectType == 424)
				{
					// Poison (In Nox) bolt — Obj_flags::poisoned.
					if (g_ScriptingSystem)
					{
						g_ScriptingSystem->CallScript(
							"spell_poison_in_nox_0350",
							{ static_cast<lua_Integer>(4),
							  static_cast<lua_Integer>(proj.targetId) });
					}
				}
				else if (proj.weaponShape == 72 || bolt->m_ObjectType == 72)
				{
					// Sleep (In Zu).
					if (g_ScriptingSystem)
					{
						g_ScriptingSystem->CallScript(
							"spell_sleep_in_zu_0351",
							{ static_cast<lua_Integer>(4),
							  static_cast<lua_Integer>(proj.targetId) });
					}
				}
				else if (proj.weaponShape == 281 || bolt->m_ObjectType == 281)
				{
					// Curse (Des Sanct).
					if (g_ScriptingSystem)
					{
						g_ScriptingSystem->CallScript(
							"spell_untrap_des_sanct_0344",
							{ static_cast<lua_Integer>(4),
							  static_cast<lua_Integer>(proj.targetId) });
					}
				}
				else if (proj.weaponShape == 408 || bolt->m_ObjectType == 408)
				{
					// Paralyze (An Por).
					if (g_ScriptingSystem)
					{
						g_ScriptingSystem->CallScript(
							"spell_paralyze_an_por_0348",
							{ static_cast<lua_Integer>(4),
							  static_cast<lua_Integer>(proj.targetId) });
					}
				}
				else
				{
					// Vas Flam (856) etc.: weaponShape set + optional scripted proj.damage.
					// Exult still rolls try_to_hit for fire bolt; always show floating feedback.
					const bool useWeaponTables = (proj.weaponShape >= 0 || proj.ammoShape >= 0);
					bool hit = true;
					if (useWeaponTables)
						hit = TryCombatHit(attacker, target, proj.weaponShape, proj.ammoShape);

					if (!hit)
					{
						SpawnFloatingMissText(target);
						if (attacker)
							target->NotifyAttackedBy(attacker);
						if (useWeaponTables)
						{
							AddCombatLogString(
								FormatCombatAttackSentence(attacker, target, proj.weaponShape, -1),
								CombatAttackLogColor(attacker, -1));
						}
					}
					else
					{
						int hits = 0;
						if (useWeaponTables)
							hits = FigureCombatHitPoints(attacker, target, proj.weaponShape, proj.ammoShape);
						// Spell bolts pass damage>0 as a floor when the table roll soaks to 0.
						if (hits <= 0 && proj.damage > 0)
							hits = proj.damage;
						if (hits > 0)
						{
							// Weapon missiles fold knockout/death into the attack sentence.
							// Spell bolts with no weapon table keep that line on its own.
							if (useWeaponTables)
								BeginCombatLogSentence();
							ApplyCombatDamage(target, static_cast<float>(hits), attacker);
							if (useWeaponTables)
								ApplyCombatWeaponPowers(attacker, target, proj.weaponShape, proj.ammoShape, hits);
						}
						else
						{
							// Connected but armor soaked the HP, or the weapon is
							// powers-only (charm, damage 0). Powers still apply.
							if (useWeaponTables)
								BeginCombatLogSentence();
							SpawnFloatingZeroDamageText(target);
							if (useWeaponTables)
								ApplyCombatWeaponPowers(attacker, target, proj.weaponShape, proj.ammoShape, 0);
							// A successful charm already cleared this target. A miss still aggroes.
							if (attacker && (target->m_flags & kObjFlagCharmed) == 0)
								target->NotifyAttackedBy(attacker);
						}
						if (useWeaponTables)
						{
							AddCombatLogString(
								FinishCombatLogSentence(FormatCombatAttackSentence(
									attacker, target, proj.weaponShape, hits)),
								CombatAttackLogColor(attacker, hits));
						}
					}
					if (hit && proj.weaponShape == 527)
					{
						ApplyDeathBoltIntellect(attacker, target);
					}
					// Flame Bolt / fire bolt: hit SFX only — no explosion sprite.
					if (g_SoundSystem)
						g_SoundSystem->PlaySound(BuildU7SfxPath(13));
				}
			}
			PauseCasterOrdersAfterCombatSpell(proj);
			DestroyProjectileObject(proj.objectId);
			g_flyingProjectiles.erase(g_flyingProjectiles.begin() + static_cast<long>(i));
			continue;
		}

		const float step = proj.speed * dt;
		Vector3 next = bolt->m_Pos;
		if (step >= dist)
			next = proj.targetPos;
		else
			next = Vector3Add(bolt->m_Pos, Vector3Scale(Vector3Normalize(delta), step));

		// Walls / closed doors stop missiles mid-flight (windows do not).
		// Charm (80), Death Bolt (527), and Delayed Blast (621) are no_blocking.
		// Trap rows copy WEAPONS.DAT no_blocking (the ether trap).
		if (!proj.noBlocking
			&& proj.weaponShape != 80 && proj.weaponShape != 527 && proj.weaponShape != 621
			&& g_pathfindingSystem && !g_pathfindingSystem->HasWallLineOfSight(bolt->m_Pos, next))
		{
			if (proj.trapSeek && proj.weaponShape == 9)
				DetonateTrapFireball(proj, bolt);
			PauseCasterOrdersAfterCombatSpell(proj);
			DestroyProjectileObject(proj.objectId);
			g_flyingProjectiles.erase(g_flyingProjectiles.begin() + static_cast<long>(i));
			continue;
		}

		bolt->SetPos(next);
		bolt->SetDest(proj.targetPos);

		if (proj.directionalFrames)
		{
			// Pick SHAPES.VGA frame 8–23 from world flight heading (N…NNW).
			bolt->SetFrame(ProjectileDirectionalFrame(delta.x, delta.z));
		}
		else if (proj.animFrameList.size() > 1)
		{
			// Spin cycle (e.g. Vas Flam 856 frames 0–4).
			proj.animAccum += dt * kAnimFps;
			while (proj.animAccum >= 1.0f)
			{
				proj.animAccum -= 1.0f;
				proj.animIndex = (proj.animIndex + 1) % static_cast<int>(proj.animFrameList.size());
				bolt->SetFrame(proj.animFrameList[proj.animIndex]);
			}
		}

		++i;
	}
}

void AddObjectToInventory(int objectId, int containerId)
{
	U7Object* object = GetObjectFromID(objectId);
	U7Object* container = GetObjectFromID(containerId);

	if (object == nullptr || container == nullptr)
	{
		return;
	}

	container->AddObjectToInventory(objectId);
}

//////////////////////////////////////////////////////////////////////////////
//  CSV PARSING
//////////////////////////////////////////////////////////////////////////////
std::vector<size_t> findUnquotedCommas(const std::string& line) {
	std::vector<size_t> positions;
	bool inQuotes = false;

	for (size_t i = 0; i < line.size(); ++i) {
		char c = line[i];
		if (c == '"') {
			// Handle escaped quotes ("") inside a quoted field
			if (inQuotes && i + 1 < line.size() && line[i + 1] == '"') {
				++i; // skip the second quote of the pair
			}
			else {
				inQuotes = !inQuotes;
			}
		}
		else if (c == ',' && !inQuotes) {
			positions.push_back(i);
		}
	}
	return positions;
}

//////////////////////////////////////////////////////////////////////////////
//  CONSOLE
//////////////////////////////////////////////////////////////////////////////

std::vector<ConsoleString> g_ConsoleStrings;

void ClearConsole()
{
	g_ConsoleStrings.clear();
}

void AddConsoleString(std::string string, Color color, float starttime)
{
	ConsoleString temp;
	temp.m_String = string;
	temp.m_Color = color;
	temp.m_StartTime = starttime;

	g_ConsoleStrings.push_back(temp);
}

void AddConsoleString(std::string string, Color color)
{
	ConsoleString temp;
	temp.m_String = string;
	temp.m_Color = color;
	temp.m_StartTime = GetTime();

	g_ConsoleStrings.push_back(temp);
	cout << string << endl;
}

void SaveShapeTable()
{
	std::ofstream file("Data/shapetable.dat", std::ios::trunc);
	if (file.is_open())
	{
		for (int i = 150; i < 1024; ++i)
		{
			for (int j = 0; j < 32; ++j)
			{
				g_shapeTable[i][j].Serialize(file);
			}
		}
		file.close();
	}
	AddConsoleString("Saved shapetable.dat successfully!", GREEN);
}

void AnalyzeGlobalObjectList()
{
	int staticObjects = 0;
	int npcObjects = 0;
	int nonStaticObjects = 0;
	int eggsAndTriggers = 0;
	for (auto& object : g_objectList)
	{
		if (object.second->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_STATIC)
			++staticObjects;
		else if (object.second->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC)
			++npcObjects;
		else if (object.second->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_OBJECT)
		{
			++nonStaticObjects;
			DebugPrint("Non-static object in IFIX: " + std::to_string(object.second->m_ObjectType));
		}
		else if (object.second->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_EGG)
			++eggsAndTriggers;
	}
	AddConsoleString("Total objects: " + std::to_string(g_objectList.size()), GREEN);
	AddConsoleString("Static objects: " + std::to_string(staticObjects), GREEN);
	AddConsoleString("NPC objects: " + std::to_string(npcObjects), GREEN);
	AddConsoleString("Non-static objects: " + std::to_string(nonStaticObjects), GREEN);
	AddConsoleString("Eggs and triggers: " + std::to_string(eggsAndTriggers), GREEN);

	DebugPrint("Total objects: " + std::to_string(g_objectList.size()));
	DebugPrint("Static objects: " + std::to_string(staticObjects));
	DebugPrint("NPC objects: " + std::to_string(npcObjects));
	DebugPrint("Non-static objects: " + std::to_string(nonStaticObjects));
	DebugPrint("Eggs and triggers: " + std::to_string(eggsAndTriggers));
}

void AnalyzeTrinsicObjectList()
{
	std::vector<U7Object*> statics;
	std::vector<U7Object*> npcs;
	std::vector<U7Object*> objects;
	std::vector<U7Object*> eggs;

	for (auto& unit : g_objectList)
	{
		if ( unit.second->m_Pos.x >= 944 && unit.second->m_Pos.x <= 1104 && unit.second->m_Pos.z >= 2096 && unit.second->m_Pos.z <= 2336 )
		{
			switch (unit.second->m_UnitType)
			{
				case U7Object::UnitTypes::UNIT_TYPE_STATIC:
				{
					// If we don't already have a static with this shape/frame in the list, add it to the list
					bool dupe = false;
					for (auto& staticObject : statics)
					{
						if ((staticObject->m_shapeData->m_shape == unit.second->m_shapeData->m_shape) && (staticObject->m_shapeData->m_frame == unit.second->m_shapeData->m_frame))
						{
							dupe = true;
						}
					}
					if (!dupe)
					{
						statics.push_back(unit.second.get());
					}
				}
					break;

				case U7Object::UnitTypes::UNIT_TYPE_NPC:
					npcs.push_back(unit.second.get());
					break;

				case U7Object::UnitTypes::UNIT_TYPE_OBJECT:
					for (auto& object : objects)
					{
						if (object->m_ObjectType == unit.second->m_ObjectType)
						{
							continue; // we already have one of these in the list.
						}
					}
					objects.push_back(unit.second.get());
					break;

				case U7Object::UnitTypes::UNIT_TYPE_EGG:
					eggs.push_back(unit.second.get());
					break;
			}
		}
	}

	std::sort(statics.begin(), statics.end(),
	[](const U7Object* a, const U7Object* b)
	{
		return (a->m_shapeData->m_shape != b->m_shapeData->m_shape)
			? (a->m_shapeData->m_shape < b->m_shapeData->m_shape)
			: (a->m_shapeData->m_frame < b->m_shapeData->m_frame);
	});

	DebugPrint("Total objects: " + to_string(g_objectList.size()));

	for (auto& staticObject : statics)
	{
		DebugPrint("Static: " + g_objectDataTable[staticObject->m_shapeData->m_shape].m_name + " " + to_string(staticObject->m_shapeData->m_shape) + " " + to_string(staticObject->m_shapeData->m_frame));
	}

	DebugPrint("NPCs: " + to_string(npcs.size()));

	for (auto& npc : npcs)
	{
		DebugPrint("NPC: " + std::string(g_NPCData[npc->m_NPCID]->name));
	}

	DebugPrint("Objects: " + to_string(objects.size()));

	std::sort(objects.begin(), objects.end(),
	[](const U7Object* a, const U7Object* b)
	{
		return (a->m_shapeData->m_shape != b->m_shapeData->m_shape)
			? (a->m_shapeData->m_shape < b->m_shapeData->m_shape)
			: (a->m_shapeData->m_frame < b->m_shapeData->m_frame);
	});

	for (auto& object : objects)
	{
		DebugPrint("Object: " + g_objectDataTable[object->m_ObjectType].m_name  + " " + to_string(object->m_shapeData->m_shape) + " " + to_string(object->m_shapeData->m_frame));
	}

	DebugPrint("Eggs: " + to_string(eggs.size()));

}
void BeginWorldMode3D(const Camera3D& camera)
{
	BeginMode3D(camera);
	int eyeWidth = 0;
	int eyeHeight = 0;
	if (VR::DrawingEye(eyeWidth, eyeHeight))
	{
		VR::ApplyEyeMatrices();
		return;
	}
	if (camera.projection != CAMERA_ORTHOGRAPHIC)
		return;
	// The orthographic camera sits g_cameraDistance from its target along the
	// view diagonal, and raylib puts the near plane 0.01 in front of it. Tall
	// things between the target and the camera (castle crenellations at 15
	// lifts, at the closer zoom levels) were cut off by it. An orthographic
	// picture does not change with distance, so move the near plane well
	// behind the camera instead.
	constexpr double kNearBehind = 500.0;
	Matrix projection = rlGetMatrixProjection();
	const double nearPlane = -kNearBehind;
	const double farPlane = RL_CULL_DISTANCE_FAR;
	projection.m10 = static_cast<float>(-2.0 / (farPlane - nearPlane));
	projection.m14 = static_cast<float>(-(farPlane + nearPlane) / (farPlane - nearPlane));
	rlSetMatrixProjection(projection);
}

void DrawWorld()
{
	// Legacy entry point — same path as MainState / overlays.
	BeginWorldMode3D(g_camera);
	DrawGameWorld(true);
	EndMode3D();
}
void DrawConsole()
{
	int counter = 0;
	vector<ConsoleString>::iterator node = g_ConsoleStrings.begin();
	float shadowOffset = 1;
	if (shadowOffset < 1)
	{
		shadowOffset = 1;
	}
	for (node; node != g_ConsoleStrings.end(); ++node)
	{
		float elapsed = GetTime() - (*node).m_StartTime;
		if (elapsed > 9)
		{
			float alpha = float(9 - elapsed);
			if (alpha == 1.0f)
			{
				alpha = 0;
			}
			(*node).m_Color.a = alpha * 255;
		}

		if (elapsed < 10)
		{
			DrawOutlinedText(g_SmallFont, (*node).m_String.c_str(), Vector2{ 0, float(counter * (g_SmallFont->baseSize + 2)) }, g_SmallFont->baseSize, 1, (*node).m_Color);

		}
		++counter;
	}

	node = g_ConsoleStrings.begin();
	for (node; node != g_ConsoleStrings.end();)
	{
		if (GetTime() - (*node).m_StartTime > 10)
		{
			node = g_ConsoleStrings.erase(node);
		}
		else
		{
			++node;
		}
	}
}

namespace
{
	constexpr float kCombatConsoleX = 1.0f;
	constexpr float kCombatConsoleW = 256.0f;
	// 4px pad plus 7 lines at font 9 + 2. Extra height sits empty under the last line.
	constexpr float kCombatConsoleH = 85.0f;
	constexpr float kCombatConsoleBottom = 1.0f;
	constexpr float kCombatConsolePad = 4.0f;
	// Text sits one pixel further right than the wood inset.
	constexpr float kCombatConsoleTextShiftX = 1.0f;
	constexpr float kCombatConsoleScrollW = 10.0f;
	constexpr size_t kCombatConsoleMaxEntries = 400;

	struct CombatConsoleLine
	{
		std::string m_Text;
		Color m_Color;
	};

	std::vector<CombatConsoleString> g_combatConsoleEntries;
	std::vector<CombatConsoleLine> g_combatConsoleLines;
	bool g_combatConsoleLinesDirty = false;
	int g_combatConsoleScroll = 0;
	bool g_combatConsoleDragging = false;
	bool g_combatConsolePress = false;
	bool g_combatConsoleBlockClick = false;
	float g_combatConsoleDragGrab = 0.0f;
	// One bucket per open swing. A hit can make the target swing back before
	// the first sentence finishes, and that counterattack must keep its own line.
	std::vector<std::string> g_combatSentenceClauses;

	float CombatConsoleFontSize()
	{
		if (!g_SmallFont)
		{
			return 9.0f;
		}
		return static_cast<float>(g_SmallFont->baseSize);
	}

	float CombatConsoleLineHeight()
	{
		return CombatConsoleFontSize() + 2.0f;
	}

	float CombatConsoleTextWidth()
	{
		return kCombatConsoleW - (kCombatConsolePad * 2.0f) - kCombatConsoleScrollW - 2.0f - kCombatConsoleTextShiftX;
	}

	float CombatConsoleBoxY()
	{
		float screenH = 360.0f;
		if (g_Engine && g_Engine->m_RenderHeight > 0)
		{
			screenH = static_cast<float>(g_Engine->m_RenderHeight);
		}
		return screenH - kCombatConsoleH - kCombatConsoleBottom;
	}

	int CombatConsoleVisibleLines()
	{
		const float innerH = kCombatConsoleH - (kCombatConsolePad * 2.0f);
		int visible = static_cast<int>(innerH / CombatConsoleLineHeight());
		if (visible < 1)
		{
			visible = 1;
		}
		return visible;
	}

	Vector2 CombatConsoleMouseGui()
	{
		Vector2 mouse = GetMousePosition();
		const float scale = (g_DrawScale > 0.0f) ? g_DrawScale : 1.0f;
		mouse.x /= scale;
		mouse.y /= scale;
		return mouse;
	}

	void PushCombatConsoleChunk(std::string chunk, Color color, std::vector<CombatConsoleLine>& lines)
	{
		while (!chunk.empty() && chunk.back() == ' ')
		{
			chunk.pop_back();
		}
		CombatConsoleLine line;
		line.m_Text = std::move(chunk);
		line.m_Color = color;
		lines.push_back(std::move(line));
	}

	// Break one token that is wider than the box into pieces that fit.
	void HardBreakCombatToken(const std::string& token, Color color, float maxWidth, float fontSize,
		std::string& current, std::vector<CombatConsoleLine>& lines)
	{
		std::string chunk;
		for (char c : token)
		{
			const std::string next = chunk + c;
			const float width = MeasureTextEx(*g_SmallFont, next.c_str(), fontSize, 1).x;
			if (width > maxWidth && !chunk.empty())
			{
				PushCombatConsoleChunk(chunk, color, lines);
				chunk = std::string(1, c);
			}
			else
			{
				chunk = next;
			}
		}
		current = std::move(chunk);
	}

	void AppendWrappedCombatText(const std::string& text, Color color, float maxWidth, float fontSize,
		std::vector<CombatConsoleLine>& lines)
	{
		if (!g_SmallFont || maxWidth <= 4.0f)
		{
			PushCombatConsoleChunk(text, color, lines);
			return;
		}

		std::string current;
		std::string token;
		auto flushToken = [&]()
		{
			if (token.empty())
			{
				return;
			}

			const std::string trial = current.empty() ? token : (current + " " + token);
			const float trialWidth = MeasureTextEx(*g_SmallFont, trial.c_str(), fontSize, 1).x;
			if (current.empty() || trialWidth <= maxWidth)
			{
				if (current.empty() && MeasureTextEx(*g_SmallFont, token.c_str(), fontSize, 1).x > maxWidth)
				{
					HardBreakCombatToken(token, color, maxWidth, fontSize, current, lines);
				}
				else
				{
					current = trial;
				}
			}
			else
			{
				PushCombatConsoleChunk(current, color, lines);
				if (MeasureTextEx(*g_SmallFont, token.c_str(), fontSize, 1).x > maxWidth)
				{
					HardBreakCombatToken(token, color, maxWidth, fontSize, current, lines);
				}
				else
				{
					current = token;
				}
			}
			token.clear();
		};

		for (char c : text)
		{
			if (c == '\n')
			{
				flushToken();
				PushCombatConsoleChunk(current, color, lines);
				current.clear();
			}
			else if (c == ' ' || c == '\t')
			{
				flushToken();
			}
			else
			{
				token.push_back(c);
			}
		}
		flushToken();
		if (!current.empty())
		{
			PushCombatConsoleChunk(current, color, lines);
		}
	}

	void RebuildCombatConsoleLines()
	{
		g_combatConsoleLines.clear();
		if (!g_SmallFont)
		{
			g_combatConsoleLinesDirty = true;
			return;
		}

		const float maxWidth = CombatConsoleTextWidth();
		const float fontSize = CombatConsoleFontSize();
		for (const CombatConsoleString& entry : g_combatConsoleEntries)
		{
			const size_t before = g_combatConsoleLines.size();
			AppendWrappedCombatText(entry.m_String, entry.m_Color, maxWidth, fontSize, g_combatConsoleLines);
			if (g_combatConsoleLines.size() == before)
			{
				PushCombatConsoleChunk(std::string(), entry.m_Color, g_combatConsoleLines);
			}
		}
		g_combatConsoleLinesDirty = false;
	}

	void EnsureCombatConsoleLines()
	{
		if (g_combatConsoleLinesDirty)
		{
			RebuildCombatConsoleLines();
		}
	}

	int CombatConsoleMaxScroll()
	{
		EnsureCombatConsoleLines();
		int maxScroll = static_cast<int>(g_combatConsoleLines.size()) - CombatConsoleVisibleLines();
		if (maxScroll < 0)
		{
			maxScroll = 0;
		}
		return maxScroll;
	}

	void ClampCombatConsoleScroll()
	{
		const int maxScroll = CombatConsoleMaxScroll();
		if (g_combatConsoleScroll < 0)
		{
			g_combatConsoleScroll = 0;
		}
		if (g_combatConsoleScroll > maxScroll)
		{
			g_combatConsoleScroll = maxScroll;
		}
	}

	struct CombatConsoleLayout
	{
		Rectangle m_Box;
		Rectangle m_Text;
		Rectangle m_Track;
		Rectangle m_Thumb;
		int m_VisibleLines = 1;
		int m_MaxScroll = 0;
	};

	CombatConsoleLayout BuildCombatConsoleLayout()
	{
		EnsureCombatConsoleLines();

		CombatConsoleLayout layout;
		layout.m_Box = Rectangle{ kCombatConsoleX, CombatConsoleBoxY(), kCombatConsoleW, kCombatConsoleH };
		layout.m_Text = Rectangle{
			layout.m_Box.x + kCombatConsolePad + kCombatConsoleTextShiftX,
			layout.m_Box.y + kCombatConsolePad,
			CombatConsoleTextWidth(),
			kCombatConsoleH - (kCombatConsolePad * 2.0f)
		};
		layout.m_Track = Rectangle{
			layout.m_Box.x + layout.m_Box.width - kCombatConsolePad - kCombatConsoleScrollW,
			layout.m_Text.y,
			kCombatConsoleScrollW,
			layout.m_Text.height
		};
		layout.m_VisibleLines = CombatConsoleVisibleLines();
		layout.m_MaxScroll = CombatConsoleMaxScroll();

		const int total = static_cast<int>(g_combatConsoleLines.size());
		float thumbH = layout.m_Track.height;
		if (total > layout.m_VisibleLines && total > 0)
		{
			thumbH = layout.m_Track.height * (static_cast<float>(layout.m_VisibleLines) / static_cast<float>(total));
		}
		if (thumbH < 12.0f)
		{
			thumbH = 12.0f;
		}
		if (thumbH > layout.m_Track.height)
		{
			thumbH = layout.m_Track.height;
		}

		float thumbY = layout.m_Track.y;
		const float travel = layout.m_Track.height - thumbH;
		if (layout.m_MaxScroll > 0 && travel > 0.0f)
		{
			thumbY = layout.m_Track.y + travel * (static_cast<float>(g_combatConsoleScroll) / static_cast<float>(layout.m_MaxScroll));
		}

		layout.m_Thumb = Rectangle{
			layout.m_Track.x + 1.0f,
			thumbY,
			layout.m_Track.width - 2.0f,
			thumbH
		};
		return layout;
	}

	// guielements.png 0,12–12,24. Nine 4×4 cells, row-major, for GuiOctagonBox.
	GuiOctagonBox* CombatConsoleFrame()
	{
		static Gui gui;
		static GuiOctagonBox* frame = nullptr;
		if (frame)
		{
			return frame;
		}
		if (!g_ResourceManager)
		{
			return nullptr;
		}

		Texture* tex = g_ResourceManager->GetTexture("Images/GUI/guielements.png", false);
		if (!tex)
		{
			return nullptr;
		}

		std::vector<std::shared_ptr<Sprite>> borders;
		borders.reserve(9);
		constexpr int kCell = 4;
		constexpr int kOriginX = 0;
		constexpr int kOriginY = 12;
		for (int row = 0; row < 3; ++row)
		{
			for (int col = 0; col < 3; ++col)
			{
				borders.push_back(std::make_shared<Sprite>(
					tex,
					kOriginX + col * kCell,
					kOriginY + row * kCell,
					kCell,
					kCell));
			}
		}

		gui.m_Pos = { 0.0f, 0.0f };
		gui.m_Active = true;
		frame = gui.AddOctagonBox(1, 0, 0,
			static_cast<int>(kCombatConsoleW),
			static_cast<int>(kCombatConsoleH),
			borders, WHITE);
		return frame;
	}
}

void ClearCombatConsole()
{
	g_combatConsoleEntries.clear();
	g_combatConsoleLines.clear();
	g_combatConsoleLinesDirty = false;
	g_combatConsoleScroll = 0;
	g_combatConsoleDragging = false;
	g_combatConsolePress = false;
	g_combatConsoleBlockClick = false;
	g_combatConsoleDragGrab = 0.0f;
	g_combatSentenceClauses.clear();
}

void AddCombatConsoleString(std::string string, Color color)
{
	cout << string << endl;

	const bool follow = g_combatConsoleScroll >= CombatConsoleMaxScroll();

	CombatConsoleString temp;
	temp.m_String = std::move(string);
	temp.m_Color = color;
	g_combatConsoleEntries.push_back(std::move(temp));

	if (g_combatConsoleEntries.size() > kCombatConsoleMaxEntries)
	{
		const size_t extra = g_combatConsoleEntries.size() - kCombatConsoleMaxEntries;
		g_combatConsoleEntries.erase(g_combatConsoleEntries.begin(), g_combatConsoleEntries.begin() + static_cast<std::ptrdiff_t>(extra));
	}

	g_combatConsoleLinesDirty = true;
	if (follow)
	{
		g_combatConsoleScroll = CombatConsoleMaxScroll();
	}
	else
	{
		ClampCombatConsoleScroll();
	}
}

void AddCombatLogString(std::string string, Color color)
{
	if (g_isCombatMode)
	{
		AddCombatConsoleString(std::move(string), color);
	}
	else
	{
		AddConsoleString(std::move(string), color);
	}
}

void BeginCombatLogSentence()
{
	g_combatSentenceClauses.emplace_back();
}

void NoteCombatLogClause(const std::string& clause, Color color)
{
	if (!g_combatSentenceClauses.empty())
	{
		std::string& bucket = g_combatSentenceClauses.back();
		if (!bucket.empty())
		{
			bucket += " ";
		}
		bucket += clause;
		return;
	}
	AddCombatLogString(clause, color);
}

std::string FinishCombatLogSentence(std::string sentence)
{
	if (g_combatSentenceClauses.empty())
	{
		return sentence;
	}
	const std::string clauses = std::move(g_combatSentenceClauses.back());
	g_combatSentenceClauses.pop_back();
	if (!clauses.empty())
	{
		if (!sentence.empty())
		{
			sentence += " ";
		}
		sentence += clauses;
	}
	return sentence;
}

bool CombatConsoleHasPointer()
{
	if (g_combatConsoleBlockClick || g_combatConsolePress || g_combatConsoleDragging)
	{
		return true;
	}
	if (!CombatConsoleIsActive())
	{
		return false;
	}

	const CombatConsoleLayout layout = BuildCombatConsoleLayout();
	return CheckCollisionPointRec(CombatConsoleMouseGui(), layout.m_Box);
}

void UpdateCombatConsole()
{
	g_combatConsoleBlockClick = false;

	if (!CombatConsoleIsActive() || !g_allowInput || !g_InputSystem)
	{
		g_combatConsoleDragging = false;
		g_combatConsolePress = false;
		return;
	}

	const CombatConsoleLayout layout = BuildCombatConsoleLayout();
	const Vector2 mouse = CombatConsoleMouseGui();
	const bool overBox = CheckCollisionPointRec(mouse, layout.m_Box);

	if (g_InputSystem->IsLButtonJustDown() && overBox)
	{
		g_combatConsolePress = true;
	}

	if (g_combatConsoleDragging)
	{
		if (!g_InputSystem->IsLButtonDown())
		{
			g_combatConsoleDragging = false;
		}
		else if (layout.m_MaxScroll > 0)
		{
			const float travel = layout.m_Track.height - layout.m_Thumb.height;
			if (travel > 0.0f)
			{
				const float thumbY = mouse.y - g_combatConsoleDragGrab;
				float t = (thumbY - layout.m_Track.y) / travel;
				if (t < 0.0f)
				{
					t = 0.0f;
				}
				if (t > 1.0f)
				{
					t = 1.0f;
				}
				g_combatConsoleScroll = static_cast<int>(std::lround(t * static_cast<float>(layout.m_MaxScroll)));
			}
		}
	}
	else if (g_combatConsolePress && g_InputSystem->IsLButtonJustDown()
		&& CheckCollisionPointRec(mouse, layout.m_Track))
	{
		if (CheckCollisionPointRec(mouse, layout.m_Thumb))
		{
			g_combatConsoleDragging = true;
			g_combatConsoleDragGrab = mouse.y - layout.m_Thumb.y;
		}
		else if (layout.m_MaxScroll > 0)
		{
			int page = layout.m_VisibleLines - 1;
			if (page < 1)
			{
				page = 1;
			}
			if (mouse.y < layout.m_Thumb.y)
			{
				g_combatConsoleScroll -= page;
			}
			else
			{
				g_combatConsoleScroll += page;
			}
		}
	}

	if (g_combatConsolePress && !g_InputSystem->IsLButtonDown())
	{
		g_combatConsolePress = false;
		g_combatConsoleDragging = false;
		g_combatConsoleBlockClick = true;
	}

	if (overBox)
	{
		const float wheel = GetMouseWheelMove();
		if (wheel != 0.0f)
		{
			int notches = static_cast<int>(std::lround(wheel));
			if (notches == 0)
			{
				notches = (wheel > 0.0f) ? 1 : -1;
			}
			g_combatConsoleScroll -= notches * 3;
		}
	}

	ClampCombatConsoleScroll();
}

void DrawCombatConsole()
{
	if (!CombatConsoleIsActive() || !g_SmallFont)
	{
		return;
	}

	const CombatConsoleLayout layout = BuildCombatConsoleLayout();
	const float fontSize = CombatConsoleFontSize();
	const float lineH = CombatConsoleLineHeight();

	if (GuiOctagonBox* frame = CombatConsoleFrame())
	{
		frame->m_Pos.x = layout.m_Box.x;
		frame->m_Pos.y = layout.m_Box.y;
		frame->SetSize(layout.m_Box.width, layout.m_Box.height);
		frame->m_Visible = true;
		frame->Draw();
	}

	DrawRectangle(
		static_cast<int>(layout.m_Track.x),
		static_cast<int>(layout.m_Track.y),
		static_cast<int>(layout.m_Track.width),
		static_cast<int>(layout.m_Track.height),
		Color{ 24, 24, 24, 230 });
	DrawRectangle(
		static_cast<int>(layout.m_Thumb.x),
		static_cast<int>(layout.m_Thumb.y),
		static_cast<int>(layout.m_Thumb.width),
		static_cast<int>(layout.m_Thumb.height),
		Color{ 188, 196, 208, 240 });

	const int total = static_cast<int>(g_combatConsoleLines.size());
	const int first = g_combatConsoleScroll;
	int last = first + layout.m_VisibleLines;
	if (last > total)
	{
		last = total;
	}

	// Short logs sit on the bottom of the box. A full page starts at the top.
	float textY = layout.m_Text.y;
	if (total < layout.m_VisibleLines)
	{
		textY = layout.m_Text.y + layout.m_Text.height - static_cast<float>(total) * lineH;
	}

	BeginScissorMode(
		static_cast<int>(layout.m_Text.x),
		static_cast<int>(layout.m_Text.y),
		static_cast<int>(layout.m_Text.width),
		static_cast<int>(layout.m_Text.height));

	for (int i = first; i < last; ++i)
	{
		const CombatConsoleLine& line = g_combatConsoleLines[static_cast<size_t>(i)];
		const float y = textY + static_cast<float>(i - first) * lineH;
		DrawOutlinedText(g_SmallFont, line.m_Text.c_str(), Vector2{ layout.m_Text.x, y }, fontSize, 1, line.m_Color);
	}

	EndScissorMode();
}

void DrawOutlinedText(std::shared_ptr<Font> font, const std::string& text, Vector2 position, float fontSize, int spacing, Color color)
{
	DrawTextEx(*font, text.c_str(), Vector2{ position.x + 1, position.y + 1 }, fontSize, spacing, Color{ 0, 0, 0, color.a });
	DrawTextEx(*font, text.c_str(), Vector2{ position.x, position.y + 1 }, fontSize, spacing, Color{ 0, 0, 0, color.a });
	DrawTextEx(*font, text.c_str(), Vector2{ position.x - 1, position.y - 1 }, fontSize, spacing, Color{ 0, 0, 0, color.a });
	DrawTextEx(*font, text.c_str(), Vector2{ position.x, position.y - 1 }, fontSize, spacing, Color{ 0, 0, 0, color.a });
	DrawTextEx(*font, text.c_str(), Vector2{ position.x + 1, position.y - 1 }, fontSize, spacing, Color{ 0, 0, 0, color.a });
	DrawTextEx(*font, text.c_str(), Vector2{ position.x + 1, position.y }, fontSize, spacing, Color{ 0, 0, 0, color.a });
	DrawTextEx(*font, text.c_str(), Vector2{ position.x - 1, position.y + 1 }, fontSize, spacing, Color{ 0, 0, 0, color.a });
	DrawTextEx(*font, text.c_str(), Vector2{ position.x - 1, position.y }, fontSize, spacing, Color{ 0, 0, 0, color.a });
	DrawTextEx(*font, text.c_str(), position, fontSize, spacing, color);
}

void DrawParagraph(std::shared_ptr<Font> font, const std::string& text, Vector2 position, float maxwidth, float fontSize, int spacing, Color color, bool outlined)
{
	std::istringstream iss(text);
	std::string word;
	std::vector<std::string> lines;
	float lineWidth = 0;

	string rawline;
	string line;
	while (getline(iss, rawline))
	{
		std::stringstream lineStream(rawline);
		while (lineStream >> word)
		{
			int currentLineWidth = MeasureTextEx(*font, (line + word).c_str(), fontSize, spacing).x;
			if (currentLineWidth > maxwidth)
			{
				lines.push_back(line);
				line.clear();
				line += word + " ";
			}
			else
			{
				line += word + " ";
			}
		}

		lines.push_back(line);

		line.clear();
	}

	auto it = lines.begin();
	float y = position.y;
	while (it != lines.end())
	{
		if (outlined)
		{
			DrawOutlinedText(font, (*it).c_str(), Vector2{ position.x, y }, fontSize, spacing, color);
		}
		else
		{
			DrawTextEx(*font, (*it).c_str(), Vector2{ position.x, y }, fontSize, spacing, color);
		}
		y += fontSize * 1.2f;
		++it;
	}
}


void AddObjectToContainer(int objectID, int containerID)
{
	U7Object* object = GetObjectFromID(objectID);
	U7Object* container = GetObjectFromID(containerID);

	if (object == nullptr || container == nullptr)
	{
		Log("AddObjectToContainer ERROR: object=" + std::to_string(objectID) + " is " + (object ? "valid" : "NULL") +
			", container=" + std::to_string(containerID) + " is " + (container ? "valid" : "NULL"));
		return;
	}

	bool success = container->AddObjectToInventory(objectID);

	// Debug: Log inventory addition
	static int addCount = 0;
	if (addCount < 30)
	{
		Log("AddObjectToContainer: Added object " + std::to_string(objectID) + " to container " + std::to_string(containerID) +
			" (success=" + std::string(success ? "true" : "false") + ", inventory size now=" + std::to_string(container->m_inventory.size()) + ")");
		addCount++;
	}

	// Objects in containers are not in world chunks
	UnassignObjectChunk(object);
}

extern float g_DrawScale; // Defined in StateMachine.cpp

std::shared_ptr<Sprite> g_BoxTL;
std::shared_ptr<Sprite> g_BoxT;
std::shared_ptr<Sprite> g_BoxTR;
std::shared_ptr<Sprite> g_BoxL;
std::shared_ptr<Sprite> g_BoxC;
std::shared_ptr<Sprite> g_BoxR;
std::shared_ptr<Sprite> g_BoxBL;
std::shared_ptr<Sprite> g_BoxB;
std::shared_ptr<Sprite> g_BoxBR;

std::vector<std::shared_ptr<Sprite> > g_Borders;
std::vector<std::shared_ptr<Sprite> > g_ConversationBorders;

shared_ptr<Sprite> g_InactiveButtonL;
shared_ptr<Sprite> g_InactiveButtonM;
shared_ptr<Sprite> g_InactiveButtonR;
shared_ptr<Sprite> g_ActiveButtonL;
shared_ptr<Sprite> g_ActiveButtonM;
shared_ptr<Sprite> g_ActiveButtonR;

shared_ptr<Sprite> g_ShapeButtonL;
shared_ptr<Sprite> g_ShapeButtonM;
shared_ptr<Sprite> g_ShapeButtonR;

shared_ptr<Sprite> g_LeftArrow;
shared_ptr<Sprite> g_RightArrow;

shared_ptr<Sprite> g_gumpBackground;
shared_ptr<Sprite> g_gumpCheckmarkUp;
shared_ptr<Sprite> g_gumpCheckmarkDown;

shared_ptr<Sprite> g_GitHubButton;
shared_ptr<Sprite> g_XButton;
shared_ptr<Sprite> g_YouTubeButton;
shared_ptr<Sprite> g_PatreonButton;
shared_ptr<Sprite> g_KoFiButton;

shared_ptr<Sprite> g_gumpNumberBarBackground;
shared_ptr<Sprite> g_gumpNumberBarMarker;
shared_ptr<Sprite> g_gumpNumberBarRightArrow;
shared_ptr<Sprite> g_gumpNumberBarLeftArrow;


shared_ptr<Texture2D> g_statsBackground;
Texture2D g_statAttsIcons[kStatAttsIconCount] = {};
bool g_statAttsIconsLoaded = false;

Camera g_camera = { 0 };

bool g_hasCameraChanged = true;

EngineModes g_engineMode = EngineModes::ENGINE_MODE_BLACK_GATE;

std::string g_engineModeStrings[] = { "blackgate", "serpentisle", "NONE" };

void OpenURL(const std::string& url)
{
#ifdef __linux__
	std::string command = "xdg-open " + url;
#elif _WIN32
	std::string command = "start " + url;
#elif __APPLE__
	std::string command = "open " + url;
#else
	return; // Unsupported platform
#endif
	std::system(command.c_str());
}

// Black Gate save/load wash. Exult Game_window::plasma fills a VGA index
// buffer, setup_load_palette loads INTROPAL.DAT flex entry 2, and
// cycle_load_palette rotates indices 128-207 by 4 every 75 ms. The pixels stay
// put; the red ramp slides, which is the "inside a moongate" look. Serpent
// Isle uses a blue ramp from MAINSHP.FLX instead. Entry 2 is a 1536-byte
// double palette: pal1 is the even bytes (Palette::set_loaded).
namespace
{

constexpr int kPlasmaW = 320;
constexpr int kPlasmaH = 180;
constexpr int kPlasmaStart = 128;
constexpr int kPlasmaRange = 80;
// One palette entry per frame. Exult steps 4 entries every 75 ms, which is
// the same speed, but that jump reads as a chunky pop when we cannot present
// on every tick. Missed time is dropped instead of replayed as a burst.
constexpr double kPlasmaStepSeconds = 1.0 / 60.0;

struct PlasmaLoadScreen
{
	bool ready = false;
	Texture2D texture = {};
	std::vector<unsigned char> indices;
	std::vector<unsigned char> pixels;
	unsigned char ramp[kPlasmaRange][3] = {};
	double cycleClock = 0.0;
};

PlasmaLoadScreen g_plasma;
std::string g_busyStatus;
double g_lastBusyPresent = 0.0;
bool g_busyActive = false;

// Same clip the intro moongate loops (play_looping_sound_effect id 77).
// Raylib sounds do not loop by themselves, and a load stage does not return
// to the mixer until it finishes, so the wash keeps a stitched copy long
// enough to cover one stage. A later paint restarts it if the plasma outlasts
// that copy.
constexpr int kMoongateSfxId = 77;
constexpr double kMoongateLoopSeconds = 20.0;

Sound g_moongateLoop = {};
bool g_moongateLoopReady = false;
bool g_moongateHeld = false;

bool EnsureMoongateLoopLoaded()
{
	if (g_moongateLoopReady)
	{
		return g_moongateLoop.frameCount > 0;
	}

	g_moongateLoopReady = true;
	const std::string path = BuildU7SfxPath(kMoongateSfxId);
	Wave wave = LoadWave(path.c_str());
	if (wave.data == nullptr || wave.frameCount == 0 || wave.sampleRate == 0)
	{
		if (wave.data != nullptr)
		{
			UnloadWave(wave);
		}
		return false;
	}

	const int bytesPerSample = wave.sampleSize / 8;
	const int channels = wave.channels > 0 ? wave.channels : 1;
	int repeats = 1;
	if (bytesPerSample > 0 && (wave.sampleSize % 8) == 0)
	{
		const double seconds = static_cast<double>(wave.frameCount) / static_cast<double>(wave.sampleRate);
		if (seconds > 0.05)
		{
			repeats = static_cast<int>(std::ceil(kMoongateLoopSeconds / seconds));
			if (repeats < 1)
			{
				repeats = 1;
			}
		}
	}

	Wave source = wave;
	std::vector<unsigned char> stitched;
	if (repeats > 1)
	{
		const size_t srcBytes = static_cast<size_t>(wave.frameCount) * static_cast<size_t>(bytesPerSample) * static_cast<size_t>(channels);
		stitched.resize(srcBytes * static_cast<size_t>(repeats));
		for (int i = 0; i < repeats; ++i)
		{
			std::memcpy(stitched.data() + srcBytes * static_cast<size_t>(i), wave.data, srcBytes);
		}
		source.data = stitched.data();
		source.frameCount = wave.frameCount * static_cast<unsigned int>(repeats);
	}

	g_moongateLoop = LoadSoundFromWave(source);
	UnloadWave(wave);
	return g_moongateLoop.frameCount > 0;
}

void HoldMoongateLoop()
{
	g_moongateHeld = true;
	if (!g_SoundSystem || !EnsureMoongateLoopLoaded())
	{
		return;
	}

	const float volume = g_SoundSystem->GetGlobalSoundVolume() / 100.0f;
	SetSoundVolume(g_moongateLoop, volume);
	// PlaySound restarts the cursor. Only start it when the copy has finished.
	if (!IsSoundPlaying(g_moongateLoop))
	{
		SetSoundPan(g_moongateLoop, 0.5f);
		PlaySound(g_moongateLoop);
	}
}

void StopMoongateLoop()
{
	if (g_moongateLoop.frameCount == 0)
	{
		return;
	}
	if (IsSoundPlaying(g_moongateLoop))
	{
		StopSound(g_moongateLoop);
	}
}

void FillFallbackRamp(unsigned char ramp[kPlasmaRange][3])
{
	for (int i = 0; i < kPlasmaRange; ++i)
	{
		const int rise = (i < 40) ? (8 + i) : (8 + (kPlasmaRange - 1 - i));
		const int r = std::min(63, rise);
		const int b = (i > 50) ? std::min(63, (i - 50) / 2) : 0;
		ramp[i][0] = static_cast<unsigned char>(r * 255 / 63);
		ramp[i][1] = 0;
		ramp[i][2] = static_cast<unsigned char>(b * 255 / 63);
	}
}

bool LoadBgIntroRamp(unsigned char ramp[kPlasmaRange][3])
{
	std::string path = "Data/U7/STATIC/INTROPAL.DAT";
	if (g_Engine)
	{
		const std::string dataPath = g_Engine->m_EngineConfig.GetString("data_path");
		if (!dataPath.empty())
		{
			path = dataPath + "/STATIC/INTROPAL.DAT";
		}
	}

	std::ifstream file(path, std::ios::binary);
	if (!file)
	{
		return false;
	}

	file.seekg(80);
	unsigned int ignored = 0;
	unsigned int count = 0;
	file.read(reinterpret_cast<char*>(&ignored), 4);
	file.read(reinterpret_cast<char*>(&count), 4);
	(void)ignored;
	if (!file || count < 3)
	{
		return false;
	}

	file.seekg(40, std::ios::cur);

	int offset = 0;
	int length = 0;
	for (unsigned int i = 0; i < 3; ++i)
	{
		file.read(reinterpret_cast<char*>(&offset), 4);
		file.read(reinterpret_cast<char*>(&length), 4);
	}
	if (!file || offset <= 0 || length < 1536)
	{
		return false;
	}

	std::vector<unsigned char> buf(static_cast<size_t>(length));
	file.seekg(offset);
	file.read(reinterpret_cast<char*>(buf.data()), length);
	if (!file)
	{
		return false;
	}

	for (int i = 0; i < kPlasmaRange; ++i)
	{
		const int index = kPlasmaStart + i;
		const int base = index * 3;
		const int r = buf[static_cast<size_t>(base * 2)];
		const int g = buf[static_cast<size_t>(base * 2 + 2)];
		const int b = buf[static_cast<size_t>(base * 2 + 4)];
		ramp[i][0] = static_cast<unsigned char>(r * 255 / 63);
		ramp[i][1] = static_cast<unsigned char>(g * 255 / 63);
		ramp[i][2] = static_cast<unsigned char>(b * 255 / 63);
	}
	return true;
}

void StampIndex(std::vector<unsigned char>& indices, int x, int y, int w, int h, unsigned char color)
{
	for (int yy = y; yy < y + h; ++yy)
	{
		if (yy < 0 || yy >= kPlasmaH)
		{
			continue;
		}
		for (int xx = x; xx < x + w; ++xx)
		{
			if (xx < 0 || xx >= kPlasmaW)
			{
				continue;
			}
			indices[static_cast<size_t>(yy * kPlasmaW + xx)] = color;
		}
	}
}

void BuildPlasmaIndices(std::vector<unsigned char>& indices)
{
	indices.assign(static_cast<size_t>(kPlasmaW * kPlasmaH), static_cast<unsigned char>(kPlasmaStart));

	std::mt19937 rng(0x7531u);
	std::uniform_int_distribution<int> colorDist(kPlasmaStart, kPlasmaStart + kPlasmaRange - 1);
	std::uniform_int_distribution<int> xDist(0, kPlasmaW - 1);
	std::uniform_int_distribution<int> yDist(0, kPlasmaH - 1);
	std::uniform_int_distribution<int> jitter(-8, 8);

	const int splats = kPlasmaW * kPlasmaH;
	for (int i = 0; i < splats; ++i)
	{
		const unsigned char color = static_cast<unsigned char>(colorDist(rng));
		const int px = xDist(rng);
		const int py = yDist(rng);
		for (int j = 0; j < 6; ++j)
		{
			const int px2 = px + jitter(rng);
			const int py2 = py + jitter(rng);
			StampIndex(indices, px2 - 1, py2, 3, 1, color);
			StampIndex(indices, px2, py2 - 1, 1, 3, color);
		}
	}
}

void PaintPlasma(PlasmaLoadScreen& screen)
{
	const size_t count = screen.indices.size();
	screen.pixels.resize(count * 4);
	for (size_t i = 0; i < count; ++i)
	{
		int slot = static_cast<int>(screen.indices[i]) - kPlasmaStart;
		if (slot < 0 || slot >= kPlasmaRange)
		{
			slot = 0;
		}
		const size_t p = i * 4;
		screen.pixels[p] = screen.ramp[slot][0];
		screen.pixels[p + 1] = screen.ramp[slot][1];
		screen.pixels[p + 2] = screen.ramp[slot][2];
		screen.pixels[p + 3] = 255;
	}
}

// Exult rotate_colors(..., +1) moves the last color in the range to the front.
void RotateRamp(unsigned char ramp[kPlasmaRange][3], int steps)
{
	steps %= kPlasmaRange;
	if (steps < 0)
	{
		steps += kPlasmaRange;
	}
	if (steps == 0)
	{
		return;
	}

	unsigned char next[kPlasmaRange][3];
	for (int i = 0; i < kPlasmaRange; ++i)
	{
		const int src = (i - steps + kPlasmaRange) % kPlasmaRange;
		next[i][0] = ramp[src][0];
		next[i][1] = ramp[src][1];
		next[i][2] = ramp[src][2];
	}
	for (int i = 0; i < kPlasmaRange; ++i)
	{
		ramp[i][0] = next[i][0];
		ramp[i][1] = next[i][1];
		ramp[i][2] = next[i][2];
	}
}

bool EnsurePlasma(PlasmaLoadScreen& screen)
{
	if (screen.ready)
	{
		return screen.texture.id != 0;
	}

	screen.ready = true;
	if (!LoadBgIntroRamp(screen.ramp))
	{
		Log("INTROPAL.DAT plasma palette missing; using a red stand-in.");
		FillFallbackRamp(screen.ramp);
	}
	BuildPlasmaIndices(screen.indices);
	PaintPlasma(screen);

	Image img = {};
	img.data = screen.pixels.data();
	img.width = kPlasmaW;
	img.height = kPlasmaH;
	img.mipmaps = 1;
	img.format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
	screen.texture = LoadTextureFromImage(img);
	if (screen.texture.id != 0)
	{
		// 320x180 is half of the 640x360 UI, so point sampling stays on whole pixels.
		SetTextureFilter(screen.texture, TEXTURE_FILTER_POINT);
	}
	screen.cycleClock = GetTime();
	return screen.texture.id != 0;
}

void AdvancePlasma(PlasmaLoadScreen& screen)
{
	const double now = GetTime();
	if (screen.cycleClock <= 0.0)
	{
		screen.cycleClock = now;
	}
	if (now - screen.cycleClock < kPlasmaStepSeconds)
	{
		return;
	}

	RotateRamp(screen.ramp, 1);
	screen.cycleClock += kPlasmaStepSeconds;
	if (now - screen.cycleClock > kPlasmaStepSeconds)
	{
		screen.cycleClock = now;
	}
	PaintPlasma(screen);
	if (screen.texture.id != 0)
	{
		UpdateTexture(screen.texture, screen.pixels.data());
	}
}

void PaintBusyWash()
{
	HoldMoongateLoop();

	const bool haveTexture = EnsurePlasma(g_plasma);

	int screenW = GetScreenWidth();
	int screenH = GetScreenHeight();
	if (g_Engine && g_Engine->m_ScreenWidth > 0.0f && g_Engine->m_ScreenHeight > 0.0f)
	{
		screenW = static_cast<int>(g_Engine->m_ScreenWidth);
		screenH = static_cast<int>(g_Engine->m_ScreenHeight);
	}

	if (haveTexture)
	{
		DrawTexturePro(g_plasma.texture,
			Rectangle{ 0, 0, static_cast<float>(g_plasma.texture.width), static_cast<float>(g_plasma.texture.height) },
			Rectangle{ 0, 0, static_cast<float>(screenW), static_cast<float>(screenH) },
			Vector2{ 0, 0 }, 0.0f, WHITE);
	}
	if (g_Font && g_Font->texture.id != 0 && !g_busyStatus.empty())
	{
		// Same corner as the startup console: top-left of the window.
		const float fontSize = static_cast<float>(g_Font->baseSize);
		DrawOutlinedText(g_Font, g_busyStatus, Vector2{ 0, 0 }, fontSize, 1, WHITE);
	}
}

void DrawBusyFrame()
{
	if (EnsurePlasma(g_plasma))
	{
		AdvancePlasma(g_plasma);
	}

	// EndDrawing waits out the 60 fps budget. A load pump should swap and
	// answer the window, then get back to work.
	SetTargetFPS(0);
	BeginDrawing();
	ClearBackground(BLACK);
	PaintBusyWash();
	EndDrawing();
	SetTargetFPS(VR::TargetFps());
	g_lastBusyPresent = GetTime();
}

} // namespace

void PresentBusyFrame(const std::string& status)
{
	g_busyStatus = status;
	g_busyActive = true;
	DrawBusyFrame();
}

void DrawBusyWash()
{
	PaintBusyWash();
}

void PumpBusyFrame(const std::string& status)
{
	if (!g_busyActive)
	{
		return;
	}
	if (!status.empty())
	{
		g_busyStatus = status;
	}
	if (GetTime() - g_lastBusyPresent < kPlasmaStepSeconds)
	{
		return;
	}
	DrawBusyFrame();
}

void EndBusyFrame()
{
	g_busyActive = false;
}

void SettlePlasmaMoongate()
{
	if (g_moongateHeld)
	{
		g_moongateHeld = false;
		return;
	}
	StopMoongateLoop();
}

void ShutdownPlasmaMoongate()
{
	StopMoongateLoop();
	if (g_moongateLoop.frameCount > 0)
	{
		UnloadSound(g_moongateLoop);
		g_moongateLoop = {};
	}
	g_moongateLoopReady = false;
	g_moongateHeld = false;
}

// Pathfinding grid update notification
void NotifyPathfindingGridUpdate(int worldX, int worldZ, int radius)
{
	// Tall ground solids are baked into m_groundCost. When a metal wall / door
	// opens, sinks, or changes shape, those stamps must be refreshed or the
	// old footprint stays impassable for both drive and pathfinding (#876).
	if (g_pathfindingSystem)
		g_pathfindingSystem->RefreshGroundCostAround(worldX, worldZ, radius);

	// Dynamic light LOS uses the same wall/door footprints — rebuild lighting.
	if (g_Terrain)
		g_Terrain->MarkDirty();
}

#ifdef DEBUG_NPC_PATHFINDING
void PrintNPCPathStats()
{
	if (g_npcMaxPathStats.empty())
	{
		AddConsoleString("No NPC pathfinding stats collected yet.", YELLOW);
		return;
	}

	// Convert to vector for sorting
	std::vector<NPCPathStats> stats;
	stats.reserve(g_npcMaxPathStats.size());
	for (const auto& pair : g_npcMaxPathStats)
	{
		stats.push_back(pair.second);
	}

	// Sort by distance (longest first)
	std::sort(stats.begin(), stats.end(), [](const NPCPathStats& a, const NPCPathStats& b) {
		return a.distance > b.distance;
	});

	// Print header
	AddConsoleString("=== NPC Longest Pathfinding Routes (sorted by distance) ===", SKYBLUE);
	AddConsoleString("Total NPCs tracked: " + std::to_string(stats.size()), SKYBLUE);

	// Print each NPC's longest path
	for (const auto& stat : stats)
	{
		std::string msg = "NPC " + std::to_string(stat.npcID) +
			": Distance=" + std::to_string((int)stat.distance) + " tiles" +
			", Waypoints=" + std::to_string(stat.waypointCount) +
			", From=(" + std::to_string((int)stat.startPos.x) + "," + std::to_string((int)stat.startPos.z) + ")" +
			" To=(" + std::to_string((int)stat.endPos.x) + "," + std::to_string((int)stat.endPos.z) + ")";
		AddConsoleString(msg, WHITE);
	}

	AddConsoleString("=== End of NPC Path Stats ===", SKYBLUE);
}
#endif


// int l_add_dialogue(lua_State* L)
// {
// 	const char* message = luaL_checkstring(L, 1);
// 	printf("Lua says: %s\n", message);
// 	return 0;
// }

// Helper function to parse U7 text format: "a/<singular>//<plural>/s"
// Returns singular or plural with quantity
std::string ParseU7TextFormat(const std::string& rawText, int quantity)
{
	// Format can be:
	// "bread" - no slashes, just a name
	// "a/garlic//s" - article/singular_name/middle_part/plural_suffix
	// "/kni/fe/ves" - /prefix/suffix/plural_ending (for knife/knives)

	size_t firstSlash = rawText.find('/');
	if (firstSlash == std::string::npos)
	{
		// No slashes: a plain name ("spider silk"). A stack still shows its count.
		if (quantity > 1)
			return std::to_string(quantity) + " " + rawText;
		return rawText;
	}

	// Find the second slash
	size_t secondSlash = rawText.find('/', firstSlash + 1);
	if (secondSlash == std::string::npos)
	{
		// Malformed, return as-is
		return rawText;
	}

	// Get the article (before first slash)
	std::string article = rawText.substr(0, firstSlash);

	// Get the first part (between 1st and 2nd slash)
	std::string firstPart = rawText.substr(firstSlash + 1, secondSlash - firstSlash - 1);

	// Find the third slash
	size_t thirdSlash = rawText.find('/', secondSlash + 1);

	// Check if there's content between 2nd and 3rd slash (middle part exists)
	bool hasMiddlePart = (thirdSlash != std::string::npos) && (thirdSlash > secondSlash + 1);

	std::string singularName;
	std::string pluralName;

	if (hasMiddlePart)
	{
		// Format: article/prefix/suffix/plural_ending (e.g., "/kni/fe/ves")
		std::string prefix = firstPart;
		std::string suffix = rawText.substr(secondSlash + 1, thirdSlash - secondSlash - 1);
		std::string pluralEnding = rawText.substr(thirdSlash + 1);

		singularName = prefix + suffix;  // "kni" + "fe" = "knife"
		pluralName = prefix + pluralEnding;  // "kni" + "ves" = "knives"
	}
	else
	{
		// Format: article/singular_name//plural_suffix (e.g., "a/garlic//s")
		singularName = firstPart;
		std::string pluralSuffix = "";
		if (thirdSlash != std::string::npos && thirdSlash + 1 < rawText.length())
		{
			pluralSuffix = rawText.substr(thirdSlash + 1);
		}
		pluralName = singularName + pluralSuffix;  // "garlic" + "s" = "garlics"
	}

	if (quantity == 1)
	{
		// Only add article if it's not empty and not just whitespace
		if (!article.empty() && article.find_first_not_of(" \t") != std::string::npos)
			return article + " " + singularName;
		else
			return singularName;
	}
	else
	{
		// Plural: quantity + plural name
		if (quantity > 0)
			return std::to_string(quantity) + " " + pluralName;
		else
			return singularName; // quantity 0 or invalid, just show the name
	}
}

std::string GetShapeFrameName(int shape, int frame, int quantity)
{
	// Check if misc_names are loaded yet
	if (!g_miscNames.empty())
	{
		// Shape 842: Reagents (8 frames)
		if (shape == 842 && frame >= 0 && frame < 8)
		{
			// Reagents: frames 0-7 map to misc_names 256-263
			// (black pearl, blood moss, nightshade, mandrake, garlic, ginseng, spider silk, sulfurous ash)
			int miscIndex = 256 + frame;
			if (miscIndex < g_miscNames.size())
			{
				return ParseU7TextFormat(g_miscNames[miscIndex], quantity);
			}
		}

		// Shape 377: Food items (32 frames)
		if (shape == 377 && frame >= 0 && frame < 32)
		{
			// Food items: frames 0-31 map to misc_names 267-298
			// (bread, bread, rolls, fruitcake, cake, pie, pastry, sausage, mutton, beef, fowl, etc.)
			int miscIndex = 267 + frame;
			if (miscIndex < g_miscNames.size())
			{
				return ParseU7TextFormat(g_miscNames[miscIndex], quantity);
			}
		}

		// Shape 675: Desk items (21 frames)
		if (shape == 675 && frame >= 0 && frame < 21)
		{
			// Desk items: frames 0-20 map to misc_names 301-321
			int miscIndex = 301 + frame;
			if (miscIndex < g_miscNames.size())
			{
				return ParseU7TextFormat(g_miscNames[miscIndex], quantity);
			}
		}

		// TODO: Shape 863: Kitchen items - need to find correct misc_names mapping from Exult
	}

	// Fall back to shape name if no frame-specific name found
	// Still parse it to handle the "a/name//s" format
	if (shape >= 0 && shape < 1024)
	{
		std::string shapeName = g_objectDataTable[shape].m_name;
		if (!shapeName.empty())
		{
			return ParseU7TextFormat(shapeName, quantity);
		}
	}

	return "unknown";
}

std::string GetObjectDisplayName(U7Object* object)
{
	if (!object || !object->m_shapeData)
		return "Unknown";

	// Someone the player has talked to goes by name, and so does anyone in the
	// party. Until then it is only what they look like ("noble", "entertainer").
	if (object->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC && object->m_NPCData && object->m_NPCID != 0)
	{
		const bool known = (object->m_flags & kObjFlagMet) != 0
			|| (g_Player && g_Player->NPCIDInParty(object->m_NPCID));
		// The name field is 16 bytes, and a full one has no end mark.
		const char* name = object->m_NPCData->name;
		const char* nameEnd = std::find(name, name + sizeof(object->m_NPCData->name), '\0');
		if (known && nameEnd != name)
			return std::string(name, nameEnd);
	}

	int shape = object->m_shapeData->GetShape();
	
	// Calculate quantity correctly for stackable items
	// For stackable items (shape type 3), quality field lower 7 bits = quantity
	// High bit (0x80) is used for other flags and must be masked off
	int quantity = 1;
	char shapeType = (shape >= 0 && shape < 1024) ? g_objectDataTable[shape].m_shapeType : 0;
	
	// Check shape type from global table
	if (shapeType == 3)
	{
		quantity = object->m_Quality & 0x7f;
		if (quantity == 0) quantity = 1;
	}

	return GetShapeFrameName(shape, object->m_shapeData->GetFrame(), quantity);
}

// Split text into lowercase words for search boxes.
// Numbers also get a copy without leading zeros, so "87" finds "npc_zorn_0087".
vector<string> GetSearchWords(const string& text)
{
	vector<string> words;
	string word;
	for (char c : text + " ")
	{
		if (isalnum((unsigned char)c))
		{
			word += (char)tolower((unsigned char)c);
		}
		else if (!word.empty())
		{
			words.push_back(word);
			size_t firstNonZero = word.find_first_not_of('0');
			if (firstNonZero > 0 && firstNonZero != string::npos)
			{
				words.push_back(word.substr(firstNonZero));
			}
			word.clear();
		}
	}
	return words;
}

// Score how well one typed word matches a list of words (0-100).
// Exact beats prefix, prefix beats substring, and anything else gets a typo-tolerant
// similarity: 2 * LCS / total length, the same formula as RapidFuzz's fuzz::ratio.
float GetSearchWordScore(const string& typed, const vector<string>& words)
{
	float best = 0;
	for (const string& word : words)
	{
		float score = 0;
		if (word == typed)
		{
			return 100;
		}
		else if (word.compare(0, typed.size(), typed) == 0)
		{
			score = 95;
		}
		else if (typed.size() >= 3 && word.find(typed) != string::npos)
		{
			score = 85;
		}
		else
		{
			// Longest common subsequence, keeping one row of the table
			vector<int> row(word.size() + 1, 0);
			for (char t : typed)
			{
				int diagonal = 0;
				for (size_t i = 1; i <= word.size(); ++i)
				{
					int above = row[i];
					row[i] = (t == word[i - 1]) ? diagonal + 1 : max(row[i], row[i - 1]);
					diagonal = above;
				}
			}
			score = 200.0f * row[word.size()] / (typed.size() + word.size());
			if (score < 70)
			{
				score = 0;
			}
		}
		best = max(best, score);
	}
	return best;
}

std::string FindNPCScriptByID(int npcID)
{
	// Format NPC ID as 4-digit hex suffix: _XXXX
	stringstream ss;
	ss << std::setfill('0') << std::setw(4) << npcID;
	string suffix = "_" + ss.str();

	// Search for script ending with this suffix that starts with "npc_"
	for (int i = 0; i < g_ScriptingSystem->m_scriptFiles.size(); ++i)
	{
		const string& name = g_ScriptingSystem->m_scriptFiles[i].first;

		// Check if name starts with "npc_" and ends with the suffix
		if (name.length() >= 4 + suffix.length() &&
			name.substr(0, 4) == "npc_" &&
			name.compare(name.length() - suffix.length(), suffix.length(), suffix) == 0)
		{
			return name;
		}
	}

	return "";  // No matching NPC script found
}

std::string GetObjectScriptName(U7Object* object)
{
	if (!object)
		return "";

	// NPCs with conversation trees use NPC ID-based scripts
	if (object->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC && object->m_hasConversationTree)
	{
		return FindNPCScriptByID(object->m_NPCID);
	}
	// Regular objects use shape table scripts
	else
	{
		int shape = object->m_shapeData->GetShape();
		int frame = object->m_shapeData->GetFrame();
		if (shape < g_shapeTable.size() && frame < g_shapeTable[shape].size())
		{
			const std::string& scriptName = g_shapeTable[shape][frame].m_luaScript;
			if (!scriptName.empty() && scriptName != "default")
			{
				return scriptName;
			}
		}
	}

	return "";  // No script or using default
}

// Equipment slot configuration loaded from slots.json
static std::map<int, std::vector<EquipmentSlot>> g_equipmentSlotMap;      // Valid slots item can be placed in
static std::map<int, std::vector<EquipmentSlot>> g_equipmentSlotFillsMap; // All slots item occupies when equipped

// WEAPONS.DAT / AMMO.DAT / ARMOR.DAT / EQUIP.DAT (Exult binary layouts).
static std::unordered_map<int, WeaponData> g_weaponDataMap;
static std::unordered_map<int, AmmoData> g_ammoDataMap;
static std::unordered_map<int, ArmorData> g_armorDataMap;
// Index 0 unused; MONSTERS.DAT equip_offset is 1-based into this table.
static std::vector<EquipRecord> g_equipTable;

static std::string CombatStaticDataPath()
{
	std::string dataPath;
	if (g_Engine)
		dataPath = g_Engine->m_EngineConfig.GetString("data_path");
	if (dataPath.empty())
		dataPath = "Data/U7";
	return dataPath;
}

static bool ReadStaticDatFile(const std::string& path, std::vector<unsigned char>& outBuf)
{
	std::ifstream file(path, std::ios::binary);
	if (!file.is_open())
	{
		Log("ERROR: Could not open " + path);
		return false;
	}
	file.seekg(0, std::ios::end);
	const std::streamoff fileSize = file.tellg();
	file.seekg(0, std::ios::beg);
	if (fileSize <= 0)
	{
		Log("ERROR: " + path + " is empty");
		return false;
	}
	outBuf.resize(static_cast<size_t>(fileSize));
	file.read(reinterpret_cast<char*>(outBuf.data()), fileSize);
	if (!file)
	{
		Log("ERROR: Failed reading " + path);
		return false;
	}
	return true;
}

namespace
{
	// WIHH.DAT: per shape, 32 frames of (x, y); x or y past 63 means none.
	std::vector<std::array<unsigned char, 64>> g_weaponInHand;
	std::vector<bool> g_hasWeaponInHand;
	std::unordered_map<const Texture*, SpriteFrameInfo> g_spriteFrameInfo;
}

void LoadWeaponInHandData()
{
	g_weaponInHand.assign(1024, {});
	g_hasWeaponInHand.assign(1024, false);
	const std::string path = CombatStaticDataPath() + "/STATIC/WIHH.DAT";
	std::vector<unsigned char> buf;
	if (!ReadStaticDatFile(path, buf) || buf.size() < 2048)
		return;
	// 1024 offsets, then 64-byte records (as Exult's Shapes_vga_file reads it).
	int count = 0;
	for (int shape = 0; shape < 1024; ++shape)
	{
		const size_t offset = buf[shape * 2] | (buf[shape * 2 + 1] << 8);
		if (offset == 0 || offset < 2048 || offset + 64 > buf.size())
			continue;
		std::copy(buf.begin() + offset, buf.begin() + offset + 64, g_weaponInHand[shape].begin());
		g_hasWeaponInHand[shape] = true;
		++count;
	}
	Log("Loaded WIHH.DAT: hand positions for " + std::to_string(count) + " shapes");
}

bool GetWeaponInHandOffset(int shape, int frame, int& x, int& y)
{
	if (shape < 0 || shape >= static_cast<int>(g_hasWeaponInHand.size()) || !g_hasWeaponInHand[shape]
		|| frame < 0 || frame >= 32)
		return false;
	const unsigned char px = g_weaponInHand[shape][frame * 2];
	const unsigned char py = g_weaponInHand[shape][frame * 2 + 1];
	if (px > 63 || py > 63)
		return false;
	x = px;
	y = py;
	return true;
}

void RegisterSpriteFrameInfo(const Texture* texture, const SpriteFrameInfo& info)
{
	if (texture)
		g_spriteFrameInfo[texture] = info;
}

const SpriteFrameInfo* FindSpriteFrameInfo(const Texture* texture)
{
	auto it = g_spriteFrameInfo.find(texture);
	return it == g_spriteFrameInfo.end() ? nullptr : &it->second;
}

void LoadWeaponData()
{
	g_weaponDataMap.clear();

	const std::string path = CombatStaticDataPath() + "/STATIC/WEAPONS.DAT";
	std::vector<unsigned char> buf;
	if (!ReadStaticDatFile(path, buf))
		return;

	// Stock BG file is 2416 bytes = 1 pad + 115 * 21. Prefer that alignment; else try 0.
	constexpr size_t kEntrySize = 21;
	size_t start = 0;
	if ((buf.size() % kEntrySize) == 1)
		start = 1;
	else if (buf.size() < kEntrySize)
	{
		Log("ERROR: " + path + " too small (" + std::to_string(buf.size()) + " bytes)");
		return;
	}

	const size_t usable = buf.size() - start;
	const size_t count = usable / kEntrySize;
	for (size_t i = 0; i < count; ++i)
	{
		const unsigned char* p = buf.data() + start + i * kEntrySize;
		WeaponData w;
		w.shape = p[0] | (p[1] << 8);
		if (w.shape <= 0 || w.shape >= 1024)
			continue;

		w.ammoFamily = static_cast<int16_t>(p[2] | (p[3] << 8));
		w.projectile = static_cast<int16_t>(p[4] | (p[5] << 8));
		w.damage = p[6];
		const unsigned char flags0 = p[7];
		w.lucky = (flags0 & 1) != 0;
		w.damageType = static_cast<WeaponDamageType>((flags0 >> 4) & 15);
		const unsigned char rangeByte = p[8];
		w.autohit = (rangeByte & 1) != 0;
		w.uses = static_cast<WeaponUses>((rangeByte >> 1) & 3);
		w.range = static_cast<unsigned char>(rangeByte >> 3);
		// p[9]=flags1, p[10]=flags2, p[11]=powers (Exult Weapon_info::read).
		w.powers = p[11];
		w.noBlocking = ((flags0 >> 2) & 1) != 0;
		w.explodes = ((flags0 >> 1) & 1) != 0;
		// missile_speed: nonzero flags1 field means 4; else flags2 speed maps to 3/2/1.
		const unsigned char flags1 = p[9];
		const unsigned char flags2 = p[10];
		const unsigned char speedField = static_cast<unsigned char>((flags1 >> 2) & 3);
		const int actorSpeed = (flags2 >> 5) & 7;
		if (speedField != 0)
			w.missileSpeed = 4;
		else if (actorSpeed == 0)
			w.missileSpeed = 3;
		else if (actorSpeed < 3)
			w.missileSpeed = 2;
		else
			w.missileSpeed = 1;
		g_weaponDataMap[w.shape] = w;
	}

	Log("Loaded WEAPONS.DAT: " + std::to_string(g_weaponDataMap.size()) + " weapons from " + path);
}

void LoadAmmoData()
{
	g_ammoDataMap.clear();

	const std::string path = CombatStaticDataPath() + "/STATIC/AMMO.DAT";
	std::vector<unsigned char> buf;
	if (!ReadStaticDatFile(path, buf))
		return;

	// Stock BG: 274 bytes = 1 pad + 21 * 13.
	constexpr size_t kEntrySize = 13;
	size_t start = 0;
	if ((buf.size() % kEntrySize) == 1)
		start = 1;
	else if (buf.size() < kEntrySize)
	{
		Log("ERROR: " + path + " too small (" + std::to_string(buf.size()) + " bytes)");
		return;
	}

	const size_t count = (buf.size() - start) / kEntrySize;
	for (size_t i = 0; i < count; ++i)
	{
		const unsigned char* p = buf.data() + start + i * kEntrySize;
		AmmoData a;
		a.shape = p[0] | (p[1] << 8);
		if (a.shape <= 0 || a.shape >= 1024)
			continue;
		a.familyShape = static_cast<int16_t>(p[2] | (p[3] << 8));
		a.sprite = static_cast<int16_t>(p[4] | (p[5] << 8));
		a.damage = p[6];
		// flags0 at p[7]: lucky bit0, autohit bit1, returns bit2, no_blocking bit3,
		// drop/homing bits 4–5, explodes bit6 (Exult Ammo_info::read).
		const unsigned char flags0 = p[7];
		a.lucky = (flags0 & 1) != 0;
		a.explodes = ((flags0 >> 6) & 1) != 0;
		// flags1 at p[9] (damage_type high nibble); powers at p[10].
		const unsigned char flags1 = p[9];
		a.damageType = static_cast<WeaponDamageType>((flags1 >> 4) & 15);
		a.powers = p[10];
		g_ammoDataMap[a.shape] = a;
	}

	Log("Loaded AMMO.DAT: " + std::to_string(g_ammoDataMap.size()) + " ammo types from " + path);
}

void LoadArmorData()
{
	g_armorDataMap.clear();

	const std::string path = CombatStaticDataPath() + "/STATIC/ARMOR.DAT";
	std::vector<unsigned char> buf;
	if (!ReadStaticDatFile(path, buf))
		return;

	// Stock BG: 351 bytes = 1 pad + 35 * 10.
	constexpr size_t kEntrySize = 10;
	size_t start = 0;
	if ((buf.size() % kEntrySize) == 1)
		start = 1;
	else if (buf.size() < kEntrySize)
	{
		Log("ERROR: " + path + " too small (" + std::to_string(buf.size()) + " bytes)");
		return;
	}

	const size_t count = (buf.size() - start) / kEntrySize;
	for (size_t i = 0; i < count; ++i)
	{
		const unsigned char* p = buf.data() + start + i * kEntrySize;
		ArmorData a;
		a.shape = p[0] | (p[1] << 8);
		if (a.shape <= 0 || a.shape >= 1024)
			continue;
		a.prot = p[2];
		// p[3] unknown; p[4] immunity flags (WeaponDamageType bits).
		a.immune = p[4];
		g_armorDataMap[a.shape] = a;
	}

	Log("Loaded ARMOR.DAT: " + std::to_string(g_armorDataMap.size()) + " armor pieces from " + path);
}

void LoadEquipData()
{
	g_equipTable.clear();

	const std::string path = CombatStaticDataPath() + "/STATIC/EQUIP.DAT";
	std::vector<unsigned char> buf;
	if (!ReadStaticDatFile(path, buf))
		return;

	// Leading count byte, then count * 60-byte records (10 x 6-byte elements).
	if (buf.empty())
	{
		Log("ERROR: " + path + " is empty");
		return;
	}
	const unsigned char count = buf[0];
	constexpr size_t kRecordSize = 60;
	constexpr size_t kElementSize = 6;
	if (buf.size() < 1 + static_cast<size_t>(count) * kRecordSize)
	{
		Log("ERROR: " + path + " truncated (size=" + std::to_string(buf.size()) +
			" count=" + std::to_string(count) + ")");
		return;
	}

	// 1-based indexing: slot 0 is unused padding so equip_offset maps directly.
	g_equipTable.resize(static_cast<size_t>(count) + 1);
	for (unsigned int r = 0; r < count; ++r)
	{
		const unsigned char* rec = buf.data() + 1 + r * kRecordSize;
		EquipRecord& out = g_equipTable[r + 1];
		for (int e = 0; e < 10; ++e)
		{
			const unsigned char* p = rec + e * kElementSize;
			out.elements[e].shape = static_cast<unsigned short>(p[0] | (p[1] << 8));
			out.elements[e].probability = p[2];
			out.elements[e].quantity = p[3];
			// p[4], p[5] unused (always 0 in stock BG).
		}
	}

	Log("Loaded EQUIP.DAT: " + std::to_string(count) + " equip records from " + path);
}

const EquipRecord* GetEquipRecord(int equipOffset1Based)
{
	if (equipOffset1Based <= 0 || equipOffset1Based >= static_cast<int>(g_equipTable.size()))
		return nullptr;
	return &g_equipTable[static_cast<size_t>(equipOffset1Based)];
}

void ApplyMonsterEquipment(U7Object* monster)
{
	if (!monster || monster->m_UnitType != U7Object::UnitTypes::UNIT_TYPE_MONSTER)
		return;

	unsigned char equipOffset = 0;
	for (const MonsterData& md : g_monsterData)
	{
		if (static_cast<int>(md.m_shape) == monster->m_ObjectType)
		{
			equipOffset = md.m_equipOffset;
			break;
		}
	}
	const EquipRecord* rec = GetEquipRecord(static_cast<int>(equipOffset));
	if (!rec)
		return;

	// Inventory lives on the monster so corpses open as lootable containers.
	monster->m_isContainer = true;

	RNG* rng = g_VitalRNG ? g_VitalRNG.get() : g_NonVitalRNG.get();
	if (!rng)
		return;

	auto createOne = [&](int shape, int quantityOrCharges) -> U7Object* {
		if (shape <= 0 || shape >= 1024)
			return nullptr;
		const unsigned int id = GetNextID();
		U7Object* item = AddObject(shape, 0, static_cast<int>(id), -1000.0f, 0.0f, -1000.0f);
		if (!item)
			return nullptr;
		const char shapeType = g_objectDataTable[shape].m_shapeType;
		// shapeType 3 = stackable quantity (gold coins): low 7 bits of Quality.
		if (shapeType == 3)
		{
			int qty = quantityOrCharges;
			if (qty < 1) qty = 1;
			if (qty > 127) qty = 127;
			item->m_Quality = qty & 0x7f;
		}
		if (!monster->AddObjectToInventory(static_cast<int>(id)))
		{
			// Leave the orphan parked in the void rather than on the map.
			item->m_Visible = false;
			item->m_ShouldDraw = false;
			return nullptr;
		}
		return item;
	};

	for (const EquipElement& elem : rec->elements)
	{
		if (elem.shape == 0)
			continue;
		// Exult: (1 + rand%100) > probability → skip
		if (static_cast<int>(rng->RandomRange(1, 100)) > static_cast<int>(elem.probability))
			continue;

		const int shape = static_cast<int>(elem.shape);
		const int tableQty = elem.quantity > 0 ? static_cast<int>(elem.quantity) : 1;
		const char shapeType = (shape >= 0 && shape < 1024) ? g_objectDataTable[shape].m_shapeType : 0;

		if (shapeType == 3)
		{
			// Exult has_quantity: randomize 1..quantity into one stack.
			const int amount = static_cast<int>(rng->RandomRange(1, static_cast<unsigned int>(tableQty)));
			createOne(shape, amount);
		}
		else
		{
			// Non-stackables: create `quantity` separate objects (e.g. 10 daggers).
			for (int i = 0; i < tableQty; ++i)
				createOne(shape, 1);
		}

		// Exult: weapons that consume ammo also spawn a random handful.
		if (const WeaponData* winf = GetWeaponData(shape))
		{
			if (winf->ammoFamily >= 0 && winf->ammoFamily < 1024)
			{
				const int ammoAmount =
					static_cast<int>(rng->RandomRange(1, 10)) +
					static_cast<int>(rng->RandomRange(1, 10));
				const char ammoType = g_objectDataTable[winf->ammoFamily].m_shapeType;
				if (ammoType == 3)
					createOne(winf->ammoFamily, ammoAmount);
				else
				{
					for (int i = 0; i < ammoAmount; ++i)
						createOne(winf->ammoFamily, 1);
				}
			}
		}
	}

	// Prefer the best inventory weapon for engage range (GetEquippedWeapon reads inventory).
	U7Object* bestWeapon = nullptr;
	unsigned char bestDamage = 0;
	for (int itemId : monster->m_inventory)
	{
		U7Object* item = GetObjectFromID(itemId);
		if (!item || !item->m_shapeData)
			continue;
		const WeaponData* w = GetWeaponData(item->m_shapeData->m_shape);
		if (!w)
			continue;
		if (!bestWeapon || w->damage > bestDamage)
		{
			bestWeapon = item;
			bestDamage = w->damage;
		}
	}
	if (bestWeapon && bestWeapon->m_shapeData)
		monster->m_attackRange = GetWeaponAttackRangeTiles(bestWeapon->m_shapeData->m_shape);
}

const WeaponData* GetWeaponData(int shape)
{
	auto it = g_weaponDataMap.find(shape);
	if (it == g_weaponDataMap.end())
		return nullptr;
	return &it->second;
}

const AmmoData* GetAmmoData(int shape)
{
	auto it = g_ammoDataMap.find(shape);
	if (it == g_ammoDataMap.end())
		return nullptr;
	return &it->second;
}

const ArmorData* GetArmorData(int shape)
{
	auto it = g_armorDataMap.find(shape);
	if (it == g_armorDataMap.end())
		return nullptr;
	return &it->second;
}

bool IsRangedWeaponShape(int shape)
{
	const WeaponData* w = GetWeaponData(shape);
	return w && w->uses == WeaponUses::Ranged;
}

float GetWeaponAttackRangeTiles(int shape)
{
	const WeaponData* w = GetWeaponData(shape);
	if (!w)
		return MELEE_RANGE_TILES;

	// Projectile weapons (bow, crossbow, sling, wands…): use DAT max range.
	if (w->uses == WeaponUses::Ranged && w->range > 0)
		return static_cast<float>(w->range);

	// Thrown: still close to throw range from DAT when present.
	if ((w->uses == WeaponUses::PoorThrown || w->uses == WeaponUses::Thrown) && w->range > 0)
		return static_cast<float>(w->range);

	// Melee striking range from DAT is often 3–4; keep our tighter engage for now.
	return MELEE_RANGE_TILES;
}

// String to EquipmentSlot enum conversion
static EquipmentSlot StringToEquipmentSlot(const std::string& slotName)
{
	if (slotName == "SLOT_HEAD") return EquipmentSlot::SLOT_HEAD;
	if (slotName == "SLOT_NECK") return EquipmentSlot::SLOT_NECK;
	if (slotName == "SLOT_TORSO") return EquipmentSlot::SLOT_TORSO;
	if (slotName == "SLOT_LEGS") return EquipmentSlot::SLOT_LEGS;
	if (slotName == "SLOT_HANDS") return EquipmentSlot::SLOT_HANDS;
	if (slotName == "SLOT_FEET") return EquipmentSlot::SLOT_FEET;
	if (slotName == "SLOT_LEFT_HAND") return EquipmentSlot::SLOT_LEFT_HAND;
	if (slotName == "SLOT_RIGHT_HAND") return EquipmentSlot::SLOT_RIGHT_HAND;
	if (slotName == "SLOT_AMMO") return EquipmentSlot::SLOT_AMMO;
	if (slotName == "SLOT_LEFT_RING") return EquipmentSlot::SLOT_LEFT_RING;
	if (slotName == "SLOT_RIGHT_RING") return EquipmentSlot::SLOT_RIGHT_RING;
	if (slotName == "SLOT_BELT") return EquipmentSlot::SLOT_BELT;
	if (slotName == "SLOT_BACKPACK") return EquipmentSlot::SLOT_BACKPACK;
	return EquipmentSlot::SLOT_COUNT;
}

// Load equipment slot configuration from Data/equip_slots.json
void LoadEquipmentSlotsConfig()
{
	g_equipmentSlotMap.clear();
	g_equipmentSlotFillsMap.clear();

	std::string configPath = "Data/equip_slots.json";

	std::ifstream file(configPath);
	if (!file.is_open())
	{
		Log("ERROR: Could not open " + configPath);
		return;
	}

	try
	{
		nlohmann::json config;
		file >> config;

		// New format: root object is a map of shape_id (as string) to item data
		if (config.is_object())
		{
			for (auto& [shapeIdStr, item] : config.items())
			{
				// Convert string key to int
				int shapeId = std::stoi(shapeIdStr);

				if (item.contains("slots") && item["slots"].is_array())
				{
					std::vector<EquipmentSlot> validSlots;

					// Load valid slots (where item can be placed)
					for (const auto& slotName : item["slots"])
					{
						EquipmentSlot slot = StringToEquipmentSlot(slotName.get<std::string>());
						if (slot != EquipmentSlot::SLOT_COUNT)
						{
							validSlots.push_back(slot);
						}
					}

					if (!validSlots.empty())
					{
						g_equipmentSlotMap[shapeId] = validSlots;
					}

					// Load fills (all slots occupied when equipped)
					if (item.contains("fills") && item["fills"].is_array())
					{
						std::vector<EquipmentSlot> fillSlots;
						for (const auto& slotName : item["fills"])
						{
							EquipmentSlot slot = StringToEquipmentSlot(slotName.get<std::string>());
							if (slot != EquipmentSlot::SLOT_COUNT)
							{
								fillSlots.push_back(slot);
							}
						}
						if (!fillSlots.empty())
						{
							g_equipmentSlotFillsMap[shapeId] = fillSlots;
						}
					}
				}
			}
		}

		Log("Loaded equipment slot configuration for " + std::to_string(g_equipmentSlotMap.size()) + " item types");
	}
	catch (const std::exception& e)
	{
		Log("ERROR: Failed to parse " + configPath + ": " + e.what());
	}
}

// Returns all valid equipment slots for an item shape ID
std::vector<EquipmentSlot> GetEquipmentSlotsForShape(int shapeId)
{
	auto it = g_equipmentSlotMap.find(shapeId);
	if (it != g_equipmentSlotMap.end())
	{
		return it->second;
	}
	return {}; // Empty vector if not equippable
}

// Returns all slots this item occupies when equipped (may be multiple)
std::vector<EquipmentSlot> GetEquipmentSlotsFilled(int shapeId)
{
	auto it = g_equipmentSlotFillsMap.find(shapeId);
	if (it != g_equipmentSlotFillsMap.end())
	{
		return it->second;
	}
	return {}; // Empty vector if not equippable
}

// Deprecated: Returns only the first valid equipment slot for an item
void EnforceHandSlotRules(NPCData* npc)
{
	if (!npc)
		return;

	auto fillsBothHands = [](int objectId) -> bool
	{
		U7Object* obj = GetObjectFromID(objectId);
		if (!obj || !obj->m_shapeData)
			return false;
		const std::vector<EquipmentSlot> fills = GetEquipmentSlotsFilled(obj->m_shapeData->m_shape);
		return std::find(fills.begin(), fills.end(), EquipmentSlot::SLOT_LEFT_HAND) != fills.end() &&
			std::find(fills.begin(), fills.end(), EquipmentSlot::SLOT_RIGHT_HAND) != fills.end();
	};

	int leftId = npc->GetEquippedItem(EquipmentSlot::SLOT_LEFT_HAND);
	const int rightId = npc->GetEquippedItem(EquipmentSlot::SLOT_RIGHT_HAND);
	if (leftId != -1 && leftId == rightId)
	{
		// Held in both hands. Still right if it is two-handed; a one-handed
		// item (the hammer used to be two-handed) lets go of the left hand.
		if (fillsBothHands(rightId))
			return;
		npc->SetEquippedItem(EquipmentSlot::SLOT_LEFT_HAND, -1);
		leftId = -1;
	}
	else if (rightId != -1 && leftId == -1 && fillsBothHands(rightId))
	{
		// A two-handed item held in one hand (the Black Sword, the tools and
		// the sling used to be one-handed): take the free hand too.
		npc->SetEquippedItem(EquipmentSlot::SLOT_LEFT_HAND, rightId);
		return;
	}

	auto allowedIn = [](int objectId, EquipmentSlot slot) -> bool
	{
		U7Object* obj = GetObjectFromID(objectId);
		if (!obj || !obj->m_shapeData)
			return true; // unknown: leave it where it is
		const std::vector<EquipmentSlot> slots = GetEquipmentSlotsForShape(obj->m_shapeData->m_shape);
		if (slots.empty())
			return true;
		return std::find(slots.begin(), slots.end(), slot) != slots.end();
	};

	const bool leftWrong = leftId != -1 && !allowedIn(leftId, EquipmentSlot::SLOT_LEFT_HAND);
	const bool rightWrong = rightId != -1 && !allowedIn(rightId, EquipmentSlot::SLOT_RIGHT_HAND);
	if (!leftWrong && !rightWrong)
		return;

	const bool leftFitsRight = leftId != -1 && allowedIn(leftId, EquipmentSlot::SLOT_RIGHT_HAND);
	const bool rightFitsLeft = rightId != -1 && allowedIn(rightId, EquipmentSlot::SLOT_LEFT_HAND);

	if (leftWrong && rightWrong && leftFitsRight && rightFitsLeft)
	{
		npc->SetEquippedItem(EquipmentSlot::SLOT_LEFT_HAND, rightId);
		npc->SetEquippedItem(EquipmentSlot::SLOT_RIGHT_HAND, leftId);
	}
	else if (leftWrong && rightId == -1 && leftFitsRight)
	{
		npc->SetEquippedItem(EquipmentSlot::SLOT_LEFT_HAND, -1);
		npc->SetEquippedItem(EquipmentSlot::SLOT_RIGHT_HAND, leftId);
	}
	else if (rightWrong && leftId == -1 && rightFitsLeft)
	{
		npc->SetEquippedItem(EquipmentSlot::SLOT_RIGHT_HAND, -1);
		npc->SetEquippedItem(EquipmentSlot::SLOT_LEFT_HAND, rightId);
	}
}

// Use GetEquipmentSlotsForShape() for items that can go in multiple slots
EquipmentSlot GetEquipmentSlotForShape(int shapeId)
{
	auto slots = GetEquipmentSlotsForShape(shapeId);
	if (!slots.empty())
	{
		return slots[0];
	}
	return EquipmentSlot::SLOT_COUNT;
}

// Exult readied (5) / unreadied (6) only runs when the item's usecode
// declares those events. A double-click script (books, scrolls, food)
// must not run just because the item was equipped at load.
static bool ScriptHandlesEquipEvent(const std::string& scriptName)
{
	static std::unordered_map<std::string, bool> cache;
	auto found = cache.find(scriptName);
	if (found != cache.end())
		return found->second;

	bool handles = false;
	if (g_ScriptingSystem)
	{
		for (const auto& script : g_ScriptingSystem->m_scriptFiles)
		{
			if (script.first != scriptName)
				continue;

			std::ifstream in(script.second);
			std::string line;
			while (std::getline(in, line))
			{
				if (line.find("eventid == 5") != std::string::npos
					|| line.find("eventid == 6") != std::string::npos
					|| line.find("eventid==5") != std::string::npos
					|| line.find("eventid==6") != std::string::npos)
				{
					handles = true;
					break;
				}
			}
			break;
		}
	}

	cache.emplace(scriptName, handles);
	return handles;
}

// Exult readied (5) / unreadied (6). The item must still be in the NPC's
// inventory so scripts can walk get_container up to the wearer.
static void CallItemReadiedUsecode(int itemId, int eventId)
{
	if (!g_ScriptingSystem || itemId < 0)
		return;

	U7Object* item = GetObjectFromID(itemId);
	if (!item)
		return;

	std::string scriptName = GetObjectScriptName(item);
	if (scriptName.empty()
		&& item->m_ObjectType >= 0
		&& item->m_ObjectType < static_cast<int>(g_shapeTable.size())
		&& !g_shapeTable[item->m_ObjectType].empty())
	{
		const std::string& frame0 = g_shapeTable[item->m_ObjectType][0].m_luaScript;
		if (!frame0.empty() && frame0 != "default")
			scriptName = frame0;
	}
	if (scriptName.empty() || !ScriptHandlesEquipEvent(scriptName))
		return;

	g_ScriptingSystem->CallScript(
		scriptName,
		{ static_cast<lua_Integer>(eventId), static_cast<lua_Integer>(itemId) });
}

// NPCData equipment management implementations
void NPCData::SetEquippedItem(EquipmentSlot slot, int objectId)
{
	const int previous = GetEquippedItem(slot);
	bool alreadyWorn = false;
	if (objectId != -1)
	{
		for (int s = 0; s < static_cast<int>(EquipmentSlot::SLOT_COUNT); ++s)
		{
			if (GetEquippedItem(static_cast<EquipmentSlot>(s)) == objectId)
			{
				alreadyWorn = true;
				break;
			}
		}
	}

	m_equipment[slot] = objectId;

	// Add to NPC's inventory if not already there, or invalidate cache if it is
	U7Object* npcObject = nullptr;
	auto npcIt = g_objectList.find(m_objectID);
	if (npcIt != g_objectList.end())
		npcObject = npcIt->second.get();
	if (npcObject)
	{
		if (!npcObject->IsInInventoryById(objectId))
		{
			npcObject->AddObjectToInventory(objectId);
		}
		else
		{
			// Item already in inventory, just invalidate weight cache
			npcObject->InvalidateWeightCache();
		}

		// Fire once when the item first becomes worn (multi-slot gear fills several slots).
		// The item is in this NPC's inventory, so the script can walk get_container.
		if (objectId != -1 && objectId != previous && !alreadyWorn)
			CallItemReadiedUsecode(objectId, 5);
	}
}

void NPCData::UnequipItem(EquipmentSlot slot)
{
	int objectId = GetEquippedItem(slot);
	m_equipment[slot] = -1;

	// Remove from NPC's inventory. Readied usecode runs first, while get_container
	// still walks up to this NPC. RemoveObjectFromInventory clears every slot that
	// held the item, so a second UnequipItem on a fill slot does not fire again.
	if (objectId != -1)
	{
		U7Object* npcObject = nullptr;
		auto npcIt = g_objectList.find(m_objectID);
		if (npcIt != g_objectList.end())
			npcObject = npcIt->second.get();
		if (npcObject)
		{
			CallItemReadiedUsecode(objectId, 6);
			npcObject->RemoveObjectFromInventory(objectId);
		}
	}
}

bool FillWalkTextures(std::vector<std::vector<Texture*>>& outTextures, int shapenum)
{
	// Walk is one action in the full SHAPES.VGA action bake.
	NpcActionTextures actions;
	if (!FillNpcActionTextures(actions, shapenum))
		return false;
	CopyWalkTexturesFromActions(actions, outTextures);
	return true;
}

bool NPCData::BuildWalkTextures(int shapenum, bool avatarMale)
{
	return ApplyNPCWalkTextures(this, shapenum, avatarMale);
}

// Opaque content bounds for a cell (cells are often padded, e.g. ~100px in 128x128).
static bool FindOpaqueBounds(const Image& img, int& minX, int& minY, int& maxX, int& maxY)
{
	minX = img.width;
	minY = img.height;
	maxX = -1;
	maxY = -1;
	if (img.data == nullptr || img.width <= 0 || img.height <= 0)
	{
		return false;
	}

	for (int y = 0; y < img.height; y++)
	{
		for (int x = 0; x < img.width; x++)
		{
			if (GetImageColor(img, x, y).a > 0)
			{
				if (x < minX) minX = x;
				if (y < minY) minY = y;
				if (x > maxX) maxX = x;
				if (y > maxY) maxY = y;
			}
		}
	}
	return maxX >= minX;
}

static void TrimToOpaqueBounds(Image& img)
{
	int minX, minY, maxX, maxY;
	ImageFormat(&img, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
	if (!FindOpaqueBounds(img, minX, minY, maxX, maxY))
	{
		return;
	}

	Image cropped = ImageFromImage(img, Rectangle{
		float(minX), float(minY),
		float(maxX - minX + 1), float(maxY - minY + 1)
	});
	UnloadImage(img);
	img = cropped;
}

// Place trimmed content on a shared canvas (bottom-centered) so every frame
// has identical pixel dimensions and world scale stays stable across the walk cycle.
static Image MakeUniformCell(const Image& content, int canvasW, int canvasH)
{
	Image canvas = GenImageColor(canvasW, canvasH, BLANK);
	ImageFormat(&canvas, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
	if (content.data == nullptr || content.width <= 0 || content.height <= 0)
	{
		return canvas;
	}

	const int dstX = (canvasW - content.width) / 2;
	const int dstY = canvasH - content.height; // bottom-align so feet stay planted
	ImageDraw(&canvas, content,
		Rectangle{ 0, 0, float(content.width), float(content.height) },
		Rectangle{ float(dstX), float(dstY), float(content.width), float(content.height) },
		WHITE);
	return canvas;
}

// Split a sheet PNG into textures: outGrid[dir][column], every column.
static bool LoadSheetGrid(std::vector<std::vector<Texture*>>& outTextures, const std::string& path)
{
	if (!g_ResourceManager || !g_ResourceManager->DoesFileExist(path))
	{
		return false;
	}

	// Keep the loading plasma moving (as roof building does): decoding a large
	// character sheet is the longest single step here, and each sheet is cut
	// into 160 textures after it. PumpBusyFrame repaints at most once a frame.
	PumpBusyFrame();
	Image sheet = LoadImage(path.c_str());
	PumpBusyFrame();
	if (sheet.data == nullptr || sheet.width <= 0 || sheet.height <= 0)
	{
		Log("LoadSheetGrid: failed to load " + path);
		if (sheet.data != nullptr)
		{
			UnloadImage(sheet);
		}
		return false;
	}

	if ((sheet.height % 8) != 0)
	{
		Log("LoadSheetGrid: " + path + " height " + to_string(sheet.height) + " not divisible by 8");
		UnloadImage(sheet);
		return false;
	}

	const int cellH = sheet.height / 8;
	const int cellW = cellH; // v1: square cells
	if (cellW <= 0 || (sheet.width % cellW) != 0)
	{
		Log("LoadSheetGrid: " + path + " width " + to_string(sheet.width) +
			" not divisible by cell size " + to_string(cellW));
		UnloadImage(sheet);
		return false;
	}

	// Sheet rows top→bottom: S, SE, E, NE, N, NW, W, SW.
	// Runtime slots:           0=SW, 1=W, 2=NW, 3=N, 4=NE, 5=E, 6=SE, 7=S.
	static const int kSheetRowToDir[8] = { 7, 6, 5, 4, 3, 2, 1, 0 };

	const int frameCount = sheet.width / cellW;
	outTextures.resize(8);
	for (int d = 0; d < 8; d++)
	{
		outTextures[d].assign(frameCount, nullptr);
	}

	auto cellName = [&](int row, int srcFrame) {
		// ":uni" = trimmed then padded to shared max content size across the sheet.
		return "walksheet:" + path + ":r" + to_string(row) + ":" + to_string(srcFrame) + ":uni";
	};

	// Fast path: all uniform cells already cached.
	bool allCached = true;
	for (int row = 0; row < 8 && allCached; row++)
	{
		for (int f = 0; f < frameCount; f++)
		{
			if (!g_ResourceManager->DoesTextureExist(cellName(row, f)))
			{
				allCached = false;
				break;
			}
		}
	}
	if (allCached)
	{
		for (int row = 0; row < 8; row++)
		{
			const int dir = kSheetRowToDir[row];
			for (int f = 0; f < frameCount; f++)
			{
				outTextures[dir][f] = g_ResourceManager->GetTexture(cellName(row, f));
			}
		}
		UnloadImage(sheet);
		return true;
	}

	// Pass 1: trim each used cell and find the shared canvas size.
	std::vector<Image> trimmed;
	trimmed.resize(8 * frameCount);
	int maxW = 1;
	int maxH = 1;
	for (int row = 0; row < 8; row++)
	{
		PumpBusyFrame();
		for (int f = 0; f < frameCount; f++)
		{
			const int idx = row * frameCount + f;
			trimmed[idx] = ImageFromImage(sheet, Rectangle{
				float(f * cellW), float(row * cellH),
				float(cellW), float(cellH)
			});
			//TrimToOpaqueBounds(trimmed[idx]);
			if (trimmed[idx].width > maxW) maxW = trimmed[idx].width;
			if (trimmed[idx].height > maxH) maxH = trimmed[idx].height;
		}
	}

	// Pass 2: pad every cell to maxW×maxH (bottom-centered) so draw scale is stable.
	for (int row = 0; row < 8; row++)
	{
		const int dir = kSheetRowToDir[row];
		for (int f = 0; f < frameCount; f++)
		{
			const int idx = row * frameCount + f;
			const std::string name = cellName(row, f);
			PumpBusyFrame();
			if (!g_ResourceManager->DoesTextureExist(name))
			{
				Image uniform = MakeUniformCell(trimmed[idx], maxW, maxH);
				g_ResourceManager->AddTexture(uniform, name);
				UnloadImage(uniform);
			}
			UnloadImage(trimmed[idx]);
			trimmed[idx] = { 0 };
			outTextures[dir][f] = g_ResourceManager->GetTexture(name);
		}
	}

	UnloadImage(sheet);
	Log("LoadSheetGrid: loaded " + path + " (" + to_string(frameCount) + " columns, " +
		to_string(cellW) + "x" + to_string(cellH) + " cells)");
	return true;
}

namespace
{
	struct CharacterSheetStrip
	{
		NpcAnimAction action;
		int frames;
	};

	// Column strips of a character sheet: <sheet>.txt when there is one, else
	// the default layout (see LoadCharacterSheet in U7Object.h).
	std::vector<CharacterSheetStrip> CharacterSheetLayout(const std::string& pngPath)
	{
		std::vector<CharacterSheetStrip> strips = {
			{ NpcAnimAction::Walk, 4 },
			{ NpcAnimAction::Ready, 1 },
			{ NpcAnimAction::Attack1H, 4 },
			{ NpcAnimAction::Attack2H, 4 },
			{ NpcAnimAction::Shoot, 2 },
			{ NpcAnimAction::Cast, 1 },
			{ NpcAnimAction::Kneel, 1 },
			{ NpcAnimAction::Sit, 1 },
			{ NpcAnimAction::Up, 1 },
			{ NpcAnimAction::Out, 1 },
		};

		std::string layoutPath = pngPath;
		const size_t dot = layoutPath.rfind('.');
		if (dot != std::string::npos)
			layoutPath.erase(dot);
		layoutPath += ".txt";
		std::ifstream file(layoutPath);
		if (!file)
			return strips;

		std::vector<CharacterSheetStrip> custom;
		std::string line;
		while (std::getline(file, line))
		{
			const size_t hash = line.find('#');
			if (hash != std::string::npos)
				line.erase(hash);
			std::istringstream in(line);
			std::string name;
			int frames = 0;
			if (!(in >> name >> frames) || frames <= 0)
				continue;
			for (char& c : name)
				c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			bool known = false;
			for (int a = 0; a < static_cast<int>(NpcAnimAction::COUNT); ++a)
			{
				const NpcAnimAction action = static_cast<NpcAnimAction>(a);
				const std::string suffix = action == NpcAnimAction::Walk ? "walk" : NpcAnimActionSheetSuffix(action);
				if (name == suffix)
				{
					custom.push_back({ action, frames });
					known = true;
					break;
				}
			}
			if (!known)
				Log("CharacterSheetLayout: " + layoutPath + ": unknown animation \"" + name + "\"");
		}
		return custom.empty() ? strips : custom;
	}

	struct LoadedCharacterSheet
	{
		bool ok = false;
		std::vector<std::vector<Texture*>> walk;
		NpcActionTextures actions;
	};

	// One load per PNG, however many NPCs share it (23 shopkeepers); misses are
	// remembered too.
	const LoadedCharacterSheet& GetCharacterSheet(const std::string& path)
	{
		static std::unordered_map<std::string, LoadedCharacterSheet> s_sheets;
		auto it = s_sheets.find(path);
		if (it != s_sheets.end())
			return it->second;

		LoadedCharacterSheet sheet;
		std::vector<std::vector<Texture*>> grid;
		if (LoadSheetGrid(grid, path) && grid.size() == 8)
		{
			// <sheet>.hot: each cell's original frame and hotspot, for held weapons.
			std::string hotPath = path;
			const size_t dot = hotPath.rfind('.');
			if (dot != std::string::npos)
				hotPath.erase(dot);
			hotPath += ".hot";
			std::ifstream hotFile(hotPath);
			std::string line;
			while (hotFile && std::getline(hotFile, line))
			{
				if (line.empty() || line[0] == '#')
					continue;
				std::istringstream in(line);
				int col = 0, row = 0, mirrored = 0;
				SpriteFrameInfo info;
				if (!(in >> col >> row >> info.frame >> mirrored >> info.hotX >> info.hotY
					>> info.turnDegrees >> info.scale))
					continue;
				info.mirrored = mirrored != 0;
				if (row >= 0 && row < 8 && col >= 0 && col < static_cast<int>(grid[row].size()))
					RegisterSpriteFrameInfo(grid[row][col], info);
			}

			const int columns = static_cast<int>(grid[0].size());
			int column = 0;
			bool any = false;
			for (const CharacterSheetStrip& strip : CharacterSheetLayout(path))
			{
				if (column + strip.frames > columns)
				{
					if (column < columns)
						Log("LoadCharacterSheet: " + path + " ends partway through its " +
							NpcAnimActionName(strip.action) + " strip");
					break;
				}
				if (strip.action == NpcAnimAction::Walk)
					sheet.walk.assign(8, {});
				for (int d = 0; d < 8; ++d)
				{
					std::vector<Texture*> cells(grid[d].begin() + column, grid[d].begin() + column + strip.frames);
					if (strip.action == NpcAnimAction::Walk)
						sheet.walk[d] = std::move(cells);
					else
						sheet.actions.textures[static_cast<size_t>(strip.action)][d] = std::move(cells);
				}
				any = any || strip.action != NpcAnimAction::Walk;
				column += strip.frames;
			}
			sheet.actions.valid = any;
			sheet.ok = sheet.walk.size() == 8 && !sheet.walk[0].empty();
			if (!sheet.ok)
				Log("LoadCharacterSheet: " + path + " has no walk strip");
		}
		return s_sheets.emplace(path, std::move(sheet)).first->second;
	}
}

bool LoadCharacterSheet(const std::string& path, std::vector<std::vector<Texture*>>& walk,
                        NpcActionTextures& actions)
{
	const LoadedCharacterSheet& sheet = GetCharacterSheet(path);
	if (!sheet.ok)
		return false;
	walk = sheet.walk;
	actions = sheet.actions;
	return true;
}

bool LoadCharacterSheet(NPCData* npc, const std::string& path)
{
	if (npc == nullptr)
		return false;
	if (!LoadCharacterSheet(path, npc->m_walkTextures, npc->m_sheetActionTextures))
		return false;
	npc->m_walkTexturesUpright = true;
	return true;
}

const std::string* WalkSheetTypeStem(int shapenum)
{
	// Images/WalkSheets/Types/types.txt: "<shape> <stem>" per line, # comments.
	static std::unordered_map<int, std::string> s_types;
	static bool s_read = false;
	if (!s_read)
	{
		s_read = true;
		std::ifstream file("Images/WalkSheets/Types/types.txt");
		std::string line;
		while (std::getline(file, line))
		{
			const size_t hash = line.find('#');
			if (hash != std::string::npos)
				line.erase(hash);
			std::istringstream in(line);
			int shape = -1;
			std::string stem;
			if (in >> shape >> stem)
				s_types[shape] = stem;
		}
		if (!s_types.empty())
			Log("WalkSheetTypeStem: " + to_string(s_types.size()) + " character types in types.txt");
	}
	auto it = s_types.find(shapenum);
	return it != s_types.end() ? &it->second : nullptr;
}

std::string WalkSheetStemFromNpcName(const char* name, size_t maxLen)
{
	std::string out;
	if (name == nullptr || maxLen == 0)
	{
		return out;
	}

	for (size_t i = 0; i < maxLen && name[i] != '\0'; i++)
	{
		const unsigned char c = static_cast<unsigned char>(name[i]);
		if (std::isalnum(c))
		{
			out.push_back(static_cast<char>(std::tolower(c)));
		}
		else if (c == ' ' || c == '-' || c == '_')
		{
			if (!out.empty() && out.back() != '_')
			{
				out.push_back('_');
			}
		}
		// Drop other punctuation (apostrophes, periods, etc.)
	}

	while (!out.empty() && out.back() == '_')
	{
		out.pop_back();
	}
	return out;
}

bool ApplyNPCWalkTextures(NPCData* npc, int shapenum, bool avatarMale)
{
	if (npc == nullptr)
	{
		return false;
	}

	// Always bake full action set from SHAPES.VGA (attacks/sit/etc.).
	FillNpcActionTextures(npc->m_actionTextures, shapenum);

	// Avatar keeps gendered sheet names (avatar_male / avatar_female).
	const bool isAvatar = (npc->id == 0) || (WalkSheetStemFromNpcName(npc->name, 16) == "avatar");
	if (isAvatar)
	{
		return ApplyAvatarWalkTextures(npc, avatarMale);
	}

	// An NPC's own sheet (Images/WalkSheets/<name>.png) wins over its type's.
	const std::string stem = WalkSheetStemFromNpcName(npc->name, 16);
	if (!stem.empty() && LoadCharacterSheet(npc, "Images/WalkSheets/" + stem + ".png"))
		return true;

	// Its character type's sheet ("sage", "noble"), shared by every NPC of that shape.
	if (const std::string* typeStem = WalkSheetTypeStem(shapenum))
	{
		if (LoadCharacterSheet(npc, "Images/WalkSheets/Types/" + *typeStem + ".png"))
			return true;
	}

	npc->m_walkTexturesUpright = false;
	npc->m_sheetActionTextures = NpcActionTextures{};
	if (npc->m_actionTextures.valid)
	{
		CopyWalkTexturesFromActions(npc->m_actionTextures, npc->m_walkTextures);
		return true;
	}
	return FillWalkTextures(npc->m_walkTextures, shapenum);
}

bool ApplyAvatarWalkTextures(NPCData* npc, bool male)
{
	if (npc == nullptr)
	{
		return false;
	}

	const std::string path = male
		? "Images/WalkSheets/avatar_male.png"
		: "Images/WalkSheets/avatar_female.png";
	const int shapeFallback = male ? 721 : 989;

	FillNpcActionTextures(npc->m_actionTextures, shapeFallback);

	if (LoadCharacterSheet(npc, path))
		return true;

	npc->m_walkTexturesUpright = false;
	npc->m_sheetActionTextures = NpcActionTextures{};
	if (npc->m_actionTextures.valid)
	{
		CopyWalkTexturesFromActions(npc->m_actionTextures, npc->m_walkTextures);
		return true;
	}
	return FillWalkTextures(npc->m_walkTextures, shapeFallback);
}

//////////////////////////////////////////////////////////////////////////////
//  SPELL SYSTEM
//////////////////////////////////////////////////////////////////////////////

void LoadSpellData()
{
	static bool s_spellDataLoaded = false;

	if (s_spellDataLoaded)
	{
		Log("LoadSpellData: Spell data already loaded, skipping reload.");
		return;
	}

	Log("Loading spell data from spells.json...");

	// Clear existing data
	g_reagentData.clear();
	g_spellCircles.clear();
	g_spellMap.clear();

	// Open spells.json
	std::string spellDataPath = "Data/spells.json";
	std::ifstream file(spellDataPath);

	if (!file.is_open())
	{
		Log("ERROR: Could not open " + spellDataPath);
		AddConsoleString("ERROR: Could not open " + spellDataPath, RED);
		return;
	}

	try
	{
		nlohmann::json spellJson;
		file >> spellJson;

		// Load reagents
		if (spellJson.contains("reagents") && spellJson["reagents"].is_array())
		{
			for (const auto& reagentJson : spellJson["reagents"])
			{
				ReagentData reagent;
				reagent.name = reagentJson["name"].get<std::string>();
				reagent.frame = reagentJson["frame"].get<int>();
				g_reagentData.push_back(reagent);
			}
			Log("Loaded " + std::to_string(g_reagentData.size()) + " reagents");
		}

		// Load spell circles
		if (spellJson.contains("circles") && spellJson["circles"].is_array())
		{
			for (const auto& circleJson : spellJson["circles"])
			{
				SpellCircle circle;
				circle.circle = circleJson["circle"].get<int>();
				circle.name = circleJson["name"].get<std::string>();

				// Load spells in this circle
				if (circleJson.contains("spells") && circleJson["spells"].is_array())
				{
					for (const auto& spellJson : circleJson["spells"])
					{
						SpellData spell;
						spell.id = spellJson["id"].get<int>();
						spell.name = spellJson["name"].get<std::string>();
						spell.x = spellJson["x"].get<int>();
						spell.y = spellJson["y"].get<int>();
						spell.words = spellJson["words"].get<std::string>();
						spell.scriptId = spellJson["scriptId"].get<int>();
						spell.circle = circle.circle;
						spell.targeted = spellJson.value("targeted", true);
						spell.groundTarget = spellJson.value("groundTarget", false);

						// Load reagents
						if (spellJson.contains("reagents") && spellJson["reagents"].is_array())
						{
							for (const auto& reagentName : spellJson["reagents"])
							{
								spell.reagents.push_back(reagentName.get<std::string>());
							}
						}

						// Load description
						if (spellJson.contains("desc"))
						{
							spell.desc = spellJson["desc"].get<std::string>();
						}

						circle.spells.push_back(spell);
					}
				}

				g_spellCircles.push_back(circle);
			}
			Log("Loaded " + std::to_string(g_spellCircles.size()) + " spell circles");
		}

		// Build spell lookup map
		for (auto& circle : g_spellCircles)
		{
			for (auto& spell : circle.spells)
			{
				g_spellMap[spell.id] = &spell;
			}
		}
		Log("Built spell lookup map with " + std::to_string(g_spellMap.size()) + " spells");
		AddConsoleString("Loaded " + std::to_string(g_spellMap.size()) + " spells from spells.json", GREEN);

		s_spellDataLoaded = true;
	}
	catch (const std::exception& e)
	{
		Log("ERROR: Exception while loading spell data: " + std::string(e.what()));
		AddConsoleString("ERROR: Exception while loading spell data", RED);
	}

	file.close();
}

bool IsDistanceLessThan(float startX, float startZ, float endX, float endZ, float range);

SpellData* GetSpellData(int spellId)
{
	auto it = g_spellMap.find(spellId);
	if (it != g_spellMap.end())
	{
		return it->second;
	}
	return nullptr;
}

std::array<int, 1024> g_isObjectMoveable =
	{
	0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, // 0-15
	0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, // 16-31
	0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, // 32-47
	0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, // 48-63
	0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, // 64-79
	0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, // 80-95
	0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, // 96-111
	0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, // 112-127
	0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, // 128-143
	0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1, // 144-159
	0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, // 160-175
	0,0,1,0,0,0,0,0,0,0,0,0,0,0,0,0, // 176-191
	0,0,0,0,0,0,0,0,1,0,0,0,0,0,0,0, // 192-207
	0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, // 208-223
	0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, // 224-239
	0,0,0,0,0,0,0,0,0,1,0,0,0,0,0,0, // 240-255
	0,0,0,0,0,0,0,0,1,0,0,0,0,0,0,0, // 256-271
	0,0,0,0,0,0,1,0,0,0,0,0,0,1,0,0, // 272-287
	0,0,0,0,0,0,0,1,1,1,1,0,1,1,1,0, // 288-303
	0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, // 304-319
	0,0,0,0,0,0,0,0,0,1,1,0,0,0,0,0, // 320-335
	1,0,1,0,1,0,0,0,0,0,0,0,0,0,0,0, // 336-351
	0,1,0,0,0,0,0,0,0,0,0,0,0,0,0,0, // 352-367
	0,0,0,0,0,0,0,0,0,1,0,0,0,0,0,1, // 368-383
	0,0,0,0,1,0,0,0,0,0,0,0,0,0,0,0, // 384-399
	0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1, // 400-415
	0,1,0,0,0,0,0,0,0,0,0,0,0,0,0,0, // 416-431
	0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, // 432-447
	0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, //	448-463
	0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, // 464-479
	0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, // 480-495
	0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, // 496-511
	0,0,0,0,0,0,0,0,0,0,1,0,0,0,0,0, // 512-527
	0,0,0,0,0,0,0,0,0,0,0,1,0,1,1,1, // 528-543
	0,1,1,1,1,1,1,1,1,1,1,0,1,1,1,1, // 544-559
	1,1,1,1,1,0,0,1,1,1,1,1,1,1,1,1, // 560-575
	1,0,1,1,1,1,1,1,1,1,1,1,1,1,1,1, // 576-591
	1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,0, // 592-607
	1,1,0,0,0,0,1,1,1,1,0,0,0,1,1,1, // 608-623
	1,1,1,1,1,1,1,0,0,0,0,1,1,1,1,0, // 624-639
	1,1,1,0,1,1,1,1,1,1,1,0,0,0,1,0, // 640-655
	0,0,1,1,0,0,1,1,0,0,1,0,1,0,0,0, // 656-671
	0,0,0,1,0,1,0,0,0,1,1,0,0,0,1,0, // 672-687
	0,0,0,1,1,1,0,0,0,0,1,0,0,0,0,1, // 688-703
	1,0,0,1,0,0,1,0,0,0,0,0,0,1,0,0, // 704-719
	0,0,1,1,0,0,1,0,1,1,1,0,0,0,0,0, // 720-735
	0,0,1,0,0,0,1,0,0,0,1,1,0,1,0,0, // 736-751
	1,0,1,0,1,0,0,1,1,1,0,0,0,0,0,1, // 752-767
	0,1,1,1,1,0,0,0,0,0,0,0,0,0,1,0, // 768-783
	0,1,1,0,0,0,1,0,1,0,0,0,0,1,1,1, // 784-799
	1,1,1,1,1,0,0,0,0,0,1,0,0,0,0,1, // 800-815
	0,0,0,0,0,0,1,1,1,0,0,1,0,0,0,0, // 816-831
	0,0,0,1,1,0,1,1,0,0,1,1,0,0,0,0, // 832-847
	0,0,0,1,0,0,0,0,0,0,0,0,0,0,0,1, // 848-863
	1,0,0,0,0,0,0,0,0,0,0,0,0,1,0,0, // 864-879
	0,0,0,0,0,1,0,1,0,0,0,0,0,0,0,0, // 880-895
	0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, // 896-911
	0,0,1,1,1,0,0,0,0,1,0,0,0,0,0,0, // 912-927
	0,0,0,0,0,0,0,0,0,1,0,0,0,0,0,0, // 928-943
	1,0,0,0,0,0,0,0,0,0,0,1,0,0,0,0, // 944-959
	0,0,0,0,0,0,0,0,1,0,0,0,0,0,0,0, // 960-975
	0,0,0,0,0,1,0,0,0,0,0,0,0,0,0,1, // 976-991
	0,0,1,0,0,1,1,0,0,0,0,0,1,0,0,0, // 992-1007
	0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0  // 1008-1023
};


bool g_firstPersonEnabled = false;
float g_firstPersonHeight = DEFAULT_FIRSTPERSON_HEIGHT;   // eye height above avatar center (tweak)
float g_firstPersonFOV = 75.0f;
float g_firstPersonDrawRange = 128.0f; // tiles; FP object/terrain view radius
float g_firstPersonFadeStartFraction = 0.75f; // solid until 75% of range, then alpha → 0
float g_firstPersonYaw = 0.0f;
float g_firstPersonPitch = DEFAULT_FIRSTPERSON_PITCH;
float g_firstPersonMoveSpeed = 5.0f; // units per second
float g_firstPersonMouseSensitivity = 0.0018f; // radians per pixel (~60% of old 0.003)
bool g_firstPersonMouseLookActive = false;
bool g_firstPersonMouseLookMode = true; // true = cursor-locked mouse look, false = free-mouse look
bool g_firstPersonPreserveCenter = false;
Vector3 g_firstPersonFocus = { 0.0f, 0.0f, 0.0f };

float GetFirstPersonViewFade(Vector3 worldPos)
{
	if (!g_firstPersonEnabled)
		return 1.0f;

	const float range = std::max(16.0f, g_firstPersonDrawRange);
	const float startFrac = std::clamp(g_firstPersonFadeStartFraction, 0.0f, 0.99f);
	const float fadeStart = range * startFrac;
	const float dx = worldPos.x - g_camera.position.x;
	const float dz = worldPos.z - g_camera.position.z;
	const float dist = sqrtf(dx * dx + dz * dz);
	if (dist <= fadeStart)
		return 1.0f;
	if (dist >= range)
		return 0.0f;
	return 1.0f - (dist - fadeStart) / (range - fadeStart);
}

void ApplyFirstPersonViewFade(Color& color, Vector3 worldPos)
{
	const float fade = GetFirstPersonViewFade(worldPos);
	if (fade >= 0.999f)
		return;

	// Lerp RGB toward ambient so cutout billboards/meshes still soft-hide when
	// alpha blending is unreliable; also scale alpha for true translucency.
	Color fog = Color{ 255, 255, 255, 255 };
	if (g_Terrain)
		fog = g_Terrain->GetAmbientLightingColor();
	else if (!g_isDay)
		fog = g_dayNightColor;

	auto lerpChan = [fade](unsigned char from, unsigned char to) -> unsigned char {
		return static_cast<unsigned char>(std::clamp(
			static_cast<int>(std::lround(static_cast<float>(to) +
				(static_cast<float>(from) - static_cast<float>(to)) * fade)),
			0, 255));
	};
	color.r = lerpChan(color.r, fog.r);
	color.g = lerpChan(color.g, fog.g);
	color.b = lerpChan(color.b, fog.b);
	color.a = static_cast<unsigned char>(std::clamp(
		static_cast<int>(std::lround(static_cast<float>(color.a) * fade)), 0, 255));
}

void SetFirstPersonMouseLook(bool enabled)
{
	if (enabled == g_firstPersonMouseLookActive)
		return;

	if (enabled)
	{
		DisableCursor();
		SetMousePosition(GetScreenWidth() / 2, GetScreenHeight() / 2);
		// Consume residual delta so the first frame after lock does not jerk.
		GetMouseDelta();
		g_firstPersonMouseLookActive = true;
	}
	else
	{
		EnableCursor();
		// Engine draws a custom cursor; keep the OS cursor hidden.
		HideCursor();
		g_firstPersonMouseLookActive = false;
	}
}

Vector2 GetWorldPickScreenPosition()
{
	if (g_firstPersonMouseLookActive)
		return { GetScreenWidth() * 0.5f, GetScreenHeight() * 0.5f };

	return GetMousePosition();
}

// -----------------------------------------------------------------------------
// Serialize m_flags to a JSON object
// -----------------------------------------------------------------------------
nlohmann::json SaveGameFlagsToJson(const std::unordered_map<int, bool>& flags)
{
	nlohmann::json j = nlohmann::json::object();

	for (const auto& [key, value] : flags)
	{
		j[std::to_string(key)] = value;
	}

	return j;
}

// -----------------------------------------------------------------------------
// Load m_flags from a JSON object
// -----------------------------------------------------------------------------
void LoadGameFlagsFromJson(std::unordered_map<int, bool>& flags, const nlohmann::json& j)
{
	// Clear existing flags to avoid leftovers
	flags.clear();

	if (!j.is_object())
	{
		// Optional: log error or throw
		return;
	}

	for (auto& [keyStr, val] : j.items())
	{
		try
		{
			int key = std::stoi(keyStr);
			bool value = val.get<bool>();
			flags[key] = value;
		}
		catch (const std::exception&)
		{
			// Skip invalid entries (malformed key or non-bool value)
			// Optional: log warning
		}
	}
}

void DrawPerfCounter(Font* font, int loc)
{
	int vpos = 0;
	int hpos = 0;
	int width = g_Engine->m_RenderWidth * .20f;
	int height = g_Engine->m_RenderHeight * .20f;
	switch (loc)
	{
		case 0: // Bottom-left
			hpos = 0;
			vpos = g_Engine->m_RenderHeight - height;
			break;
		case 1: // Top-left
			hpos = 0;
			vpos = 0;
			break;
		case 2: // Bottom-right
			hpos = g_Engine->m_RenderWidth - width;
			vpos = g_Engine->m_RenderHeight - height;
			break;
		case 3: // Top-right
			hpos = g_Engine->m_RenderWidth - width;
			vpos = 0;
			break;
	}
	DrawRectangle(hpos, vpos, width, height, BLACK);
	DrawRectangleLines(hpos, vpos, width, height, BLUE);

	string perf_temp = to_string(int(1.0f / g_Engine->LastFrameInSeconds())) + " fps (" + to_string(int(g_Engine->LastFrameInSeconds() * 1000.0f)) + " mspf)";
	DrawTextEx(*font, perf_temp.c_str(), {hpos + (width * .05f), vpos + height - (font->baseSize * 1.01f)}, font->baseSize, 1, WHITE);
	// if (font)
	// {
	// 	DrawTextEx(*font, perf_temp.c_str(), {hpos + (width * .05f), vpos + height - (font->baseSize * 1.01f)}, font->baseSize, 1, WHITE);
	// }
	DrawTextEx(*font, "Draw", {hpos + (width * .05f), g_Engine->m_RenderHeight * .95f}, font->baseSize, 1, GREEN);
	DrawTextEx(*font, "Update", {hpos + (width * .3f), g_Engine->m_RenderHeight * .95f}, font->baseSize, 1,  YELLOW);
	DrawTextEx(*font, "Network", {hpos + (width * .65f), g_Engine->m_RenderHeight * .95f}, font->baseSize, 1, BLUE);
	int perf_i;
	for (perf_i = 0; perf_i < 50 - 1; perf_i++)
	{
		int h = std::max(1, int(g_Engine->m_UpdateFrames[perf_i]));
		int h2 = std::max(1, int(g_Engine->m_DrawFrames[perf_i]));
		DrawRectangle(hpos + 4 + (perf_i * 2), int(g_Engine->m_RenderHeight * .94f) - h, 2, h, YELLOW);
		DrawRectangle(hpos + 4 + (perf_i * 2), int(g_Engine->m_RenderHeight * .94f) - (h + h2), 2, h2, GREEN);
	}
}

// Instanced fixes to the original's world data, applied on load: objects it
// holds by mistake (removed) and objects it places wrongly (moved). Each entry
// matches one object by shape, frame range and tile; a frame range is given
// because some objects (levers) change frame when used. A moved object no
// longer matches, so running this again does nothing.
namespace
{
	enum class FixAction
	{
		Remove,
		Move,
	};

	struct InstanceFix
	{
		int shape;
		int frameMin;
		int frameMax;
		int x;
		int z;
		int lift;
		FixAction action;
		int toX;        // Move only: new tile and lift
		int toZ;
		int toLift;
	};

	const InstanceFix kInstanceFixes[] =
	{
		// Trinsic, the lever for Dell's secret door: INITGAME u7ireg63 has two
		// identical levers on this tile, one facing east-west (frames 2-3) and
		// one north-south (frames 0-1). It sits between two tables, so the
		// east-west one is the real lever; the north-south one goes.
		{ 787, 0, 1, 946, 2186, 0, FixAction::Remove, 0, 0, 0 },

		// Trinsic, Christopher's smithy: a crate (2x1) at lift 1 with nothing
		// under it, floating (only visible in 3D). INITGAME u7ireg6f. Set it
		// down on the floor where it is.
		{ 804, 0, 0, 970, 2306, 1, FixAction::Move, 970, 2306, 0 },
	};
}

////////////////////////////////////////////////////////////////////////////////
//  Object Editor table (Data/object_edits.csv)
////////////////////////////////////////////////////////////////////////////////

std::vector<ObjectEdit> g_objectEdits;

namespace
{
	const char* kObjectEditsPath = "Data/object_edits.csv";
	const char* kObjectEditsHeader =
		"shape,frame,originX,originZ,originLift,tileX,tileZ,lift,"
		"offsetX,offsetY,offsetZ,scaleX,scaleY,scaleZ,yaw";

	long long ObjectEditKey(int shape, int frame, int x, int z, int lift)
	{
		// shape < 1024, frame < 32, x/z < 3072, lift < 64 (offset for safety)
		return ((((long long)shape * 32 + frame) * 4096 + x) * 4096 + z) * 128 + (lift + 32);
	}

	int CurrentLift(const U7Object* obj)
	{
		return (int)lroundf(obj->m_Pos.y);
	}
}

bool IsObjectEditable(const U7Object* obj, std::string& reason)
{
	if (!obj || !obj->m_shapeData)
	{
		reason = "nothing there";
		return false;
	}
	if (obj->m_isContained)
	{
		reason = "it is inside a container";
		return false;
	}
	switch (obj->m_UnitType)
	{
	case U7Object::UnitTypes::UNIT_TYPE_STATIC:
		break;
	case U7Object::UnitTypes::UNIT_TYPE_OBJECT:
	{
		// Placed items that can't be picked up count as scenery.
		const ObjectData* data = obj->m_objectData;
		if (!data)
		{
			reason = "no object data";
			return false;
		}
		if (IsTfaContainerShape(data) || !obj->m_inventory.empty())
		{
			reason = "it is a container";
			return false;
		}
		if (data->m_isDoor)
		{
			reason = "it is a door";
			return false;
		}
		if (data->m_weight > 0.0f)
		{
			reason = "it can be moved";
			return false;
		}
		break;
	}
	case U7Object::UnitTypes::UNIT_TYPE_EGG:
		reason = "it is an egg";
		return false;
	case U7Object::UnitTypes::UNIT_TYPE_NPC:
		reason = "it is an NPC";
		return false;
	case U7Object::UnitTypes::UNIT_TYPE_MONSTER:
		reason = "it is a monster";
		return false;
	default:
		reason = "unknown object type";
		return false;
	}
	return true;
}

bool LoadObjectEdits()
{
	g_objectEdits.clear();
	std::ifstream file(kObjectEditsPath);
	if (!file.is_open())
		return false;

	std::string line;
	int lineNum = 0;
	while (std::getline(file, line))
	{
		++lineNum;
		if (!line.empty() && line.back() == '\r')
			line.pop_back();
		if (line.empty() || line[0] == '#' || line.rfind("shape,", 0) == 0)
			continue;

		std::vector<std::string> cols;
		std::stringstream ss(line);
		std::string col;
		while (std::getline(ss, col, ','))
			cols.push_back(col);
		if (cols.size() < 15)
		{
			Log("object_edits.csv: line " + std::to_string(lineNum) + " has too few columns");
			continue;
		}
		try
		{
			ObjectEdit e;
			e.shape = std::stoi(cols[0]);
			e.frame = std::stoi(cols[1]);
			e.originX = std::stoi(cols[2]);
			e.originZ = std::stoi(cols[3]);
			e.originLift = std::stoi(cols[4]);
			e.tileX = std::stoi(cols[5]);
			e.tileZ = std::stoi(cols[6]);
			e.lift = std::stoi(cols[7]);
			e.offset = { std::stof(cols[8]), std::stof(cols[9]), std::stof(cols[10]) };
			e.scale = { std::stof(cols[11]), std::stof(cols[12]), std::stof(cols[13]) };
			e.yaw = std::stof(cols[14]);
			g_objectEdits.push_back(e);
		}
		catch (const std::exception&)
		{
			Log("object_edits.csv: can't read line " + std::to_string(lineNum));
		}
	}
	return true;
}

bool SaveObjectEdits()
{
	std::ofstream file(kObjectEditsPath, std::ios::trunc);
	if (!file.is_open())
		return false;

	file << kObjectEditsHeader << "\n";
	file << std::fixed << std::setprecision(3);
	for (const ObjectEdit& e : g_objectEdits)
	{
		file << e.shape << "," << e.frame << ","
			<< e.originX << "," << e.originZ << "," << e.originLift << ","
			<< e.tileX << "," << e.tileZ << "," << e.lift << ","
			<< e.offset.x << "," << e.offset.y << "," << e.offset.z << ","
			<< e.scale.x << "," << e.scale.y << "," << e.scale.z << ","
			<< e.yaw << "\n";
	}
	return true;
}

void ApplyObjectEditToObject(U7Object* obj, const ObjectEdit& edit)
{
	if (!obj)
		return;
	obj->m_hasInstanceEdit = true;
	obj->m_editOriginX = edit.originX;
	obj->m_editOriginZ = edit.originZ;
	obj->m_editOriginLift = edit.originLift;
	obj->m_instanceOffset = edit.offset;
	obj->m_instanceScale = edit.scale;
	obj->m_instanceYaw = edit.yaw;

	// SetPos moves it between chunks, updates walkability and rebuilds the
	// pick box (which follows the offset).
	const Vector3 to{ (float)edit.tileX, (float)edit.lift, (float)edit.tileZ };
	const bool moved = (int)floorf(obj->m_Pos.x) != edit.tileX || (int)floorf(obj->m_Pos.z) != edit.tileZ
		|| CurrentLift(obj) != edit.lift;
	if (moved)
	{
		const Vector3 from = obj->m_Pos;
		obj->SetPos(to);
		obj->SetDest(to);
		NotifyPathfindingGridUpdate((int)from.x, (int)from.z);
	}
	else
	{
		obj->SetPos(obj->m_Pos);
	}
}

ObjectEdit* FindObjectEditFor(const U7Object* obj)
{
	if (!obj)
		return nullptr;
	const int ox = obj->m_hasInstanceEdit ? obj->m_editOriginX : (int)floorf(obj->m_Pos.x);
	const int oz = obj->m_hasInstanceEdit ? obj->m_editOriginZ : (int)floorf(obj->m_Pos.z);
	const int ol = obj->m_hasInstanceEdit ? obj->m_editOriginLift : CurrentLift(obj);
	for (ObjectEdit& e : g_objectEdits)
	{
		if (e.shape == obj->m_ObjectType && e.frame == obj->m_Frame &&
			e.originX == ox && e.originZ == oz && e.originLift == ol)
			return &e;
	}
	return nullptr;
}

void RevertObjectEdit(U7Object* obj)
{
	if (!obj || !obj->m_hasInstanceEdit)
		return;
	ObjectEdit original;
	original.shape = obj->m_ObjectType;
	original.frame = obj->m_Frame;
	original.originX = original.tileX = obj->m_editOriginX;
	original.originZ = original.tileZ = obj->m_editOriginZ;
	original.originLift = original.lift = obj->m_editOriginLift;
	ApplyObjectEditToObject(obj, original);

	g_objectEdits.erase(std::remove_if(g_objectEdits.begin(), g_objectEdits.end(),
		[&](const ObjectEdit& e)
		{
			return e.shape == original.shape && e.frame == original.frame &&
				e.originX == original.originX && e.originZ == original.originZ &&
				e.originLift == original.originLift;
		}), g_objectEdits.end());

	obj->m_hasInstanceEdit = false;
	obj->SetPos(obj->m_Pos);
}

void ApplyObjectEdits()
{
	LoadObjectEdits();
	if (g_objectEdits.empty())
		return;

	// An object is found at its original spot (new game) or, for edits that
	// moved it, at its new spot (a save that kept the move).
	std::unordered_map<long long, size_t> byOrigin;
	std::unordered_map<long long, size_t> byTarget;
	for (size_t i = 0; i < g_objectEdits.size(); ++i)
	{
		const ObjectEdit& e = g_objectEdits[i];
		byOrigin[ObjectEditKey(e.shape, e.frame, e.originX, e.originZ, e.originLift)] = i;
		byTarget[ObjectEditKey(e.shape, e.frame, e.tileX, e.tileZ, e.lift)] = i;
	}

	// Gather first: SetPos changes chunk lists, not g_objectList, but keep the
	// matching pass free of side effects anyway.
	std::vector<std::pair<U7Object*, size_t>> matches;
	for (auto& [id, up] : g_objectList)
	{
		U7Object* obj = up.get();
		if (!obj || obj->GetIsDead() || obj->m_isContained)
			continue;
		if (obj->m_UnitType != U7Object::UnitTypes::UNIT_TYPE_STATIC &&
			obj->m_UnitType != U7Object::UnitTypes::UNIT_TYPE_OBJECT)
			continue;
		const long long key = ObjectEditKey(obj->m_ObjectType, obj->m_Frame,
			(int)floorf(obj->m_Pos.x), (int)floorf(obj->m_Pos.z), CurrentLift(obj));
		auto it = byOrigin.find(key);
		if (it != byOrigin.end())
		{
			matches.push_back({ obj, it->second });
			continue;
		}
		auto moved = byTarget.find(key);
		if (moved != byTarget.end())
			matches.push_back({ obj, moved->second });
	}

	for (const auto& [obj, index] : matches)
		ApplyObjectEditToObject(obj, g_objectEdits[index]);

	Log("ApplyObjectEdits: " + std::to_string(matches.size()) + " of " +
		std::to_string(g_objectEdits.size()) + " object edits applied");
}

void ApplyOriginalDataFixes()
{
	ApplyObjectEdits();

	for (const InstanceFix& f : kInstanceFixes)
	{
		for (auto& [id, up] : g_objectList)
		{
			U7Object* obj = up.get();
			if (!obj || obj->GetIsDead() || obj->m_isContained)
				continue;
			if (obj->m_ObjectType != f.shape)
				continue;
			if (obj->m_Frame < f.frameMin || obj->m_Frame > f.frameMax)
				continue;
			if ((int)floorf(obj->m_Pos.x) != f.x || (int)floorf(obj->m_Pos.z) != f.z ||
				(int)lroundf(obj->m_Pos.y) != f.lift)
				continue;

			if (f.action == FixAction::Remove)
			{
				// Same as remove_item: dead and hidden, deleted by the main loop.
				if (obj->m_objectData && obj->m_objectData->m_isNotWalkable)
					NotifyPathfindingGridUpdate((int)obj->m_Pos.x, (int)obj->m_Pos.z);
				obj->SetIsDead(true);
				obj->m_Visible = false;
				Log("ApplyOriginalDataFixes: removed shape " + std::to_string(f.shape) +
					" frame " + std::to_string(obj->m_Frame) + " at (" + std::to_string(f.x) + "," +
					std::to_string(f.z) + ")");
			}
			else
			{
				// SetPos moves it between chunks and updates pathfinding.
				const Vector3 to{ (float)f.toX, (float)f.toLift, (float)f.toZ };
				obj->SetPos(to);
				obj->SetDest(to);
				Log("ApplyOriginalDataFixes: moved shape " + std::to_string(f.shape) +
					" from (" + std::to_string(f.x) + "," + std::to_string(f.z) + ") lift " +
					std::to_string(f.lift) + " to (" + std::to_string(f.toX) + "," +
					std::to_string(f.toZ) + ") lift " + std::to_string(f.toLift));
			}
		}
	}
}
