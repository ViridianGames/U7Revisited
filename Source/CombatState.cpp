///////////////////////////////////////////////////////////////////////////
//
// Name:     COMBATSTATE.CPP
// Purpose:  Shared combat helpers. Combat session/mode lives on MainState.
//
///////////////////////////////////////////////////////////////////////////

#include "Geist/Globals.h"
#include "Geist/Engine.h"
#include "Geist/Logging.h"
#include "Geist/StateMachine.h"
#include "Geist/ResourceManager.h"
#include "U7Globals.h"
#include "U7Object.h"
#include "U7Player.h"
#include "CombatState.h"
#include "CombatMode.h"
#include "MainState.h"
#include "PathfindingSystem.h"
#include "raymath.h"
#include "rlgl.h"

#include "Geist/RNG.h"

#include <string>
#include <cstring>
#include <cctype>
#include <vector>
#include <algorithm>
#include <cmath>
#include <cstdlib>

using namespace std;

namespace
{
	struct FloatingCombatText
	{
		Vector3 worldPos;
		std::string text;
		Color color;
		float age = 0.0f;
		float lifetime = 1.1f;
	};

	std::vector<FloatingCombatText> g_floatingCombatTexts;
}

std::string PluralizeCreatureName(const std::string& name)
{
	if (name.empty())
		return "Enemies";

	const std::string lower = [&]() {
		std::string s = name;
		for (char& c : s)
			c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		return s;
	}();

	const size_t n = lower.size();
	const bool endsEs =
		(n >= 1 && (lower[n - 1] == 's' || lower[n - 1] == 'x' || lower[n - 1] == 'z')) ||
		(n >= 2 && lower[n - 2] == 'c' && lower[n - 1] == 'h') ||
		(n >= 2 && lower[n - 2] == 's' && lower[n - 1] == 'h');

	if (endsEs)
		return name + "es";
	return name + "s";
}

U7Object* GetEquippedWeapon(U7Object* unit)
{
	if (!unit)
		return nullptr;

	if (unit->m_NPCData)
	{
		// No dual-wielding, as in the original: weapons go in the right hand
		// only (equip_slots.json), so that is the only hand that attacks.
		// Two-handed weapons fill both hands and are found here too.
		const int weaponId = unit->m_NPCData->GetEquippedItem(EquipmentSlot::SLOT_RIGHT_HAND);
		if (weaponId < 0)
			return nullptr;
		U7Object* obj = GetObjectFromID(weaponId);
		if (!obj || !obj->m_shapeData)
			return nullptr;
		if (!GetWeaponData(obj->m_shapeData->m_shape))
			return nullptr;
		return obj;
	}

	// Monsters: EQUIP.DAT gear lives in inventory (no paperdoll). Prefer highest damage.
	if (unit->m_UnitType != U7Object::UnitTypes::UNIT_TYPE_MONSTER)
		return nullptr;

	U7Object* best = nullptr;
	unsigned char bestDamage = 0;
	for (int itemId : unit->m_inventory)
	{
		U7Object* obj = GetObjectFromID(itemId);
		if (!obj || !obj->m_shapeData)
			continue;
		const WeaponData* w = GetWeaponData(obj->m_shapeData->m_shape);
		if (!w)
			continue;
		if (!best || w->damage > bestDamage)
		{
			best = obj;
			bestDamage = w->damage;
		}
	}
	return best;
}

std::string CombatWeaponDisplayName(int weaponShape)
{
	if (weaponShape < 0 || weaponShape >= 1024)
		return "fists";
	if (g_objectDataTable[weaponShape].m_name.empty())
		return "fists";
	// TEXT.FLX raw forms like "/dagger//s" → printable "dagger".
	std::string name = GetShapeFrameName(weaponShape, 0, 1);
	return name.empty() ? "fists" : name;
}

std::string FormatCombatAttackSentence(const U7Object* attacker, const U7Object* target, int weaponShape, int hits)
{
	const std::string attackerName = (attacker && !attacker->m_name.empty()) ? attacker->m_name : "Someone";
	const std::string targetName = (target && !target->m_name.empty()) ? target->m_name : "enemy";

	// Body strikes (wolf, rat, insects) are not a held weapon. Naming them
	// prints "with fists" or the creature's own shape. A readied weapon stays.
	std::string withWeapon;
	bool nameWeapon = true;
	if (attacker && attacker->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_MONSTER)
	{
		nameWeapon = false;
		U7Object* readied = GetEquippedWeapon(const_cast<U7Object*>(attacker));
		if (readied && readied->m_shapeData
			&& readied->m_shapeData->m_shape == weaponShape && weaponShape > 0)
		{
			nameWeapon = true;
		}
	}
	if (nameWeapon)
	{
		withWeapon = " with " + CombatWeaponDisplayName(weaponShape);
	}

	if (hits < 0)
	{
		return attackerName + " attacks " + targetName + withWeapon + ", and misses!";
	}
	return attackerName + " attacks " + targetName + withWeapon + ", and hits for "
		+ std::to_string(hits) + " damage!";
}

Color CombatAttackLogColor(const U7Object* attacker, int hits)
{
	if (hits < 0)
		return YELLOW;
	if (attacker
		&& attacker->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC
		&& g_Player
		&& g_Player->NPCIDInParty(attacker->m_NPCID))
	{
		return WHITE;
	}
	return RED;
}

std::string CombatWeaponDisplayNameForUnit(U7Object* unit)
{
	U7Object* weapon = GetEquippedWeapon(unit);
	if (!weapon || !weapon->m_shapeData)
		return "fists";
	const int shape = weapon->m_shapeData->m_shape;
	if (shape < 0 || shape >= 1024 || g_objectDataTable[shape].m_name.empty())
		return "fists";
	std::string name = GetShapeFrameName(shape, weapon->m_shapeData->GetFrame(), 1);
	return name.empty() ? "fists" : name;
}

bool IsHostileCombatUnit(const U7Object* unit)
{
	if (!unit || unit->m_hp <= 0.0f || unit->IsDeathStatus())
		return false;
	if (const_cast<U7Object*>(unit)->GetIsDead())
		return false;
	if (unit->m_Team != 1)
		return false;
	return unit->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_MONSTER
		|| unit->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC;
}

bool IsAlliedSummonUnit(const U7Object* unit)
{
	if (!unit || unit->m_hp <= 0.0f || unit->IsDeathStatus())
		return false;
	if (const_cast<U7Object*>(unit)->GetIsDead())
		return false;
	if (unit->m_Team != 2)
		return false;
	return unit->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_MONSTER
		|| unit->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC;
}

bool IsUnitInDungeon(const U7Object* unit)
{
	if (!unit || !g_pathfindingSystem)
		return false;
	return g_pathfindingSystem->IsDungeonTile(
		static_cast<int>(unit->m_Pos.x),
		static_cast<int>(unit->m_Pos.z));
}

bool AreUnitsOnSameDungeonLayer(const U7Object* a, const U7Object* b)
{
	if (!a || !b)
		return false;
	// Without dungeon bake data, treat everything as the same layer.
	if (!g_pathfindingSystem)
		return true;
	return IsUnitInDungeon(a) == IsUnitInDungeon(b);
}

bool HasCombatLineOfSight(const U7Object* from, const U7Object* to)
{
	if (!from || !to || !g_pathfindingSystem)
		return false;
	// Wall objects (including climbable house walls) — not ground-cost walkability.
	// IsStraightPathClear misses OW_CLIMBABLE walls that never stamp the cost map.
	return g_pathfindingSystem->HasWallLineOfSight(from->m_Pos, to->m_Pos);
}

bool HasCombatLineOfSightToParty(const U7Object* hostile, float maxCrowFlyTiles)
{
	if (!hostile || !g_Player || !g_pathfindingSystem)
		return false;
	if (maxCrowFlyTiles < 1.0f)
		maxCrowFlyTiles = 1.0f;
	const float maxCrowFlySqr = maxCrowFlyTiles * maxCrowFlyTiles;

	for (int npcId : g_Player->GetPartyMemberIds())
	{
		auto npcIt = g_NPCData.find(npcId);
		if (npcIt == g_NPCData.end() || !npcIt->second)
			continue;
		U7Object* member = GetObjectFromID(npcIt->second->m_objectID);
		if (!member || member->GetIsDead() || member->IsDeathStatus() || member->m_hp <= 0.0f)
			continue;
		// Exult: invisible actors are not sensed unless the monster can see invisible.
		if (member->IsInvisible() && !hostile->CanSeeInvisible())
		{
			continue;
		}
		if (!AreUnitsOnSameDungeonLayer(hostile, member))
			continue;
		const float distSqr = Vector2DistanceSqr(
			{ hostile->m_Pos.x, hostile->m_Pos.z },
			{ member->m_Pos.x, member->m_Pos.z });
		if (distSqr > maxCrowFlySqr)
			continue;
		if (HasCombatLineOfSight(hostile, member))
			return true;
	}
	return false;
}

