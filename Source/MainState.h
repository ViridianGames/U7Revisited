#ifndef _MainState_H_
#define _MainState_H_

#include "Geist/State.h"
//#include "GumpManager.h"
#include <list>
#include <deque>
#include <array>
#include <memory>
#include <math.h>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <atomic>
#include <unordered_set>
#include <cstdint>
#include "U7Globals.h"
#include "CombatMode.h"
#include "PartyFormation.h"
#include <unordered_map>
#include <climits>

class ParticleSystem;
class Gui;
class GuiElement;
class GumpManager;
class GhostWindow;
class GumpPaperdoll;
class NpcListWindow;

enum class MainStateModes
{
	MAIN_STATE_MODE_SANDBOX = 0,
	MAIN_STATE_MODE_TRINSIC_DEMO,
	MAIN_STATE_MODE_LAST
};

// What can be picked up and dragged in the world without hack moving.
bool CanDragInWorld(const U7Object* obj);

enum GUI_SANDBOX_HELP
{
	GUI_SANDBOX_HELP_PANEL = 0,
	GUI_SANDBOX_HELP_TITLE,
	GUI_SANDBOX_HELP_BACK,
	GUI_SANDBOX_HELP_LAST
};

enum GUI_DEMO_HELP
{
	GUI_DEMO_HELP_PANEL = 0,
	GUI_DEMO_HELP_TITLE = 1000,
	GUI_DEMO_HELP_BACK = 2000,
	GUI_DEMO_HELP_LAST = 3000
};


class MainState : public State
{
public:
   MainState() { m_DrawCursor = false; }  // MainState draws its own cursor with custom logic
   ~MainState();

   void Init(const std::string& configfile) override;
   void Shutdown() override;
   void Update() override;
   void Draw() override;
   void DrawWorldContents();

   void OnEnter() override;
	void OnExit() override;
   
   void SetupGame();
   void RebuildWorldFromLoadedData();  // Rebuild spatial indexing after loading a save
   // Ends the game in progress, puts the world back as a new game starts it
   // and goes to the title screen ("Back to Main Menu" in Options).
   void ReturnToMainMenu();

	// The Avatar's death (usecode 0x60E): the screen goes black and the party
	// wakes in the Fellowship shelter in Paws. The scene itself is the script
	// utility_music_0270; these start it, and put input and the view back after it.
	void UpdateDeathScene();
	void StartDeathScene();
	void EndDeathScene();
	bool m_deathSceneRunning = false;

	// A script that takes the game over for a while (the death scene, sleeping):
	// no input, no UI, third-person view, and a finished fade_out stays black
	// until fade_in. Lasts until that script ends, even if an error ends it.
	void BeginCutscene(const std::string& script);
	void UpdateCutscene();
	void EndCutscene();
	std::string m_cutsceneScript;           // its coroutine; empty when none runs
	bool m_cutsceneFirstPerson = false;     // the view to go back to
	// Set by Lua's restart_game. Acted on at the start of the next update, as
	// ending the game also ends the script that asked for it.
	bool m_restartRequested = false;

   void OpenGump(int id);
   void OpenSpellbookGump(int npcId);
   void OpenMinimapGump(int npcId);
   void OpenStatsGump(int npcId);
   void OpenLoadSaveGump();
   // Saving and loading are off in Sandbox mode.
   bool IsSaveLoadAllowed() const { return m_gameMode != MainStateModes::MAIN_STATE_MODE_SANDBOX; }
   // False while a cutscene or script holds the game: running scripts are not
   // saved, so a save made then could leave the event half done for good.
   bool CanSaveNow(std::string& outReason) const;
   // Ctrl+Shift+R asks for a save/load round-trip check; it runs at the start
   // of the next update, outside input handling (the load rebuilds the world).
   bool m_roundTripCheckPending = false;

   // A load asks for its music here. Update starts it, once the title screen
   // has stopped its own.
   bool m_musicRestorePending = false;
   std::string m_loadedSong;
   bool m_loadedSongLoops = false;
   void RunPendingRoundTripCheck();

