#ifndef _TERRAIN_H_
#define _TERRAIN_H_

#include "Geist/Globals.h"
#include "Geist/Primitives.h"
#include <string>
#include <array>
#include <cstdint>

// Visible ground patch size in world tiles (centered on camera).
// Third-person is at least 100 and grows with the view when zoomed out;
// first-person uses 256 (±128) to match g_firstPersonDrawRange. Arrays/RT
// are sized to the max.
constexpr int kTerrainPatchThirdPerson = 100;
constexpr int kTerrainPatchFirstPerson = 256;
constexpr int kTerrainPatchMax = kTerrainPatchFirstPerson;

// Active patch edge length (even). Defaults to third-person.
extern int g_terrainPatchSize;

// Center tile of the active ground/lighting patch (eye XZ in FP, look-at in TP).
void GetTerrainPatchCenterTiles(int& outX, int& outZ);

// Map world tile → lighting cell; false if outside the active patch.
bool WorldToTerrainCell(int worldX, int worldZ, int& outCellX, int& outCellY);

// Legacy aliases: array capacity / max patch (prefer g_terrainPatchSize for loops).
constexpr int TILEWIDTH = kTerrainPatchMax;
constexpr int TILEHEIGHT = kTerrainPatchMax;

class Terrain : public Object
{
public:
	int m_width = 3072;
	int m_height = 3072;

	// Per-cell lighting for the current camera-centered patch (object draw samples this).
	Color m_cellLighting[kTerrainPatchMax][kTerrainPatchMax];

	// m_cellLighting as a patch x patch texture (point sampled), so ground flats
	// can light each pixel by the tile under it, the way the ground RT does.
	Texture2D m_lightTexture{};

	Model m_cellModel{};
	Mesh m_cellMesh{};

	Texture m_terrainTiles{};
	RenderTexture m_currentTerrain{};

	// Full terrain atlas kept on CPU so palette-cycling water pixels can be recolored.
	Image m_terrainColorImage = { 0 };
	Image m_terrainIndexImage = { 0 };
	bool m_terrainHasPaletteAnim = false;
	int m_lastTerrainPaletteStep = -1;

	Terrain();
	virtual ~Terrain();

	virtual void Init() override;
	virtual void Init(const std::string& data) override {}
	virtual void Shutdown();
	virtual void Update() override;
	virtual void Draw() override;

	// Force next Update() to rebuild lighting + ground RT (e.g. after atlas load).
	void MarkDirty();

	void CalculateLighting();
	// Day / night / dungeon ambient only (no local torch discs). Used for roof flats.
	Color GetAmbientLightingColor() const;
	// Cell lighting at a world tile (ambient if outside the current patch).
	Color GetLightingAtWorld(int worldX, int worldZ) const;
	// Object draw tint: roofs → ambient; walls (non-cuboid) → camera-side lighting.
	Color GetLightingForObject(const class U7Object* obj, Vector3 viewPos) const;
	// Flats lit per tile from m_lightTexture: everything but roofs, which stay ambient.
	bool UsesCellLightingForFlat(const class U7Object* obj) const;
	// Light-map uniforms (origin, size, ambient) for a flatLit shader.
	void SetFlatLightUniforms(Shader shader) const;
	// Cuboid walls: one tint per face (TOP,FRONT,RIGHT,BOTTOM,BACK,LEFT).
	// Vertical faces light only when a light sits on that face's side.
	void FillCuboidFaceLighting(const class U7Object* obj, Color outFaces[6]) const;
	void UpdateTerrainTexture(Image img);
	void SetTerrainIndexImage(Image indexImage);

	// Recolor water/fire pixels in the terrain atlas from the runtime palette LUT.
	// Marks the ground RT dirty when the atlas actually changes.
	void ApplyPaletteToTerrainAtlas();

	void UpdateTerrainTiles();

	void SetupChunkData();

	// Perf counters (reset by MainState telemetry each second).
	int m_rebuildsThisSecond = 0;
	int m_skipsThisSecond = 0;
	double m_rebuildMsThisSecond = 0.0;
	const char* m_lastDirtyReason = "none";

private:
	// Recreate RT + plane mesh when active patch size changes (FP ↔ TP).
	void EnsurePatchResources(int patchSize);

	// Dirty-flag state: rebuild only when inputs that affect the ground RT change.
	bool m_forceDirty = true;
	int m_cachedCenterTileX = 0x7fffffff;
	int m_cachedCenterTileZ = 0x7fffffff;
	Color m_cachedDayNightColor = { 0, 0, 0, 0 };
	bool m_cachedIsDay = true;
	bool m_cachedDungeonView = false;
	int m_cachedPaletteStep = -1;
	uint64_t m_cachedLightHash = 0;
	int m_allocatedPatchSize = 0;

	// Copy m_cellLighting into m_lightTexture after CalculateLighting.
	void UploadLightTexture();

	// Hash of nearby light sources (tile-rounded positions) for night/dungeon dirty detection.
	uint64_t ComputeLightHash() const;
	static bool ColorsEqual(Color a, Color b);
};

#endif
