#include "PathfindingSystem.h"
#include "U7Globals.h"
#include "U7Object.h"
#include "ShapeData.h"
#include "PerfTelemetry.h"
#include "Geist/Logging.h"
#include "rlgl.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <sstream>
#include <cstdint>
#include <unordered_set>
#include <deque>   // added for stable node storage
#include <shared_mutex>

// ============================================================================
// Hostile-unit blocking helpers
// ============================================================================

static bool IsPartyMemberUnit(const U7Object* unit)
{
	return unit
		&& unit->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC
		&& g_Player
		&& g_Player->NPCIDInParty(unit->m_NPCID);
}

static bool IsPathfindingAgentUnit(const U7Object* unit)
{
	return unit
		&& (unit->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC
			|| unit->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_MONSTER)
		&& unit->m_hp > 0.0f
		&& !unit->m_isContained;
}

bool PathfindingSystem::AreUnitsHostile(const U7Object* agent, const U7Object* other)
{
	if (!IsPathfindingAgentUnit(agent) || !IsPathfindingAgentUnit(other))
		return false;

	if (agent->m_ID == other->m_ID)
		return false;

	bool agentParty = IsPartyMemberUnit(agent);
	bool otherParty = IsPartyMemberUnit(other);

	// Party members are not hostile to each other, so the body box does not
	// block them. They still cannot share a feet tile (AnotherUnitClaimsFeetTile).
	if (agentParty && otherParty)
		return false;

	// Team 2 (Swarm insects, etc.): anyone may walk through them, and they
	// may pass through party and hostiles (small flying pests).
	if (agent->m_Team == 2 || other->m_Team == 2)
		return false;

	// Party vs hostile team, and vice versa
	if (agentParty && other->m_Team == 1)
		return true;
	if (otherParty && agent->m_Team == 1)
		return true;

	return false;
}

static bool UnitOccupiesTileAtHeight(const U7Object* unit, int worldX, int worldZ, float agentBaseY)
{
	if (!unit)
		return false;

	const BoundingBox& bbox = unit->m_boundingBox;
	int minTileX = (int)floor(bbox.min.x);
	int maxTileX = (int)floor(bbox.max.x);
	int minTileZ = (int)floor(bbox.min.z);
	int maxTileZ = (int)floor(bbox.max.z);

	if (worldX < minTileX || worldX > maxTileX || worldZ < minTileZ || worldZ > maxTileZ)
		return false;

	if (fabs(unit->m_Pos.y - agentBaseY) > (MAX_CLIMBABLE_HEIGHT + 0.5f))
		return false;

	return true;
}

// Knocked-out or slept, still alive. Corpses are not in this set.
static bool IsLivingDownedUnit(const U7Object* unit)
{
	if (!unit || unit->m_isContained)
		return false;
	if (unit->m_UnitType != U7Object::UnitTypes::UNIT_TYPE_NPC
		&& unit->m_UnitType != U7Object::UnitTypes::UNIT_TYPE_MONSTER)
	{
		return false;
	}
	if (const_cast<U7Object*>(unit)->GetIsDead() || unit->IsDeathStatus())
		return false;
	if (unit->IsKnockedOut())
		return true;
	return (unit->m_flags & kObjFlagAsleep) != 0;
}

// Party vs team-1, same as AreUnitsHostile, but hp may already be 0.
static bool DownedEnemyBlocksAgent(const U7Object* agent, const U7Object* other)
{
	if (!agent || !other || agent->m_ID == other->m_ID)
		return false;
	if (!IsLivingDownedUnit(other))
		return false;
	if (agent->m_Team == 2 || other->m_Team == 2)
		return false;

	const bool agentParty = IsPartyMemberUnit(agent);
	const bool otherParty = IsPartyMemberUnit(other);
	if (agentParty && otherParty)
		return false;
	if (agentParty && other->m_Team == 1)
		return true;
	if (otherParty && agent->m_Team == 1)
		return true;
	return false;
}

// Tiles the centered lie quad actually covers. A max that lands on a tile
// edge does not claim the next tile, so the blocked set matches the sprite.
static bool DownedFlatOverlapsTile(const U7Object* unit, int worldX, int worldZ, float agentBaseY)
{
	if (!unit)
		return false;
	if (std::fabs(unit->m_Pos.y - agentBaseY) > (MAX_CLIMBABLE_HEIGHT + 0.5f))
		return false;

	const BoundingBox& bbox = unit->m_boundingBox;
	if (bbox.max.x <= static_cast<float>(worldX) || bbox.min.x >= static_cast<float>(worldX + 1))
		return false;
	if (bbox.max.z <= static_cast<float>(worldZ) || bbox.min.z >= static_cast<float>(worldZ + 1))
		return false;
	return true;
}

static bool UnitFeetOnTile(const U7Object* unit, int worldX, int worldZ, float agentBaseY)
{
	if (!unit)
		return false;
	if (std::fabs(unit->m_Pos.y - agentBaseY) > (MAX_CLIMBABLE_HEIGHT + 0.5f))
		return false;
	const int tileX = static_cast<int>(std::floor(unit->m_Pos.x));
	const int tileZ = static_cast<int>(std::floor(unit->m_Pos.z));
	return worldX == tileX && worldZ == tileZ;
}

// Feet tile plus the centered lie quad. Same test IsTileBlockedByHostileUnit uses.
static bool DownedUnitCoversTile(const U7Object* unit, int worldX, int worldZ, float agentBaseY)
{
	return UnitFeetOnTile(unit, worldX, worldZ, agentBaseY)
		|| DownedFlatOverlapsTile(unit, worldX, worldZ, agentBaseY);
}

// Already standing in this body's footprint. The lie quad often covers the
// tile under a neighbor's feet and the tiles around it, which used to leave
// no legal step. That body does not block the unit who is already on it.
static bool AgentStandsOnDownedUnit(const U7Object* agent, const U7Object* downed)
{
	if (!agent || !downed)
		return false;
	const int tileX = static_cast<int>(std::floor(agent->m_Pos.x));
	const int tileZ = static_cast<int>(std::floor(agent->m_Pos.z));
	return DownedUnitCoversTile(downed, tileX, tileZ, agent->m_Pos.y);
}

// Sitting in a chair or lying in a bed. Nobody walks through them: the
// furniture under them would go with them.
static bool IsSeatedUnit(const U7Object* unit)
{
	return unit && unit->GetFurnitureObjectId() >= 0 && !unit->m_isMoving
		&& (unit->IsSittingPose() || unit->IsSleepingPose());
}

// One square per living character. Feet only: a centered body straddles the
// next tile, and allies still need to stand on the squares around a foe.
// Team 2 stays pass-through. Downed bodies stay on DownedEnemyBlocksAgent.
static bool AnotherUnitClaimsFeetTile(const U7Object* other, int worldX, int worldZ,
	float agentBaseY, const U7Object* agent, bool forStopping)
{
	if (!agent || !other || agent->m_ID == other->m_ID)
		return false;
	if (agent->m_Team == 2 || other->m_Team == 2)
		return false;
	// Teammates walk through each other; they only can't end up on one tile.
	// The Avatar is steered tile by tile, so any step could be where it stops:
	// it doesn't walk through other NPCs (it would land on their tile and shove
	// them aside). Party members are the exception, so the Avatar can never be
	// boxed in by its own party.
	// Someone seated is solid to everyone (bar the Avatar's own party, as above).
	const bool agentIsAvatar = g_Player && g_Player->GetAvatarObject() == agent;
	const bool otherInParty = g_Player && other->m_NPCID >= 0 && g_Player->NPCIDInParty(other->m_NPCID);
	const bool seated = IsSeatedUnit(other) && !(agentIsAvatar && otherInParty);
	if (!forStopping && !seated && (!agentIsAvatar || otherInParty) && agent->m_Team == other->m_Team)
		return false;
	if (!IsPathfindingAgentUnit(other))
		return false;
	if (IsLivingDownedUnit(other))
		return false;
	return UnitFeetOnTile(other, worldX, worldZ, agentBaseY);
}

static bool TileClaimedByOtherFeet(int worldX, int worldZ, float agentBaseY, const U7Object* agent,
	bool forStopping)
{
	if (!agent)
		return false;

	const int chunkX = worldX / 16;
	const int chunkZ = worldZ / 16;

	extern std::shared_mutex g_chunkMapMutex;
	std::shared_lock lock(g_chunkMapMutex);

	for (int dz = -1; dz <= 1; ++dz)
	{
		for (int dx = -1; dx <= 1; ++dx)
		{
			const int cx = chunkX + dx;
			const int cz = chunkZ + dz;
			if (cx < 0 || cx >= 192 || cz < 0 || cz >= 192)
				continue;

			for (U7Object* obj : g_chunkObjectMap[cx][cz])
			{
				if (AnotherUnitClaimsFeetTile(obj, worldX, worldZ, agentBaseY, agent, forStopping))
					return true;
			}
		}
	}
	return false;
}

static bool IsTileBlockedByHostileUnit(int worldX, int worldZ, float agentBaseY, const U7Object* agent)
{
	if (!agent)
		return false;

	int chunkX = worldX / 16;
	int chunkZ = worldZ / 16;

	extern std::shared_mutex g_chunkMapMutex;
	std::shared_lock lock(g_chunkMapMutex);

	for (int dz = -1; dz <= 1; ++dz)
	{
		for (int dx = -1; dx <= 1; ++dx)
		{
			int cx = chunkX + dx;
			int cz = chunkZ + dz;
			if (cx < 0 || cx >= 192 || cz < 0 || cz >= 192)
				continue;

			for (U7Object* obj : g_chunkObjectMap[cx][cz])
			{
				// Block the tiles the centered lie sprite covers, plus the feet tile.
				// True corpses stay out of IsLivingDownedUnit, so they stay walkable.
				// A unit already standing on this body can still walk off it.
				if (DownedEnemyBlocksAgent(agent, obj)
					&& DownedUnitCoversTile(obj, worldX, worldZ, agentBaseY)
					&& !AgentStandsOnDownedUnit(agent, obj))
				{
					return true;
				}

				// Walkability is a pass-through test: teammates don't block here.
				// Stopping on a tile is checked with IsTileOccupiedByAnotherUnit(..., true).
				if (AnotherUnitClaimsFeetTile(obj, worldX, worldZ, agentBaseY, agent, false))
					return true;

				if (!IsPathfindingAgentUnit(obj))
					continue;

				if (!PathfindingSystem::AreUnitsHostile(agent, obj))
					continue;

				if (UnitOccupiesTileAtHeight(obj, worldX, worldZ, agentBaseY))
					return true;
			}
		}
	}

	return false;
}

bool PathfindingSystem::IsTileOccupiedByAnotherUnit(int worldX, int worldZ, float agentBaseY,
	const U7Object* agent, bool forStopping) const
{
	return TileClaimedByOtherFeet(worldX, worldZ, agentBaseY, agent, forStopping);
}

bool PathfindingSystem::IsTileHeldBySeatedUnit(int worldX, int worldZ, float agentBaseY,
	const U7Object* agent) const
{
	if (!agent)
		return false;
	extern std::shared_mutex g_chunkMapMutex;
	std::shared_lock lock(g_chunkMapMutex);
	for (int dz = -1; dz <= 1; ++dz)
	{
		for (int dx = -1; dx <= 1; ++dx)
		{
			const int cx = worldX / 16 + dx;
			const int cz = worldZ / 16 + dz;
			if (cx < 0 || cx >= 192 || cz < 0 || cz >= 192)
				continue;
			for (U7Object* obj : g_chunkObjectMap[cx][cz])
			{
				if (obj && obj != agent && IsSeatedUnit(obj) && IsPathfindingAgentUnit(obj)
					&& UnitFeetOnTile(obj, worldX, worldZ, agentBaseY))
					return true;
			}
		}
	}
	return false;
}

U7Object* PathfindingSystem::FindTileHolder(int worldX, int worldZ, float agentBaseY,
	const U7Object* agent) const
{
	if (!agent)
		return nullptr;

	const int chunkX = worldX / 16;
	const int chunkZ = worldZ / 16;

	extern std::shared_mutex g_chunkMapMutex;
	std::shared_lock lock(g_chunkMapMutex);

	U7Object* best = nullptr;
	for (int dz = -1; dz <= 1; ++dz)
	{
		for (int dx = -1; dx <= 1; ++dx)
		{
			const int cx = chunkX + dx;
			const int cz = chunkZ + dz;
			if (cx < 0 || cx >= 192 || cz < 0 || cz >= 192)
				continue;

			for (U7Object* obj : g_chunkObjectMap[cx][cz])
			{
				if (!AnotherUnitClaimsFeetTile(obj, worldX, worldZ, agentBaseY, agent, true))
					continue;
				// Walking through on the way somewhere else: not a holder.
				const bool passing = obj->m_isMoving
					&& ((int)std::floor(obj->m_Dest.x) != worldX || (int)std::floor(obj->m_Dest.z) != worldZ);
				if (passing)
					continue;
				if (!best || obj->m_tileEnteredTime < best->m_tileEnteredTime
					|| (obj->m_tileEnteredTime == best->m_tileEnteredTime && obj->m_ID < best->m_ID))
					best = obj;
			}
		}
	}
	return best;
}

// ============================================================================
// PathfindingGrid Implementation
// ============================================================================

bool PathfindingSystem::EvaluateTileWalkable(int worldX, int worldZ, float agentBaseY, const U7Object* agent) const
{
	return CheckTileWalkable(worldX, worldZ, agentBaseY, agent);
}

bool PathfindingSystem::IsPositionWalkable(int worldX, int worldZ, float agentBaseY, const U7Object* agent) const
{
	// Ground-level: reject impassable terrain from the cost map early.
	// Terrain walkable still requires a live object check (walls, etc. are not baked).
	if (agentBaseY <= 0.05f && m_groundCostValid)
	{
		if (!IsGroundTerrainWalkable(worldX, worldZ))
		{
			// Still allow openable door tiles on otherwise-impassable terrain.
			auto overlapping = GetOverlappingObjects(worldX, worldZ);
			for (const auto& ov : overlapping)
			{
				if (ov.obj && ov.obj->m_objectData && ov.obj->m_objectData->m_isDoor)
					return CheckTileWalkable(worldX, worldZ, agentBaseY, agent);
			}
			return false;
		}
	}

	return CheckTileWalkable(worldX, worldZ, agentBaseY, agent);
}

std::vector<PathfindingSystem::OverlappingObject> PathfindingSystem::GetOverlappingObjects(int worldX, int worldZ) const
{
	std::vector<OverlappingObject> result;

	int chunkX = worldX / 16;
	int chunkZ = worldZ / 16;

	// Check this chunk and neighbors
	for (int dz = -1; dz <= 1; dz++)
	{
		for (int dx = -1; dx <= 1; dx++)
		{
			int cx = chunkX + dx;
			int cz = chunkZ + dz;

			if (cx < 0 || cx >= 192 || cz < 0 || cz >= 192)
				continue;

			for (U7Object* obj : g_chunkObjectMap[cx][cz])
			{
				if (!obj || !obj->m_objectData || !obj->m_shapeData)
					continue;
				if (const_cast<U7Object*>(obj)->GetIsDead())
					continue;
				if (obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC ||
				    obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_MONSTER)
					continue;
				if (obj->m_isContained)
					continue;
				if (obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_EGG)
					continue;

				// Logical TFA footprint (SE-origin): same convention as doors/roofs.
				// Draw AABBs over-cover tiles for iso art and block 1-tile corridors.
				const int w = std::max(1, static_cast<int>(obj->m_objectData->m_width));
				const int d = std::max(1, static_cast<int>(obj->m_objectData->m_depth));
				const int maxTileX = static_cast<int>(std::floor(obj->m_Pos.x));
				const int maxTileZ = static_cast<int>(std::floor(obj->m_Pos.z));
				const int minTileX = maxTileX - w + 1;
				const int minTileZ = maxTileZ - d + 1;

				if (worldX < minTileX || worldX > maxTileX || worldZ < minTileZ || worldZ > maxTileZ)
					continue;

				OverlappingObject ovObj;
				ovObj.obj = obj;
				ovObj.tileX = minTileX;
				ovObj.tileZ = minTileZ;
				ovObj.width = w;
				ovObj.depth = d;
				result.push_back(ovObj);
			}
		}
	}

	return result;
}

// Helper: Check if a shape ID is a walkable surface (floors, bridges, stairs)
bool PathfindingSystem::IsWalkableSurface(int shapeID)
{
	// Bridge/floor pieces: 367-370
	if (shapeID >= 367 && shapeID <= 370)
		return true;

	// Additional floor shapes//floor-roof 
	if (shapeID == 1014)
		return true;

	// Stairs: 426-430
	if (shapeID >= 426 && shapeID <= 430)
		return true;

	if (shapeID == 150)//gangplank
		return true;

	if (shapeID >= 186 && shapeID <= 193)//carpet, rug, floor, fortress
		return true;

	if (shapeID == 257)//fortress gateway top
		return true;

	// Not 290/291 (closed shutters, set in walls), 310-317 (tree, trophy,
	// futon, stump, weeds, fallen tree, rock, ghost) or 341-344 (rock,
	// boulders and a 5-high wall piece): those were listed here as floors by
	// mistake, which made them walk-through for every character.
	if (shapeID == 292) // seat
		return true;

	if (shapeID == 368)//floor
		return true;

	if (shapeID >= 385 && shapeID <= 387)//stairs
		return true;

	// Delta only. Not 607 "path": an invisible 1-lift route marker, not a
	// floor; as a surface its top let the steered Avatar hop up onto it.
	// (Not 608/609 either: sword, shield.)
	if (shapeID == 610) // delta
		return true;

	if (shapeID >= 973 && shapeID <= 974)//stairs
		return true;

	if (shapeID == 415)//garbage
		return true;

	if (shapeID == 260)//fortress
		return true;

	if (shapeID == 263)//fortress
		return true;

	if (shapeID == 352)//fortress
		return true;

	if (shapeID == 483)//rug
		return true;

	if (shapeID == 700)//deck
		return true;

	if (shapeID == 750)//carpet
		return true;

	if (shapeID == 758)//carpet
		return true;

	if (shapeID == 870)//drawbridge
		return true;

	if (shapeID == 873)//chair
		return true;

	if (shapeID == 897)//seat
		return true;

	if (shapeID == 804)//crate
		return true;

	// Teleport / dungeon platform (CSV climbable) — stand on it to use.
	if (shapeID == 233)
		return true;

	if (shapeID == 962)
		return true;

	return false;
}

bool PathfindingSystem::IsPassThroughObject(int shapeID)
{
	// Curtains (and similar soft props): walk through; do not block or act as floors.
	// Previously excluded entirely from GetOverlappingObjects.
	return shapeID == 657 || shapeID == 678;
}

bool PathfindingSystem::IsNonBlockingWalkSurface(int shapeID)
{
	// Crates / platforms: standable tops with solid sides — still block volume.
	if (shapeID == 804 || shapeID == 233)
		return false;
	// Pass-through handled separately.
	if (IsPassThroughObject(shapeID))
		return false;
	return IsWalkableSurface(shapeID);
}

float PathfindingSystem::GetObjectSurfaceY(const U7Object* obj)
{
	if (!obj || !obj->m_objectData)
		return obj ? obj->m_Pos.y : 0.0f;

	// Exult: standing lift = object_lift + 3d_height
	// (Chunk_cache::is_blocked → get_highest_blocked(lift) + 1).
	// Roofs/flats are *drawn* as a plane at m_Pos.y, but gameplay lift still
	// includes TFA height (roofs are height 1 → stand one above placement).
	// Returning placement Y alone left the Avatar one lift low vs Exult, so
	// same-lift eggs on roofs (e.g. Trinsic blacksmith at lift 6) never fired.
	return obj->m_Pos.y + obj->m_objectData->m_height;
}

bool PathfindingSystem::IsStandableObjectTop(const U7Object* obj)
{
	if (!obj || !obj->m_objectData || !obj->m_shapeData)
		return false;
	// GetIsDead is non-const on Unit; safe read for path queries.
	if (const_cast<U7Object*>(obj)->GetIsDead() || obj->m_isContained)
		return false;
	if (obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_EGG ||
	    obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC ||
	    obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_MONSTER)
		return false;
	// Doors are not floors (hinge/block handled separately).
	if (obj->m_objectData->m_isDoor)
		return false;

	const int shapeID = obj->m_shapeData->GetShape();

	// Curtains etc. are not floors.
	if (IsPassThroughObject(shapeID))
		return false;

	// Roofs are always standable (chimney climb / roof walk) at any lift.
	if (IsRoofShape(shapeID))
		return true;

	// Absurd heights only:
	if (obj->m_Pos.y > 32.0f)
		return false;

	// Explicit floors / stairs / crates / chairs / … (allowlist only).
	// Do NOT treat every short not-walkable solid as a climbable top — that made
	// height-1 walls/fences into "crates", so A* walked onto them and the F10
	// overlay never painted those tiles red (multi-height skipped the check).
	if (IsWalkableSurface(shapeID))
		return true;

	// object_walkability.csv climbable (2) — e.g. teleport platform 233.
	if (g_pathfindingSystem &&
		g_pathfindingSystem->GetObjectWalkability(shapeID, obj) == OW_CLIMBABLE)
	{
		return true;
	}

	return false;
}

// AABB vs AABB intersection helper (axis-aligned)
// static bool AABBIntersectsAABB(const Vector3& minA, const Vector3& maxA, const Vector3& minB, const Vector3& maxB)
// {
// 	if (maxA.x < minB.x || minA.x > maxB.x) return false;
// 	if (maxA.y < minB.y || minA.y > maxB.y) return false;
// 	if (maxA.z < minB.z || minA.z > maxB.z) return false;
// 	return true;
// }

