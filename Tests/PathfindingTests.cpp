///////////////////////////////////////////////////////////////////////////
//
// Name:     PathfindingTests.cpp
// Purpose:  NPC path planner contract tests on a small synthetic town:
//           walls, a house with two doors, a bed, and a long open walk.
//           No window, assets or game data needed.
//
///////////////////////////////////////////////////////////////////////////

#include "PathfindingSystem.h"
#include "PartyFormation.h"
#include "U7Globals.h"
#include "U7Object.h"
#include "ShapeData.h"

#include <chrono>
#include <cmath>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

namespace
{
	int s_failures = 0;
	int s_nextId = 500000;

	constexpr int kGrass = 4;
	constexpr int kWall = 900;
	constexpr int kDoor = 270;
	constexpr int kBed = 696;
	constexpr int kWalkerShape = 721;
	constexpr int kCowShape = 500;
	constexpr int kWater = 901;     // stands in for river: blocks, not standable
	constexpr int kPost = 902;      // 1x1 solid (lamp post, tree trunk)
	constexpr int kBridge = 368;    // bridge deck piece, standable top

	void Expect(bool condition, const std::string& message)
	{
		if (condition)
			std::cout << "ok    " << message << '\n';
		else
		{
			std::cout << "FAIL  " << message << '\n';
			++s_failures;
		}
	}

	U7Object* Place(int shape, int frame, int x, int z)
	{
		auto obj = std::make_unique<U7Object>();
		U7Object* p = obj.get();
		p->m_ID = s_nextId++;
		p->m_ObjectType = shape;
		p->m_Frame = frame;
		p->m_objectData = &g_objectDataTable[shape];
		p->m_shapeData = &g_shapeTable[shape][frame];
		p->m_shapeData->m_shape = shape;
		p->m_UnitType = U7Object::UnitTypes::UNIT_TYPE_STATIC;
		p->m_Pos = Vector3{ (float)x, 0.0f, (float)z };
		g_chunkObjectMap[x / 16][z / 16].push_back(p);
		g_objectList[p->m_ID] = std::move(obj);
		return p;
	}

	U7Object* MakeWalker(int shape)
	{
		auto obj = std::make_unique<U7Object>();
		U7Object* p = obj.get();
		p->m_ID = s_nextId++;
		p->m_ObjectType = shape;
		p->m_UnitType = U7Object::UnitTypes::UNIT_TYPE_NPC;
		p->m_NPCID = 42;
		g_objectList[p->m_ID] = std::move(obj);
		return p;
	}

	int Tx(float v) { return (int)std::floor(v); }

	bool TileStandable(int x, int z)
	{
		float y;
		bool door;
		return g_pathfindingSystem->GetGroundStand(x, z, y, door);
	}

	// Every point along every segment stays on standable tiles.
	bool PathStaysWalkable(const std::vector<Vector3>& path)
	{
		for (size_t i = 1; i < path.size(); ++i)
		{
			const Vector3& a = path[i - 1];
			const Vector3& b = path[i];
			const float len = std::hypot(b.x - a.x, b.z - a.z);
			const int steps = std::max(1, (int)std::ceil(len / 0.05f));
			for (int s = 0; s <= steps; ++s)
			{
				const float t = (float)s / (float)steps;
				if (!TileStandable(Tx(a.x + (b.x - a.x) * t), Tx(a.z + (b.z - a.z) * t)))
					return false;
			}
		}
		return true;
	}

	// Tiles a straight walk between waypoints crosses, for "did it enter X" checks.
	std::vector<std::pair<int, int>> TilesOnPath(const std::vector<Vector3>& path)
	{
		std::vector<std::pair<int, int>> tiles;
		for (size_t i = 1; i < path.size(); ++i)
		{
			const Vector3& a = path[i - 1];
			const Vector3& b = path[i];
			const float len = std::hypot(b.x - a.x, b.z - a.z);
			const int steps = std::max(1, (int)std::ceil(len / 0.05f));
			for (int s = 0; s <= steps; ++s)
			{
				const float t = (float)s / (float)steps;
				const std::pair<int, int> tile{ Tx(a.x + (b.x - a.x) * t), Tx(a.z + (b.z - a.z) * t) };
				if (tiles.empty() || tiles.back() != tile)
					tiles.push_back(tile);
			}
		}
		return tiles;
	}

