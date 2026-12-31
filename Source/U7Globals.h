///////////////////////////////////////////////////////////////////////////
//
// Name:     U7GLOBALS.H
// Author:   Anthony Salter
// Date:     12/31/23
// Purpose:  Game-specific globals.
///////////////////////////////////////////////////////////////////////////

#ifndef _U7Globals_H_
#define _U7Globals_H_

// Debug flag for NPC pathfinding statistics
#define DEBUG_NPC_PATHFINDING

#include <list>
#include <vector>
#include <string>
#include <unordered_map>
#include <array>
#include <queue>
#include <shared_mutex>
#include <cstdint>

#include "Geist/Primitives.h"
#include "Geist/RNG.h"
#include "ConversationState.h"
#include "CombatState.h"
#include "GumpManager.h"
#include "MainState.h"
#include "PathfindingSystem.h"
#include "Terrain.h"
#include "ShapeData.h"

// Melee combat engagement distance in world tiles (center-to-center)
constexpr float MELEE_RANGE_TILES = 2.0f;

// Exult WEAPONS.DAT "uses" field (range byte bits 1–2).
enum class WeaponUses : unsigned char
{
	Melee = 0,
	PoorThrown = 1,
	Thrown = 2,
	Ranged = 3
};

// Exult Weapon_data::Damage_type (also Monster_info immune/vulnerable bit indices).
enum class WeaponDamageType : unsigned char
{
	Normal = 0,
	Fire = 1,
	Magic = 2,
	Lightning = 3,
	Ethereal = 4,
	Sonic = 5
};

// Exult Weapon_data::Powers bit flags (WEAPONS.DAT / AMMO.DAT).
namespace WeaponPower
{
	constexpr unsigned char Sleep     = 0x01;
	constexpr unsigned char Charm     = 0x02;
	constexpr unsigned char Curse     = 0x04;
	constexpr unsigned char Poison    = 0x08;
	constexpr unsigned char Paralyze  = 0x10;
	constexpr unsigned char Magebane  = 0x20;
	constexpr unsigned char NoDamage  = 0x80;
}

// One WEAPONS.DAT entry (shape-keyed). Ranges are in world tiles.
struct WeaponData
{
	int shape = 0;
	int ammoFamily = -1;   // shape consumed from quiver, or -1/-2/-3 specials
	int projectile = -1;   // missile shape when fired
	unsigned char damage = 0;
	WeaponDamageType damageType = WeaponDamageType::Normal;
	WeaponUses uses = WeaponUses::Melee;
	unsigned char range = 0; // striking range if uses < Ranged; projectile range if Ranged
	unsigned char powers = 0; // WeaponPower bits
	bool autohit = false;
	bool lucky = false; // +3 attack value on the hit roll
	bool noBlocking = false; // flags0 bit 2. The missile flies through walls.
	bool explodes = false; // flags0 bit 1.
	// Exult Weapon_info missile_speed: tiles per animation tick (1–4).
	unsigned char missileSpeed = 3;
};

// One AMMO.DAT entry (shape-keyed). Extra damage added to the weapon's wpoints.
struct AmmoData
{
	int shape = 0;
	int familyShape = -1;
	int sprite = -1;
	unsigned char damage = 0;
	WeaponDamageType damageType = WeaponDamageType::Normal;
	unsigned char powers = 0; // WeaponPower bits
	bool lucky = false; // +3 attack value on the hit roll (Exult Ammo_info::m_lucky)
	bool explodes = false; // flags0 bit 6. Burst arrows (554) are the only BG row.
};

// One ARMOR.DAT entry (shape-keyed). Protection subtracts from hit damage.
struct ArmorData
{
	int shape = 0;
	unsigned char prot = 0;
	unsigned char immune = 0; // bitmask of WeaponDamageType bits
};

// One EQUIP.DAT element (up to 10 per monster equip record).
struct EquipElement
{
	unsigned short shape = 0;
	unsigned char probability = 0; // 0-100
	unsigned char quantity = 0;
};

// One EQUIP.DAT record (indexed 1-based from MONSTERS.DAT equip_offset).
struct EquipRecord
{
	EquipElement elements[10]{};
};

class U7Object;

void LoadWeaponData();

// Weapons in hand (Exult Actor::figure_weapon_pos). WIHH.DAT holds, per shape
// and frame (0-31), the hand point of a figure or the grip point of a weapon,
// in frame pixels from the hotspot. False when the frame has none.
void LoadWeaponInHandData();
bool GetWeaponInHandOffset(int shape, int frame, int& x, int& y);

// What a character texture shows, so a weapon can be put in its hand: the
// original frame, whether the art is mirrored, and where that frame's hotspot
// sits in the texture after any turn and scaling (character sheets are the
// original frames turned upright and scaled; see Tools/make_test_walksheets.py).
struct SpriteFrameInfo
{
	int frame = -1;           // 0-31 in the figure's shape
	bool mirrored = false;    // flipped left-right
	float hotX = 0.0f;        // hotspot in texture pixels
	float hotY = 0.0f;
	float turnDegrees = 0.0f; // art turned this far, anticlockwise on screen
	float scale = 1.0f;       // texture pixels per original pixel
};
void RegisterSpriteFrameInfo(const Texture* texture, const SpriteFrameInfo& info);
const SpriteFrameInfo* FindSpriteFrameInfo(const Texture* texture);
void LoadAmmoData();
void LoadArmorData();
void LoadEquipData();
const WeaponData* GetWeaponData(int shape);
const AmmoData* GetAmmoData(int shape);
const ArmorData* GetArmorData(int shape);
const EquipRecord* GetEquipRecord(int equipOffset1Based);
// Roll EQUIP.DAT loot into a monster's inventory (Exult Monster_actor::equip).
void ApplyMonsterEquipment(U7Object* monster);
// Combat engage distance for an equipped weapon shape (DAT ranged range, else melee).
float GetWeaponAttackRangeTiles(int shape);
bool IsRangedWeaponShape(int shape);

#include "U7Object.h"
#include "raylib.h"
#include "raymath.h"
#include "U7Player.h"
#include "U7GumpPaperdoll.h"

//class ConversationState;
class MainState;

struct coords
{
	int x, y;
};

enum GameStates
{
	STATE_LOADINGSTATE = 0,
	STATE_TITLESTATE,
	STATE_MAINSTATE,
	STATE_OPTIONSSTATE,
	STATE_SHAPEEDITORSTATE,
	STATE_CREDITS,
	STATE_CONVERSATIONSTATE,
	STATE_COMBATSTATE,
	STATE_SCRIPTRENAMESTATE,
	STATE_LOADSAVESTATE,
	STATE_ASKEXITSTATE,
	STATE_ASKSAVESTATE,
	STATE_PATREONVILLAGESTATE,
	STATE_PATREONPARADESTATE,
	STATE_OBJECTFINDERSTATE,
	STATE_OBJECTEDITORSTATE,
	STATE_INITIALSETUPSTATE,
	STATE_LASTSTATE
};

extern std::string g_gameStateStrings[];

extern std::string g_objectDrawTypeStrings[];

extern bool g_LuaDebug;
extern bool g_showScriptedObjects;
extern bool g_showEggs;

// enum class ObjectTypes
// {
// 	OBJECT_STATIC = 0,   // Static objects cannot be changed.  They cannot be moved, created or destroyed.
// 	OBJECT_CREATURE,
// 	OBJECT_WEAPON,
// 	OBJECT_ARMOR,
// 	OBJECT_CONTAINER,
// 	OBJECT_QUESTobject_,
// 	OBJECT_KEY,
// 	OBJECTobject_
// };

enum class EngineModes
{
	ENGINE_MODE_BLACK_GATE = 0,
	ENGINE_MODE_SERPENT_ISLE,
	ENGINE_MODE_LAST_MODE
};