static std::string DescribeBlockingObject(const U7Object* obj)
{
	if (!obj)
		return "null";
	std::ostringstream oss;
	oss << "id=" << obj->m_ID;
	if (obj->m_shapeData)
		oss << " shape=" << obj->m_shapeData->GetShape();
	if (obj->m_objectData && !obj->m_objectData->m_name.empty())
		oss << " name=\"" << obj->m_objectData->m_name << "\"";
	if (!obj->m_name.empty())
		oss << " label=\"" << obj->m_name << "\"";
	oss << " unit=";
	switch (obj->m_UnitType)
	{
	case U7Object::UnitTypes::UNIT_TYPE_NPC: oss << "NPC"; break;
	case U7Object::UnitTypes::UNIT_TYPE_MONSTER: oss << "MONSTER"; break;
	case U7Object::UnitTypes::UNIT_TYPE_EGG: oss << "EGG"; break;
	default: oss << "OBJ"; break;
	}
	oss << " pos=(" << obj->m_Pos.x << "," << obj->m_Pos.y << "," << obj->m_Pos.z << ")";
	oss << " bbox=[" << obj->m_boundingBox.min.x << ".." << obj->m_boundingBox.max.x
		<< "," << obj->m_boundingBox.min.y << ".." << obj->m_boundingBox.max.y
		<< "," << obj->m_boundingBox.min.z << ".." << obj->m_boundingBox.max.z << "]";
	return oss.str();
}

bool PathfindingSystem::ValidateMove(U7Object* agent, const Vector3& desiredPos, float& outDestH,
	std::string* outRejectReason)
{
	const double t0 = GetTime();
	const int srcX = agent ? (int)floor(agent->m_Pos.x) : 0;
	const int srcZ = agent ? (int)floor(agent->m_Pos.z) : 0;
	const int destXEarly = (int)floor(desiredPos.x);
	const int destZEarly = (int)floor(desiredPos.z);

	auto reject = [&](const std::string& reason) -> bool {
		if (outRejectReason)
			*outRejectReason = reason;
		const double ms = (GetTime() - t0) * 1000.0;
		g_perf.AddMs(g_perf.msValidateMove, g_perf.maxMsValidateMove, ms);
		g_perf.NoteValidateMove(srcX, srcZ, destXEarly, destZEarly, false);
		return false;
	};
	auto accept = [&]() -> bool {
		const double ms = (GetTime() - t0) * 1000.0;
		g_perf.AddMs(g_perf.msValidateMove, g_perf.maxMsValidateMove, ms);
		g_perf.NoteValidateMove(srcX, srcZ, destXEarly, destZEarly, true);
		return true;
	};

	if (!agent) return reject("no agent");

	if (!g_pathfindingSystem)
	{
		outDestH = desiredPos.y;
		return accept();
	}

	PathfindingSystem* sys = g_pathfindingSystem.get();

	int destX = destXEarly;
	int destZ = destZEarly;

	// Bounds check
	if (destX < 0 || destX >= 3072 || destZ < 0 || destZ >= 3072)
		return reject("out of bounds dest=(" + std::to_string(destX) + "," + std::to_string(destZ) + ")");

	// Swimmers (fish, sea serpents) move only over water and stay at its
	// surface: in Exult anything but water blocks them.
	if (agent->m_isSwimming)
	{
		if (!IsWaterTile(destX, destZ))
			return reject("swimmer: not water");
		outDestH = agent->m_Pos.y;
		return accept();
	}

	// Source height (feet)
	float srcH = agent->m_Pos.y;

	// Prefer explicit desired Y (path waypoints carry the target surface).
	auto heights = sys->GetWalkableSurfaceHeights(destX, destZ);
	if (heights.empty())
		heights.push_back(0.0f);

	const float stepLim = MAX_CLIMBABLE_HEIGHT + 0.05f;
	float destH = srcH;
	{
		// Surfaces reachable in one step from current feet.
		std::vector<float> inStep;
		inStep.reserve(heights.size());
		for (float h : heights)
		{
			if (fabsf(h - srcH) <= stepLim)
				inStep.push_back(h);
		}
		if (inStep.empty())
		{
			std::ostringstream oss;
			oss << "no in-step surface srcH=" << srcH << " dest=(" << destX << "," << destZ << ") heights=";
			for (size_t i = 0; i < heights.size(); ++i)
			{
				if (i) oss << ",";
				oss << heights[i];
			}
			return reject(oss.str());
		}

		const float prefer = desiredPos.y;
		// Keyboard/mouse steer usually keeps desired.y == current feet (horizontal intent).
		// Prefer the highest reachable surface so we step *onto* crates/stairs.
		// Pathfinding sets an explicit target Y (differs from feet) — match that instead.
		const bool horizontalIntent = fabsf(prefer - srcH) < 0.25f;

		if (horizontalIntent)
		{
			destH = inStep[0];
			for (float h : inStep)
			{
				if (h > destH)
					destH = h;
			}
		}
		else
		{
			float best = inStep[0];
			float bestD = fabsf(best - prefer);
			for (float h : inStep)
			{
				const float d = fabsf(h - prefer);
				if (d < bestD)
				{
					bestD = d;
					best = h;
				}
			}
			destH = best;
		}
	}

	// Tile must be standable approaching from srcH (any in-step surface).
	// Exception: already standing on this tile — allow intra-tile slides even when
	// the ground-cost map stamped it impassable (oversized TFA footprints). Without
	// this, units placed on a stamped tile can never take a ValidateMove microstep
	// and remain stuck forever.
	if (!sys->IsPositionWalkable(destX, destZ, srcH, agent))
	{
		const bool sameTile = (destX == srcX && destZ == srcZ);
		if (!sameTile)
		{
			std::ostringstream oss;
			oss << "not walkable dest=(" << destX << "," << destZ << ") srcH=" << srcH
				<< " groundCost=" << sys->GetGroundCost(destX, destZ)
				<< " terrainOk=" << (sys->IsGroundTerrainWalkable(destX, destZ) ? "1" : "0");
			if (destZ >= 0 && destZ < (int)g_World.size()
				&& destX >= 0 && destX < (int)g_World[destZ].size())
			{
				const unsigned short shapeframe = g_World[destZ][destX];
				const int shapeID = shapeframe & 0x3ff;
				oss << " terrainShape=" << shapeID
					<< " terrainName=\"" << sys->GetTerrainName(shapeID) << "\"";
			}
			if (IsTileBlockedByHostileUnit(destX, destZ, srcH, agent))
				oss << " hostileOccupant=1";
			return reject(oss.str());
		}
	}

	// Collision detection using chunk object map
	// Slightly smaller than half-tile so entering a crate tile (esp. multi-tile
	// footprints) is not rejected by glancing the solid side before the step-up.
	const float kPlayerRadius = 0.28f;
	const float kPlayerHeight = 1.6f;      // current playerHeight
	const float kSmallObstacleHeight = 0.25f;
	// For climbs, test the body at the *destination* surface only — spanning the
	// full vertical climb made crate AABBs always intersect mid-step.
	const float bodyY = destH;
	Vector3 playerMin = { desiredPos.x - kPlayerRadius, bodyY, desiredPos.z - kPlayerRadius };
	Vector3 playerMax = { desiredPos.x + kPlayerRadius, bodyY + kPlayerHeight, desiredPos.z + kPlayerRadius };

	int chunkX = destX / 16;
	int chunkZ = destZ / 16;
	const float climbEpsilon = 0.05f;

	// Protect chunk map with shared lock if available
	extern std::shared_mutex g_chunkMapMutex;
	std::shared_lock lock(g_chunkMapMutex);

	for (int dz = -1; dz <= 1; ++dz)
	{
		for (int dx = -1; dx <= 1; ++dx)
		{
			int cx = chunkX + dx;
			int cz = chunkZ + dz;
			if (cx < 0 || cx >= 192 || cz < 0 || cz >= 192) continue;

			for (U7Object* obj : g_chunkObjectMap[cx][cz])
			{
				if (!obj) continue;

				// Allow walking through eggs/triggers: they should be interactive but non-blocking.
				if (obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_EGG) continue;

				// Furniture the agent is sitting/sleeping on must not block standing up.
				if (agent && agent->GetFurnitureObjectId() >= 0 &&
					obj->m_ID == agent->GetFurnitureObjectId())
				{
					continue;
				}

				if (obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC
					|| obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_MONSTER)
				{
					// Corpses / despawned units do not block movement.
					if (const_cast<U7Object*>(obj)->GetIsDead() || obj->IsDeathStatus())
						continue;
					if (!PathfindingSystem::AreUnitsHostile(agent, obj))
						continue;
					// Hostile unit — fall through to collision checks below
				}

				if (!obj->m_shapeData) continue;
				if (obj->m_isContained) continue; // skip items in containers

				// XZ from draw bbox; vertical from TFA. Iso art bboxes often tower
				// through upper floors/roofs and would block roof-walk over walls.
				Vector3 minObj = obj->m_boundingBox.min;
				Vector3 maxObj = obj->m_boundingBox.max;

				const float eps = 0.02f;
				minObj.x -= eps; minObj.z -= eps;
				maxObj.x += eps; maxObj.z += eps;

				float logicalBottom = minObj.y;
				float logicalTop = maxObj.y;
				if (obj->m_objectData)
				{
					logicalBottom = obj->m_Pos.y;
					logicalTop = GetObjectSurfaceY(obj);
				}
				minObj.y = logicalBottom - eps;
				maxObj.y = logicalTop + eps;

				// Already above this solid (roof over walls, upper floor, etc.)
				if (bodyY >= logicalTop - climbEpsilon)
					continue;

				// Quick reject if AABBs don't overlap
				if (!CheckCollisionBoxes({playerMin, playerMax}, {minObj, maxObj}))
					continue;

				// Now we have overlap — decide whether it should block movement
				float objBottom = minObj.y;
				float objTop = maxObj.y;
				int shapeID = obj->m_shapeData->GetShape();
				float walkableTop = logicalTop;

				// Spell missiles fly through solids for now (handled by projectile update).
				if (obj->m_isProjectile)
					continue;

				const bool isDoor = obj->m_objectData && obj->m_objectData->m_isDoor;
				const bool isLockedDoor = isDoor && obj->IsLocked();

				// 1) ignore very small ground clutter early
				float objHeight = objTop - objBottom;
				if (objHeight > 0.0f && objHeight < kSmallObstacleHeight)
				{
					if (!isDoor)
					{
						continue;
					}

					// Locked doors stay solid even when the AABB is thin.
					if (!isLockedDoor)
					{
						float footprintX = maxObj.x - minObj.x;
						float footprintZ = maxObj.z - minObj.z;
						if (footprintX < 1.0f && footprintZ < 1.0f)
							continue;
					}
				}

				// 2) Unlocked doors: never block stepping — closed ones sit in the
				// doorway and open on contact (TryOpenDoorAtCurrentPosition).
				// Locked doors stay solid so WASD cannot walk through; click-path
				// still plans through CheckTileWalkable and bumps at the door.
				if (isDoor && !isLockedDoor)
					continue;

				// Open/sunk barriers listed as walkable in object_walkability.csv
				// (metal wall 876 closed → 935 open) must not keep blocking.
				// Door shapes are OW_DOOR in the CSV — do not let that override a lock.
				{
					const ObjectWalkability walk = sys->GetObjectWalkability(shapeID, obj);
					if ((walk == OW_WALKABLE || walk == OW_DOOR) && !isLockedDoor)
						continue;
				}

				// Fully sunk into the floor: top at/below destination feet.
				if (PathfindingSystem::GetObjectSurfaceY(obj) <= destH + 0.05f &&
					obj->m_Pos.y < destH - 0.05f)
				{
					continue;
				}

				// Curtains / soft props: always passable.
				if (IsPassThroughObject(shapeID))
					continue;

				// Floors, stairs, rugs, bridges: never block the body (only provide surfaces).
				// Crates are walkable surfaces but still have solid sides — handled below.
				if (IsNonBlockingWalkSurface(shapeID))
					continue;

				// 3) ignore ceilings / upper floors above the body at dest height
				if (objBottom >= (bodyY + kPlayerHeight))
				{
					continue;
				}

				// Standable tops (crates, fences, stacked stairs): free when feet
				// are on this object (top or intermediate 1-tile step) at src or dest.
				if (IsStandableObjectTop(obj) && obj->m_objectData)
				{
					walkableTop = GetObjectSurfaceY(obj);
					const float baseY = obj->m_Pos.y;
					const auto onObject = [&](float feetY) {
						return feetY >= baseY - climbEpsilon && feetY <= walkableTop + climbEpsilon;
					};
					if (onObject(destH) || onObject(srcH))
						continue;
					// Climbing through this volume toward destH above it
					if (walkableTop > srcH - climbEpsilon && walkableTop < destH + climbEpsilon &&
					    (destH - srcH) <= MAX_CLIMBABLE_HEIGHT + climbEpsilon)
						continue;
				}

				// 4) Collision at destination. If the agent is already embedded in
				// this solid (party pressed into a 1×1 tree/lamp), allow moves that
				// do not dig deeper so sideways slides can peel free. Swept tests
				// from inside the AABB otherwise reject every lateral microstep and
				// only "directly away" succeeds.
				Vector3 srcPos = agent->m_Pos;
				const float srcBodyY = srcH;
				Vector3 srcMin = { srcPos.x - kPlayerRadius, srcBodyY, srcPos.z - kPlayerRadius };
				Vector3 srcMax = { srcPos.x + kPlayerRadius, srcBodyY + kPlayerHeight, srcPos.z + kPlayerRadius };
				const bool alreadyEmbedded = CheckCollisionBoxes({ srcMin, srcMax }, { minObj, maxObj });

				if (alreadyEmbedded)
				{
					const float objCx = (minObj.x + maxObj.x) * 0.5f;
					const float objCz = (minObj.z + maxObj.z) * 0.5f;
					const float dx0 = srcPos.x - objCx;
					const float dz0 = srcPos.z - objCz;
					const float dx1 = desiredPos.x - objCx;
					const float dz1 = desiredPos.z - objCz;
					const float dist0Sq = dx0 * dx0 + dz0 * dz0;
					const float dist1Sq = dx1 * dx1 + dz1 * dz1;
					// Sideways / out: keep or increase distance from the solid center.
					if (dist1Sq + 1e-4f >= dist0Sq)
						continue;
					// Deeper into the solid — still block.
					return reject("body overlap (deeper) " + DescribeBlockingObject(obj));
				}

				Vector3 moveDelta = Vector3Subtract(desiredPos, srcPos);
				float distXZ = sqrtf(moveDelta.x * moveDelta.x + moveDelta.z * moveDelta.z);
				if (distXZ > 0.0001f)
				{
					const float sampleStep = 0.25f;
					int steps = (int)ceil(distXZ / sampleStep);
					bool hit = false;
					for (int s = 1; s <= steps; ++s)
					{
						float t = (float)s / (float)steps;
						Vector3 samplePos = Vector3Add(srcPos, Vector3Scale(moveDelta, t));
						Vector3 sampleMin = { samplePos.x - kPlayerRadius, bodyY, samplePos.z - kPlayerRadius };
						Vector3 sampleMax = { samplePos.x + kPlayerRadius, bodyY + kPlayerHeight, samplePos.z + kPlayerRadius };
						if (CheckCollisionBoxes({sampleMin, sampleMax}, {minObj, maxObj}))
						{
							hit = true;
							break;
						}
					}
					if (hit)
						return reject("swept collision " + DescribeBlockingObject(obj));
				}

				if (!(objTop < playerMin.y || objBottom > playerMax.y))
				{
					return reject("body overlap " + DescribeBlockingObject(obj));
				}
			}
		}
	}

	outDestH = destH;
	return accept();
}

float PathfindingSystem::GetTileHeight(int worldX, int worldZ) const
{
	auto heights = GetWalkableSurfaceHeights(worldX, worldZ);
	if (heights.empty())
		return 0.0f;
	// Lowest non-negative surface (ground floor preference for generic queries)
	return heights.front();
}

// Can the agent stand on surface H at this tile (body not intersecting solid blockers)?
static bool CanStandOnSurface(int worldX, int worldZ, float standH,
	const U7Object* agent, const std::vector<PathfindingSystem::OverlappingObject>& overlapping)
{
	const float agentHeight = 1.6f;
	const float bodyMin = standH + 0.05f;
	const float bodyMax = standH + agentHeight;

	// Terrain: ground-cost map / terrain_walkable.csv is authoritative for flat
	// world tiles when warm. Impassable CSV cost (99) — including swamp 22 and
	// 113–117, matching Exult — fails IsGroundTerrainWalkable and rejects here.
	// When the map says walkable, skip TFA not-walkable so CSV stays the source
	// of truth (avoids F10 green vs ValidateMove reject mismatches).
	if (standH <= 0.05f)
	{
		if (worldZ >= 0 && worldZ < (int)g_World.size() &&
		    worldX >= 0 && worldX < (int)g_World[worldZ].size())
		{
			const bool groundMapSaysWalkable =
				g_pathfindingSystem && g_pathfindingSystem->m_groundCostValid &&
				g_pathfindingSystem->IsGroundTerrainWalkable(worldX, worldZ);

			if (!groundMapSaysWalkable)
			{
				const unsigned short shapeframe = g_World[worldZ][worldX];
				const int shapeID = shapeframe & 0x3ff;
				// No warm ground map, or CSV/bake says impassable: fall back to TFA.
				if (shapeID < 1024 && g_objectDataTable[shapeID].m_isNotWalkable &&
				    !g_objectDataTable[shapeID].m_isDoor)
				{
					bool doorClears = false;
					for (const auto& ov : overlapping)
					{
						if (ov.obj && ov.obj->m_objectData && ov.obj->m_objectData->m_isDoor)
						{
							const int hingeX = (int)floor(ov.obj->m_Pos.x);
							const int hingeZ = (int)floor(ov.obj->m_Pos.z);
							if (!(worldX == hingeX && worldZ == hingeZ))
								doorClears = true;
						}
					}
					if (!doorClears)
						return false;
				}
			}
			// else: terrain_walkable.csv cost < 99 — allow stand.
		}
	}

	for (const auto& ov : overlapping)
	{
		U7Object* obj = ov.obj;
		if (!obj || !obj->m_objectData)
			continue;

		// Chair/bed the agent is currently occupying — don't trap them in it.
		if (agent && agent->GetFurnitureObjectId() >= 0 &&
			obj->m_ID == agent->GetFurnitureObjectId())
		{
			continue;
		}

		if (obj->m_isProjectile)
			continue;

		if (obj->m_objectData->m_isDoor)
		{
			// Closed doors sit on the doorway (hinge == opening). Unlocked door
			// tiles are pathable; the walker opens them on the way through.
			// Locked doors are walls for planning and movement alike (Exult
			// check_blocking, original Route::toggleDoor), so nobody is routed
			// into a door they can never open.
			if (obj->IsLocked())
				return false;
			continue;
		}

		const int shapeID = obj->m_shapeData ? obj->m_shapeData->GetShape() : -1;

		// CSV / door-like open states (e.g. sunk metal wall 935) are walk-through
		// even when TFA still has the not-walkable bit set.
		if (shapeID >= 0)
		{
			const ObjectWalkability walk = g_pathfindingSystem
				? g_pathfindingSystem->GetObjectWalkability(shapeID, obj)
				: OW_WALKABLE;
			if (walk == OW_WALKABLE || walk == OW_DOOR)
				continue;
		}

		// Fully sunk / flush with terrain (open portcullis resting in the floor).
		if (PathfindingSystem::GetObjectSurfaceY(obj) <= standH + 0.05f &&
			obj->m_Pos.y < standH - 0.05f)
		{
			continue;
		}

		// Curtains etc. never obstruct standing/pathing.
		if (shapeID >= 0 && PathfindingSystem::IsPassThroughObject(shapeID))
			continue;

		// Floors/stairs/rugs never block the body — they only contribute surface heights.
		// Without this, a height-1+ stair volume makes the whole tile unwalkable at ground.
		if (shapeID >= 0 && PathfindingSystem::IsNonBlockingWalkSurface(shapeID))
			continue;

		const float surfaceY = PathfindingSystem::GetObjectSurfaceY(obj);
		const float baseY = obj->m_Pos.y;

		// Feet on or above this object's logical top (roof over walls, upper floors).
		if (standH >= surfaceY - 0.05f)
			continue;

		// Standing exactly on a standable top (crate, floor mesh, …).
		if (PathfindingSystem::IsStandableObjectTop(obj)
			&& fabsf(standH - surfaceY) <= 0.05f)
		{
			continue;
		}

		// Non-solid / no collision volume
		if (!obj->m_objectData->m_isNotWalkable && !PathfindingSystem::IsWalkableSurface(shapeID))
			continue;

		// Solid volume [baseY, surfaceY] intersects agent body → blocked
		if (surfaceY > bodyMin && baseY < bodyMax)
		{
			return false;
		}
	}

	if (IsTileBlockedByHostileUnit(worldX, worldZ, standH, agent))
		return false;

	return true;
}

bool PathfindingSystem::CheckTileWalkable(int worldX, int worldZ, float agentBaseY, const U7Object* agent) const
{
	if (g_World.empty() || g_World.size() == 0)
		return false;
	if (worldZ < 0 || worldZ >= (int)g_World.size())
		return false;
	if (g_World[worldZ].empty() || worldX < 0 || worldX >= (int)g_World[worldZ].size())
		return false;

	// Single chunk scan — heights derived from the same overlapping list.
	const auto overlapping = GetOverlappingObjects(worldX, worldZ);
	const auto heights = GetWalkableSurfaceHeightsFromObjects(overlapping);

	// Approachable from agentBaseY if any standable surface is within one step
	// and the body fits there. Multi-layer: a high floor no longer poisons ground.
	const float step = MAX_CLIMBABLE_HEIGHT + 0.05f;
	for (float h : heights)
	{
		if (fabsf(h - agentBaseY) > step)
			continue;
		if (CanStandOnSurface(worldX, worldZ, h, agent, overlapping))
			return true;
	}
	return false;
}

