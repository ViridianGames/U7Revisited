///////////////////////////////////////////////////////////////////////////
//
// Name:     RoofMeshes.cpp
// Purpose:  Real 3D roofs built from the flat roof tiles. See RoofMeshes.h.
//
///////////////////////////////////////////////////////////////////////////

#include "RoofMeshes.h"
#include "U7Globals.h"
#include "U7Object.h"
#include "ShapeData.h"
#include "PathfindingSystem.h"
#include "Terrain.h"
#include "Geist/Globals.h"
#include "Geist/Engine.h"
#include "Geist/Logging.h"
#include "raylib.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <string>
#include <tuple>
#include <unordered_map>

namespace
{
	// Lifts per tile. Every painted roof uses this pitch (fitted over all 200+
	// roofs in the game: 0.64 to 0.68 on the clean ones).
	constexpr float kSlope = 2.0f / 3.0f;
	// Same lift the flats use to clear the wall tops under them.
	constexpr float kEaveLift = 0.12f;
	// Distance field lattice: quarter tiles. Mesh vertices use every other
	// point (half tiles); the points between are half-cell centres.
	constexpr int kSub = 4;
	// Art pixels per tile and per lift in the original view.
	constexpr int kPxPerTile = 8;
	constexpr int kPxPerLift = 4;
	constexpr int kArtPad = 8;
	// Roof tile objects are 4x4 tiles, so their art repeats every 32 pixels.
	constexpr int kTilePeriodPx = 4 * kPxPerTile;
	// Eaves reach this far (tiles) past the roof tiles, continuing the slope down.
	constexpr float kOverhang = 0.5f;
	// No roof rises more than this many lifts above its eaves; bigger roofs
	// get a shallower pitch (the art would put the biggest at 21 lifts).
	constexpr float kMaxRise = 5.0f;
	// A split line must improve the art match by at least this much.
	constexpr double kSplitGain = 0.97;
	constexpr int kMaxSplits = 24;
	// Straight wall runs at least this long can mark where two roofs meet.
	constexpr int kMinWallRun = 3;

	struct RoofTile
	{
		int objectId = -1;
		U7Object* object = nullptr;
		int x = 0;     // SE tile of the 4x4 footprint
		int z = 0;
		int lift = 0;
		int shape = 0;
		int frame = 0;
	};

	struct RoofPart
	{
		Model model{};
		bool hasModel = false;
		int textureIndex = -1;
		int drawStamp = -1;
		U7Object* lightTile = nullptr;
	};

	std::vector<RoofPart> s_parts;
	std::vector<Texture2D> s_textures;
	std::unordered_map<int, int> s_partByObject;
	bool s_built = false;
	bool s_enabled = true;
	int s_drawStamp = 0;

	struct UnionFind
	{
		std::vector<int> parent;
		explicit UnionFind(int n) : parent(n)
		{
			for (int i = 0; i < n; ++i)
				parent[i] = i;
		}
		int Find(int a)
		{
			while (parent[a] != a)
			{
				parent[a] = parent[parent[a]];
				a = parent[a];
			}
			return a;
		}
		void Join(int a, int b)
		{
			a = Find(a);
			b = Find(b);
			if (a != b)
				parent[b] = a;
		}
	};

	int64_t TileKey(int lift, int x, int z)
	{
		return (static_cast<int64_t>(lift) << 40) ^ (static_cast<int64_t>(x + 4096) << 20) ^ static_cast<int64_t>(z + 4096);
	}

	bool IsMeshableRoofTile(U7Object* object)
	{
		if (!object || object->m_isContained || object->GetIsDead())
			return false;
		const int shape = object->m_ObjectType;
		if (shape < 0 || shape >= 1024 || !PathfindingSystem::IsRoofShape(shape))
			return false;
		const ObjectData& data = g_objectDataTable[shape];
		if (std::lround(data.m_width) != 4 || std::lround(data.m_depth) != 4)
			return false;
		if (object->m_Frame < 0 || object->m_Frame >= 32)
			return false;
		ShapeData& shapeData = g_shapeTable[shape][object->m_Frame];
		if (shapeData.GetDrawType() != ShapeDrawType::OBJECT_DRAW_FLAT)
			return false;
		if (!shapeData.m_texture || shapeData.m_texture->m_Image.data == nullptr || !shapeData.m_hasHotspot)
			return false;
		return true;
	}

	// A line on tile edges where two roofs meet: the roof comes down to its
	// eaves along it. alongX: the line z = at, from x = from to x = to + 1.
	// Otherwise the line x = at, from z = from to z = to + 1.
	struct RoofSplit
	{
		bool alongX = true;
		int at = 0;
		int from = 0;
		int to = 0;
		bool operator==(const RoofSplit& o) const
		{
			return alongX == o.alongX && at == o.at && from == o.from && to == o.to;
		}
	};

	// A hip roof over a strip down the middle of a roof, joined to the rest
	// (rows of shops whose roofs are joined by a ridge across them).
	// alongZ: the strip runs north-south and covers x = lo..hi.
	// Otherwise it runs east-west and covers z = lo..hi.
	struct RoofRidge
	{
		bool active = false;
		bool alongZ = true;
		int lo = 0;
		int hi = 0;
	};

	// One roof: the tiles of one connected group at one lift.
	class RoofBuilder
	{
	public:
		RoofBuilder(const std::vector<RoofTile>& tiles)
			: m_tiles(tiles)
		{
			m_lift = tiles.front().lift;
			m_x0 = m_z0 = std::numeric_limits<int>::max();
			m_x1 = m_z1 = std::numeric_limits<int>::min();
			for (const RoofTile& t : tiles)
			{
				m_x0 = std::min(m_x0, t.x - 3);
				m_z0 = std::min(m_z0, t.z - 3);
				m_x1 = std::max(m_x1, t.x);
				m_z1 = std::max(m_z1, t.z);
			}
			m_w = m_x1 - m_x0 + 1;
			m_d = m_z1 - m_z0 + 1;
			m_owner.assign(m_w * m_d, -1);
			for (int i = 0; i < static_cast<int>(tiles.size()); ++i)
			{
				for (int x = tiles[i].x - 3; x <= tiles[i].x; ++x)
					for (int z = tiles[i].z - 3; z <= tiles[i].z; ++z)
						m_owner[(z - m_z0) * m_w + (x - m_x0)] = i;
			}
			// One tile of outside around the roof on every side.
			m_lnX = kSub * (m_w + 2) + 1;
			m_lnZ = kSub * (m_d + 2) + 1;
			BuildOutsideMask();
			BuildDistanceField();
		}

		int Owner(int tx, int tz) const
		{
			if (tx < m_x0 || tx > m_x1 || tz < m_z0 || tz > m_z1)
				return -1;
			return m_owner[(tz - m_z0) * m_w + (tx - m_x0)];
		}