extern std::string g_engineModeStrings[];

extern std::string g_objectTypeStrings[];

extern float g_lastTime;
extern unsigned int g_hour;
extern unsigned int g_minute;
// Original hourly HP/mana/food recovery for NPCs (called from AdvanceGameHour).
void UpdateNpcStatusHourly();
extern unsigned int g_scheduleTime;
extern float g_secsPerMinute;

// Britannian calendar (336-day year, 12×28 days). Day 1 = double new moon.
extern unsigned int g_dayOfMonth; // 1..28
extern unsigned int g_month;      // 1..12
// Internal lore year (U7 start era). HUD shows DD/MM only; persisted in gameTime.
extern unsigned int g_britannianYear;
// Official absolute elapsed-day counter for celestial drift (sidereal). Never resets on
// month/year wrap; ++ once per AdvanceBritannianCalendarDay.
extern uint64_t g_britannianDayIndex;
void AdvanceBritannianCalendarDay();
void UpdateHungerRemarks(); // each party member says once that they have become hungry
void AdvanceGameHour(); // ++hour; wraps at 24 and advances calendar day
// Usecode AdvanceTime: move the clock on at once (sleeping). As in the original,
// the hours skipped bring no hourly healing or hunger; the rest script does both.
void SkipGameMinutes(int minutes);
// Set g_britannianDayIndex from (month-1)*28+(day-1). New game / legacy save load.
void SyncBritannianDayIndexFromCalendar();

extern int g_lastScheduleTimeCheck;          // Last schedule time we checked

extern Color g_dayNightColor;
extern bool g_isDay;

// Shared dusk/dawn lighting windows (game hours, fractional). Sun path uses the same span.
// Lighting ramps (unchanged by sun phase). Sun geometric set/rise use rate in WeatherSystem.
constexpr float kDuskStartHour = 20.00f;   // fade starts; sun at golden el
constexpr float kDuskEndHour = 21.75f;     // night floor (light tail after set)
constexpr float kDawnStartHour = 5.25f;    // light starts (disc may climb below 0)
constexpr float kDawnEndHour = 7.00f;      // full day; sun at golden el
constexpr float kDayNightIsDayThreshold = 0.5f;
// Sun path tempo lock (same as prior 15°/1.25h). Phase: golden@start → el=0 at start+golden/rate.
constexpr float kSunTwilightElRateDegPerHour = 12.0f;

float GetSmoothClockHours();
float GetDayNightAmount();
Color GetDayNightColorFromAmount(float amount);

// Temporary avatar light from cause_light (In Lor / potions); game minutes remaining.
// Exult: add_special_light(units) adds units/20 game minutes (In Lor 500 → 25 min).
extern float g_spellLightRemaining;

// Seance (Kal Wis Corp). Absolute game minute when flags 434–443 clear.
// -1 means no seance is running. Cast before 06:00 ends at 07:00; otherwise
// at the next midnight. A new cast replaces the deadline.
extern int64_t g_seanceExpireAtMinute;

// The original's twelve script timers (set_timer / get_timer): the game hour,
// counted from the start of the game, at which each was last set.
constexpr int kUsecodeTimerCount = 12;
extern int64_t g_usecodeTimers[kUsecodeTimerCount];
void ResetUsecodeTimers();
int64_t GameAbsoluteMinute();
void ArmSeanceDeadline();
void EndSeance();
void UpdateSeanceDeadline();

// Wizard Eye freecam: wall-clock deadline from GetTime(); 0 = inactive.
extern float g_wizardEyeUntil;
extern bool g_wizardEyeWasLockedToAvatar;
void StartWizardEye(int ticks);
void UpdateWizardEye();

// Usecode earthquake: wall-clock deadline from GetTime(); 0 = inactive.
// Count 18 lasts 4 seconds, the wait before the Forge party line.
extern float g_earthquakeUntil;
void StartEarthquake(int count);

// Spell durations. Frozen while real-time-with-pause orders are open, then
// continued from the time that was left. Turn-based planning does not freeze
// this clock. The pause offset is not saved; remaining time is.
bool RealTimeCombatOrdersPaused();
float SpellClockNow();

// Holds the spell clock still while a save loads and the world rebuilds, so the
// load's own run time does not count against sleep, dance and spell timers.
void HoldSpellClock(bool hold);
struct SpellClockHold
{
	SpellClockHold() { HoldSpellClock(true); }
	~SpellClockHold() { HoldSpellClock(false); }
	SpellClockHold(const SpellClockHold&) = delete;
	SpellClockHold& operator=(const SpellClockHold&) = delete;
};

// Sixth and Seventh Circle timers that must not go through delayed usecode
// (that path treats a tick as 0.05s). A usecode tick is 0.20s.
void UpdateSixthCircleEffects();
void ScheduleClone(int targetId);
void PlaceFireRing(int tileX, int tileZ, float lift);
void CastFlameStrike(U7Object* caster);
void StartMagicStorm(U7Object* caster);
void CastTremor(U7Object* caster);
// Drop gold, blast, charm, might, and mist schedules. A load must not
// fire them at objects that no longer exist. Might on creatures is saved.
void ClearSeventhCirclePending();
void ScheduleCreateGold(int leadId);
bool SpellSurfaceOpen(int tileX, int tileZ, float lift);
int PlaceEnergyField(int tileX, int tileZ, float lift);
void ScheduleDelayedBlast(int casterId, int markerId);
void DetonateDelayedBlast(U7Object* attacker, U7Object* at);
void StartEnergyMist(U7Object* caster, U7Object* target);
void StartDeathVortex(U7Object* caster, U7Object* target);
// Turn-based: one strike per combatant turn. Entering freezes a cloud already
// in the air; leaving hands the remaining strikes back to the wall clock.
void AdvanceEnergyMistTurns();
void FreezeEnergyMistsForTurns();
void ReleaseEnergyMistsToRealTime();
void CastMassCharm(U7Object* caster);
void CastMassMight(U7Object* caster);
void CastRestoration(U7Object* caster);
// Eighth Circle. Mass Death, Armageddon, and Resurrect. Outside turn-based
// combat, Time Stop is 25s at length 100 (Exult length * 250 ms). In
// turn-based combat each hostile already in the fight skips 3-5 turns.
// A load drops both.
void CastMassDeath(U7Object* caster);
void CastArmageddon(U7Object* caster);
bool CastResurrect(U7Object* target);
void StartTimeStop(int length);
bool TimeIsStopped();
// True when this hostile still owes a skipped turn. Spends one.
bool SpendEnemyTimeStopTurn(U7Object* unit);
bool EnemyTimeStopActive();
// Drops entries for creatures who are no longer hostiles. True only when
// that drop ends the freeze.
bool ExpireDeadEnemyTimeStops();
// Death Bolt impact. NPCs only. The bolt's own hit already landed.
void ApplyDeathBoltIntellect(U7Object* attacker, U7Object* target);

inline Vector2 g_DirVectors[8] = {
	{ 0, -1 }, { 1, -1 }, { 1, 0 }, { 1, 1 },
	{ 0, 1 }, { -1, 1 }, { -1, 0 }, { -1, -1 }
};

// Activity names (from NpcListWindow.cpp)
constexpr char* g_activityNames[] = {
	"Combat", "Horizontal Pace", "Vertical Pace", "Talk", "Dance", "Eat", "Farm",
	"Tend Shop", "Miner", "Hound", "Stand", "Loiter", "Wander", "Blacksmith",
	"Sleep", "Wait", "Major Sit", "Graze", "Bake", "Sew", "Shy", "Lab",
	"Thief", "Waiter", "Special", "Kid Games", "Eat at Inn", "Duel", "Preach",
	"Patrol", "Desk Work", "Follow Avatar"
};