bool HasCombatWalkPathToParty(U7Object* hostile, float maxCrowFlyTiles, float maxWalkCost)
{
	if (!hostile || !g_pathfindingSystem || !g_Player)
		return false;
	if (maxCrowFlyTiles < 1.0f)
		maxCrowFlyTiles = 1.0f;
	if (maxWalkCost < 1.0f)
		maxWalkCost = 1.0f;
	const float maxCrowFlySqr = maxCrowFlyTiles * maxCrowFlyTiles;

	const int startX = static_cast<int>(std::floor(hostile->m_Pos.x));
	const int startZ = static_cast<int>(std::floor(hostile->m_Pos.z));
	if (startX < 0 || startX >= 3072 || startZ < 0 || startZ >= 3072)
		return false;

	// Octile length of a waypoint polyline (combat step metric).
	auto pathWalkCost = [](const std::vector<Vector3>& path) -> float {
		if (path.size() < 2)
			return 0.0f;
		float cost = 0.0f;
		for (size_t i = 1; i < path.size(); ++i)
		{
			const int x0 = static_cast<int>(std::floor(path[i - 1].x));
			const int z0 = static_cast<int>(std::floor(path[i - 1].z));
			const int x1 = static_cast<int>(std::floor(path[i].x));
			const int z1 = static_cast<int>(std::floor(path[i].z));
			const int dx = std::abs(x1 - x0);
			const int dz = std::abs(z1 - z0);
			const int diag = std::min(dx, dz);
			const int straight = std::max(dx, dz) - diag;
			cost += static_cast<float>(straight) + static_cast<float>(diag) * 1.5f;
		}
		return cost;
	};

	// Path must end on/near the goal — greedy MonsterChase stubs often stop early.
	auto pathReachesGoal = [](const std::vector<Vector3>& path, int goalX, int goalZ) -> bool {
		if (path.empty())
			return false;
		const int ex = static_cast<int>(std::floor(path.back().x));
		const int ez = static_cast<int>(std::floor(path.back().z));
		return std::max(std::abs(ex - goalX), std::abs(ez - goalZ)) <= 1;
	};

	// Densify waypoints and require ValidateMove on every tile step. IsPositionWalkable
	// alone still false-connects Destard↔Lasher over mountain-top tiles that
	// ValidateMove rejects; checking only the first neighbor let crow-fly stubs pass.
	auto pathStepsValid = [](U7Object* agent, const std::vector<Vector3>& path) -> bool {
		if (!agent || path.size() < 2)
			return false;
		const Vector3 savedPos = agent->m_Pos;
		Vector3 cur = savedPos;
		float curH = savedPos.y;
		bool ok = true;

		for (size_t i = 0; i < path.size() && ok; ++i)
		{
			const int tx = static_cast<int>(std::floor(path[i].x));
			const int tz = static_cast<int>(std::floor(path[i].z));
			int cx = static_cast<int>(std::floor(cur.x));
			int cz = static_cast<int>(std::floor(cur.z));
			int guard = 0;
			while ((cx != tx || cz != tz) && guard++ < 64)
			{
				const int sx = (tx > cx) ? 1 : ((tx < cx) ? -1 : 0);
				const int sz = (tz > cz) ? 1 : ((tz < cz) ? -1 : 0);
				Vector3 next{ cx + sx + 0.5f, curH, cz + sz + 0.5f };
				float outH = curH;
				// ValidateMove sweeps from agent->m_Pos — park feet without SetPos.
				agent->m_Pos = cur;
				if (!PathfindingSystem::ValidateMove(agent, next, outH, nullptr))
				{
					ok = false;
					break;
				}
				cur = next;
				cur.y = outH;
				curH = outH;
				cx = static_cast<int>(std::floor(cur.x));
				cz = static_cast<int>(std::floor(cur.z));
			}
		}

		agent->m_Pos = savedPos;
		return ok;
	};

	for (int npcId : g_Player->GetPartyMemberIds())
	{
		auto npcIt = g_NPCData.find(npcId);
		if (npcIt == g_NPCData.end() || !npcIt->second)
			continue;
		U7Object* member = GetObjectFromID(npcIt->second->m_objectID);
		if (!member || member->GetIsDead() || member->IsDeathStatus() || member->m_hp <= 0.0f)
			continue;
		// Same sight rule as HasCombatLineOfSightToParty: do not path to someone
		// this hostile cannot see, or proximity still auto-starts combat.
		if (member->IsInvisible() && !hostile->CanSeeInvisible())
		{
			continue;
		}
		if (!AreUnitsOnSameDungeonLayer(hostile, member))
			continue;
		const float distSqr = Vector2DistanceSqr(
			{ hostile->m_Pos.x, hostile->m_Pos.z },
			{ member->m_Pos.x, member->m_Pos.z });
		if (distSqr > maxCrowFlySqr)
			continue;

		Vector3 goal = member->m_Pos;
		Vector3 stand{};
		if (g_pathfindingSystem->FindNearestWalkableStand(
				member->m_Pos, member->m_Pos.y, hostile, stand, 2))
			goal = stand;

		const int goalX = static_cast<int>(std::floor(goal.x));
		const int goalZ = static_cast<int>(std::floor(goal.z));
		if (goalX == startX && goalZ == startZ)
			return true;

		// FindFastPath only — never MonsterChase crow-fly / greedy (those report a
		// "path" that never reaches the party when IsStraightPathClear lies).
		std::vector<Vector3> path = g_pathfindingSystem->FindFastPath(
			hostile->m_Pos, goal, hostile, PathCallerTag::Monster);
		if (path.empty())
			continue;
		if (!pathReachesGoal(path, goalX, goalZ))
			continue;
		if (pathWalkCost(path) > maxWalkCost + 1.5f)
			continue;
		if (!pathStepsValid(hostile, path))
			continue;
		return true;
	}
	return false;
}

U7Object* FindNearestHostileInAggroRange()
{
	if (!g_Player)
		return nullptr;
	U7Object* avatar = g_Player->GetAvatarObject();
	if (!avatar)
		return nullptr;

	U7Object* nearest = nullptr;
	float bestDistSqr = kHostileCombatEnrollRangeSqr;

	// Prefer interest chunks when available (avoids full-world scan every warn).
	auto consider = [&](U7Object* obj) {
		if (!obj || !IsHostileCombatUnit(obj))
			return;
		if (!AreUnitsOnSameDungeonLayer(avatar, obj))
			return;
		const float distSqr = Vector2DistanceSqr(
			{ obj->m_Pos.x, obj->m_Pos.z },
			{ avatar->m_Pos.x, avatar->m_Pos.z });
		if (distSqr >= bestDistSqr)
			return;
		// Must see the party and have a real walk path (no Destard crow-fly stubs).
		if (!HasCombatLineOfSightToParty(obj))
			return;
		if (!HasCombatWalkPathToParty(obj))
			return;
		bestDistSqr = distSqr;
		nearest = obj;
	};

	if (!g_interestChunkList.empty())
	{
		for (int packed : g_interestChunkList)
		{
			const int cx = packed & 0xffff;
			const int cz = (packed >> 16) & 0xffff;
			if (cx < 0 || cx >= 192 || cz < 0 || cz >= 192)
				continue;
			for (U7Object* object : g_chunkObjectMap[cx][cz])
				consider(object);
		}
	}
	else
	{
		for (const auto& [id, obj] : g_objectList)
		{
			(void)id;
			consider(obj.get());
		}
	}
	return nearest;
}

// Hostiles have been announced and are still in range.
static bool s_warnedThisEncounter = false;

bool IsCombatImminent()
{
	return g_isCombatMode || s_warnedThisEncounter;
}

bool TryBeginCombatFromHostileAggro(U7Object* hintHostile)
{
	if (!kCombatStateEnabled)
		return false;

	if (g_isCombatMode)
		return false;

	if (IsAutomaticCombatSuppressed())
		return false;

	// One scan per frame.
	static unsigned int s_lastAggroScanFrame = 0;
	if (s_lastAggroScanFrame == g_CurrentUpdate)
		return false;
	s_lastAggroScanFrame = g_CurrentUpdate;

	U7Object* nearest = FindNearestHostileInAggroRange();
	if (!nearest)
		nearest = hintHostile;
	if (!nearest || !IsHostileCombatUnit(nearest))
	{
		s_warnedThisEncounter = false;
		return false;
	}

	bool inRange = false;
	if (g_Player)
	{
		if (U7Object* avatar = g_Player->GetAvatarObject())
		{
			if (!AreUnitsOnSameDungeonLayer(avatar, nearest)
				|| !HasCombatLineOfSightToParty(nearest)
				|| !HasCombatWalkPathToParty(nearest))
			{
				s_warnedThisEncounter = false;
				return false;
			}
			const float distSqr = Vector2DistanceSqr(
				{ nearest->m_Pos.x, nearest->m_Pos.z },
				{ avatar->m_Pos.x, avatar->m_Pos.z });
			inRange = (distSqr <= kHostileCombatEnrollRangeSqr);
		}
	}
	if (!inRange)
	{
		s_warnedThisEncounter = false;
		return false;
	}

	const std::string label = PluralizeCreatureName(nearest->m_name);

	if (GetCombatAutoStartOnAggro())
	{
		s_warnedThisEncounter = false;
		if (g_mainState)
		{
			g_mainState->m_combatApproachMessage = label + " approach!";
			g_mainState->EnterCombatMode();
			return true;
		}
		return false;
	}

	if (!s_warnedThisEncounter)
	{
		s_warnedThisEncounter = true;
		AddConsoleString(label + " approach! Press C to enter combat.", YELLOW);
		if (g_mainState)
			g_mainState->m_combatApproachMessage = label + " approach!";
	}

	return false;
}

