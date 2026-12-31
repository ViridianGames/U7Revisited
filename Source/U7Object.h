#ifndef _U7OBJECT_H_
#define _U7OBJECT_H_

#include "Geist/Globals.h"
#include "Geist/BaseUnits.h"
#include <string>
#include <list>
#include <memory>
#include <vector>
#include <variant>
#include "lua.h"
#include "U7Globals.h"
#include "CombatMode.h"
#include "NpcAnimation.h"
#include "../ThirdParty/nlohmann/json.hpp"

using u7json = nlohmann::json;

struct ObjectData;
enum class ObjectTypes;
enum class ShapeDrawType;
class ShapeData;
struct NPCSchedule;

enum class EquipmentSlot
{
	SLOT_HEAD = 0,
	SLOT_NECK,
	SLOT_TORSO,
	SLOT_LEGS,
	SLOT_HANDS,
	SLOT_FEET,
	SLOT_LEFT_HAND, // Shield
	SLOT_RIGHT_HAND, // Weapon
	SLOT_AMMO,
	SLOT_LEFT_RING,
	SLOT_RIGHT_RING,
	SLOT_BELT,
	SLOT_BACKPACK,
	SLOT_COUNT
};

// Shape-frame / skeletal playback for non-NPC props.
// Auto: TFA ambient loop (bubbles) or lit light-source mesh idle (sconce/torch fire).
// Scripted: frames only from usecode scripts / SetFrame (spins, craft tools in use).
// Frozen: hold current frame / rest pose (idle loom, post-spin Triples wheel).
enum class ObjectAnimMode : uint8_t
{
	Auto = 0,
	Scripted = 1,
	Frozen = 2
};

// Exult Actor::Casting_mode — blue glowing arms (SHAPES.VGA 859) during cast scripts.
enum class CastingMode : uint8_t
{
	NotCasting = 0,
	InitCasting = 1,         // begin_casting; next usecode script will show frames
	ShowCastingFrames = 2    // overlay shape 859 while the cast script runs
};

// NPCData::status is the raw npc.dat rflags word (Exult Actor::read).
// Bits 3–4 = alignment (Neutral/Good/Evil/Chaotic). Bit 15 (0x8000) = dead.
// Never use 0x0008 as "dead" — that is Good alignment (Avatar ships with status 0x0008).
constexpr unsigned short kNpcDatStatusDead = 0x8000;
// Exult Obj_flags bits on U7Object::m_flags (get/set/clear_item_flag).
constexpr unsigned int kObjFlagInvisible  = (1u << 0);
constexpr unsigned int kObjFlagAsleep     = (1u << 1);
constexpr unsigned int kObjFlagCharmed    = (1u << 2);
constexpr unsigned int kObjFlagCursed     = (1u << 3);
constexpr unsigned int kObjFlagDead       = (1u << 4);
// Exult Obj_flags::in_party. Set when a party member dies so Resurrect can
// put them back. Living members stay on the party list.
constexpr unsigned int kObjFlagInParty    = (1u << 6);
constexpr unsigned int kObjFlagParalyzed  = (1u << 7);
constexpr unsigned int kObjFlagPoisoned   = (1u << 8);
constexpr unsigned int kObjFlagProtection = (1u << 9);
// Exult Obj_flags::might. Mass Might adds min(stat, 15) to str/dex/int/combat.
constexpr unsigned int kObjFlagMight      = (1u << 12);
// Exult Obj_flags::in_action. Set while the Dance spell has this actor spinning.
constexpr unsigned int kObjFlagInAction   = (1u << 15);
// Exult Obj_flags::met. Set the first time an NPC's portrait is shown in a
// conversation; from then on clicking them gives their name, not their type.
constexpr unsigned int kObjFlagMet        = (1u << 28);

// Food levels run from 0 to 31. Everyone starts at 18 (decomp appts.c). A party
// member with less than 10 is hungry, and gets no health back over time.
constexpr int kMaxFood = 31;
constexpr int kStartingFood = 18;
constexpr int kWellFed = 10;

struct NPCData
{
	unsigned char x;
	unsigned char y;
	unsigned short shapeId;
	unsigned short type;
	unsigned char proba;
	unsigned short data1;
	unsigned char lift;
	unsigned short health;

	unsigned short index;
	unsigned short referent;
	unsigned short status;
	unsigned char str;
	unsigned char dex;
	unsigned char iq;
	unsigned char combat;
	unsigned char magic;
	unsigned char DAM;
	char soak1[3];
	unsigned short status2;
	unsigned short id;
	char soak2[2];
	unsigned int xp;
	unsigned char training;
	unsigned short primary;
	unsigned short secondary;
	unsigned short oppressor;
	unsigned short ivrx;
	unsigned short ivry;
	unsigned short svrx;
	unsigned short svry;
	unsigned short status3;
	char soak3[5];
	unsigned char acty;
	char soak4[29];
	unsigned char SN;
	unsigned char V1;
	unsigned char V2;
	unsigned char food;
	char soak5[7];
	char name[16];
	std::vector<NPCSchedule> m_schedule;
	// Walk anim: [direction][frame]. 8 directions:
	// 0=SW, 1=W, 2=NW, 3=N, 4=NE, 5=E, 6=SE, 7=S.
	// Until dedicated cardinal art exists, W/N/E/S duplicate the adjacent diagonal.
	std::vector<std::vector<Texture *> > m_walkTextures;
	// True when textures came from an upright WalkSheet (no ±45° billboard tilt).
	bool m_walkTexturesUpright = false;
	// Full SHAPES.VGA action clips (walk/attack/sit/…), used where no walk sheet covers an action.
	NpcActionTextures m_actionTextures;
	// Upright character-sheet art for the actions other than walking (the
	// sheet's other strips; see LoadCharacterSheet). All sheets draw
	// at one fixed pixel scale (kSheetPixelsPerTile in DrawWalkBillboard). An action
	// with no sheet keeps its SHAPES.VGA frames.
	NpcActionTextures m_sheetActionTextures;

	int m_currentActivity;
	int m_lastActivity = -1; // Track last activity to detect changes
	bool m_saidHungry = false; // Has mentioned being hungry; reset by eating enough
	int m_objectID;

	// Equipment system - maps slot to object ID (-1 = empty slot)
	std::map<EquipmentSlot, int> m_equipment;

	// Helper methods
	int GetEquippedItem(EquipmentSlot slot) const
	{
		auto it = m_equipment.find(slot);
		return (it != m_equipment.end()) ? it->second : -1;
	}

	void SetEquippedItem(EquipmentSlot slot, int objectId);

	void UnequipItem(EquipmentSlot slot);

	bool HasItemEquipped(EquipmentSlot slot) const
	{
		auto it = m_equipment.find(slot);
		return (it != m_equipment.end() && it->second != -1);
	}

	// Prefer Images/WalkSheets/<sanitized_name>.png, then the character type's sheet
	// (Images/WalkSheets/Types, see WalkSheetTypeStem); else shape frames.
	// Avatar (id 0) uses avatar_male / avatar_female instead of "avatar.png".
	bool BuildWalkTextures(int shapenum, bool avatarMale = true);
};

// Fill 8-direction walk textures for NPCs or monsters from a shape's frames.
// Layout: 0=SW, 1=W, 2=NW, 3=N, 4=NE, 5=E, 6=SE, 7=S.
bool FillWalkTextures(std::vector<std::vector<Texture*>>& outTextures, int shapenum);

