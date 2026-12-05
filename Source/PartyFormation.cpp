///////////////////////////////////////////////////////////////////////////
//
// Name:     PartyFormation.cpp
// Purpose:  Formation slots, Avatar trail and reachability for party follow.
//           See PartyFormation.h.
//
///////////////////////////////////////////////////////////////////////////

#include "PartyFormation.h"
#include "PathfindingSystem.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <unordered_map>

namespace PartyFormation
{
	namespace
	{
		// Original BG formation (partymov.c FormationSlotX/Y), facing north:
		// x is left (-) / right (+), y is tiles behind the Avatar. Row by party
		// size (Avatar included), column by member.
		const signed char kSlotX[kMaxPartySize][kMaxPartySize] = {
			{ 0 },
			{ 0, -2 },
			{ 0, -2, 2 },
			{ 0, -2, 2, 0 },
			{ 0, -2, 2, -1, 1 },
			{ 0, -2, 2, -2, 2, 0 },
			{ 0, -2, 2, -1, 1, -2, 2 },
			{ 0, -2, 2, 0, -3, 3, -2, 2 }
		};
		const signed char kSlotY[kMaxPartySize][kMaxPartySize] = {
			{ 0 },
			{ 0, 2 },
			{ 0, 2, 2 },
			{ 0, 2, 2, 4 },
			{ 0, 2, 2, 4, 4 },
			{ 0, 2, 2, 4, 4, 6 },
			{ 0, 2, 2, 4, 4, 6, 6 },
			{ 0, 2, 2, 4, 4, 4, 6, 6 }
		};

		// Direction index to tile step (U7 order: N, NE, E, SE, S, SW, W, NW).
		const int kDirX[8] = { 0, 1, 1, 1, 0, -1, -1, -1 };
		const int kDirZ[8] = { -1, -1, 0, 1, 1, 1, 0, -1 };

		int ClampSize(int partySize)
		{
			return std::max(1, std::min(partySize, kMaxPartySize));
		}

		int Cheb(int dx, int dz)
		{
			return std::max(std::abs(dx), std::abs(dz));
		}
	}

	void GetSlotOffset(int partySize, int index, int facing, int& outDx, int& outDz)
	{
		const int size = ClampSize(partySize);
		outDx = 0;
		outDz = 0;
		if (index <= 0 || index >= size)
			return;

		const int x = kSlotX[size - 1][index];
		const int y = kSlotY[size - 1][index];
		switch (facing & 6)
		{
		case 2:   // east: forward is +x, behind is -x, left is -z
			outDx = -y;
			outDz = x;
			break;
		case 4:   // south
			outDx = -x;
			outDz = -y;
			break;
		case 6:   // west
			outDx = y;
			outDz = -x;
			break;
		default:  // north
			outDx = x;
			outDz = y;
			break;
		}
	}

	int GetSlotRow(int partySize, int index)
	{
		const int size = ClampSize(partySize);
		if (index <= 0 || index >= size)
			return 0;
		return kSlotY[size - 1][index] / 2;
	}

	int HeadingFromDelta(float dx, float dz)
	{
		if (std::fabs(dx) < 0.5f && std::fabs(dz) < 0.5f)
			return -1;
		const float angle = std::atan2(dx, -dz);   // 0 = north, +pi/2 = east
		const int octant = (int)std::lround(angle / (3.14159265f / 4.0f));
		return ((octant % 8) + 8) % 8;
	}

	int UpdateFacing(int facing, int heading)
	{
		if (heading < 0)
			return facing < 0 ? 0 : facing;
		if (facing < 0)
			return heading & 6;

		const int diff = ((heading - facing + 12) % 8) - 4;   // -4..3
		const int turn = std::abs(diff);
		if (turn < 2)
			return facing;
		if (turn == 2)
			return (facing + (diff > 0 ? 2 : 6)) & 7;
		return (facing + 4) & 7;
	}

	// ---------------------------------------------------------------------
	// AvatarTrail