float GetCombatMaxHP(const U7Object* unit)
{
	if (!unit)
		return 1.0f;
	float maxHp = unit->m_BaseMaxHP;
	if (maxHp < 1.0f)
		maxHp = unit->m_hp;
	if (maxHp < 1.0f)
		maxHp = 1.0f;
	return maxHp;
}

namespace
{
	// Exult Actor::get_effective_prop: cursed subtracts 3 from str/dex/int/combat.
	int ApplyCursedPenalty(const U7Object* unit, int val)
	{
		if (unit && (unit->m_flags & kObjFlagCursed) != 0)
			val -= 3;
		return val;
	}

	// Exult: paralyzed / asleep / knocked out → dexterity 0, combat 1 (before curse/might).
	bool IsCombatIncapacitated(const U7Object* unit)
	{
		if (!unit || unit->IsDeathStatus())
			return false;
		if ((unit->m_flags & kObjFlagParalyzed) != 0)
			return true;
		if ((unit->m_flags & kObjFlagAsleep) != 0)
			return true;
		return unit->IsKnockedOut();
	}
}

int GetCombatDexterity(const U7Object* unit)
{
	if (!unit)
		return 10;
	if (IsCombatIncapacitated(unit))
		return 0;
	int val = 10;
	if (unit->m_NPCData)
		val = static_cast<int>(unit->m_NPCData->dex);
	else if (g_Player && g_Player->GetAvatarObject() == unit)
		val = g_Player->GetDex();
	else if (unit->m_shapeData)
	{
		const int shape = unit->m_shapeData->m_shape;
		for (const MonsterData& md : g_monsterData)
		{
			if (static_cast<int>(md.m_shape) == shape)
			{
				val = static_cast<int>(md.m_dexterity);
				break;
			}
		}
	}
	return ApplyCursedPenalty(unit, val);
}

// Original Npc_getIntelligence: dead = 1; cursed -3, charmed -1, asleep -1;
// clamped to 1..30. (Might is baked into the stats when it is cast.)
int GetCombatIntelligence(const U7Object* unit)
{
	if (!unit)
		return 10;
	if (unit->IsDeathStatus() || const_cast<U7Object*>(unit)->GetIsDead())
		return 1;
	int val = 10;
	if (unit->m_NPCData)
		val = static_cast<int>(unit->m_NPCData->iq);
	else if (g_Player && g_Player->GetAvatarObject() == unit)
		val = g_Player->GetInt();
	else if (unit->m_shapeData)
	{
		const int shape = unit->m_shapeData->m_shape;
		for (const MonsterData& md : g_monsterData)
		{
			if (static_cast<int>(md.m_shape) == shape)
			{
				val = static_cast<int>(md.m_intelligence);
				break;
			}
		}
	}
	val = ApplyCursedPenalty(unit, val);
	if ((unit->m_flags & kObjFlagCharmed) != 0)
		--val;
	if ((unit->m_flags & kObjFlagAsleep) != 0)
		--val;
	return std::clamp(val, 1, 30);
}

ContactFieldType GetContactFieldType(int shape)
{
	switch (shape)
	{
	case 756: // caltrops
		return ContactFieldType::Caltrops;
	default:
		return ContactFieldType::None;
	}
}

float GetCombatTurnApBudget(const U7Object* unit)
{
	const int dex = GetCombatDexterity(unit);
	const float ap = static_cast<float>(dex / 2);
	return ap >= 4.0f ? ap : 4.0f;
}

// Tunables for the real-time attack timer. The swing interval is
// (kAttackCooldownDexBase - DEX) * kAttackCooldownSecPerDex seconds.
static constexpr int kAttackCooldownDexBase = 31;
static constexpr float kAttackCooldownSecPerDex = 0.15f;

float GetCombatAttackCooldown(const U7Object* unit)
{
	int dex = GetCombatDexterity(unit);
	// Monsters can be over 30 in MONSTERS.DAT; an incapacitated unit reads 0.
	dex = std::clamp(dex, 1, kAttackCooldownDexBase - 1);
	return static_cast<float>(kAttackCooldownDexBase - dex) * kAttackCooldownSecPerDex;
}

float CombatStepApCost(Vector3 from, Vector3 to)
{
	// Tile indices (floor), not rounded world deltas — centers at *.5 stay stable.
	const int dx = std::abs(static_cast<int>(std::floor(to.x)) - static_cast<int>(std::floor(from.x)));
	const int dz = std::abs(static_cast<int>(std::floor(to.z)) - static_cast<int>(std::floor(from.z)));
	if (dx == 0 && dz == 0)
		return 0.0f;
	if ((dx == 1 && dz == 0) || (dx == 0 && dz == 1))
		return 1.0f;
	if (dx == 1 && dz == 1)
		return 1.5f;
	// Non-adjacent (crow-fly / teleport): charge Chebyshev distance.
	return static_cast<float>(std::max(dx, dz));
}

namespace
{
	unsigned int CombatRoll(unsigned int n)
	{
		if (n == 0)
			return 0;
		if (g_VitalRNG)
			return g_VitalRNG->Random(n);
		return static_cast<unsigned int>(rand()) % n;
	}

	int GetCombatStrength(const U7Object* unit)
	{
		if (!unit)
			return 0;
		int val = static_cast<int>(std::max(1.0f, unit->m_BaseMaxHP));
		if (unit->m_NPCData)
			val = static_cast<int>(unit->m_NPCData->str);
		else if (unit->m_shapeData)
		{
			// Monsters: look up MONSTERS.DAT by shape (m_BaseMaxHP is also strength-derived).
			const int shape = unit->m_shapeData->m_shape;
			for (const MonsterData& md : g_monsterData)
			{
				if (static_cast<int>(md.m_shape) == shape)
				{
					val = static_cast<int>(md.m_strength);
					break;
				}
			}
		}
		return ApplyCursedPenalty(unit, val);
	}

	unsigned char CombinedWeaponPowers(int weaponShape, int ammoShape)
	{
		unsigned char powers = 0;
		if (const WeaponData* w = (weaponShape >= 0) ? GetWeaponData(weaponShape) : nullptr)
			powers = static_cast<unsigned char>(powers | w->powers);
		if (const AmmoData* a = (ammoShape >= 0) ? GetAmmoData(ammoShape) : nullptr)
			powers = static_cast<unsigned char>(powers | a->powers);
		return powers;
	}

	int GetEquippedArmorPoints(const U7Object* unit, unsigned char& outImmuneMask)
	{
		outImmuneMask = 0;
		if (!unit)
			return 0;

		if (unit->m_NPCData)
		{
			static const EquipmentSlot kArmorSlots[] = {
				EquipmentSlot::SLOT_HEAD,
				EquipmentSlot::SLOT_NECK,
				EquipmentSlot::SLOT_TORSO,
				EquipmentSlot::SLOT_LEGS,
				EquipmentSlot::SLOT_HANDS,
				EquipmentSlot::SLOT_FEET,
				EquipmentSlot::SLOT_LEFT_HAND,  // shield
				EquipmentSlot::SLOT_RIGHT_HAND, // weapon that also grants armor (Sword of Defense, etc.)
				EquipmentSlot::SLOT_LEFT_RING,
				EquipmentSlot::SLOT_RIGHT_RING,
				EquipmentSlot::SLOT_BELT,
			};

			int points = 0;
			for (EquipmentSlot slot : kArmorSlots)
			{
				const int id = unit->m_NPCData->GetEquippedItem(slot);
				if (id < 0)
					continue;
				U7Object* piece = GetObjectFromID(id);
				if (!piece || !piece->m_shapeData)
					continue;
				const ArmorData* armor = GetArmorData(piece->m_shapeData->m_shape);
				if (!armor)
					continue;
				points += static_cast<int>(armor->prot);
				outImmuneMask = static_cast<unsigned char>(outImmuneMask | armor->immune);
			}
			return points;
		}

		// Monsters: sum ARMOR.DAT pieces sitting in EQUIP.DAT inventory.
		if (unit->m_UnitType != U7Object::UnitTypes::UNIT_TYPE_MONSTER)
			return 0;

		int points = 0;
		for (int itemId : unit->m_inventory)
		{
			U7Object* piece = GetObjectFromID(itemId);
			if (!piece || !piece->m_shapeData)
				continue;
			const ArmorData* armor = GetArmorData(piece->m_shapeData->m_shape);
			if (!armor)
				continue;
			points += static_cast<int>(armor->prot);
			outImmuneMask = static_cast<unsigned char>(outImmuneMask | armor->immune);
		}
		return points;
	}