// Character sheet: one PNG per character holding every animation it draws
// upright. 8 rows, top to bottom S, SE, E, NE, N, NW, W, SW (camera-relative);
// square cells (cell = height / 8), all one size; the animations side by side
// as column strips. Default strips, left to right (CharacterSheetLayout):
//   walk 4, ready 1, attack1h 4, attack2h 4, shoot 2, cast 1, kneel 1, sit 1,
//   up 1, out 1  (20 columns)
// <sheet>.txt beside the PNG replaces that list, one "<action> <frames>" per
// line in column order (actions as NpcAnimActionSheetSuffix, plus "walk"), for
// art with other frame counts or extra strips ("stand" = an idle loop). A sheet
// with fewer columns uses the strips that fit: 4 columns is a walk on its own.
// Every strip but walk goes to npc->m_sheetActionTextures. False if the file is
// missing, invalid, or has no walk strip.
bool LoadCharacterSheet(NPCData* npc, const std::string& path);
// The same for any owner (monsters keep their art on the U7Object).
bool LoadCharacterSheet(const std::string& path, std::vector<std::vector<Texture*>>& walk,
                        NpcActionTextures& actions);

// Character-type sheet for an NPC shape, from Images/WalkSheets/Types/types.txt
// ("sage", "peasant_452", ...): the character sheet Types/<stem>.png.
// nullptr when the shape has no type sheet.
const std::string* WalkSheetTypeStem(int shapenum);

// Sanitize NPC name → WalkSheet file stem: lowercase, spaces/hyphens → underscores.
std::string WalkSheetStemFromNpcName(const char* name, size_t maxLen = 16);

// Prefer this NPC's own character sheet (Images/WalkSheets/<name>.png), then its
// type's (or avatar_male/female for the Avatar), else shape frames.
bool ApplyNPCWalkTextures(NPCData* npc, int shapenum, bool avatarMale = true);

// Avatar: prefer Images/WalkSheets/avatar_{male|female}.png, else shape 721/989.
bool ApplyAvatarWalkTextures(NPCData* npc, bool male);


// MonsterData - Stats for monster types loaded from STATIC/MONSTERS.DAT (25 bytes per record).
// Exact format: https://wiki.ultimacodex.com/wiki/Ultima_VII_monster_file_format
// These are the *base definitions* for creatures spawned by eggs, etc.
// Graphics are already loaded into g_shapeTable via normal shape parsing.
struct MonsterData
{
	unsigned char m_raw[25];           // Exact 25-byte record (preserved for unmapped fields)

	// === Documented layout (from Ultima Codex wiki) ===
	//unsigned short shapeFrame;       // 0x00-0x01 : Shape (bits 0-9) + Frame (bits 10-14)
	unsigned short m_shape;
	unsigned short m_frame;

	// Primary stats (0x02-0x09)
	unsigned char m_strength;          // 0x02
	unsigned char m_dexterity;         // 0x03
	unsigned char m_intelligence;      // 0x04
	unsigned char m_combat;            // 0x05
	unsigned char m_magic;             // 0x06
	unsigned char m_hitPoints;         // 0x07
	unsigned char m_armor;             // 0x08
	unsigned char m_damage;            // 0x09

	// Flags and category (starting at 0x0A)
	unsigned char m_unknown0A;         // 0x0A
	unsigned char m_unknown0B;         // 0x0B
	unsigned char m_alignmentFlags;    // 0x0C - alignment + basic behavior bits
	unsigned char m_monsterCategory;   // 0x0D - often used by monster eggs / spawners
	unsigned char m_flagsByte = 0;     // MONSTERS.DAT byte 9 (Exult Monster_info::flags)
	bool m_flies = false;              // flags bit 0 (Exult Monster_info::fly)
	bool m_swims = false;              // flags bit 1 (Exult Monster_info::swim): water only
	bool m_cantBleed = false;          // MONSTERS.DAT byte 12 bit 6 (Exult Monster_info::cant_bleed)
	bool m_cantYell = false;           // MONSTERS.DAT byte 12 bit 5 (Exult Monster_info::cant_yell)
	unsigned char m_equipOffset = 0;   // Byte 14: 1-based EQUIP.DAT record (0 = none)

	// Bytes 0x0E-0x18 contain additional data (experience, treasure, immunities, sounds, etc.)
	// Left in m_raw[] until specifically needed.

	// === Runtime / convenience fields ===
	std::string   m_name;             // Optional name for debugging / tools
};


// EggType - Main behavior of the egg
enum class EggType
{
	MonsterSpawner = 0,
	ProximitySound,
	Jukebox,
	Voice,
	Weather,
	Teleporter,
	Path,
	Usecode,
	Missile, // itype 6. Dungeon dart / lightning / fireball traps. Usually shape 200.
	Button,  // itype 10. Hatches nearby eggs whose criteria is external.
	// Add more as needed for the demo and beyond
};

enum class EggCriteria : uint8_t
{
	CachedIn = 0, // Treated as AvatarNear with large radius (48-64 tiles) to simulate original chunk-caching behavior
	PartyNear = 1,
	AvatarNear = 2,
	AvatarFar = 3,
	AvatarFootpad = 4,
	PartyFootpad = 5,
	SomethingOn = 6,
	External = 7,
};

// Large radius used for CachedIn criteria (simulates original U7 "chunk cached in" behavior).
constexpr float CACHED_IN_RADIUS = 64.0f;

// Small radius used before a monster egg spawns to check for existing live monsters
// of the same shape near this egg. Kept deliberately small to avoid counting monsters
// spawned by other nearby eggs. Only monsters inside this radius are considered
// "still occupying the camp" for anti-stacking purposes.
constexpr float MONSTER_SPAWN_CHECK_RADIUS = 12.0f;

// String tables for debug output (temporary)
inline const char* g_eggTypeStrings[] = {
	"MonsterSpawner",
	"ProximitySound",
	"Jukebox",
	"Voice",
	"Weather",
	"Teleporter",
	"Path",
	"Usecode",
	"Missile",
	"Button"
};

inline const char* g_eggCriteriaStrings[] = {
	"CachedIn",
	"PartyNear",
	"AvatarNear",
	"AvatarFar",
	"AvatarFootpad",
	"PartyFootpad",
	"SomethingOn",
	"External"
};

struct EggData
{
	EggType m_type = EggType::MonsterSpawner;
	EggCriteria m_criteria = EggCriteria::CachedIn; // MUST have at least this (see CachedIn handling in monster spawners)
	uint8_t m_distance = 8;
	uint8_t m_probability = 100;
	bool m_hasTriggered = false;
	bool m_onceOnly = false;
	bool m_nocturnal = false;
	bool m_autoReset = false;
	bool m_shouldReset = false;
	// Weather eggs: probability fail does not set hasTriggered; one roll per visit.
	bool m_rolledThisVisit = false;

	uint8_t m_specificValue = 0;
	// Weather eggs: data1 high byte = duration in game minutes (0 = continuous).
	uint8_t m_durationMinutes = 0;
	std::string m_audioFile;
	int m_usecodeFunc = 0;

	// Monster spawner extras (optional)
	int m_monsterShape = 0;
	int m_monsterFrame = 0;
	int m_spawnCount = 1;
	float m_spawnChance = 1.0f;
	uint8_t m_monsterAlignment = 0;  // 0=neutral, 1=good, 2=evil, 3=chaotic (from mode bits 0-1)
	uint8_t m_monsterWorkType = 0;   // workType / schedule hint (0 often combat for spawners)
	int m_monsterTypeIndex = -1;     // 0-64 index into g_monsterData for stats; -1 = unset

	// Teleport extras
	Vector3 m_teleportDest = {0, 0, 0};
	int m_destMap = 0;

	// Missile egg (itype 6). data1 is the weapon shape. data2 low is direction
	// (0–7, or 8+ to aim at the party). data2 high is the pause between shots
	// in 0.2s steps. Armed traps keep firing while the Avatar is in weapon range.
	int m_missileWeapon = 0;
	uint8_t m_missileDir = 0;
	uint8_t m_missileDelay = 0;
	bool m_missileArmed = false;
	float m_missileNextAt = 0.0f;