	// House: walls x 100..110, z 100..108; doors in the north and south walls;
	// roof group 0 over the inside.
	U7Object* s_northDoor = nullptr;
	U7Object* s_southDoor = nullptr;
	U7Object* s_bed = nullptr;

	void BuildHouse()
	{
		for (int x = 100; x <= 110; ++x)
		{
			// Door footprints (2 wide, SE corner at x=105) leave x 104..105 open.
			if (x != 104 && x != 105)
			{
				Place(kWall, 0, x, 100);
				Place(kWall, 0, x, 108);
			}
		}
		for (int z = 101; z <= 107; ++z)
		{
			Place(kWall, 0, 100, z);
			Place(kWall, 0, 110, z);
		}
		s_northDoor = Place(kDoor, 0, 105, 100);
		s_southDoor = Place(kDoor, 0, 105, 108);
		s_bed = Place(kBed, 0, 108, 106);  // covers x 107..108, z 104..106

		for (int z = 101; z <= 107; ++z)
		{
			for (int x = 101; x <= 109; ++x)
				g_pathfindingSystem->m_chunkInfoMap[x / 16][z / 16].roofGroupTile[x % 16][z % 16] = 0;
		}
	}

	// River x 200..206, z 150..270, crossed by a 1-wide bridge on z 210 whose
	// deck (lift 1) runs from bank to bank (x 199..207).
	void BuildRiverAndBridge()
	{
		// River runs under the deck too; only the deck's top is standable there.
		for (int z = 150; z <= 270; ++z)
		{
			for (int x = 200; x <= 206; ++x)
				Place(kWater, 0, x, z);
		}
		for (int x = 199; x <= 207; ++x)
			Place(kBridge, 0, x, 210);
	}

	bool IsRiverTile(int x, int z)
	{
		return x >= 200 && x <= 206 && z >= 150 && z <= 270 && z != 210;
	}

	void SetDoorsLocked(bool locked)
	{
		s_northDoor->m_Frame = locked ? 2 : 0;
		s_southDoor->m_Frame = locked ? 2 : 0;
	}
}