// Audio path helpers (paths relative to Redist working directory)
std::string BuildU7SfxPath(int soundId);    // Audio/SFX/<bank>/U7BG_SFX_<bank>_NNN.wav
std::string BuildU7VoicePath(int voiceFileIndex);  // Audio/Voice/U7BG_voice_NNN.wav
// Non-empty clip in STATIC/U7SPEECH.SPC, or -1 when that speech has no audio.
int SpeechClipIndex(int speechNumber);
std::string BuildU7MusicPath(int trackId);  // Audio/Music/NNbg.ogg

struct ObjectData
{
	//  From wgtvol.dat
	float m_weight;
	float m_volume;

	//  From tfa.dat
	bool m_hasSoundEffect;
	bool m_rotatable;
	bool m_isAnimated;
	// Animation type from the table after the 1024 TFA entries (0-15; 0 = plain
	// loop). Exult's Animation_info::create_from_tfa turns these into rules.
	// Only type 11 is used so far: frame 0 rests, frames 1..n-1 loop.
	int m_tfaAnimType = 0;
	bool m_isNotWalkable;
	bool m_isWater;
	float m_height;
	float m_width;
	float m_depth;
	bool m_isTrap; // TFA contact-effect (Exult has_contact_effect); e.g. caltrops 756
	bool m_isDoor;
	bool m_isVehiclePart;
	bool m_isNotSelectable;
	bool m_isLightSource;
	bool m_isTranslucent;
	char m_shapeType;

	//  From ready.dat: bit 0 marks a monster's spell or innate attack (dragon
	//  breath, a mage's bolts). These live in the inventory as items but are
	//  deleted at death instead of going to the body (Exult Actor::die).
	bool m_isSpell = false;

	//  From text.flx
	std::string m_name;

	//std::unique_ptr<Mesh> m_mesh = nullptr;
};

// Exult Shape_info::Shape_class from TFA.DAT byte1 low nibble.
// container=6; hatchable=7 (eggs, traps, moongates); virtue_stone=11.
constexpr char kTfaShapeClassContainer = 6;
constexpr char kTfaShapeClassHatchable = 7;

inline bool IsTfaContainerShape(const ObjectData* data)
{
	return data && data->m_shapeType == kTfaShapeClassContainer;
}

// Misc names from TEXT.FLX (entries 1024+) for frame-specific item names
extern std::vector<std::string> g_miscNames;

// Get the name for a specific shape, frame, and quantity
std::string GetShapeFrameName(int shape, int frame, int quantity = 1);

// Get the display name for an object (handles quantity calculation)
std::string GetObjectDisplayName(U7Object* object);

// Search boxes: split text into lowercase words, then score how well one typed word matches them (0-100)
std::vector<std::string> GetSearchWords(const std::string& text);
float GetSearchWordScore(const std::string& typed, const std::vector<std::string>& words);

// Find NPC script by NPC ID (returns script name or empty string)
// Only matches scripts starting with "npc_" and ending with "_XXXX" where XXXX is the NPC ID
std::string FindNPCScriptByID(int npcID);

// Get the script name for any object (handles both NPCs and regular objects)
// Returns empty string if object has no script or uses "default"
std::string GetObjectScriptName(U7Object* object);


//  Here's how schedules work:
//  Each NPC has a schedule that is a list of time indices.  Time indices can only be from 0 - 8 and represent three hour blocks of the day.
//  At that time, the NPC's activity flag will change to the activity specified in the schedule, and the NPC will move to the destination specified in the schedule.
//  The activity flag is a number that corresponds to a specific activity, such as "sleeping", "eating", "working", etc.
//  For a lot of flags, the activity simply changes the NPC's behavior in their Lua script, but some activities also trigger movement to a specific location.
//  For instance, "pace horizontal" and "pace vertical" will cause the NPC to move back and forth while the activity is active.
struct NPCSchedule
{
	unsigned int m_destX;
	unsigned int m_destY;
	unsigned int m_time;
	unsigned int m_activity;
};

/// Active schedule slot for a timeslot (0–7). Exact match if present; otherwise the
/// most recent entry at or before `scheduleTime`, wrapping past midnight. Many NPCs
/// (e.g. Paul/Meryl/Dustin) only list a few of the eight slots.
const NPCSchedule* FindActiveScheduleEntry(
	const std::vector<NPCSchedule>& schedules, int scheduleTime);

//////////////////////////////////////////////////////////////////////////////
//  SPELL SYSTEM
//////////////////////////////////////////////////////////////////////////////

/// @brief Reagent definition structure
struct ReagentData
{
	std::string name;                 // "Black Pearl", "Blood Moss", etc.
	int frame;                        // Frame number in shape 842
};

/// @brief Spell data structure matching spells.json format
struct SpellData
{
	int id;                           // Unique spell ID (0-63)
	std::string name;                 // "Awaken All", "Create Food", etc.
	int x;                            // X coordinate in gumps.png for spell icon
	int y;                            // Y coordinate in gumps.png for spell icon
	std::string words;                // "Vas An Zu", "In Mani Ylem", etc.
	int scriptId;                     // Script shape ID (320-391)
	std::vector<std::string> reagents; // Reagent names: "Ginseng", "Garlic", etc.
	std::string desc;                 // Spell description
	int circle;                       // Circle number (0=Linear, 1-8=First-Eighth)
	// false = no click_on_item (Swarm, Protect All, Light, …). Combat pause
	// queues these without a targeting prompt.
	bool targeted = true;
	// true = the click may be empty ground. click_on_tile returns that tile.
	// A creature click still uses the creature's tile. Object spells stay false.
	bool groundTarget = false;
};

/// @brief Circle data structure (Linear + 8 circles, each with 8 spells)
struct SpellCircle
{
	int circle;                       // Circle number (0=Linear, 1-8=First-Eighth)
	std::string name;                 // "First Circle", "Second Circle", etc.
	std::vector<SpellData> spells;    // 8 spells in this circle
};

// Spell data loaded from spells.json
extern std::vector<ReagentData> g_reagentData;        // 8 reagents
extern std::vector<SpellCircle> g_spellCircles;       // Linear (0) + 8 circles; index == circle number
extern std::unordered_map<int, SpellData*> g_spellMap; // Quick lookup by spell ID

// Load spell data from Redist/Data/spells.json
void LoadSpellData();

// Get spell data by ID (0-63)
SpellData* GetSpellData(int spellId);

//////////////////////////////////////////////////////////////////////////////
// Helper functions to determine equipment slots from item shape ID
void LoadEquipmentSlotsConfig();
std::vector<EquipmentSlot> GetEquipmentSlotsForShape(int shapeId);
std::vector<EquipmentSlot> GetEquipmentSlotsFilled(int shapeId); // Returns all slots this item occupies when equipped
// Brings an older save's hands in line with equip_slots.json: a weapon in the left
// hand or a shield in the right moves to the other hand when that hand is free, a
// two-handed item held in one hand takes the free hand, and a one-handed item held
// in both hands lets go of the left.
void EnforceHandSlotRules(struct NPCData* npc);
EquipmentSlot GetEquipmentSlotForShape(int shapeId); // Deprecated: returns first valid slot only

extern std::string g_version;

extern Vector3 g_Gravity;

extern Texture* g_Cursor;
extern Texture* g_defaultCursor; // Images/pointer.png
extern Texture* g_combatCursor;  // Images/combatpointer.png
extern Texture* g_objectSelectCursor;
extern Texture* g_EmptyTexture; // Empty 4x4 texture for hidden/empty slots

extern std::shared_ptr<Font> g_Font;
extern std::shared_ptr<Font> g_SmallFont;
extern std::shared_ptr<Font> g_ConversationFont;
extern std::shared_ptr<Font> g_ConversationSmallFont;
extern std::shared_ptr<Font> g_guiFont;