	// Button egg (itype 10). data1 low byte is how far to look for external eggs.
	uint8_t m_buttonRadius = 0;
};

class U7Object : public Unit3D
{
public:
	enum class UnitTypes
	{
		UNIT_TYPE_STATIC = 0,
		// Static objects cannot be changed.  They cannot be moved, created or destroyed. They may have animations or lighting effects but are otherwise unchanging.  They do not have inventories or scripts.
		UNIT_TYPE_OBJECT,
		// Generic object, can be moved, created and destroyed.  May have an inventory.  May have an attached Lua script.  Clever use of scripts can make these objects behave like NPCs, but that should be discouraged.
		UNIT_TYPE_NPC,
		// Non-player character, can move, can have schedules and conversations, and has an inventory.  May have an attached Lua script.  Monsters are considered NPCs.
		UNIT_TYPE_EGG,
		// "Eggs" are what would be called "triggers" in later games.  They are invisible, intangible objects that "hatch" and run scripts when the player interacts with them or enters their bounding box.
		UNIT_TYPE_MONSTER,
		// Hostile or neutral creatures spawned from monster eggs. These are intentionally lighter than NPCs (no schedules, no conversations).
		UNIT_TYPE_LAST
	};

	U7Object()
		: m_Pos({0.0f, 0.0f, 0.0f})
		  , m_Dest({0.0f, 0.0f, 0.0f})
		  , m_Direction({0.0f, 0.0f, 0.0f})
		  , m_Scaling({1.0f, 1.0f, 1.0f})
		  , m_anchorPos({0.0f, 0.0f, 0.0f})
		  , m_ExternalForce({0.0f, 0.0f, 0.0f})
		  , m_Angle(0.0f)
		  , m_ObjectType(0)
		  , m_Frame(0)
		  , m_Quality(0)
		  , m_Visible(false)
		  , m_Selected(false)
		  , m_isActivated(false)
		  , m_activationTimer(0.0f)
	      , m_actCooldown(0.125f)
		  , m_BaseSpeed(0.0f)
		  , m_BaseMaxHP(0.0f)
		  , m_BaseHP(0.0f)
		  , m_BaseAttack(0.0f)
		  , m_BaseDefense(0.0f)
		  , m_BaseTeam(0.0f)
		  , m_speed(0.0f)
		  , m_hp(0.0f)
		  , m_mana(0.0f)
		  , m_combat(0.0f)
		  , m_magic(0.0f)
		  , m_Team(0)
		  , m_GravityFlag(false)
		  , m_ExternalForceFlag(false)
		  , m_BounceFlag(false)
		  , m_Mesh(nullptr)
		  , m_Texture(nullptr)
		  , m_DropShadow(nullptr)
		  , m_ObjectConfig(nullptr)
		  , m_drawType(ShapeDrawType(0))
		  , m_shapeData(nullptr)
		  , m_objectData(nullptr)
		  , m_distanceFromCamera(0.0)
		  , m_boundingBox({0})
		  , m_terrainCenterPoint({0.0f, 0.0f, 0.0f})
		  , m_centerPoint({0.0f, 0.0f, 0.0f})
		  , m_isCustomMesh(false)
		  //, m_customMeshName(nullptr)
		  , m_customMesh(nullptr)
		  , m_meshOutline(true)
		  , m_isContainer(false)
		  , m_isContained(false)
		  , m_containingObjectId(-1)
		  , m_hasConversationTree(false)
		  , m_hasGump(false)
		  , m_NPCID(-1)
		  , m_InventoryPos({0.0f, 0.0f})
	{
	}

	virtual ~U7Object();

	virtual void Init(const std::string &configfile, int unitType, int frame);

	virtual void Shutdown();

	virtual void Update();

	virtual void Draw();

	virtual void Morph(ShapeDrawType drawType);
	virtual void Morph(const char* imagePath, ShapeDrawType drawType);

	virtual void Hide();

	virtual void Show();

	virtual void Attack(int unitid);

	virtual Vector3 GetPos() { return m_Pos; }
	virtual Vector2 GetChunkPos() { return Vector2{floor(m_Pos.x / 16), floor(m_Pos.z / 16)}; }
	virtual Vector3 GetDest() { return m_Dest; }
	virtual float GetSpeed() { return m_speed; }

	void SetInitialPos(Vector3 pos);

	// updatePathfinding false skips the neighborhood walk-cost refresh.
	// Bulk world rebuild places everything, then bakes the cost map once.
	virtual void SetPos(Vector3 pos, bool updatePathfinding = true);

	virtual void SetDest(Vector3 pos);

	// allowHierarchical: false = flat tile A* only (walk-to-use / levers).
	// tag: telemetry / policy (AvatarParty for player paths; StuckRepath for recovery).
	void PathfindToDest(Vector3 dest, bool allowHierarchical = true,
		PathCallerTag tag = PathCallerTag::Other);
	// Apply a precomputed waypoint list (combat chase / schedule apply).
	void ApplyPathWaypoints(std::vector<Vector3> waypoints);
	int PathfindToDestTracked(Vector3 dest); // Returns request ID for tracking (used by Lua)
	virtual void SetSpeed(float speed) { m_speed = speed; }

	void Activate(float timeNow, int maxFrames, int probability);
	void SetFrame(int frame); // Change object frame (e.g., for doors)
	// Absolute set_object_frame / UC_FRAME. Hides the walksheet only when that cel has no pixels.
	void SetAbsoluteFrame(int frame);

	void SetAnimMode(ObjectAnimMode mode) { m_animMode = mode; }
	// Play this object's model animation (its "idle" clip) for a while, then go
	// back to rest. It ends on its own, so a script that is cut short can't
	// leave a loom weaving forever.
	void AnimateMeshFor(float seconds) { m_meshAnimUntil = GetTime() + seconds; }
	ObjectAnimMode GetAnimMode() const { return m_animMode; }
	// Auto for TFA isAnimated ambient FX, or TFA light sources (fire mesh idle).
	// Non-light meshes with Extinguish-armatureAction rest on that clip's last frame.
	void ApplyDefaultAnimMode();
	// Play Extinguish-armatureAction once from frame 0, then hold the last frame
	// (torch 595 / spent sconce 535 after lit→unlit morph).
	void BeginMeshExtinguishOneShot();
	// Script-started play of one model clip from its start (Lua
	// play_model_animation), at the clip's own speed. With holdFrom/holdTo (seconds
	// into the clip), that span loops until ReleaseMeshHold, then the clip plays on
	// to its end and holds the last frame. The red moongate (157) rises, shimmers on hold, then sinks. While
	// this runs, frame scripts leave the shape frame alone (every frame of such a
	// shape draws the same model), and a frame script stepping frames back
	// releases the hold, since that is the original's closing animation. A
	// release goes straight on from the end of the held span.
	// Returns false when the model has no such clip.
	bool BeginMeshOneShot(const std::string& anim, float holdFrom = -1.0f, float holdTo = -1.0f);
	// Go straight to the end of the held span (the moongate's sink starts there).
	void ReleaseMeshHold()
	{
		if (m_meshHolding && m_meshScriptTime < m_meshHoldTo)
			m_meshScriptTime = m_meshHoldTo;
		m_meshHolding = false;
	}
	bool HasScriptMeshOneShot() const { return m_meshScriptOneShot; }
	// True until a script-started clip has reached its last frame.
	bool IsMeshOneShotPlaying() const { return m_meshScriptOneShot && m_meshOneShotPlaying; }
	void ClearMeshOneShot();
	// Valid shape-frame count for wrap/clamp (skips empty high frames when possible).
	int GetShapeAnimFrameCount() const;
	// After usecode scripts that touch frames finish: Auto if TFA-animated, else Frozen.
	void RestoreAnimModeAfterScript();