bool PathfindingSystem::FindStandHeight(int worldX, int worldZ, float fromY, const U7Object* agent,
	float& outY) const
{
	if (worldZ < 0 || worldZ >= (int)g_World.size() ||
		worldX < 0 || worldX >= (int)g_World[worldZ].size())
	{
		return false;
	}

	// Same early terrain reject as IsPositionWalkable (door tiles excepted),
	// then one object scan for both the height list and the body checks.
	const auto overlapping = GetOverlappingObjects(worldX, worldZ);
	if (fromY <= 0.05f && m_groundCostValid && !IsGroundTerrainWalkable(worldX, worldZ))
	{
		bool hasDoor = false;
		for (const auto& ov : overlapping)
		{
			if (ov.obj && ov.obj->m_objectData && ov.obj->m_objectData->m_isDoor)
				hasDoor = true;
		}
		if (!hasDoor)
			return false;
	}

	const auto heights = GetWalkableSurfaceHeightsFromObjects(overlapping);
	const float step = MAX_CLIMBABLE_HEIGHT + 0.05f;
	bool found = false;
	float bestDelta = 1e9f;
	for (float h : heights)
	{
		const float delta = fabsf(h - fromY);
		if (delta > step || delta >= bestDelta)
			continue;
		if (!CanStandOnSurface(worldX, worldZ, h, agent, overlapping))
			continue;
		bestDelta = delta;
		outY = h;
		found = true;
	}
	return found;
}

void PathfindingSystem::DrawDebugOverlayTileLevel(float lowerY, float upperY)
{
	// Draw tile-level walkability using batched meshes (2 draw calls total!)
	extern Camera g_camera;
	extern Camera3D g_camera;

	// Only draw tiles within 40 tiles of camera
	int centerX = (int)g_camera.target.x;
	int centerZ = (int)g_camera.target.z;
	int range = 40;

	// Check if camera has moved - if not, use cached tiles
	bool cameraMovedOrNeverCached = (centerX != m_lastCameraCenterX || centerZ != m_lastCameraCenterZ);

	if (cameraMovedOrNeverCached)
	{
		// Regenerate tile cache
		m_cachedGreenTiles.clear();
		m_cachedRedTiles.clear();
		m_cachedGreenTiles.reserve(6400);  // Pre-allocate for 80x80 area
		m_cachedRedTiles.reserve(6400);

		for (int worldZ = centerZ - range; worldZ < centerZ + range; worldZ++)
		{
			for (int worldX = centerX - range; worldX < centerX + range; worldX++)
			{
				// Bounds check
				if (worldX < 0 || worldX >= 3072 || worldZ < 0 || worldZ >= 3072)
					continue;

				// Prefer the terrain ground-cost map when warm.
				if (m_groundCostValid || m_walkableCacheValid)
				{
					if (!IsGroundTerrainWalkable(worldX, worldZ))
					{
						m_cachedRedTiles.push_back({ (float)worldX, 0.1f, (float)worldZ });
						continue;
					}

					TileWithCost t;
					t.pos = { (float)worldX, 0.05f, (float)worldZ };
					t.cost = GetGroundCost(worldX, worldZ);
					t.visited = IsNodeVisited(worldX, worldZ, 0.0f);
					t.onPath = IsNodeOnFinalPath(worldX, worldZ, 0.0f);
					m_cachedGreenTiles.push_back(t);
					continue;
				}

				// Fallback if cache not ready: live evaluation.
				const auto overlapping = GetOverlappingObjects(worldX, worldZ);
				auto heights = GetWalkableSurfaceHeightsFromObjects(overlapping);
				if (heights.empty())
					heights.push_back(0.0f);

				bool anyStandable = false;
				for (float h : heights)
				{
					if (!CanStandOnSurface(worldX, worldZ, h, nullptr, overlapping))
						continue;

					anyStandable = true;
					TileWithCost t;
					t.pos = { (float)worldX, h + 0.05f, (float)worldZ };
					t.cost = (h > 0.1f) ? CLIMB_MOVEMENT_COST : GetMovementCost(worldX, worldZ);
					t.visited = IsNodeVisited(worldX, worldZ, h);
					t.onPath = IsNodeOnFinalPath(worldX, worldZ, h);
					m_cachedGreenTiles.push_back(t);
				}

				if (!anyStandable)
					m_cachedRedTiles.push_back({ (float)worldX, 0.1f, (float)worldZ });
			}
		}

		// Update cached camera position
		m_lastCameraCenterX = centerX;
		m_lastCameraCenterZ = centerZ;
	}

	// Draw all green tiles with color-coded costs (using cached data)
	rlBegin(RL_TRIANGLES);
	
	float floorThreshold = 0.5f; // Allow for float imprecision

	for (const auto& tile : m_cachedGreenTiles)
	{
		if (tile.pos.y < lowerY || tile.pos.y >= upperY)
			continue;
		Color costColor;
		if (tile.onPath)
		{
			costColor = Color{ 255, 255, 0, 200 }; // Yellow = final path
		}
		else if (tile.visited)
		{
			costColor = Color{ 0, 150, 255, 160 }; // Blue-ish = visited by A*
		}
		else
		{
			// previous cost-based coloring
			if (tile.cost < 0.75f)
				costColor = Color{ 0, 255, 255, 128 };  // Cyan
			else if (tile.cost < 1.25f)
				costColor = Color{ 0, 255, 0, 128 };    // Green
			else if (tile.cost < 1.75f)
				costColor = Color{ 255, 255, 0, 128 };  // Yellow
			else if (tile.cost < 2.5f)
				costColor = Color{ 255, 165, 0, 128 };  // Orange
			else
				costColor = Color{ 255, 100, 100, 128 }; // Light red
		}

		rlColor4ub(costColor.r, costColor.g, costColor.b, costColor.a);


		// Two triangles forming a 1x1 quad
		Vector3 v1 = { tile.pos.x, tile.pos.y, tile.pos.z };
		Vector3 v2 = { tile.pos.x + 1.0f, tile.pos.y, tile.pos.z };
		Vector3 v3 = { tile.pos.x + 1.0f, tile.pos.y, tile.pos.z + 1.0f };
		Vector3 v4 = { tile.pos.x, tile.pos.y, tile.pos.z + 1.0f };

		// Triangle 1
		rlVertex3f(v1.x, v1.y, v1.z);
		rlVertex3f(v2.x, v2.y, v2.z);
		rlVertex3f(v3.x, v3.y, v3.z);

		// Triangle 2
		rlVertex3f(v1.x, v1.y, v1.z);
		rlVertex3f(v3.x, v3.y, v3.z);
		rlVertex3f(v4.x, v4.y, v4.z);
	}
	rlEnd();
	
	// Draw all red tiles in one call (using cached data)
	rlBegin(RL_TRIANGLES);
	rlColor4ub(255, 0, 0, 128);  // Red, semi-transparent
	for (const auto& pos : m_cachedRedTiles)
	{
		if (pos.y < lowerY || pos.y >= upperY)
			continue;
		// Two triangles forming a 1x1 quad
		Vector3 v1 = { pos.x, pos.y,pos.z };
		Vector3 v2 = { pos.x + 1.0f, pos.y, pos.z };
		Vector3 v3 = { pos.x + 1.0f, pos.y, pos.z + 1.0f };
		Vector3 v4 = { pos.x, pos.y, pos.z + 1.0f };

		// Triangle 1
		rlVertex3f(v1.x, v1.y, v1.z);
		rlVertex3f(v2.x, v2.y, v2.z);
		rlVertex3f(v3.x, v3.y, v3.z);

		// Triangle 2
		rlVertex3f(v1.x, v1.y, v1.z);
		rlVertex3f(v3.x, v3.y, v3.z);
		rlVertex3f(v4.x, v4.y, v4.z);
	}
	rlEnd();

}

void PathfindingSystem::DebugPrintTileInfo(int worldX, int worldZ)
{
	// AddConsoleString("=== Debug Tile (" + std::to_string(worldX) + ", " + std::to_string(worldZ) + ") ===");

	// Check terrain
	unsigned short shapeframe = g_World[worldZ][worldX];
	int shapeID = shapeframe & 0x3ff;
	int frameID = (shapeframe >> 10) & 0x3f;

	// AddConsoleString("Terrain: shape=" + std::to_string(shapeID) +
	//                  " frame=" + std::to_string(frameID) +
	//                  " name=" + g_objectDataTable[shapeID].m_name);

	if (shapeID < 1024 && g_objectDataTable[shapeID].m_isNotWalkable)
	{
		if (g_objectDataTable[shapeID].m_isDoor)
		{
			AddConsoleString("  -> Terrain is DOOR, frame=" + std::to_string(frameID) +
				(frameID > 0 ? " (OPEN)" : " (CLOSED)"));
			NPCDebugPrint("Tile (" + std::to_string(worldX) + "," + std::to_string(worldZ) + "): Terrain is DOOR, frame=" + std::to_string(frameID) +
				(frameID > 0 ? " (OPEN)" : " (CLOSED)"));
		}
		else
		{
			AddConsoleString("  -> Terrain is NOT WALKABLE");
			NPCDebugPrint("Tile (" + std::to_string(worldX) + "," + std::to_string(worldZ) + "): Terrain is NOT WALKABLE");
		}
	}
	else
	{
		AddConsoleString("  -> Terrain is walkable");
		NPCDebugPrint("Tile (" + std::to_string(worldX) + "," + std::to_string(worldZ) + "): Terrain is walkable");
	}

	// Check overlapping objects using shared helper
	auto overlappingObjects = GetOverlappingObjects(worldX, worldZ);
	bool foundBlockingObject = false;

	for (const auto& ovObj : overlappingObjects)
	{
		U7Object* obj = ovObj.obj;

		std::string skipReason = "";
		if (obj->m_Pos.y > 2.0f && !obj->m_objectData->m_isDoor)
			skipReason = " [SKIPPED: above ground y=" + std::to_string(obj->m_Pos.y) + "]";

		std::string msg = std::string("Object ") + (skipReason.empty() ? "BLOCKS" : "found") + ": " + obj->m_objectData->m_name +
			" at (" + std::to_string(ovObj.tileX) + "," + std::to_string(ovObj.tileZ) + ")" +
			" size=" + std::to_string(ovObj.width) + "x" + std::to_string(ovObj.depth) +
			(obj->m_objectData->m_isDoor ? std::string(" [DOOR frame=") + std::to_string(obj->m_Frame) + "]" : "") +
			skipReason;
		//AddConsoleString(msg);
		NPCDebugPrint("Tile (" + std::to_string(worldX) + "," + std::to_string(worldZ) + "): " + msg);
		if (skipReason.empty())
			foundBlockingObject = true;
	}

	if (!foundBlockingObject)
	{
		//AddConsoleString("No blocking objects found");
		NPCDebugPrint("Tile (" + std::to_string(worldX) + "," + std::to_string(worldZ) + "): No blocking objects found");
	}

	// Final verdict
	bool walkable = CheckTileWalkable(worldX, worldZ, 0.0f);
	//AddConsoleString("RESULT: " + std::string(walkable ? "WALKABLE" : "BLOCKED"));
	NPCDebugPrint("Tile (" + std::to_string(worldX) + "," + std::to_string(worldZ) + "): RESULT: " + std::string(walkable ? "WALKABLE" : "BLOCKED"));
}

// Build sorted unique surface heights from a pre-fetched object list (no chunk scan).
std::vector<float> PathfindingSystem::GetWalkableSurfaceHeightsFromObjects(
	const std::vector<OverlappingObject>& objects) const
{
	std::vector<float> heights;
	heights.reserve(objects.size() * 2 + 1);

	// Ground always present
	heights.push_back(0.0f);

	// Floors/stairs/crates/etc. from IsWalkableSurface / roofs only.
	for (const auto& ov : objects)
	{
		U7Object* obj = ov.obj;
		if (!PathfindingSystem::IsStandableObjectTop(obj))
			continue;

		heights.push_back(PathfindingSystem::GetObjectSurfaceY(obj));
	}

	// sort and deduplicate (small epsilon)
	std::sort(heights.begin(), heights.end());
	const float EPS = 0.001f;
	std::vector<float> uniqueHeights;
	uniqueHeights.reserve(heights.size());
	for (float h : heights)
	{
		if (uniqueHeights.empty() || fabs(uniqueHeights.back() - h) > EPS)
			uniqueHeights.push_back(h);
	}
	return uniqueHeights;
}

// Returns a sorted list of unique surface heights for world tile (x,z).
std::vector<float> PathfindingSystem::GetWalkableSurfaceHeights(int worldX, int worldZ) const
{
	if (worldX < 0 || worldX >= 3072 || worldZ < 0 || worldZ >= 3072)
		return {};

	return GetWalkableSurfaceHeightsFromObjects(GetOverlappingObjects(worldX, worldZ));
}

// ============================================================================
// AStar Implementation
// ============================================================================

void PathfindingSystem::LoadTerrainCosts(const std::string& filename)
{
	m_terrainCosts.clear();

	std::ifstream file(filename);
	if (!file.is_open())
	{
		AddConsoleString("WARNING: Could not open terrain costs file: " + filename, YELLOW);
		return;
	}

	std::string line;
	std::getline(file, line);  // Skip header line

	int loadedCount = 0;
	int lineNum = 1;
	while (std::getline(file, line))
	{
		lineNum++;

		// Skip empty lines
		if (line.empty())
			continue;

		// Parse CSV: shape_id,name,suggested_cost
		size_t firstComma = line.find(',');
		if (firstComma == std::string::npos)
			continue;

		size_t secondComma = line.find(',', firstComma + 1);
		if (secondComma == std::string::npos)
			continue;

		try
		{
			// Extract shape ID
			std::string shapeIDStr = line.substr(0, firstComma);
			if (shapeIDStr.empty())
				continue;
			int shapeID = std::stoi(shapeIDStr);

			// Extract name (between first and second comma, remove quotes)
			std::string name = line.substr(firstComma + 1, secondComma - firstComma - 1);
			// Remove quotes if present
			if (name.length() >= 2 && name.front() == '"' && name.back() == '"')
			{
				name = name.substr(1, name.length() - 2);
			}

			// Extract cost (after second comma, trim whitespace)
			std::string costStr = line.substr(secondComma + 1);
			costStr.erase(0, costStr.find_first_not_of(" \t\r\n"));
			costStr.erase(costStr.find_last_not_of(" \t\r\n") + 1);

			// Skip if no cost specified
			if (costStr.empty())
				continue;

			float cost = std::stof(costStr);

			// Reject zero or negative costs (breaks A* heuristic)
			if (cost <= 0.0f)
			{
				AddConsoleString("ERROR: Terrain shape " + std::to_string(shapeID) + " has invalid cost " +
					std::to_string(cost) + " (must be > 0). Skipping.", RED);
				continue;
			}

			m_terrainCosts[shapeID] = cost;
			m_terrainNames[shapeID] = name;
			loadedCount++;
		}
		catch (const std::exception&)
		{
			AddConsoleString("WARNING: Failed to parse terrain cost on line " + std::to_string(lineNum) + ": " + line, YELLOW);
			continue;
		}
	}

	file.close();
	AddConsoleString("Loaded " + std::to_string(loadedCount) + " terrain movement costs from " + filename, GREEN);
}

std::string PathfindingSystem::GetTerrainName(int shapeID) const
{
	auto it = m_terrainNames.find(shapeID);
	if (it != m_terrainNames.end())
	{
		return it->second;
	}
	return "Unknown";
}

float PathfindingSystem::GetMovementCost(int worldX, int worldZ)
{
	// Prefer baked ground-cost map (from terrain_walkable.csv).
	float baseCost = GetGroundCost(worldX, worldZ);
	if (baseCost <= 0.0f)
		baseCost = 1.0f;

	// Check if this tile has a door - doors add extra cost on top of terrain cost
	int chunkX = worldX / 16;
	int chunkZ = worldZ / 16;

	// Check this chunk and neighbors
	for (int dz = -1; dz <= 1; dz++)
	{
		for (int dx = -1; dx <= 1; dx++)
		{
			int cx = chunkX + dx;
			int cz = chunkZ + dz;

			if (cx < 0 || cx >= 192 || cz < 0 || cz >= 192)
				continue;

			for (U7Object* obj : g_chunkObjectMap[cx][cz])
			{
				if (!obj || !obj->m_objectData || !obj->m_objectData->m_isDoor)
					continue;

				// Get object dimensions
				int objWidth = (int)obj->m_objectData->m_width;
				int objDepth = (int)obj->m_objectData->m_depth;
				if (objWidth <= 0) objWidth = 1;
				if (objDepth <= 0) objDepth = 1;

				int objTileX = (int)floor(obj->m_Pos.x);
				int objTileZ = (int)floor(obj->m_Pos.z);

				// Skip hinge tile (it's non-walkable, handled by CheckTileWalkable)
				if (worldX == objTileX && worldZ == objTileZ)
					continue;

				// Check if this tile overlaps door's footprint (excluding hinge)
				bool overlaps = (worldX >= objTileX - objWidth + 1 && worldX <= objTileX &&
					worldZ >= objTileZ - objDepth + 1 && worldZ <= objTileZ);

				if (overlaps)
				{
					// Exult: a closed door is passable but costs extra, so a street
					// beats a shortcut through someone's front and back doors.
					return baseCost + (IsDoorClosed(obj) ? 2.0f : 0.5f);
				}
			}
		}
	}

	return baseCost;
}

// Quantize y into an integer index (same scheme used by A*)
// Packs yIndex (signed int) in the high bits, z in the middle, x in the low bits.
// yIndex is expected to be a small integer (we quantize world Y into an index).
static inline int QuantizeY(float y)
{
	return (int)roundf(y * 50.0f); // 0.02 precision
}

// Create 64-bit key from x,z,yIndex
static inline int64_t MakeNodeKey(int x, int z, int yIndex)
{
	const int64_t xi = (int64_t)(x & 0xFFFFF);   // 20 bits
	const int64_t zi = (int64_t)(z & 0xFFFFF);
	const int64_t yi = (int64_t)(yIndex & 0xFFFFF);
	return (yi << 40) | (zi << 20) | xi;
}