	int GetNaturalArmorPoints(const U7Object* unit)
	{
		if (!unit)
			return 0;
		// Set from MONSTERS.DAT on spawn (m_BaseDefense).
		if (unit->m_BaseDefense > 0.0f)
			return static_cast<int>(unit->m_BaseDefense);
		if (unit->m_shapeData)
		{
			const int shape = unit->m_shapeData->m_shape;
			for (const MonsterData& md : g_monsterData)
			{
				if (static_cast<int>(md.m_shape) == shape)
					return static_cast<int>(md.m_armor);
			}
		}
		return 0;
	}
}

int GetTotalArmorPoints(const U7Object* unit)
{
	unsigned char immune = 0;
	return GetEquippedArmorPoints(unit, immune) + GetNaturalArmorPoints(unit);
}

int GetCombatSkill(const U7Object* unit)
{
	if (!unit)
		return 0;
	// Exult get_effective_prop(combat): incapacitated actors defend/attack as Combat 1.
	if (IsCombatIncapacitated(unit))
		return 1;
	int val = static_cast<int>(unit->m_combat);
	if (g_Player && g_Player->GetAvatarObject() == unit)
		val = g_Player->GetCombat();
	else if (unit->m_NPCData)
		val = static_cast<int>(unit->m_NPCData->combat);
	else if (unit->m_shapeData)
	{
		const int shape = unit->m_shapeData->m_shape;
		for (const MonsterData& md : g_monsterData)
		{
			if (static_cast<int>(md.m_shape) == shape)
			{
				val = static_cast<int>(md.m_combat);
				break;
			}
		}
	}
	return ApplyCursedPenalty(unit, val);
}

bool CombatRollToWin(int attackerPoints, int defenderPoints)
{
	// Exult Actor::roll_to_win: d30; 0 always lose, 29 always win.
	constexpr int kSides = 30;
	const int roll = static_cast<int>(CombatRoll(static_cast<unsigned int>(kSides)));
	if (roll == 0)
		return false;
	if (roll == kSides - 1)
		return true;
	return roll + attackerPoints - defenderPoints >= kSides / 2 - 1;
}

bool TryCombatHit(U7Object* attacker, U7Object* target, int weaponShape, int ammoShape)
{
	if (!target)
		return false;

	const WeaponData* winf = (weaponShape >= 0) ? GetWeaponData(weaponShape) : nullptr;
	const AmmoData* ainf = (ammoShape >= 0) ? GetAmmoData(ammoShape) : nullptr;
	if (winf && winf->autohit)
		return true;

	int attval = GetCombatSkill(attacker);
	if (winf && winf->lucky)
		attval += 3;
	if (ainf && ainf->lucky)
		attval += 3;
	// Exult Combat_schedule::attack_target: ranged weapons get +6 to attval.
	if (winf && winf->uses == WeaponUses::Ranged)
		attval += 6;

	int defval = GetCombatSkill(target);
	if ((target->m_flags & kObjFlagProtection) != 0)
		defval += 3;

	return CombatRollToWin(attval, defval);
}

void ApplyCombatWeaponPowers(U7Object* attacker, U7Object* target, int weaponShape,
	int ammoShape, int hitsDealt)
{
	if (!target || target->IsDeathStatus() || target->GetIsDead())
		return;

	// Exult: Protection prevents weapon powers entirely.
	if ((target->m_flags & kObjFlagProtection) != 0)
		return;

	const unsigned char powers = CombinedWeaponPowers(weaponShape, ammoShape);
	if (powers == 0)
		return;

	// Exult: powers only if damage landed, or the weapon is powers-only (no_damage / 0 wpoints).
	int wpoints = 0;
	if (const WeaponData* w = (weaponShape >= 0) ? GetWeaponData(weaponShape) : nullptr)
		wpoints = static_cast<int>(w->damage);
	if (const AmmoData* a = (ammoShape >= 0) ? GetAmmoData(ammoShape) : nullptr)
		wpoints += static_cast<int>(a->damage);
	const bool powersOnly = (wpoints == 0) || ((powers & WeaponPower::NoDamage) != 0);
	if (hitsDealt == 0 && !powersOnly)
		return;

	// Original combwpn.cpp: damaging hits roll 16; a powers-only hit rolls
	// the attacker's intelligence (16 when there is no attacking NPC).
	const int kAttInt = (powersOnly && attacker) ? GetCombatIntelligence(attacker) : 16;
	const int defstr = GetCombatStrength(target);
	const int defint = GetCombatIntelligence(target);

	if ((powers & WeaponPower::Poison) != 0 && CombatRollToWin(kAttInt, defstr))
	{
		const bool was = (target->m_flags & kObjFlagPoisoned) != 0;
		target->m_flags |= kObjFlagPoisoned;
		target->StartPoisonTimer();
		if (!was)
			target->AnnounceStatusFlag(kObjFlagPoisoned, true);
	}
	if ((powers & WeaponPower::Curse) != 0 && CombatRollToWin(kAttInt, defint))
	{
		const bool was = (target->m_flags & kObjFlagCursed) != 0;
		target->m_flags |= kObjFlagCursed;
		if (!was)
			target->AnnounceStatusFlag(kObjFlagCursed, true);
	}
	if ((powers & WeaponPower::Charm) != 0 && CombatRollToWin(kAttInt, defint))
		target->ApplyCharm(attacker);
	if ((powers & WeaponPower::Sleep) != 0 && CombatRollToWin(kAttInt, defint))
	{
		const bool was = (target->m_flags & kObjFlagAsleep) != 0;
		target->ForceSleep();
		if (!was && (target->m_flags & kObjFlagAsleep) != 0 && target->m_hp > 0.0f)
			target->AnnounceStatusFlag(kObjFlagAsleep, true);
	}
	if ((powers & WeaponPower::Paralyze) != 0 && CombatRollToWin(kAttInt, defstr))
	{
		const bool was = (target->m_flags & kObjFlagParalyzed) != 0;
		target->m_flags |= kObjFlagParalyzed;
		if (!was)
			target->AnnounceStatusFlag(kObjFlagParalyzed, true);
	}
	if ((powers & WeaponPower::Magebane) != 0)
		target->m_mana = 0;
	(void)attacker;
}

int FigureCombatHitPoints(U7Object* attacker, U7Object* target, int weaponShape, int ammoShape)
{
	if (!target)
		return 0;

	// NoDamage weapons still connect for powers, but deal no HP.
	if ((CombinedWeaponPowers(weaponShape, ammoShape) & WeaponPower::NoDamage) != 0)
		return 0;

	int wpoints = 0;
	WeaponDamageType dtype = WeaponDamageType::Normal;

	const WeaponData* winf = (weaponShape >= 0) ? GetWeaponData(weaponShape) : nullptr;
	if (winf)
	{
		wpoints = static_cast<int>(winf->damage);
		dtype = winf->damageType;
	}
	else if (weaponShape < 0 && attacker)
	{
		// Bare hands / monster natural weapon (Exult: points = 1, or Monster_info::weapon).
		int natural = static_cast<int>(attacker->m_BaseAttack);
		if (natural <= 0 && attacker->m_shapeData)
		{
			const int shape = attacker->m_shapeData->m_shape;
			for (const MonsterData& md : g_monsterData)
			{
				if (static_cast<int>(md.m_shape) == shape)
				{
					natural = static_cast<int>(md.m_damage);
					break;
				}
			}
		}
		wpoints = (natural > 0) ? natural : 1;
	}
	else
	{
		wpoints = 1; // unknown weapon shape: still deal a minimal hit
	}

	const AmmoData* ainf = (ammoShape >= 0) ? GetAmmoData(ammoShape) : nullptr;
	if (ainf)
	{
		wpoints += static_cast<int>(ainf->damage);
		if (ainf->damageType != WeaponDamageType::Normal)
			dtype = ainf->damageType;
	}

	if (wpoints <= 0)
		return 0;

	const int str = GetCombatStrength(attacker);
	const int bias = 0; // combat difficulty not wired yet
	int damage = bias;

	// Exult Actor::apply_damage
	if (wpoints >= 127)
	{
		damage = 127;
	}
	else
	{
		int strContrib = str / 3;
		if (dtype != WeaponDamageType::Lightning && strContrib > 0)
			damage += 1 + static_cast<int>(CombatRoll(static_cast<unsigned int>(strContrib)));
		if (wpoints > 0)
			damage += 1 + static_cast<int>(CombatRoll(static_cast<unsigned int>(wpoints)));
	}

	unsigned char gearImmune = 0;
	int armor = -bias + GetNaturalArmorPoints(target) + GetEquippedArmorPoints(target, gearImmune);

	if ((gearImmune & (1u << static_cast<unsigned>(dtype))) != 0)
		return 0; // armor grants immunity to this damage type

	// Lightning / ethereal / sonic / instant-death ignore armor (Exult).
	if (wpoints >= 127
		|| dtype == WeaponDamageType::Lightning
		|| dtype == WeaponDamageType::Ethereal
		|| dtype == WeaponDamageType::Sonic
		|| armor < 0)
	{
		armor = 0;
	}

	if (armor > 0)
		damage -= 1 + static_cast<int>(CombatRoll(static_cast<unsigned int>(armor)));

	if (damage <= 0)
		return 0;
	return damage;
}