	void Interact(int event);
	// Run usecode function `usecode` (a shape's script, 0-1023) on this object,
	// as usecode's path_run_usecode does. Falls back to Interact when that
	// shape has no script or the number is not a shape.
	void InteractVia(int usecode, int event);

	bool GetIsMoving() { return m_isMoving; }

	float Pick(); //  Returns distance if hit, -1 if no hit
	float PickXYZ(Vector3 &pos); // Returns distance and hit point in pos.
	void RefreshLieFlatPickBox(); // Downed / dead: pick box matches the flat art drawn now.
	// Does the ray hit this object as it is drawn (its picture or model, not its
	// box)? Gives the distance along the ray.
	bool RayHitsDrawn(const Ray& ray, float& distance);
	// Scenery lying flat on the ground or floor that does nothing when clicked:
	// blood, carpets, the body in the Trinsic stables. Clicks go to what lies on it.
	bool IsFlatInertScenery() const;
	// Something happens when this is clicked, or it can be picked up.
	bool IsWorthClicking() const;
	// Small enough to carry: gets a little extra room around it for the mouse.
	bool CanBePickedUp() const;

	bool AddObjectToInventory(int objectid);

	bool RemoveObjectFromInventory(int objectid);

	bool IsInInventoryById(int objectid);

	bool IsInInventory(int shape, int frame = -1, int quality = -1);

	// ---------------------------------------------------------------------
	//  Type-specific Update / Draw functions
	//  These are called from the main Update() / Draw() based on m_UnitType.
	//  This structure makes it much easier to work on one category at a time
	//  and is a stepping stone toward eventually splitting into separate
	//  classes (U7Static, U7Interactive, U7NPC, U7Egg, U7Monster).
	// ---------------------------------------------------------------------

	void NPCUpdate();
	void NPCDraw();

	void StaticUpdate();
	void StaticDraw();

	void CustomMeshDraw(Color color);
	// Write this object's ID into the mesh-outline mask (custom meshes only).
	void DrawMeshId();

	void TryOpenDoorAtCurrentPosition();
	void InteractiveUpdate();
	void InteractiveDraw();
	// Shape 895. seconds > 0 arms the spell lifetime (Exult delay 100).
	void ArmFireField(float seconds);
	// Shape 768. Same removal clock as a fire field, forty seconds, no damage.
	void ArmEnergyField();
	void UpdateFireField();
	void ExpireFireField();
	// Usecode 087D: shape 854 frames 18-21 on the Avatar tile. Keep as a
	// find_nearby token (0897); do not draw a second body.
	bool IsUsecodeAvatarOverlay() const
	{
		return m_ObjectType == 854 && m_Frame >= 18 && m_Frame <= 21;
	}
	// activity_0–31. Egg creatures tick this while they are not chasing.
	void TickScheduleActivity();
	// activity_0–31 + proximity event 0 for MONSTERS.DAT objects with the schedule flag.
	void UpdateUsecodeObjectSchedule();

	void EggUpdate();
	void EggDraw();

	void MonsterUpdate();
	void MonsterDraw();

	// Shared 8-way walk billboard draw used by NPCs and monsters.
	// uprightSheet: replacement sheets are axis-aligned; skip the U7 isometric tilt.
	void DrawWalkBillboard(const std::vector<std::vector<Texture*>>& walkTextures, bool uprightSheet = false);
	// Dead bodies: death-frame texture drawn as a ground flat (not a billboard).
	void DrawCorpseFlat();

	const NpcActionTextures* GetNpcActionTextures() const;
	void SetNpcAnimAction(NpcAnimAction action, bool looping, float frameMs = 120.0f);
	void StartNpcAttackAnim(); // picks 1H/2H/Shoot from weapon; one-shot
	// Hold a single SHAPES.VGA pose from usecode UC_NPC_FRAME (cast / kneel / etc.).
	void ApplyNpcPoseFromUsecode(int poseNibble);
	void UpdateNpcAnim(float dt);

	// Casting frames overlay (shape 859 by default).
	void BeginCasting(int shape = 859);
	void DisplayCastingFrames();
	void HideCastingFrames();
	CastingMode GetCastingMode() const { return m_castingMode; }
	void DrawCastingFramesOverlay(Vector3 finalPos, Vector2 bodyDims, float billboardAngle, Color lighting);
	// The wielded weapon in the hand, drawn over the figure (Exult paint_weapon).
	// True when it drew (the weapon, or the casting glow in its place).
	bool DrawHeldWeapon(const Texture* body, Vector3 cardCenter, Vector2 cardDims, float cardRotation, Color lighting, bool behindPass);
	bool IsNpcAttackAnimPlaying() const { return m_npcAnimPlaying; }
	bool ConsumeNpcAnimHitEvent(); // true once when strike/release phase is reached

	void UpdateMovement();
	// Tiles a second for the Avatar and the party while the player steers with the
	// mouse or the keys. 0 = m_speed applies.
	float SteerSpeed() const;

	// Combat: pursue/attack m_target. Returns true when a valid target was engaged.
	bool EngageCombatTarget();

	// Called when this unit takes damage — hostile units retaliate against the attacker.
	void NotifyAttackedBy(U7Object* attacker);

	// Shared hostile AI during CombatState (monsters and hostile NPCs).
	void HostileCombatUpdate();
	// Party-aligned summons (Team 2, e.g. Swarm): distract hostiles, despawn off-screen.
	void AlliedMonsterUpdate();
	// Original combat: this party member moves and attacks from m_attackMode.
	// The Avatar does too, unless their stance is Manual.
	bool UsesOriginalStanceCombat() const;
	void UpdateOriginalCombat();
	// Pick a foe id from the attack-mode stance. foesAreParty: this unit hunts the party.
	int SelectAttackModeTarget(bool foesAreParty);

	void NPCInit(NPCData *npcData);
	void MonsterInit();
	// UNIT_TYPE_OBJECT walker from MONSTERS.DAT (usecode spawn). Not NPC, not combat-egg MONSTER.
	void InitUsecodeObjectSchedule();

	void HandleMonsterSpawnerEgg();
	// Spawn this egg's creature, or the field / wall it drops. Criteria already passed.
	void HatchMonsterEggNow();

	void HandleProximitySoundEgg();

	void HandleJukeboxEgg();

	void HandleVoiceEgg();

	void HandleWeatherEgg();

	void HandleTeleporterEgg();
	// Moves the party to this egg's destination: a path egg whose quality
	// matches, or the packed coordinates for quality 255.
	void TeleportPartyToEggDestination();
	// A moongate (776/777) is an egg in the original: stepping into it runs
	// its egg record (usecode or teleport) with the gate as the object.
	void GateEggUpdate();

	void HandlePathEgg();

	void HandleUsecodeEgg();
	void RunEggUsecodeScript();

	void HandleMissileEgg();
	void HandleButtonEgg();
	// Button eggs call this. External criteria, one hatch, then the hatched flag.
	void HatchExternalEgg();
	// One missile from this egg. False when a party-aimed trap has no target.
	bool LaunchMissileEgg();

	// Temporary debug helper - prints detailed, type-specific info about this egg
	void DebugPrintEggInfo() const;

	// Temporary debug helper - prints info for a monster (name, activity, alignment, str/dex/int/health)
	void DebugPrintMonsterInfo() const;