// Helper: choose best surface for a tile given preferredY (returns preferred if exact)
// Uses PathfindingSystem::GetWalkableSurfaceHeights to gather candidates.
static float PickClosestSurface(PathfindingSystem* self, int tx, int tz, float preferredY)
{
	if (!self)
		return preferredY; // fallback

	auto heights = self->GetWalkableSurfaceHeights(tx, tz);
	if (heights.empty())
		return 0.0f;

	float best = heights[0];
	float bestDiff = fabsf(best - preferredY);
	for (float h : heights)
	{
		float d = fabsf(h - preferredY);
		if (d < bestDiff)
		{
			bestDiff = d;
			best = h;
		}
	}
	return best;
}
std::vector<Vector3> PathfindingSystem::FindPathInternal(Vector3 start, Vector3 goal, const U7Object* agent,
	bool allowHierarchical, PathSearchKind kind)
{
	std::unordered_map<int64_t, bool> walkableCache;
	std::unordered_map<int, std::vector<float>> heightsCache;
	std::unordered_map<int, float> moveCostCache; // (x<<16)|z -> terrain+door cost
	walkableCache.reserve(4096);
	heightsCache.reserve(2048);
	moveCostCache.reserve(2048);

	// Hard node cap scales with distance. Soft limit / Exult-style max_cost
	// below decide when to give up; hierarchy is optional and off for most
	// schedule/Lua walks (Exult is flat tile A* only).
	int distanceGuess = abs((int)floorf(goal.x) - (int)floorf(start.x))
		+ abs((int)floorf(goal.z) - (int)floorf(start.z));
	const bool cheapSearch = (kind == PathSearchKind::Fast || kind == PathSearchKind::Monster);
	// Fast/Monster: keep budgets tight. Full: soft ceiling for Avatar/party climbs.
	const int maxNodesToExplore = cheapSearch
		? std::min(4000, std::max(256, distanceGuess * 40 + 128))
		: std::min(25000, std::max(6000, distanceGuess * 60 + 1000));
	std::vector<PathNode> nodePool;
	nodePool.reserve(std::min(maxNodesToExplore + 64, cheapSearch ? 2048 : 8192));

	// Hierarchy only for Full long walks.
	if (cheapSearch)
		allowHierarchical = false;

	std::unordered_set<int64_t> localVisitedNodeKeys;
	std::unordered_set<int64_t> localFinalPathKeys;

	int startX = (int)floorf(start.x);
	int startZ = (int)floorf(start.z);
	int goalX = (int)floorf(goal.x);
	int goalZ = (int)floorf(goal.z);

	PathDiag diag{};
	diag.startX = startX;
	diag.startZ = startZ;
	diag.goalX = goalX;
	diag.goalZ = goalZ;
	diag.manhattan = abs(goalX - startX) + abs(goalZ - startZ);

	// Bounds check
	if (startX < 0 || startX >= 3072 || startZ < 0 || startZ >= 3072 ||
		goalX < 0 || goalX >= 3072 || goalZ < 0 || goalZ >= 3072)
	{
		std::lock_guard<std::mutex> lk(m_findMutex);
		m_lastPathDiag = diag;
		return {};
	}

	diag.startWalkable = this->IsPositionWalkable(startX, startZ, start.y, agent);
	diag.goalWalkable = this->IsPositionWalkable(goalX, goalZ, goal.y, agent);

	// A ground goal nobody can stand on (bed, counter, wall) moves to the nearest
	// stand tile in the same building instead of letting the path end inside it.
	// Original Route::plan refuses blocked destinations outright.
	const int goalGroup = GetRoofGroupAt(goalX, goalZ);
	if (!diag.goalWalkable && goal.y <= MAX_CLIMBABLE_HEIGHT + 0.05f)
	{
		Vector3 stand;
		if (FindStandNear(goalX, goalZ, 3, goalGroup, stand))
		{
			goal = stand;
			goalX = (int)floorf(goal.x);
			goalZ = (int)floorf(goal.z);
			diag.goalX = goalX;
			diag.goalZ = goalZ;
			diag.goalWalkable = true;
		}
	}

	// Tiles inside some other building cost extra so paths keep to the street
	// instead of cutting through houses. The start and goal buildings are free.
	const int startGroup = GetRoofGroupAt(startX, startZ);
	constexpr float kForeignInteriorCost = 1.5f;

	// Same tile: trivial path at preferred surface.
	if (startX == goalX && startZ == goalZ)
	{
		float y = PickClosestSurface(this, startX, startZ, goal.y);
		diag.success = true;
		diag.closestDistToGoal = 0.0f;
		diag.closestX = goalX;
		diag.closestZ = goalZ;
		std::lock_guard<std::mutex> lk(m_findMutex);
		m_lastPathDiag = diag;
		return { Vector3{ startX + 0.5f, y, startZ + 0.5f } };
	}

	int distance = abs(goalX - startX) + abs(goalZ - startZ);
	// Hierarchical: chunk-walk the long haul, then tile A* once the goal is in
	// the next chunk (fresh node budget for the last mile through doors/walls).
	const int HIERARCHICAL_THRESHOLD = 48;
	if (allowHierarchical && distance > HIERARCHICAL_THRESHOLD)
	{
		auto toChunk = [](int tile) { return tile / 16; };
		int startCx = toChunk(startX), startCz = toChunk(startZ);
		int goalCx = toChunk(goalX), goalCz = toChunk(goalZ);

		const int CHUNKS = 192;
		// Chunk graph experiment: cardinal hops only (no diagonal canReach).
		const int dirOffsets[8][2] = {
			{0,-1}, {1,-1}, {1,0}, {1,1},
			{0,1}, {-1,1}, {-1,0}, {-1,-1}
		};
		const int cardinalDirs[4] = { DIR_N, DIR_E, DIR_S, DIR_W };

		auto encode = [](int cx, int cz) { return (cx << 16) | (cz & 0xFFFF); };
		auto decode = [](int key) { return std::pair<int, int>((key >> 16) & 0xFFFF, key & 0xFFFF); };

		std::priority_queue<std::pair<int, int>, std::vector<std::pair<int, int>>, std::greater<std::pair<int, int>>> open;
		std::unordered_map<int, int> chunkG;
		std::unordered_map<int, int> chunkParent;

		int startKey = encode(startCx, startCz);
		int goalKey = encode(goalCx, goalCz);

		open.push({ 0, startKey });
		chunkG[startKey] = 0;
		chunkParent[startKey] = -1;

		// Manhattan heuristic — admissible for 4-connected chunk graph.
		auto chunkHeuristic = [&](int cx, int cz) {
			return std::abs(cx - goalCx) + std::abs(cz - goalCz);
		};

		bool chunkFound = false;
		while (!open.empty())
		{
			auto top = open.top(); open.pop();
			int curKey = top.second;
			auto [ccx, ccz] = decode(curKey);
			if (curKey == goalKey) { chunkFound = true; break; }

			for (int di = 0; di < 4; ++di)
			{
				const int d = cardinalDirs[di];
				int ncx = ccx + dirOffsets[d][0];
				int ncz = ccz + dirOffsets[d][1];
				if (ncx < 0 || ncx >= CHUNKS || ncz < 0 || ncz >= CHUNKS) continue;
				if (!g_pathfindingSystem->m_chunkInfoMap[ccx][ccz].canReach[d]) continue;

				int nKey = encode(ncx, ncz);
				int tentativeG = chunkG[curKey] + 1;
				auto itG = chunkG.find(nKey);
				if (itG == chunkG.end() || tentativeG < itG->second)
				{
					chunkG[nKey] = tentativeG;
					chunkParent[nKey] = curKey;
					int f = tentativeG + chunkHeuristic(ncx, ncz);
					open.push({ f, nKey });
				}
			}
		}

		std::vector<std::pair<int, int>> chunkPath;
		if (chunkFound)
		{
			int cur = goalKey;
			while (cur != -1)
			{
				chunkPath.push_back(decode(cur));
				cur = chunkParent[cur];
			}
			std::reverse(chunkPath.begin(), chunkPath.end());
		}

		if (chunkFound && chunkPath.size() >= 2)
		{
			// Chunk centers only while the goal is still more than one chunk away.
			// As soon as the goal lies in the *next* chunk, tile A* takes over to the
			// real destination (no portal / goal-chunk-center stop on the way).
			//
			// Example chunkPath [A, B, C, D] (D = goal):
			//   intermediates = B center, C center; then tile A* C→goal.
			// Example [A, B] (goal adjacent): no intermediates; tile A* start→goal.
			std::vector<Vector3> intermediates;
			for (size_t ci = 1; ci + 1 < chunkPath.size(); ++ci)
			{
				const int ccx = chunkPath[ci].first;
				const int ccz = chunkPath[ci].second;
				intermediates.push_back(Vector3{
					float(ccx * 16 + 8), start.y, float(ccz * 16 + 8) });
			}

			Vector3 curStart = start;
			std::vector<Vector3> finalPath;
			bool failed = false;

			auto appendSeg = [&](const std::vector<Vector3>& segPath) {
				if (segPath.empty())
					return;
				if (!finalPath.empty() &&
					(int)floorf(finalPath.back().x) == (int)floorf(segPath.front().x) &&
					(int)floorf(finalPath.back().z) == (int)floorf(segPath.front().z))
				{
					finalPath.insert(finalPath.end(), segPath.begin() + 1, segPath.end());
				}
				else
				{
					finalPath.insert(finalPath.end(), segPath.begin(), segPath.end());
				}
			};

			for (size_t i = 0; i < intermediates.size(); ++i)
			{
				auto segPath = FindPathInternal(curStart, intermediates[i], agent, false, kind);
				if (segPath.empty())
				{
					failed = true;
					break;
				}
				appendSeg(segPath);
				curStart = finalPath.back();
			}

			if (!failed)
			{
				// Goal is in the next chunk (or we had no transit hops): tile A* to dest.
				auto lastSeg = FindPathInternal(curStart, goal, agent, false, kind);
				if (lastSeg.empty())
				{
					failed = true;
				}
				else
				{
					const Vector3& endWp = lastSeg.back();
					if ((int)floorf(endWp.x) != goalX || (int)floorf(endWp.z) != goalZ)
						failed = true;
					else
						appendSeg(lastSeg);
				}
			}

			if (!failed)
				return finalPath;
			// else fall through to full tile A*
		}
	}

	// Create start node in nodePool
	float startPrefY = start.y;
	float startY = PickClosestSurface(this, startX, startZ, startPrefY);
	float goalPreferredY = PickClosestSurface(this, goalX, goalZ, goal.y);

	// Keep search on the start/goal floor band. Step-to-step climb still works
	// for intentional upstairs goals, but a ground→ground walk (Spark→inn) will
	// not flood into 2F / roofs via stair chains and burn the node budget.
	// Fast/Monster: pin to the agent's current floor only (Exult discrete 2D).
	const float floorStep = MAX_CLIMBABLE_HEIGHT + 0.05f;
	const float floorBandMin = cheapSearch
		? (startY - floorStep)
		: (std::min(startY, goalPreferredY) - floorStep);
	const float floorBandMax = cheapSearch
		? (startY + floorStep)
		: (std::max(startY, goalPreferredY) + floorStep);

	nodePool.emplace_back(startX, startZ, startY);
	int startIndex = (int)nodePool.size() - 1;
	nodePool[startIndex].g = 0;
	nodePool[startIndex].h = Heuristic(startX, startZ, goalX, goalZ);
	nodePool[startIndex].f = nodePool[startIndex].g + nodePool[startIndex].h;
	nodePool[startIndex].parent = -1;

	// min-heap by f: store (f, index)
	std::priority_queue<std::pair<float, int>, std::vector<std::pair<float, int>>, std::greater<std::pair<float, int>>> openSet;
	std::unordered_map<int64_t, int> openSetLookup;  // key -> node index
	std::unordered_map<int64_t, int> closedSet;     // key -> node index

	int startYIdx = QuantizeY(startY);
	int64_t startKey64 = MakeNodeKey(startX, startZ, startYIdx);
	openSet.push({ nodePool[startIndex].f, startIndex });
	openSetLookup[startKey64] = startIndex;

	int goalIndex = -1;
	float bestGoalHeightDiff = 1e9f;
	int nodesExplored = 0;

	// Exult-style give-up costs (our Heuristic is octile with step≈1):
	//   Actor/Full:  ~3× estimate (floor for long walks)
	//   Fast:        clamp(2×, 8..64)
	//   Monster:     clamp(2×, 18..~48)  (~¾ screen at tile scale)
	const float pathEstimate = Heuristic(startX, startZ, goalX, goalZ);
	float maxPathCost;
	if (kind == PathSearchKind::Fast)
	{
		maxPathCost = pathEstimate * 2.0f;
		if (maxPathCost < 8.0f) maxPathCost = 8.0f;
		else if (maxPathCost > 64.0f) maxPathCost = 64.0f;
	}
	else if (kind == PathSearchKind::Monster)
	{
		maxPathCost = pathEstimate * 2.0f;
		if (maxPathCost < 18.0f) maxPathCost = 18.0f;
		else if (maxPathCost > 48.0f) maxPathCost = 48.0f;
	}
	else
	{
		// Full / Actor: 3× estimate with a roomy floor for long Avatar clicks.
		maxPathCost = std::max(pathEstimate * 3.0f, 96.0f);
	}
	// Soft node ceiling (backup if f-score pruning is slow to kick in).
	const int softNodeLimit = cheapSearch
		? std::min(maxNodesToExplore, std::max(200, distance * 50 + 64))
		: std::min(maxNodesToExplore, std::max(4000, distance * 100 + 1000));
	diag.nodeBudget = softNodeLimit;

	// A* main loop
	while (!openSet.empty() && nodesExplored < maxNodesToExplore)
	{
		nodesExplored++;

		if (nodesExplored > softNodeLimit)
		{
			diag.hitNodeBudget = true;
			break;
		}
		auto top = openSet.top();
		openSet.pop();
		int currentIndex = top.second;
		// Defensive: bounds check index
		if (currentIndex < 0 || currentIndex >= (int)nodePool.size())
			continue;

		PathNode current = nodePool[currentIndex];
		int curYIdx = QuantizeY(current.y);
		int64_t currentKey64 = MakeNodeKey(current.x, current.z, curYIdx);

		// Outdated entry check
		auto lookupIt = openSetLookup.find(currentKey64);
		if (lookupIt != openSetLookup.end() && lookupIt->second != currentIndex)
			continue;

		openSetLookup.erase(currentKey64);

		// Exult-style: open set is ordered by f — once the best remaining node
		// exceeds maxPathCost, no cheaper path to the goal exists within budget.
		if (current.f > maxPathCost)
		{
			diag.hitNodeBudget = true;
			break;
		}

		localVisitedNodeKeys.insert(currentKey64);

		// Goal: same tile, height within one step of preferred (not only exact match).
		// Exact-only rejected near-miss roof landings after crate stairs.
		if (current.x == goalX && current.z == goalZ)
		{
			const float GOAL_STEP = MAX_CLIMBABLE_HEIGHT + 0.05f;
			const float heightDiff = fabsf(current.y - goalPreferredY);
			if (goalPreferredY <= 0.1f || heightDiff <= GOAL_STEP)
			{
				if (heightDiff < bestGoalHeightDiff)
				{
					bestGoalHeightDiff = heightDiff;
					goalIndex = currentIndex;
				}
				// Good enough — stop (exact/near-exact roof or ground goal).
				if (heightDiff <= 0.05f || goalPreferredY <= 0.1f)
					break;
			}
		}

		closedSet[currentKey64] = currentIndex;

		// Get neighbor indices (skips closed keys; reuses open indices)
		std::vector<int> neighborIndices = GetNeighbors(
			currentIndex, goalX, goalZ, walkableCache, heightsCache, nodePool,
			&closedSet, &openSetLookup, agent, floorBandMin, floorBandMax);

		for (int neighborIndex : neighborIndices)
		{
			// Defensive index check
			if (neighborIndex < 0 || neighborIndex >= (int)nodePool.size())
				continue;

			PathNode& neighbor = nodePool[neighborIndex];

			int neighYIdx = QuantizeY(neighbor.y);
			int64_t neighborKey64 = MakeNodeKey(neighbor.x, neighbor.z, neighYIdx);

			// Closed set already filtered in GetNeighbors, but re-check for safety.
			if (closedSet.find(neighborKey64) != closedSet.end())
				continue;

			float moveCost;
			if (neighbor.y > 0.1f)
			{
				moveCost = CLIMB_MOVEMENT_COST;
			}
			else
			{
				const int costKey = (neighbor.x << 16) | (neighbor.z & 0xFFFF);
				auto cit = moveCostCache.find(costKey);
				if (cit != moveCostCache.end())
					moveCost = cit->second;
				else
				{
					moveCost = GetMovementCost(neighbor.x, neighbor.z);
					const int group = GetRoofGroupAt(neighbor.x, neighbor.z);
					if (group >= 0 && group != startGroup && group != goalGroup)
						moveCost += kForeignInteriorCost;
					moveCostCache.emplace(costKey, moveCost);
				}
			}

			int ddx = neighbor.x - current.x;
			int ddz = neighbor.z - current.z;
			const float DIAGONAL_COST = 1.41421356237f;
			float dirMultiplier = ((ddx != 0) && (ddz != 0)) ? DIAGONAL_COST : 1.0f;

			float tentativeG = current.g + moveCost * dirMultiplier;

			auto openIt = openSetLookup.find(neighborKey64);
			if (openIt == openSetLookup.end())
			{
				neighbor.g = tentativeG;
				neighbor.h = Heuristic(neighbor.x, neighbor.z, goalX, goalZ);
				neighbor.f = neighbor.g + neighbor.h;
				neighbor.parent = currentIndex;
				openSet.push({ neighbor.f, neighborIndex });
				openSetLookup[neighborKey64] = neighborIndex;
			}
			else
			{
				int existingIndex = openIt->second;
				if (existingIndex >= 0 && existingIndex < (int)nodePool.size())
				{
					PathNode& existingNode = nodePool[existingIndex];
					if (tentativeG < existingNode.g)
					{
						// Prefer updating the open entry in place; if a brand-new
						// neighbor index was still allocated, migrate to existing.
						existingNode.g = tentativeG;
						existingNode.h = Heuristic(existingNode.x, existingNode.z, goalX, goalZ);
						existingNode.f = existingNode.g + existingNode.h;
						existingNode.parent = currentIndex;
						openSet.push({ existingNode.f, existingIndex });
						openSetLookup[neighborKey64] = existingIndex;
					}
				}
				else
				{
					neighbor.g = tentativeG;
					neighbor.h = Heuristic(neighbor.x, neighbor.z, goalX, goalZ);
					neighbor.f = neighbor.g + neighbor.h;
					neighbor.parent = currentIndex;
					openSet.push({ neighbor.f, neighborIndex });
					openSetLookup[neighborKey64] = neighborIndex;
				}
			}
		}
	}

	// Track closest approach for diagnostics (and optional near-miss accept).
	int closestIndex = -1;
	float minDist = 9999999.0f;
	for (const auto& pair : closedSet)
	{
		int idx = pair.second;
		if (idx < 0 || idx >= (int)nodePool.size()) continue;
		PathNode& node = nodePool[idx];
		float dist = sqrtf((float)((node.x - goalX) * (node.x - goalX) + (node.z - goalZ) * (node.z - goalZ)));
		if (dist < minDist)
		{
			minDist = dist;
			closestIndex = idx;
		}
	}
	diag.nodesExplored = nodesExplored;
	diag.closestDistToGoal = (closestIndex != -1) ? minDist : 1e9f;
	if (closestIndex != -1)
	{
		diag.closestX = nodePool[closestIndex].x;
		diag.closestZ = nodePool[closestIndex].z;
	}

	// If we didn't reach the goal tile, only accept a near-miss within ~1 tile
	// that has a clear step to the goal. Without that check the "nearest" tile
	// was often on the far side of a wall from the goal.
	if (goalIndex == -1 && closestIndex != -1 && minDist <= 1.5f)
	{
		const PathNode& near = nodePool[closestIndex];
		const Vector3 nearPos{ near.x + 0.5f, near.y, near.z + 0.5f };
		const Vector3 goalPos{ goalX + 0.5f, near.y, goalZ + 0.5f };
		if (IsStraightPathClear(nearPos, goalPos, agent) &&
			IsPositionWalkable(goalX, goalZ, near.y, agent))
		{
			goalIndex = closestIndex;
		}
	}

	std::vector<Vector3> path;
	if (goalIndex != -1)
	{
		int walkIdx = goalIndex;
		while (walkIdx != -1)
		{
			PathNode& walk = nodePool[walkIdx];
			int yidx = QuantizeY(walk.y);
			int64_t k = MakeNodeKey(walk.x, walk.z, yidx);
			localFinalPathKeys.insert(k);
			walkIdx = walk.parent;
		}

		path = ReconstructPath(goalIndex, nodePool);
		path = SmoothPath(path, agent);
		diag.success = !path.empty();
	}

	{
		std::lock_guard<std::mutex> lk(m_findMutex);
		m_visitedNodeKeys = std::move(localVisitedNodeKeys);
		m_finalPathKeys = std::move(localFinalPathKeys);
		m_lastPathDiag = diag;
	}

	return path;
}

float PathfindingSystem::Heuristic(int x1, int z1, int x2, int z2)
{
	const float DIAGONAL_COST = 1.41421356237f;
	int dx = abs(x2 - x1);
	int dz = abs(z2 - z1);

	int mn = std::min(dx, dz);
	int mx = std::max(dx, dz);

	// (mx - mn) orthogonal steps + DIAGONAL_COST * mn diagonal steps
	return (float)((mx - mn) + DIAGONAL_COST * mn);
}

std::vector<int> PathfindingSystem::GetNeighbors(int nodeIndex, int goalX, int goalZ,
	std::unordered_map<int64_t, bool>& walkableCache,
	std::unordered_map<int, std::vector<float>>& heightsCache,
	std::vector<PathNode>& nodePool,
	const std::unordered_map<int64_t, int>* closedSet,
	const std::unordered_map<int64_t, int>* openSetLookup,
	const U7Object* agent,
	float floorBandMin,
	float floorBandMax)
{
	std::vector<int> neighbors;
	neighbors.reserve(12);

	if (nodeIndex < 0 || nodeIndex >= (int)nodePool.size())
		return neighbors;

	const PathNode node = nodePool[nodeIndex];
	const float currentHeight = node.y;
	const float step = MAX_CLIMBABLE_HEIGHT + 0.05f;

	// 0-3 orthogonal, 4-7 diagonal (corner-cutting rule)
	const int directions[8][2] = {
		{0, -1}, {0, 1}, {1, 0}, {-1, 0},
		{1, -1}, {1, 1}, {-1, -1}, {-1, 1}
	};

	auto packWalkKey = [](int tx, int tz, int yq) -> int64_t {
		return (static_cast<int64_t>(tx & 0xFFF) << 32) |
		       (static_cast<int64_t>(tz & 0xFFF) << 20) |
		       (static_cast<int64_t>(yq) & 0xFFFFF);
	};

	auto getHeights = [&](int tx, int tz) -> const std::vector<float>& {
		const int tileKey = (tx << 16) | (tz & 0xFFFF);
		auto it = heightsCache.find(tileKey);
		if (it == heightsCache.end())
		{
			auto h = this->GetWalkableSurfaceHeights(tx, tz);
			if (h.empty())
				h.push_back(0.0f);
			it = heightsCache.emplace(tileKey, std::move(h)).first;
		}
		return it->second;
	};

	auto canApproach = [&](int tx, int tz, float fromH) -> bool {
		const int64_t key = packWalkKey(tx, tz, QuantizeY(fromH));
		auto it = walkableCache.find(key);
		if (it != walkableCache.end())
			return it->second;
		const bool ok = this->IsPositionWalkable(tx, tz, fromH, agent);
		walkableCache.emplace(key, ok);
		return ok;
	};

	// Emit at most a few surface heights per neighbor to curb multi-layer branching:
	// continue at same height, step up (max), step down (min) within climb range,
	// and only inside the start/goal floor band (blocks stair-flood into other storeys).
	// Reuse closed/open keys so nodePool does not balloon with dead duplicates.
	auto emitHeights = [&](int nx, int nz, const std::vector<float>& neighborHeights) {
		float bestSame = NAN, bestUp = NAN, bestDown = NAN;
		float bestSameD = 1e9f;
		for (float nh : neighborHeights)
		{
			if (nh < floorBandMin || nh > floorBandMax)
				continue;
			const float d = nh - currentHeight;
			if (fabsf(d) > step)
				continue;
			const float ad = fabsf(d);
			if (ad < bestSameD)
			{
				bestSameD = ad;
				bestSame = nh;
			}
			if (d > 0.05f && (std::isnan(bestUp) || nh > bestUp))
				bestUp = nh;
			if (d < -0.05f && (std::isnan(bestDown) || nh < bestDown))
				bestDown = nh;
		}

		float picks[3];
		int nPick = 0;
		auto addUnique = [&](float h) {
			if (std::isnan(h)) return;
			for (int i = 0; i < nPick; ++i)
				if (fabsf(picks[i] - h) < 0.02f) return;
			picks[nPick++] = h;
		};
		addUnique(bestSame);
		addUnique(bestUp);
		addUnique(bestDown);

		for (int i = 0; i < nPick; ++i)
		{
			const int64_t key = MakeNodeKey(nx, nz, QuantizeY(picks[i]));
			if (closedSet && closedSet->find(key) != closedSet->end())
				continue;
			if (openSetLookup)
			{
				auto oit = openSetLookup->find(key);
				if (oit != openSetLookup->end())
				{
					neighbors.push_back(oit->second);
					continue;
				}
			}
			nodePool.emplace_back(nx, nz, picks[i]);
			const int newIdx = (int)nodePool.size() - 1;
			nodePool[newIdx].parent = -1;
			neighbors.push_back(newIdx);
		}
	};

	for (int i = 0; i < 8; i++)
	{
		const int nx = node.x + directions[i][0];
		const int nz = node.z + directions[i][1];
		if (nx < 0 || nx >= 3072 || nz < 0 || nz >= 3072)
			continue;

		const bool isDiagonal = (i >= 4);
		if (isDiagonal)
		{
			const int ox = node.x + directions[i][0];
			const int oz = node.z;
			const int ox2 = node.x;
			const int oz2 = node.z + directions[i][1];
			if (!canApproach(ox, oz, currentHeight) || !canApproach(ox2, oz2, currentHeight))
				continue;
		}

		const bool isGoal = (nx == goalX && nz == goalZ);
		// Terrain-blocked goals stay legal (a door or a stand tile). A character
		// already on the goal is not a legal place to end the path.
		if (isGoal)
		{
			if (agent && IsTileBlockedByHostileUnit(nx, nz, currentHeight, agent))
				continue;
		}
		else if (!canApproach(nx, nz, currentHeight))
		{
			continue;
		}

		emitHeights(nx, nz, getHeights(nx, nz));
	}

	return neighbors;
}

