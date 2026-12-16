///////////////////////////////////////////////////////////////////////////
//
// Name:     PartyFormation.h
// Purpose:  Where party members should stand while following the Avatar.
//           The slot table is the original game's (partymov.c): the Avatar
//           leads, then rows of 2, 3 and 2, two tiles apart, turned in
//           quarter turns. Each slot is checked against a small map of the
//           tiles the Avatar can actually reach; slots that fail fall back to
//           a nearby reachable tile, then to the Avatar's own trail.
//
///////////////////////////////////////////////////////////////////////////

#ifndef _PartyFormation_H_
#define _PartyFormation_H_

#include "raylib.h"

#include <cstdint>
#include <deque>
#include <vector>

class PathfindingSystem;
class U7Object;

namespace PartyFormation
{
	constexpr int kMaxPartySize = 8;   // Avatar plus seven

	// Facing is a U7 direction index: 0 north (-z), 2 east (+x), 4 south, 6 west.
	// Odd values are diagonals; the formation itself only faces 0, 2, 4 or 6.

	// Slot offset in tiles from the Avatar for member `index` (0 = Avatar) of a
	// party of `partySize`, turned to `facing`.
	void GetSlotOffset(int partySize, int index, int facing, int& outDx, int& outDz);

	// Formation row of a member: 0 for the Avatar, 1..3 behind.
	int GetSlotRow(int partySize, int index);

	// Direction index (0..7) of a move by (dx, dz), or -1 for no move.
	int HeadingFromDelta(float dx, float dz);

	// Original TurnFormation: keep the facing until the heading is at least
	// 90 degrees off it, then turn a quarter (or half for 135..180 degrees).
	int UpdateFacing(int facing, int heading);

	// Tiles the Avatar has stood on, newest last, at their stand heights.
	class AvatarTrail
	{
	public:
		// Records the Avatar's tile. A jump of more than a few tiles (teleport,
		// moongate, load) starts a new trail.
		void Record(Vector3 avatarPos);
		void Clear() { m_points.clear(); }
		const std::deque<Vector3>& Points() const { return m_points; }

		// Index of the trail point nearest `pos` within maxXZ tiles and maxDy
		// height, or -1.
		int FindNear(Vector3 pos, float maxXZ, float maxDy) const;

		// Heading of the last few tiles walked, or -1 if too short.
		int RecentHeading(int span = 3) const;

	private:
		std::deque<Vector3> m_points;
		static constexpr size_t kMaxPoints = 64;
	};

	// Tiles reachable from the Avatar within a small radius, with the surface
	// height each is reached at and the number of steps to get there.
	class ReachMap
	{
	public:
		void Build(const PathfindingSystem& pf, int originX, int originZ, float originY, int radius,
			const U7Object* agent);
		bool Get(int x, int z, float& outY, int& outSteps) const;
		bool IsBuiltAt(int originX, int originZ, float originY) const;
		int OriginX() const { return m_originX; }
		int OriginZ() const { return m_originZ; }

	private:
		int Index(int x, int z) const;

		int m_originX = 0;
		int m_originZ = 0;
		float m_originY = 0.0f;
		int m_radius = 0;
		int m_size = 0;
		std::vector<float> m_height;
		std::vector<int16_t> m_steps;   // -1 = not reachable
	};

	struct Goal
	{
		bool valid = false;
		bool fromTrail = false;
		Vector3 pos{ 0.0f, 0.0f, 0.0f };   // tile centre at its stand height
	};

	// Goals for members 1..partySize-1 (entry 0, the Avatar, is left invalid).
	std::vector<Goal> AssignGoals(const PathfindingSystem& pf, const ReachMap& reach,
		const AvatarTrail& trail, int avatarX, int avatarZ, int facing, int partySize);
}

#endif