	// Pose frames (Exult): 0–15 one facing set, 16–31 the opposite.
	// sit=10/26, sleep=13/29. Setting a pose stops pathing so the billboard uses it.
	// KO and asleep lie flat as that sleep frame. True death lies flat as the
	// remains shape from the original body table.
	void SetOverrideFrame(int overrideFrame);
	void ClearOverrideFrame(const Vector3* toward = nullptr);
	bool IsSittingPose() const;
	bool IsSleepingPose() const;
	bool IsDeathStatus() const;
	/// Exult is_knocked_out: health <= 0 and not a true corpse.
	bool IsKnockedOut() const;
	/// Dead, KO, or asleep — draw and pick as a ground flat.
	bool ShouldLieFlat() const;
	/// Exult is_dying: health < -(strength / 3).
	bool IsDying() const;
	/// Combat KO: asleep + sleep pose; stays in party. No-op if already dead/asleep.
	void ApplyKnockOut();
	/// NPCs, monsters, and map objects with a monster shape (Erethian, golems).
	bool IsCreature() const;
	/// Spell/weapon sleep: set asleep, lie down, start wake/mend timer.
	void ForceSleep();
	/// Clear asleep and stand up from the sleep frame when appropriate.
	void ClearSleep();
	/// Combat-log line when a status flag newly turns on or off.
	/// Asleep, charmed, cursed, paralyzed, poisoned, protected.
	void AnnounceStatusFlag(unsigned int flag, bool applied);
	/// After healing: if HP >= 1 and asleep, stand up.
	void TryWakeFromHealing();
	/// Apply combat/script death: NPCs become lootable corpses; monsters stay as corpses.
	/// quiet skips the "is dead" console line (Armageddon kills the whole world).
	void ApplyDeath(bool quiet = false);
	/// Clear death status and restore an NPC (Resurrect). No-op for monsters.
	void ResurrectFromDeath();
	/// Exult Actor::bleed — shape 912 blood pool at feet (grow if already present).
	bool CanBleed() const;
	void Bleed();
	// Deletes ready.dat spell items from this inventory and any containers in it.
	void DeleteSpellItemsFromInventory();
	int GetSitFrameForFacing() const;
	int GetSleepFrameForFacing() const;
	int GetDeathFrameForFacing() const { return GetSleepFrameForFacing(); }
	void SitOnObject(U7Object* chair);
	// Lie down in a bed (Exult Sleep_schedule): on the bed, along it, head on
	// the pillow. Remembers the floor spot to step back to on waking.
	void LieOnObject(U7Object* bed);
	// Bed shapes: 696 / 363 run east-west, pillow west; 1011 / 312 run north-south, pillow north.
	// 696 and 1011: frame 0 bed, 1 cot, 2 stone bed; 3-16 are covers that lie
	// on a frame-0 bed one lift up, in pairs: odd made up, the next even
	// turned down (3/4 purple, 5/6 red, 7/8 orange, 9/10 lime, 11/12 blue,
	// 13/14 checked, 15/16 plaid).
	static bool IsBedShape(int shape);
	static bool IsBedCover(const U7Object* obj);
	// The cover lying on this bed, or nullptr.
	static U7Object* FindBedCover(const U7Object* bed);
	// The bed itself for a bed or cover object (a cover gives the bed under it).
	static U7Object* BedUnder(U7Object* bedOrCover);
	static bool IsEastWestBed(int shape);
	// The bed this NPC is asleep in, or nullptr.
	U7Object* GetSleepingBed() const;
	// Draw the NPC lying in its bed, fixed to the bed in the world so it stays
	// lined up as the camera turns. False (draws nothing) when not in a bed.
	bool DrawSleepingInBed();
	// Where a sleeper lies on its bed: centre of the body on the mattress, the
	// turn (0 = head north) and the frame used. False when not in a bed.
	bool GetSleepingInBedPlacement(Vector3& center, float& yawDegrees, int& frame) const;
	// After sitting/sleeping, step to a walkable tile so pathfinding isn't trapped
	// inside the furniture footprint / AABB. If toward is set, prefer a tile that
	// progresses toward that destination (faster schedule handoff).
	void UnstickFromFurniture(const Vector3* toward = nullptr);
	/// Snap off a solid pin (1×1 tree/lamp/stalactite, etc.) onto a ValidateMove-
	/// legal neighbor (or nearest walkable stand). Prefer tiles toward `toward`
	/// when set. Returns true if position changed.
	bool TryNudgeOffSolidBlocker(const Vector3* toward = nullptr);
	// Drop m_furnitureObjectId once the NPC has stepped clear of the seat tile
	// (keeps ValidateMove ignoring the chair AABB during the stand-up step).
	void ReleaseFurnitureIfClear();
	int GetFurnitureObjectId() const { return m_furnitureObjectId; }
	int GetClaimedFurnitureId() const { return m_claimedFurnitureId; }
	void ClaimFurniture(int objectId);
	void ReleaseFurnitureClaim();
	// True if another NPC has claimed/occupied this chair/bed.
	static bool IsFurnitureClaimedByOther(int furnitureObjectId, int selfObjectId);

	void CheckLighting();

	bool IsLocked();

	bool IsMagicLocked();

	// Spell/weapon missile in flight — skipped by walk collision.
	bool m_isProjectile = false;

	void SetFrames(int framex, int framey)
	{
		m_currentFrameX = framex;
		m_currentFrameY = framey;
	}

	// Serialization
	json SaveToJson() const;
	void WriteCombatFields(json& j) const;
	void ReadCombatFields(const json& j);

	static U7Object *LoadFromJson(const json &j);

	Vector3 m_Pos;
	Vector3 m_Dest;
	Vector3 m_Direction;
	Vector3 m_Scaling;
	Vector3 m_anchorPos;

	// Object Editor (sandbox F2): per-instance look tweaks from
	// Data/object_edits.csv. Only drawing uses them; tile, lift, walkability and
	// scripts still go by m_Pos. Identity values mean "untouched".
	Vector3 m_instanceOffset = { 0.0f, 0.0f, 0.0f }; // added to the draw position (tiles)
	Vector3 m_instanceScale = { 1.0f, 1.0f, 1.0f };  // times the shape's own scale
	float m_instanceYaw = 0.0f;                       // degrees about +Y
	// Set once an edit has been applied: the tile and lift the original data
	// put this object on, which is how the edit finds it again.
	bool m_hasInstanceEdit = false;
	int m_editOriginX = 0;
	int m_editOriginZ = 0;
	int m_editOriginLift = 0;

	// Pathfinding
	std::vector<Vector3> m_pathWaypoints; // Queue of waypoints to follow
	int m_currentWaypointIndex = 0; // Which waypoint we're moving toward
	bool m_isSchedulePath = false; // True for C++ schedule paths, false for Lua activity paths
	bool m_pathfindingPending = false; // True while waiting for pathfinding to complete
	int m_moveStuckFrames = 0; // Consecutive frames movement was fully blocked (slide failed)
	float m_schedulePathRetryAt = 0.0f; // GetTime() gate so failed schedule paths retry without spamming
	int m_pendingScheduleTime = -1; // schedule slot we're pathing for (commit m_lastSchedule on success)

	// NPC walks (schedules and activities, every NPC in the world). Long walks
	// come back from the planner in legs; each leg ends where the search budget
	// ran out and the next one is planned from there.
	Vector3 m_pathFinalGoal = { 0.0f, 0.0f, 0.0f }; // where the whole walk ends
	bool m_pathIsPartial = false;   // current waypoints end short of m_pathFinalGoal
	int m_pathLegs = 0;             // legs planned so far for this walk
	bool m_pathIsActivity = false;  // Lua activity walk (vs. schedule walk)
	int m_pathRequestSerial = 0;    // newest queued request; older results are dropped
	float m_npcBlockedTime = 0.0f;  // seconds waiting on a character in the next tile
	// When this unit entered its current tile. On a shared tile the later
	// arrival steps off; someone only walking through never pushes anyone.
	double m_tileEnteredTime = 0.0;
	int m_tileEnteredX = -1;
	int m_tileEnteredZ = -1;
	bool m_npcRepathedForBlock = false;
	int m_npcRepathCount = 0;       // replans this walk (world changed under the path)
	int m_heldDoorId = -1;          // door this NPC opened and will close behind itself
	int m_heldDoorNearest = 999;    // closest the NPC has been to that door (tiles)
	float m_heldDoorTime = 0.0f;
	int m_schedulePathFailures = 0; // failed plans for the current schedule slot
	bool m_scheduleGaveUp = false;  // slot committed without reaching its spot