   // Paperdoll management
   bool HasAnyPaperdollOpen() const;
   void TogglePaperdoll(int npcId);
   GumpPaperdoll* FindPaperdollByNpcId(int npcId) const;

   void DrawStats();
   void UpdateStats();
	enum class StatsPanelMode { Equip = 0, Stats, Backpack };
	void SetStatsPanelMode(StatsPanelMode mode);
	StatsPanelMode GetStatsPanelMode() const { return m_statsPanelMode; }
	void EnsureStatsPanelPaperdoll();
	GumpPaperdoll* GetStatsPanelPaperdoll() const
	{
		return (m_statsPanelMode == StatsPanelMode::Equip) ? m_statsPanelPaperdoll.get() : nullptr;
	}
	void CalculateMouseOverUI();  // Sets g_mouseOverUI based on UI element positions
	void UpdateInput();
	// Camera rotation/zoom only (used by CombatState while the world state is underneath).
	void ProcessCameraInput();
	void UpdateTime();

	void SetLuaFunction(const std::string& func_name) { m_luaFunction = func_name; }
	void StartObjectSelectionMode()
	{
		m_objectSelectionMode = true;
		m_doingObjectSelection = true;
		m_pendingUseTargetId = -1;
		m_selectingGroundTile = false;
		// Inventory and paperdoll double-clicks run before ResolveUseCursorTarget
		// in the same frame. That click must not also become the target.
		m_deferGroundTileClick = true;
	}
	// Same green use cursor. An empty-ground click is a valid target.
	void StartTileSelectionMode(float preferredY);

	void Bark(U7Object* object, const std::string& text, float duration = 1.5f);
	// Runs each nearby NPC's proximity usecode now and then, whatever it is doing.
	void UpdateNpcProximityBarks();
	std::unordered_map<int, double> m_npcProximityNextTime;
	void ClearBarks();

	// Single-click object info (name / weight / volume [/ combat]) shown left of the party UI.
	void ShowObjectInfoTooltip(U7Object* object);
	void ClearObjectInfoTooltip();

	void ShowErrorCursor() { m_errorCursorFramesRemaining = 5; }  // Show error cursor for 5 frames

	// Debug tools window button handlers
	void HandleScheduleButton();
	void HandlePathfindButton();
	void HandleShapeTableButton();
	void HandleGhostButton();
	void HandleRenameButton();
	void HandleNPCListButton();
	void HandleObjectFinderButton();
	void HandleWeatherButton();
	void UpdateDebugToolsWindow();
	void UpdateWeatherDebugWindow();
	void ApplyWeatherDebugPreset(int type, int intensity, const char* label);
	void PositionWeatherDebugWindow();
	void DumpNpcScheduleStats();

	void BuildDemoHelpGUI();
	void BuildSandboxHelpGUI();
	void GiveSandboxReagentBag();

	// Returns spawned object ID, or -1 on failure.
	int SpawnMonster(int monsterType, int x, int y, int z);

	// Temporary combat test: teleport north of Trinsic and spawn pirates.
	void SpawnDebugDuelingField();

	// Object Finder (Ctrl+F) results: F3 / Shift+F3 jump through them and the minimap shows them.
	std::string m_finderLabel;
	std::vector<int> m_finderObjectIds;
	int m_finderIndex = 0;
	double m_finderJumpTime = -100.0;  // A ring pulses around the result for a few seconds after a jump
	void JumpToFinderResult(int index);

  // void DrawDebugChunkPathfindingInfo();

   float m_waitTime = 0;

   Gui* m_Gui = nullptr;

   Gui* m_toolTipGui = nullptr;

	Gui* m_numberBarGui = nullptr;

	Gui* m_demoHelpScreen = nullptr;
	Gui* m_sandboxHelpScreen = nullptr;

	// Debug tools window (always visible in sandbox mode)
	GhostWindow* m_debugToolsWindow = nullptr;