namespace
{
	int ExperienceLevel(int xp)
	{
		int level = 1;
		int n = xp / 50;
		while (n > 1)
		{
			n >>= 1;
			++level;
		}
		return level;
	}

	int CountBits(unsigned int v)
	{
		int n = 0;
		while (v)
		{
			n += static_cast<int>(v & 1u);
			v >>= 1;
		}
		return n;
	}

	const MonsterData* FindMonsterData(int shape)
	{
		for (const MonsterData& md : g_monsterData)
		{
			if (static_cast<int>(md.m_shape) == shape)
				return &md;
		}
		return nullptr;
	}

	// Worth of a MONSTERS.DAT entry apart from stats, immunities and
	// vulnerabilities. Raw bytes are numbered as in the file (0-1 = shape).
	int MonsterBaseExperience(const MonsterData& md)
	{
		const unsigned char* r = md.m_raw;
		int xp = (r[6] >> 4) + (r[8] >> 4);  // natural armor + weapon
		xp += (r[2] & 1) ? 1 : 0;            // sleep safe
		xp += (r[2] & 2) ? 1 : 0;            // charm safe
		xp += (r[3] & 1) ? 1 : 0;            // curse safe
		xp += (r[3] & 2) ? 1 : 0;            // paralysis safe
		xp += (r[4] & 1) ? 1 : 0;            // poison safe
		xp += (r[4] & 2) ? 1 : 0;            // unknown bit, still counts
		xp += (r[6] & 8) ? 1 : 0;            // death safe
		xp += (r[6] & 4) ? 8 : 0;            // power safe
		const unsigned char flags = r[9];
		xp += (flags & (1 << 0)) ? 1 : 0;    // flies
		xp += (flags & (1 << 1)) ? 1 : 0;    // swims
		xp += (flags & (1 << 3)) ? 2 : 0;    // ethereal
		xp += (flags & (1 << 5)) ? 2 : 0;    // unknown bit, still counts
		xp += (flags & (1 << 7)) ? 2 : 0;    // sees invisible
		xp += (flags & (1 << 6)) ? 8 : 0;    // starts invisible
		xp += (r[6] & 1) ? 2 : 0;            // splits
		const int reach = r[8] & 15;
		xp += reach > 5 ? 2 : (reach > 3 ? 1 : 0);
		return xp;
	}

	int WeaponBaseExperience(const WeaponData& w)
	{
		int xp = static_cast<int>(w.damage);
		xp += 2 * CountBits(w.powers);
		xp += w.explodes ? 1 : 0;
		xp += w.autohit ? 10 : 0;
		xp += w.noBlocking ? 1 : 0;
		return xp;
	}
}

void SetNPCExperience(int npcId, int xp)
{
	auto it = g_NPCData.find(npcId);
	if (it == g_NPCData.end() || !it->second)
		return;
	NPCData* npc = it->second.get();

	if (xp < 0)
		xp = 0;
	if (xp > 999999)
		xp = 999999;

	const int oldLevel = ExperienceLevel(static_cast<int>(npc->xp));
	npc->xp = static_cast<unsigned int>(xp);
	const int levels = ExperienceLevel(xp) - oldLevel;
	if (levels <= 0)
		return;

	const int gained = 3 * levels;
	npc->training = static_cast<unsigned char>(std::min(255, static_cast<int>(npc->training) + gained));
	// The Avatar's training points are read from the player record.
	if (npcId == 0 && g_Player)
		g_Player->SetTrainingPoints(std::min(255, g_Player->GetTrainingPoints() + gained));

	// The original was silent about level-ups; tell the player.
	std::string who = (npcId == 0 && g_Player) ? g_Player->GetPlayerName()
		: std::string(npc->name, strnlen(npc->name, sizeof(npc->name)));
	const int training = (npcId == 0 && g_Player) ? g_Player->GetTrainingPoints()
		: static_cast<int>(npc->training);
	AddConsoleString(who + " has reached level " + std::to_string(ExperienceLevel(xp))
		+ ", and has " + std::to_string(training) + " training points!");
}

void AddNPCExperienceFromUsecode(int npcId, int delta)
{
	auto it = g_NPCData.find(npcId);
	if (it == g_NPCData.end() || !it->second)
		return;
	if (delta < 0)
	{
		// A 16-bit value that wrapped negative is really a large bonus.
		if (delta < -32768)
			return;
		delta = delta & 0xFFFF;
	}
	SetNPCExperience(npcId, static_cast<int>(it->second->xp) + delta / 2);
}

int GetDefeatExperience(const U7Object* victim)
{
	if (!victim)
		return 0;

	// Base stats, not the cursed/incapacitated values combat uses.
	int str = 0;
	int dex = 0;
	int iq = 0;
	int combat = 0;
	const int shape = victim->m_shapeData ? static_cast<int>(victim->m_shapeData->m_shape)
		: victim->m_ObjectType;
	const MonsterData* md = FindMonsterData(shape);
	if (victim->m_NPCData)
	{
		str = victim->m_NPCData->str;
		dex = victim->m_NPCData->dex;
		iq = victim->m_NPCData->iq;
		combat = victim->m_NPCData->combat;
	}
	else if (md)
	{
		str = md->m_strength;
		dex = md->m_dexterity;
		iq = md->m_intelligence;
		combat = md->m_combat;
	}

	int xp = str + combat + (dex + 1) / 3 + iq / 5;
	unsigned int immune = 0;
	unsigned int vulnerable = 0;
	if (md)
	{
		xp += MonsterBaseExperience(*md);
		vulnerable = md->m_raw[10];
		immune = md->m_raw[11];
	}

	// Gear carried directly (worn, wielded, or loose on the body; not in bags).
	for (int itemId : victim->m_inventory)
	{
		const U7Object* item = GetObjectFromID(itemId);
		if (!item)
			continue;
		const int itemShape = item->m_shapeData ? static_cast<int>(item->m_shapeData->m_shape)
			: item->m_ObjectType;
		if (const ArmorData* armor = GetArmorData(itemShape))
		{
			xp += static_cast<int>(armor->prot);
			immune |= armor->immune;
		}
		const WeaponData* w = GetWeaponData(itemShape);
		if (!w)
			continue;
		xp += WeaponBaseExperience(*w);
		switch (w->uses)
		{
		case WeaponUses::Melee:
			xp += w->range > 5 ? 2 : (w->range > 3 ? 1 : 0);
			break;
		case WeaponUses::PoorThrown:
			xp += combat / 5;
			break;
		case WeaponUses::Thrown:
			xp += combat / 3;
			break;
		case WeaponUses::Ranged:
			xp += w->range / 2;
			break;
		}
	}

	vulnerable &= ~immune;
	xp += CountBits(immune);
	xp -= CountBits(vulnerable);
	return xp / 2;
}

bool ApplyCombatDamage(U7Object* target, float amount, U7Object* attacker)
{
	if (!target || amount <= 0.0f)
		return false;
	if (target->IsDeathStatus() || target->GetIsDead())
		return false;

	// The Avatar has fallen and the death scene is playing: nothing hurts the
	// party until it is over.
	if (g_mainState && g_mainState->m_deathSceneRunning && g_Player
		&& target->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC
		&& g_Player->NPCIDInParty(target->m_NPCID))
		return false;

	const float oldHp = target->m_hp;
	const bool wasAsleep = (target->m_flags & kObjFlagAsleep) != 0;

	target->m_hp -= amount;
	// Exult: floor health around -50 for safety.
	if (target->m_hp < -50.0f)
		target->m_hp = -50.0f;

	// Same head anchor as DrawCombatHPBars so the number starts just above the bar.
	Vector3 textPos = target->m_centerPoint;
	textPos.y += 1.35f;
	const bool partyTarget = g_Player
		&& target->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC
		&& g_Player->NPCIDInParty(target->m_NPCID);
	const Color damageColor = partyTarget ? RED : WHITE;
	SpawnFloatingCombatText(textPos, std::to_string(static_cast<int>(std::ceil(amount))), damageColor);

	// Nobody in the party falls in front of the release tour's camera.
	if (partyTarget && g_releaseTourRunning)
		target->m_hp = std::max(target->m_hp, 1.0f);

	if (attacker)
		target->NotifyAttackedBy(attacker);

	// Exult: normal weapon hits can start/grow blood (shape 912). Poison/caltrop
	// pass a null attacker, so they skip this path.
	if (attacker && target->CanBleed())
	{
		const int delta = static_cast<int>(std::ceil(amount));
		if (delta > 0 && (rand() % 10) < delta)
			target->Bleed();
	}

	// Whoever lands the defeating blow (a kill or a knockout) earns experience,
	// figured before death moves the victim's gear to a body. None for a sleeper.
	const bool defeated = target->IsDying() || (target->m_hp <= 0.0f && oldHp > 0.0f);
	if (defeated && !wasAsleep && attacker && attacker != target && attacker->m_NPCData
		&& g_NPCData.find(attacker->m_NPCID) != g_NPCData.end())
	{
		const int xp = GetDefeatExperience(target);
		if (xp > 0)
			SetNPCExperience(attacker->m_NPCID, static_cast<int>(attacker->m_NPCData->xp) + xp);
	}

	// Exult reduce_health: die below -str/3; else KO (asleep) when crossing to HP <= 0.
	if (target->IsDying())
	{
		target->ApplyDeath();
		return true;
	}
	if (target->m_hp <= 0.0f && (target->m_flags & kObjFlagAsleep) == 0)
	{
		target->ApplyKnockOut();
		return true;
	}
	return false;
}