	// True for NPCs the NPC planner and mover handle (not the Avatar, party,
	// or hostiles chasing a target in combat).
	bool UsesNpcPathMovement() const;
	// Follow m_pathWaypoints tile by tile. Returns false if there is no path.
	bool UpdateNpcPathMovement();
	// Close the door this NPC opened once it has walked on.
	void UpdateHeldDoor();
	// Open a closed door covering this tile if this NPC can.
	void OpenDoorOnTile(int worldX, int worldZ);
	// Plan the rest of the walk again from here (world changed under the path,
	// or a character is in the way). True if a new path was applied.
	bool RequestNpcRepath();
	// Abandon the current NPC walk where it stands.
	void StopNpcWalk(bool failed);
	// End of the current waypoints: plan the next leg or finish the walk.
	void FinishNpcPathLeg();
	// Stand up / release furniture before walking toward dest.
	void LeaveFurnitureToward(const Vector3& dest);
	// Last floor tile that ran CheckContactFieldsAt (caltrops etc.). Sentinel forces first enter.
	int m_contactFieldLastTx = -9999;
	int m_contactFieldLastTz = -9999;

	// path_run_usecode: after Avatar finishes walking, Interact(event) on the target object.
	bool m_hasPendingUsecode = false;
	int m_pendingUsecodeObjectId = -1;
	int m_pendingUsecodeEvent = 7;
	int m_pendingUsecodeFunction = -1; // usecode to run on arrival (-1: the object's own)
	bool m_pendingUsecodeExact = false; // walk onto the stand tile (no use-range shortcut)
	// Stand point we path toward — used for proximity when the usecode item is
	// carried (inventory items sit at 0,0,0 and must not drive "in range" checks).
	float m_pendingUsecodeProxX = 0.0f;
	float m_pendingUsecodeProxZ = 0.0f;
	bool m_pendingUsecodeHasProx = false;
	// How close (XZ Chebyshev tiles) counts as "close enough to use" for walk-to-use.
	// Generous enough that furniture blocking the stand tile still allows activation.
	static constexpr float kPathRunUseRange = 2.0f;
	void ClearPendingUsecode();
	void SetPendingUsecode(int objectId, int eventId);
	void SetPendingUsecode(int objectId, int eventId, float proxX, float proxZ);
	void SetPendingUsecodeFunction(int usecode) { m_pendingUsecodeFunction = usecode; }
	void SetPendingUsecodeExact(bool exact) { m_pendingUsecodeExact = exact; }
	// Stand-tile reach for exact walk-to-use (Orb gates): on the tile, not near it.
	static constexpr float kPathRunExactRange = 0.75f;
	void FirePendingUsecodeIfAny();
	// If within use-range of the pending target (or stand point), cancel path and fire.
	bool TryCompletePendingUsecodeByProximity(float maxDistXZ = kPathRunUseRange);

	// execute_usecode_array / delayed_execute_usecode_array (Exult Usecode_script).
	// Lua decompiler stores arrays reversed; elems may be int or string (say).
	// Multiple scripts may be pending on one object (sequential delayed barks, etc.).
	using UsecodeScriptElem = std::variant<int, std::string>;
	struct UsecodeScriptState
	{
		std::vector<UsecodeScriptElem> code;
		int ip = 0;
		float delayRemaining = 0.0f;
		bool noHalt = false;
		bool active = false;
	};
	std::vector<UsecodeScriptState> m_usecodeScripts;
	// Scripts started while UpdateUsecodeScript is inside an opcode. Appended after that step
	// so the list being stepped is not reallocated.
	std::vector<UsecodeScriptState> m_pendingUsecodeScripts;
	bool m_updatingUsecodeScript = false;
	void StartUsecodeScript(std::vector<UsecodeScriptElem> code, float initialDelaySec = 0.0f);
	void HaltUsecodeScript(bool force = false);
	bool IsInUsecodeScript() const;
	void UpdateUsecodeScript();

	// Exult set_to_attack / UC_ATTACK (0x7A): fire stored weapon/spell at stored target
	// when the cast script reaches the attack opcode (so the bolt waits for poses).
	void SetUsecodeAttackTarget(int targetId, int weaponShape);
	bool FireUsecodeAttack();
	int m_usecodeAttackTargetId = -1;
	int m_usecodeAttackWeaponShape = -1;
	// Combat spell: next flying projectile from this caster pauses orders on hit.
	// If the cast script ends with no projectile, pause orders then.
	bool m_pauseOrdersOnNextSpellProjectile = false;

	CastingMode m_castingMode = CastingMode::NotCasting;
	int m_castingShape = 859;

	Vector3 m_ExternalForce;

	float m_Angle;

	UnitTypes m_UnitType = UnitTypes::UNIT_TYPE_OBJECT;
	int m_ObjectType;
	int m_Frame;
	// Phase offset so TFA-animated props (swamp bubbles, etc.) do not all sync to frame 0.
	int m_animFrameOffset = 0;
	ObjectAnimMode m_animMode = ObjectAnimMode::Frozen;
	// Non-looping skeletal clip (e.g. Extinguish-armatureAction). Empty = use idle.
	std::string m_meshPoseAnim;
	int m_meshPoseFrame = 0;
	bool m_meshOneShotPlaying = false;
	float m_meshOneShotFrameTimer = 0.0f;
	// See BeginMeshOneShot.
	bool m_meshScriptOneShot = false;
	bool m_meshHolding = false;
	float m_meshHoldFrom = -1.0f;
	float m_meshHoldTo = -1.0f;
	float m_meshScriptTime = 0.0f; // seconds into the clip
	double m_meshAnimUntil = 0.0;  // See AnimateMeshFor
	int m_Quality;
	// Virtue stone (shape 330). Mark writes the Avatar's position onto this object.
	// Frame stays the stone's color. Eight stones are eight places.
	bool m_virtueMarked = false;
	float m_virtueX = 0.0f;
	float m_virtueY = 0.0f;
	float m_virtueZ = 0.0f;

	bool m_isFrameOverridden = false;
	int m_overrideFrame = 0;
	// Chair/bed object id while sitting/sleeping (-1 = none). Ignored by ValidateMove
	// collision so the NPC can stand up and walk away.
	int m_furnitureObjectId = -1;
	// Soft claim while walking to furniture (find_nearest_*), so two NPCs don't
	// target the same chair. Cleared on sit convert, unstick, or new claim.
	int m_claimedFurnitureId = -1;
	// Floor spot the NPC climbed into bed from; it steps back there on waking.
	// The bed's cover, if it has one, and whether we turned it down (we make
	// the bed again on waking only then).
	int m_bedCoverId = -1;
	bool m_bedCoverTurnedDown = false;
	Vector3 m_bedFloorPos = { 0, 0, 0 };
	bool m_hasBedFloorPos = false;
	bool m_Visible; // This is set to false for objects that are out of range or otherwise not visible
	bool m_ShouldDraw = true; // This is an override that can be set in a Lua script.
	// Absolute set_object_frame chose a cel with no pixels. Skip the walksheet until a pictured frame or a pose.
	bool m_drawSuppressedByEmptyFrame = false;
	bool m_Selected;

	bool m_isActivated;
	float m_activationTimer;
	float m_actCooldown; // Minimum time between activations (seconds)