	// Weather debug picker (toggled from WEATHER_BUTTON)
	GhostWindow* m_weatherDebugWindow = nullptr;
	int m_weatherIntensitySliderValue = 1; // 0 Light, 1 Medium, 2 Heavy — last user choice

	// NPC list window for debugging/navigation
	NpcListWindow* m_npcListWindow = nullptr;
		// Request for scheduled pathfinding (non-blocking enqueue)
	// NPC walk request (schedule or Lua activity). Planned on the main thread
	// from the NPC's position at planning time.
	struct SchedulePathRequest
	{
		int npcID = -1;
		int objectId = -1;      // walker (activity walks may be non-npc.dat objects)
		int serial = 0;         // U7Object::m_pathRequestSerial at enqueue; stale if it moved on
		bool activity = false;  // Lua activity walk (vs. schedule walk)
		int requestId = 0;      // id handed to Lua's is_path_ready
		Vector3 start = { 0.0f, 0.0f, 0.0f };
		Vector3 dest = { 0.0f, 0.0f, 0.0f };
	};

	// Planned walk waiting to be applied to its NPC.
	struct SchedulePathResult
	{
		int npcID = -1;
		int objectId = -1;
		int serial = 0;
		bool activity = false;
		int requestId = 0;
		bool partial = false;   // leg ends short of dest; the next leg is planned on arrival
		std::vector<Vector3> path;
		bool success = false;
		Vector3 dest = { 0.0f, 0.0f, 0.0f };
		std::string failReason; // filled when success == false
		float closestDist = 1e9f;
		int closestX = 0;
		int closestZ = 0;
		int startX = 0;
		int startZ = 0;
		int goalX = 0;
		int goalZ = 0;
		std::unordered_set<int64_t> visitedKeys; // A* explored nodes on failure
	};
	
	std::deque<SchedulePathRequest> m_schedulePathQueue; // enqueued schedule pathfinding requests
	int m_schedulePathBudgetPerFrame = 6; // kept for legacy/budget reasons (not used for sync pathfinding)

	// Background worker threads + synchronization for pathfinding
	std::vector<std::thread> m_pathfinderThreads;
	std::mutex m_scheduleMutex;                 // protects m_schedulePathQueue
	std::condition_variable m_scheduleCv;
	bool m_pathfinderRunning = false;

	// Results produced by worker and consumed on main thread
	std::deque<SchedulePathResult> m_scheduleResults;
	std::mutex m_resultMutex;                   // protects m_scheduleResults

	friend class U7Object;

	// Telemetry: track synchronous FindPath calls observed on main thread
	std::atomic<uint64_t> m_syncFindPathCalls{0};

	// Telemetry aggregation (per-second dumps)
	float m_lastTelemetryDumpTime = 0.0f;
	uint64_t m_lastAstarTotalCalls = 0;
	uint64_t m_lastAstarTotalMs = 0;
	uint64_t m_lastScriptErrorTotal = 0;
	int m_resultsAppliedThisSecond = 0;

	std::string m_luaFunction;

	//  Bark variables (one on-screen bark + queue for sequential says).
	struct PendingBark
	{
		U7Object* object = nullptr;
		std::string text;
		float duration = 1.5f;
		bool autoUpdate = false;
	};
	U7Object* m_barkObject = nullptr;
	std::string m_barkText = "";
	float m_barkDuration = 0;
	bool m_barkAutoUpdate = false;  // True if bark should regenerate from object name each frame
	std::deque<PendingBark> m_barkQueue;
	static constexpr float kDefaultBarkSeconds = 1.5f;

	void ShowBarkNow(U7Object* object, const std::string& text, float duration, bool autoUpdate);
	void AdvanceBarkQueue();
   
   float m_LastUpdate = 0.0f;
   
   int m_NumberOfVisibleUnits = 0;
   
   int m_GuiMode = 0;
   
   bool m_DrawMarker = false;
   float m_MarkerRadius = 0.0f;
   
   ParticleSystem* m_Particles = nullptr;
   
//   SDL_Rect** m_Resolutions;
//   int m_CurrentRes;
   