bool ApplyCaltropDamage(U7Object* victim)
{
	if (!victim || victim->IsDeathStatus() || victim->GetIsDead())
		return false;

	// Exult Field_object::field_effect (caltrops): intelligence < rand() % 40.
	const int intel = GetCombatIntelligence(victim);
	if (intel >= static_cast<int>(CombatRoll(40)))
		return false;

	const float amount = static_cast<float>(1 + CombatRoll(2)); // 1 or 2
	ApplyCombatDamage(victim, amount, nullptr);
	return true;
}

static void LogHazardResist(U7Object* victim, const char* fieldName)
{
	if (!victim || !fieldName)
		return;
	const std::string name = victim->m_name.empty() ? "Someone" : victim->m_name;
	AddCombatLogString(name + " resists " + fieldName + "!", SKYBLUE);
}

bool TryConsumeHazardField(U7Object* field, U7Object* victim, bool announceResist)
{
	if (!field || !victim || victim == field)
		return false;
	if (field->GetIsDead() || !field->m_Visible || field->m_isContained)
		return false;
	if (victim->GetIsDead() || victim->IsDeathStatus() || victim->m_isContained)
		return false;
	if (victim->m_UnitType != U7Object::UnitTypes::UNIT_TYPE_NPC
		&& victim->m_UnitType != U7Object::UnitTypes::UNIT_TYPE_MONSTER)
		return false;

	const int shape = field->m_shapeData ? field->m_shapeData->m_shape : field->m_ObjectType;
	const bool poison = shape == kPoisonFieldShape;
	const bool sleep = shape == kSleepFieldShape;
	if (!poison && !sleep)
		return false;

	// Exult Field_object: rand()%2 must be set, and the status must be absent.
	if (CombatRoll(2) == 0)
	{
		// One line on the step that entered the tile. Standing pulses stay quiet.
		if (announceResist)
		{
			const bool already = poison
				? ((victim->m_flags & kObjFlagPoisoned) != 0)
				: ((victim->m_flags & kObjFlagAsleep) != 0);
			if (!already)
				LogHazardResist(victim, poison ? "poison field" : "sleep field");
		}
		return false;
	}

	if (poison)
	{
		if ((victim->m_flags & kObjFlagPoisoned) != 0)
			return false;
		victim->m_flags |= kObjFlagPoisoned;
		victim->StartPoisonTimer();
		victim->AnnounceStatusFlag(kObjFlagPoisoned, true);
		return true;
	}

	if ((victim->m_flags & kObjFlagAsleep) != 0)
		return false;
	victim->ForceSleep();
	if ((victim->m_flags & kObjFlagAsleep) == 0)
		return false;
	if (victim->m_hp > 0.0f)
		victim->AnnounceStatusFlag(kObjFlagAsleep, true);
	return true;
}

bool PulseHazardField(U7Object* field, bool announceResist)
{
	if (!field || field->GetIsDead() || field->m_isContained || !field->m_Visible)
		return false;

	const int shape = field->m_shapeData ? field->m_shapeData->m_shape : field->m_ObjectType;
	if (shape != kPoisonFieldShape && shape != kSleepFieldShape)
		return false;

	const int tx = static_cast<int>(std::floor(field->m_Pos.x));
	const int tz = static_cast<int>(std::floor(field->m_Pos.z));
	if (tx < 0 || tz < 0 || tx >= 3072 || tz >= 3072)
		return false;
	const int cx = tx / 16;
	const int cz = tz / 16;
	if (cx < 0 || cz < 0 || cx >= 192 || cz >= 192)
		return false;

	const std::vector<U7Object*> units = g_chunkObjectMap[cx][cz];
	for (U7Object* unit : units)
	{
		if (!unit || unit == field)
			continue;
		const int ux = static_cast<int>(std::floor(unit->m_Pos.x));
		const int uz = static_cast<int>(std::floor(unit->m_Pos.z));
		if (ux != tx || uz != tz)
			continue;
		if (std::fabs(unit->m_Pos.y - field->m_Pos.y) > 0.15f)
			continue;
		if (TryConsumeHazardField(field, unit, announceResist))
			return true;
	}
	return false;
}

static const MonsterData* MonsterRecordForShape(int shape)
{
	for (const MonsterData& md : g_monsterData)
	{
		if (static_cast<int>(md.m_shape) == shape)
			return &md;
	}
	return nullptr;
}

void PullEnemyIntoCombat(U7Object* unit)
{
	if (!kCombatStateEnabled || !unit || !g_mainState)
		return;
	if (unit->m_Team != 1)
		return;
	if (unit->m_UnitType != U7Object::UnitTypes::UNIT_TYPE_NPC
		&& unit->m_UnitType != U7Object::UnitTypes::UNIT_TYPE_MONSTER)
		return;
	if (unit->IsDeathStatus() || unit->GetIsDead())
		return;

	// Enter first. EnterCombatMode clears the console, so the damage line
	// that follows this call is the one that stays on screen.
	if (!g_isCombatMode)
	{
		if (IsAutomaticCombatSuppressed())
			return;
		g_mainState->EnterCombatMode();
	}
	if (g_isCombatMode)
		g_mainState->EnsureCombatParticipant(static_cast<int>(unit->m_ID), false);
}

void ApplyFireFieldDamage(U7Object* victim, U7Object* field)
{
	if (!victim || victim->IsDeathStatus() || victim->GetIsDead())
		return;
	if (victim->m_UnitType != U7Object::UnitTypes::UNIT_TYPE_NPC
		&& victim->m_UnitType != U7Object::UnitTypes::UNIT_TYPE_MONSTER)
		return;

	// Enter and the field's own pulse share one gap so a step is not hit twice.
	const float now = SpellClockNow();
	if (now - victim->m_fireFieldHurtAt < kFireFieldPulseSec * 0.9f)
		return;
	victim->m_fireFieldHurtAt = now;

	// Exult Actor::reduce_health: monster immune/vulnerable, no armor soak.
	int delta = 2 + static_cast<int>(CombatRoll(3));
	const int shape = victim->m_shapeData ? victim->m_shapeData->m_shape : -1;
	const MonsterData* md = MonsterRecordForShape(shape);
	const unsigned char fireBit = static_cast<unsigned char>(1u << static_cast<unsigned>(WeaponDamageType::Fire));
	if (md && (md->m_unknown0B & fireBit) != 0)
		delta = 0;
	else if (md && (md->m_unknown0A & fireBit) != 0)
		delta *= 2;

	// Before the log. Starting combat clears the console.
	if (field && field->m_flameStrikeField)
	{
		PullEnemyIntoCombat(victim);
		if (field->m_flameStrikeCasterId > 0)
			PullEnemyIntoCombat(GetObjectFromID(field->m_flameStrikeCasterId));
	}

	if (delta > 0)
	{
		// Fire Field, Fire Ring, and Flame Strike all burn through this hit.
		// Party victims match the red damage number. Everyone else is white.
		const std::string name = victim->m_name.empty() ? "Someone" : victim->m_name;
		const bool partyVictim = victim->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC
			&& g_Player
			&& g_Player->NPCIDInParty(victim->m_NPCID);
		AddCombatLogString(
			name + " takes " + std::to_string(delta) + " damage from fire!",
			partyVictim ? RED : WHITE);
		ApplyCombatDamage(victim, static_cast<float>(delta), nullptr);
	}

	if (victim->IsDeathStatus() || victim->GetIsDead())
		return;
	if ((victim->m_flags & kObjFlagAsleep) != 0 && !victim->IsKnockedOut())
	{
		victim->ClearSleep();
		victim->StopSleepTimer();
		victim->AnnounceStatusFlag(kObjFlagAsleep, false);
	}
}

namespace
{
	std::vector<int> g_timedFireFieldIds;
}

void NoteTimedFireField(int objectId)
{
	if (objectId <= 0)
		return;
	for (int id : g_timedFireFieldIds)
	{
		if (id == objectId)
			return;
	}
	g_timedFireFieldIds.push_back(objectId);
}

void ForgetTimedFireField(int objectId)
{
	for (auto it = g_timedFireFieldIds.begin(); it != g_timedFireFieldIds.end(); ++it)
	{
		if (*it == objectId)
		{
			g_timedFireFieldIds.erase(it);
			return;
		}
	}
}