std::vector<Vector3> PathfindingSystem::ReconstructPath(int goalIndex, std::vector<PathNode>& nodePool)
{
	std::vector<Vector3> path;
	int currentIndex = goalIndex;

	while (currentIndex != -1)
	{
		if (currentIndex < 0 || currentIndex >= (int)nodePool.size()) break;
		PathNode& current = nodePool[currentIndex];

		// Tile centers so NPC m_Pos matches draw position (no +0.5 billboard offset).
		Vector3 waypoint;
		waypoint.x = (float)current.x + 0.5f;
		waypoint.y = current.y;
		waypoint.z = (float)current.z + 0.5f;

		path.push_back(waypoint);
		currentIndex = current.parent;
	}

	std::reverse(path.begin(), path.end());
	return path;
}

std::vector<Vector3> PathfindingSystem::SmoothPath(const std::vector<Vector3>& path, const U7Object* agent)
{
	// Cheap tile-step smooth (no full ValidateMove). Skip huge paths.
	if (path.size() <= 2 || path.size() > 96)
		return path;

	auto lineClear = [&](const Vector3& a, const Vector3& b) -> bool {
		// Reject large vertical jumps for smoothed segments.
		if (fabsf(b.y - a.y) > MAX_CLIMBABLE_HEIGHT + 0.05f)
			return false;

		int x0 = (int)floorf(a.x);
		int z0 = (int)floorf(a.z);
		int x1 = (int)floorf(b.x);
		int z1 = (int)floorf(b.z);
		const int dx = abs(x1 - x0);
		const int dz = abs(z1 - z0);
		const int sx = x0 < x1 ? 1 : -1;
		const int sz = z0 < z1 ? 1 : -1;
		int err = dx - dz;
		int x = x0, z = z0;
		float y = a.y;
		const int steps = std::max(dx, dz);
		const float yStep = steps > 0 ? (b.y - a.y) / (float)steps : 0.0f;
		int step = 0;

		while (true)
		{
			if (!this->IsPositionWalkable(x, z, y, agent))
				return false;
			if (x == x1 && z == z1)
				break;
			const int e2 = 2 * err;
			const int px = x;
			const int pz = z;
			if (e2 > -dz) { err -= dz; x += sx; }
			if (e2 < dx) { err += dx; z += sz; }
			// Diagonal step: same no-corner-cutting rule as A* GetNeighbors,
			// or smoothing walks straight through the corner of a wall.
			if (x != px && z != pz)
			{
				if (!this->IsPositionWalkable(x, pz, y, agent) ||
					!this->IsPositionWalkable(px, z, y, agent))
				{
					return false;
				}
			}
			step++;
			y = a.y + yStep * (float)step;
			if (step > 512)
				return false;
		}
		return true;
	};

	std::vector<Vector3> out;
	out.reserve(path.size());
	out.push_back(path.front());

	size_t i = 0;
	while (i < path.size() - 1)
	{
		size_t farthest = i + 1;
		// Greedy: farthest waypoint reachable in a straight tile line.
		for (size_t j = path.size() - 1; j > i + 1; --j)
		{
			if (lineClear(path[i], path[j]))
			{
				farthest = j;
				break;
			}
		}
		out.push_back(path[farthest]);
		i = farthest;
	}
	return out;
}

void PathfindingSystem::CleanupNodes()
{
	for (PathNode* node : m_allocatedNodes)
	{
		delete node;
	}
	m_allocatedNodes.clear();
}

//----------------------------------------------
// High-level chunk-based initial pathfinding
//---------------------------------------------

//  By building a high-level map of which chunk has a clear path to which
//  neighboring chunk, we can assign pathfinding nodes much more quickly.
//
//  We'll still need A* to reach the final destination within a chunk.

bool LineIntersectsAABB3D(Vector3 p1, Vector3 p2, Vector3 boxMin, Vector3 boxMax)
{
	Vector3 dir = Vector3Subtract(p2, p1);

	float tmin = 0.0f;
	float tmax = 1.0f;

	for (int i = 0; i < 3; ++i)
	{
		float p = (&p1.x)[i];
		float d = (&dir.x)[i];

		if (d != 0.0f)
		{
			float t1 = ((&boxMin.x)[i] - p) / d;
			float t2 = ((&boxMax.x)[i] - p) / d;

			if (t1 > t2) std::swap(t1, t2);

			tmin = std::max(tmin, t1);
			tmax = std::min(tmax, t2);

			if (tmin > tmax) return false;
		}
		else if (p < (&boxMin.x)[i] || p >(&boxMax.x)[i])
		{
			return false;
		}
	}

	return true;
}

// Center→center (or any two points): every ground tile on the Bresenham line
// must be walkable (cost < 99). No object AABB checks — doors/NPCs/art boxes
// are irrelevant; the baked ground map already encodes passability.
// If outBlockedX/Z are non-null, fills them with the first blocked tile.
bool LineOfGroundTilesWalkable(PathfindingSystem* sys, int x0, int z0, int x1, int z1,
	int* outBlockedX = nullptr, int* outBlockedZ = nullptr)
{
	if (outBlockedX) *outBlockedX = -1;
	if (outBlockedZ) *outBlockedZ = -1;
	if (!sys)
		return false;

	const int dx = abs(x1 - x0);
	const int dz = abs(z1 - z0);
	const int sx = x0 < x1 ? 1 : -1;
	const int sz = z0 < z1 ? 1 : -1;
	int err = dx - dz;
	int x = x0;
	int z = z0;

	while (true)
	{
		if (!sys->IsGroundTerrainWalkable(x, z))
		{
			if (outBlockedX) *outBlockedX = x;
			if (outBlockedZ) *outBlockedZ = z;
			return false;
		}
		if (x == x1 && z == z1)
			break;
		const int e2 = 2 * err;
		if (e2 > -dz) { err -= dz; x += sx; }
		if (e2 < dx) { err += dx; z += sz; }
	}
	return true;
}

// Legacy name used by chunk canReach — now ground-map only.
bool LineOfTilesIsWalkable3D(Vector3 start, Vector3 end, U7Object** outHitObj = nullptr)
{
	if (outHitObj)
		*outHitObj = nullptr;
	if (!g_pathfindingSystem)
		return false;
	return LineOfGroundTilesWalkable(
		g_pathfindingSystem.get(),
		(int)floorf(start.x), (int)floorf(start.z),
		(int)floorf(end.x), (int)floorf(end.z));
}

bool AreAllTilesInDirectionWalkable(Vector2 start, Dir8 direction)
{
	int startx = start.x;
	int starty = start.y;
	int destx = 0;
	int desty = 0;

	switch (direction)
	{
	case DIR_N:
		destx = 0;
		desty = -1;
		break;

	case DIR_NW:
		destx = -1;
		desty = -1;
		break;

	case DIR_NE:
		destx = 1;
		desty = -1;
		break;

	case DIR_E:
		destx = 1;
		desty = 0;
		break;

	case DIR_SE:
		destx = 1;
		desty = 1;
		break;

	case DIR_S:
		destx = 0;
		desty = 1;
		break;

	case DIR_SW:
		destx = -1;
		desty = 1;
		break;

	case DIR_W:
		destx = -1;
		desty = 0;
		break;
	}

	for (int i = 0; i < 16; ++i)
	{
		startx += destx;
		starty += desty;

		//  Stay on the world, please.
		if (startx < 0) startx = 0;
		if (starty < 0) starty = 0;
		if (startx > 3071) startx = 3071;
		if (starty > 3071) starty = 3071;

		unsigned short shapeframe = g_World[startx][starty];
		int shapeID = shapeframe & 0x3ff;  // Extract shape ID (bits 0-9)
		if (g_objectDataTable[shapeID].m_isNotWalkable)
		{
			return false;
		}
	}
	return true;
}

void PathfindingSystem::Init(const std::string& configfile)
{
	(void)configfile;
	LoadObjectWalkability("Data/object_walkability.csv");
	LoadTerrainCosts("Data/terrain_walkable.csv");

	// Precompute ground cost map + chunk connectivity (world already loaded).
	PopulateChunkPathfindingGrid();
}

void PathfindingSystem::RecordPathCall(PathCallerTag tag, uint64_t ms, int nodesExplored)
{
	const int idx = static_cast<int>(tag);
	if (idx < 0 || idx >= static_cast<int>(PathCallerTag::Count))
		return;
	m_pfCallsByTag[idx].fetch_add(1);
	m_pfMsByTag[idx].fetch_add(ms);
	m_pfNodesByTag[idx].fetch_add(static_cast<uint64_t>(std::max(0, nodesExplored)));
	m_astarTotalCalls.fetch_add(1);
	m_astarTotalMs.fetch_add(ms);

	uint64_t prevMax = m_astarMaxMs.load();
	while (ms > prevMax && !m_astarMaxMs.compare_exchange_weak(prevMax, ms))
	{
	}

	{
		std::lock_guard<std::mutex> lk(m_instrumentMutex);
		double msd = static_cast<double>(ms);
		if (m_astarEmaMs == 0.0)
			m_astarEmaMs = msd;
		else
			m_astarEmaMs = m_astarEmaAlpha * msd + (1.0 - m_astarEmaAlpha) * m_astarEmaMs;
	}
}

std::vector<Vector3> PathfindingSystem::FindPath(Vector3 start, Vector3 end, U7Object* agent,
	bool allowHierarchical, PathCallerTag tag)
{
	// Soft concurrency cap for expensive Full A* (BG kept ≤15 NPC routes).
	// Avatar/party still run; extras from accidental Other callers fail soft.
	const bool isFull = true;
	int inFlight = 0;
	if (isFull)
	{
		inFlight = m_fullAStarInFlight.fetch_add(1) + 1;
		constexpr int kFullAStarCap = 6;
		if (inFlight > kFullAStarCap && tag != PathCallerTag::AvatarParty)
		{
			m_fullAStarInFlight.fetch_sub(1);
			RecordPathCall(tag, 0, 0);
			return {};
		}
	}

	float t0 = GetTime();
	auto path = FindPathInternal(start, end, agent, allowHierarchical, PathSearchKind::Full);
	float elapsed = GetTime() - t0;
	uint64_t ms = static_cast<uint64_t>(elapsed * 1000.0f);
	const int nodes = m_lastPathDiag.nodesExplored;
	RecordPathCall(tag, ms, nodes);
	m_fullAStarInFlight.fetch_sub(1);

	const uint64_t SLOW_ASTAR_MS = 400;
	if (ms >= SLOW_ASTAR_MS)
	{
		AddConsoleString(std::string("A* slow (") + PathCallerTagName(tag) + "): "
			+ std::to_string(ms) + " ms", YELLOW);
	}

	return path;
}

std::vector<Vector3> PathfindingSystem::FindFastPath(Vector3 start, Vector3 goal, U7Object* agent,
	PathCallerTag tag)
{
	float t0 = GetTime();
	auto path = FindPathInternal(start, goal, agent, /*allowHierarchical=*/false, PathSearchKind::Fast);
	float elapsed = GetTime() - t0;
	uint64_t ms = static_cast<uint64_t>(elapsed * 1000.0f);
	RecordPathCall(tag, ms, m_lastPathDiag.nodesExplored);
	return path;
}

bool PathfindingSystem::IsStraightPathClear(Vector3 start, Vector3 goal, const U7Object* agent) const
{
	int x0 = (int)floorf(start.x);
	int z0 = (int)floorf(start.z);
	int x1 = (int)floorf(goal.x);
	int z1 = (int)floorf(goal.z);
	const float y = start.y;

	const int dx = abs(x1 - x0);
	const int dz = abs(z1 - z0);
	const int sx = x0 < x1 ? 1 : -1;
	const int sz = z0 < z1 ? 1 : -1;
	int err = dx - dz;
	int x = x0, z = z0;

	while (true)
	{
		// Endpoints may sit on occupied footprints; only intermediate tiles block.
		if ((x != x0 || z != z0) && (x != x1 || z != z1))
		{
			if (!IsPositionWalkable(x, z, y, agent))
				return false;
		}
		if (x == x1 && z == z1)
			break;
		const int e2 = 2 * err;
		if (e2 > -dz) { err -= dz; x += sx; }
		if (e2 < dx) { err += dx; z += sz; }
	}
	return true;
}