	float m_BaseSpeed;
	float m_BaseMaxHP;
	float m_BaseHP;
	float m_BaseAttack;
	float m_BaseDefense;
	float m_BaseTeam;

	float m_speed;
	float m_hp;
	float m_mana; // Current mana; max is Magic (NPCData::magic / player magic)
	float m_combat;
	float m_magic;
	// 0 = neutral, 1 = hostile, 2 = party-aligned summon (Swarm insects, etc.)
	int m_Team;
	bool m_isFlying = false;
	// MONSTERS.DAT swim flag (fish, sea serpents): moves only over water.
	bool m_isSwimming = false;
	double m_swimNextMoveAt = 0.0;
	void SwimAbout();
	// Exult Monster_info::see_invisible (flags byte bit 7). Set in MonsterInit.
	bool m_canSeeInvisible = false;
	// Extra billboard/pick lift in world tiles (flying creatures ~waist height).
	float m_drawHeightOffset = 0.0f;
	// Don't draw the readied weapon in its hand. For the Patreon parade, where
	// an NPC can wear another's look: the weapon would follow the wrong figure.
	bool m_hideHeldWeapon = false;

	bool m_GravityFlag;
	bool m_ExternalForceFlag;
	bool m_BounceFlag;

	unsigned int m_flags = 0; // General-purpose flags bitfield for Exult intrinsics

	Mesh *m_Mesh;
	Texture *m_Texture;
	Texture *m_DropShadow;
	//std::unique_ptr<Mesh> m_customMesh = nullptr;
	bool m_isCustomMesh;
	std::string m_customMeshName;
	RaylibModel* m_customMesh = nullptr;
	bool m_meshOutline = true;
	//std::unique_ptr<ModTexture> m_texture = nullptr;

	Config *m_ObjectConfig;

	ShapeDrawType m_drawType;
	ShapeData *m_shapeData;
	ObjectData *m_objectData;

	double m_distanceFromCamera;

	Color m_color = WHITE;

	BoundingBox m_boundingBox;

	// The upright card a character was last drawn on, for clicks on its picture.
	struct DrawnCard
	{
		Texture texture = { 0 };
		Vector3 offset = { 0, 0, 0 }; // center, from m_Pos
		Vector2 size = { 0, 0 };
		float rotation = 0.0f;
		double time = -1.0;
	};
	DrawnCard m_drawnCard;

	Vector3 m_terrainCenterPoint;
	Vector3 m_centerPoint;

	bool m_isContainer;
	bool m_isContained;
	int m_containingObjectId;
	bool m_hasConversationTree;
	bool m_hasGump;

	int m_NPCID;

	bool m_isLit = true;

	Vector2 m_InventoryPos;
	// Spellbook (shape 761): the spells it holds, one bit per spell, one byte per
	// circle (Linear, then First..Eighth), as in U7's IREG and Exult.
	unsigned char m_spellCircles[9] = {};
	bool m_isSorted = false;
	bool m_shouldBeSorted = true;

	NPCData *m_NPCData = nullptr;

	// Monster walk anim (same 8-dir layout as NPCData::m_walkTextures).
	// Built in MonsterInit; empty ⇒ MonsterDraw falls back to InteractiveDraw.
	std::vector<std::vector<Texture*>> m_walkTextures;
	bool m_walkTexturesUpright = false;
	// Action clips for a creature with its own art (NPCs keep theirs in NPCData).
	// Null for everything else: these tables are 4.6 KB, and the world holds
	// hundreds of thousands of walls, plates and trees that never use them.
	struct MonsterActionSprites
	{
		NpcActionTextures actions;
		// Character sheet's other strips (NPCData::m_sheetActionTextures for NPCs).
		NpcActionTextures sheet;
	};
	std::unique_ptr<MonsterActionSprites> m_monsterSprites;
	// Monster art: its type's character sheet (Types/types.txt) when there is
	// one, else the shape's own frames.
	void BuildMonsterWalkTextures();

	// Non-WalkSheet action playback (attacks are one-shots; walk/ready loop).
	NpcAnimAction m_npcAnimAction = NpcAnimAction::Stand;
	int m_npcAnimPhase = 0;
	float m_npcAnimTimer = 0.0f;
	// Seconds the walk cycle is ahead of (or behind) the clock, from walking
	// faster or slower than its usual pace.
	float m_walkCycleOffset = 0.0f;
	bool m_npcAnimLooping = true;
	bool m_npcAnimPlaying = false; // true while a one-shot clip is active
	// Damage/projectile fires when the clip reaches this phase (-1 = none).
	int m_npcAnimHitPhase = -1;
	bool m_npcAnimHitFired = false;

	bool m_followingSchedule = false;
	int m_lastSchedule = -1;
	// Usecode set_schedule_type on a non-npc.dat object (Erethian mage body).
	// Do not reuse m_followingSchedule — that would pick up unrelated objects.
	bool m_usecodeObjectSchedule = false;
	int m_usecodeObjectLastActivity = -1;
	float m_usecodeObjectProximityAt = 0.0f;
	// g_CurrentUpdate when NPCUpdate last ran. Gap ⇒ was outside interest (dormant).
	unsigned int m_lastNpcUpdateFrame = 0;
	// g_CurrentUpdate when U7Object::Update last ran — blocks double-sim if the
	// unit appears twice in the interest snapshot (stale chunk ghost).
	unsigned int m_lastInterestUpdateFrame = 0;
	// Set on wake from dormancy; consumed when schedule slot is applied (snap or path).
	bool m_scheduleWakeSnapPending = false;
	int m_currentFrameX = 0;
	int m_currentFrameY = 0;

	EggData m_eggData;
	// Moongate that carries an egg record (see GateEggUpdate).
	bool m_isGateEgg = false;

	std::vector<int> m_inventory; //  Each entry is the ID of an object in the object list

	float m_totalWeight = 0.0f; // 0.0f = cache invalid, needs recalc

	float GetWeight(); // Recursive cached weight calculation
	void InvalidateWeightCache(); // Invalidate this object + parent chain
	float GetRemainingCarryCapacity(); // How much more weight can this NPC carry (max - current)

	unsigned int m_scheduleTime = 0;
	unsigned int m_currentActivity = 0;
	bool m_movingToActivity = false;
	bool m_isMoving = false;
	bool m_isPaused = true;
	// Set when a save restored a path. RebuildWorldFromLoadedData must not wipe it.
	bool m_preserveLoadedMotion = false;

		// Per-NPC contiguous index used for deterministic batching of activity script updates.
		// Assigned at NPCInit time to guarantee a compact range [0..N).
		int m_npcBatchIndex = -1;

	std::string m_name;

	float m_attackRange = MELEE_RANGE_TILES;
	float m_attackCooldown = 3;
	float m_cooldownTimer = 3;

	int m_monsterType;

	int m_target = 0; // Who we are currently pissed at.

	// RTwP manual order (ultima7-rtwp contract). Automatic = no manual ownership.
	CombatOrderMode m_combatOrderMode = CombatOrderMode::Automatic;

	// Queued combat spell (chosen while paused; fires when fighting resumes).
	int m_combatSpellId = -1;
	int m_combatSpellTargetId = 0;
	// Ground-target spells (Fire Field) queue a tile instead of an object id.
	bool m_combatSpellHasTile = false;
	int m_combatSpellTileX = 0;
	int m_combatSpellTileZ = 0;
	float m_combatSpellTileY = 0.0f;

	// Player-issued combat reposition order; suppresses auto-targeting until destination reached.
	bool m_combatMoveOrder = false;

	// Combat chase repath throttle (avoids per-frame full A*).
	float m_combatRepathAt = 0.0f;       // GetTime() when next repath is allowed
	Vector3 m_combatPathGoal = { 0, 0, 0 }; // last chase standoff goal
	int m_combatPathTargetId = 0;        // target id when last path was built
	static constexpr float kCombatRepathCooldownSec = 0.35f;
	static constexpr float kCombatRepathGoalSlopTiles = 2.5f;