void AdvanceFireFieldRounds()
{
	const std::vector<int> ids = g_timedFireFieldIds;
	for (int id : ids)
	{
		U7Object* field = GetObjectFromID(id);
		if (!field || field->GetIsDead() || field->m_fireFieldTurnsRemaining <= 0)
		{
			ForgetTimedFireField(id);
			continue;
		}
		field->m_fireFieldTurnsRemaining -= 1;
		if (field->m_fireFieldTurnsRemaining <= 0)
			field->ExpireFireField();
	}
}

void FreezeFireFieldsForTurns()
{
	const float now = SpellClockNow();
	const std::vector<int> ids = g_timedFireFieldIds;
	for (int id : ids)
	{
		U7Object* field = GetObjectFromID(id);
		if (!field || field->GetIsDead())
		{
			ForgetTimedFireField(id);
			continue;
		}
		if (field->m_fireFieldTurnsRemaining > 0)
			continue;
		if (field->m_fireFieldEndsAt <= 0.0f)
		{
			ForgetTimedFireField(id);
			continue;
		}
		const float remaining = field->m_fireFieldEndsAt - now;
		if (remaining <= 0.0f)
		{
			field->ExpireFireField();
			continue;
		}
		const float rounds = (remaining / kFireFieldLifetimeSec) * static_cast<float>(kFireFieldTurnRounds);
		field->m_fireFieldTurnsRemaining = std::max(1, static_cast<int>(std::lround(rounds)));
		field->m_fireFieldEndsAt = 0.0f;
	}
}

void ReleaseFireFieldsToRealTime()
{
	const float now = SpellClockNow();
	const std::vector<int> ids = g_timedFireFieldIds;
	for (int id : ids)
	{
		U7Object* field = GetObjectFromID(id);
		if (!field || field->GetIsDead())
		{
			ForgetTimedFireField(id);
			continue;
		}
		if (field->m_fireFieldTurnsRemaining <= 0)
			continue;
		const float sec = (static_cast<float>(field->m_fireFieldTurnsRemaining) / static_cast<float>(kFireFieldTurnRounds))
			* kFireFieldLifetimeSec;
		field->m_fireFieldTurnsRemaining = 0;
		field->m_fireFieldEndsAt = now + sec;
		field->m_fireFieldNextPulse = now;
	}
}

void ApplyFireFieldPulse(U7Object* field)
{
	if (!field || field->GetIsDead() || field->m_isContained || !field->m_Visible)
		return;

	const int tx = static_cast<int>(std::floor(field->m_Pos.x));
	const int tz = static_cast<int>(std::floor(field->m_Pos.z));
	if (tx < 0 || tz < 0 || tx >= 3072 || tz >= 3072)
		return;

	const int cx = tx / 16;
	const int cz = tz / 16;
	if (cx < 0 || cz < 0 || cx >= 192 || cz >= 192)
		return;

	// Copy first. A killing blow can drop the victim out of the chunk vector.
	const std::vector<U7Object*> units = g_chunkObjectMap[cx][cz];
	for (U7Object* unit : units)
	{
		if (!unit || unit == field)
			continue;
		const int ux = static_cast<int>(std::floor(unit->m_Pos.x));
		const int uz = static_cast<int>(std::floor(unit->m_Pos.z));
		if (ux != tx || uz != tz)
			continue;
		if (std::fabs(unit->m_Pos.y - field->m_Pos.y) > 0.15f)
			continue;
		ApplyFireFieldDamage(unit, field);
	}
}

void CheckContactFieldsAt(U7Object* unit)
{
	if (!unit || unit->IsDeathStatus() || unit->GetIsDead())
		return;
	if (unit->m_UnitType != U7Object::UnitTypes::UNIT_TYPE_NPC
		&& unit->m_UnitType != U7Object::UnitTypes::UNIT_TYPE_MONSTER)
		return;

	const int tx = static_cast<int>(std::floor(unit->m_Pos.x));
	const int tz = static_cast<int>(std::floor(unit->m_Pos.z));
	if (tx < 0 || tz < 0 || tx >= 3072 || tz >= 3072)
		return;

	const int cx = tx / 16;
	const int cz = tz / 16;
	if (cx < 0 || cz < 0 || cx >= 192 || cz >= 192)
		return;

	// Copy first. A successful poison or sleep roll removes the field from this chunk.
	const std::vector<U7Object*> objects = g_chunkObjectMap[cx][cz];
	for (U7Object* obj : objects)
	{
		if (!obj || obj == unit || !obj->m_objectData || !obj->m_shapeData)
			continue;
		if (obj->GetIsDead() || obj->m_isContained || !obj->m_Visible)
			continue;

		const int shape = obj->m_shapeData->m_shape;
		const bool fireField = (shape == kFireFieldShape);
		const bool hazard = (shape == kPoisonFieldShape || shape == kSleepFieldShape);
		const bool caltrops = obj->m_objectData->m_isTrap
			&& GetContactFieldType(shape) == ContactFieldType::Caltrops;
		if (!fireField && !hazard && !caltrops)
			continue;

		const int ox = static_cast<int>(std::floor(obj->m_Pos.x));
		const int oz = static_cast<int>(std::floor(obj->m_Pos.z));
		if (ox != tx || oz != tz)
			continue;

		// Exult hatch / field: same lift (tiny epsilon for surface snap).
		if (std::fabs(unit->m_Pos.y - obj->m_Pos.y) > 0.15f)
			continue;

		if (fireField)
			ApplyFireFieldDamage(unit, obj);
		else if (hazard)
		{
			if (TryConsumeHazardField(obj, unit, true))
				obj->ExpireFireField();
		}
		else
			ApplyCaltropDamage(unit);
	}
}

void ApplyStandingFireFieldDamage(U7Object* unit)
{
	if (!unit || unit->IsDeathStatus() || unit->GetIsDead())
		return;
	if (unit->m_UnitType != U7Object::UnitTypes::UNIT_TYPE_NPC
		&& unit->m_UnitType != U7Object::UnitTypes::UNIT_TYPE_MONSTER)
		return;

	const int tx = static_cast<int>(std::floor(unit->m_Pos.x));
	const int tz = static_cast<int>(std::floor(unit->m_Pos.z));
	if (tx < 0 || tz < 0 || tx >= 3072 || tz >= 3072)
		return;

	const int cx = tx / 16;
	const int cz = tz / 16;
	if (cx < 0 || cz < 0 || cx >= 192 || cz >= 192)
		return;

	const std::vector<U7Object*> objects = g_chunkObjectMap[cx][cz];
	for (U7Object* obj : objects)
	{
		if (!obj || obj == unit || !obj->m_shapeData)
			continue;
		if (obj->GetIsDead() || obj->m_isContained || !obj->m_Visible)
			continue;
		const int shape = obj->m_shapeData->m_shape;
		const bool fireField = (shape == kFireFieldShape);
		const bool hazard = (shape == kPoisonFieldShape || shape == kSleepFieldShape);
		if (!fireField && !hazard)
			continue;
		const int ox = static_cast<int>(std::floor(obj->m_Pos.x));
		const int oz = static_cast<int>(std::floor(obj->m_Pos.z));
		if (ox != tx || oz != tz)
			continue;
		if (std::fabs(unit->m_Pos.y - obj->m_Pos.y) > 0.15f)
			continue;
		if (fireField)
			ApplyFireFieldDamage(unit, obj);
		else if (TryConsumeHazardField(obj, unit))
			obj->ExpireFireField();
	}
}

void SpawnFloatingCombatText(Vector3 worldPos, const std::string& text, Color color)
{
	FloatingCombatText ft;
	ft.worldPos = worldPos;
	ft.text = text;
	ft.color = color;
	ft.age = 0.0f;
	ft.lifetime = 1.15f;
	g_floatingCombatTexts.push_back(ft);
}

void SpawnFloatingMissText(U7Object* target)
{
	if (!target)
		return;
	// Same head anchor as damage numbers.
	Vector3 textPos = target->m_centerPoint;
	textPos.y += 1.35f;
	SpawnFloatingCombatText(textPos, "MISS", WHITE);
}

void SpawnFloatingZeroDamageText(U7Object* target)
{
	if (!target)
		return;
	Vector3 textPos = target->m_centerPoint;
	textPos.y += 1.35f;
	const bool partyTarget = g_Player
		&& target->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC
		&& g_Player->NPCIDInParty(target->m_NPCID);
	const Color damageColor = partyTarget ? RED : WHITE;
	SpawnFloatingCombatText(textPos, "0", damageColor);
}

void UpdateFloatingCombatTexts()
{
	if (!g_Engine)
		return;
	const float dt = g_Engine->LastFrameInSeconds();
	for (auto it = g_floatingCombatTexts.begin(); it != g_floatingCombatTexts.end(); )
	{
		it->age += dt;
		if (it->age >= it->lifetime)
			it = g_floatingCombatTexts.erase(it);
		else
			++it;
	}
}