		// Lattice point (i, j) is at world (m_x0 - 1 + i / kSub, m_z0 - 1 + j / kSub).
		float LatticeX(int i) const { return static_cast<float>(m_x0 - 1) + static_cast<float>(i) / kSub; }
		float LatticeZ(int j) const { return static_cast<float>(m_z0 - 1) + static_cast<float>(j) / kSub; }
		float Dist(int i, int j) const { return m_dist[j * m_lnX + i]; }
		// With an overhang the distance is measured from the grown edge, so the
		// roof's planes are unchanged and the eaves just carry on down past it.
		float Height(int i, int j, float cap) const
		{
			return static_cast<float>(m_lift) + kSlope * (std::min(Dist(i, j), cap + m_overhang) - m_overhang);
		}

		// Grows the roof past its tiles for the final mesh (fitting uses none).
		void SetOverhang(float overhang)
		{
			m_overhang = overhang;
			BuildOutsideMask();
			BuildDistanceField();
		}

		// The roof tile nearest a point (overhang cells belong to the tile they hang off).
		int NearestOwner(float x, float z) const
		{
			const int tx = static_cast<int>(std::floor(x)), tz = static_cast<int>(std::floor(z));
			int best = Owner(tx, tz);
			float bestDist = 1e9f;
			if (best >= 0)
				return best;
			for (int dz = -1; dz <= 1; ++dz)
			{
				for (int dx = -1; dx <= 1; ++dx)
				{
					const int owner = Owner(tx + dx, tz + dz);
					if (owner < 0)
						continue;
					const float ex = std::max({ static_cast<float>(tx + dx) - x, x - static_cast<float>(tx + dx + 1), 0.0f });
					const float ez = std::max({ static_cast<float>(tz + dz) - z, z - static_cast<float>(tz + dz + 1), 0.0f });
					const float dist = std::max(ex, ez);
					if (dist < bestDist)
					{
						bestDist = dist;
						best = owner;
					}
				}
			}
			return best;
		}

		// Redraws the art's outer edge for the final mesh: the old 1-pixel
		// outline sat at the tiles' edge (and was clipped on the south and
		// east sides). The art is extended out over the overhang and a fresh
		// outline drawn where the grown eaves are, so every edge gets one.
		void FinishArt()
		{
			Color* px = static_cast<Color*>(m_art.data);
			const int n = m_artW * m_artH;
			const float eave = static_cast<float>(m_lift) - kSlope * m_overhang;
			auto inFootprint = [&](float x, float z, float grow)
			{
				const int tx = static_cast<int>(std::floor(x)), tz = static_cast<int>(std::floor(z));
				if (Owner(tx, tz) >= 0)
					return true;
				if (grow <= 0.0f)
					return false;
				for (int dz = -1; dz <= 1; ++dz)
				{
					for (int dx = -1; dx <= 1; ++dx)
					{
						if (Owner(tx + dx, tz + dz) < 0)
							continue;
						const float ex = std::max({ static_cast<float>(tx + dx) - x, x - static_cast<float>(tx + dx + 1), 0.0f });
						const float ez = std::max({ static_cast<float>(tz + dz) - z, z - static_cast<float>(tz + dz + 1), 0.0f });
						if (std::max(ex, ez) <= grow)
							return true;
					}
				}
				return false;
			};
			// Pixels the grown eaves cover, and pixels well inside the tiles'
			// own art (kept exactly as painted, holes and all).
			std::vector<char> eaveMask(n, 0), keep(n, 0), deep(n, 0);
			const float inset = 2.0f / kPxPerTile;
			for (int y = 0; y < m_artH; ++y)
			{
				for (int x = 0; x < m_artW; ++x)
				{
					const float sx = static_cast<float>(x) + 0.5f + m_ox, sy = static_cast<float>(y) + 0.5f + m_oy;
					const float ex = (sx + kPxPerLift * eave) / kPxPerTile, ez = (sy + kPxPerLift * eave) / kPxPerTile;
					eaveMask[y * m_artW + x] = inFootprint(ex, ez, m_overhang) ? 1 : 0;
					const float tx = (sx + kPxPerLift * m_lift) / kPxPerTile, tz = (sy + kPxPerLift * m_lift) / kPxPerTile;
					deep[y * m_artW + x] = (inFootprint(tx, tz, 0.0f)
						&& inFootprint(tx - inset, tz - inset, 0.0f) && inFootprint(tx + inset, tz + inset, 0.0f)
						&& inFootprint(tx - inset, tz + inset, 0.0f) && inFootprint(tx + inset, tz - inset, 0.0f)) ? 1 : 0;
					keep[y * m_artW + x] = (deep[y * m_artW + x] && px[y * m_artW + x].a > 0) ? 1 : 0;
				}
			}
			// Outline colour: the darkest common colour on the old outline.
			int outline[3] = { 0, 0, 0 }, outlineCount = 0;
			for (int y = 1; y + 1 < m_artH; ++y)
			{
				for (int x = 1; x + 1 < m_artW; ++x)
				{
					const int k = y * m_artW + x;
					if (px[k].a == 0)
						continue;
					if (px[k - 1].a == 0 || px[k + 1].a == 0 || px[k - m_artW].a == 0 || px[k + m_artW].a == 0)
					{
						outline[0] += px[k].r;
						outline[1] += px[k].g;
						outline[2] += px[k].b;
						++outlineCount;
					}
				}
			}
			Color edge{ 0, 0, 0, 255 };
			if (outlineCount > 0)
				edge = Color{ static_cast<unsigned char>(outline[0] / outlineCount),
					static_cast<unsigned char>(outline[1] / outlineCount),
					static_cast<unsigned char>(outline[2] / outlineCount), 255 };

			// Fill everything else under the eaves from the nearest kept pixel.
			// Each new pixel copies the art one roof tile (32 pixels) further in,
			// away from the edge it hangs off. Roof tiles sit 32 pixels apart, so
			// the pattern carries on as if the tiles went further, with no seam,
			// mirror or smear.
			std::vector<Color> out(n, Color{ 0, 0, 0, 0 });
			std::vector<char> filled(n, 0);
			std::vector<int> seed(n, -1);
			std::vector<int> frontier;
			for (int k = 0; k < n; ++k)
			{
				if (keep[k])
				{
					out[k] = px[k];
					filled[k] = 1;
					seed[k] = k;
					frontier.push_back(k);
				}
			}
			while (!frontier.empty())
			{
				std::vector<int> next;
				for (int k : frontier)
				{
					const int x = k % m_artW, y = k / m_artW;
					const int nb[4] = { x > 0 ? k - 1 : -1, x + 1 < m_artW ? k + 1 : -1,
						y > 0 ? k - m_artW : -1, y + 1 < m_artH ? k + m_artW : -1 };
					for (int m : nb)
					{
						// Deep inside, a gap in the art is a hole in the roof and stays one.
						if (m < 0 || filled[m] || !eaveMask[m] || deep[m])
							continue;
						const int s = seed[k];
						const int ox = (m % m_artW) - (s % m_artW), oy = (m / m_artW) - (s / m_artW);
						const int sx = (m % m_artW) - kTilePeriodPx * ((ox > 0) - (ox < 0));
						const int sy = (m / m_artW) - kTilePeriodPx * ((oy > 0) - (oy < 0));
						const int from = sy * m_artW + sx;
						out[m] = (sx >= 0 && sy >= 0 && sx < m_artW && sy < m_artH && keep[from]) ? px[from] : px[s];
						filled[m] = 1;
						seed[m] = s;
						next.push_back(m);
					}
				}
				frontier.swap(next);
			}
			// Fresh outline along the grown eaves, ragged like the painted tiles'
			// edges: the edge steps in by a pixel in short runs and the 1-pixel
			// outline follows it. Fixed per roof, so it is the same every load.
			const uint32_t edgeSeed = static_cast<uint32_t>(m_x0 * 7919 + m_z0 * 104729 + m_lift);
			auto stepsIn = [&](int x, int y) -> bool
			{
				// Same answer over 2x2-pixel cells, so it steps in runs of 2, 4, 6...
				uint32_t h = static_cast<uint32_t>((x + 4096) / 2) * 73856093u
					^ static_cast<uint32_t>((y + 4096) / 2) * 19349663u ^ edgeSeed;
				h ^= h >> 13;
				h *= 0x5bd1e995u;
				h ^= h >> 15;
				return (h & 1u) != 0;
			};
			auto onEdge = [&](const std::vector<char>& mask, int x, int y)
			{
				const int k = y * m_artW + x;
				return x == 0 || y == 0 || x + 1 == m_artW || y + 1 == m_artH
					|| !mask[k - 1] || !mask[k + 1] || !mask[k - m_artW] || !mask[k + m_artW];
			};
			std::vector<char> shape(n, 0);
			for (int y = 0; y < m_artH; ++y)
			{
				for (int x = 0; x < m_artW; ++x)
				{
					const int k = y * m_artW + x;
					if (eaveMask[k] && filled[k])
						shape[k] = (onEdge(eaveMask, x, y) && stepsIn(x, y)) ? 0 : 1;
				}
			}
			for (int y = 0; y < m_artH; ++y)
			{
				for (int x = 0; x < m_artW; ++x)
				{
					const int k = y * m_artW + x;
					if (!eaveMask[k])
						continue;
					if (!shape[k])
						out[k] = Color{ 0, 0, 0, 0 };
					else if (onEdge(shape, x, y))
						out[k] = edge;
				}
			}
			std::copy(out.begin(), out.end(), px);
		}