	// Exult Npc_poison_timer: lasts 60-180s, first tick ~5s, then every 10-20s for 0-2 HP.
	float m_poisonEndsAt = 0.0f;     // SpellClockNow() when poison wears off; 0 = inactive
	float m_poisonNextTickAt = 0.0f; // SpellClockNow() of next DoT tick
	void StartPoisonTimer();         // (re)start when kObjFlagPoisoned is set
	void StopPoisonTimer();
	void UpdatePoisonTimer();        // call from NPC/Monster update

	// A good creature hatched by a monster egg fights on team 2. Unlike a spell
	// summons it is not removed when it leaves the loaded terrain window.
	bool m_eggAlly = false;

	// Exult Npc_flag_timer for Obj_flags::charmed: 60–120 real seconds.
	// m_charmHomeTeam is the side to restore. -1 means the side was not switched.
	float m_charmEndsAt = 0.0f;
	int m_charmHomeTeam = -1;
	bool IsCharmImmune() const;
	void ApplyCharm(U7Object* caster);
	void StartCharmTimer();
	void StopCharmTimer();
	void EndCharm(bool announce);
	void UpdateCharmTimer();

	// MONSTERS.DAT byte 6 bit 3. No monster row means the creature is not safe.
	bool IsDeathSafe() const;

	// Exult get_effective_prop(might): +min(stat, 15) on str, dex, int, and combat.
	// 60–120 real seconds. A recast refreshes the timer and does not stack.
	// Bases are the stats before the bonus, so a load can write base+bonus once.
	float m_mightEndsAt = 0.0f;
	int m_mightStrBonus = 0;
	int m_mightDexBonus = 0;
	int m_mightIntBonus = 0;
	int m_mightCombatBonus = 0;
	int m_mightBaseStr = 0;
	int m_mightBaseDex = 0;
	int m_mightBaseInt = 0;
	int m_mightBaseCombat = 0;
	void ApplyMight();
	void EndMight(bool announce);
	void UpdateMightTimer();
	void RestoreMightStats();

	// Shape 895 fire field. endsAt > 0 is the spell's removal time (SpellClockNow()).
	// 0 means a permanent field: it still burns. nextPulse is the next burn check.
	// hurtAt is the last time this creature took fire-field damage.
	// turnsRemaining > 0 is the turn-based lifetime (rounds). The wall clock is idle.
	float m_fireFieldEndsAt = 0.0f;
	float m_fireFieldNextPulse = 0.0f;
	float m_fireFieldHurtAt = -1000.0f;
	int m_fireFieldTurnsRemaining = 0;
	// Spell cast plays frames 0-15 once, then loops 8-15. Map fields are already burning.
	bool m_fireFieldPlayStartup = false;
	float m_fireFieldAnimStart = 0.0f;
	// Flame Strike only. A burn from this field pulls team-1 creatures into the fight.
	bool m_flameStrikeField = false;
	int m_flameStrikeCasterId = 0;

	// Exult Npc_sleep_timer: spell sleep wears off in ~5-10s; KO mends until HP >= 1.
	// Turn-based combat counts this unit's turns instead of that wall clock.
	float m_sleepEndsAt = 0.0f;          // SpellClockNow() when natural wake is allowed; 0 = inactive
	float m_sleepNextMendCheckAt = 0.0f; // next mend roll while HP <= 0
	int m_sleepTurnsRemaining = 0;       // >0: skip this many turn-based turns, then stand up
	enum class TurnBasedSleepTick
	{
		NotAsleep,
		StillAsleep,
		Woke
	};
	void StartSleepTimer();
	void StopSleepTimer();
	void UpdateSleepTimer();             // call from NPC/Monster update
	// Once per turn-based turn. Spell sleep skips the action. The turn that
	// reaches 0 stands them up and still does not let them act.
	TurnBasedSleepTick TickTurnBasedSleep();
	void MendWounds(bool mendMana);      // Exult Actor::mend_wounds (+1 HP when eligible)

	// Por Xen. 10–15 real seconds, or that many turns at about 3 seconds each.
	// A party caster dances outsiders within 25 tiles. Anyone else dances the party.
	float m_danceEndsAt = 0.0f;
	float m_danceNextStepAt = 0.0f;
	float m_danceBarkAt = 0.0f;
	int m_danceTurnsRemaining = 0;
	int m_danceStep = 0;
	bool IsDancing() const { return (m_flags & kObjFlagInAction) != 0; }
	void StartDance();
	void StopDance();
	void UpdateDance();
	void ApplyDancePose();
	void CauseDancing();
	enum class TurnBasedDanceTick
	{
		NotDancing,
		StillDancing,
		Stopped
	};
	// Once per turn-based turn. The turn that reaches 0 stops the dance
	// and still does not let them act.
	TurnBasedDanceTick TickTurnBasedDance();

	// Exult attack mode (AttackMode). Npc.dat supplies party stances. Monsters
	// roll one from their MONSTERS.DAT category. Quas Wis sets Flee and stores
	// who they run from; that lasts until something else sets the mode.
	int m_attackMode = 0;
	int m_fearOppressorId = 0;
	// npc.dat attack-mode bit 4. Protect stance guards this party member.
	bool m_combatProtected = false;
	bool IsFleeing() const;
	void SetAttackMode(int mode);
	U7Object* FearOppressor() const;
	void StartFear(int oppressorId);
	void UpdateFearFlee();
	void UpdateFleeFrom(U7Object* from);
	void CauseFear();

	// Vas Por Ylem. While this is in the future the unit holds still.
	float m_tremorUntil = 0.0f;
	bool IsTrembling() const;
	// In Nox Grav / In Zu Grav. No lifetime: the field stays until it catches
	// someone or Dispel Field removes it.
	void ArmPoisonField();
	void ArmSleepField();
	void UpdateHazardField();

	// Exult Npc_invisibility_timer: spell/potion lasts 60-80s. A worn ring of
	// invisibility (shape 296 frame 0) keeps the flag and drops the timer.
	float m_invisibilityEndsAt = 0.0f;   // SpellClockNow() when the spell wears off; 0 = no timer
	bool IsInvisible() const { return (m_flags & kObjFlagInvisible) != 0; }
	bool CanSeeInvisible() const { return m_canSeeInvisible; }
	// Non-party actors are not drawn or picked. Avatar and party are ghosted.
	bool IsHiddenByInvisibility() const;
	bool WearsInvisibilityRing() const;
	void ApplyInvisibilityGhostTint(Color& color) const;
	void StartInvisibilityTimer();
	void StopInvisibilityTimer();
	void UpdateInvisibilityTimer();
	// Exult Combat_schedule::stop_attacking_invisible.
	void StopAttacksOnInvisible();

};

// The body shape a dead NPC or monster counts as (400 or 414 for people, 778 and
// others for creatures), as the original's usecode looks for remains. -1 if alive.
int GetRemainsShapeForDeadObject(const U7Object* obj);

// The Lua script for a schedule activity (0-31). It runs as "<name>_<npc id>".
std::string GetActivityScriptName(int activityId);

// Starts the music a loaded game should have. savedSong is what was playing when
// it was saved, empty if nothing was (or the save is too old to say).
void RestoreMusicAfterLoad(const std::string& savedSong, bool savedLoops);

// Forgets which music eggs are holding a song, for a game that starts afresh.
void ResetJukebox();

// Bodies don't shimmer: their blood and gore use the high palette colours that
// make gems glint, so palette animation is switched off on every frame drawn
// for a downed or dead creature (its lying frames 13 and 29, and the remains).
// Call once the shapes are loaded.
void DisableBodyPaletteAnimation();

#endif