extern float g_fontSize;
extern float g_guiFontSize;

extern std::unique_ptr<RNG> g_VitalRNG;
extern std::unique_ptr<RNG> g_NonVitalRNG;

extern std::unique_ptr<Terrain> g_Terrain;

extern std::unordered_map<int, std::unique_ptr<U7Object> > g_objectList;

extern unsigned int g_CurrentUnitID;  // Next available object ID for dynamic objects
extern unsigned int g_CurrentUpdate;

extern bool g_CameraMoved;

extern std::unordered_map<int, int[16][16] > g_ChunkTypeList;  // The 16x16 tiles for each chunk type
extern int g_chunkTypeMap[192][192]; // The type of each chunk in the map
extern std::vector<U7Object*> g_chunkObjectMap[192][192]; // The objects in each chunk

extern std::array<std::array<ShapeData, 32>, 1024> g_shapeTable;
extern std::array<ObjectData, 1024> g_objectDataTable;
extern std::unordered_map<int, std::unique_ptr<NPCData> > g_NPCData;
extern std::vector<MonsterData> g_monsterData;   // Base stats for all 65 monster types (STATIC/MONSTERS.DAT, documented format)

// True if shape has a MONSTERS.DAT record (walkers spawned by usecode: mage, golem, dragon).
bool IsMonsterShape(int shape);
// True when the terrain at the tile is water (the terrain shape's TFA water bit).
bool IsWaterTile(int x, int z);

// Per-shape "can pick up / drag into inventory" (not the same as UnitType).
// Doors and other fixtures are often 0 here but still UNIT_TYPE_OBJECT if usable.
extern std::array<int, 1024> g_isObjectMoveable;

extern std::unique_ptr<PathfindingSystem> g_pathfindingSystem;

// Weather/effect sprite data structure
struct SpriteFrame {
	Image image;
	Texture2D texture;
	int width;
	int height;
	int xOffset;
	int yOffset;
	// >=0: resolve tint from g_runtimePalette each draw (sparkle frames 21-27).
	int livePaletteIndex = -1;
	// Per-pixel VGA indices for shapes that must track the live palette (BG cloud
	// shadows: global shape id 1026 = FIRST_SPRITE 1024 + SPRITES.VGA entry 2).
	// -1 = transparent; size == width*height when used.
	std::vector<int16_t> paletteIndices;
};

extern std::array<std::vector<SpriteFrame>, 32> g_spriteTable;  // 32 sprite shapes, each with multiple frames

// The original's mouse pointers (POINTERS.SHP). xOffset, yOffset is the hot spot,
// from the top left. Empty when the file is missing.
extern std::vector<SpriteFrame> g_pointerFrames;
constexpr int kPointerGreenSelect = 2;   // four arrowheads pointing at a spot
constexpr int kPointerGreenArrows = 8;   // 8 short, 8 medium, 8 long; clockwise from up

class U7SpriteEffectSystem;
extern std::unique_ptr<U7SpriteEffectSystem> g_SpriteEffectSystem;

extern std::vector<U7Object*> g_sortedVisibleObjects;

extern unsigned int g_minimapSize;

extern std::unique_ptr<U7Player> g_Player;

extern std::vector< std::vector<unsigned short> > g_World;

extern std::vector< std::vector<Texture> > g_walkFrames;

extern std::unique_ptr<Model> g_CuboidModel;

void DrawOutlinedText(std::shared_ptr<Font> font, const std::string& text, Vector2 position, float fontSize, int spacing, Color color);

void DrawParagraph(std::shared_ptr<Font> font, const std::string& text, Vector2 position, float maxwidth, float fontSize, int spacing, Color color, bool outlined = false);

void DebugPrint(std::string text);

void NPCDebugPrint(std::string text);  // Writes to npcdebug.log instead of debuglog.txt

float GetDistance(float startX, float startZ, float endX, float endZ);

bool IsDistanceLessThan(float startX, float startZ, float endX, float endZ, float range);

// Object ID the camera follows (-1 = free camera). Replaces the old avatar-only lock flag.
extern int g_cameraLockObjectId;

bool IsCameraLocked();
bool IsCameraLockedToAvatar();

void LockCameraToObject(int objectId);
void LockCameraToAvatar();
void UnlockCamera();
void LockCamera();  // Alias for LockCameraToAvatar()

void CameraUpdate(bool forcemove = false);

void CameraSetDestination(Vector3 destination);

// Unlock the camera and center it on a world position (debug jumps).
void JumpCameraTo(Vector3 position);

// Scripted camera move: pan, zoom and rotate together, easing in and out.
// Runs on real time, so it takes the same number of seconds at any frame rate.
// 0 seconds jumps straight there.
void StartCameraFlight(Vector3 target, float distance, float rotation, float seconds);
// The same, but swinging around by turn radians on the way, however far that is
// (2 PI is once all the way round), at an even speed between a soft start and stop.
void StartCameraOrbit(Vector3 target, float distance, float turn, float seconds);
// Like StartCameraFlight, but keeps following an object until the next flight or StopCameraFlight.
void StartCameraFollow(int objectId, float distance, float rotation, float seconds);
void StopCameraFlight();
// One smooth flight through several views (target, zoom, rotation in radians):
// it eases out of the current view and into the last one only, at an even
// speed over the ground in between.
struct CameraPathKey { Vector3 target; float distance; float rotation; };
void StartCameraPath(const std::vector<CameraPathKey>& keys, float seconds);
bool IsCameraFlying();

// Move the Avatar and party onto a world tile (lowest walkable surface).
void TeleportPartyTo(int tileX, int tileZ);
// Move the Avatar to an exact position. Companions stand on the same floor, offset.
void TeleportPartyToPosition(float worldX, float worldY, float worldZ);

void CameraInput();
// The camera sliders in Options: percent of the usual turning and moving speed.
constexpr int kCameraSpeedMin = 25;
constexpr int kCameraSpeedMax = 200;
float GetCameraTurnPercent();
float GetCameraMovePercent();

void IsCellVisible(float x, float y);

void IsPointVisible(float x, float y);

U7Object* GetObjectFromID(int unitID);

U7Object* GetObjectUnderMouse();

/// @brief Find the root NPC owner of a container (follows parent chain to find NPC)
/// @param container The container object to start from
/// @return The root NPC object, or nullptr if no NPC found in parent chain
U7Object* GetRootNPCFromContainer(U7Object* container);

/// @brief Find the object that holds this one out in the world (itself if it is not in a container)
/// @return The outermost container, or nullptr if the object is gone, off the map, or the container chain is broken
U7Object* GetOutermostContainer(U7Object* object);

/// @brief Calculate max carry weight from strength stat
/// @param strength The strength value
/// @return Maximum weight that can be carried (2 * strength)
float GetMaxWeightFromStrength(int strength);

U7Object* U7ObjectClassFactory(int type);

void PopulateLocationMap();

/// @brief Update an object's chunk when it has moved
/// @param object The object that moved
/// @param fromPos The object's prevous position
void UpdateObjectChunk(U7Object* object, Vector3 fromPos);

/// @brief Assign an object into a chunk (world partition for visibility).
/// @param object The object to assign
void AssignObjectChunk(U7Object* object);
void UnassignObjectChunk(U7Object* object);