		void BuildArt()
		{
			const float top = static_cast<float>(m_lift) + kSlope * m_maxDist;
			const int rise = static_cast<int>(std::ceil((top - m_lift) * kPxPerLift));
			m_ox = kPxPerTile * m_x0 - kPxPerLift * m_lift - rise - kArtPad;
			m_oy = kPxPerTile * m_z0 - kPxPerLift * m_lift - rise - kArtPad;
			m_artW = kPxPerTile * m_w + rise + 2 * kArtPad;
			m_artH = kPxPerTile * m_d + rise + 2 * kArtPad;
			m_art = GenImageColor(m_artW, m_artH, Color{ 0, 0, 0, 0 });

			// Paint in the original's order: north-west first.
			std::vector<int> order(m_tiles.size());
			for (int i = 0; i < static_cast<int>(order.size()); ++i)
				order[i] = i;
			std::sort(order.begin(), order.end(), [&](int a, int b)
			{
				const RoofTile& ta = m_tiles[a];
				const RoofTile& tb = m_tiles[b];
				if (ta.x + ta.z != tb.x + tb.z)
					return ta.x + ta.z < tb.x + tb.z;
				return ta.z < tb.z;
			});
			for (int i : order)
			{
				const RoofTile& t = m_tiles[i];
				ShapeData& shapeData = g_shapeTable[t.shape][t.frame];
				const Image& src = shapeData.m_texture->m_Image;
				// The hotspot pixel sits at world (x + 1, z + 1), as for flats.
				const float left = static_cast<float>(kPxPerTile * (t.x + 1) - kPxPerLift * t.lift - shapeData.m_xleft - m_ox);
				const float topPx = static_cast<float>(kPxPerTile * (t.z + 1) - kPxPerLift * t.lift - shapeData.m_yabove - m_oy);
				ImageDraw(&m_art, src,
					Rectangle{ 0, 0, static_cast<float>(src.width), static_cast<float>(src.height) },
					Rectangle{ left, topPx, static_cast<float>(src.width), static_cast<float>(src.height) },
					WHITE);
			}
			ImageFormat(&m_art, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
		}

		// Blurred brightness of the art, for matching shapes against it.
		void PrepareFit()
		{
			const Color* px = static_cast<const Color*>(m_art.data);
			// 7x7 box blur of luminance so the tile pattern does not dominate.
			std::vector<double> integral((m_artW + 1) * (m_artH + 1), 0.0);
			for (int y = 0; y < m_artH; ++y)
			{
				double row = 0.0;
				for (int x = 0; x < m_artW; ++x)
				{
					const Color c = px[y * m_artW + x];
					row += 0.3 * c.r + 0.59 * c.g + 0.11 * c.b;
					integral[(y + 1) * (m_artW + 1) + (x + 1)] = integral[y * (m_artW + 1) + (x + 1)] + row;
				}
			}
			m_lum.assign(m_artW * m_artH, -1.0f);
			for (int y = 0; y < m_artH; ++y)
			{
				for (int x = 0; x < m_artW; ++x)
				{
					if (px[y * m_artW + x].a == 0)
						continue;   // -1: no art here
					const int xa = std::max(0, x - 3), xb = std::min(m_artW, x + 4);
					const int ya = std::max(0, y - 3), yb = std::min(m_artH, y + 4);
					const double sum = integral[yb * (m_artW + 1) + xb] - integral[ya * (m_artW + 1) + xb]
						- integral[yb * (m_artW + 1) + xa] + integral[ya * (m_artW + 1) + xa];
					m_lum[y * m_artW + x] = static_cast<float>(sum / ((xb - xa) * (yb - ya)));
				}
			}
		}

		// How badly this shape matches the art. Each facet faces one way and
		// the art shades each way differently, so the right shape gives the
		// least spread of brightness within each facing.
		double Score(float cap) const
		{
			double sum[5] = {}, sumSq[5] = {};
			int count[5] = {};
			int total = 0;
			// Every other lattice point (half tiles) is plenty for this.
			for (int j = 1; j + 1 < m_lnZ; j += 2)
			{
				for (int i = 1; i + 1 < m_lnX; i += 2)
				{
					if (Dist(i, j) <= 0.0f)
						continue;
					const float h = Height(i, j, cap);
					const float gx = Height(i + 1, j, cap) - Height(i - 1, j, cap);
					const float gz = Height(i, j + 1, cap) - Height(i, j - 1, cap);
					int facing = 0;
					if (std::fabs(gx) > 1e-4f || std::fabs(gz) > 1e-4f)
					{
						if (std::fabs(gx) > std::fabs(gz))
							facing = gx > 0.0f ? 1 : 2;
						else
							facing = gz > 0.0f ? 3 : 4;
					}
					const int sx = static_cast<int>(std::floor(kPxPerTile * LatticeX(i) - kPxPerLift * h)) - m_ox;
					const int sy = static_cast<int>(std::floor(kPxPerTile * LatticeZ(j) - kPxPerLift * h)) - m_oy;
					if (sx < 0 || sy < 0 || sx >= m_artW || sy >= m_artH)
						continue;
					const double l = m_lum[sy * m_artW + sx];
					if (l < 0.0)
						continue;
					sum[facing] += l;
					sumSq[facing] += l * l;
					++count[facing];
					++total;
				}
			}
			if (total == 0)
				return std::numeric_limits<double>::max();
			double spread = 0.0;
			for (int k = 0; k < 5; ++k)
			{
				if (count[k] > 0)
					spread += sumSq[k] - sum[k] * sum[k] / count[k];
			}
			return spread / total;
		}

		// The flat-top height (or none) that best matches the art.
		float FitCap(double* outScore = nullptr) const
		{
			// No flat top unless one clearly fits better.
			const float noCap = m_maxDist + 1.0f;
			float bestCap = noCap;
			const double noCapScore = Score(noCap);
			double best = noCapScore * 0.99;
			for (float cap = 0.5f; cap < m_maxDist; cap += 0.5f)
			{
				const double s = Score(cap);
				if (s < best)
				{
					best = s;
					bestCap = cap;
				}
			}
			if (outScore)
				*outScore = bestCap == noCap ? noCapScore : best;
			return bestCap;
		}

		// Lines where two roofs meet: straight runs of walls that reach the
		// roof, with roof on both sides (not the outside walls).
		std::vector<RoofSplit> SplitCandidates(const std::vector<std::pair<int, int>>& wallTiles) const
		{
			std::vector<RoofSplit> out;
			auto covered = [&](int x, int z) { return Owner(x, z) >= 0; };
			for (int pass = 0; pass < 2; ++pass)
			{
				const bool alongX = pass == 0;
				// Rows of wall tiles: key = row, value = positions along it.
				std::map<int, std::vector<int>> rows;
				for (const auto& t : wallTiles)
				{
					if (alongX)
						rows[t.second].push_back(t.first);
					else
						rows[t.first].push_back(t.second);
				}
				for (auto& row : rows)
				{
					std::vector<int>& ps = row.second;
					std::sort(ps.begin(), ps.end());
					ps.erase(std::unique(ps.begin(), ps.end()), ps.end());
					size_t start = 0;
					for (size_t k = 1; k <= ps.size(); ++k)
					{
						if (k < ps.size() && ps[k] == ps[k - 1] + 1)
							continue;
						const int from = ps[start], to = ps[k - 1];
						start = k;
						if (to - from + 1 < kMinWallRun)
							continue;
						const int mid = (from + to) / 2;
						// Either edge of the wall row can be the line.
						for (int at = row.first; at <= row.first + 1; ++at)
						{
							const bool inside = alongX
								? (covered(mid, at - 2) && covered(mid, at - 1) && covered(mid, at) && covered(mid, at + 1))
								: (covered(at - 2, mid) && covered(at - 1, mid) && covered(at, mid) && covered(at + 1, mid));
							if (!inside)
								continue;
							RoofSplit split{ alongX, at, from, to };
							if (std::find(out.begin(), out.end(), split) == out.end())
								out.push_back(split);
						}
					}
				}
			}
			return out;
		}

		// Adds split lines one at a time while each makes the roof match its
		// art clearly better. Interior walls of one house do not show in the
		// art, so they do not split it; walls between houses do. Returns the
		// flat-top height for the final shape.
		float FitSplits(const std::vector<RoofSplit>& candidates)
		{
			double current = 0.0;
			float cap = FitCap(&current);
			std::vector<bool> used(candidates.size(), false);

			// A row of buildings under one run of roof tiles: every wall that
			// crosses the whole roof one way is a line at once, maybe with a
			// ridge down the middle joining them. Any one line alone can fit
			// the art worse, so the whole row is tried as one step.
			for (int pass = 0; pass < 2; ++pass)
			{
				const bool alongX = pass == 0;
				const int lo = alongX ? m_x0 : m_z0, hi = alongX ? m_x1 : m_z1;
				std::vector<int> lines;
				for (const RoofSplit& c : candidates)
				{
					if (c.alongX == alongX && c.from <= lo + 1 && c.to >= hi - 1)
						lines.push_back(c.at);
				}
				std::sort(lines.begin(), lines.end());
				lines.erase(std::unique(lines.begin(), lines.end()), lines.end());
				// Each wall row offers its two edges; try all first edges, then all second ones.
				std::vector<std::vector<int>> clusters;
				for (int at : lines)
				{
					if (clusters.empty() || at != clusters.back().back() + 1)
						clusters.push_back({});
					clusters.back().push_back(at);
				}
				if (clusters.size() < 2)
					continue;
				const int across = alongX ? m_w : m_d;   // width of the strip a ridge would cross
				const int centre2 = alongX ? (m_x0 + m_x1 + 1) : (m_z0 + m_z1 + 1);
				std::vector<RoofSplit> bestSplits;
				RoofRidge bestRidge;
				double best = current * kSplitGain;
				for (int edge = 0; edge < 2; ++edge)
				{
					std::vector<RoofSplit> row = m_splits;
					for (const std::vector<int>& cluster : clusters)
						row.push_back(RoofSplit{ alongX, edge == 0 ? cluster.front() : cluster.back(), lo, hi });
					for (int width = 0; width <= across - 4; width += 2)
					{
						RoofRidge ridge;
						if (width > 0)
						{
							ridge.active = true;
							ridge.alongZ = alongX;   // lines run east-west, so the ridge runs north-south
							ridge.lo = (centre2 - width) / 2;
							ridge.hi = ridge.lo + width - 1;
						}
						PumpBusyFrame();   // big roofs try many shapes
						std::swap(m_splits, row);
						m_ridge = ridge;
						BuildDistanceField();
						double s = 0.0;
						FitCap(&s);
						std::swap(m_splits, row);
						m_ridge = RoofRidge{};
						if (s < best)
						{
							best = s;
							bestSplits = row;
							bestRidge = ridge;
						}
					}
				}
				if (!bestSplits.empty())
				{
					m_splits = bestSplits;
					m_ridge = bestRidge;
					BuildDistanceField();
					cap = FitCap(&current);
					for (size_t k = 0; k < candidates.size(); ++k)
					{
						if (std::find(m_splits.begin(), m_splits.end(), candidates[k]) != m_splits.end())
							used[k] = true;
					}
				}
			}

			for (int round = 0; round < kMaxSplits; ++round)
			{
				// Screen each line at the current flat-top height (and none).
				int bestIndex = -1;
				double best = current * kSplitGain;
				for (size_t k = 0; k < candidates.size(); ++k)
				{
					if (used[k])
						continue;
					PumpBusyFrame();
					m_splits.push_back(candidates[k]);
					BuildDistanceField();
					const double s = std::min(Score(cap), Score(m_maxDist + 1.0f));
					m_splits.pop_back();
					if (s < best)
					{
						best = s;
						bestIndex = static_cast<int>(k);
					}
				}
				if (bestIndex < 0)
					break;
				used[bestIndex] = true;
				m_splits.push_back(candidates[bestIndex]);
				BuildDistanceField();
				cap = FitCap(&current);
			}
			BuildDistanceField();
			return cap;
		}

		int SplitCount() const { return static_cast<int>(m_splits.size()); }
		void SetHeightScale(float scale) { m_heightScale = scale; }
		bool HasRidge() const { return m_ridge.active; }
		int X0() const { return m_x0; }
		int Z0() const { return m_z0; }
		int X1() const { return m_x1; }
		int Z1() const { return m_z1; }
		int Lift() const { return m_lift; }

		// Builds one mesh per part. partOfTile maps a tile index to a part
		// slot in outMeshes (or -1 to drop it).
		void BuildMeshes(float cap, const std::vector<int>& partOfTile, int partCount,
			std::vector<Mesh>& outMeshes) const
		{
			struct Tri { Vector3 p[3]; };
			std::vector<std::vector<Tri>> tris(partCount);

			auto vertex = [&](int i, int j) -> Vector3
			{
				return Vector3{ LatticeX(i), Height(i, j, cap), LatticeZ(j) };
			};
			auto addTri = [&](int part, Vector3 a, Vector3 b, Vector3 c)
			{
				// Wind counter-clockwise seen from above (normal up).
				const Vector3 u{ b.x - a.x, b.y - a.y, b.z - a.z };
				const Vector3 v{ c.x - a.x, c.y - a.y, c.z - a.z };
				const float ny = u.z * v.x - u.x * v.z;
				if (ny < 0.0f)
					std::swap(b, c);
				tris[part].push_back(Tri{ { a, b, c } });
			};

			// Half-tile cells. Planar cells merge into rectangles per row and
			// down rows; cells with a crease on a diagonal stay two triangles.
			const int cellsX = (m_lnX - 1) / 2;
			const int cellsZ = (m_lnZ - 1) / 2;
			struct Run { int c0, c1, part; float gx, gz, h0; int rowStart; };
			std::vector<Run> open;
			auto planeKey = [](const Run& a, const Run& b)
			{
				return a.c0 == b.c0 && a.c1 == b.c1 && a.part == b.part
					&& std::fabs(a.gx - b.gx) < 1e-4f && std::fabs(a.gz - b.gz) < 1e-4f;
			};
			auto emitRun = [&](const Run& r, int rowEnd)
			{
				const int i0 = 2 * r.c0, i1 = 2 * (r.c1 + 1);
				const int j0 = 2 * r.rowStart, j1 = 2 * (rowEnd + 1);
				const Vector3 p00 = vertex(i0, j0), p10 = vertex(i1, j0);
				const Vector3 p01 = vertex(i0, j1), p11 = vertex(i1, j1);
				addTri(r.part, p00, p10, p11);
				addTri(r.part, p00, p11, p01);
			};

			for (int cj = 0; cj < cellsZ; ++cj)
			{
				std::vector<Run> rowRuns;
				for (int ci = 0; ci < cellsX; ++ci)
				{
					const int i = 2 * ci, j = 2 * cj;
					const float cx = LatticeX(i + 1), cz = LatticeZ(j + 1);
					if (Dist(i + 1, j + 1) <= 0.0f)
						continue;   // outside the roof (and its overhang)
					const int tile = NearestOwner(cx, cz);
					if (tile < 0 || partOfTile[tile] < 0)
						continue;
					const int part = partOfTile[tile];
					const float h00 = Height(i, j, cap), h10 = Height(i + 2, j, cap);
					const float h01 = Height(i, j + 2, cap), h11 = Height(i + 2, j + 2, cap);
					const float hc = Height(i + 1, j + 1, cap);
					const bool planar = std::fabs((h00 + h11) - (h10 + h01)) < 1e-4f
						&& std::fabs((h00 + h11) * 0.5f - hc) < 1e-4f;
					if (planar)
					{
						Run r{ ci, ci, part, h10 - h00, h01 - h00, h00, cj };
						if (!rowRuns.empty())
						{
							Run& last = rowRuns.back();
							if (last.c1 == ci - 1 && last.part == part
								&& std::fabs(last.gx - r.gx) < 1e-4f && std::fabs(last.gz - r.gz) < 1e-4f)
							{
								last.c1 = ci;
								continue;
							}
						}
						rowRuns.push_back(r);
						continue;
					}
					const Vector3 p00 = vertex(i, j), p10 = vertex(i + 2, j);
					const Vector3 p01 = vertex(i, j + 2), p11 = vertex(i + 2, j + 2);
					if (std::fabs((h00 + h11) * 0.5f - hc) <= std::fabs((h10 + h01) * 0.5f - hc))
					{
						addTri(part, p00, p10, p11);
						addTri(part, p00, p11, p01);
					}
					else
					{
						addTri(part, p00, p10, p01);
						addTri(part, p10, p11, p01);
					}
				}

				// Continue rectangles from the row above where the run matches.
				std::vector<Run> nextOpen;
				std::vector<bool> used(open.size(), false);
				for (Run& r : rowRuns)
				{
					bool extended = false;
					for (size_t k = 0; k < open.size(); ++k)
					{
						if (!used[k] && planeKey(open[k], r))
						{
							used[k] = true;
							Run cont = open[k];
							nextOpen.push_back(cont);
							extended = true;
							break;
						}
					}
					if (!extended)
						nextOpen.push_back(r);
				}
				for (size_t k = 0; k < open.size(); ++k)
				{
					if (!used[k])
						emitRun(open[k], cj - 1);
				}
				open.swap(nextOpen);
			}
			for (const Run& r : open)
				emitRun(r, cellsZ - 1);

			outMeshes.assign(partCount, Mesh{});
			for (int p = 0; p < partCount; ++p)
			{
				const std::vector<Tri>& list = tris[p];
				if (list.empty())
					continue;
				Mesh mesh{};
				mesh.vertexCount = static_cast<int>(list.size()) * 3;
				mesh.triangleCount = static_cast<int>(list.size());
				mesh.vertices = static_cast<float*>(MemAlloc(sizeof(float) * 3 * mesh.vertexCount));
				mesh.texcoords = static_cast<float*>(MemAlloc(sizeof(float) * 2 * mesh.vertexCount));
				mesh.normals = static_cast<float*>(MemAlloc(sizeof(float) * 3 * mesh.vertexCount));
				int v = 0;
				// A lower roof squashes the heights only. The art is still mapped
				// from the full-pitch heights, so painted ridges and hips stay on
				// the real ones (their positions do not change, just their height).
				auto worldY = [&](float h)
				{
					return static_cast<float>(m_lift) + m_heightScale * (h - static_cast<float>(m_lift));
				};
				for (const Tri& t : list)
				{
					const Vector3 u{ t.p[1].x - t.p[0].x, worldY(t.p[1].y) - worldY(t.p[0].y), t.p[1].z - t.p[0].z };
					const Vector3 w{ t.p[2].x - t.p[0].x, worldY(t.p[2].y) - worldY(t.p[0].y), t.p[2].z - t.p[0].z };
					Vector3 nrm{ u.y * w.z - u.z * w.y, u.z * w.x - u.x * w.z, u.x * w.y - u.y * w.x };
					const float len = std::sqrt(nrm.x * nrm.x + nrm.y * nrm.y + nrm.z * nrm.z);
					if (len > 0.0f)
					{
						nrm.x /= len;
						nrm.y /= len;
						nrm.z /= len;
					}
					for (int k = 0; k < 3; ++k, ++v)
					{
						const Vector3& p = t.p[k];
						mesh.vertices[v * 3 + 0] = p.x;
						mesh.vertices[v * 3 + 1] = worldY(p.y) + kEaveLift;
						mesh.vertices[v * 3 + 2] = p.z;
						// The art as the original view saw this point.
						mesh.texcoords[v * 2 + 0] = (kPxPerTile * p.x - kPxPerLift * p.y - m_ox) / m_artW;
						mesh.texcoords[v * 2 + 1] = (kPxPerTile * p.z - kPxPerLift * p.y - m_oy) / m_artH;
						mesh.normals[v * 3 + 0] = nrm.x;
						mesh.normals[v * 3 + 1] = nrm.y;
						mesh.normals[v * 3 + 2] = nrm.z;
					}
				}
				outMeshes[p] = mesh;
			}
		}

		Image TakeArt()
		{
			Image art = m_art;
			m_art = Image{};
			return art;
		}

		~RoofBuilder()
		{
			if (m_art.data)
				UnloadImage(m_art);
		}

		float MaxDist() const { return m_maxDist; }
		const std::vector<RoofTile>& Tiles() const { return m_tiles; }

	private:
		// Two-pass chessboard distance transform (steps of one lattice point).
		void Chessboard(std::vector<int>& steps) const
		{
			for (int j = 0; j < m_lnZ; ++j)
			{
				for (int i = 0; i < m_lnX; ++i)
				{
					int& s = steps[j * m_lnX + i];
					if (i > 0) s = std::min(s, steps[j * m_lnX + i - 1] + 1);
					if (j > 0)
					{
						s = std::min(s, steps[(j - 1) * m_lnX + i] + 1);
						if (i > 0) s = std::min(s, steps[(j - 1) * m_lnX + i - 1] + 1);
						if (i + 1 < m_lnX) s = std::min(s, steps[(j - 1) * m_lnX + i + 1] + 1);
					}
				}
			}
			for (int j = m_lnZ - 1; j >= 0; --j)
			{
				for (int i = m_lnX - 1; i >= 0; --i)
				{
					int& s = steps[j * m_lnX + i];
					if (i + 1 < m_lnX) s = std::min(s, steps[j * m_lnX + i + 1] + 1);
					if (j + 1 < m_lnZ)
					{
						s = std::min(s, steps[(j + 1) * m_lnX + i] + 1);
						if (i + 1 < m_lnX) s = std::min(s, steps[(j + 1) * m_lnX + i + 1] + 1);
						if (i > 0) s = std::min(s, steps[(j + 1) * m_lnX + i - 1] + 1);
					}
				}
			}
		}

		// Lattice points on or in a tile that is not part of this roof.
		void BuildOutsideMask()
		{
			if (m_overhang > 0.0f)
			{
				// Grown edge: points at least the overhang away from every roof tile.
				std::vector<int> steps(m_lnX * m_lnZ, 1 << 28);
				for (int j = 0; j < m_lnZ; ++j)
				{
					for (int i = 0; i < m_lnX; ++i)
					{
						const int fx = (m_x0 - 1) * kSub + i, fz = (m_z0 - 1) * kSub + j;
						const int tx = static_cast<int>(std::floor(static_cast<float>(fx) / kSub));
						const int tz = static_cast<int>(std::floor(static_cast<float>(fz) / kSub));
						const bool onX = (fx % kSub) == 0, onZ = (fz % kSub) == 0;
						bool touches = false;
						for (int dx = onX ? -1 : 0; dx <= 0 && !touches; ++dx)
							for (int dz = onZ ? -1 : 0; dz <= 0 && !touches; ++dz)
								if (Owner(tx + dx, tz + dz) >= 0)
									touches = true;
						if (touches)
							steps[j * m_lnX + i] = 0;
					}
				}
				Chessboard(steps);
				m_outside.assign(m_lnX * m_lnZ, 0);
				const int reach = static_cast<int>(std::lround(m_overhang * kSub));
				for (int k = 0; k < m_lnX * m_lnZ; ++k)
					m_outside[k] = steps[k] >= reach ? 1 : 0;
				return;
			}
			m_outside.assign(m_lnX * m_lnZ, 0);
			for (int j = 0; j < m_lnZ; ++j)
			{
				for (int i = 0; i < m_lnX; ++i)
				{
					const int fx = (m_x0 - 1) * kSub + i, fz = (m_z0 - 1) * kSub + j;
					const int tx = static_cast<int>(std::floor(static_cast<float>(fx) / kSub));
					const int tz = static_cast<int>(std::floor(static_cast<float>(fz) / kSub));
					const bool onX = (fx % kSub) == 0, onZ = (fz % kSub) == 0;
					bool outside = false;
					for (int dx = onX ? -1 : 0; dx <= 0 && !outside; ++dx)
						for (int dz = onZ ? -1 : 0; dz <= 0 && !outside; ++dz)
							if (Owner(tx + dx, tz + dz) < 0)
								outside = true;
					m_outside[j * m_lnX + i] = outside ? 1 : 0;
				}
			}
		}

		// L-infinity distance from each lattice point to the outside of the
		// roof or to a split line. On this lattice the nearest such point is
		// itself a lattice point, so a chessboard transform is exact.
		void BuildDistanceField()
		{
			const int inf = 1 << 28;
			// Split lines and ridge edges inside the roof sit at the eave height
			// of the tiles, not the lower overhang edge, so they start this far up.
			const int reach = static_cast<int>(std::lround(m_overhang * kSub));
			std::vector<int> steps(m_lnX * m_lnZ, inf);
			for (int k = 0; k < m_lnX * m_lnZ; ++k)
			{
				if (m_outside[k])
					steps[k] = 0;
			}
			for (const RoofSplit& split : m_splits)
			{
				const int line = split.alongX ? (split.at - (m_z0 - 1)) * kSub : (split.at - (m_x0 - 1)) * kSub;
				const int base = split.alongX ? m_x0 - 1 : m_z0 - 1;
				// Lines run on through the overhang so the roofs stay apart there too.
				const int extend = m_overhang > 0.0f ? 1 : 0;
				const int a = (split.from - extend - base) * kSub, b = (split.to + 1 + extend - base) * kSub;
				for (int p = a; p <= b; ++p)
				{
					const int i = split.alongX ? p : line;
					const int j = split.alongX ? line : p;
					if (i >= 0 && i < m_lnX && j >= 0 && j < m_lnZ)
						steps[j * m_lnX + i] = std::min(steps[j * m_lnX + i], reach);
				}
			}
			Chessboard(steps);
			if (m_ridge.active)
			{
				// The ridge strip is its own hip roof; the roof is the higher of the two.
				std::vector<int> ridge(m_lnX * m_lnZ, inf);
				for (int j = 0; j < m_lnZ; ++j)
				{
					for (int i = 0; i < m_lnX; ++i)
					{
						const int along = m_ridge.alongZ ? i : j;
						const int base = m_ridge.alongZ ? m_x0 - 1 : m_z0 - 1;
						const int lo = (m_ridge.lo - base) * kSub, hi = (m_ridge.hi + 1 - base) * kSub;
						if (m_outside[j * m_lnX + i])
							ridge[j * m_lnX + i] = 0;
						else if (along <= lo || along >= hi)
							ridge[j * m_lnX + i] = reach;
					}
				}
				Chessboard(ridge);
				for (int k = 0; k < m_lnX * m_lnZ; ++k)
					steps[k] = std::max(steps[k], ridge[k]);
			}
			m_dist.resize(m_lnX * m_lnZ);
			m_maxDist = 0.0f;
			for (int k = 0; k < m_lnX * m_lnZ; ++k)
			{
				m_dist[k] = static_cast<float>(steps[k]) / kSub;
				m_maxDist = std::max(m_maxDist, m_dist[k]);
			}
		}

		std::vector<RoofTile> m_tiles;
		std::vector<int> m_owner;
		std::vector<float> m_dist;
		int m_lift = 0;
		int m_x0 = 0, m_z0 = 0, m_x1 = 0, m_z1 = 0, m_w = 0, m_d = 0;
		int m_lnX = 0, m_lnZ = 0;
		std::vector<char> m_outside;
		std::vector<RoofSplit> m_splits;
		RoofRidge m_ridge;
		float m_overhang = 0.0f;
		float m_heightScale = 1.0f;
		std::vector<float> m_lum;
		float m_maxDist = 0.0f;
		Image m_art{};
		int m_ox = 0, m_oy = 0, m_artW = 0, m_artH = 0;
	};
}

namespace RoofMeshes
{
	bool IsEnabled()
	{
		return s_enabled && s_built;
	}

