///////////////////////////////////////////////////////////////////////////
//
// Name:     PathfindingTests.cpp
// Purpose:  NPC path planner contract tests on a small synthetic town:
//           walls, a house with two doors, a bed, and a long open walk.
//           No window, assets or game data needed.
//
///////////////////////////////////////////////////////////////////////////

#include "PathfindingSystem.h"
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

	MonsterData cow{};
	cow.m_shape = kCowShape;
	cow.m_intelligence = 2;
	g_monsterData.push_back(cow);

	g_pathfindingSystem = std::make_unique<PathfindingSystem>();
	BuildHouse();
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

	std::cout << (s_failures == 0 ? "All pathfinding tests passed\n" : "Pathfinding tests FAILED\n");
	return s_failures == 0 ? 0 : 1;
}