// Homing/straight-line spell missiles (e.g. fire bolt 856 for Vas Flam).
// When weaponShape >= 0, hit damage is figured from WEAPONS/AMMO/ARMOR at impact
// (Exult-style); otherwise `damage` is applied as a flat spell hit.
struct FlyingProjectile
{
	int objectId = -1;
	int targetId = -1;
	int attackerId = -1;
	Vector3 targetPos = {0, 0, 0};
	int damage = 0;
	int damageType = 1;
	int weaponShape = -1;
	int ammoShape = -1;
	float speed = 16.0f;
	float animAccum = 0.0f;
	// Non-empty shape frames to cycle (skips null 1x1 placeholders).
	// Unused when directionalFrames is set (Douse/Poison/Death Bolt use 8–23).
	std::vector<int> animFrameList;
	int animIndex = 0;
	// SHAPES.VGA frames 8–23: N, NNE, … clockwise to NNW (world flight heading).
	bool directionalFrames = false;
	// Combat-queued spell: keep fighting while in flight; pause caster orders on hit.
	bool pauseCasterOrdersOnHit = false;
	// Missile egg: straight flight, first person on the path takes the hit.
	bool trapSeek = false;
	// Copied from the weapon row. Walls do not stop this missile.
	bool noBlocking = false;
};

extern std::vector<FlyingProjectile> g_flyingProjectiles;

bool SpawnFlyingProjectile(int shape, int fromId, int toId, float speed, int damage, int damageType,
	int weaponShape = -1, int ammoShape = -1);
// Missile-egg dart/fireball. Flies from `from` toward `dest` and hits whoever it reaches.
bool SpawnTrapProjectile(int shape, int attackerId, Vector3 from, Vector3 dest, float speed,
	int weaponShape, int ammoShape, bool noBlocking);
// Mark the newest in-flight missile from attackerId to pause their combat orders on impact.
bool MarkNewestFlyingProjectilePauseCasterOnHit(int attackerId);
void UpdateFlyingProjectiles();
// True while any flying projectile still lists this attacker (TB resolve waits on it).
bool HasFlyingProjectileFrom(int attackerId);

/// Fireball (9), Fire Blast / fire bolt (856), dragon breath (857) — torch-like discs in flight.
bool IsFireProjectileLightShape(int shape);
/// TFA light-source flag, or a fire projectile currently in flight.
bool ObjectEmitsDynamicLight(const U7Object* obj);

// A bursting firework's light on the ground below it (MainState.cpp).
struct FireworkLight
{
	float x = 0.0f;
	float z = 0.0f;
	Color color{ 255, 255, 255, 255 };
	float strength = 0.0f;   // 1 at the burst, fading to 0
};
int GetFireworkLights(FireworkLight* out, int maxLights);
// For a state other than MainState that sets off fireworks: advance the shells,
// draw them (call after the world frame; opens its own 3D pass), remove them all.
void UpdateFireworks(float dt);
void DrawFireworksOverWorld();
void ClearFireworks();
// The burst sound (Audio/SFX/firework_splash.ogg), for every firework that goes
// off: the engine's shells and the Fireworks spell's sprite. Slightly varied pitch.
void PlayFireworkBurstSound(Vector3 worldPos);

/// Inclusive chunk range currently covered by the camera frustum (ground + tall-object pad).
/// Used by object visibility; falls back to a distance-based radius if unprojection fails.
void GetCameraVisibleChunkRange(int& outMinCX, int& outMaxCX, int& outMinCZ, int& outMaxCZ);
// Farthest the view reaches from the look-at point along x or z, in tiles,
// counting tall things (up to 16 lifts) at the screen edges.
float GetCameraViewReachTiles();
// Height of the overhead view in world tiles (the camera's fovy) at the present zoom.
float OverheadViewHeight();

/// Ground XZ is inside the camera view, grown by a quarter of that view's width.
/// Exult street maintenance uses the same enlarge on the screen tile rect.
bool IsWorldPointOnEnlargedScreen(float worldX, float worldZ);

/// Rebuild g_sortedVisibleObjects from chunks overlapping the camera frustum.
void UpdateSortedVisibleObjects();

//////////////////////////////////////////////////////////////////////////////
//  INTEREST SPHERES (Option A — multiplayer-ready update regions)
//
//  Only objects whose home chunk lies inside at least one interest region are
//  sim-ticked each frame. The bubble follows the Avatar (and party). Freecam
//  also centers on the camera look-at when unlocked. Multiplayer later: one
//  center per remote player (AddInterestCenter). Camera frustum chunks are
//  always unioned in so zoomed-out views still tick what's on screen.
//////////////////////////////////////////////////////////////////////////////

/// Radius in world tiles around each interest center (default ~16 chunks / town + outskirts).
extern float g_interestRadiusTiles;

/// Hostile chase leash once already engaged (on-screen-ish). Keep pathfinding inside this.
constexpr float kHostileAggroRangeTiles = 32.0f;
constexpr float kHostileAggroRangeSqr = kHostileAggroRangeTiles * kHostileAggroRangeTiles;

/// Auto-enroll / combat-start range. Shorter than the chase leash so adjacent but
/// disconnected dungeon halls (e.g. Lasher's cave vs Destard) do not join.
constexpr float kHostileCombatEnrollRangeTiles = 16.0f;
constexpr float kHostileCombatEnrollRangeSqr =
	kHostileCombatEnrollRangeTiles * kHostileCombatEnrollRangeTiles;

/// Clear and rebuild centers from avatar + party (camera only when freecam).
void ClearInterestCenters();
void AddInterestCenter(Vector3 worldPos);
void RebuildInterestCentersFromLocalPlayers();

/// Stamp interest chunks from centers + camera frustum. Call once per frame before updates.
void RebuildInterestChunkSet();

/// True if chunk (0..191) is in this frame's interest set.
bool IsChunkInInterest(int chunkX, int chunkZ);

/// Height/dungeon visibility for a single object (used by interest update pass).
// heightCutoff hides anything above it everywhere (Sandbox view floor, dungeon
// ceiling). buildingGroup/buildingCutoff hide anything above buildingCutoff that
// stands over a tile of that building (GetViewGroupAt) only: the building the
// Avatar is in pops its upper storeys, every other building stays whole.
void ApplyObjectDrawVisibility(U7Object* object, float heightCutoff, int buildingGroup = -1,
	float buildingCutoff = 16.0f);

// Where the roof (or next floor) starts over a tile, for someone standing at
// this position: hide everything above the returned height. 16 = nothing overhead.
float FindRoofCutoffAt(Vector3 position, const U7Object* ignore = nullptr);

// Buildings shown with their roof off wherever the Avatar is (scripts, release
// tour). Everything above cutoff over that building (GetViewGroupAt) is hidden.
struct OpenBuilding
{
	int group = -1;
	float cutoff = 16.0f;
};
extern std::vector<OpenBuilding> g_openBuildings;
// Every building shows its ground floor, as if each roof were open (the
// release tour's swoop over the world).
extern bool g_allRoofsOpen;

// Take the roof off the building over this tile. floorY is the floor to look
// at (0 = ground floor). False if no building stands there.
bool OpenBuildingRoof(int tileX, int tileZ, float floorY = 0.0f);
// Put it back. False if that building wasn't open.
bool CloseBuildingRoof(int tileX, int tileZ);

/// Stats from the last RebuildInterestChunkSet / interest update pass (telemetry).
extern int g_interestCenterCount;
extern int g_interestChunkCount;
extern int g_interestObjectsUpdated;

/// Packed chunk coords in this frame's interest set (cx | (cz << 16)). Prefer this
/// over scanning all 192×192 stamps when iterating interest objects.
extern std::vector<int> g_interestChunkList;

/// Draw terrain + g_sortedVisibleObjects with the standard MainState path
/// (flat polygon-offset, deferred meshes + alpha discard). Call inside BeginMode3D.
void DrawGameWorld(bool drawObjects = true);

/// Clear + 3D world frame matching MainState (always via g_renderTarget,
/// then mesh-ID outline composite / blit). No HUD/GUI.
/// skyDome: draw the full night-sky hemisphere behind a first-person view, as
/// MainState does, instead of the menus' camera-facing panel.
void DrawGameWorldFrame(bool drawObjects = true, bool skyDome = false);