   // Game options
   unsigned int m_NumberOfPlayers = 1;
   unsigned int m_PlayerID = 0;
   unsigned int m_GameType = 0;
   unsigned int m_RNGSeed = 0;
   
   //Texture* m_TerrainTexture;
   Texture* m_Minimap = nullptr;
   Texture* m_MinimapArrow = nullptr;
	Texture* m_useCursor = nullptr;
	Texture* m_errorCursor = nullptr;


   bool m_showObjects = true;

	// Error cursor display (shown for 5 frames after drag/drop error)
	int m_errorCursorFramesRemaining = 0;

	bool m_objectSelectionMode = false;
	// click_on_tile: empty ground resumes the script with a tile.
	bool m_selectingGroundTile = false;
	// The spellbook double-click that opened targeting is still down this frame.
	bool m_deferGroundTileClick = false;
	float m_tileSelectionPreferredY = 0.0f;

	int m_numberofObjects = 0;
	int m_numberofObjectsPassingFirstCheck = 0;
   int m_numberofDrawnObjects = 0;

   int m_cameraUpdateTime = 0;

   int m_terrainUpdateTime = 0;

	// Per-second frame-section timings (ms accumulated; dumped in TELEMETRY).
	double m_msObjectsThisSec = 0.0;
	double m_msSortThisSec = 0.0;
	double m_msPaletteThisSec = 0.0;
	double m_msTerrainThisSec = 0.0;
	// Peak single-frame cost in the last second (hitch detection; averages hide spikes).
	double m_maxMsObjects = 0.0;
	double m_maxMsSort = 0.0;
	double m_maxMsPalette = 0.0;
	double m_maxMsTerrain = 0.0;
	double m_maxMsFrameSections = 0.0; // objects+sort+palette+terrain peak sum
	int m_framesThisSec = 0;

	bool m_doingObjectSelection = false;

   unsigned int m_terrainDrawHeight = 0;

   unsigned int m_selectedObject = 0;

   float m_heightCutoff = 16.0f;
   // Normal mode: the building the Avatar is in (roof group, -1 = none) and the
   // height above which its upper storeys and roof are not drawn.
   int m_buildingCutoffGroup = -1;
   float m_buildingCutoff = 16.0f;

   bool m_isPopupShowing = false;  //  If true, the game is paused and a popup is showing

   bool m_paused = false;

	Vector2 m_dragStart = {0, 0};
	int m_pendingDragObjectId = -1;  // World object under cursor when LMB went down
	bool m_worldDragPressIgnored = false;  // Press started off a draggable world object

	MainStateModes m_gameMode = MainStateModes::MAIN_STATE_MODE_SANDBOX;

	StatsPanelMode m_statsPanelMode = StatsPanelMode::Stats;
	std::shared_ptr<GumpPaperdoll> m_statsPanelPaperdoll;
	int m_statsPanelPaperdollNpcId = -1;

	enum class FadeState
	{
		FADE_NONE = 0,
		FADE_OUT,
		FADE_IN
	};

	FadeState m_fadeState = FadeState::FADE_NONE; // 0 = no fade, 1 = fade out, 2 = fade in
	float m_fadeDuration = 0; // 0.0 to 1.0
	float m_fadeTime = 0;
	unsigned char m_currentFadeAlpha = 255;
	// Release tour and cutscenes: a finished fade-out stays black until the next fade-in.
	bool m_fadeHoldBlack = false;

	bool m_ranIntroScript = false;
	bool m_introScriptRunning = false;

	// Trinsic fresh start: red plasma until this time and until schedules settle, then fade+music.
	// 0 means the wash is not showing.
	double m_newGamePlasmaUntil = 0;
	bool m_awaitingInitialScheduleSettle = false;
	int m_initialScheduleQuietFrames = 0;
	float m_initialScheduleTimeout = 0.0f;

	bool m_showUIElements = true;

	// Track if we've shown the initial welcome messages (only show once, not on every OnEnter)
	bool m_hasShownWelcomeMessages = false;