	void AvatarTrail::Record(Vector3 avatarPos)
	{
		const Vector3 tile{ std::floor(avatarPos.x) + 0.5f, avatarPos.y, std::floor(avatarPos.z) + 0.5f };
		if (!m_points.empty())
		{
			const Vector3& last = m_points.back();
			const int dx = (int)std::floor(tile.x) - (int)std::floor(last.x);
			const int dz = (int)std::floor(tile.z) - (int)std::floor(last.z);
			if (dx == 0 && dz == 0)
			{
				// Same tile: keep the height current (stairs, stepping onto a deck).
				m_points.back().y = tile.y;
				return;
			}
			if (Cheb(dx, dz) > 3 || std::fabs(tile.y - last.y) > 3.0f)
				m_points.clear();
		}
		m_points.push_back(tile);
		while (m_points.size() > kMaxPoints)
			m_points.pop_front();
	}

	int AvatarTrail::FindNear(Vector3 pos, float maxXZ, float maxDy) const
	{
		int best = -1;
		float bestD = maxXZ * maxXZ;
		for (int i = (int)m_points.size() - 1; i >= 0; --i)
		{
			const Vector3& p = m_points[i];
			if (std::fabs(p.y - pos.y) > maxDy)
				continue;
			const float dx = p.x - pos.x;
			const float dz = p.z - pos.z;
			const float d = dx * dx + dz * dz;
			if (d <= bestD)
			{
				bestD = d;
				best = i;
			}
		}
		return best;
	}

	int AvatarTrail::RecentHeading(int span) const
	{
		if (m_points.size() < 2)
			return -1;
		const int last = (int)m_points.size() - 1;
		const int first = std::max(0, last - std::max(1, span));
		return HeadingFromDelta(m_points[last].x - m_points[first].x, m_points[last].z - m_points[first].z);
	}

	// ---------------------------------------------------------------------
	// ReachMap

	int ReachMap::Index(int x, int z) const
	{
		const int lx = x - (m_originX - m_radius);
		const int lz = z - (m_originZ - m_radius);
		if (lx < 0 || lz < 0 || lx >= m_size || lz >= m_size)
			return -1;
		return lz * m_size + lx;
	}

	bool ReachMap::IsBuiltAt(int originX, int originZ, float originY) const
	{
		return m_size > 0 && originX == m_originX && originZ == m_originZ &&
			std::fabs(originY - m_originY) < 0.3f;
	}

	bool ReachMap::Get(int x, int z, float& outY, int& outSteps) const
	{
		const int i = Index(x, z);
		if (i < 0 || m_steps[i] < 0)
			return false;
		outY = m_height[i];
		outSteps = m_steps[i];
		return true;
	}

	void ReachMap::Build(const PathfindingSystem& pf, int originX, int originZ, float originY, int radius,
		const U7Object* agent)
	{
		m_originX = originX;
		m_originZ = originZ;
		m_originY = originY;
		m_radius = std::max(1, radius);
		m_size = m_radius * 2 + 1;
		m_height.assign((size_t)m_size * m_size, 0.0f);
		m_steps.assign((size_t)m_size * m_size, -1);

		// Stand checks repeat for diagonal corner tests; cache by tile and height.
		std::unordered_map<int64_t, float> standCache;   // NAN = cannot stand
		auto standFrom = [&](int x, int z, float fromY, float& outY) -> bool
		{
			const int64_t key = ((int64_t)(x & 0xFFFF) << 40) | ((int64_t)(z & 0xFFFF) << 24) |
				(int64_t)(((int)std::lround(fromY * 8.0f)) & 0xFFFFFF);
			auto it = standCache.find(key);
			if (it == standCache.end())
			{
				float y = 0.0f;
				const bool ok = pf.FindStandHeight(x, z, fromY, agent, y);
				it = standCache.emplace(key, ok ? y : NAN).first;
			}
			if (std::isnan(it->second))
				return false;
			outY = it->second;
			return true;
		};

		std::deque<int> open;
		const int start = Index(originX, originZ);
		m_height[start] = originY;
		m_steps[start] = 0;
		open.push_back(start);

		while (!open.empty())
		{
			const int cur = open.front();
			open.pop_front();
			const int cx = (m_originX - m_radius) + cur % m_size;
			const int cz = (m_originZ - m_radius) + cur / m_size;
			const float ch = m_height[cur];

			for (int d = 0; d < 8; ++d)
			{
				const int nx = cx + kDirX[d];
				const int nz = cz + kDirZ[d];
				const int ni = Index(nx, nz);
				if (ni < 0 || m_steps[ni] >= 0)
					continue;
				float ignore = 0.0f;
				if (kDirX[d] != 0 && kDirZ[d] != 0)
				{
					// No corner cutting: both side tiles must be enterable too.
					if (!standFrom(nx, cz, ch, ignore) || !standFrom(cx, nz, ch, ignore))
						continue;
				}
				float nh = 0.0f;
				if (!standFrom(nx, nz, ch, nh))
					continue;
				m_height[ni] = nh;
				m_steps[ni] = (int16_t)(m_steps[cur] + 1);
				open.push_back(ni);
			}
		}
	}