Vector3 GetRadialVector(float partitions, float thispartition);

U7Object* AddObject(int shapenum, int framenum, int id, float x, float y, float z);

void AddObjectToContainer(int objectID, int containerID);

unsigned int GetNextID();

// Party gold is the gold coins (shape 644) the party carries, bags included,
// as in the original game. Defined in U7LuaFuncs.cpp.
int GetPartyGold();
bool RemovePartyGold(int amount);   // all-or-nothing
int AddPartyGold(int amount);       // returns how many coins fit

void HideObject(int shapenum, int framenum, float x, float y, float z);

//void MorphObject(int shapenum, int framenum, float x, float y, float z, const std::string& modelName);
//void MorphObject(int shapenum, int framenum, float x, float y, float z, float nux, float nuy, float nuz, const std::string& modelName);
void MorphObject(int shapenum, int framenum, float x, float y, float z, float nux, float nuy, float nuz, const std::string& modelName, const std::string& imageName, ShapeDrawType drawType);
void MorphRoof(int roofId, int shapeNum, int frameNum, float x, float y, float z, float nux, float nuy, float nuz);
// Legacy CSV hook; animation is native SetFrame for TFA isAnimated shapes (no sprite strips).
void MorphAnimFlat(int shapeNum, int frameNum, int numFrames);
void BakeImageRoof(int objId, int xOfs, float y, int tileSizeX, int tileSizeY, int borderSize, int tileCountX, int tileCountY);
// Legacy shapesprite bake (unused; multi-frame anim uses native shape frames).
void BakeImageShapeFrames(int shapeNum, int startFrame, int maxFrames, int tileSizeX, int tileSizeY);

void OpenURL(const std::string& url);

// CPU Image cache for GUI textures (gump solid-pixel hit tests). Loads once from
// GPU texture on first use; never call LoadImageFromTexture per frame.
const Image* GetCachedGuiImage(const std::string& resourcePath);

extern Vector3 g_terrainUnderMousePointer;

extern std::unique_ptr<GumpManager> g_gumpManager;

extern U7Object* g_objectUnderMousePointer;
// Clicking the top-right minimap moves the camera (or teleports the party in
// Sandbox). Screens that don't draw the minimap turn this off.
extern bool g_minimapClicksEnabled;
extern bool g_mouseOverUI;  // True when mouse is over any UI element (blocks world interaction)

extern U7Object* g_doubleClickedObject;


//////////////////////////////////////////////////////////////////////////////
//  UTIL - CSV PARSING
//////////////////////////////////////////////////////////////////////////////

std::vector<size_t> findUnquotedCommas(const std::string& line);

//////////////////////////////////////////////////////////////////////////////
//  CONSOLE
//////////////////////////////////////////////////////////////////////////////

struct ConsoleString
{
	std::string m_String;
	Color m_Color;
	unsigned int m_StartTime;
};

extern std::vector<ConsoleString> g_ConsoleStrings;

void ClearConsole();

void AddConsoleString(std::string string, Color color, float starttime);

void AddConsoleString(std::string string, Color color = Color{ 255, 255, 255, 255 });

// Combat log. Separate from the fading console. Cleared when a fight starts,
// and kept until the next one. Drawn in a box at the bottom-left while in combat.
struct CombatConsoleString
{
	std::string m_String;
	Color m_Color;
};

void ClearCombatConsole();
void AddCombatConsoleString(std::string string, Color color = Color{ 255, 255, 255, 255 });
// Events that also happen outside combat mode (an open-world hit) stay on the
// fading console until a fight is actually running.
void AddCombatLogString(std::string string, Color color = Color{ 255, 255, 255, 255 });
// While a sentence is open, knockout and death clauses join it instead of
// starting another combat-log line.
void BeginCombatLogSentence();
void NoteCombatLogClause(const std::string& clause, Color color);
std::string FinishCombatLogSentence(std::string sentence);
void UpdateCombatConsole();
void DrawCombatConsole();
// True while the cursor is over the combat log, or a press that started there
// is still held (so the scrollbar drag does not turn into a move order).
bool CombatConsoleHasPointer();
// g_isCombatMode, UI visible, and the game is not in the pause menu.
bool CombatConsoleIsActive();

void SaveShapeTable();

void DrawConsole();

// BeginMode3D for the game world. With the orthographic camera the near
// plane sits far behind the camera, so tall buildings near it are not cut off.
void BeginWorldMode3D(const Camera3D& camera);
void DrawWorld();  // Draws 3D world and terrain (used by MainState and modal dialogs)

//void AnalyzeGlobalObjectList();

json SaveGameFlagsToJson();

void LoadGameFlagsFromJson(const json& j);

//int l_add_dialogue(lua_State* L);

extern ConversationState* g_ConversationState;
extern MainState* g_mainState;

extern bool g_autoRotate;

//////////////////////////////////////////////////////////////////////////////

extern float g_DrawScale;

extern float g_CameraRotateSpeed;
extern Vector3 g_CameraMovementSpeed;

//////////////////////////////////////////////////////////////////////////////
//  GUI ELEMENTS
//////////////////////////////////////////////////////////////////////////////

extern std::shared_ptr<Sprite> g_BoxTL;
extern std::shared_ptr<Sprite> g_BoxT;
extern std::shared_ptr<Sprite> g_BoxTR;
extern std::shared_ptr<Sprite> g_BoxL;
extern std::shared_ptr<Sprite> g_BoxC;
extern std::shared_ptr<Sprite> g_BoxR;
extern std::shared_ptr<Sprite> g_BoxBL;
extern std::shared_ptr<Sprite> g_BoxB;
extern std::shared_ptr<Sprite> g_BoxBR;

extern std::vector<std::shared_ptr<Sprite> > g_Borders;
extern std::vector<std::shared_ptr<Sprite> > g_ConversationBorders;

extern std::shared_ptr<Sprite> g_InactiveButtonL;
extern std::shared_ptr<Sprite> g_InactiveButtonM;
extern std::shared_ptr<Sprite> g_InactiveButtonR;
extern std::shared_ptr<Sprite> g_ActiveButtonL;
extern std::shared_ptr<Sprite> g_ActiveButtonM;
extern std::shared_ptr<Sprite> g_ActiveButtonR;

extern std::shared_ptr<Sprite> g_ShapeButtonL;
extern std::shared_ptr<Sprite> g_ShapeButtonM;
extern std::shared_ptr<Sprite> g_ShapeButtonR;

extern std::shared_ptr<Sprite> g_LeftArrow;
extern std::shared_ptr<Sprite> g_RightArrow;

extern std::shared_ptr<Sprite> g_gumpBackground;
extern std::shared_ptr<Sprite> g_gumpCheckmarkUp;
extern std::shared_ptr<Sprite> g_gumpCheckmarkDown;

extern std::shared_ptr<Sprite> g_GitHubButton;
extern std::shared_ptr<Sprite> g_XButton;
extern std::shared_ptr<Sprite> g_YouTubeButton;
extern std::shared_ptr<Sprite> g_PatreonButton;
extern std::shared_ptr<Sprite> g_KoFiButton;

extern std::shared_ptr<Texture2D> g_statsBackground;
// GUMPS.VGA shape 28 "statatts" frames: asleep, poisoned, charmed, hungry, protected, cursed, paralyzed.
constexpr int kStatAttsIconCount = 7;
extern Texture2D g_statAttsIcons[kStatAttsIconCount];
extern bool g_statAttsIconsLoaded;