	void Unload()
	{
		for (RoofPart& part : s_parts)
		{
			if (part.hasModel)
				UnloadModel(part.model);
		}
		for (Texture2D& texture : s_textures)
		{
			if (texture.id > 0)
				UnloadTexture(texture);
		}
		s_parts.clear();
		s_textures.clear();
		s_partByObject.clear();
		s_built = false;
	}

	void Build()
	{
		if (s_built)
			return;

		// engine.cfg: roof_meshes = 0 keeps the old flat roofs.
		if (g_Engine && g_Engine->m_EngineConfig.HasNumber("roof_meshes"))
			s_enabled = g_Engine->m_EngineConfig.GetNumber("roof_meshes") >= 0.5f;
		if (!s_enabled)
			return;

		const double start = GetTime();

		std::vector<RoofTile> tiles;
		for (auto& entry : g_objectList)
		{
			U7Object* object = entry.second.get();
			if (!IsMeshableRoofTile(object))
				continue;
			RoofTile t;
			t.objectId = object->m_ID;
			t.object = object;
			t.x = static_cast<int>(std::floor(object->m_Pos.x));
			t.z = static_cast<int>(std::floor(object->m_Pos.z));
			t.lift = static_cast<int>(std::lround(object->m_Pos.y));
			t.shape = object->m_ObjectType;
			t.frame = object->m_Frame;
			tiles.push_back(t);
		}

		// Tiles at one lift whose footprints share an edge are one roof.
		std::unordered_map<int64_t, int> byTile;
		for (int i = 0; i < static_cast<int>(tiles.size()); ++i)
		{
			for (int x = tiles[i].x - 3; x <= tiles[i].x; ++x)
				for (int z = tiles[i].z - 3; z <= tiles[i].z; ++z)
					byTile[TileKey(tiles[i].lift, x, z)] = i;
		}
		UnionFind groups(static_cast<int>(tiles.size()));
		for (int i = 0; i < static_cast<int>(tiles.size()); ++i)
		{
			const RoofTile& t = tiles[i];
			for (int x = t.x - 4; x <= t.x + 1; ++x)
			{
				for (int z = t.z - 4; z <= t.z + 1; ++z)
				{
					const bool edge = (x == t.x - 4 || x == t.x + 1) != (z == t.z - 4 || z == t.z + 1);
					if (!edge)
						continue;
					auto it = byTile.find(TileKey(t.lift, x, z));
					if (it != byTile.end())
						groups.Join(i, it->second);
				}
			}
		}
		std::map<int, std::vector<RoofTile>> roofs;
		for (int i = 0; i < static_cast<int>(tiles.size()); ++i)
			roofs[groups.Find(i)].push_back(tiles[i]);

		// Walls (and anything solid) that rise from below a roof up to it.
		std::unordered_map<int, std::vector<std::pair<int, int>>> wallsByRoof;
		std::unordered_map<int64_t, bool> wallSeen;
		int scanned = 0;
		for (auto& entry : g_objectList)
		{
			// Keep the loading plasma moving (it only repaints about once a frame).
			if ((++scanned & 4095) == 0)
				PumpBusyFrame();
			U7Object* object = entry.second.get();
			if (!object || object->m_isContained || object->GetIsDead())
				continue;
			const int shape = object->m_ObjectType;
			if (shape < 0 || shape >= 1024 || PathfindingSystem::IsRoofShape(shape))
				continue;
			const ObjectData& data = g_objectDataTable[shape];
			if (!data.m_isNotWalkable)
				continue;
			const int base = static_cast<int>(std::lround(object->m_Pos.y));
			const int top = base + static_cast<int>(std::lround(data.m_height));
			const int w = std::max(1, static_cast<int>(std::lround(data.m_width)));
			const int d = std::max(1, static_cast<int>(std::lround(data.m_depth)));
			const int x1 = static_cast<int>(std::floor(object->m_Pos.x));
			const int z1 = static_cast<int>(std::floor(object->m_Pos.z));
			for (int lift = base + 1; lift <= top; ++lift)
			{
				for (int x = x1 - w + 1; x <= x1; ++x)
				{
					for (int z = z1 - d + 1; z <= z1; ++z)
					{
						const int64_t key = TileKey(lift, x, z);
						if (byTile.find(key) == byTile.end() || wallSeen[key])
							continue;
						wallSeen[key] = true;
						wallsByRoof[groups.Find(byTile[key])].push_back({ x, z });
					}
				}
			}
		}

		int roofCount = 0, capped = 0, splitRoofs = 0, ridged = 0, limited = 0, triangles = 0;
		for (auto& entry : roofs)
		{
			RoofBuilder roof(entry.second);
			roof.BuildArt();
			roof.PrepareFit();
			const auto walls = wallsByRoof.find(entry.first);
			float cap = 0.0f;
			if (walls != wallsByRoof.end())
				cap = roof.FitSplits(roof.SplitCandidates(walls->second));
			else
				cap = roof.FitCap();
			if (cap < roof.MaxDist())
				++capped;
			if (roof.SplitCount() > 0)
				++splitRoofs;
			if (roof.HasRidge())
				++ridged;

			// One part per building, so roof popping hides just that building.
			const std::vector<RoofTile>& roofTiles = roof.Tiles();
			std::vector<int> partOfTile(roofTiles.size(), -1);
			std::map<int, int> partByGroup;
			for (int i = 0; i < static_cast<int>(roofTiles.size()); ++i)
			{
				const int group = g_pathfindingSystem
					? g_pathfindingSystem->GetViewGroupAt(roofTiles[i].x - 1, roofTiles[i].z - 1)
					: -1;
				auto it = partByGroup.find(group);
				if (it == partByGroup.end())
					it = partByGroup.emplace(group, static_cast<int>(partByGroup.size())).first;
				partOfTile[i] = it->second;
			}

			// Too tall: same shape at a shallower pitch, peaking at kMaxRise.
			const float rise = kSlope * std::min(cap, roof.MaxDist());
			if (rise > kMaxRise)
			{
				roof.SetHeightScale(kMaxRise / rise);
				++limited;
			}
			roof.SetOverhang(kOverhang);
			roof.FinishArt();
			std::vector<Mesh> meshes;
			roof.BuildMeshes(cap, partOfTile, static_cast<int>(partByGroup.size()), meshes);

			Image art = roof.TakeArt();
			Texture2D texture = LoadTextureFromImage(art);
			UnloadImage(art);
			SetTextureFilter(texture, TEXTURE_FILTER_POINT);
			SetTextureWrap(texture, TEXTURE_WRAP_CLAMP);
			const int textureIndex = static_cast<int>(s_textures.size());
			s_textures.push_back(texture);
			// Each roof's texture is done: let the loading plasma move.
			PumpBusyFrame();

			const int firstPart = static_cast<int>(s_parts.size());
			for (Mesh& mesh : meshes)
			{
				RoofPart part;
				part.textureIndex = textureIndex;
				if (mesh.vertexCount > 0)
				{
					triangles += mesh.triangleCount;
					UploadMesh(&mesh, false);
					part.model = LoadModelFromMesh(mesh);
					part.model.materials[0].maps[MATERIAL_MAP_DIFFUSE].texture = texture;
					if (g_alphaDiscard.id > 0)
						part.model.materials[0].shader = g_alphaDiscard;
					part.hasModel = true;
				}
				s_parts.push_back(part);
			}
			for (int i = 0; i < static_cast<int>(roofTiles.size()); ++i)
			{
				const int part = firstPart + partOfTile[i];
				if (s_parts[part].hasModel)
					s_partByObject[roofTiles[i].objectId] = part;
			}
			++roofCount;
		}

		s_built = true;
		Log("RoofMeshes: " + std::to_string(roofCount) + " roofs (" + std::to_string(capped) + " flat-topped, "
			+ std::to_string(splitRoofs) + " split by walls, " + std::to_string(ridged) + " with a joining ridge, " + std::to_string(limited) + " lowered to " + std::to_string(static_cast<int>(kMaxRise)) + " lifts), "
			+ std::to_string(s_parts.size()) + " parts, " + std::to_string(triangles) + " triangles from "
			+ std::to_string(tiles.size()) + " tiles in " + std::to_string(static_cast<int>((GetTime() - start) * 1000.0)) + " ms");
	}