	// NPC Schedule toggle
	bool m_npcSchedulesEnabled = false;  // Default disabled - user must enable

	// NPC Pathfinding on schedule change toggle
	bool m_npcPathfindingEnabled = false;  // Default disabled - NPCs stay in place when schedules change

	void EnqueueSchedulePathRequest(int npcID, Vector3 start, Vector3 dest);

	// Queue a walk for an NPC (every NPC in the world goes through here). The
	// queue is planned on the main thread a few milliseconds per frame, so 300
	// NPCs changing schedule on the hour spread over a few frames instead of
	// stalling one. continuation = next leg of the same walk (keeps leg and
	// replan counts). Returns an id for Lua's is_path_ready.
	int EnqueueNpcPathRequest(U7Object* npc, Vector3 dest, bool activity, bool continuation);
	bool IsNpcPathRequestDone(int requestId) const;
	void ProcessNpcPathQueue(double budgetMs);
	void ApplyNpcPathResults();
	std::unordered_set<int> m_pendingNpcPathRequestIds;
	int m_nextNpcPathRequestId = 1;

	// Pathfinding debug visualization
	bool m_showPathfindingDebug = false;  // F10: Tile-level visualization (shows objects)
	int m_pathDebugNpcObjectId = -1;   // Sticky: NPC whose path to draw (click to select)

	// Sandbox: Ctrl+O toggles the FPS / frame-time overlay (off by default).
	bool m_showPerfCounter = false;

	// Debug: Allow moving static objects
	bool m_allowMovingStaticObjects = false;  // F7: hack moving — drag anything, drop anywhere
	// Hack moving is a Sandbox tool only; Normal games use the original's drag rules.
	bool HackMoveEnabled() const
	{
		return m_allowMovingStaticObjects && m_gameMode == MainStateModes::MAIN_STATE_MODE_SANDBOX;
	}

	bool m_loadOnEntry = false;

	// added near the other public members
	void SetFollowingScheduleForNpc(int npcId, bool follow);
	bool IsNpcSchedulesEnabled() const;

	void MaybeUpdatePartyFollowing();
	// Drop companions' independent A* so they resume formation follow behind the Avatar.
	void ClearPartyFollowPaths();

	// Party follow: original formation (PartyFormation.h). Followers walk a
	// path or the Avatar's trail to a checked slot, or stand still; they
	// never walk blind. Teleports happen only out of sight.
	float  m_partyFollowWarpDistance = 25.0f;   // off-screen and this far from the Avatar: teleport
	float  m_partyFollowLostSeconds = 3.0f;     // off-screen and lost this long: teleport
	float  m_partyFollowGiveUpSeconds = 10.0f;  // lost this long even on screen: teleport
	int    m_partyFollowReplansPerFrame = 2;    // A* plans for followers per frame

	struct PartyFollowState
	{
		Vector3 goal{ 0.0f, 0.0f, 0.0f };
		bool hasGoal = false;
		bool settled = false;        // stopped near its spot while the Avatar rests
		float nextReplanTime = 0.0f;
		float lostSeconds = 0.0f;
	};
	PartyFormation::AvatarTrail m_avatarTrail;
	PartyFormation::ReachMap m_partyReach;
	int m_partyFacing = -1;

	// The formation is worked out for an anchor tile and kept until the anchor,
	// facing or party changes, so followers do not chase spots that shift
	// while the Avatar stands still.
	int m_partyAnchorX = INT_MIN;
	int m_partyAnchorZ = INT_MIN;
	float m_partyAnchorY = 0.0f;
	float m_partyAnchorSince = 0.0f;   // time the anchor last changed
	int m_partyGoalsFacing = -1;
	std::vector<int> m_partyGoalsMembers;
	std::vector<PartyFormation::Goal> m_partyGoals;
	std::unordered_map<int, PartyFollowState> m_partyFollowState;   // by NPC id

	bool IsWorldPosOnScreen(Vector3 pos) const;
	// A* to the goal, or the Avatar's trail when A* cannot get there.
	bool PlanPartyFollowerPath(U7Object* member, const Vector3& goal);
	static void HoldPartyFollower(U7Object* member);