	// ---------------------------------------------------------------------
	// Goal assignment

	std::vector<Goal> AssignGoals(const PathfindingSystem& pf, const ReachMap& reach,
		const AvatarTrail& trail, int avatarX, int avatarZ, int facing, int partySize)
	{
		const int size = ClampSize(partySize);
		std::vector<Goal> goals((size_t)size);
		if (size < 2)
			return goals;

		const int f = facing < 0 ? 0 : (facing & 6);
		const int fwdX = kDirX[f];
		const int fwdZ = kDirZ[f];

		std::vector<std::pair<int, int>> taken;
		taken.emplace_back(avatarX, avatarZ);
		auto isTaken = [&](int x, int z)
		{
			for (const auto& t : taken)
			{
				if (t.first == x && t.second == z)
					return true;
			}
			return false;
		};

		// A slot is usable when the Avatar can walk to it almost directly (no
		// detour round a wall), it is not in front of him, and it is in the
		// same building (or outside with him).
		auto usable = [&](int x, int z, float& outY, int& outSteps) -> bool
		{
			if (isTaken(x, z))
				return false;
			if (!reach.Get(x, z, outY, outSteps))
				return false;
			if (outSteps > Cheb(x - avatarX, z - avatarZ) + 1)
				return false;
			if ((x - avatarX) * fwdX + (z - avatarZ) * fwdZ > 0)
				return false;
			return pf.SameBuilding(avatarX, avatarZ, x, z);
		};

		for (int i = 1; i < size; ++i)
		{
			int dx = 0;
			int dz = 0;
			GetSlotOffset(size, i, f, dx, dz);
			const int ix = avatarX + dx;
			const int iz = avatarZ + dz;

			bool found = false;
			bool fromTrail = false;
			int gx = 0;
			int gz = 0;
			float gy = 0.0f;
			int steps = 0;

			if (usable(ix, iz, gy, steps))
			{
				gx = ix;
				gz = iz;
				found = true;
			}

			// Nearest usable tile within two of the slot.
			for (int r = 1; r <= 2 && !found; ++r)
			{
				int bestD = 1 << 30;
				int bestSteps = 1 << 30;
				for (int oz = -r; oz <= r; ++oz)
				{
					for (int ox = -r; ox <= r; ++ox)
					{
						if (Cheb(ox, oz) != r)
							continue;
						float y = 0.0f;
						int s = 0;
						if (!usable(ix + ox, iz + oz, y, s))
							continue;
						const int d = ox * ox + oz * oz;
						if (d < bestD || (d == bestD && s < bestSteps))
						{
							bestD = d;
							bestSteps = s;
							gx = ix + ox;
							gz = iz + oz;
							gy = y;
							found = true;
						}
					}
				}
			}

			// Single file on the Avatar's trail: row 1 two tiles back, row 2 four...
			if (!found)
			{
				const auto& pts = trail.Points();
				const int want = 2 * std::max(1, GetSlotRow(size, i));
				for (int k = (int)pts.size() - 1 - want; k >= 0; --k)
				{
					const int tx = (int)std::floor(pts[k].x);
					const int tz = (int)std::floor(pts[k].z);
					float y = 0.0f;
					int s = 0;
					if (isTaken(tx, tz) || !reach.Get(tx, tz, y, s))
						continue;
					gx = tx;
					gz = tz;
					gy = y;
					found = true;
					fromTrail = true;
					break;
				}
			}

			if (!found)
				continue;
			taken.emplace_back(gx, gz);
			goals[i].valid = true;
			goals[i].fromTrail = fromTrail;
			goals[i].pos = Vector3{ gx + 0.5f, gy, gz + 0.5f };
		}
		return goals;
	}
}