	bool OwnsTile(const U7Object* object)
	{
		if (!object || !IsEnabled())
			return false;
		return s_partByObject.find(object->m_ID) != s_partByObject.end();
	}

	void Draw(const std::vector<U7Object*>& visibleRoofTiles)
	{
		if (!IsEnabled() || visibleRoofTiles.empty())
			return;

		++s_drawStamp;
		std::vector<int> toDraw;
		for (U7Object* tile : visibleRoofTiles)
		{
			auto it = s_partByObject.find(tile->m_ID);
			if (it == s_partByObject.end())
				continue;
			RoofPart& part = s_parts[it->second];
			if (part.drawStamp == s_drawStamp)
				continue;
			part.drawStamp = s_drawStamp;
			part.lightTile = tile;
			toDraw.push_back(it->second);
		}

		// Two-sided: from inside (first person) the underside closes the gap
		// between the wall tops and the roof. Culling is off for the whole
		// game (Main.cpp); never turn it back on here, that blacks out 3D.
		for (int index : toDraw)
		{
			RoofPart& part = s_parts[index];
			const Color color = g_Terrain
				? g_Terrain->GetLightingForObject(part.lightTile, g_camera.position)
				: WHITE;
			DrawModel(part.model, Vector3{ 0.0f, 0.0f, 0.0f }, 1.0f, color);
		}
	}
}