	// Combat mode (peace/sword) — runs inside MainState; no PushState.
	void EnterCombatMode();
	void LeaveCombatMode();
	// The player ending combat (C, the peace button): also holds off automatic re-entry.
	void LeaveCombatModeByPlayer();
	void UpdateCombatMode();
	// Writes session.combat and session.projectiles. Does not touch the camera block.
	void WriteSessionCombat(nlohmann::ordered_json& session) const;
	// Applies a loaded session: projectiles, then combat encounter or a clean peace state.
	void ApplyLoadedSession(const nlohmann::ordered_json& session);
	/// Add to m_combatParticipants. Hostiles must pass HasCombatWalkPathToParty
	/// unless requireWalkPath is false (player click-to-attack / forced enroll).
	void EnsureCombatParticipant(int objectId, bool requireWalkPath = true);
	bool IsCombatOrdersPaused() const;
	bool AllowsCombatPlayerOrders() const;
	// TB Resolving: true only for the active unit while its action plays out.
	bool CanCombatUnitAct(const U7Object* obj) const;
	bool IsCombatEnemyObject(const U7Object* obj) const;
	CombatMode* GetActiveCombatMode() const { return m_combatMode.get(); }

	// Used by RealTimePauseCombatMode / TurnBasedCombatMode.
	void BeginCombatFighting();
	void PauseCombatForOrders();
	// Original combat, Avatar stance Manual: the player orders the Avatar.
	// Any other stance means the fight plays out with no click orders.
	bool AvatarHasManualOrders() const;
	// While paused in Manual, keep the Avatar selected so the next click is the order.
	void SelectAvatarForOriginalOrders();
	// Pause combat, select the member, and explain why they cannot continue (no ammo, etc.).
	void NotifyCombatantCannotContinue(U7Object* member, const std::string& reason);
	void StopCombatUnitActions(U7Object* member);

	// RTwP orders (Hold / Automatic / Attack / Move). Keys while paused: H / A.
	void IssueCombatHoldOrder(U7Object* member);
	void IssueCombatAutomaticOrder(U7Object* member);
	void SetCombatOrderMode(U7Object* member, CombatOrderMode mode);
	static const char* CombatOrderModeName(CombatOrderMode mode);
	std::string DescribeCombatOrder(const U7Object* member) const;
	bool HasManualCombatOrder(const U7Object* member) const;

	// Combat spell orders (spellbook while paused → click target / or queue untargeted → cast on resume).
	bool BeginCombatSpellTargeting(int spellId, int casterObjectId);
	void CancelCombatSpellTargeting();
	bool IsCombatSpellTargeting() const { return m_combatSpellTargetingSpellId >= 0; }
	// target may be the caster for untargeted spells (Swarm, Protect All, …).
	void IssueCombatSpellOrder(U7Object* caster, int spellId, U7Object* target);
	void SetForcedSpellTarget(int objectId) { m_forcedSpellTargetObjectId = objectId; }
	int TakeForcedSpellTarget(); // returns id or 0; clears the force
	// click_on_tile returns this tile immediately when set (ground-target cast).
	void SetForcedSpellTile(int objId, int tileX, int tileZ, float tileY);
	bool TakeForcedSpellTile(int& objId, int& tileX, int& tileZ, float& tileY);

	// Session shared by all combat styles. m_combatPaused is primarily for Real-Time-Pause.
	bool m_combatPaused = true;
	std::vector<int> m_combatParticipants;
	/// Hostiles the player explicitly targeted — not pruned for missing walk path.
	std::unordered_set<int> m_combatForceEnrolledIds;
	int m_combatSelectedPartyMemberObjectId = -1;
	std::string m_combatApproachMessage;
	std::unique_ptr<CombatMode> m_combatMode;
	std::vector<int> m_debugDuelFieldObjectIds;