bool PathfindingSystem::ObjectBlocksProjectile(const U7Object* obj)
{
	if (!obj || !obj->m_objectData || !obj->m_shapeData)
		return false;
	if (obj->m_isContained)
		return false;
	if (const_cast<U7Object*>(obj)->GetIsDead())
		return false;
	if (obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC ||
		obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_MONSTER ||
		obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_EGG)
	{
		return false;
	}

	// Glass / stained-glass panes let shots through (including "glass wall").
	if (obj->m_objectData->m_isTranslucent)
		return false;

	const int shapeID = obj->m_shapeData->GetShape();
	if (shapeID >= 0 && IsPassThroughObject(shapeID))
		return false;
	if (shapeID >= 0 && (IsRoofShape(shapeID) || IsMountainTopShape(shapeID)))
		return false;

	if (GetObjectSurfaceY(obj) <= 0.05f)
		return false;

	auto nameContainsI = [](const std::string& name, const char* needle) -> bool {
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

	const std::string& name = obj->m_objectData->m_name;
	const bool namedOccluder =
		nameContainsI(name, "wall") ||
		nameContainsI(name, "portcullis") ||
		nameContainsI(name, "fence") ||
		nameContainsI(name, "cavern") ||
		nameContainsI(name, "fortress") ||
		nameContainsI(name, "iron bars");

	if (shapeID >= 0 && IsNonBlockingWalkSurface(shapeID) && !namedOccluder)
		return false;

	if (obj->m_objectData->m_isDoor)
		return obj->m_objectData->m_height >= 2.0f;

	ObjectWalkability walk = OW_WALKABLE;
	if (g_pathfindingSystem)
		walk = g_pathfindingSystem->GetObjectWalkability(shapeID, obj);

	if (walk == OW_WALKABLE || walk == OW_DOOR)
		return false;

	// Climbable CSV walls (house exteriors): block by name. Tables/desks do not.
	if (walk == OW_CLIMBABLE)
		return namedOccluder && obj->m_objectData->m_height >= 2.0f;

	if (walk != OW_BLOCKING && !obj->m_objectData->m_isNotWalkable)
		return false;

	if (obj->m_objectData->m_height < 2.0f)
		return false;

	return true;
}

bool PathfindingSystem::HasWallLineOfSight(Vector3 start, Vector3 goal) const
{
	int x0 = static_cast<int>(floorf(start.x));
	int z0 = static_cast<int>(floorf(start.z));
	int x1 = static_cast<int>(floorf(goal.x));
	int z1 = static_cast<int>(floorf(goal.z));

	const int dx = abs(x1 - x0);
	const int dz = abs(z1 - z0);
	const int sx = x0 < x1 ? 1 : -1;
	const int sz = z0 < z1 ? 1 : -1;
	int err = dx - dz;
	int x = x0, z = z0;

	auto tileBlocks = [&](int tx, int tz) -> bool {
		if (tx < 0 || tx >= 3072 || tz < 0 || tz >= 3072)
			return true;
		for (const OverlappingObject& ov : GetOverlappingObjects(tx, tz))
		{
			if (ObjectBlocksProjectile(ov.obj))
				return true;
		}
		return false;
	};

	while (true)
	{
		// Endpoints may sit against a wall footprint; only intermediate tiles block.
		if ((x != x0 || z != z0) && (x != x1 || z != z1))
		{
			if (tileBlocks(x, z))
				return false;
		}
		if (x == x1 && z == z1)
			break;
		const int e2 = 2 * err;
		if (e2 > -dz) { err -= dz; x += sx; }
		if (e2 < dx) { err += dx; z += sz; }
	}
	return true;
}

std::vector<Vector3> PathfindingSystem::BuildGreedyChasePath(Vector3 start, Vector3 goal,
	const U7Object* agent, int maxSteps) const
{
	std::vector<Vector3> path;
	int x = (int)floorf(start.x);
	int z = (int)floorf(start.z);
	const int goalX = (int)floorf(goal.x);
	const int goalZ = (int)floorf(goal.z);
	float y = start.y;

	path.push_back(Vector3{ x + 0.5f, y, z + 0.5f });

	auto tryStep = [&](int nx, int nz) -> bool {
		if (nx < 0 || nx >= 3072 || nz < 0 || nz >= 3072)
			return false;
		if (!IsPositionWalkable(nx, nz, y, agent))
			return false;
		x = nx;
		z = nz;
		path.push_back(Vector3{ x + 0.5f, y, z + 0.5f });
		return true;
	};

	for (int step = 0; step < maxSteps; ++step)
	{
		if (x == goalX && z == goalZ)
			break;

		const int dx = (goalX > x) ? 1 : ((goalX < x) ? -1 : 0);
		const int dz = (goalZ > z) ? 1 : ((goalZ < z) ? -1 : 0);

		// Prefer diagonal toward goal, then cardinals, then orthogonal slides.
		bool advanced = false;
		if (dx != 0 && dz != 0)
		{
			if (tryStep(x + dx, z + dz))
				advanced = true;
			else if (tryStep(x + dx, z))
				advanced = true;
			else if (tryStep(x, z + dz))
				advanced = true;
		}
		else if (dx != 0)
		{
			if (tryStep(x + dx, z))
				advanced = true;
			else if (tryStep(x + dx, z + 1))
				advanced = true;
			else if (tryStep(x + dx, z - 1))
				advanced = true;
		}
		else if (dz != 0)
		{
			if (tryStep(x, z + dz))
				advanced = true;
			else if (tryStep(x + 1, z + dz))
				advanced = true;
			else if (tryStep(x - 1, z + dz))
				advanced = true;
		}

		if (!advanced)
			break;
	}

	// Need at least a step beyond start to be useful.
	if (path.size() <= 1)
		return {};
	return path;
}

std::vector<Vector3> PathfindingSystem::FindMonsterChasePath(Vector3 start, Vector3 goal,
	U7Object* agent)
{
	float t0 = GetTime();

	// 1) Straight line if clear → sparse waypoints (start + goal).
	if (IsStraightPathClear(start, goal, agent))
	{
		std::vector<Vector3> path;
		path.push_back(Vector3{ floorf(start.x) + 0.5f, start.y, floorf(start.z) + 0.5f });
		path.push_back(Vector3{ floorf(goal.x) + 0.5f, start.y, floorf(goal.z) + 0.5f });
		float elapsed = GetTime() - t0;
		RecordPathCall(PathCallerTag::Monster, static_cast<uint64_t>(elapsed * 1000.0f), 0);
		return path;
	}

	// 2) Greedy slide toward goal (BG Walker spirit).
	auto greedy = BuildGreedyChasePath(start, goal, agent, 24);
	if (!greedy.empty())
	{
		float elapsed = GetTime() - t0;
		RecordPathCall(PathCallerTag::Monster, static_cast<uint64_t>(elapsed * 1000.0f),
			static_cast<int>(greedy.size()));
		return greedy;
	}

	// 3) Tiny Monster-budget Fast A* — still not climb-aware Full.
	auto path = FindPathInternal(start, goal, agent, /*allowHierarchical=*/false, PathSearchKind::Monster);
	float elapsed = GetTime() - t0;
	RecordPathCall(PathCallerTag::Monster, static_cast<uint64_t>(elapsed * 1000.0f),
		m_lastPathDiag.nodesExplored);
	return path;
}

// Record queue latency (ms) for workloads that are queued before being processed.
// Useful when you later move pathfinding to worker threads: have the producer measure enqueue->dequeue time
// and call this to aggregate queue wait telemetry.
void PathfindingSystem::RecordQueueLatency(uint64_t ms)
{
	m_astarQueueTotalMs.fetch_add(ms);
	m_astarQueueCalls.fetch_add(1);
}

// Implement debug helpers that were declared in the header but missing from the
// previous commit. These must be defined with the exact signatures so the
// linker can resolve calls from other translation units (debug drawing, etc.).

void PathfindingSystem::ClearDebugMarkers()
{
	m_visitedNodeKeys.clear();
	m_finalPathKeys.clear();
}

std::unordered_set<int64_t> PathfindingSystem::CopyVisitedKeys()
{
	std::lock_guard<std::mutex> lk(m_findMutex);
	return m_visitedNodeKeys;
}

bool PathfindingSystem::IsNodeVisited(int x, int z, float y) const
{
	int yidx = QuantizeY(y);
	int64_t k = MakeNodeKey(x, z, yidx);
	return m_visitedNodeKeys.find(k) != m_visitedNodeKeys.end();
}

bool PathfindingSystem::IsNodeOnFinalPath(int x, int z, float y) const
{
	int yidx = QuantizeY(y);
	int64_t k = MakeNodeKey(x, z, yidx);
	return m_finalPathKeys.find(k) != m_finalPathKeys.end();
}

static Vector3 DecodeNodeKeyToWorld(int64_t key)
{
	int x = (int)(key & 0xFFFFF);
	int z = (int)((key >> 20) & 0xFFFFF);
	int yIndex = (int)((key >> 40) & 0xFFFFF);
	// Sign-extend 20-bit yIndex (QuantizeY can be negative for below-ground).
	if (yIndex & 0x80000)
		yIndex |= ~0xFFFFF;
	return Vector3{ x + 0.5f, yIndex / 50.0f, z + 0.5f };
}

void PathfindingSystem::FreezeFailedSearchGraph(int objectId)
{
	// Keep an existing freeze for this unit stable across retries.
	if (m_frozenSearchObjectId == objectId && !m_frozenSearchVisited.empty())
		return;

	const auto& d = m_lastPathDiag;
	FreezeFailedSearchGraph(objectId, CopyVisitedKeys(),
		d.startX, d.startZ, d.goalX, d.goalZ, d.closestX, d.closestZ);
}

void PathfindingSystem::FreezeFailedSearchGraph(int objectId, const std::unordered_set<int64_t>& keys,
	int startX, int startZ, int goalX, int goalZ, int closestX, int closestZ)
{
	// Keep an existing freeze for this unit stable across schedule retries.
	if (m_frozenSearchObjectId == objectId && !m_frozenSearchVisited.empty())
		return;

	m_frozenSearchObjectId = objectId;
	m_frozenSearchVisited.clear();
	m_frozenSearchVisited.reserve(keys.size());
	for (int64_t k : keys)
		m_frozenSearchVisited.push_back(DecodeNodeKeyToWorld(k));

	m_frozenSearchHasMarkers = (startX >= 0 && startZ >= 0 && goalX >= 0 && goalZ >= 0);
	if (m_frozenSearchHasMarkers)
	{
		m_frozenSearchStart = Vector3{ startX + 0.5f, 0.2f, startZ + 0.5f };
		m_frozenSearchGoal = Vector3{ goalX + 0.5f, 0.2f, goalZ + 0.5f };
		if (closestX >= 0 && closestZ >= 0)
			m_frozenSearchClosest = Vector3{ closestX + 0.5f, 0.25f, closestZ + 0.5f };
		else
			m_frozenSearchClosest = m_frozenSearchStart;
	}
}

void PathfindingSystem::ClearFrozenSearchGraph()
{
	m_frozenSearchVisited.clear();
	m_frozenSearchObjectId = -1;
	m_frozenSearchHasMarkers = false;
}

void PathfindingSystem::LoadObjectWalkability(const std::string& filename)
{
	std::ifstream file(filename);
	if (!file.is_open())
	{
		return;
	}

	std::string line;
	int lineNumber = 0;

	while (std::getline(file, line))
	{
		lineNumber++;

		// Skip empty lines
		if (line.empty())
			continue;

		// Skip lines starting with space or #
		if (line[0] == ' ' || line[0] == '#')
			continue;

		// Remove any trailing whitespace or comments
		size_t commentPos = line.find('#');
		if (commentPos != std::string::npos)
			line = line.substr(0, commentPos);

		// Trim trailing whitespace
		line.erase(std::find_if(line.rbegin(), line.rend(), [](unsigned char ch) {
			 return !std::isspace(ch);
		}).base(), line.end());

		if (line.empty())
			continue;

		// Parse two integers separated by comma
		std::istringstream ss(line);
		int shapeID, walkableValue;

		if (ss >> shapeID)
		{
			// Skip the comma and any whitespace
			ss.ignore(1, ',');
			if (ss >> walkableValue)
			{
				m_objectWalkability[shapeID] = ObjectWalkability(walkableValue);
			}
		}
	}
}

bool PathfindingSystem::IsRoofShape(int shapeId)
{
	switch (shapeId)
	{
	// Clay / red tile roofs
	case 156: case 908: case 966:
	// Thatch (TEXT.FLX has no names for these — still roofs)
	case 161: case 162:
	// Slate roofs
	case 164: case 165: case 166: case 167: case 169: case 962: case 963:
	// Wood roofs
	case 170: case 171: case 172: case 173: case 174: case 175: case 176: case 891: case 956:
	// Greenhouse / broken / wagon (still roofs for group/interior purposes)
	case 223: case 853: case 954: case 979:
		return true;
	default:
		return false;
	}
}

bool PathfindingSystem::IsMountainTopShape(int shapeId)
{
	// Exult data/bg/shape_info.txt section mountain_tops (val=1 normal tops).
	// These mark dungeon ceilings; their footprints are "dungeon tiles".
	switch (shapeId)
	{
	case 180: case 182: case 183: case 324: case 969: case 983:
		return true;
	default:
		return false;
	}
}

RoofMaterial PathfindingSystem::GetRoofMaterial(int shapeId)
{
	switch (shapeId)
	{
	case 170: case 171: case 172: case 173: case 174: case 175: case 176: case 891: case 956:
		return RoofMaterial::Wood;
	case 164: case 165: case 166: case 167: case 169: case 962: case 963:
		return RoofMaterial::Slate;
	case 156: case 908: case 966:
		return RoofMaterial::Tile;
	// Unnamed in TEXT.FLX; in-game thatch (cottage west of Trinsic, etc.)
	case 161: case 162:
		return RoofMaterial::Thatch;
	case 223: case 853: case 954: case 979:
		return RoofMaterial::Other;
	default:
		return RoofMaterial::None;
	}
}

const ChunkInfo* PathfindingSystem::GetChunkInfo(int chunkX, int chunkZ) const
{
	if (chunkX < 0 || chunkX >= 192 || chunkZ < 0 || chunkZ >= 192)
	{
		return nullptr;
	}
	return &m_chunkInfoMap[chunkX][chunkZ];
}

bool PathfindingSystem::IsInteriorTile(int worldX, int worldZ) const
{
	if (worldX < 0 || worldX >= 3072 || worldZ < 0 || worldZ >= 3072)
		return false;
	const ChunkInfo& info = m_chunkInfoMap[worldX / 16][worldZ / 16];
	return info.IsInteriorTile(worldX % 16, worldZ % 16);
}

int PathfindingSystem::GetRoofGroupAt(int worldX, int worldZ) const
{
	if (worldX < 0 || worldX >= 3072 || worldZ < 0 || worldZ >= 3072)
		return -1;
	const ChunkInfo& info = m_chunkInfoMap[worldX / 16][worldZ / 16];
	return info.GetRoofGroupAt(worldX % 16, worldZ % 16);
}

int PathfindingSystem::GetRoofTypeAt(int worldX, int worldZ) const
{
	if (worldX < 0 || worldX >= 3072 || worldZ < 0 || worldZ >= 3072)
		return -1;
	return m_chunkInfoMap[worldX / 16][worldZ / 16].GetRoofTypeAt();
}

int PathfindingSystem::GetDungeonCeilingAt(int worldX, int worldZ) const
{
	if (worldX < 0 || worldX >= 3072 || worldZ < 0 || worldZ >= 3072)
		return -1;
	return m_chunkInfoMap[worldX / 16][worldZ / 16].GetDungeonCeilingAt(worldX % 16, worldZ % 16);
}

bool PathfindingSystem::IsDungeonTile(int worldX, int worldZ) const
{
	if (worldX < 0 || worldX >= 3072 || worldZ < 0 || worldZ >= 3072)
		return false;
	return m_chunkInfoMap[worldX / 16][worldZ / 16].IsDungeonTile(worldX % 16, worldZ % 16);
}

void PathfindingSystem::BuildChunkBuildingData()
{
	const int CHUNKS = 192;
	const int dir4[4][2] = { {0, -1}, {1, 0}, {0, 1}, {-1, 0} };

	// Reset building fields (leave walkable/canReach alone if already filled).
	for (int cx = 0; cx < CHUNKS; ++cx)
	{
		PumpBusyFrame();
		for (int cz = 0; cz < CHUNKS; ++cz)
		{
			ChunkInfo& info = m_chunkInfoMap[cx][cz];
			info.hasRoof = false;
			info.roofGroupID = -1;
			info.roofTypeID = -1;
			info.roofMaterial = RoofMaterial::None;
			info.hasDungeon = false;
			for (int tz = 0; tz < 16; ++tz)
			{
				for (int tx = 0; tx < 16; ++tx)
				{
					info.interior[tx][tz] = false;
					info.roofGroupTile[tx][tz] = -1;
					info.dungeonCeiling[tx][tz] = 0;
				}
			}
		}
	}

	// Pass 1: mark roof coverage tiles + per-tile material (for typing).
	// materialGrid: only written where roof present; 0 = none.
	static thread_local std::array<std::array<uint8_t, 3072>, 3072>* s_matGrid = nullptr;
	static thread_local std::array<std::array<uint8_t, 3072>, 3072>* s_roofMask = nullptr;
	if (!s_matGrid)
	{
		s_matGrid = new std::array<std::array<uint8_t, 3072>, 3072>();
		s_roofMask = new std::array<std::array<uint8_t, 3072>, 3072>();
	}
	// Clear only as we write (full clear is expensive); use a generation stamp instead.
	// Full clear of 3072^2 is ~9MB — acceptable once at load.
	for (int z = 0; z < 3072; ++z)
	{
		PumpBusyFrame();
		std::memset((*s_roofMask)[z].data(), 0, 3072);
		std::memset((*s_matGrid)[z].data(), 0, 3072);
	}

	for (const auto& pair : g_objectList)
	{
		PumpBusyFrame();
		U7Object* obj = pair.second.get();
		if (!obj || obj->GetIsDead() || !obj->m_objectData)
		{
			continue;
		}
		const int shape = obj->m_ObjectType;
		if (!IsRoofShape(shape))
		{
			continue;
		}

		const RoofMaterial mat = GetRoofMaterial(shape);
		const uint8_t matByte = static_cast<uint8_t>(mat);

		// Use logical TFA width/depth, NOT the FLAT draw bounding box.
		// Iso roof sprites are large diamonds: SetPos builds bbox from texture size
		// with origin at bottom-right of the art, so the box extends several tiles
		// west/north of m_Pos and over-pops when hugging exterior walls.
		//
		// U7 object coords are the SE (max X / max Z) corner of the footprint; size
		// extends west/north. Same convention as door cost footprints above.
		// Painting +X/+Z from m_Pos was one tile (or more) past the true south/east
		// edge and caused false pop-off when standing just outside bottom/right.
		const int width = std::max(1, static_cast<int>(obj->m_objectData->m_width));
		const int depth = std::max(1, static_cast<int>(obj->m_objectData->m_depth));
		const int maxTileX = static_cast<int>(std::floor(obj->m_Pos.x));
		const int maxTileZ = static_cast<int>(std::floor(obj->m_Pos.z));
		const int minTileX = maxTileX - width + 1;
		const int minTileZ = maxTileZ - depth + 1;

		for (int wz = minTileZ; wz <= maxTileZ; ++wz)
		{
			for (int wx = minTileX; wx <= maxTileX; ++wx)
			{
				if (wx < 0 || wx >= 3072 || wz < 0 || wz >= 3072)
				{
					continue;
				}
				(*s_roofMask)[wz][wx] = 1;
				// Prefer non-Other materials when overlapping.
				uint8_t& cellMat = (*s_matGrid)[wz][wx];
				if (cellMat == 0 || cellMat == static_cast<uint8_t>(RoofMaterial::Other))
				{
					cellMat = matByte;
				}
				else if (matByte != static_cast<uint8_t>(RoofMaterial::Other) && matByte != 0)
				{
					cellMat = matByte;
				}

				const int cx = wx / 16;
				const int cz = wz / 16;
				ChunkInfo& info = m_chunkInfoMap[cx][cz];
				info.hasRoof = true;
				info.interior[wx % 16][wz % 16] = true;
			}
		}
	}

	// Pass 1b: mountain tops mark dungeon ceilings (Exult Map_chunk::setup_dungeon_levels).
	// Footprint tiles get the mountain's placement Y as ceiling lift; max wins on overlap.
	int dungeonTileCount = 0;
	for (const auto& pair : g_objectList)
	{
		PumpBusyFrame();
		U7Object* obj = pair.second.get();
		if (!obj || obj->GetIsDead() || !obj->m_objectData)
		{
			continue;
		}
		if (!IsMountainTopShape(obj->m_ObjectType))
		{
			continue;
		}

		// Ceiling lift: object placement Y (U7 lift units). Clamp 1..31 so 0 stays "not dungeon".
		int ceiling = static_cast<int>(std::lround(obj->m_Pos.y));
		if (ceiling < 1)
		{
			ceiling = 1;
		}
		if (ceiling > 31)
		{
			ceiling = 31;
		}

		const int width = std::max(1, static_cast<int>(obj->m_objectData->m_width));
		const int depth = std::max(1, static_cast<int>(obj->m_objectData->m_depth));
		const int maxTileX = static_cast<int>(std::floor(obj->m_Pos.x));
		const int maxTileZ = static_cast<int>(std::floor(obj->m_Pos.z));
		const int minTileX = maxTileX - width + 1;
		const int minTileZ = maxTileZ - depth + 1;

		for (int wz = minTileZ; wz <= maxTileZ; ++wz)
		{
			for (int wx = minTileX; wx <= maxTileX; ++wx)
			{
				if (wx < 0 || wx >= 3072 || wz < 0 || wz >= 3072)
				{
					continue;
				}
				const int cx = wx / 16;
				const int cz = wz / 16;
				ChunkInfo& info = m_chunkInfoMap[cx][cz];
				unsigned char& cell = info.dungeonCeiling[wx % 16][wz % 16];
				const unsigned char ceilByte = static_cast<unsigned char>(ceiling);
				if (cell == 0)
				{
					cell = ceilByte;
					info.hasDungeon = true;
					++dungeonTileCount;
				}
				else if (ceilByte > cell)
				{
					cell = ceilByte;
				}
			}
		}
	}
	if (dungeonTileCount > 0)
	{
		Log("BuildChunkBuildingData: " + std::to_string(dungeonTileCount) + " dungeon tiles under mountain tops");
	}

	// Pass 2: flood-fill *tiles* that have roof coverage into building groups.
	// Adjacent chunks only share a group if their roof tiles actually touch.
	// This prevents an entire town from becoming one roofGroupID.
	struct GroupStats
	{
		RoofMaterial material = RoofMaterial::None;
		int minX = 3072, minZ = 3072, maxX = -1, maxZ = -1;
		int tileCount = 0;
	};
	std::vector<GroupStats> groups;
	int nextGroup = 0;

	// visited: reuse roof mask destruction — copy mask bits we need via group stamp in roofGroupTile
	// Use a separate visited grid.
	static thread_local std::array<std::array<uint8_t, 3072>, 3072>* s_visited = nullptr;
	if (!s_visited)
	{
		s_visited = new std::array<std::array<uint8_t, 3072>, 3072>();
	}
	for (int z = 0; z < 3072; ++z)
	{
		PumpBusyFrame();
		std::memset((*s_visited)[z].data(), 0, 3072);
	}

	for (int wz = 0; wz < 3072; ++wz)
	{
		PumpBusyFrame();
		for (int wx = 0; wx < 3072; ++wx)
		{
			if (!(*s_roofMask)[wz][wx] || (*s_visited)[wz][wx])
			{
				continue;
			}

			const int groupId = nextGroup++;
			GroupStats stats;
			std::deque<std::pair<int, int>> q;
			q.push_back({ wx, wz });
			(*s_visited)[wz][wx] = 1;

			while (!q.empty())
			{
				PumpBusyFrame();
				const auto [x, z] = q.front();
				q.pop_front();

				const int cx = x / 16;
				const int cz = z / 16;
				const int tx = x % 16;
				const int tz = z % 16;
				m_chunkInfoMap[cx][cz].roofGroupTile[tx][tz] = groupId;

				stats.tileCount++;
				stats.minX = std::min(stats.minX, x);
				stats.minZ = std::min(stats.minZ, z);
				stats.maxX = std::max(stats.maxX, x);
				stats.maxZ = std::max(stats.maxZ, z);
				const auto mat = static_cast<RoofMaterial>((*s_matGrid)[z][x]);
				if (mat != RoofMaterial::None)
				{
					if (stats.material == RoofMaterial::None || stats.material == RoofMaterial::Other)
					{
						stats.material = mat;
					}
					if (mat != RoofMaterial::Other)
					{
						stats.material = mat;
					}
				}

				for (int d = 0; d < 4; ++d)
				{
					const int nx = x + dir4[d][0];
					const int nz = z + dir4[d][1];
					if (nx < 0 || nx >= 3072 || nz < 0 || nz >= 3072)
					{
						continue;
					}
					if (!(*s_roofMask)[nz][nx] || (*s_visited)[nz][nx])
					{
						continue;
					}
					(*s_visited)[nz][nx] = 1;
					q.push_back({ nx, nz });
				}
			}
			groups.push_back(stats);
		}
	}
	m_roofGroupCount = nextGroup;

	// Pass 3: roll up per-chunk primary group / material / type.
	// Primary group = most common roofGroupTile value in the chunk.
	std::unordered_map<uint64_t, int> typeMap;
	int nextType = 0;
	std::vector<int> groupToType(groups.size(), -1);

	for (size_t gi = 0; gi < groups.size(); ++gi)
	{
		const GroupStats& g = groups[gi];
		if (g.maxX < 0)
		{
			continue;
		}
		int w = g.maxX - g.minX + 1;
		int d = g.maxZ - g.minZ + 1;
		int wq = ((w + 3) / 4) * 4;
		int dq = ((d + 3) / 4) * 4;
		int orient = 0;
		if (wq > dq * 6 / 5)
		{
			orient = 1;
		}
		else if (dq > wq * 6 / 5)
		{
			orient = 2;
		}
		if (orient == 2)
		{
			std::swap(wq, dq);
			orient = 1;
		}

		const uint64_t key =
			(static_cast<uint64_t>(static_cast<int>(g.material)) << 40) |
			(static_cast<uint64_t>(wq & 0xFFF) << 28) |
			(static_cast<uint64_t>(dq & 0xFFF) << 16) |
			(static_cast<uint64_t>(orient & 0xF) << 12);

		auto it = typeMap.find(key);
		if (it == typeMap.end())
		{
			typeMap[key] = nextType;
			groupToType[gi] = nextType;
			++nextType;
		}
		else
		{
			groupToType[gi] = it->second;
		}
	}
	m_roofTypeCount = nextType;

	for (int cx = 0; cx < CHUNKS; ++cx)
	{
		PumpBusyFrame();
		for (int cz = 0; cz < CHUNKS; ++cz)
		{
			ChunkInfo& info = m_chunkInfoMap[cx][cz];
			if (!info.hasRoof)
			{
				continue;
			}

			// Count group frequency within chunk.
			std::unordered_map<int, int> freq;
			int bestGroup = -1;
			int bestCount = 0;
			RoofMaterial bestMat = RoofMaterial::None;
			for (int tz = 0; tz < 16; ++tz)
			{
				for (int tx = 0; tx < 16; ++tx)
				{
					const int g = info.roofGroupTile[tx][tz];
					if (g < 0)
					{
						continue;
					}
					const int c = ++freq[g];
					if (c > bestCount)
					{
						bestCount = c;
						bestGroup = g;
					}
				}
			}
			info.roofGroupID = bestGroup;
			if (bestGroup >= 0 && bestGroup < static_cast<int>(groups.size()))
			{
				info.roofMaterial = groups[bestGroup].material;
				if (bestGroup < static_cast<int>(groupToType.size()))
				{
					info.roofTypeID = groupToType[bestGroup];
				}
			}
			(void)bestMat;
		}
	}

	Log("BuildChunkBuildingData: " + std::to_string(m_roofGroupCount) + " roof groups, " +
		std::to_string(m_roofTypeCount) + " roof types");

	BuildViewGroups();
}

void PathfindingSystem::BuildViewGroups()
{
	constexpr int N = kWorldSize;
	// Exult's roof band: anything from 4 lifts over a ground-floor Avatar.
	constexpr float kOverheadLift = 4.0f;

	std::vector<uint8_t> covered(static_cast<size_t>(N) * N, 0);
	int coveredTiles = 0;
	for (const auto& pair : g_objectList)
	{
		U7Object* obj = pair.second.get();
		if (!obj || obj->GetIsDead() || obj->m_isContained || !obj->m_objectData)
			continue;
		if (obj->m_Pos.y < kOverheadLift)
			continue;
		if (obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC ||
			obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_MONSTER ||
			obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_EGG)
		{
			continue;
		}
		// Mountain tops are the dungeon view's business, not buildings.
		if (IsMountainTopShape(obj->m_ObjectType))
			continue;

		// SE-origin footprint (TFA width/depth), as for roof groups.
		const int width = std::max(1, static_cast<int>(obj->m_objectData->m_width));
		const int depth = std::max(1, static_cast<int>(obj->m_objectData->m_depth));
		const int maxTX = static_cast<int>(std::floor(obj->m_Pos.x));
		const int maxTZ = static_cast<int>(std::floor(obj->m_Pos.z));
		for (int tz = maxTZ - depth + 1; tz <= maxTZ; ++tz)
		{
			if (tz < 0 || tz >= N)
				continue;
			for (int tx = maxTX - width + 1; tx <= maxTX; ++tx)
			{
				if (tx < 0 || tx >= N)
					continue;
				uint8_t& c = covered[static_cast<size_t>(tz) * N + tx];
				if (!c)
				{
					c = 1;
					++coveredTiles;
				}
			}
		}
	}
	PumpBusyFrame();

	// Roof pieces always count, wherever they sit.
	for (int z = 0; z < N; ++z)
	{
		for (int x = 0; x < N; ++x)
		{
			if (GetRoofGroupAt(x, z) >= 0)
			{
				uint8_t& c = covered[static_cast<size_t>(z) * N + x];
				if (!c)
				{
					c = 1;
					++coveredTiles;
				}
			}
		}
	}

	// Building numbers are about to change, so open roofs no longer match.
	g_openBuildings.clear();

	m_viewGroup.assign(static_cast<size_t>(N) * N, 0);
	m_viewGroupCount = 0;
	std::vector<int> open;
	const int dir4[4][2] = { {0, -1}, {1, 0}, {0, 1}, {-1, 0} };
	for (int z = 0; z < N; ++z)
	{
		for (int x = 0; x < N; ++x)
		{
			const size_t start = static_cast<size_t>(z) * N + x;
			if (!covered[start] || m_viewGroup[start] != 0)
				continue;
			if (m_viewGroupCount >= 65534)
			{
				Log("BuildViewGroups: too many buildings; the rest are left as open sky");
				break;
			}
			const uint16_t id = static_cast<uint16_t>(++m_viewGroupCount);
			m_viewGroup[start] = id;
			open.clear();
			open.push_back(static_cast<int>(start));
			while (!open.empty())
			{
				const int cur = open.back();
				open.pop_back();
				const int cx = cur % N;
				const int cz = cur / N;
				for (const auto& d : dir4)
				{
					const int nx = cx + d[0];
					const int nz = cz + d[1];
					if (nx < 0 || nx >= N || nz < 0 || nz >= N)
						continue;
					const size_t ni = static_cast<size_t>(nz) * N + nx;
					if (covered[ni] && m_viewGroup[ni] == 0)
					{
						m_viewGroup[ni] = id;
						open.push_back(static_cast<int>(ni));
					}
				}
			}
		}
		if ((z & 255) == 0)
			PumpBusyFrame();
	}
	Log("BuildViewGroups: " + std::to_string(m_viewGroupCount) + " buildings over " +
		std::to_string(coveredTiles) + " covered tiles");
}

int PathfindingSystem::GetViewGroupAt(int worldX, int worldZ) const
{
	if (worldX < 0 || worldX >= kWorldSize || worldZ < 0 || worldZ >= kWorldSize || m_viewGroup.empty())
		return -1;
	return static_cast<int>(m_viewGroup[static_cast<size_t>(worldZ) * kWorldSize + worldX]) - 1;
}

void PathfindingSystem::UpdateBuildingRoofVisibility(float avatarWorldX, float avatarWorldZ, float avatarWorldY)
{
	// Active building = roof group under the avatar's tile (from chunk roofGroupTile data).
	// Only that group's roof pieces hide — not every roofed chunk nearby.
	// Avatar m_Pos is the standing center (same as draw); floor() is the tile they occupy.
	// Height: only pop roofs that are still ABOVE the avatar (indoors). Standing on
	// or above a roof surface must leave that roof visible.
	const int ax = static_cast<int>(std::floor(avatarWorldX));
	const int az = static_cast<int>(std::floor(avatarWorldZ));
	const int activeGroup = GetRoofGroupAt(ax, az);

	const int acx = ax / 16;
	const int acz = az / 16;
	const int radius = 4; // chunks

	for (int cz = acz - radius; cz <= acz + radius; ++cz)
	{
		for (int cx = acx - radius; cx <= acx + radius; ++cx)
		{
			if (cx < 0 || cx >= 192 || cz < 0 || cz >= 192)
			{
				continue;
			}
			const ChunkInfo& info = m_chunkInfoMap[cx][cz];
			if (!info.hasRoof)
			{
				continue;
			}

			// Does this chunk contain any tiles of the active group?
			bool chunkHasActiveGroup = false;
			if (activeGroup >= 0)
			{
				for (int tz = 0; tz < 16 && !chunkHasActiveGroup; ++tz)
				{
					for (int tx = 0; tx < 16; ++tx)
					{
						if (info.roofGroupTile[tx][tz] == activeGroup)
						{
							chunkHasActiveGroup = true;
							break;
						}
					}
				}
			}

			for (U7Object* obj : g_chunkObjectMap[cx][cz])
			{
				if (!obj || !obj->m_objectData)
				{
					continue;
				}
				if (!IsRoofShape(obj->m_ObjectType))
				{
					continue;
				}
				// Respect permanent DONT_DRAW (e.g. morphroof hide list).
				if (obj->m_drawType == ShapeDrawType::OBJECT_DRAW_DONT_DRAW)
				{
					obj->m_Visible = false;
					continue;
				}

				// Roof pop only HIDES roofs of the building under the avatar.
				// Do not force m_Visible = true: the caller's height-cutoff pass
				// (sandbox PGUP/PGDOWN "view floor") may have already hidden upper
				// storeys and roofs. Un-hiding them here made floor view useless.
				if (activeGroup < 0)
				{
					continue;
				}

				// Hide only if this roof piece's logical TFA footprint (SE-origin)
				// overlaps the active building group — same region used when building
				// roofGroupTile. Do not use the iso draw bbox (oversize diamond).
				bool sameBuilding = false;
				const int width = std::max(1, static_cast<int>(obj->m_objectData->m_width));
				const int depth = std::max(1, static_cast<int>(obj->m_objectData->m_depth));
				const int maxTX = static_cast<int>(std::floor(obj->m_Pos.x));
				const int maxTZ = static_cast<int>(std::floor(obj->m_Pos.z));
				const int minTX = maxTX - width + 1;
				const int minTZ = maxTZ - depth + 1;
				for (int tz = minTZ; tz <= maxTZ && !sameBuilding; ++tz)
				{
					for (int tx = minTX; tx <= maxTX; ++tx)
					{
						if (GetRoofGroupAt(tx, tz) == activeGroup)
						{
							sameBuilding = true;
							break;
						}
					}
				}
				if (sameBuilding)
				{
					// Standing surface includes TFA height (see GetObjectSurfaceY).
					const float roofSurfaceY = GetObjectSurfaceY(obj);
					// Small margin so climbing onto the plane doesn't flicker.
					if (avatarWorldY < roofSurfaceY - 0.15f)
					{
						obj->m_Visible = false;
					}
				}
			}

			(void)chunkHasActiveGroup;
		}
	}

}

float PathfindingSystem::GetGroundCost(int worldX, int worldZ) const
{
	if (worldX < 0 || worldX >= kWorldSize || worldZ < 0 || worldZ >= kWorldSize)
		return kImpassableTerrainCost;
	if (!m_groundCostValid || m_groundCost.empty())
		return 1.0f;
	return m_groundCost[worldZ][worldX];
}

bool PathfindingSystem::IsGroundTerrainWalkable(int worldX, int worldZ) const
{
	return GetGroundCost(worldX, worldZ) < kImpassableTerrainCost;
}

bool PathfindingSystem::FindNearestWalkableStand(Vector3 nearPos, float preferY, const U7Object* agent,
	Vector3& outStand, int maxRadius) const
{
	const int gx = (int)floorf(nearPos.x);
	const int gz = (int)floorf(nearPos.z);
	if (maxRadius < 0)
		maxRadius = 0;

	auto tryTile = [&](int tx, int tz) -> bool {
		if (tx < 0 || tx >= kWorldSize || tz < 0 || tz >= kWorldSize)
			return false;
		// Prefer agent feet height for approachability (ground walks).
		const float approachY = preferY;
		if (!IsPositionWalkable(tx, tz, approachY, agent))
			return false;
		float y = preferY;
		auto heights = GetWalkableSurfaceHeights(tx, tz);
		if (!heights.empty())
		{
			y = heights[0];
			float bestD = fabsf(y - preferY);
			for (float h : heights)
			{
				const float d = fabsf(h - preferY);
				if (d < bestD) { bestD = d; y = h; }
			}
		}
		outStand = Vector3{ tx + 0.5f, y, tz + 0.5f };
		return true;
	};

	if (tryTile(gx, gz))
		return true;

	for (int r = 1; r <= maxRadius; ++r)
	{
		for (int dz = -r; dz <= r; ++dz)
		{
			for (int dx = -r; dx <= r; ++dx)
			{
				if (std::max(std::abs(dx), std::abs(dz)) != r)
					continue;
				if (tryTile(gx + dx, gz + dz))
					return true;
			}
		}
	}
	return false;
}

ObjectWalkability PathfindingSystem::GetObjectWalkability(int shapeID, const U7Object* obj) const
{
	auto it = m_objectWalkability.find(shapeID);
	if (it != m_objectWalkability.end())
		return it->second;

	// Unlisted shapes: TFA not-walkable → permanent block; else walk-through.
	if (obj && obj->m_objectData && obj->m_objectData->m_isNotWalkable &&
		!obj->m_objectData->m_isDoor)
	{
		return OW_BLOCKING;
	}
	if (shapeID >= 0 && shapeID < 1024 &&
		g_objectDataTable[shapeID].m_isNotWalkable &&
		!g_objectDataTable[shapeID].m_isDoor)
	{
		return OW_BLOCKING;
	}
	return OW_WALKABLE;
}

float PathfindingSystem::TerrainCostAt(int worldX, int worldZ) const
{
	if (worldX < 0 || worldX >= kWorldSize || worldZ < 0 || worldZ >= kWorldSize)
		return kImpassableTerrainCost;
	if (worldZ >= (int)g_World.size() || worldX >= (int)g_World[worldZ].size())
		return 1.0f;
	const unsigned short shapeframe = g_World[worldZ][worldX];
	const int shapeID = shapeframe & 0x3ff;
	auto it = m_terrainCosts.find(shapeID);
	return (it != m_terrainCosts.end()) ? it->second : 1.0f;
}

bool PathfindingSystem::ShouldStampObjectAsGroundBlocker(const U7Object* obj) const
{
	if (!obj || !obj->m_objectData || !obj->m_shapeData)
		return false;
	if (const_cast<U7Object*>(obj)->GetIsDead() || obj->m_isContained)
		return false;
	if (obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC ||
		obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_MONSTER ||
		obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_EGG)
	{
		return false;
	}

	// Fully sunk / flush barriers (open metal wall / portcullis) sit at or below
	// the terrain plane — do not keep their old upright footprint blocked.
	if (GetObjectSurfaceY(obj) <= 0.05f)
		return false;

	// Only objects sitting on (or barely above) the terrain plane.
	if (obj->m_Pos.y > 0.05f)
		return false;

	// Short props (height < 2) do not block the ground map (open 935 is height 0).
	if (obj->m_objectData->m_height < 2.0f)
		return false;

	const int shapeID = obj->m_shapeData->GetShape();
	const ObjectWalkability walk = GetObjectWalkability(shapeID, obj);
	if (walk == OW_WALKABLE || walk == OW_DOOR)
		return false;
	if (obj->m_objectData->m_isDoor)
		return false;
	if (IsPassThroughObject(shapeID))
		return false;
	if (!obj->m_objectData->m_isNotWalkable && walk != OW_BLOCKING)
		return false;

	return true;
}

void PathfindingSystem::InvalidateGroundCostMap()
{
	m_groundCostValid = false;
	m_walkableCacheValid = false;
	InvalidateGroundStand(0, 0, kWorldSize - 1, kWorldSize - 1);
}

void PathfindingSystem::RefreshGroundCostAround(int worldX, int worldZ, int radius)
{
	if (radius < 0)
		radius = 0;

	if (!m_groundCostValid || m_groundCost.empty())
	{
		PopulateGroundCostMap();
		return;
	}

	const int x0 = worldX - radius;
	const int x1 = worldX + radius;
	const int z0 = worldZ - radius;
	const int z1 = worldZ + radius;

	// Objects' footprints run west/north from their SE-corner position, so the
	// stand cache clears a little further that way than the cost stamps.
	InvalidateGroundStand(x0 - 4, z0 - 4, x1, z1);

	for (int z = z0; z <= z1; ++z)
	{
		if (z < 0 || z >= kWorldSize)
			continue;
		for (int x = x0; x <= x1; ++x)
		{
			if (x < 0 || x >= kWorldSize)
				continue;

			m_groundCost[z][x] = TerrainCostAt(x, z);

			auto overlapping = GetOverlappingObjects(x, z);
			for (const auto& ov : overlapping)
			{
				if (!ShouldStampObjectAsGroundBlocker(ov.obj))
					continue;
				m_groundCost[z][x] = kImpassableTerrainCost;
				break;
			}
		}
	}
}

void PathfindingSystem::PopulateGroundCostMap()
{
	m_groundCostValid = false;
	m_walkableCacheValid = false;

	m_groundCost.assign(kWorldSize, std::vector<float>(kWorldSize, 1.0f));
	InvalidateGroundStand(0, 0, kWorldSize - 1, kWorldSize - 1);

	const int worldZMax = std::min(kWorldSize, (int)g_World.size());
	for (int z = 0; z < worldZMax; ++z)
	{
		PumpBusyFrame();
		const int worldXMax = std::min(kWorldSize, (int)g_World[z].size());
		for (int x = 0; x < worldXMax; ++x)
			m_groundCost[z][x] = TerrainCostAt(x, z);
	}

	// Stamp tall ground solids (walls, closed metal barriers, etc.).
	BakeBlockingObjectsIntoGroundCost();

	m_groundCostValid = true;
	m_walkableCacheValid = true;
	AddConsoleString("Ground cost map populated (" + std::to_string(kWorldSize) + "x" +
		std::to_string(kWorldSize) + ") from terrain + tall ground solids", GREEN);
}

void PathfindingSystem::BakeBlockingObjectsIntoGroundCost()
{
	if (m_groundCost.empty())
		return;

	int blockedTiles = 0;
	int blockingObjects = 0;

	for (const auto& pair : g_objectList)
	{
		PumpBusyFrame();
		U7Object* obj = pair.second.get();
		if (!ShouldStampObjectAsGroundBlocker(obj))
			continue;

		const int w = std::max(1, static_cast<int>(obj->m_objectData->m_width));
		const int d = std::max(1, static_cast<int>(obj->m_objectData->m_depth));
		const int maxTileX = static_cast<int>(std::floor(obj->m_Pos.x));
		const int maxTileZ = static_cast<int>(std::floor(obj->m_Pos.z));
		const int minTileX = maxTileX - w + 1;
		const int minTileZ = maxTileZ - d + 1;

		++blockingObjects;
		for (int z = minTileZ; z <= maxTileZ; ++z)
		{
			if (z < 0 || z >= kWorldSize)
				continue;
			for (int x = minTileX; x <= maxTileX; ++x)
			{
				if (x < 0 || x >= kWorldSize)
					continue;
				if (m_groundCost[z][x] < kImpassableTerrainCost)
				{
					m_groundCost[z][x] = kImpassableTerrainCost;
					++blockedTiles;
				}
			}
		}
	}

	AddConsoleString("Ground cost: stamped " + std::to_string(blockingObjects) +
		" tall ground solids onto " + std::to_string(blockedTiles) + " tiles", GREEN);
}

std::vector<std::string> PathfindingSystem::DescribeGroundBlockersAt(int worldX, int worldZ) const
{
	std::vector<std::string> out;
	for (const auto& pair : g_objectList)
	{
		U7Object* obj = pair.second.get();
		if (!ShouldStampObjectAsGroundBlocker(obj))
			continue;

		const int w = std::max(1, static_cast<int>(obj->m_objectData->m_width));
		const int d = std::max(1, static_cast<int>(obj->m_objectData->m_depth));
		const int maxTileX = static_cast<int>(std::floor(obj->m_Pos.x));
		const int maxTileZ = static_cast<int>(std::floor(obj->m_Pos.z));
		const int minTileX = maxTileX - w + 1;
		const int minTileZ = maxTileZ - d + 1;
		if (worldX < minTileX || worldX > maxTileX || worldZ < minTileZ || worldZ > maxTileZ)
			continue;

		std::ostringstream oss;
		oss << "id=" << obj->m_ID
			<< " shape=" << obj->m_shapeData->GetShape();
		if (obj->m_objectData && !obj->m_objectData->m_name.empty())
			oss << " name=\"" << obj->m_objectData->m_name << "\"";
		oss << " pos=(" << obj->m_Pos.x << "," << obj->m_Pos.y << "," << obj->m_Pos.z << ")"
			<< " tfa=" << w << "x" << d
			<< " footprint=[" << minTileX << ".." << maxTileX << ","
			<< minTileZ << ".." << maxTileZ << "]"
			<< " height=" << obj->m_objectData->m_height
			<< " notWalk=" << (obj->m_objectData->m_isNotWalkable ? 1 : 0);
		out.push_back(oss.str());
	}
	return out;
}

void PathfindingSystem::PopulateChunkPathfindingGrid()
{
	const int CHUNKS = 192;

	// Terrain costs + static OW_BLOCKING bake (before canReach samples the map).
	PopulateGroundCostMap();

	// Direction offsets indexed by Dir8 (N, NE, E, SE, S, SW, W, NW).
	const int dirOffsets[8][2] = {
		{0, -1}, {1, -1}, {1, 0}, {1, 1},
		{0, 1},  {-1, 1}, {-1, 0}, {-1, -1}
	};
	// Experiment: chunk graph is 4-connected (NSEW only). Diagonals stay false.
	const int cardinalDirs[4] = { DIR_N, DIR_E, DIR_S, DIR_W };

	// Connectivity: center→center is walkable iff every ground tile on the line is.
	for (int cx = 0; cx < CHUNKS; ++cx)
	{
		PumpBusyFrame();
		for (int cz = 0; cz < CHUNKS; ++cz)
		{
			ChunkInfo& info = m_chunkInfoMap[cx][cz];
			for (int d = 0; d < 8; ++d)
				info.canReach[d] = false;

			const int x0 = cx * 16 + 8;
			const int z0 = cz * 16 + 8;

			for (int di = 0; di < 4; ++di)
			{
				const int d = cardinalDirs[di];
				const int ncx = cx + dirOffsets[d][0];
				const int ncz = cz + dirOffsets[d][1];

				if (ncx < 0 || ncx >= CHUNKS || ncz < 0 || ncz >= CHUNKS)
					continue;

				const int x1 = ncx * 16 + 8;
				const int z1 = ncz * 16 + 8;
				info.canReach[d] = LineOfGroundTilesWalkable(this, x0, z0, x1, z1);
			}
		}
	}

	// Roof groups, types, and interior tiles (needs world objects present).
	BuildChunkBuildingData();
}

// ============================================================================
// NPC path search (schedules and activities, every NPC in the world)
// ============================================================================

namespace
{
	const float kNpcStepLimit = MAX_CLIMBABLE_HEIGHT + 0.05f;
	constexpr float kNpcForeignInteriorCost = 1.5f;
	constexpr float kNpcClimbCost = 1.0f;
	// Expansions per search. Past this the walk is returned in legs (outPartial).
	constexpr int kNpcNodeBudget = 20000;
	// Half a body's width: straightened segments keep this clear of blocked tiles.
	constexpr float kNpcBodyHalfWidth = 0.3f;
	// Straightening looks this many waypoints ahead (keeps it cheap on long walks).
	constexpr int kNpcSmoothLookahead = 24;

	inline int NpcTileKey(int x, int z)
	{
		return z * PathfindingSystem::kWorldSize + x;
	}

	inline float NpcOctile(int x1, int z1, int x2, int z2)
	{
		const int dx = std::abs(x2 - x1);
		const int dz = std::abs(z2 - z1);
		const int mn = std::min(dx, dz);
		const int mx = std::max(dx, dz);
		return (float)(mx - mn) + 1.41421356f * (float)mn;
	}
}

uint8_t PathfindingSystem::ComputeGroundStand(int worldX, int worldZ) const
{
	if (worldX < 0 || worldX >= kWorldSize || worldZ < 0 || worldZ >= kWorldSize)
		return kStandBlocked;

	const auto overlapping = GetOverlappingObjects(worldX, worldZ);
	for (const auto& ov : overlapping)
	{
		if (ov.obj && ov.obj->m_objectData && ov.obj->m_objectData->m_isDoor)
			return kStandDoor;
	}

	const auto heights = GetWalkableSurfaceHeightsFromObjects(overlapping);
	float best = 0.0f;
	float bestAbs = 1e9f;
	for (float h : heights)
	{
		const float ah = fabsf(h);
		if (ah > kNpcStepLimit || ah >= bestAbs)
			continue;
		if (CanStandOnSurface(worldX, worldZ, h, nullptr, overlapping))
		{
			best = h;
			bestAbs = ah;
		}
	}
	if (bestAbs > 1e8f)
		return kStandBlocked;

	const long code = std::lround(std::max(0.0f, best) * 10.0f);
	return static_cast<uint8_t>(std::min(250L, code));
}

bool PathfindingSystem::GetGroundStand(int worldX, int worldZ, float& outY, bool& outHasDoor) const
{
	outY = 0.0f;
	outHasDoor = false;
	if (worldX < 0 || worldX >= kWorldSize || worldZ < 0 || worldZ >= kWorldSize)
		return false;
	if (g_World.empty())
		return false;

	if (m_groundStand.empty())
		m_groundStand.assign((size_t)kWorldSize * kWorldSize, kStandUnknown);

	uint8_t code = m_groundStand[(size_t)NpcTileKey(worldX, worldZ)];
	if (code == kStandUnknown)
	{
		code = ComputeGroundStand(worldX, worldZ);
		// Only keep answers built on a finished ground-cost map.
		if (m_groundCostValid)
			m_groundStand[(size_t)NpcTileKey(worldX, worldZ)] = code;
	}

	if (code == kStandBlocked)
		return false;
	if (code == kStandDoor)
	{
		outHasDoor = true;
		return true;
	}
	outY = (float)code * 0.1f;
	return true;
}

void PathfindingSystem::InvalidateGroundStand(int minX, int minZ, int maxX, int maxZ)
{
	if (m_groundStand.empty())
		return;
	minX = std::max(0, minX);
	minZ = std::max(0, minZ);
	maxX = std::min(kWorldSize - 1, maxX);
	maxZ = std::min(kWorldSize - 1, maxZ);
	if (minX > maxX || minZ > maxZ)
		return;
	for (int z = minZ; z <= maxZ; ++z)
	{
		std::memset(&m_groundStand[(size_t)NpcTileKey(minX, z)], kStandUnknown,
			(size_t)(maxX - minX + 1));
	}
}

U7Object* PathfindingSystem::FindDoorAt(int worldX, int worldZ) const
{
	for (const auto& ov : GetOverlappingObjects(worldX, worldZ))
	{
		if (ov.obj && ov.obj->m_objectData && ov.obj->m_objectData->m_isDoor)
			return ov.obj;
	}
	return nullptr;
}

bool PathfindingSystem::IsDoorClosed(const U7Object* door)
{
	if (!door || !door->m_objectData || !door->m_objectData->m_isDoor || !g_pathfindingSystem)
		return false;

	const int w = std::max(1, (int)door->m_objectData->m_width);
	const int d = std::max(1, (int)door->m_objectData->m_depth);
	const int tx = (int)floorf(door->m_Pos.x);
	const int tz = (int)floorf(door->m_Pos.z);

	int beforeX, beforeZ, afterX, afterZ;
	if (w > d)
	{
		beforeX = tx - w;
		beforeZ = tz;
		afterX = tx + 1;
		afterZ = tz;
	}
	else
	{
		beforeX = tx;
		beforeZ = tz - d;
		afterX = tx;
		afterZ = tz + 1;
	}

	// Walls are tall ground solids, stamped impassable in the ground-cost map.
	// In a double door one side of each leaf is the other leaf, not a wall, so
	// a closed leaf lying in line with this one counts as blocking that side.
	const bool horizontal = w > d;
	auto sideBlocked = [&](int x, int z)
	{
		if (!g_pathfindingSystem->IsGroundTerrainWalkable(x, z))
			return true;
		for (const auto& ov : g_pathfindingSystem->GetOverlappingObjects(x, z))
		{
			const U7Object* other = ov.obj;
			if (!other || other == door || !other->m_objectData || !other->m_objectData->m_isDoor)
				continue;
			const int ow = std::max(1, (int)other->m_objectData->m_width);
			const int od = std::max(1, (int)other->m_objectData->m_depth);
			if ((ow > od) != horizontal)
				continue;
			// Same wall line: a horizontal leaf shares the row, a vertical one the column.
			const int otx = (int)floorf(other->m_Pos.x);
			const int otz = (int)floorf(other->m_Pos.z);
			if (horizontal ? otz == tz : otx == tx)
				return true;
		}
		return false;
	};
	return sideBlocked(beforeX, beforeZ) && sideBlocked(afterX, afterZ);
}

bool PathfindingSystem::CanAgentOpenDoors(const U7Object* agent)
{
	if (!agent)
		return true;
	if (agent->m_UnitType != U7Object::UnitTypes::UNIT_TYPE_NPC &&
		agent->m_UnitType != U7Object::UnitTypes::UNIT_TYPE_MONSTER)
	{
		return true;
	}

	// Shapes with no MONSTERS.DAT row use the default intelligence of 10.
	int intelligence = 10;
	for (const MonsterData& md : g_monsterData)
	{
		if ((int)md.m_shape == agent->m_ObjectType)
		{
			intelligence = (int)md.m_intelligence;
			break;
		}
	}
	return intelligence >= 6;
}

bool PathfindingSystem::DoorStepCost(int worldX, int worldZ, const U7Object* agent, float& outExtraCost) const
{
	outExtraCost = 0.0f;

	// Locked doors and anything else solid on the tile.
	if (!CheckTileWalkable(worldX, worldZ, 0.0f, nullptr))
		return false;

	U7Object* door = FindDoorAt(worldX, worldZ);
	if (!door)
		return true;

	const bool closed = IsDoorClosed(door);
	if (closed && !CanAgentOpenDoors(agent))
		return false;

	// Exult check_blocking: closed doors are passable but avoided.
	outExtraCost = closed ? 2.0f : 0.5f;
	return true;
}

bool PathfindingSystem::SameBuilding(int x1, int z1, int x2, int z2) const
{
	return GetRoofGroupAt(x1, z1) == GetRoofGroupAt(x2, z2);
}

bool PathfindingSystem::FindStandNear(int worldX, int worldZ, int radius, int preferGroup,
	Vector3& outStand) const
{
	bool found = false;
	float bestScore = 1e30f;
	for (int r = 0; r <= radius; ++r)
	{
		for (int dz = -r; dz <= r; ++dz)
		{
			for (int dx = -r; dx <= r; ++dx)
			{
				if (std::max(std::abs(dx), std::abs(dz)) != r)
					continue;
				const int tx = worldX + dx;
				const int tz = worldZ + dz;
				float y;
				bool door;
				if (!GetGroundStand(tx, tz, y, door) || door)
					continue;

				// Same building first, then nearest ring, then straight-line distance.
				const bool sameGroup = (GetRoofGroupAt(tx, tz) == preferGroup);
				const float score = (sameGroup ? 0.0f : 1000.0f) + (float)r * 10.0f +
					sqrtf((float)(dx * dx + dz * dz));
				if (score < bestScore)
				{
					bestScore = score;
					outStand = Vector3{ tx + 0.5f, y, tz + 0.5f };
					found = true;
				}
			}
		}
	}
	return found;
}

bool PathfindingSystem::CanNpcEnterTile(int worldX, int worldZ, float agentBaseY, const U7Object* agent,
	float* outStandY) const
{
	if (agentBaseY <= kNpcStepLimit)
	{
		float y;
		bool door;
		if (!GetGroundStand(worldX, worldZ, y, door))
			return false;
		if (door)
		{
			float extra;
			if (!DoorStepCost(worldX, worldZ, agent, extra))
				return false;
			y = 0.0f;
		}
		if (fabsf(y - agentBaseY) > kNpcStepLimit)
			return false;
		if (outStandY)
			*outStandY = y;
		return true;
	}

	// Upper floors / roofs: the live climb-aware test.
	if (!CheckTileWalkable(worldX, worldZ, agentBaseY, nullptr))
		return false;
	if (outStandY)
	{
		*outStandY = PickClosestSurface(const_cast<PathfindingSystem*>(this), worldX, worldZ, agentBaseY);
	}
	return true;
}

bool PathfindingSystem::IsNpcSegmentClear(const Vector3& a, const Vector3& b) const
{
	if (fabsf(a.y - b.y) > 0.05f)
		return false;

	const float dx = b.x - a.x;
	const float dz = b.z - a.z;
	const float len = sqrtf(dx * dx + dz * dz);
	if (len < 1e-4f)
		return true;

	const float px = -dz / len * kNpcBodyHalfWidth;
	const float pz = dx / len * kNpcBodyHalfWidth;
	const int steps = (int)ceilf(len / 0.1f);
	int lastKey[3] = { -1, -1, -1 };

	for (int i = 0; i <= steps; ++i)
	{
		const float t = (float)i / (float)steps;
		const float cx = a.x + dx * t;
		const float cz = a.z + dz * t;
		for (int o = 0; o < 3; ++o)
		{
			const float side = (float)(o - 1);
			const int tx = (int)floorf(cx + px * side);
			const int tz = (int)floorf(cz + pz * side);
			const int key = NpcTileKey(tx, tz);
			if (key == lastKey[o])
				continue;
			lastKey[o] = key;

			float y;
			bool door;
			// Doors stay explicit waypoints so the walker opens them in order.
			if (!GetGroundStand(tx, tz, y, door) || door)
				return false;
			if (fabsf(y - a.y) > 0.05f)
				return false;
		}
	}
	return true;
}

std::vector<Vector3> PathfindingSystem::SmoothNpcPath(const std::vector<Vector3>& path) const
{
	if (path.size() <= 2)
		return path;

	std::vector<Vector3> out;
	out.reserve(path.size());
	out.push_back(path.front());

	const size_t n = path.size();
	size_t i = 0;
	while (i < n - 1)
	{
		size_t farthest = i + 1;
		const size_t limit = std::min(n - 1, i + (size_t)kNpcSmoothLookahead);
		for (size_t j = limit; j > i + 1; --j)
		{
			if (IsNpcSegmentClear(path[i], path[j]))
			{
				farthest = j;
				break;
			}
		}
		out.push_back(path[farthest]);
		i = farthest;
	}
	return out;
}

std::vector<Vector3> PathfindingSystem::FindNpcPath(Vector3 start, Vector3 goal, const U7Object* agent,
	bool& outPartial)
{
	outPartial = false;
	const double t0 = GetTime();

	std::vector<Vector3> path;
	if (start.y <= kNpcStepLimit && goal.y <= kNpcStepLimit)
	{
		path = FindNpcGroundPath(start, goal, agent, outPartial);
	}
	else
	{
		// Upstairs bedrooms, roofs: climb-aware search with the same door,
		// building and goal rules (no chunk hops).
		path = FindPathInternal(start, goal, agent, false, PathSearchKind::Full);
	}

	const uint64_t ms = (uint64_t)((GetTime() - t0) * 1000.0);
	RecordPathCall(PathCallerTag::ScheduleFast, ms, m_lastPathDiag.nodesExplored);
	return path;
}

namespace
{
	// Search window for one NPC ground search, reused between searches.
	// 256x256 tiles covers town-sized detours around the start and goal; a walk
	// that leaves the window comes back as a leg (outPartial) and continues
	// from its end. Generation stamps make "clearing" it free.
	struct NpcSearchWindow
	{
		static constexpr int kSize = 256;
		static constexpr int kCells = kSize * kSize;

		uint32_t generation = 0;
		std::vector<uint32_t> nodeStamp = std::vector<uint32_t>(kCells, 0);
		std::vector<float> g = std::vector<float>(kCells, 0.0f);
		std::vector<float> y = std::vector<float>(kCells, 0.0f);
		std::vector<int> parent = std::vector<int>(kCells, -1);
		std::vector<uint8_t> closed = std::vector<uint8_t>(kCells, 0);

		std::vector<uint32_t> tileStamp = std::vector<uint32_t>(kCells, 0);
		std::vector<uint8_t> tileOk = std::vector<uint8_t>(kCells, 0);
		std::vector<float> tileY = std::vector<float>(kCells, 0.0f);
		std::vector<float> tileExtra = std::vector<float>(kCells, 0.0f);

		void NextGeneration()
		{
			if (++generation == 0)
			{
				std::fill(nodeStamp.begin(), nodeStamp.end(), 0u);
				std::fill(tileStamp.begin(), tileStamp.end(), 0u);
				generation = 1;
			}
		}
	};

	NpcSearchWindow& GetNpcSearchWindow()
	{
		static NpcSearchWindow window;
		return window;
	}
}

std::vector<Vector3> PathfindingSystem::FindNpcGroundPath(Vector3 start, Vector3 goal, const U7Object* agent,
	bool& outPartial)
{
	outPartial = false;

	PathDiag diag{};
	const int startX = (int)floorf(start.x);
	const int startZ = (int)floorf(start.z);
	int goalX = (int)floorf(goal.x);
	int goalZ = (int)floorf(goal.z);
	diag.startX = startX;
	diag.startZ = startZ;
	diag.goalX = goalX;
	diag.goalZ = goalZ;
	diag.manhattan = std::abs(goalX - startX) + std::abs(goalZ - startZ);

	auto finish = [&](std::vector<Vector3> result) {
		diag.success = !result.empty();
		std::lock_guard<std::mutex> lk(m_findMutex);
		m_visitedNodeKeys.clear();
		m_finalPathKeys.clear();
		m_lastPathDiag = diag;
		return result;
	};

	if (startX < 0 || startX >= kWorldSize || startZ < 0 || startZ >= kWorldSize ||
		goalX < 0 || goalX >= kWorldSize || goalZ < 0 || goalZ >= kWorldSize)
	{
		return finish({});
	}

	// Goal nobody can stand on: nearest stand in the goal's building.
	const int goalGroup = GetRoofGroupAt(goalX, goalZ);
	{
		float y;
		bool door;
		float extra;
		const bool goalOk = GetGroundStand(goalX, goalZ, y, door) &&
			(!door || DoorStepCost(goalX, goalZ, agent, extra));
		if (!goalOk)
		{
			Vector3 stand;
			if (!FindStandNear(goalX, goalZ, 3, goalGroup, stand))
				return finish({});
			goalX = (int)floorf(stand.x);
			goalZ = (int)floorf(stand.z);
			diag.goalX = goalX;
			diag.goalZ = goalZ;
		}
	}
	diag.goalWalkable = true;
	diag.startWalkable = true;

	float startY = start.y;
	{
		float y;
		bool door;
		if (GetGroundStand(startX, startZ, y, door))
			startY = door ? 0.0f : y;
	}

	if (startX == goalX && startZ == goalZ)
	{
		float y = 0.0f;
		bool door;
		GetGroundStand(goalX, goalZ, y, door);
		diag.closestDistToGoal = 0.0f;
		diag.closestX = goalX;
		diag.closestZ = goalZ;
		return finish({ Vector3{ goalX + 0.5f, door ? 0.0f : y, goalZ + 0.5f } });
	}

	// Place the window: centered between start and goal when both fit with a
	// margin; otherwise reaching from the start toward the goal.
	constexpr int kSize = NpcSearchWindow::kSize;
	constexpr int kMargin = 32;
	int centerX = (startX + goalX) / 2;
	int centerZ = (startZ + goalZ) / 2;
	const int half = kSize / 2 - kMargin;
	if (std::abs(goalX - startX) > 2 * half || std::abs(goalZ - startZ) > 2 * half)
	{
		const float dx = (float)(goalX - startX);
		const float dz = (float)(goalZ - startZ);
		const float len = sqrtf(dx * dx + dz * dz);
		centerX = startX + (int)(dx / len * (float)half);
		centerZ = startZ + (int)(dz / len * (float)half);
	}
	const int originX = centerX - kSize / 2;
	const int originZ = centerZ - kSize / 2;
	auto inWindow = [&](int x, int z) {
		return x >= originX && x < originX + kSize && z >= originZ && z < originZ + kSize &&
			x >= 0 && x < kWorldSize && z >= 0 && z < kWorldSize;
	};
	auto cell = [&](int x, int z) { return (z - originZ) * kSize + (x - originX); };

	NpcSearchWindow& win = GetNpcSearchWindow();
	win.NextGeneration();
	const uint32_t gen = win.generation;

	// Per-search tile answers: passable?, stand height, extra (door) cost.
	auto tileOk = [&](int x, int z) -> bool {
		const int c = cell(x, z);
		if (win.tileStamp[c] != gen)
		{
			win.tileStamp[c] = gen;
			float y;
			bool door;
			float extra = 0.0f;
			bool ok = GetGroundStand(x, z, y, door);
			if (ok && door)
			{
				ok = DoorStepCost(x, z, agent, extra);
				y = 0.0f;
			}
			win.tileOk[c] = ok ? 1 : 0;
			win.tileY[c] = y;
			win.tileExtra[c] = extra;
		}
		return win.tileOk[c] != 0;
	};

	const bool goalInWindow = inWindow(goalX, goalZ);
	const int startGroup = GetRoofGroupAt(startX, startZ);

	// People in chairs and beds stay put, so route round them from the start.
	std::vector<const U7Object*> seated;
	for (const auto& npc : g_NPCData)
	{
		const U7Object* unit = npc.second ? GetObjectFromID(npc.second->m_objectID) : nullptr;
		if (unit && unit != agent && IsSeatedUnit(unit)
			&& inWindow((int)std::floor(unit->m_Pos.x), (int)std::floor(unit->m_Pos.z)))
			seated.push_back(unit);
	}
	auto seatedOn = [&](int x, int z, float y) {
		for (const U7Object* unit : seated)
		{
			if (UnitFeetOnTile(unit, x, z, y))
				return true;
		}
		return false;
	};

	// Octile distance to the goal at unit cost. Roads (0.8) make this slightly
	// optimistic-in-reverse, which keeps searches narrow; paths still prefer
	// roads where they run the right way.
	auto heuristic = [&](int x, int z) {
		return NpcOctile(x, z, goalX, goalZ);
	};

	// Exult Actor_pathfinder_client::get_max_cost: about 3x the estimate.
	const float maxCost = std::max(heuristic(startX, startZ) * 3.0f, 96.0f);

	using OpenEntry = std::pair<float, int>;
	std::priority_queue<OpenEntry, std::vector<OpenEntry>, std::greater<OpenEntry>> open;

	auto touch = [&](int c) {
		if (win.nodeStamp[c] != gen)
		{
			win.nodeStamp[c] = gen;
			win.g[c] = 1e30f;
			win.parent[c] = -1;
			win.closed[c] = 0;
		}
	};

	const int startCell = cell(startX, startZ);
	touch(startCell);
	win.g[startCell] = 0.0f;
	win.y[startCell] = startY;
	open.push({ heuristic(startX, startZ), startCell });

	static const int kDirs[8][2] = {
		{ 0, -1 }, { 1, 0 }, { 0, 1 }, { -1, 0 },
		{ 1, -1 }, { 1, 1 }, { -1, 1 }, { -1, -1 }
	};

	int expansions = 0;
	bool found = false;
	bool budgetHit = false;     // node budget ran out
	bool reachedEdge = false;   // the search wanted to leave the window
	const int goalCell = goalInWindow ? cell(goalX, goalZ) : -1;
	int bestCell = startCell;
	float bestH = heuristic(startX, startZ);

	while (!open.empty())
	{
		const OpenEntry top = open.top();
		open.pop();
		const int c = top.second;
		if (win.closed[c])
			continue;

		const int cx = originX + c % kSize;
		const int cz = originZ + c / kSize;
		const float h = heuristic(cx, cz);
		// Stale queue entry (a cheaper route to this tile was found later).
		if (top.first > win.g[c] + h + 1e-3f)
			continue;

		// Exult gives up once the cheapest open route would cost more than about
		// 3x the straight-line estimate: the goal is walled off, or nearly so.
		if (top.first > maxCost)
			break;
		// Node budget only: a long walk that is still going. Return a leg.
		if (expansions >= kNpcNodeBudget)
		{
			budgetHit = true;
			break;
		}

		win.closed[c] = 1;
		++expansions;

		if (c == goalCell)
		{
			found = true;
			break;
		}
		if (h < bestH)
		{
			bestH = h;
			bestCell = c;
		}

		const float curG = win.g[c];
		const float curY = win.y[c];

		for (int d = 0; d < 8; ++d)
		{
			const int nx = cx + kDirs[d][0];
			const int nz = cz + kDirs[d][1];
			if (!inWindow(nx, nz))
			{
				// The walk continues past the window: the best tile on this
				// side of it becomes the end of a leg.
				reachedEdge = true;
				continue;
			}

			if (!tileOk(nx, nz))
				continue;
			const int nc = cell(nx, nz);
			const float ny = win.tileY[nc];
			if (fabsf(ny - curY) > kNpcStepLimit)
				continue;

			const bool diagonal = (d >= 4);
			// No cutting wall corners: both orthogonal neighbors must be open.
			if (diagonal && (!tileOk(nx, cz) || !tileOk(cx, nz)))
				continue;

			touch(nc);
			if (win.closed[nc])
				continue;

			// Characters only matter right beside the walker; anyone further off
			// will have moved by the time we get there.
			if (nc != goalCell && agent &&
				std::max(std::abs(nx - startX), std::abs(nz - startZ)) <= 2 &&
				IsTileOccupiedByAnotherUnit(nx, nz, ny, agent))
			{
				continue;
			}
			if (nc != goalCell && !seated.empty() && seatedOn(nx, nz, ny))
				continue;

			float cost = GetGroundCost(nx, nz);
			// 99 here means the terrain is water/void but an object (bridge,
			// deck, floor) gives a surface to stand on.
			if (cost >= kImpassableTerrainCost || cost <= 0.0f)
				cost = 1.0f;
			cost += win.tileExtra[nc];
			const int group = GetRoofGroupAt(nx, nz);
			if (group >= 0 && group != startGroup && group != goalGroup)
				cost += kNpcForeignInteriorCost;
			if (ny - curY > 0.05f)
				cost += kNpcClimbCost;
			if (diagonal)
				cost *= 1.41421356f;

			const float ng = curG + cost;
			if (ng < win.g[nc])
			{
				win.g[nc] = ng;
				win.y[nc] = ny;
				win.parent[nc] = c;
				open.push({ ng + heuristic(nx, nz), nc });
			}
		}
	}
	// A leg is worth walking when the search ran out of nodes, or the goal is
	// beyond the window and the search reached its edge. A goal inside the
	// window that the search could not reach is walled off: no path.
	const bool walkLeg = budgetHit || (reachedEdge && !goalInWindow);

	diag.nodesExplored = expansions;
	diag.nodeBudget = kNpcNodeBudget;
	diag.hitNodeBudget = budgetHit;
	diag.closestX = originX + bestCell % kSize;
	diag.closestZ = originZ + bestCell / kSize;
	diag.closestDistToGoal = found ? 0.0f : bestH;

	int endCell = -1;
	if (found)
	{
		endCell = goalCell;
	}
	else if (walkLeg && bestCell != startCell &&
		bestH < heuristic(startX, startZ) - 8.0f)
	{
		// Out of budget or window: walk the leg that got closest, then plan
		// again from there.
		endCell = bestCell;
		outPartial = true;
	}
	if (endCell < 0)
		return finish({});

	std::vector<Vector3> tiles;
	for (int c = endCell; c != -1; c = win.parent[c])
	{
		tiles.push_back(Vector3{ originX + c % kSize + 0.5f, win.y[c], originZ + c / kSize + 0.5f });
		if ((int)tiles.size() > NpcSearchWindow::kCells)
			return finish({});
	}
	std::reverse(tiles.begin(), tiles.end());
	return finish(SmoothNpcPath(tiles));
}