extern std::shared_ptr<Sprite> g_gumpNumberBarBackground;
extern std::shared_ptr<Sprite> g_gumpNumberBarMarker;
extern std::shared_ptr<Sprite> g_gumpNumberBarRightArrow;
extern std::shared_ptr<Sprite> g_gumpNumberBarLeftArrow;

extern Color g_Red;
extern Color g_Blue;
extern Color g_Pink;
extern Color g_LightBlue;
extern Color g_Brown;
extern Color g_Purple;
extern Color g_Green;
extern Color g_Gray;
extern Color g_DarkGray;
extern Color g_Black;
extern Color g_White;

extern int g_selectedShape;
extern int g_selectedFrame;

extern Shader g_alphaDiscard;
extern int g_alphaDiscardCutoffLoc;
extern Shader g_cuboidShader;
extern int g_cuboidTexCoordsLoc;
extern int g_cuboidFaceLightLoc;
// Saturated alpha tint for TFA meshes that contain xform/glass pixels.
extern Shader g_u7GlassShader;
extern int g_u7GlassSaturationLoc;
extern int g_u7GlassCoverageLoc;
extern int g_u7GlassBrightnessLoc;
// Near-solid only; mid-alpha panes (window 438) go to the glass pass.
constexpr float kU7GlassOpaqueCutoff = 0.98f;
// Tunables — rebuild/restart after changing.
constexpr float kU7GlassSaturation = 1.3f; // 1 = authored color
constexpr float kU7GlassCoverage = 1.0f; // scales authored pane alpha; lower = more translucent
constexpr float kU7GlassBrightness = 1.1f; // multiplies pane RGB before blend

// Avatar cutaway: dithered see-through hole in scenery between the camera and
// the Avatar (F9 toggles). Every world shader carries the cutaway uniforms.
extern Shader g_worldDefaultShader; // raylib default + cutaway (cuboids, meshes)
// "Auto-eat on rest" in the options menu (engine.cfg: auto_eat_on_rest, off unless set).
bool GetAutoEatOnRest();
void SetAutoEatOnRest(bool enabled);
extern bool g_cutawayEnabled;
// Call inside world mode (needs the live view/projection) before world draws.
void SetAvatarCutawayUniforms();
// Turns the hole off in every shader (after the world and ID passes).
void DisableAvatarCutaway();
// VR tabletop: draws only what stands within the radius (tiles; 0 = everything).
// toTable takes clip space to tiles from the middle of the table; the size is the
// picture's, in pixels.
void SetTableClip(float radius, const Matrix& toTable, float width, float height);
// While true, the hole skips what is drawn (NPCs, monsters, the Avatar).
void SetAvatarCutawayExempt(bool exempt);
// True when the hole is active and this object is scenery standing in front
// of the focus unit (its center nearer the camera by a margin).
bool AvatarCutawayCutsObject(const U7Object* object);
// Swaps raylib's default shader on a model's materials for g_worldDefaultShader.
void UseWorldDefaultShader(Model& model);

// Screen-space mesh outline (constant pixel thickness).
extern Shader g_meshIdShader;       // Flat ID write for outlined custom meshes
extern int g_meshIdAlphaCutoffLoc;  // Silhouette alpha discard threshold
extern Shader g_meshOutlineShader;  // Fullscreen ID edge → black border composite
extern int g_meshOutlineIdSamplerLoc;
extern int g_meshOutlineResolutionLoc;
extern int g_meshOutlineThicknessLoc;
// Virtual-res base thickness; at blit: base × g_DrawScale × (closeLimit / cameraDistance).
extern float g_meshOutlineThickness;
extern RenderTexture2D g_meshIdTarget;
extern bool g_meshOutlineSystemReady;

Color MakeMeshOutlineIdColor(int objectId);
bool ObjectWantsScreenSpaceOutline(U7Object* object);
void DrawMeshOutlineIdPass(bool drawObjects);
void BlitWorldWithMeshOutline();

// Runtime palette animation (U7-style index cycling via GPU LUT)
//
// High palette roles (Ultima VII):
//   224-243  Always glisten — rotated in the runtime LUT (water, fire, gem sparkle, …)
//   244-254  Original colors also glisten on opaque shapes (e.g. gem frames 7-11).
//            Translucent shapes (TFA) use fixed xform bake colors instead (blood/glass)
//            and do not enter the GPU palette path for these indices alone.
//   255      Fully transparent
constexpr int kU7PaletteCycleMin = 224;
constexpr int kU7PaletteCycleMaxExclusive = 244; // 224-243 inclusive
constexpr int kU7PaletteXformMin = 244;
constexpr int kU7PaletteXformMaxInclusive = 254;

// True glisten bands that always cycle (224-243).
inline bool IsU7PaletteCycleIndex(int idx)
{
	return idx >= kU7PaletteCycleMin && idx < kU7PaletteCycleMaxExclusive;
}

// Indices that should drive palette animation for a given shape.
// Opaque shapes: full 224-254. Translucent shapes: only 224-243 (xform stays fixed bake).
inline bool IsU7PaletteGlistenIndex(int idx, bool shapeIsTranslucent)
{
	if (IsU7PaletteCycleIndex(idx))
	{
		return true;
	}
	if (!shapeIsTranslucent && idx >= kU7PaletteXformMin && idx <= kU7PaletteXformMaxInclusive)
	{
		return true;
	}
	return false;
}

// Xform bake colors for translucent shapes only (blood/glass alpha blend).
// Runtime LUT keeps original game RGB so opaque gems can sparkle correctly.
Color GetU7XformBakeColor(int paletteIndex);
Color GetU7ShapePixelColor(const std::array<Color, 256>& palette, int paletteIndex, bool shapeIsTranslucent);

extern std::array<Color, 256> g_basePalette;
extern std::array<Color, 256> g_runtimePalette;
extern Texture2D g_paletteTexture;
extern Shader g_paletteShader;
// Ground flats lit per tile from the terrain light map (RGB and palette-index art).
extern Shader g_flatLitShader;
extern Shader g_flatLitPaletteShader;
// Set by U7Object::Draw while it draws a flat that should use the light map.
extern bool g_flatCellLighting;
extern int g_paletteSamplerLoc;
extern bool g_paletteSystemReady;

void InitRuntimePalette(const std::array<Color, 256>& basePalette);
void UpdateRuntimePalette();
// Rebake SPRITES.VGA cloud shadows (shape 2 / BG id 1026) from g_basePalette
// (call when the day/weather base changes — not on glisten ticks).
void RefreshLivePaletteSprites();
void BindPaletteShader();
void BindPaletteMaterial(Material* material, Texture2D indexTexture);

// Nearest entry in g_basePalette (0-254). Used when converting authored RGB
// model textures into palette index maps for glisten.
// Exact matches and distance ties prefer glisten bands (224-254) so duplicated
// colors like #FCFCFC resolve to water/fire indices instead of static early entries.
int FindNearestU7PaletteIndex(unsigned char r, unsigned char g, unsigned char b);

extern bool g_pixelated;
// true = screen-space ID outline post-pass; false = legacy per-mesh stencil inflate.
extern bool g_useScreenSpaceMeshOutline;
extern RenderTexture2D g_renderTarget;       // Native-resolution world color
extern RenderTexture2D g_pixelRenderTarget;  // Virtual-res world color (F4 pixelated)
extern RenderTexture2D g_guiRenderTarget;    // Virtual-res UI

// Active world color RT (native, or virtual when pixelated).
RenderTexture2D& GetWorldRenderTarget();

//////////////////////////////////////////////////////////////////////////////
///  CAMERA SETTINGS AND RELATED FUNCTIONS
//////////////////////////////////////////////////////////////////////////////

extern Camera g_camera;

extern bool g_hasCameraChanged;