	// While paused: spellbook cast enters this mode; next object click queues the spell.
	int m_combatSpellTargetingSpellId = -1;
	int m_combatSpellTargetingCasterId = -1;
	// click_on_item / object_select_modal returns this immediately when set (combat cast).
	int m_forcedSpellTargetObjectId = -1;
	bool m_forcedSpellTileValid = false;
	int m_forcedSpellTileObjId = 0;
	int m_forcedSpellTileX = 0;
	int m_forcedSpellTileZ = 0;
	float m_forcedSpellTileY = 0.0f;

	// Camera-drag while holding middle, or left+right: state & helpers
	void StartCameraDrag();
	void UpdateCameraDrag();
	void EndCameraDrag();

private:
	void ClearCombatPartyTargets();
	void ClearCombatSessionForLoad();
	void RestoreCombatEncounter(const nlohmann::ordered_json& combat);
	void EnrollNearbyCombatHostiles();
	void HandleCombatOrdersClick();
	void HandleCombatOrderKeys();
	void IssueCombatAttackOrder(U7Object* member, U7Object* enemy);
	void IssueCombatMoveOrder(U7Object* member, const Vector3& dest);
	void FireQueuedCombatSpells();
	bool IsCombatPartyMemberObject(const U7Object* obj) const;
	// UpdateInput() sub-handlers — each owns one concern
	void HandleEscapeKey();
	void HandleDebugKeys();
	void HandleGameKeys();
	void HandleObjectDrag();
	void HandleRightDoubleClick();
	void HandleMouseHoldTimers();
	void HandleRightMouseHoldMovement();
	void HandleCameraDrag();
	bool IsMiddleButtonCameraDrag();
	void CancelCameraDrag();
	void ResolveUseCursorTarget();
	void CommitUseCursorTarget(int objectId);
	void CommitTileSelection(U7Object* selected);
	void DrawGroundSpellTargetMarker();
	void SetWalkTarget(const U7Object* avatar);
	void UpdateWalkTarget();
	void DrawWalkTargetMarker();
	void IssueCombatGroundSpellOrder(U7Object* caster, int spellId, int tileX, int tileZ, float tileY);
	void OpenUseCursorContainer(U7Object* object);
	U7Object* ObjectUnderUseCursor(bool& fromEmbeddedPaperdoll);
	bool IsUseCursorContainer(const U7Object* object) const;
	void HandleLeftDoubleClick();
	void HandleLeftSingleClick();
	void DebugPrintNpcSchedule(U7Object* npc);
	void HandleAvatarMovement();
	// After UpdateMovement may clear isMoving on same-frame Dest arrival.
	void KeepAvatarWalkAnimIfSteering();
	// Clear WASD Dest on key release without cancelling mouse-steer / click-paths.
	void StopAvatarKeyboardSteer(U7Object* avatar);

	// Mouse-hold detection (prevents quick clicks from triggering hold movement)
	float m_rightMouseHoldStart = 0.0f;
	bool  m_rightMouseHeld = false;
	float m_rightMouseHoldThreshold = 0.15f; // seconds required to be considered a "hold"

	// Pointer frame of the green arrow while the right button walks the Avatar.
	// Set each frame that it does; -1 = the ordinary pointer.
	int m_walkArrowFrame = -1;

	// Where a double-right-click is taking the Avatar, for the marker on the ground.
	Vector3 m_walkTarget = { 0.0f, 0.0f, 0.0f };
	bool m_walkTargetShown = false;

	float m_leftMouseHoldStart = 0.0f;
	bool  m_leftMouseHeld = false;
	float m_leftMouseHoldThreshold = 0.15f;  // seconds required to be considered a "hold"

	// Camera-drag state (used while holding middle, or left+right)
	Vector2 m_cameraDragLockPos = { 0.0f, 0.0f };
	bool    m_cameraDragging = false;
	bool    m_cursorLocked = false;
	Vector2 m_middlePressPos = { 0.0f, 0.0f };
	bool    m_middlePressInWorld = false;  // the held middle button went down over the world, not the UI
	bool    m_middleDragged = false;       // ... and has moved far enough to turn the camera
	float   m_cameraDragSensitivity = 0.008f; // radians per pixel (tune as needed)