void DrawFloatingCombatTexts()
{
	if (!g_SmallFont || g_floatingCombatTexts.empty())
		return;

	const float fontSize = static_cast<float>(g_SmallFont->baseSize);
	const float drawScale = (g_DrawScale > 0.0f) ? g_DrawScale : 1.0f;
	// Match DrawCombatHPBars: bar sits 6px above the head anchor, 2px tall.
	constexpr float kBarScreenOffsetY = 6.0f;
	constexpr float kBarH = 2.0f;
	constexpr float kTextAboveBar = 2.0f;
	constexpr float kRisePixels = 18.0f;

	for (const FloatingCombatText& ft : g_floatingCombatTexts)
	{
		Vector2 screen = GetWorldToScreen(ft.worldPos, g_camera);
		screen.x /= drawScale;
		screen.y /= drawScale;

		const float t = std::clamp(ft.age / ft.lifetime, 0.0f, 1.0f);
		Color c = ft.color;
		c.a = static_cast<unsigned char>(255.0f * (1.0f - t));

		const float textW = MeasureTextEx(*g_SmallFont, ft.text.c_str(), fontSize, 1).x;
		const float startY = screen.y - kBarScreenOffsetY - kBarH - kTextAboveBar - fontSize;
		const Vector2 pos{
			screen.x - textW * 0.5f,
			startY - kRisePixels * t
		};
		DrawOutlinedText(g_SmallFont, ft.text, pos, fontSize, 1, c);
	}
}

void DrawCombatHPBars()
{
	if (!g_isCombatMode || !g_mainState)
		return;

	const float drawScale = (g_DrawScale > 0.0f) ? g_DrawScale : 1.0f;
	constexpr float kBarH = 2.0f;
	// Fixed world width (tiles/cells) so every combatant gets the same bar size.
	constexpr float kBarWorldWidth = 1.5f;

	// Camera-right on XZ so the bar stays 1.5 cells wide under rotation.
	Vector3 camForward = Vector3Subtract(g_camera.target, g_camera.position);
	camForward.y = 0.0f;
	if (Vector3LengthSqr(camForward) < 1e-6f)
		camForward = Vector3{ -1.0f, 0.0f, -1.0f };
	camForward = Vector3Normalize(camForward);
	Vector3 camRight = Vector3Normalize(Vector3CrossProduct(Vector3{ 0.0f, 1.0f, 0.0f }, camForward));
	const float halfW = kBarWorldWidth * 0.5f;

	auto drawBarFor = [&](U7Object* obj, bool party) {
		if (!obj || obj->GetIsDead() || obj->IsDeathStatus())
			return;
		if (obj->IsHiddenByInvisibility())
			return;

		Vector3 head = obj->m_centerPoint;
		head.y += 1.35f;

		Vector3 left = Vector3Add(head, Vector3Scale(camRight, -halfW));
		Vector3 right = Vector3Add(head, Vector3Scale(camRight, halfW));
		Vector2 screenL = GetWorldToScreen(left, g_camera);
		Vector2 screenR = GetWorldToScreen(right, g_camera);
		screenL.x /= drawScale;
		screenR.x /= drawScale;

		float barW = fabsf(screenR.x - screenL.x);
		if (barW < 1.0f)
			barW = 1.0f;

		Vector2 screen = GetWorldToScreen(head, g_camera);
		screen.x /= drawScale;
		screen.y /= drawScale;

		const float maxHp = GetCombatMaxHP(obj);
		const float ratio = std::clamp(obj->m_hp / maxHp, 0.0f, 1.0f);
		const float x = screen.x - barW * 0.5f;
		const float y = screen.y - 6.0f;

		DrawRectangle(static_cast<int>(x) - 1, static_cast<int>(y) - 1,
		              static_cast<int>(barW) + 2, static_cast<int>(kBarH) + 2,
		              Color{ 0, 0, 0, 200 });
		DrawRectangle(static_cast<int>(x), static_cast<int>(y),
		              static_cast<int>(barW), static_cast<int>(kBarH),
		              Color{ 40, 40, 40, 220 });

		Color fill = party ? Color{ 60, 200, 80, 255 } : Color{ 210, 55, 55, 255 };
		if (ratio <= 0.35f)
			fill = party ? Color{ 220, 180, 40, 255 } : Color{ 255, 120, 40, 255 };
		if (ratio <= 0.15f)
			fill = Color{ 255, 40, 40, 255 };

		const int fillW = static_cast<int>(barW * ratio);
		if (fillW > 0)
			DrawRectangle(static_cast<int>(x), static_cast<int>(y), fillW, static_cast<int>(kBarH), fill);
	};

	for (int pid : g_mainState->m_combatParticipants)
	{
		auto it = g_objectList.find(pid);
		if (it == g_objectList.end() || !it->second)
			continue;
		U7Object* obj = it->second.get();
		const bool party = g_Player && obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC
			&& g_Player->NPCIDInParty(obj->m_NPCID);
		const bool hostile = IsHostileCombatUnit(obj);
		if (party || hostile)
			drawBarFor(obj, party);
	}
}

void DrawCombatSelectionCircles()
{
	if (!g_isCombatMode || !g_mainState || !g_ResourceManager)
		return;

	Texture* circleTex = g_ResourceManager->GetTexture("Images/selection_circle.png");
	auto* flatModel = g_ResourceManager->GetModel("Models/3dmodels/flat.obj");
	if (!circleTex || !flatModel)
		return;

	SetMaterialTexture(&flatModel->GetModel().materials[0], MATERIAL_MAP_DIFFUSE, *circleTex);

	constexpr Color kPartyRing = Color{ 40, 220, 80, 230 };
	constexpr Color kEnemyRing = Color{ 230, 50, 50, 230 };

	auto drawGroundRing = [&](U7Object* obj, Color tint, float scale) {
		if (!obj || obj->GetIsDead() || obj->IsDeathStatus())
			return;
		if (obj->IsHiddenByInvisibility())
			return;
		const Vector3 pos = FlatUnderFeetOrigin(obj->m_Pos, scale, CombatGroundMarkerY(obj->m_Pos.y));
		rlDisableDepthMask();
		DrawModel(flatModel->GetModel(), pos, scale, tint);
		rlEnableDepthMask();
	};

	// Scale the selection image to the wider horizontal side of the enemy's box.
	auto enemyRingScale = [](const U7Object* obj) -> float {
		const float sx = obj->m_boundingBox.max.x - obj->m_boundingBox.min.x;
		const float sz = obj->m_boundingBox.max.z - obj->m_boundingBox.min.z;
		const float diameter = (sx > sz) ? sx : sz;
		if (diameter > 0.05f)
		{
			return diameter;
		}
		return 1.45f;
	};

	auto drawTargetRing = [&](U7Object* unit) {
		if (!unit || unit->m_target <= 0)
			return;
		auto tgtIt = g_objectList.find(unit->m_target);
		if (tgtIt != g_objectList.end() && tgtIt->second)
		{
			U7Object* target = tgtIt->second.get();
			drawGroundRing(target, kEnemyRing, enemyRingScale(target));
		}
	};

	// Turn-based: ring under whoever's turn it is (green party / red enemy).
	// Inter-turn pause has no active unit — no ring until the next combatant.
	if (g_mainState->m_combatMode
		&& g_mainState->m_combatMode->GetStyle() == CombatStyle::TurnBased)
	{
		auto* tb = dynamic_cast<TurnBasedCombatMode*>(g_mainState->m_combatMode.get());
		if (tb)
		{
			const int activeId = tb->GetActiveUnitId();
			int drawnEnemyRingId = -1;
			if (activeId >= 0)
			{
				auto it = g_objectList.find(activeId);
				if (it != g_objectList.end() && it->second)
				{
					U7Object* unit = it->second.get();
					const bool party = g_Player && g_Player->NPCIDInParty(unit->m_NPCID);
					if (party)
					{
						drawGroundRing(unit, kPartyRing, 1.35f);
						drawTargetRing(unit);
						if (unit->m_target > 0)
							drawnEnemyRingId = unit->m_target;
					}
					else
					{
						drawGroundRing(unit, kEnemyRing, enemyRingScale(unit));
						drawnEnemyRingId = activeId;
					}
				}
			}

			// Hover preview: red ring under an enemy a click would attack or cast on
			// (same gate as the lit combat cursor in GetOrdersCursor).
			if (tb->GetOrdersCursor() == CombatMode::OrdersCursorKind::Combat
				&& g_objectUnderMousePointer
				&& g_mainState->IsCombatEnemyObject(g_objectUnderMousePointer)
				&& static_cast<int>(g_objectUnderMousePointer->m_ID) != drawnEnemyRingId)
			{
				drawGroundRing(g_objectUnderMousePointer, kEnemyRing, enemyRingScale(g_objectUnderMousePointer));
			}
			return;
		}
	}

	// RTwP: selected party member receiving orders + their attack target.
	const int selectedId = g_mainState->m_combatSelectedPartyMemberObjectId;
	if (selectedId >= 0)
	{
		auto selIt = g_objectList.find(selectedId);
		if (selIt != g_objectList.end() && selIt->second)
		{
			U7Object* member = selIt->second.get();
			drawGroundRing(member, kPartyRing, 1.35f);
			drawTargetRing(member);
		}
	}
}