// --- FIRST PERSON CAMERA ---
extern bool g_firstPersonEnabled;    // Toggleable first-person view
extern float g_firstPersonHeight;    // Eye height above avatar center
extern float g_firstPersonFOV;       // FOV when in first-person
extern float g_firstPersonDrawRange; // Max XZ draw distance (tiles) in first-person
extern float g_firstPersonFadeStartFraction; // 0..1; solid until this fraction of draw range
extern float g_firstPersonYaw;       // Yaw (radians) for first-person look
extern float g_firstPersonPitch;     // Pitch (radians) for first-person look
extern float g_firstPersonMoveSpeed; // Movement speed while in first-person
extern float g_firstPersonMouseSensitivity; // radians per pixel for mouselook
extern bool g_firstPersonMouseLookActive;   // actual cursor lock state for FP mouselook
extern bool g_firstPersonMouseLookMode;     // true = mouse-look mode, false = free-mouse mode
void SetFirstPersonMouseLook(bool enabled);
Vector2 GetWorldPickScreenPosition();

/// FP distance fade: 1 = fully solid, 0 = invisible. Always 1 in third-person.
float GetFirstPersonViewFade(Vector3 worldPos);
/// Multiply color.a by the FP view fade (no-op in third-person).
void ApplyFirstPersonViewFade(Color& color, Vector3 worldPos);
//extern bool g_firstPersonPreserveCenter;
//extern Vector3 g_firstPersonFocus; // world coords of the center-of-screen to preserve when entering 1st person

extern float g_cameraDistance; // distance from target
extern float g_cameraRotation; // angle around target
extern float g_cameraRotationTarget;
extern Vector3 g_cameraDestination; // When set, camera continually moves at g_cameraSpeed to this destination.
extern float g_cameraSpeed;
extern bool g_shouldCameraMoveToDestination;

extern EngineModes g_engineMode;

void RecalculateCamera();

//////////////////////////////////////////////////////////////////////////////
///  PATHFINDING
//////////////////////////////////////////////////////////////////////////////

// Maximum height difference NPCs can climb/descend between adjacent tiles
const float MAX_CLIMBABLE_HEIGHT = 1.0f;

// Movement cost for walking on objects (stairs, platforms, etc.) - replaces terrain cost
const float CLIMB_MOVEMENT_COST = 2.0f;

// Maximum height for walkable surface objects to be considered (filters out upper floors)
const float MAX_WALKABLE_SURFACE_HEIGHT = 5.0f;

// Position an attacker should move toward to stand at melee range from a target.
Vector3 GetStandoffPosition(const Vector3& attackerPos, const Vector3& targetPos, float meleeRange = MELEE_RANGE_TILES);

// Combat reach against a creature's whole body, not just its anchor tile.
// A body is the creature's bounding box shrunk by half a tile on each side,
// so a one-tile creature is just its own position. The nearest body point
// to (x, z), and the squared distance between two bodies.
Vector3 CombatBodyNearestPoint(const U7Object* target, float x, float z);
float CombatBodyDistanceSqr(const U7Object* attacker, const U7Object* target);

// flat.obj origin is texture bottom-left: with uniform scale s it covers
// x in [origin.x, origin.x+s] and z in [origin.z-s, origin.z]. Return an origin
// so the quad is centered on feetPos.xz (drop shadows, combat selection rings).
inline Vector3 FlatUnderFeetOrigin(const Vector3& feetPos, float scale, float y)
{
	return Vector3{ feetPos.x - scale * 0.5f, y, feetPos.z + scale * 0.5f };
}

// ShapeData::GetFlatModelPosition lifts every ground flat, including corpses
// drawn through DrawAsFlat: y snaps up to 0.02, then adds 0.12. Those quads
// write depth in the character pass. Combat markers below that height lose
// the depth test and disappear under a body on the same tile.
inline float CombatGroundMarkerY(float feetY)
{
	const float base = (feetY <= 0.0f) ? 0.02f : feetY;
	return base + 0.20f;
}

// Call this whenever ANY object changes position or state
// radius covers multi-tile footprints (metal walls are 4 wide).
void NotifyPathfindingGridUpdate(int worldX, int worldZ, int radius = 4);

// Instanced fixes to the original's world data: remove objects it holds by
// mistake, move ones it places wrongly (see the table in U7Globals.cpp). Run
// after the world is loaded and after a save is loaded.
void ApplyOriginalDataFixes();

// Object Editor (sandbox F2) table: per-instance tweaks to static objects,
// kept in Data/object_edits.csv and applied by ApplyOriginalDataFixes (new game
// and after a save loads). Each entry finds one object by shape, frame and the
// tile and lift the original data put it on.
struct ObjectEdit
{
	int shape = 0;
	int frame = 0;
	int originX = 0;     // where the original data puts it
	int originZ = 0;
	int originLift = 0;
	int tileX = 0;       // where it stands now (moves walkability too)
	int tileZ = 0;
	int lift = 0;
	Vector3 offset = { 0.0f, 0.0f, 0.0f }; // draw-only nudge, tiles
	Vector3 scale = { 1.0f, 1.0f, 1.0f };  // times the shape's own scale
	float yaw = 0.0f;                       // degrees
};

extern std::vector<ObjectEdit> g_objectEdits;

// Read / write Data/object_edits.csv. Load replaces g_objectEdits.
bool LoadObjectEdits();
bool SaveObjectEdits();
// Apply every entry of g_objectEdits to the world (reloads the file first).
void ApplyObjectEdits();
// Put one entry on its object (moves it to the entry's tile if needed).
void ApplyObjectEditToObject(U7Object* obj, const ObjectEdit& edit);
// The entry for this object, or nullptr. Uses its origin once edited.
ObjectEdit* FindObjectEditFor(const U7Object* obj);
// Undo: back to the original tile with no tweaks, and drop its entry.
void RevertObjectEdit(U7Object* obj);
// Only static scenery can be edited: no movable items, containers, eggs,
// doors, NPCs or monsters. reason says why not.
bool IsObjectEditable(const U7Object* obj, std::string& reason);

// Paint the Black Gate load plasma, swap buffers, and return.
// Does not run a game update. status is drawn only when a font is already loaded.
void PresentBusyFrame(const std::string& status);

// Draw the current plasma into an already open frame. Startup uses this so the
// console pass between load stages does not cover the wash.
void DrawBusyWash();

// If a busy frame is up and about a frame has passed, paint it again.
// A non-empty status replaces the line in the corner. Safe in tight loops.
// No-ops once EndBusyFrame() runs, so gameplay rebakes do not cover the world.
void PumpBusyFrame(const std::string& status = {});
void EndBusyFrame();

// Call after each frame's Draw. The moongate loop stays up while this frame
// painted the plasma, and stops once a frame does not.
void SettlePlasmaMoongate();
void ShutdownPlasmaMoongate();

// After world load: raise shop goods buried in tables under shape 518
// "glass counter tops" up onto the display surface (idempotent).
void RestackGlassCounterDisplays();

extern bool g_allowInput;

// True while the avatar is under a mountain ceiling (dungeon interior).
// Terrain blacks out exterior tiles; object culling hides mountain tops + outside.
extern bool g_dungeonViewActive;

//void AnalyzeTrinsicObjectList();

#ifdef DEBUG_NPC_PATHFINDING
struct NPCPathStats
{
	int npcID;
	Vector3 startPos;
	Vector3 endPos;
	float distance;
	int waypointCount;
};
extern std::unordered_map<int, NPCPathStats> g_npcMaxPathStats;
void PrintNPCPathStats();

void DrawPerfCounter(Font* font, int loc);

inline bool g_isCombatMode = false;

// Object id of the caster for the spell script currently running via GumpSpellbook::RunSpellCast.
// Used by check_spell_requirements / begin_casting_mode when Lua omits an explicit caster.
inline int g_currentSpellCasterObjectId = -1;

#endif

#endif