	bool m_handledDoubleLeftClickThisFrame = false;

	// Container under the green use cursor, waiting out the double-click window.
	int m_pendingUseTargetId = -1;
	float m_pendingUseTargetTime = 0.0f;

	float m_barkTimer = 0.0f;
	U7Object* m_previousObjectUnderMousePointer = nullptr;

	// Bottom-right object info tooltip (replaces single-click bark).
	bool m_objectInfoTooltipVisible = false;
	std::string m_objectInfoTooltipName;
	std::string m_objectInfoTooltipWeight;
	std::string m_objectInfoTooltipVolume;
	std::vector<std::string> m_objectInfoTooltipCombat; // weapon/armor lines
	float m_objectInfoTooltipDuration = 0.0f;
	static constexpr float kObjectInfoTooltipSeconds = 5.0f;

	void DrawObjectInfoTooltip();
	void UpdateObjectInfoTooltip();

	bool m_helpConsoleLineShown = false;
};

// Set a firework on the ground at the middle of the view (3 second fuse).
void SetOffFirework();
// A shell on the ground at world tile x, z. Color -1 takes the next in turn.
void SetOffFireworkAt(int x, int z, float fuse, int colorIndex, float height = 0.0f);
// How long a shell climbs before it bursts, in first person.
constexpr float kFireworkFirstPersonRise = 1.6f;

// Release tour (see MainState.cpp). While it runs, the party follows and fights
// by itself, and combat leaves the camera alone.
inline bool g_releaseTourRunning = false;
inline bool g_releaseTourFight = false;   // fights start only when the tour asks for one
inline std::vector<int> g_releaseTourSpells;   // the Avatar casts these, one a turn
inline bool g_releaseTourOriginalCombat = false;   // this fight uses original (real-time) combat
int TourSpawnMonster(int shape, int x, int z);    // object id, -1 if there is no such monster
// Turn-based by default. Original combat starts at once, the Avatar opening
// with the first spell; the other spells are for turn-based only.
void TourStartFight(const std::vector<int>& spellIds, bool original = false);
void TourStopFight();
int TourEnemiesLeft();
// First person from the Avatar's eyes, angles in degrees (pitch up is positive).
void TourFirstPerson(bool on, float yawDegrees, float pitchDegrees);
void TourFirstPersonLook(float yawDegrees, float pitchDegrees, float seconds, float height = -1.0f);

// The tour's own mouse pointer, in interface coordinates (640 x 360). The real
// mouse does nothing to a conversation or the prop backpack while the tour runs.
void TourShowPointer(bool show, Vector2 at = { 0.0f, 0.0f });
void TourPointAt(Vector2 to, float seconds);   // glide there
Vector2 TourPointerPosition();
void TourClick();        // a left click where the pointer is
bool TakeTourClick();    // true once for each click meant for a conversation
void DrawTourPointer();

// Leave the conversation on screen, wherever it has got to.
void TourEndTalk();
bool TourStopKeyPressed();   // Ctrl+Shift+V
void TourStop();

// Set a game flag that goes back to what it was when the tour ends.
void TourSetFlag(int flag, bool value);

// A prop backpack, open on screen with its items where they are put. It belongs
// to nobody, and is gone when closed or when the tour ends.
struct TourPackItem
{
	int shape;
	int frame;
	Vector2 pos;   // inside the pack
};
void TourOpenPack(Vector2 at, const std::vector<TourPackItem>& items);
bool TourPackSortButton(Vector2& spot);   // where to point; false if no pack is open
void TourClosePack();
void DrawTourPack();
// The title: a picture near the top of the screen and a line of text at
// the bottom. Load it ahead of time, as that takes a moment.
void TourLoadTitle(const std::string& picture, const std::string& text);
void TourShowTitle(float fadeSeconds);
void TourHideTitle(float fadeSeconds);
void TourClearTitle();
void DrawTourTitle();

#endif