int main()
{
	g_World.assign(3072, std::vector<unsigned short>(3072, kGrass));

	ObjectData& wall = g_objectDataTable[kWall];
	wall.m_width = 1;
	wall.m_depth = 1;
	wall.m_height = 5;
	wall.m_isNotWalkable = true;

	ObjectData& door = g_objectDataTable[kDoor];
	door.m_width = 2;
	door.m_depth = 1;
	door.m_height = 5;
	door.m_isDoor = true;
	door.m_isNotWalkable = true;

	ObjectData& bed = g_objectDataTable[kBed];
	bed.m_width = 2;
	bed.m_depth = 3;
	bed.m_height = 1;
	bed.m_isNotWalkable = true;

	ObjectData& water = g_objectDataTable[kWater];
	water.m_width = 1;
	water.m_depth = 1;
	water.m_height = 1;
	water.m_isNotWalkable = true;

	ObjectData& post = g_objectDataTable[kPost];
	post.m_width = 1;
	post.m_depth = 1;
	post.m_height = 4;
	post.m_isNotWalkable = true;

	ObjectData& deck = g_objectDataTable[kBridge];
	deck.m_width = 1;
	deck.m_depth = 1;
	deck.m_height = 1;

	MonsterData cow{};
	cow.m_shape = kCowShape;
	cow.m_intelligence = 2;
	g_monsterData.push_back(cow);

	g_pathfindingSystem = std::make_unique<PathfindingSystem>();
	BuildHouse();
	BuildRiverAndBridge();
	g_pathfindingSystem->PopulateGroundCostMap();

	U7Object* walker = MakeWalker(kWalkerShape);
	U7Object* cowWalker = MakeWalker(kCowShape);
	bool partial = false;

	// 1. Doors read as closed (walls past both ends), and open nothing else.
	Expect(PathfindingSystem::IsDoorClosed(s_northDoor), "north door reads as closed");
	Expect(!PathfindingSystem::CanAgentOpenDoors(cowWalker), "a cow cannot open doors");
	Expect(PathfindingSystem::CanAgentOpenDoors(walker), "a person can open doors");

	// 2. North of the house to south of it: walk around, not through.
	{
		auto path = g_pathfindingSystem->FindNpcPath({ 105.5f, 0, 94.5f }, { 105.5f, 0, 114.5f }, walker, partial);
		bool entered = false;
		for (auto [x, z] : TilesOnPath(path))
		{
			const bool inside = g_pathfindingSystem->GetRoofGroupAt(x, z) == 0;
			const bool onDoor = (z == 100 || z == 108) && x >= 104 && x <= 105;
			entered |= inside || onDoor;
		}
		Expect(!path.empty() && !partial, "street walk past a house finds a path");
		Expect(!entered, "street walk goes around the house, not through its doors");
		Expect(PathStaysWalkable(path), "street walk never crosses a blocked tile");
	}

	// 3. Into the house: through the north door.
	{
		auto path = g_pathfindingSystem->FindNpcPath({ 105.5f, 0, 94.5f }, { 103.5f, 0, 104.5f }, walker, partial);
		bool usedDoor = false;
		for (auto [x, z] : TilesOnPath(path))
			usedDoor |= (z == 100 && (x == 104 || x == 105));
		Expect(!path.empty() && !partial, "walk into the house finds a path");
		Expect(usedDoor, "walk into the house goes through the north door");
		Expect(!path.empty() && Tx(path.back().x) == 103 && Tx(path.back().z) == 104, "walk into the house ends on the goal tile");
	}

	// 4. Goal on the bed: end beside it, inside the house.
	{
		auto path = g_pathfindingSystem->FindNpcPath({ 105.5f, 0, 94.5f }, { 108.5f, 0, 106.5f }, walker, partial);
		Expect(!path.empty(), "walk to a bed finds a path");
		if (!path.empty())
		{
			const int ex = Tx(path.back().x);
			const int ez = Tx(path.back().z);
			const bool onBed = ex >= 107 && ex <= 108 && ez >= 104 && ez <= 106;
			Expect(!onBed, "walk to a bed does not end on the bed");
			Expect(g_pathfindingSystem->GetRoofGroupAt(ex, ez) == 0, "walk to a bed ends inside the bed's house");
		}
	}

	// 5. A cow cannot get in through closed doors.
	{
		auto path = g_pathfindingSystem->FindNpcPath({ 105.5f, 0, 94.5f }, { 103.5f, 0, 104.5f }, cowWalker, partial);
		Expect(path.empty(), "a cow finds no way into a house with closed doors");
	}

	// 6. Locked doors are walls.
	{
		SetDoorsLocked(true);
		auto path = g_pathfindingSystem->FindNpcPath({ 105.5f, 0, 94.5f }, { 103.5f, 0, 104.5f }, walker, partial);
		Expect(path.empty(), "nobody is routed through locked doors");
		SetDoorsLocked(false);
	}

	// 7. A wall with one gap: the path uses the gap and never cuts a corner.
	{
		for (int z = 300; z <= 340; ++z)
		{
			if (z != 320)
				Place(kWall, 0, 300, z);
		}
		g_pathfindingSystem->PopulateGroundCostMap();
		auto path = g_pathfindingSystem->FindNpcPath({ 290.5f, 0, 305.5f }, { 310.5f, 0, 335.5f }, walker, partial);
		bool usedGap = false;
		for (auto [x, z] : TilesOnPath(path))
			usedGap |= (x == 300 && z == 320);
		Expect(!path.empty() && usedGap, "path through a wall uses its only gap");
		Expect(PathStaysWalkable(path), "path through a wall gap never clips the wall");
		Expect(path.size() <= 6, "straightened path is a handful of waypoints (" + std::to_string(path.size()) + ")");
	}

	// 8. A long walk across open country comes back in legs that reach the goal.
	{
		Vector3 pos{ 400.5f, 0, 400.5f };
		const Vector3 goal{ 2400.5f, 0, 1900.5f };
		int legs = 0;
		double worstMs = 0.0;
		double totalMs = 0.0;
		bool reached = false;
		while (legs < 30)
		{
			const auto t0 = std::chrono::steady_clock::now();
			auto path = g_pathfindingSystem->FindNpcPath(pos, goal, walker, partial);
			const double ms = std::chrono::duration<double, std::milli>(
				std::chrono::steady_clock::now() - t0).count();
			worstMs = std::max(worstMs, ms);
			totalMs += ms;
			++legs;
			if (path.empty())
				break;
			pos = path.back();
			if (!partial)
			{
				reached = Tx(pos.x) == Tx(goal.x) && Tx(pos.z) == Tx(goal.z);
				break;
			}
		}
		Expect(reached, "2,500-tile walk reaches its goal in " + std::to_string(legs) + " legs");
		std::cout << "      long walk: " << totalMs << " ms total, worst leg " << worstMs << " ms\n";
	}


	// ---------------------------------------------------------------------
	// Party follow formation

	using namespace PartyFormation;

	// 9. The slot table is the original's: Avatar, then rows of 2, 3 and 2,
	//    two tiles apart, and it turns with the party.
	{
		int rowCount[4] = { 0, 0, 0, 0 };
		bool spacedOk = true;
		for (int i = 1; i < 8; ++i)
		{
			int dx = 0;
			int dz = 0;
			GetSlotOffset(8, i, 0, dx, dz);
			const int row = GetSlotRow(8, i);
			if (row >= 1 && row <= 3)
				++rowCount[row];
			spacedOk &= (dz == row * 2);
		}
		Expect(rowCount[1] == 2 && rowCount[2] == 3 && rowCount[3] == 2, "full party forms rows of 2, 3 and 2");
		Expect(spacedOk, "formation rows are two tiles apart, behind the Avatar");

		int dx = 0;
		int dz = 0;
		GetSlotOffset(8, 3, 2, dx, dz);
		Expect(dx == -4 && dz == 0, "facing east, the middle of row 2 is four tiles west of the Avatar");
		GetSlotOffset(8, 1, 2, dx, dz);
		Expect(dx == -2 && dz == -2, "facing east, member 1 is behind on the Avatar's left (north)");
	}

	// 10. The formation turns in quarter turns and ignores small wobbles.
	{
		Expect(UpdateFacing(0, 1) == 0, "a 45-degree change of heading does not turn the formation");
		Expect(UpdateFacing(0, 2) == 2, "a 90-degree change turns it a quarter");
		Expect(UpdateFacing(0, 3) == 4 && UpdateFacing(0, 4) == 4, "a 135..180-degree change turns it round");
		Expect(UpdateFacing(2, -1) == 2, "standing still keeps the formation's facing");
	}

	U7Object* follower = MakeWalker(kWalkerShape);

	// 11. Crossing a 1-wide bridge: every follower gets a spot on the deck or
	//     the bank, none in the river, none ahead of the Avatar, and A* can
	//     walk each one there from the west bank.
	{
		float y = 0.0f;
		Expect(g_pathfindingSystem->FindStandHeight(203, 210, 1.0f, nullptr, y) && std::fabs(y - 1.0f) < 0.01f,
			"bridge deck is standable at lift 1");
		Expect(!g_pathfindingSystem->FindStandHeight(203, 209, 1.0f, nullptr, y), "river beside the bridge is not");

		ReachMap reach;
		reach.Build(*g_pathfindingSystem, 203, 210, 1.0f, 8, nullptr);
		int steps = 0;
		Expect(!reach.Get(201, 208, y, steps), "river tiles are not reachable from the deck");
		Expect(reach.Get(199, 210, y, steps) && steps == 4, "the bridge's west end is four steps from mid-deck");

		AvatarTrail trail;
		for (int x = 190; x <= 203; ++x)
			trail.Record(Vector3{ x + 0.5f, x >= 199 ? 1.0f : 0.0f, 210.5f });
		Expect(trail.RecentHeading(3) == 2, "trail reads as walking east");

		auto goals = AssignGoals(*g_pathfindingSystem, reach, trail, 203, 210, 2, 8);
		int valid = 0;
		bool inRiver = false;
		bool ahead = false;
		bool distinct = true;
		bool allReached = true;
		for (int i = 1; i < 8; ++i)
		{
			if (!goals[i].valid)
				continue;
			++valid;
			const int gx = Tx(goals[i].pos.x);
			const int gz = Tx(goals[i].pos.z);
			inRiver |= IsRiverTile(gx, gz);
			ahead |= gx > 203;
			for (int j = 1; j < i; ++j)
			{
				if (goals[j].valid && Tx(goals[j].pos.x) == gx && Tx(goals[j].pos.z) == gz)
					distinct = false;
			}
			auto path = g_pathfindingSystem->FindPath({ 190.5f, 0.0f, 210.5f }, goals[i].pos, follower, true,
				PathCallerTag::AvatarParty);
			bool crossedWater = false;
			for (auto [x, z] : TilesOnPath(path))
				crossedWater |= IsRiverTile(x, z);
			const bool reached = !path.empty() && Tx(path.back().x) == gx && Tx(path.back().z) == gz &&
				std::fabs(path.back().y - goals[i].pos.y) < 0.1f;
			if (!reached || crossedWater)
			{
				allReached = false;
				std::cout << "      member " << i << " goal (" << gx << "," << goals[i].pos.y << "," << gz
					<< ") path " << path.size() << " waypoints, water " << crossedWater << '\n';
			}
		}
		Expect(valid == 7, "all seven followers get a spot while the Avatar is mid-bridge (" + std::to_string(valid) + ")");
		for (int i = 1; i < 8; ++i)
		{
			if (goals[i].valid && Tx(goals[i].pos.z) == 210 && Tx(goals[i].pos.x) >= 200 && Tx(goals[i].pos.x) <= 206)
				inRiver |= goals[i].pos.y < 0.5f;
		}
		Expect(!inRiver, "no follower is sent into the river");
		Expect(!ahead, "no follower is sent ahead of the Avatar");
		Expect(distinct, "no two followers share a spot");
		Expect(allReached, "A* walks every follower to its spot without touching the river");
	}

	// 11b. Just off the bridge's east end: the followers still crossing are on
	//      the deck, at deck height, and nobody is put under it.
	{
		ReachMap reach;
		reach.Build(*g_pathfindingSystem, 210, 210, 0.0f, 8, nullptr);
		AvatarTrail trail;
		for (int x = 190; x <= 210; ++x)
			trail.Record(Vector3{ x + 0.5f, (x >= 199 && x <= 207) ? 1.0f : 0.0f, 210.5f });
		auto goals = AssignGoals(*g_pathfindingSystem, reach, trail, 210, 210, 2, 8);
		bool underDeck = false;
		bool inRiver = false;
		int valid = 0;
		for (int i = 1; i < 8; ++i)
		{
			if (!goals[i].valid)
				continue;
			++valid;
			const int gx = Tx(goals[i].pos.x);
			const int gz = Tx(goals[i].pos.z);
			inRiver |= IsRiverTile(gx, gz);
			if (gz == 210 && gx >= 199 && gx <= 207)
				underDeck |= goals[i].pos.y < 0.5f;
		}
		Expect(valid == 7, "all seven followers get a spot just past the bridge (" + std::to_string(valid) + ")");
		Expect(!inRiver && !underDeck, "followers still on the bridge stand on the deck, not in or under it");
	}

	// 12. One-tile posts standing exactly on slots: followers take the
	//     nearest open tile instead, and nobody is sent onto a post.
	{
		int dx = 0;
		int dz = 0;
		std::vector<std::pair<int, int>> posts;
		for (int i = 1; i <= 3; ++i)
		{
			GetSlotOffset(8, i, 0, dx, dz);
			Place(kPost, 0, 500 + dx, 500 + dz);
			posts.emplace_back(500 + dx, 500 + dz);
		}
		g_pathfindingSystem->PopulateGroundCostMap();

		ReachMap reach;
		reach.Build(*g_pathfindingSystem, 500, 500, 0.0f, 8, nullptr);
		AvatarTrail trail;
		auto goals = AssignGoals(*g_pathfindingSystem, reach, trail, 500, 500, 0, 8);
		bool allValid = true;
		bool onPost = false;
		bool nearSlot = true;
		for (int i = 1; i < 8; ++i)
		{
			allValid &= goals[i].valid;
			if (!goals[i].valid)
				continue;
			const int gx = Tx(goals[i].pos.x);
			const int gz = Tx(goals[i].pos.z);
			for (auto [px, pz] : posts)
				onPost |= (gx == px && gz == pz);
			GetSlotOffset(8, i, 0, dx, dz);
			nearSlot &= std::max(std::abs(gx - (500 + dx)), std::abs(gz - (500 + dz))) <= 2;
		}
		Expect(allValid, "every follower gets a spot with posts on three slots");
		Expect(!onPost, "nobody is sent onto a post");
		Expect(nearSlot, "displaced followers stay within two tiles of their slot");

		// A follower pinned beside a post walks round it to its spot.
		auto path = g_pathfindingSystem->FindPath({ 500.5f, 0.0f, 507.5f }, goals[3].pos, follower, true,
			PathCallerTag::AvatarParty);
		Expect(!path.empty() && PathStaysWalkable(path), "a follower behind a post paths round it");
	}

	// 13. Walking east along the outside of the house's north wall: nobody is
	//     put inside the house, even though the right-hand slots are in there.
	{
		ReachMap reach;
		reach.Build(*g_pathfindingSystem, 103, 99, 0.0f, 8, nullptr);
		AvatarTrail trail;
		auto goals = AssignGoals(*g_pathfindingSystem, reach, trail, 103, 99, 2, 8);
		bool inside = false;
		int valid = 0;
		for (int i = 1; i < 8; ++i)
		{
			if (!goals[i].valid)
				continue;
			++valid;
			inside |= g_pathfindingSystem->GetRoofGroupAt(Tx(goals[i].pos.x), Tx(goals[i].pos.z)) == 0;
		}
		Expect(!inside, "no follower is sent into a house the Avatar is walking past");
		Expect(valid == 7, "all seven followers still get a spot outside (" + std::to_string(valid) + ")");
	}

	// 14. The trail: one point per tile, a teleport starts a new one.
	{
		AvatarTrail trail;
		trail.Record({ 10.2f, 0.0f, 10.2f });
		trail.Record({ 10.8f, 0.0f, 10.4f });
		trail.Record({ 11.3f, 0.0f, 10.4f });
		Expect(trail.Points().size() == 2, "trail records each tile once");
		trail.Record({ 40.5f, 0.0f, 40.5f });
		Expect(trail.Points().size() == 1, "a long jump starts a new trail");
	}

	std::cout << (s_failures == 0 ? "All pathfinding tests passed\n" : "Pathfinding tests FAILED\n");
	return s_failures == 0 ? 0 : 1;
}
