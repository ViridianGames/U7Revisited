#include "Geist/Globals.h"
#include "Geist/Logging.h"
#include "Geist/Gui.h"
#include "Geist/GuiElements.h"
#include "Geist/ParticleSystem.h"
#include "Geist/ResourceManager.h"
#include "Geist/StateMachine.h"
#include "Geist/Primitives.h"
#include "Geist/Engine.h"
#include "Geist/ScriptingSystem.h"
#include "U7Globals.h"
#include "U7Object.h"
#include "MainState.h"
#include "rlgl.h"
#include "glad.h"
#include "U7Gump.h"
#include "U7GumpPaperdoll.h"
#include "U7GumpSpellbook.h"
#include "U7GumpMinimap.h"
#include "U7SpriteEffects.h"
#include "U7GumpStats.h"
#include "ConversationState.h"
#include "GumpManager.h"
#include "PathfindingSystem.h"
#include "PerfTelemetry.h"
#include "Ghost/GhostWindow.h"
#include "Ghost/GhostSerializer.h"
#include "NpcListWindow.h"
#include "SoundSystem.h"
#include "CombatMode.h"
#include "U7LuaFuncs.h"
#include "CombatState.h"
#include "WeatherSystem.h"
#include "GameSerializer.h"
#include "../ThirdParty/nlohmann/json.hpp"

#include <unordered_set>
#include <fstream>
#include <cctype>
#include <optional>
#include <utility>

namespace
{
	constexpr int kPoolShapeId = 893;

	void UpdatePoolAmbientSounds()
	{
		static std::unordered_set<int> poolsInRange;

		std::unordered_set<int> currentlyInRange;

		for (U7Object* obj : g_sortedVisibleObjects)
		{
			if (!obj || obj->m_ObjectType != kPoolShapeId)
			{
				continue;
			}

			float dist = Vector2Distance(
				{ obj->m_Pos.x, obj->m_Pos.z },
				{ g_camera.target.x, g_camera.target.z }
			);

			const float poolAmbientRange = g_SoundSystem->GetSpatialDefaultRange();
			if (dist <= poolAmbientRange)
			{
				currentlyInRange.insert(obj->m_ID);
				if (poolsInRange.find(obj->m_ID) == poolsInRange.end())
				{
					obj->Interact(2);
				}
			}
		}

		for (int poolId : poolsInRange)
		{
			if (currentlyInRange.find(poolId) == currentlyInRange.end())
			{
				g_SoundSystem->StopLoopingSoundEffect(poolId);
			}
		}

		poolsInRange = std::move(currentlyInRange);
	}

	// Party selector: vertical stretchbuttons left of the stats panel.
	// Stats texture is drawn at 512,200; the main box body starts ~25px in
	// (a gray tab protrudes left near the bottom). Align buttons to the box.
	constexpr float kStatsPanelX = 512.0f;
	constexpr float kStatsPanelBoxLeftInset = 25.0f;
	// +2 nudges the column slightly into the box edge for a tighter visual fit.
	constexpr float kStatsPanelBoxLeft = kStatsPanelX + kStatsPanelBoxLeftInset + 2.0f;
	constexpr float kPartyNameBtnTop = 200.0f;
	constexpr float kPartyNameBtnHeight = 12.0f; // matches Active/Inactive stretchbutton sprites
	constexpr float kPartyNameBtnMinWidth = 56.0f;
	constexpr float kPartyNameBtnMaxWidth = 88.0f;

	// Mode tabs sit one stretchbutton row above the stats panel.
	constexpr float kStatsPanelTabTop = kPartyNameBtnTop - kPartyNameBtnHeight;
	constexpr float kStatsPanelTabBoxLeft = kStatsPanelBoxLeft;
	constexpr float kStatsPanelTabBoxRight = kStatsPanelX + 133.0f;
	constexpr int kStatsPanelTabCount = 3;

	const char* StatsPanelTabLabel(MainState::StatsPanelMode mode)
	{
		switch (mode)
		{
		case MainState::StatsPanelMode::Equip: return "Equip";
		case MainState::StatsPanelMode::Stats: return "Stats";
		case MainState::StatsPanelMode::Backpack: return "Pack";
		}
		return "Stats";
	}

	Rectangle StatsPanelTabRect(int tabIndex)
	{
		const float totalW = kStatsPanelTabBoxRight - kStatsPanelTabBoxLeft;
		const float btnW = totalW / float(kStatsPanelTabCount);
		return Rectangle{
			kStatsPanelTabBoxLeft + float(tabIndex) * btnW,
			kStatsPanelTabTop,
			btnW,
			kPartyNameBtnHeight
		};
	}

	std::string PartyMemberDisplayName(int npcId)
	{
		if (!g_Player)
			return "Unknown";
		if (npcId == 0)
		{
			const std::string name = g_Player->GetPlayerName();
			return name.empty() ? "Avatar" : name;
		}
		auto it = g_NPCData.find(npcId);
		if (it != g_NPCData.end() && it->second)
			return it->second->name;
		return "Unknown";
	}

	// Fixed width for every party name stretchbutton (widest label + cap padding).
	float MeasurePartyNameColumnWidth()
	{
		if (!g_Player || !g_SmallFont)
			return kPartyNameBtnMinWidth;

		Font* font = g_SmallFont.get();
		const float fontSize = float(font->baseSize);
		const float capPad = 8.0f; // left+right stretch caps are 4px each
		float maxW = kPartyNameBtnMinWidth;
		for (int npcId : g_Player->GetPartyMemberIds())
		{
			const std::string name = PartyMemberDisplayName(npcId);
			const float textW = MeasureTextEx(*font, name.c_str(), fontSize, 1).x;
			const float btnW = textW + capPad + 4.0f;
			if (btnW > maxW)
				maxW = btnW;
		}
		if (maxW > kPartyNameBtnMaxWidth)
			maxW = kPartyNameBtnMaxWidth;
		return maxW;
	}

	// Unscaled render-space rect for party-member slot index (0 = top).
	// Right edge sits flush against the stats box body (not the bottom tab).
	Rectangle PartyNameButtonRect(int slotIndex, float columnWidth)
	{
		return Rectangle{
			kStatsPanelBoxLeft - columnWidth,
			kPartyNameBtnTop + float(slotIndex) * kPartyNameBtnHeight,
			columnWidth,
			kPartyNameBtnHeight
		};
	}

	void DrawPartyNameStretchButton(float x, float y, float width, const std::string& label, bool selected)
	{
		std::shared_ptr<Sprite> left = selected ? g_ActiveButtonL : g_InactiveButtonL;
		std::shared_ptr<Sprite> mid = selected ? g_ActiveButtonM : g_InactiveButtonM;
		std::shared_ptr<Sprite> right = selected ? g_ActiveButtonR : g_InactiveButtonR;
		if (!left || !mid || !right)
			return;

		const float leftW = left->m_sourceRect.width;
		const float rightW = right->m_sourceRect.width;
		const float height = left->m_sourceRect.height;
		const float centerW = width - leftW - rightW;
		const Color tint = selected ? WHITE : Color{ 128, 128, 128, 255 };

		left->DrawScaled(Rectangle{ x, y, leftW, height }, Vector2{ 0, 0 }, 0, tint);
		if (centerW > 0.0f)
			mid->DrawScaled(Rectangle{ x + leftW, y, centerW, height }, Vector2{ 0, 0 }, 0, tint);
		right->DrawScaled(Rectangle{ x + leftW + centerW, y, rightW, height }, Vector2{ 0, 0 }, 0, tint);

		DrawStringCentered(g_SmallFont.get(), g_SmallFont->baseSize, label,
			Vector2{ x + width * 0.5f, y + height * 0.6f },
			selected ? WHITE : Color{ 180, 180, 180, 255 });
	}

	// Exult: level = 1 + floor(log2(exp / 50)); exp < 50 → level 1.
	int LevelFromExperience(unsigned int xp)
	{
		if (xp < 50)
			return 1;
		unsigned int n = xp / 50;
		int level = 1;
		while (n > 1)
		{
			n >>= 1;
			++level;
		}
		return level;
	}

	// Right-justify a stats-panel value against the panel's inner right edge.
	constexpr float kStatsValueRight = 638.0f;

	// Stats panel art (gumps.png 219,758, 105x136, no text). Its left edge is
	// 25 pixels right of the old 133-wide crop, which was drawn at 512.
	constexpr float kStatsPanelDrawX = 537.0f;
	constexpr float kStatsPanelTop = 200.0f;
	constexpr float kStatsPanelArtHeight = 136.0f;
	// Rows 16..111 of the art are plain body; row 112 starts the bottom border
	// and the icon strip. The panel grows by repeating a body row above it.
	constexpr float kStatsPanelStretchRow = 60.0f;
	constexpr float kStatsPanelBottomStart = 112.0f;
	constexpr float kStatsLabelLeft = kStatsPanelDrawX + 5.0f;

	// Stats tab rows, top to bottom. The labels live here, in one place, so
	// they can be localized. gapBefore separates the groups.
	struct StatsRowDef
	{
		const char* label;
		float gapBefore;
	};
	enum StatsRow
	{
		kStatsRowStr, kStatsRowDex, kStatsRowInt,
		kStatsRowCombat, kStatsRowMagic,
		kStatsRowHits, kStatsRowMana, kStatsRowArmor,
		kStatsRowExp, kStatsRowLevel, kStatsRowTraining,
		kStatsRowCount
	};
	constexpr StatsRowDef kStatsRows[kStatsRowCount] = {
		{ "Strength:", 0.0f },
		{ "Dexterity:", 0.0f },
		{ "Intelligence:", 0.0f },
		{ "Combat:", 2.0f },
		{ "Magic:", 0.0f },
		{ "Hits:", 2.0f },
		{ "Mana:", 0.0f },
		{ "Armor:", 0.0f },
		{ "Exp:", 2.0f },
		{ "Level:", 0.0f },
		{ "Training:", 0.0f },
	};

	float StatsRowHeight()
	{
		return float(g_SmallFont.get()->baseSize);
	}

	// Top of a stats row: one row below the name line, plus the group gaps.
	float StatsRowY(int row)
	{
		float gaps = 0.0f;
		for (int i = 0; i <= row; ++i)
			gaps += kStatsRows[i].gapBefore;
		return 208.0f + float(row + 1) * StatsRowHeight() + gaps;
	}

	// How far the panel grows past its art. The art fits ten rows, the last
	// starting 6 pixels of gaps lower (the old layout); each extra row adds one.
	float StatsPanelExtraHeight()
	{
		const float fitsLastY = 208.0f + 10.0f * StatsRowHeight() + 6.0f;
		const float over = StatsRowY(kStatsRowCount - 1) - fitsLastY;
		return over > 0.0f ? over : 0.0f;
	}

	void DrawStatsPanelBackground()
	{
		const Texture2D& tex = *g_statsBackground.get();
		const float w = float(tex.width);
		const float extra = StatsPanelExtraHeight();
		DrawTextureRec(tex, Rectangle{ 0, 0, w, kStatsPanelBottomStart },
			Vector2{ kStatsPanelDrawX, kStatsPanelTop }, WHITE);
		if (extra > 0.0f)
		{
			DrawTexturePro(tex, Rectangle{ 0, kStatsPanelStretchRow, w, 1 },
				Rectangle{ kStatsPanelDrawX, kStatsPanelTop + kStatsPanelBottomStart, w, extra },
				Vector2{ 0, 0 }, 0, WHITE);
		}
		DrawTextureRec(tex, Rectangle{ 0, kStatsPanelBottomStart, w, kStatsPanelArtHeight - kStatsPanelBottomStart },
			Vector2{ kStatsPanelDrawX, kStatsPanelTop + kStatsPanelBottomStart + extra }, WHITE);
	}

	void DrawStatsValueRight(const std::string& text, float y)
	{
		const float fontSize = float(g_SmallFont.get()->baseSize);
		const float width = MeasureTextEx(*g_SmallFont, text.c_str(), fontSize, 1).x;
		DrawOutlinedText(g_SmallFont, text, { kStatsValueRight - width, y }, fontSize, 1, WHITE);
	}

	// Exult Stats_gump::paint status icons (gumps/statatts frames).
	enum StatAttsFrame : int
	{
		kStatAttsAsleep = 0,
		kStatAttsPoisoned = 1,
		kStatAttsCharmed = 2,
		kStatAttsHungry = 3,
		kStatAttsProtected = 4,
		kStatAttsCursed = 5,
		kStatAttsParalyzed = 6
	};

	// Exult: attsx0=29, attsy=130 relative to stats gump origin (drawn at 512,200).
	constexpr float kStatAttsBaseX = 512.0f + 29.0f;
	constexpr float kStatAttsBaseY = 200.0f + 118.0f; // bottom strip, clear of backpack

	void DrawStatAttsIcon(int frame, float& x, float y)
	{
		if (!g_statAttsIconsLoaded || frame < 0 || frame >= kStatAttsIconCount)
			return;
		const Texture2D& tex = g_statAttsIcons[frame];
		if (tex.id == 0)
			return;
		DrawTexture(tex, int(x), int(y), WHITE);
		x += float(tex.width) + 2.0f;
	}

	void DrawSelectedMemberStatusIcons(int selectedNpcId)
	{
		if (!g_statAttsIconsLoaded)
			return;

		auto npcIt = g_NPCData.find(selectedNpcId);
		if (npcIt == g_NPCData.end() || !npcIt->second)
			return;

		U7Object* obj = nullptr;
		auto objIt = g_objectList.find(npcIt->second->m_objectID);
		if (objIt != g_objectList.end())
			obj = objIt->second.get();
		if (!obj)
			return;

		const unsigned int flags = obj->m_flags;
		const int food = static_cast<int>(npcIt->second->food);
		float x = kStatAttsBaseX;
		const float y = kStatAttsBaseY + StatsPanelExtraHeight();

		if ((flags & kObjFlagAsleep) != 0)
			DrawStatAttsIcon(kStatAttsAsleep, x, y);
		if ((flags & kObjFlagPoisoned) != 0)
			DrawStatAttsIcon(kStatAttsPoisoned, x, y);
		if ((flags & kObjFlagCharmed) != 0)
			DrawStatAttsIcon(kStatAttsCharmed, x, y);
		if (food <= 9)
			DrawStatAttsIcon(kStatAttsHungry, x, y);
		if ((flags & kObjFlagProtection) != 0)
			DrawStatAttsIcon(kStatAttsProtected, x, y);
		if ((flags & kObjFlagCursed) != 0)
			DrawStatAttsIcon(kStatAttsCursed, x, y);
		if ((flags & kObjFlagParalyzed) != 0)
			DrawStatAttsIcon(kStatAttsParalyzed, x, y);
	}
}

#include <list>
#include <string>
#include <sstream>
#include <iomanip>
#include <math.h>
#include <fstream>
#include <algorithm>
#include <unordered_map>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <atomic>
#include <chrono>

#include "InputSystem.h"
#include "LoadSaveState.h"

using namespace std;

////////////////////////////////////////////////////////////////////////////////
//  MainState
////////////////////////////////////////////////////////////////////////////////

MainState::~MainState()
{
	Shutdown();
}

void MainState::Init(const string& configfile)
{
	m_Minimap = g_ResourceManager->GetTexture("Images/minimap.png");

	m_MinimapArrow = g_ResourceManager->GetTexture("Images/minimaparrow.png", false);
	GenTextureMipmaps(m_MinimapArrow);

	m_useCursor = g_ResourceManager->GetTexture("Images/usepointer.png");
	m_errorCursor = g_ResourceManager->GetTexture("Images/error.png");

	BuildDemoHelpGUI();
	BuildSandboxHelpGUI();

	m_Gui = new Gui();

	m_Gui->SetLayout(0, 0, 138, 384, g_DrawScale, Gui::GUIP_UPPERRIGHT);

	m_Gui->AddPanel(1000, 0, 0, 138, 384, Color{ 143, 128, 97, 255 });

	m_Gui->AddPanel(1002, 18, 136, 100, 8, Color{ 0, 0, 0, 255 });

	m_Gui->AddPanel(1003, 18, 136, 100, 8, Color{ 128, 255, 128, 255 });

	m_Gui->AddPanel(1004, 18, 136, 100, 8, Color{ 255, 255, 255, 255 }, false);

	m_Gui->m_InputScale = float(g_Engine->m_RenderHeight) / float(g_Engine->m_ScreenHeight);

	m_LastUpdate = 0;

	int stopper = 0;

	m_NumberOfVisibleUnits = 0;

	g_CameraMoved = true;

	m_DrawMarker = false;
	m_MarkerRadius = 1.0f;

	m_GuiMode = 0;

	m_showObjects = true;

	// Initialize debug tools window (non-modal, always visible in sandbox mode)
	m_debugToolsWindow = new GhostWindow(
		"GUI/debug_tools.ghost",
		"Data/ghost.cfg",
		g_ResourceManager.get(),
		GetScreenWidth(),
		GetScreenHeight(),
		false);  // non-modal, uses default scale 1.0f

	if (m_debugToolsWindow && m_debugToolsWindow->IsValid())
	{
		// Top of screen, 2px left of the minimap.
		int windowWidth, windowHeight;
		m_debugToolsWindow->GetSize(windowWidth, windowHeight);

		const int minimapLeft = GetScreenWidth() - int(g_minimapSize * g_DrawScale);
		const int x = minimapLeft - windowWidth - 2;
		const int y = 0;

		m_debugToolsWindow->MoveTo(x, y);
		// Will be shown/hidden based on game mode in Update()
	}
	else
	{
		Log("ERROR: Failed to load debug_tools.ghost");
		delete m_debugToolsWindow;
		m_debugToolsWindow = nullptr;
	}

	// Weather debug picker (hidden until WEATHER_BUTTON toggles it)
	m_weatherDebugWindow = new GhostWindow(
		"GUI/weather_debug.ghost",
		"Data/ghost.cfg",
		g_ResourceManager.get(),
		GetScreenWidth(),
		GetScreenHeight(),
		false);
	if (m_weatherDebugWindow && m_weatherDebugWindow->IsValid())
	{
		if (Gui* gui = m_weatherDebugWindow->GetGui())
		{
			const int sliderId = m_weatherDebugWindow->GetElementID("SLIDER_INTENSITY");
			if (sliderId != -1)
			{
				auto se = gui->GetElement(sliderId);
				if (se && se->m_Type == GUI_SCROLLBAR)
					static_cast<GuiScrollBar*>(se.get())->m_Value = 1; // Medium
			}
			const int windSliderId = m_weatherDebugWindow->GetElementID("SLIDER_WIND_SPEED");
			if (windSliderId != -1)
			{
				auto se = gui->GetElement(windSliderId);
				if (se && se->m_Type == GUI_SCROLLBAR)
					static_cast<GuiScrollBar*>(se.get())->m_Value = 0; // Off
			}
		}
		PositionWeatherDebugWindow();
		m_weatherDebugWindow->Hide();
	}
	else
	{
		Log("ERROR: Failed to load weather_debug.ghost");
		delete m_weatherDebugWindow;
		m_weatherDebugWindow = nullptr;
	}

	// Initialize NPC list window
	m_npcListWindow = new NpcListWindow(g_ResourceManager.get(), GetScreenWidth(), GetScreenHeight());
	if (!m_npcListWindow || !m_npcListWindow->IsVisible())
	{
		m_npcListWindow->Hide();  // Start hidden
	}

	SetupGame();

	// NPC walks are planned on the main thread (ProcessNpcPathQueue), with a
	// per-frame time budget. No pathfinding worker threads.
}

void MainState::OnEnter()
{
	g_lastTime = 0;
	// A game loaded from the title screen keeps the save's date and time.
	const bool loadedFromTitle = (m_gameMode == MainStateModes::MAIN_STATE_MODE_TRINSIC_DEMO && m_loadOnEntry);
	if (!loadedFromTitle)
	{
		g_minute = 0;
		g_hour = 7;
		g_scheduleTime = 2;
		g_dayOfMonth = 1;
		g_month = 1;
		g_britannianYear = 361;
		SyncBritannianDayIndexFromCalendar();
		g_seanceExpireAtMinute = -1;
		ResetUsecodeTimers();
	}

	m_heightCutoff = 16.0f; // Draw everything unless the player is inside.
	m_finderObjectIds.clear();  // Object Finder results belong to the previous session

	// Loading finishes after MainState::Init/SetupGame, so chunk membership from
	// AddObject can still carry spawn-chunk duplicates. Rebuild once on entry so
	// Avatar/NPC Update cannot run twice from a stale ghost registration.
	for (int cx = 0; cx < 192; ++cx)
		for (int cz = 0; cz < 192; ++cz)
			g_chunkObjectMap[cx][cz].clear();
	for (const auto& p : g_objectList)
	{
		if (p.second && !p.second->m_isContained)
			AssignObjectChunk(p.second.get());
	}
	// Classic U7 parks shop goods at table lift; raise them into glass cases (518).
	RestackGlassCounterDisplays();

	if (m_gameMode == MainStateModes::MAIN_STATE_MODE_TRINSIC_DEMO)
	{
		// Enable schedules and pathfinding for demo mode so NPCs behave like sandbox
		m_npcSchedulesEnabled = true;
		m_npcPathfindingEnabled = true;

		// Mark loaded NPC objects to follow schedules, except party members.
		// Fresh intro: Iolo (1), Petre (11), Finnigan (12) stay off until the cutscene
		// finishes (Iolo joins via utility_intro_script add_to_party after his talk).
		for (const auto& [id, npcData] : g_NPCData)
		{
			if (!npcData) continue;
			if (npcData->m_objectID < 0) continue;
			// Skip NPCs in player's party so they stay under player control
			if (g_Player && g_Player->NPCIDInParty(id))
				continue;
			// Intro cast — do not schedule until after the cutscene (load-from-save skips intro).
			if (!m_loadOnEntry && (id == 1 || id == 11 || id == 12))
				continue;
			auto itObj = g_objectList.find(npcData->m_objectID);
			if (itObj != g_objectList.end() && itObj->second)
			{
				itObj->second->m_followingSchedule = true;
			}
		}

		// Force MainState schedule-check to run on next Update() (enqueue pathfinding)
		g_lastScheduleTimeCheck = -1;
		if (m_loadOnEntry)
		{
			// A new-game plasma hold does not belong on the load-from-save path.
			m_newGamePlasmaUntil = 0.0;
			EndBusyFrame();
			// Load-from-save: ensure Iolo is in the party (save may already list him).
			g_Player->AddPartyMember(1);
			m_loadOnEntry = false;
			m_ranIntroScript = true;
			m_introScriptRunning = false;
			LockCameraToAvatar();
			g_allowInput = true;
			// The save was loaded over the title screen (LoadSaveState); the
			// world is already the save's.

			m_fadeState = FadeState::FADE_IN;
			m_fadeDuration = 1.0f;
			m_fadeTime = 1.0f;
			m_currentFadeAlpha = 255;
		}
		// Fresh Trinsic start: the title hands off on the red plasma. Set up the
		// intro camera and cast under that wash, wait out schedules, then fade+music.
		else
		{
			// Do NOT AddPartyMember(1) here — party follow would pull Iolo to the
			// Avatar during settle. utility_intro_script add_to_party(1) after Iolo's talk.
			g_allowInput = false;

			// Intro opening shot (matches utility_intro_script jump_camera_angle(315)).
			g_camera.target = Vector3{ 1068.0f, 0.0f, 2213.0f };
			g_cameraRotation = 315.0f * DEG2RAD;
			g_cameraDistance = 22.0f;
			LockCameraToAvatar();
			CameraUpdate(true);

			m_showUIElements = false;

			// Hide Avatar until the moongate arrival (set_npc_visibility(0, false)).
			if (g_NPCData.count(0) && g_NPCData[0] && g_NPCData[0]->m_objectID >= 0)
			{
				auto itAvatar = g_objectList.find(g_NPCData[0]->m_objectID);
				if (itAvatar != g_objectList.end() && itAvatar->second)
					itAvatar->second->m_ShouldDraw = false;
			}

			// Intro cast: keep Iolo/Petre/Finnigan schedule-off at the murder scene.
			if (g_NPCData.count(1) && g_NPCData[1] && g_NPCData[1]->m_objectID >= 0)
			{
				auto itIolo = g_objectList.find(g_NPCData[1]->m_objectID);
				if (itIolo != g_objectList.end() && itIolo->second)
				{
					itIolo->second->m_followingSchedule = false;
					itIolo->second->m_pathWaypoints.clear();
					itIolo->second->m_currentWaypointIndex = 0;
					itIolo->second->SetDest(itIolo->second->GetPos());
					itIolo->second->m_isMoving = false;
				}
			}
			if (g_NPCData.count(11) && g_NPCData[11] && g_NPCData[11]->m_objectID >= 0)
			{
				auto itPetre = g_objectList.find(g_NPCData[11]->m_objectID);
				if (itPetre != g_objectList.end() && itPetre->second)
				{
					itPetre->second->m_followingSchedule = false;
					itPetre->second->m_Angle = 2 * (PI / 2);
					itPetre->second->SetOverrideFrame(12);
					itPetre->second->PathfindToDest({ 1068.0f, 0.0f, 2215.0f });
					itPetre->second->Update();
				}
			}
			if (g_NPCData.count(12) && g_NPCData[12] && g_NPCData[12]->m_objectID >= 0)
			{
				auto itFinn = g_objectList.find(g_NPCData[12]->m_objectID);
				if (itFinn != g_objectList.end() && itFinn->second)
					itFinn->second->m_followingSchedule = false;
			}

			// Stay black until the first schedule/pathfinding burst finishes so
			// music doesn't hitch when hundreds of NPCs enqueue paths.
			m_fadeState = FadeState::FADE_NONE;
			m_currentFadeAlpha = 255;
			m_awaitingInitialScheduleSettle = true;
			m_initialScheduleQuietFrames = 0;
			m_initialScheduleTimeout = 0.0f;
		}
	}
	else
	{
		m_paused = false;
		// Sandbox playtesting uses the female Avatar (walk sheet + shape 989).
		if (g_Player)
			g_Player->SetAvatarFemale();
		g_Player->AddPartyMember(1); // Iolo
		g_Player->AddPartyMember(2); // Spark (sandbox testing)

		// SpawnMonster(14, 1044.0f, 0.0f, 2182.0f);
		// SpawnMonster(14, 1042.0f, 0.0f, 2180.0f);
		// SpawnMonster(14, 1048.0f, 0.0f, 2181.0f);
		// SpawnMonster(14, 1050.0f, 0.0f, 2183.0f);

		// Only show welcome messages on first OnEnter, not when returning from dialogs
		if (!m_hasShownWelcomeMessages)
		{
			m_hasShownWelcomeMessages = true;
			ClearConsole();
			AddConsoleString(std::string("Welcome to Ultima VII: Revisited!"));
			AddConsoleString(std::string("Press H at any time for help."));
			GiveSandboxReagentBag();
		}
	}
}

void MainState::GiveSandboxReagentBag()
{
	constexpr int kBagShape = 802;
	constexpr int kReagentShape = 842;
	constexpr int kReagentQty = 100;
	constexpr int kReagentFrames = 8; // frames 0–7: pearl through sulfurous ash

	if (!g_Player || g_NPCData.find(0) == g_NPCData.end() || !g_NPCData[0])
		return;

	NPCData* avatarNpc = g_NPCData[0].get();
	U7Object* avatar = GetObjectFromID(avatarNpc->m_objectID);
	if (!avatar)
		return;

	// Magic is the mana pool. Both copies feed a display (side panel vs stats gump).
	constexpr int kSandboxMana = 100;
	avatarNpc->magic = static_cast<unsigned char>(kSandboxMana);
	avatar->m_mana = static_cast<float>(kSandboxMana);
	g_Player->SetMagic(kSandboxMana);
	AddConsoleString("Sandbox: Avatar mana " + std::to_string(kSandboxMana));

	// A spellbook holding every spell, in the belt. Normal games start without one.
	if (avatarNpc->GetEquippedItem(EquipmentSlot::SLOT_BELT) == -1)
	{
		constexpr int kSpellbookShape = 761;
		const unsigned int bookId = GetNextID();
		U7Object* book = AddObject(kSpellbookShape, 0, static_cast<int>(bookId),
			avatar->m_Pos.x, avatar->m_Pos.y, avatar->m_Pos.z);
		if (book)
		{
			for (unsigned char& circle : book->m_spellCircles)
				circle = 0xff;
			AddObjectToContainer(static_cast<int>(bookId), avatarNpc->m_objectID);
			avatarNpc->SetEquippedItem(EquipmentSlot::SLOT_BELT, static_cast<int>(bookId));
			AddConsoleString("Sandbox: spellbook with every spell");
		}
	}

	const int backpackId = avatarNpc->GetEquippedItem(EquipmentSlot::SLOT_BACKPACK);
	U7Object* backpack = GetObjectFromID(backpackId);
	if (!backpack)
	{
		AddConsoleString("Sandbox reagents: Avatar has no backpack", RED);
		Log("GiveSandboxReagentBag: no backpack equipped on Avatar");
		return;
	}

	const unsigned int bagId = GetNextID();
	U7Object* bag = AddObject(kBagShape, 0, static_cast<int>(bagId),
		avatar->m_Pos.x, avatar->m_Pos.y, avatar->m_Pos.z);
	if (!bag)
	{
		Log("GiveSandboxReagentBag: failed to create bag");
		return;
	}
	bag->m_isContainer = true;
	AddObjectToContainer(static_cast<int>(bagId), backpackId);

	for (int frame = 0; frame < kReagentFrames; ++frame)
	{
		const unsigned int reagentId = GetNextID();
		U7Object* reagent = AddObject(kReagentShape, frame, static_cast<int>(reagentId),
			avatar->m_Pos.x, avatar->m_Pos.y, avatar->m_Pos.z);
		if (!reagent)
			continue;
		// Stack quantity lives in quality low 7 bits (shapeType 3); 100 fits.
		reagent->m_Quality = kReagentQty;
		AddObjectToContainer(static_cast<int>(reagentId), static_cast<int>(bagId));
	}

	AddConsoleString("Sandbox: reagent bag (100 of each) added to backpack");
	Log("GiveSandboxReagentBag: bag id=" + std::to_string(bagId) +
		" in backpack id=" + std::to_string(backpackId));

	// 200 gold coins for buying weapons/armor. Party gold is the coins carried.
	constexpr int kGoldTotal = 200;
	const int goldGiven = AddPartyGold(kGoldTotal);

	AddConsoleString("Sandbox: +" + std::to_string(goldGiven) + " gold coins in backpack");
	Log("GiveSandboxReagentBag: +" + std::to_string(goldGiven) +
		" gold (party now has " + std::to_string(GetPartyGold()) + ")");
}

void MainState::OnExit()
{
}

void MainState::Shutdown()
{
	// Stop background worker
	{
		{
			std::lock_guard<std::mutex> lk(m_scheduleMutex);
			m_pathfinderRunning = false;
		}
		m_scheduleCv.notify_all();
		for (auto& t : m_pathfinderThreads)
		{
			if (t.joinable()) t.join();
		}
		m_pathfinderThreads.clear();
	}

	// Clean up debug tools window
	if (m_debugToolsWindow)
	{
		delete m_debugToolsWindow;
		m_debugToolsWindow = nullptr;
	}

	if (m_weatherDebugWindow)
	{
		delete m_weatherDebugWindow;
		m_weatherDebugWindow = nullptr;
	}

	// Clean up NPC list window
	if (m_npcListWindow)
	{
		delete m_npcListWindow;
		m_npcListWindow = nullptr;
	}

	UnloadRenderTexture(g_guiRenderTarget);
	UnloadRenderTexture(g_renderTarget);
	if (g_pixelRenderTarget.id > 0)
		UnloadRenderTexture(g_pixelRenderTarget);
	if (g_meshIdTarget.id > 0)
		UnloadRenderTexture(g_meshIdTarget);
}

void MainState::UpdateTime()
{
	if (!m_paused)
	{
		float thisTime = GetTime();
		// An Tym and real-time-with-pause orders freeze the game clock.
		// Catch-up minutes would skip the pause.
		if (TimeIsStopped() || RealTimeCombatOrdersPaused())
		{
			g_lastTime = thisTime;
			return;
		}
		bool minuteAdvanced = false;
		if (thisTime - g_lastTime >= g_secsPerMinute)
		{
			g_lastTime = thisTime;
			++g_minute;
			minuteAdvanced = true;
		}

		if (g_minute >= 60)
		{
			g_minute = 0;
			AdvanceGameHour();
		}

		g_scheduleTime = g_hour / 3;

		// Exult special_light expires in game minutes (cause_light units/20).
		if (minuteAdvanced && g_spellLightRemaining > 0.f)
		{
			g_spellLightRemaining -= 1.f;
			if (g_spellLightRemaining <= 0.f)
			{
				g_spellLightRemaining = 0.f;
				if (g_Terrain)
				{
					g_Terrain->MarkDirty();
				}
			}
		}

		if (minuteAdvanced && g_WeatherSystem)
		{
			g_WeatherSystem->UpdateGameMinute();
		}
	}

	if (g_WeatherSystem && g_Player)
	{
		if (U7Object* avatar = g_Player->GetAvatarObject())
		{
			g_WeatherSystem->CheckEggDistanceCancel(avatar->m_Pos);
		}
	}

	// Same dusk/dawn windows as celestial sun path (shared GetDayNightAmount).
	const float dayAmount = GetDayNightAmount();
	g_dayNightColor = GetDayNightColorFromAmount(dayAmount);
	g_isDay = dayAmount > kDayNightIsDayThreshold;

	if (g_WeatherSystem)
	{
		g_WeatherSystem->ApplyLightingModifiers(g_dayNightColor, g_isDay);
	}

	UpdateSeanceDeadline();
}

void MainState::CalculateMouseOverUI()
{
	g_mouseOverUI = false;

	if (!m_showUIElements || m_paused)
	{
		return;
	}

	// Stats panel (right side): the old 133x136 area from 512,200, plus any rows added below.
	Rectangle statsPanelRect = { 512 * g_DrawScale, 200 * g_DrawScale, 133 * g_DrawScale, (136 + StatsPanelExtraHeight()) * g_DrawScale };

	// Equip / Stats / Backpack tabs above the panel
	Rectangle statsTabsRect = {
		kStatsPanelTabBoxLeft * g_DrawScale,
		kStatsPanelTabTop * g_DrawScale,
		(kStatsPanelTabBoxRight - kStatsPanelTabBoxLeft) * g_DrawScale,
		kPartyNameBtnHeight * g_DrawScale
	};

	// Party name stretchbuttons flush against the stats box body (not the bottom tab)
	const float partyColW = MeasurePartyNameColumnWidth();
	const int partyCount = g_Player ? int(g_Player->GetPartyMemberIds().size()) : 0;
	Rectangle partyNamesRect = {
		(kStatsPanelBoxLeft - partyColW) * g_DrawScale,
		kPartyNameBtnTop * g_DrawScale,
		partyColW * g_DrawScale,
		float(partyCount) * kPartyNameBtnHeight * g_DrawScale
	};

	// Minimap (top-right corner)
	Rectangle minimapRect = {
		g_Engine->m_ScreenWidth - (g_minimapSize * g_DrawScale),
		0,
		g_minimapSize * g_DrawScale,
		g_minimapSize * g_DrawScale
	};

	// Character panel (below minimap)
	Rectangle charPanelRect = {
		g_Engine->m_ScreenWidth - (g_minimapSize * g_DrawScale),
		g_minimapSize * g_DrawScale,
		g_minimapSize * g_DrawScale,
		100 * g_DrawScale
	};

	Vector2 mousePos = GetMousePosition();
	bool overStats = g_InputSystem->IsMouseInRegion(statsPanelRect);
	bool overStatsTabs = g_InputSystem->IsMouseInRegion(statsTabsRect);
	bool overPartyNames = partyCount > 0 && g_InputSystem->IsMouseInRegion(partyNamesRect);
	bool overMinimap = g_InputSystem->IsMouseInRegion(minimapRect);
	bool overCharPanel = g_InputSystem->IsMouseInRegion(charPanelRect);

	// Check if mouse is over debug tools window
	bool overDebugTools = false;
	if (m_debugToolsWindow && m_debugToolsWindow->IsVisible())
	{
		Rectangle debugRect = m_debugToolsWindow->GetBounds();
		overDebugTools = CheckCollisionPointRec(mousePos, debugRect);
	}

	// Check if mouse is over NPC list window
	bool overNpcList = false;
	if (m_npcListWindow && m_npcListWindow->IsVisible())
	{
		Rectangle npcListRect = m_npcListWindow->GetWindow()->GetBounds();
		overNpcList = CheckCollisionPointRec(mousePos, npcListRect);
	}

	bool overWeatherDebug = false;
	if (m_weatherDebugWindow && m_weatherDebugWindow->IsVisible())
	{
		overWeatherDebug = CheckCollisionPointRec(mousePos, m_weatherDebugWindow->GetBounds());
	}

	g_mouseOverUI = overStats || overStatsTabs || overPartyNames || overMinimap || overCharPanel
		|| overDebugTools || overNpcList || overWeatherDebug
		|| m_demoHelpScreen->m_Active || m_sandboxHelpScreen->m_Active
		|| CombatConsoleHasPointer();
}

bool CombatConsoleIsActive()
{
	if (!g_isCombatMode || g_mainState == nullptr)
	{
		return false;
	}
	if (g_mainState->m_paused)
		return false;
	// The release tour hides the UI but shows the log of a turn-based fight.
	if (g_releaseTourRunning && g_mainState->m_combatMode
		&& g_mainState->m_combatMode->GetStyle() == CombatStyle::TurnBased)
		return true;
	return g_mainState->m_showUIElements;
}

namespace
{
	void UpdateReleaseTour();
}

void MainState::UpdateInput()
{
	UpdateReleaseTour();

	m_walkArrowFrame = -1;
	if (g_Player)
		g_Player->m_steerSpeed = 0.0f;

	if (!g_allowInput)
	{
		if (IsKeyPressed(KEY_ESCAPE) && !g_Engine->m_askedToExit)
		{
			g_Engine->m_askedToExit = true;
			g_StateMachine->PushState(STATE_ASKEXITSTATE);
		}
		CancelCameraDrag();
		return;
	}

	m_handledDoubleLeftClickThisFrame = false;

	HandleEscapeKey();
	HandleDebugKeys();
	HandleGameKeys();
	HandleObjectDrag();
	HandleRightDoubleClick();
	HandleMouseHoldTimers();
	ResolveUseCursorTarget();
	HandleLeftDoubleClick();
	HandleLeftSingleClick();
	// WASD Dest is applied before UpdateMovement (facing stop). Re-assert the
	// walk flag here so same-frame Dest arrival does not idle the sprite.
	KeepAvatarWalkAnimIfSteering();
}

////////////////////////////////////////////////////////////////////////////////
// UpdateInput() sub-handlers
////////////////////////////////////////////////////////////////////////////////

void MainState::HandleEscapeKey()
{
	if (!IsKeyPressed(KEY_ESCAPE))
		return;

	// Cancel spell/key targeting first so Esc does not also close the open bag.
	if (m_objectSelectionMode)
	{
		m_pendingUseTargetId = -1;
		g_ScriptingSystem->ResumeCoroutine(m_luaFunction, {0});
		m_doingObjectSelection = false;
		m_objectSelectionMode = false;
		m_selectingGroundTile = false;
		m_deferGroundTileClick = false;
		m_luaFunction.clear();
		return;
	}

	if (IsCombatSpellTargeting())
	{
		AddCombatConsoleString("Spell targeting cancelled.", YELLOW);
		CancelCombatSpellTargeting();
		return;
	}

	if (g_isCombatMode)
	{
		LeaveCombatModeByPlayer();
		return;
	}

	if (!g_gumpManager->m_GumpList.empty())
		g_gumpManager->m_GumpList.back().get()->SetIsDead(true);
	else// if (!g_Engine->m_askedToExit)
	{
		//g_Engine->m_askedToExit = true;
		g_StateMachine->PushState(STATE_OPTIONSSTATE);
	}
}

namespace
{
	// World shells. DrawSphere only: an additive rlgl pass in this same spot
	// left the world framebuffer black.
	constexpr int kFireworkSlots = 24;        // the Patreon parade sends up nine at once
	constexpr int kFireworkSparks = 160;       // first person uses them all
	constexpr int kFireworkSparksIso = 110;
	constexpr int kSparkTrail = 5;             // past positions drawn behind each spark
	constexpr int kRocketTrail = 64;           // rocket trail points (about a second)
	constexpr float kFireworkFuseSeconds = 3.0f;

	struct FireworkSpark
	{
		Vector3 pos{ 0.0f, 0.0f, 0.0f };
		Vector3 vel{ 0.0f, 0.0f, 0.0f };
		Vector3 trail[kSparkTrail]{};
		float trailTimer = 0.0f;
		float life = 0.0f;
		float duration = 1.0f;
		Color color{ 255, 255, 255, 255 };
	};
	struct TrailPoint
	{
		Vector3 pos{ 0.0f, 0.0f, 0.0f };
		float age = 99.0f;
	};
	struct FireworkShell
	{
		bool active = false;
		bool launched = false;
		bool bursting = false;
		bool highBurst = false;
		Vector3 pos{ 0.0f, 0.0f, 0.0f };
		Vector3 vel{ 0.0f, 0.0f, 0.0f };
		Vector3 burstPos{ 0.0f, 0.0f, 0.0f };
		float fuse = 0.0f;
		float age = 0.0f;
		float riseTime = 0.7f;
		float apex = 5.0f;
		float burstAge = 0.0f;
		float burstTime = 1.0f;
		Color color{ 255, 40, 40, 255 };
		Color color2{ 255, 40, 40, 255 };
		int sparkCount = kFireworkSparksIso;
		FireworkSpark sparks[kFireworkSparks]{};
		TrailPoint trail[kRocketTrail]{};
		int trailHead = 0;
	};
	FireworkShell g_fireworkShells[kFireworkSlots]{};
	int g_fireworkColorIndex = 0;
	const Color kFireworkColors[6] = {
		{ 255, 60, 50, 255 },    // red
		{ 255, 200, 60, 255 },   // gold
		{ 80, 255, 110, 255 },   // green
		{ 70, 140, 255, 255 },   // blue
		{ 210, 90, 255, 255 },   // purple
		{ 255, 250, 240, 255 },  // white
	};
	const char* kFireworkColorNames[6] = { "Red", "Gold", "Green", "Blue", "Purple", "White" };
	constexpr int kFireworkColorCount = 6;
	Texture2D g_fireworkGlow{};

	float FireworkRand()
	{
		return static_cast<float>(GetRandomValue(0, 10000)) / 10000.0f;
	}

	// Ortho fovy is the full view height in world units. World-up is about
	// 0.82 of screen-up on the diagonal camera. Spend most of that height
	// and leave the top for the starburst.
	float FireworkIsoApex()
	{
		const float halfH = (g_camera.projection == CAMERA_ORTHOGRAPHIC)
			? std::max(6.0f, g_camera.fovy * 0.5f)
			: 8.0f;
		const float toTop = (halfH + 1.1f) / 0.82f;
		const float safe = toTop - 3.2f;
		return std::clamp(safe * 0.85f, 6.0f, 18.0f);
	}

	Vector3 FireworkGroundPoint(bool& ok)
	{
		ok = false;
		float planeY = g_camera.target.y;
		Vector3 feet = g_camera.target;
		if (g_Player)
		{
			if (U7Object* avatar = g_Player->GetAvatarObject())
			{
				planeY = avatar->m_Pos.y;
				feet = avatar->m_Pos;
				feet.y = planeY;
			}
		}

		Vector3 dir = Vector3Subtract(g_camera.target, g_camera.position);
		if (Vector3LengthSqr(dir) < 0.0001f)
		{
			dir = Vector3{ 0.0f, -1.0f, 0.0f };
		}
		dir = Vector3Normalize(dir);

		Vector3 hit = feet;
		bool hitGround = false;
		if (fabsf(dir.y) > 0.05f)
		{
			const float t = (planeY - g_camera.position.y) / dir.y;
			if (t > 0.25f && t < 120.0f)
			{
				hit = Vector3Add(g_camera.position, Vector3Scale(dir, t));
				hit.y = planeY;
				hitGround = true;
			}
		}

		// Looking level or up: the view ray never meets the stand plane.
		if (!hitGround)
		{
			Vector3 flat{ dir.x, 0.0f, dir.z };
			if (Vector3LengthSqr(flat) < 0.0001f)
			{
				flat = Vector3{ 0.0f, 0.0f, 1.0f };
			}
			flat = Vector3Normalize(flat);
			hit = Vector3Add(feet, Vector3Scale(flat, g_firstPersonEnabled ? 10.0f : 0.0f));
			hit.y = planeY;
		}

		if (!g_firstPersonEnabled)
		{
			// Sit in front of the look-at so the shell is not inside the Avatar.
			Vector3 toCam{
				g_camera.position.x - hit.x,
				0.0f,
				g_camera.position.z - hit.z
			};
			if (Vector3LengthSqr(toCam) > 0.01f)
			{
				toCam = Vector3Normalize(toCam);
				hit = Vector3Add(hit, Vector3Scale(toCam, 2.0f));
			}
		}

		if (hit.x < 1.0f || hit.z < 1.0f || hit.x >= 3071.0f || hit.z >= 3071.0f)
		{
			return hit;
		}
		hit.y = planeY + 0.05f;
		ok = true;
		return hit;
	}

	// A shell on the ground at `ground`: launches after `fuse` seconds. A color
	// index below zero takes the next color in turn.
	void PlaceFireworkAt(Vector3 ground, float fuse, int colorIndex, bool announce)
	{

		FireworkShell* slot = nullptr;
		for (FireworkShell& shell : g_fireworkShells)
		{
			if (!shell.active)
			{
				slot = &shell;
				break;
			}
		}
		if (!slot)
		{
			slot = &g_fireworkShells[0];
		}

		if (colorIndex < 0 || colorIndex >= kFireworkColorCount)
		{
			colorIndex = g_fireworkColorIndex % kFireworkColorCount;
			g_fireworkColorIndex = (g_fireworkColorIndex + 1) % kFireworkColorCount;
		}

		*slot = FireworkShell{};
		slot->active = true;
		slot->pos = ground;
		slot->fuse = fuse;
		slot->color = kFireworkColors[colorIndex];
		// One shell in four bursts in two colors.
		slot->color2 = (FireworkRand() < 0.25f)
			? kFireworkColors[(colorIndex + 2 + GetRandomValue(0, 2)) % kFireworkColorCount]
			: slot->color;
		if (announce)
			AddConsoleString(std::string(kFireworkColorNames[colorIndex]) + " firework set. Goes off in 3 seconds.");
	}

	void PlaceTestFirework()
	{
		bool ok = false;
		const Vector3 ground = FireworkGroundPoint(ok);
		if (!ok)
		{
			AddConsoleString("Firework missed the ground.");
			return;
		}
		PlaceFireworkAt(ground, kFireworkFuseSeconds, -1, true);
	}

	Color FireworkFade(Color c, float alpha)
	{
		alpha = std::clamp(alpha, 0.0f, 1.0f);
		return Color{ c.r, c.g, c.b, static_cast<unsigned char>(alpha * 255.0f) };
	}

	void UpdateTestFireworks(float dt)
	{
		if (dt < 0.0f)
			dt = 0.0f;

		for (FireworkShell& shell : g_fireworkShells)
		{
			if (!shell.active)
				continue;

			// The rocket's trail lingers after the burst.
			for (TrailPoint& point : shell.trail)
				point.age += dt;

			if (!shell.launched)
			{
				shell.fuse -= dt;
				if (shell.fuse > 0.0f)
					continue;
				shell.launched = true;
				shell.highBurst = g_firstPersonEnabled;
				shell.apex = shell.highBurst ? 32.0f : FireworkIsoApex();
				shell.riseTime = shell.highBurst ? kFireworkFirstPersonRise : std::clamp(shell.apex / 9.0f, 0.9f, 1.4f);
				shell.age = 0.0f;
				const float drift = 0.15f + 0.35f * FireworkRand();
				const float ang = FireworkRand() * 2.0f * PI;
				shell.vel = Vector3{
					std::cos(ang) * drift,
					shell.apex / shell.riseTime,
					std::sin(ang) * drift
				};
			}

			if (!shell.bursting)
			{
				shell.age += dt;
				// Slows as it climbs, like a real shell.
				const float t = std::min(shell.age / shell.riseTime, 1.0f);
				const float speed = 1.6f - 1.2f * t;
				shell.pos = Vector3Add(shell.pos, Vector3Scale(shell.vel, speed * dt));
				shell.trail[shell.trailHead] = TrailPoint{ shell.pos, 0.0f };
				shell.trailHead = (shell.trailHead + 1) % kRocketTrail;

				if (shell.age >= shell.riseTime)
				{
					shell.bursting = true;
					shell.burstPos = shell.pos;
					PlayFireworkBurstSound(shell.burstPos);
					shell.burstAge = 0.0f;
					shell.sparkCount = shell.highBurst ? kFireworkSparks : kFireworkSparksIso;
					// A sphere: every spark at nearly the same speed, all directions.
					const float burstSpeed = shell.highBurst ? 24.0f : 6.5f;
					float longest = 0.0f;
					for (int i = 0; i < shell.sparkCount; ++i)
					{
						FireworkSpark& spark = shell.sparks[i];
						// Even spread over the sphere (golden-angle spiral, jittered).
						const float k = (i + 0.5f) / shell.sparkCount;
						const float y = 1.0f - 2.0f * k;
						const float ring = std::sqrt(std::max(0.0f, 1.0f - y * y));
						const float az = i * 2.39996f + FireworkRand() * 0.3f;
						const Vector3 dir{ ring * std::cos(az), y, ring * std::sin(az) };
						spark.pos = shell.pos;
						spark.vel = Vector3Scale(dir, burstSpeed * (0.92f + 0.16f * FireworkRand()));
						for (Vector3& p : spark.trail)
							p = shell.pos;
						spark.trailTimer = 0.0f;
						spark.duration = 1.5f + 0.5f * FireworkRand();
						spark.life = spark.duration;
						spark.color = (i % 2 == 0) ? shell.color : shell.color2;
						longest = std::max(longest, spark.duration);
					}
					shell.burstTime = std::max(longest, 1.0f) + 0.05f;
				}
				continue;
			}

			shell.burstAge += dt;
			const float gravity = shell.highBurst ? 6.0f : 1.4f;
			const float drag = std::exp(-2.0f * dt);
			for (int i = 0; i < shell.sparkCount; ++i)
			{
				FireworkSpark& spark = shell.sparks[i];
				if (spark.life <= 0.0f)
					continue;
				spark.life = std::max(0.0f, spark.life - dt);
				spark.vel = Vector3Scale(spark.vel, drag);
				spark.vel.y -= gravity * dt;
				spark.pos = Vector3Add(spark.pos, Vector3Scale(spark.vel, dt));
				spark.trailTimer += dt;
				if (spark.trailTimer >= 0.035f)
				{
					spark.trailTimer = 0.0f;
					for (int t = kSparkTrail - 1; t > 0; --t)
						spark.trail[t] = spark.trail[t - 1];
					spark.trail[0] = spark.pos;
				}
			}
			if (shell.burstAge >= shell.burstTime)
				shell.active = false;
		}
	}

	// Soft glowing points, added on top of the night scene.
	void DrawTestFireworks()
	{
		bool any = false;
		for (const FireworkShell& shell : g_fireworkShells)
			any = any || shell.active;
		if (!any)
			return;

		if (g_fireworkGlow.id == 0)
		{
			Image glow = GenImageGradientRadial(64, 64, 0.0f, WHITE, BLANK);
			g_fireworkGlow = LoadTextureFromImage(glow);
			UnloadImage(glow);
			SetTextureFilter(g_fireworkGlow, TEXTURE_FILTER_BILINEAR);
		}

		rlDrawRenderBatchActive();
		rlDisableDepthMask();
		BeginBlendMode(BLEND_ADDITIVE);

		const Color kTrailColor{ 255, 190, 110, 255 };
		for (const FireworkShell& shell : g_fireworkShells)
		{
			if (!shell.active)
				continue;
			const float size = shell.highBurst ? 4.0f : 1.0f;

			if (!shell.launched)
			{
				// A small lit fuse on the ground.
				const float flicker = 0.6f + 0.4f * FireworkRand();
				DrawBillboard(g_camera, g_fireworkGlow, Vector3Add(shell.pos, { 0, 0.15f, 0 }),
					0.25f * size, FireworkFade(kTrailColor, flicker));
				continue;
			}

			// Rocket trail: a streak of points that fades and thins with age.
			constexpr float kTrailLife = 0.9f;
			for (const TrailPoint& point : shell.trail)
			{
				if (point.age >= kTrailLife)
					continue;
				const float u = 1.0f - point.age / kTrailLife;
				DrawBillboard(g_camera, g_fireworkGlow, point.pos, (0.14f + 0.26f * u) * size,
					FireworkFade(kTrailColor, 0.85f * u));
			}

			if (!shell.bursting)
			{
				DrawBillboard(g_camera, g_fireworkGlow, shell.pos, 0.55f * size, FireworkFade(kTrailColor, 0.9f));
				DrawBillboard(g_camera, g_fireworkGlow, shell.pos, 0.18f * size, WHITE);
				continue;
			}

			// The flash.
			if (shell.burstAge < 0.2f)
			{
				const float u = 1.0f - shell.burstAge / 0.2f;
				DrawBillboard(g_camera, g_fireworkGlow, shell.burstPos, 3.2f * size, FireworkFade(WHITE, 0.8f * u));
			}

			for (int i = 0; i < shell.sparkCount; ++i)
			{
				const FireworkSpark& spark = shell.sparks[i];
				if (spark.life <= 0.0f || spark.duration <= 0.0f)
					continue;
				const float u = spark.life / spark.duration;          // 1 at the burst, 0 at the end
				float alpha = std::min(1.0f, u * 2.2f);
				if (u < 0.35f)
					alpha *= 0.35f + 0.65f * FireworkRand();              // twinkle out
				// White-hot for the first moment, then the shell's color.
				const float hot = std::clamp((u - 0.88f) / 0.12f, 0.0f, 1.0f);
				const Color c{
					static_cast<unsigned char>(spark.color.r + (255 - spark.color.r) * hot),
					static_cast<unsigned char>(spark.color.g + (255 - spark.color.g) * hot),
					static_cast<unsigned char>(spark.color.b + (255 - spark.color.b) * hot),
					255 };
				for (int t = 0; t < kSparkTrail; ++t)
				{
					const float tu = 1.0f - (t + 1.0f) / (kSparkTrail + 1.0f);
					DrawBillboard(g_camera, g_fireworkGlow, spark.trail[t], 0.22f * size * tu,
						FireworkFade(c, alpha * 0.6f * tu));
				}
				DrawBillboard(g_camera, g_fireworkGlow, spark.pos, 0.5f * size, FireworkFade(c, alpha * 0.9f));
				DrawBillboard(g_camera, g_fireworkGlow, spark.pos, 0.16f * size, FireworkFade(WHITE, alpha * 0.75f));
			}
		}

		EndBlendMode();
		rlDrawRenderBatchActive();
		rlEnableDepthMask();
	}
}

void SetOffFirework()
{
	PlaceTestFirework();
}

// Each burst lights the ground below in its own colour, bright at first and
// fading as the sparks do.
int GetFireworkLights(FireworkLight* out, int maxLights)
{
	int count = 0;
	for (const FireworkShell& shell : g_fireworkShells)
	{
		if (count >= maxLights)
			break;
		if (!shell.active || !shell.bursting)
			continue;
		const float fade = 1.0f - shell.burstAge / std::max(0.1f, shell.burstTime * 0.8f);
		if (fade <= 0.0f)
			continue;
		// Mostly the shell's colour, washed a little toward white.
		auto wash = [](unsigned char c) { return static_cast<unsigned char>(c + (255 - c) * 0.35f); };
		FireworkLight& light = out[count++];
		light.x = shell.burstPos.x;
		light.z = shell.burstPos.z;
		light.color = Color{ wash(shell.color.r), wash(shell.color.g), wash(shell.color.b), 255 };
		light.strength = fade * fade;
	}
	return count;
}

// A shell at a world tile, on the ground there or `height` tiles above it.
// Release tour finale, Patreon parade finale.
void SetOffFireworkAt(int x, int z, float fuse, int colorIndex, float height)
{
	float y = 0.0f;
	if (g_pathfindingSystem)
	{
		const auto heights = g_pathfindingSystem->GetWalkableSurfaceHeights(x, z);
		if (!heights.empty())
			y = heights.front();
	}
	PlaceFireworkAt(Vector3{ x + 0.5f, y + height + 0.05f, z + 0.5f }, std::max(0.0f, fuse), colorIndex, false);
}

void UpdateFireworks(float dt)
{
	UpdateTestFireworks(dt);
}

// Light in the air, in front of everything: no depth test, as in MainState::Draw.
void DrawFireworksOverWorld()
{
	BeginWorldMode3D(g_camera);
	rlDisableDepthTest();
	DrawTestFireworks();
	rlEnableDepthTest();
	EndMode3D();
}

void ClearFireworks()
{
	for (FireworkShell& shell : g_fireworkShells)
		shell.active = false;
}


namespace
{
	struct ReleaseTour
	{
		std::vector<int> monsters;  // Removed when the tour ends
		// Put back when the tour ends.
		std::vector<int> party;
		std::map<int, Vector3> partyPos;  // by NPC id
		float heightCutoff = 16.0f;
		int cameraLock = -1;
		// First-person look being eased toward (TourFirstPersonLook).
		bool fpLooking = false;
		float fpFromYaw = 0.0f, fpFromPitch = 0.0f, fpToYaw = 0.0f, fpToPitch = 0.0f;
		float fpTime = 0.0f, fpDuration = 0.0f;
		float fpFromHeight = 0.0f, fpToHeight = 0.0f;
		float fpHeight = 3.5f;   // eye height before the tour
		unsigned int hour = 0;
		unsigned int minute = 0;
		float zoom = 0.0f;
		float rotation = 0.0f;
		int weather = 0;
		std::vector<OpenBuilding> openBuildings;
		std::string music;           // empty if none was playing
		bool musicLoops = false;
		std::map<int, bool> flags;   // game flags changed by TourSetFlag
		// The pointer glides from pointerFrom to pointerTo.
		bool pointerShown = false;
		Vector2 pointerFrom = { 0.0f, 0.0f }, pointerTo = { 0.0f, 0.0f };
		double pointerStart = 0.0, pointerSeconds = 0.0;
		bool clickPending = false;
		// The prop backpack: its window, and it and its items by object id.
		std::shared_ptr<Gump> pack;
		std::vector<int> packObjects;
		// The title, fading in or out from titleStart on.
		Texture titlePicture = {};
		Texture titleText = {};
		bool titleShown = false;
		bool titleLeaving = false;
		double titleStart = 0.0, titleSeconds = 0.0;
	};
	ReleaseTour g_releaseTour;
}

int TourSpawnMonster(int shape, int x, int z)
{
	for (size_t type = 0; type < g_monsterData.size(); ++type)
	{
		if (g_monsterData[type].m_shape != shape)
			continue;
		const auto heights = g_pathfindingSystem->GetWalkableSurfaceHeights(x, z);
		const int y = heights.empty() ? 0 : static_cast<int>(heights.front());
		const int id = g_mainState->SpawnMonster(static_cast<int>(type), x, y, z);
		if (id >= 0)
			g_releaseTour.monsters.push_back(id);
		return id;
	}
	return -1;
}

void TourStartFight(const std::vector<int>& spellIds, bool original)
{
	g_releaseTourSpells = original ? std::vector<int>{} : spellIds;
	g_releaseTourOriginalCombat = original;
	g_releaseTourFight = true;
	g_mainState->EnterCombatMode();
	if (!g_isCombatMode)
		return;
	for (int id : g_releaseTour.monsters)  // In the fight however far off they stand
	{
		g_mainState->m_combatForceEnrolledIds.insert(id);
		g_mainState->EnsureCombatParticipant(id, false);
	}
	if (!original)
		return;

	// Original combat: the Avatar opens on the nearest enemy, and the fight
	// starts at once instead of waiting for orders.
	U7Object* avatar = g_Player ? g_Player->GetAvatarObject() : nullptr;
	if (avatar && !spellIds.empty())
	{
		U7Object* nearest = nullptr;
		float best = 1e9f;
		for (int id : g_mainState->m_combatParticipants)
		{
			U7Object* unit = GetObjectFromID(id);
			if (!unit || unit->m_hp <= 0.0f || unit->IsDeathStatus() || !IsHostileCombatUnit(unit))
				continue;
			const float d = Vector3DistanceSqr(unit->m_Pos, avatar->m_Pos);
			if (d < best)
			{
				best = d;
				nearest = unit;
			}
		}
		if (nearest)
			g_mainState->IssueCombatSpellOrder(avatar, spellIds.front(), nearest);
	}
	g_mainState->BeginCombatFighting();
}

// Between the tour's fights: every party member back to full hit points
// (strength, as Restoration counts it), awake and clear of poison and
// paralysis, so the next fight starts fresh.
static void TourRestoreParty()
{
	if (!g_Player)
		return;
	for (int npcId : g_Player->GetPartyMemberIds())
	{
		U7Object* member = nullptr;
		if (npcId == 0)
			member = g_Player->GetAvatarObject();
		else if (g_NPCData.find(npcId) != g_NPCData.end() && g_NPCData[npcId])
			member = GetObjectFromID(g_NPCData[npcId]->m_objectID);
		if (!member || member->GetIsDead() || member->IsDeathStatus())
			continue;
		if ((member->m_flags & kObjFlagParalyzed) != 0)
		{
			member->m_flags &= ~kObjFlagParalyzed;
			member->AnnounceStatusFlag(kObjFlagParalyzed, false);
		}
		if ((member->m_flags & kObjFlagPoisoned) != 0)
		{
			member->m_flags &= ~kObjFlagPoisoned;
			member->StopPoisonTimer();
			member->AnnounceStatusFlag(kObjFlagPoisoned, false);
		}
		int str = (npcId == 0) ? g_Player->GetStr()
			: (member->m_NPCData ? static_cast<int>(member->m_NPCData->str) : 1);
		if (str < 1)
			str = 1;
		const bool knockedOut = member->IsKnockedOut();
		if (member->m_hp < static_cast<float>(str))
			member->m_hp = static_cast<float>(str);
		if (knockedOut)
			member->TryWakeFromHealing();
	}
}

void TourStopFight()
{
	g_releaseTourFight = false;
	g_releaseTourSpells.clear();
	g_releaseTourOriginalCombat = false;
	// Spells still running (an Energy Mist keeps striking, and sounding,
	// after the last enemy is gone) end with the fight.
	ClearSeventhCirclePending();
	TourRestoreParty();
	if (!g_isCombatMode)
		return;
	// Leaving combat puts the camera back on the Avatar.
	const Vector3 target = g_camera.target;
	g_mainState->LeaveCombatMode();
	g_cameraLockObjectId = -1;
	g_camera.target = target;
}

void TourFirstPerson(bool on, float yawDegrees, float pitchDegrees)
{
	g_releaseTour.fpLooking = false;
	if (!on)
	{
		g_firstPersonEnabled = false;
		g_firstPersonHeight = g_releaseTour.fpHeight;
		g_cameraLockObjectId = g_releaseTour.cameraLock;
		return;
	}
	// A flight still running would take the camera back off the Avatar.
	StopCameraFlight();
	LockCameraToAvatar();
	g_firstPersonEnabled = true;
	g_firstPersonYaw = yawDegrees * DEG2RAD;
	g_firstPersonPitch = std::clamp(pitchDegrees * DEG2RAD, -PI * 0.45f, PI * 0.45f);
}

void TourFirstPersonLook(float yawDegrees, float pitchDegrees, float seconds, float height)
{
	auto& t = g_releaseTour;
	t.fpFromHeight = g_firstPersonHeight;
	t.fpToHeight = height < 0.0f ? g_firstPersonHeight : std::clamp(height, 0.5f, 20.0f);
	t.fpFromYaw = g_firstPersonYaw;
	t.fpFromPitch = g_firstPersonPitch;
	t.fpToYaw = yawDegrees * DEG2RAD;
	t.fpToPitch = std::clamp(pitchDegrees * DEG2RAD, -PI * 0.45f, PI * 0.45f);
	t.fpTime = 0.0f;
	t.fpDuration = std::max(seconds, 0.001f);
	t.fpLooking = true;
}

// Eases the first-person look each frame (smooth start and stop).
static void UpdateTourFirstPersonLook()
{
	auto& t = g_releaseTour;
	if (!t.fpLooking || !g_firstPersonEnabled)
		return;
	t.fpTime += g_Engine->LastFrameInSeconds();
	const float u = std::min(t.fpTime / t.fpDuration, 1.0f);
	const float e = u * u * (3.0f - 2.0f * u);
	g_firstPersonYaw = t.fpFromYaw + (t.fpToYaw - t.fpFromYaw) * e;
	g_firstPersonPitch = t.fpFromPitch + (t.fpToPitch - t.fpFromPitch) * e;
	g_firstPersonHeight = t.fpFromHeight + (t.fpToHeight - t.fpFromHeight) * e;
	if (u >= 1.0f)
		t.fpLooking = false;
}

// The pointer is worked out from the clock, not moved each frame: MainState
// doesn't update while a conversation is on screen.
Vector2 TourPointerPosition()
{
	const auto& t = g_releaseTour;
	const double u = t.pointerSeconds > 0.0 ? std::clamp((GetTime() - t.pointerStart) / t.pointerSeconds, 0.0, 1.0) : 1.0;
	const float e = static_cast<float>(u * u * (3.0 - 2.0 * u));
	return Vector2Lerp(t.pointerFrom, t.pointerTo, e);
}

void TourShowPointer(bool show, Vector2 at)
{
	auto& t = g_releaseTour;
	t.pointerShown = show;
	t.pointerFrom = t.pointerTo = at;
	t.pointerSeconds = 0.0;
	t.clickPending = false;
}

void TourPointAt(Vector2 to, float seconds)
{
	auto& t = g_releaseTour;
	t.pointerFrom = TourPointerPosition();
	t.pointerTo = to;
	t.pointerStart = GetTime();
	t.pointerSeconds = seconds;
}

void DrawTourPointer()
{
	if (!g_releaseTourRunning || !g_releaseTour.pointerShown || !g_defaultCursor)
		return;
	DrawTextureEx(*g_defaultCursor, Vector2Scale(TourPointerPosition(), g_DrawScale), 0, g_DrawScale, WHITE);
}

void TourClick()
{
	if (g_StateMachine->GetCurrentState() == STATE_CONVERSATIONSTATE)
	{
		g_releaseTour.clickPending = true;
		return;
	}
	// On the prop backpack only its Sort button does anything.
	const auto& pack = g_releaseTour.pack;
	const auto button = pack ? pack->m_gui.GetElement(1006) : nullptr;
	if (!button)
		return;
	Rectangle rect = button->GetBounds();
	rect.x += pack->m_gui.m_Pos.x;
	rect.y += pack->m_gui.m_Pos.y;
	if (CheckCollisionPointRec(TourPointerPosition(), rect))
		pack->SortContainer();
}

bool TakeTourClick()
{
	return std::exchange(g_releaseTour.clickPending, false);
}

void TourEndTalk()
{
	if (g_StateMachine->GetCurrentState() != STATE_CONVERSATIONSTATE)
		return;
	// Its script is waiting for an answer that will never come.
	if (!g_ConversationState->m_luaFunction.empty())
		g_ScriptingSystem->CleanupCoroutine(g_ConversationState->m_luaFunction);
	g_StateMachine->PopState();
}

void TourSetFlag(int flag, bool value)
{
	g_releaseTour.flags.emplace(flag, g_ScriptingSystem->GetFlag(flag));   // the first change counts
	g_ScriptingSystem->SetFlag(flag, value);
}

void TourOpenPack(Vector2 at, const std::vector<TourPackItem>& items)
{
	TourClosePack();
	constexpr int kBackpackShape = 801;
	auto make = [](int shape, int frame) -> U7Object*
	{
		const int id = static_cast<int>(GetNextID());
		U7Object* object = AddObject(shape, frame, id, -1000.0f, 0.0f, -1000.0f);   // nowhere on the map
		if (!object)
			return nullptr;
		UnassignObjectChunk(object);
		object->m_Visible = false;
		g_releaseTour.packObjects.push_back(id);
		return object;
	};
	U7Object* pack = make(kBackpackShape, 0);
	if (!pack)
		return;
	pack->m_shouldBeSorted = false;   // opening it would tidy it up
	for (const TourPackItem& item : items)
	{
		U7Object* object = make(item.shape, item.frame);
		if (object && pack->AddObjectToInventory(object->m_ID))
			object->m_InventoryPos = item.pos;
	}

	// Kept out of the GumpManager, which would show it to the real mouse.
	auto gump = std::make_shared<Gump>();
	gump->SetContainerId(pack->m_ID);
	gump->OnEnter();
	gump->m_gui.m_Pos = at;
	g_releaseTour.pack = gump;
	g_SoundSystem->PlaySound(BuildU7SfxPath(14));   // as any container opening
}

bool TourPackSortButton(Vector2& spot)
{
	const auto& pack = g_releaseTour.pack;
	const auto button = pack ? pack->m_gui.GetElement(1006) : nullptr;
	if (!button)
		return false;
	const Rectangle rect = button->GetBounds();
	spot = { pack->m_gui.m_Pos.x + rect.x + rect.width * 0.5f, pack->m_gui.m_Pos.y + rect.y + rect.height * 0.8f };   // low, so the hand leaves the label readable
	return true;
}

void TourClosePack()
{
	g_releaseTour.pack.reset();
	for (int id : g_releaseTour.packObjects)
	{
		if (U7Object* object = GetObjectFromID(id))
		{
			object->SetIsDead(true);
			object->m_Visible = false;
		}
	}
	g_releaseTour.packObjects.clear();
}

void DrawTourPack()
{
	if (g_releaseTourRunning && g_releaseTour.pack)
		g_releaseTour.pack->Draw();
}

void TourLoadTitle(const std::string& picture, const std::string& text)
{
	TourClearTitle();
	auto& t = g_releaseTour;
	t.titlePicture = LoadTexture(picture.c_str());
	SetTextureFilter(t.titlePicture, TEXTURE_FILTER_BILINEAR);

	// The text with a dark outline and a soft shadow, to stand out against
	// anything. Made as one picture, so it all fades in together.
	const int size = GetScreenHeight() / 11;
	const int outline = std::max(2, size / 24);
	const int margin = outline * 6;
	Font font = LoadFontEx("Data/Fonts/lantern.ttf", size, nullptr, 0);
	Image fill = ImageTextEx(font, text.c_str(), static_cast<float>(size), size / 18.0f, Color{ 255, 236, 170, 255 });
	Image black = ImageTextEx(font, text.c_str(), static_cast<float>(size), size / 18.0f, BLACK);
	UnloadFont(font);

	Image image = GenImageColor(fill.width + margin * 2, fill.height + margin * 2, BLANK);
	const Rectangle all = { 0.0f, 0.0f, static_cast<float>(fill.width), static_cast<float>(fill.height) };
	auto stamp = [&](const Image& what, int dx, int dy)
	{
		ImageDraw(&image, what, all, { static_cast<float>(margin + dx), static_cast<float>(margin + dy), all.width, all.height }, WHITE);
	};
	auto stampOutline = [&](int radius)
	{
		for (int dy = -radius; dy <= radius; ++dy)
		{
			for (int dx = -radius; dx <= radius; ++dx)
			{
				if (dx * dx + dy * dy <= radius * radius)
					stamp(black, dx, dy);
			}
		}
	};
	stampOutline(outline * 2);
	ImageBlurGaussian(&image, outline * 2);
	stampOutline(outline);
	stamp(fill, 0, 0);

	t.titleText = LoadTextureFromImage(image);
	UnloadImage(image);
	UnloadImage(black);
	UnloadImage(fill);
}

void TourShowTitle(float fadeSeconds)
{
	g_releaseTour.titleShown = true;
	g_releaseTour.titleLeaving = false;
	g_releaseTour.titleStart = GetTime();
	g_releaseTour.titleSeconds = fadeSeconds;
}

void TourHideTitle(float fadeSeconds)
{
	g_releaseTour.titleLeaving = true;
	g_releaseTour.titleStart = GetTime();
	g_releaseTour.titleSeconds = fadeSeconds;
}

void TourClearTitle()
{
	auto& t = g_releaseTour;
	t.titleShown = false;
	if (t.titlePicture.id != 0)
		UnloadTexture(t.titlePicture);
	if (t.titleText.id != 0)
		UnloadTexture(t.titleText);
	t.titlePicture = {};
	t.titleText = {};
}

void DrawTourTitle()
{
	const auto& t = g_releaseTour;
	if (!g_releaseTourRunning || !t.titleShown)
		return;

	float shown = t.titleSeconds > 0.0
		? std::clamp(static_cast<float>((GetTime() - t.titleStart) / t.titleSeconds), 0.0f, 1.0f) : 1.0f;
	if (t.titleLeaving)
		shown = 1.0f - shown;
	const Color tint = Fade(WHITE, shown * shown * (3.0f - 2.0f * shown));
	const float width = static_cast<float>(GetScreenWidth());
	const float height = static_cast<float>(GetScreenHeight());

	if (t.titlePicture.id != 0)
	{
		const float scale = height * 0.36f / t.titlePicture.height;
		DrawTextureEx(t.titlePicture, { (width - t.titlePicture.width * scale) / 2.0f, height * 0.05f }, 0.0f, scale, tint);
	}
	if (t.titleText.id != 0)
		DrawTextureV(t.titleText, { floorf((width - t.titleText.width) / 2.0f), floorf(height * 0.96f - t.titleText.height) }, tint);
}

int TourEnemiesLeft()
{
	int count = 0;
	for (int id : g_mainState->m_combatParticipants)
	{
		const U7Object* unit = GetObjectFromID(id);
		if (unit && unit->m_hp > 0.0f && !unit->IsDeathStatus() && IsHostileCombatUnit(unit))
			++count;
	}
	return count;
}

////////////////////////////////////////////////////////////////////////////////
//  Release tour: scripted flythrough for recording the release video.
//  Sandbox only: Ctrl+Shift+V starts or stops it, Ctrl+Shift+K saves the
//  current shot, Ctrl+Shift+B takes the roof off the building under the mouse
//  or puts it back.
////////////////////////////////////////////////////////////////////////////////

namespace
{
	const char* kTourScript = "utility_release_tour";
	const char* kTourPath = "Data/Scripts/utility_release_tour.lua";
	const char* kTourShotsPath = "tour_shots.txt";
	const char* kTourPerfPath = "tour_telemetry.txt";  // Frame times, replaced every run


	void StartReleaseTour()
	{
		if (g_isCombatMode)
		{
			AddConsoleString("Release tour: leave combat first.", YELLOW);
			return;
		}

		// Reload the script every time, so edits show up without a restart.
		lua_State* L = g_ScriptingSystem->m_luaState;
		if (luaL_dofile(L, kTourPath) != LUA_OK)
		{
			const char* message = lua_tostring(L, -1);
			AddConsoleString(std::string("Release tour: ") + (message ? message : "could not load script"), RED);
			lua_pop(L, 1);
			return;
		}

		g_releaseTourRunning = true;
		g_releaseTourSpells.clear();
		g_releaseTour.monsters.clear();
		g_releaseTour.party = g_Player->GetPartyMemberIds();
		g_releaseTour.partyPos.clear();
		for (const auto& npc : g_NPCData)
		{
			const U7Object* object = npc.second ? GetObjectFromID(npc.second->m_objectID) : nullptr;
			if (object && npc.first < 11)  // The Avatar and everyone who can join
				g_releaseTour.partyPos[npc.first] = object->m_Pos;
		}
		g_releaseTour.heightCutoff = g_mainState->m_heightCutoff;
		g_releaseTour.cameraLock = g_cameraLockObjectId;
		g_releaseTour.fpHeight = g_firstPersonHeight;
		g_releaseTour.fpLooking = false;
		g_releaseTour.hour = g_hour;
		g_releaseTour.minute = g_minute;
		g_releaseTour.zoom = g_cameraDistance;
		g_releaseTour.rotation = g_cameraRotation;
		g_releaseTour.weather = g_WeatherSystem ? g_WeatherSystem->GetWeather() : 0;
		g_releaseTour.openBuildings = std::move(g_openBuildings);
		g_openBuildings.clear();
		g_releaseTour.flags.clear();
		TourShowPointer(false);
		g_releaseTour.music = g_SoundSystem->GetCurrentMusicName();
		g_releaseTour.musicLoops = g_SoundSystem->IsMusicLooping();

		g_mainState->m_paused = false;
		g_mainState->m_showUIElements = false;
		g_allowInput = false;

		const char* gpu = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
#ifdef DEBUG_MODE
		const char* build = "Debug";
#else
		const char* build = "Release";
#endif
		std::ostringstream header;
		header << "Ultima VII Revisited " << g_version << ", " << build << " build, "
			<< g_Engine->m_ScreenWidth << "x" << g_Engine->m_ScreenHeight << ", " << (gpu ? gpu : "unknown GPU");
		StartPerfRecording(kTourPerfPath, header.str());

		const std::string error = g_ScriptingSystem->CallScript(kTourScript, {});
		if (!error.empty())
			AddConsoleString("Release tour: " + error, RED);
	}

	void RemoveTourMonster(int id)
	{
		U7Object* monster = GetObjectFromID(id);
		if (!monster)
			return;
		UnassignObjectChunk(monster);
		monster->SetIsDead(true);
		monster->m_Visible = false;
		monster->m_ShouldDraw = false;
	}

	// Recruits leave, and everyone goes back where they were, on their feet.
	void RestoreTourParty()
	{
		const std::vector<int> current = g_Player->GetPartyMemberIds();
		for (const auto& [npcId, pos] : g_releaseTour.partyPos)
		{
			const auto& before = g_releaseTour.party;
			const bool inParty = std::find(current.begin(), current.end(), npcId) != current.end();
			const bool wasInParty = std::find(before.begin(), before.end(), npcId) != before.end();
			if (!inParty)
				continue;
			if (!wasInParty)
				g_Player->RemovePartyMember(npcId);

			U7Object* member = GetObjectFromID(g_NPCData[npcId]->m_objectID);
			if (!member)
				continue;
			if (member->IsDeathStatus())
				member->ResurrectFromDeath();
			member->m_hp = std::max(member->m_hp, GetCombatMaxHP(member));
			member->m_pathWaypoints.clear();
			member->m_pathfindingPending = false;
			member->m_isMoving = false;
			member->SetPos(pos);
			member->SetDest(pos);
		}
		g_mainState->ClearPartyFollowPaths();
	}

	void EndReleaseTour()
	{
		TourEndTalk();
		TourClosePack();
		TourClearTitle();
		TourShowPointer(false);
		for (const auto& [flag, value] : g_releaseTour.flags)
			g_ScriptingSystem->SetFlag(flag, value);
		g_releaseTour.flags.clear();
		TourStopFight();
		for (const auto& object : g_objectList)  // Whatever the Avatar summoned
		{
			if (IsAlliedSummonUnit(object.second.get()))
				g_releaseTour.monsters.push_back(object.first);
		}
		for (int id : g_releaseTour.monsters)
			RemoveTourMonster(id);
		g_releaseTour.monsters.clear();
		g_releaseTourRunning = false;
		g_releaseTourSpells.clear();
		g_SoundSystem->UnloadVoices();
		RestoreTourParty();
		g_mainState->m_heightCutoff = g_releaseTour.heightCutoff;
		g_firstPersonEnabled = false;
		g_firstPersonHeight = g_releaseTour.fpHeight;
		g_releaseTour.fpLooking = false;
		g_cameraLockObjectId = g_releaseTour.cameraLock;
		StopPerfRecording();
		g_ScriptingSystem->m_waitTimers.erase(kTourScript);
		g_ScriptingSystem->CleanupCoroutine(kTourScript);
		StopCameraFlight();
		g_openBuildings = std::move(g_releaseTour.openBuildings);
		g_releaseTour.openBuildings.clear();
		g_allRoofsOpen = false;

		// Ending on (or fading to) black: come back up from black, rather than
		// snapping to the game for a frame.
		if (g_mainState->m_fadeState == MainState::FadeState::FADE_OUT || g_mainState->m_fadeHoldBlack
			|| g_mainState->m_currentFadeAlpha > 0)
		{
			g_mainState->m_fadeHoldBlack = false;
			g_mainState->m_fadeDuration = 1.0f;
			g_mainState->m_fadeTime = 1.0f;
			g_mainState->m_currentFadeAlpha = 255;
			g_mainState->m_fadeState = MainState::FadeState::FADE_IN;
		}
		else
			g_mainState->m_fadeState = MainState::FadeState::FADE_NONE;
		g_mainState->m_showUIElements = true;
		g_allowInput = true;

		g_hour = g_releaseTour.hour;
		g_minute = g_releaseTour.minute;
		g_scheduleTime = g_hour / 3;
		g_lastTime = static_cast<float>(GetTime());
		if (g_WeatherSystem && g_WeatherSystem->GetWeather() != g_releaseTour.weather)
			g_WeatherSystem->SetWeather(g_releaseTour.weather);

		// The music that was playing before, once the weather has had its say.
		if (g_SoundSystem->GetCurrentMusicName() != g_releaseTour.music)
		{
			if (!g_SoundSystem->GetCurrentMusicName().empty())
				g_SoundSystem->StopMusic(g_SoundSystem->GetCurrentMusicName());
			if (!g_releaseTour.music.empty())
				g_SoundSystem->PlayMusic(g_releaseTour.music, -1, g_releaseTour.musicLoops);
		}

		g_cameraDistance = g_releaseTour.zoom;
		g_cameraRotation = g_releaseTour.rotation;
		LockCameraToAvatar();
		CameraUpdate(true);
	}

	// Print the current view as a line to paste into the tour script.
	void SaveTourShot()
	{
		const int angle = static_cast<int>(std::lround(g_cameraRotation * RAD2DEG)) % 360;
		std::ostringstream shot;
		shot << "fly(" << std::lround(g_camera.target.x) << ", " << std::lround(g_camera.target.z)
			<< ", " << std::lround(g_cameraDistance) << ", " << angle << ", 8)";
		std::ofstream file(kTourShotsPath, std::ios::app);
		file << shot.str() << "\n";
		AddConsoleString("Shot saved: " + shot.str(), SKYBLUE);
	}

	void ToggleRoofUnderMouse()
	{
		// Pointing at the building itself is the surest; a roof hides the floor
		// behind it, and the ground under the pointer can be well past it.
		int x = static_cast<int>(floorf(g_terrainUnderMousePointer.x));
		int z = static_cast<int>(floorf(g_terrainUnderMousePointer.z));
		if (g_objectUnderMousePointer && g_pathfindingSystem)
		{
			const int ox = static_cast<int>(floorf(g_objectUnderMousePointer->m_Pos.x));
			const int oz = static_cast<int>(floorf(g_objectUnderMousePointer->m_Pos.z));
			if (g_pathfindingSystem->GetViewGroupAt(ox, oz) >= 0)
			{
				x = ox;
				z = oz;
			}
		}

		const std::string tile = std::to_string(x) + ", " + std::to_string(z);
		if (CloseBuildingRoof(x, z))
		{
			AddConsoleString("Roof back on.", SKYBLUE);
			return;
		}
		if (!OpenBuildingRoof(x, z))
		{
			AddConsoleString("No building at " + tile + ".", YELLOW);
			return;
		}
		const std::string line = "open_roof(" + tile + ")";
		std::ofstream file(kTourShotsPath, std::ios::app);
		file << line << "\n";
		AddConsoleString("Roof off, saved: " + line, SKYBLUE);
	}

	// Called every frame, even while the tour has input blocked.
	void UpdateReleaseTour()
	{
		UpdateTourFirstPersonLook();
		// The script finished, or stopped on an error: give control back.
		if (g_releaseTourRunning && !g_ScriptingSystem->IsCoroutineActive(kTourScript))
			EndReleaseTour();

		// Recording tool: keep it out of normal games.
		if (g_mainState->m_gameMode != MainStateModes::MAIN_STATE_MODE_SANDBOX)
			return;

		const bool ctrl = IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);
		const bool shift = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
		if (!ctrl || !shift)
			return;

		if (IsKeyPressed(KEY_V))
		{
			if (g_releaseTourRunning)
				EndReleaseTour();
			else if (g_allowInput)
				StartReleaseTour();
		}
		else if (IsKeyPressed(KEY_K) && g_allowInput)
			SaveTourShot();
		else if (IsKeyPressed(KEY_B) && g_allowInput)
			ToggleRoofUnderMouse();
	}
}

bool TourStopKeyPressed()
{
	return (IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL))
		&& (IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT)) && IsKeyPressed(KEY_V);
}

void TourStop()
{
	if (g_releaseTourRunning)
		EndReleaseTour();
}

void MainState::HandleDebugKeys()
{
	// Ctrl+Shift+R: save/load round-trip check (Saves/roundtrip_report.txt).
	if ((IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL)) &&
		(IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT)) && IsKeyPressed(KEY_R))
	{
		std::string reason;
		if (!IsSaveLoadAllowed())
		{
			AddConsoleString("Saving and loading are disabled in Sandbox mode.", YELLOW);
		}
		else if (!CanSaveNow(reason))
		{
			AddConsoleString("Round-trip check: can't save right now - " + reason, YELLOW);
		}
		else
		{
			AddConsoleString("Round-trip check: saving and loading back...", WHITE);
			m_roundTripCheckPending = true;
		}
		return;
	}

	if (IsKeyPressed(KEY_F1))
		g_StateMachine->PushState(STATE_SHAPEEDITORSTATE, false);

	if (IsKeyPressed(KEY_F5))
	{
		if (g_objectUnderMousePointer &&
			(g_objectUnderMousePointer->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC ||
			 g_objectUnderMousePointer->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_MONSTER))
		{
			if (g_cameraLockObjectId == g_objectUnderMousePointer->m_ID)
				UnlockCamera();
			else
				LockCameraToObject(g_objectUnderMousePointer->m_ID);
		}
		else if (IsCameraLocked())
		{
			UnlockCamera();
		}
		else
		{
			LockCameraToAvatar();
			AddConsoleString("Camera locked to Avatar.", SKYBLUE);
		}
	}

	if (IsKeyPressed(KEY_F7) && m_gameMode == MainStateModes::MAIN_STATE_MODE_SANDBOX)
	{
		m_allowMovingStaticObjects = !m_allowMovingStaticObjects;
		AddConsoleString(m_allowMovingStaticObjects
			? "DEBUG: Hack moving ON — drag anything, drop anywhere"
			: "DEBUG: Hack moving OFF — normal drag restrictions");
	}

	if (IsKeyPressed(KEY_F4))
	{
		g_pixelated = !g_pixelated;
		AddConsoleString(g_pixelated ? "Pixelated world ON (virtual res)" : "Pixelated world OFF (native res)");
	}

	if (IsKeyPressed(KEY_F9))
	{
		g_cutawayEnabled = !g_cutawayEnabled;
		AddConsoleString(g_cutawayEnabled ? "Avatar cutaway ON" : "Avatar cutaway OFF");
	}

	if (IsKeyPressed(KEY_F6))
	{
		g_useScreenSpaceMeshOutline = !g_useScreenSpaceMeshOutline;
		AddConsoleString(g_useScreenSpaceMeshOutline
			? "Mesh outlines: screen-space (thickness×drawScale×zoom)"
			: "Mesh outlines: stencil inflate (fallback)");
	}

	// [ ] nudge screen-space outline thickness (live; artists use this to tune).
	if (IsKeyPressed(KEY_LEFT_BRACKET) || IsKeyPressed(KEY_RIGHT_BRACKET))
	{
		constexpr float kStep = 0.05f;
		constexpr float kMin = 0.25f;
		constexpr float kMax = 4.0f;
		if (IsKeyPressed(KEY_LEFT_BRACKET))
			g_meshOutlineThickness -= kStep;
		else
			g_meshOutlineThickness += kStep;
		if (g_meshOutlineThickness < kMin)
			g_meshOutlineThickness = kMin;
		if (g_meshOutlineThickness > kMax)
			g_meshOutlineThickness = kMax;
		stringstream ss;
		ss << fixed << setprecision(2) << "Outline width now " << g_meshOutlineThickness;
		AddConsoleString(ss.str());
	}

	if (IsKeyPressed(KEY_F8))
	{
		g_LuaDebug = !g_LuaDebug;
		AddConsoleString(g_LuaDebug ? "Lua debug mode ENABLED" : "Lua debug mode DISABLED");
	}

	// F2: Object Editor (Sandbox only). Shift+F2: drop a shell on the ground
	// under the camera; it launches after the fuse. F9 is the engine's
	// bounding-box toggle.
	if (IsKeyPressed(KEY_F2))
	{
		if (IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT))
			PlaceTestFirework();
		else if (m_gameMode == MainStateModes::MAIN_STATE_MODE_SANDBOX)
			g_StateMachine->PushState(STATE_OBJECTEDITORSTATE, false);
		else
			AddConsoleString("The Object Editor is only available in Sandbox mode.", YELLOW);
	}

	if (IsKeyPressed(KEY_F10))
	{
		m_showPathfindingDebug = !m_showPathfindingDebug;
		if (!m_showPathfindingDebug)
		{
			m_pathDebugNpcObjectId = -1;
			if (g_pathfindingSystem)
				g_pathfindingSystem->ClearFrozenSearchGraph();
		}
		else if (g_pathfindingSystem)
			g_pathfindingSystem->InvalidateDebugTileCache();
		AddConsoleString(m_showPathfindingDebug
			? "Pathfinding Debug ON - tiles, chunk canReach (cyan), click NPC for path / failed A*"
			: "Pathfinding Debug OFF");
	}

	if (IsKeyPressed(KEY_F11) && m_gameMode == MainStateModes::MAIN_STATE_MODE_SANDBOX)
	{
		g_showScriptedObjects = !g_showScriptedObjects;
		AddConsoleString(g_showScriptedObjects ? "Script Debug ON - highlighting objects with scripts" : "Script Debug OFF");
	}

	if (IsKeyDown(KEY_LEFT_CONTROL) && IsKeyPressed(KEY_L))
		DumpNpcScheduleStats();

	if (IsKeyDown(KEY_LEFT_CONTROL) && IsKeyPressed(KEY_G))
	{
		g_showEggs = !g_showEggs;
		AddConsoleString(g_showEggs ? "Egg display ON" : "Egg display OFF");
	}

	// Sandbox: Ctrl+O toggles the FPS / frame-time overlay.
	if (IsKeyDown(KEY_LEFT_CONTROL) && IsKeyPressed(KEY_O)
		&& m_gameMode == MainStateModes::MAIN_STATE_MODE_SANDBOX)
	{
		m_showPerfCounter = !m_showPerfCounter;
		AddConsoleString(m_showPerfCounter ? "Perf counter ON" : "Perf counter OFF");
	}

	// Object Finder: Ctrl+F opens it, F3 / Shift+F3 step through its results
	if (IsKeyDown(KEY_LEFT_CONTROL) && IsKeyPressed(KEY_F) && m_gameMode == MainStateModes::MAIN_STATE_MODE_SANDBOX)
		HandleObjectFinderButton();

	if (IsKeyPressed(KEY_F3) && !m_finderObjectIds.empty() && !g_isCombatMode && m_gameMode == MainStateModes::MAIN_STATE_MODE_SANDBOX)
		JumpToFinderResult(m_finderIndex + (IsKeyDown(KEY_LEFT_SHIFT) ? -1 : 1));

	// Temporary combat arena: open field north of Trinsic (~967, 2032).
	if (IsKeyDown(KEY_LEFT_CONTROL) && IsKeyDown(KEY_LEFT_SHIFT) && IsKeyPressed(KEY_D))
		SpawnDebugDuelingField();

	if (m_showPathfindingDebug && g_InputSystem->WasRButtonClicked())
	{
		int worldX = (int)floor(g_terrainUnderMousePointer.x);
		int worldZ = (int)floor(g_terrainUnderMousePointer.z);
		g_pathfindingSystem->DebugPrintTileInfo(worldX, worldZ);
	}
}

void MainState::HandlePartyPaperdollAndTargetKeys()
{
	if (g_releaseTourRunning)
		return;

	if (IsKeyPressed(KEY_I) && g_Player && g_gumpManager)
	{
		std::vector<int> partyMembers;
		auto addPartyMember = [&](int npcId)
		{
			const auto npcIt = g_NPCData.find(npcId);
			if (npcIt != g_NPCData.end() && npcIt->second
				&& npcIt->second->m_objectID >= 0
				&& std::find(partyMembers.begin(), partyMembers.end(), npcId) == partyMembers.end())
			{
				partyMembers.push_back(npcId);
			}
		};

		addPartyMember(0);
		for (int npcId : g_Player->GetPartyMemberIds())
			addPartyMember(npcId);

		if (partyMembers.empty())
		{
			if (g_isCombatMode)
				AddCombatConsoleString("No party character screens are available.", YELLOW);
			else
				AddConsoleString("No party character screens are available.", YELLOW);
		}
		else
		{
			int lastOpenIndex = -1;
			for (auto gumpIt = g_gumpManager->m_GumpList.rbegin();
				gumpIt != g_gumpManager->m_GumpList.rend() && lastOpenIndex < 0; ++gumpIt)
			{
				GumpPaperdoll* paperdoll = dynamic_cast<GumpPaperdoll*>(gumpIt->get());
				if (!paperdoll)
					continue;

				auto memberIt = std::find(partyMembers.begin(), partyMembers.end(), paperdoll->GetNpcId());
				if (memberIt != partyMembers.end())
					lastOpenIndex = static_cast<int>(memberIt - partyMembers.begin());
			}

			const int nextIndex = (lastOpenIndex + 1) % static_cast<int>(partyMembers.size());
			const int nextNpcId = partyMembers[static_cast<size_t>(nextIndex)];
			GumpPaperdoll* existing = FindPaperdollByNpcId(nextNpcId);
			if (existing)
			{
				auto gumpIt = std::find_if(g_gumpManager->m_GumpList.begin(),
					g_gumpManager->m_GumpList.end(), [existing](const std::shared_ptr<Gump>& gump) {
						return gump.get() == existing;
					});
				if (gumpIt != g_gumpManager->m_GumpList.end()
					&& gumpIt != g_gumpManager->m_GumpList.end() - 1)
				{
					std::shared_ptr<Gump> paperdoll = *gumpIt;
					g_gumpManager->m_GumpList.erase(gumpIt);
					g_gumpManager->m_GumpList.push_back(std::move(paperdoll));
				}
			}
			else
			{
				auto paperdoll = std::make_shared<GumpPaperdoll>();
				paperdoll->Setup(nextNpcId);
				paperdoll->OnEnter();
				g_gumpManager->AddGump(paperdoll);
			}
		}
	}

	if (!IsKeyPressed(KEY_B) || (g_gumpManager && g_gumpManager->m_draggingObject))
		return;

	U7Object* avatar = g_Player ? g_Player->GetAvatarObject() : nullptr;
	if (!avatar)
		return;

	if (IsCombatSpellTargeting())
	{
		SpellData* spell = GetSpellData(m_combatSpellTargetingSpellId);
		U7Object* caster = GetObjectFromID(m_combatSpellTargetingCasterId);
		if (!spell || !caster)
		{
			if (g_isCombatMode)
				AddCombatConsoleString("Could not select the Avatar as the spell target.", RED);
			else
				AddConsoleString("Could not select the Avatar as the spell target.", RED);
			CancelCombatSpellTargeting();
		}
		else if (spell->groundTarget)
		{
			IssueCombatGroundSpellOrder(caster, m_combatSpellTargetingSpellId,
				static_cast<int>(std::floor(avatar->m_Pos.x)),
				static_cast<int>(std::floor(avatar->m_Pos.z)), avatar->m_Pos.y);
			CancelCombatSpellTargeting();
		}
		else
		{
			IssueCombatSpellOrder(caster, m_combatSpellTargetingSpellId, avatar);
			CancelCombatSpellTargeting();
		}
		return;
	}

	if (m_objectSelectionMode)
	{
		if (m_selectingGroundTile)
			CommitTileSelection(avatar);
		else
			CommitUseCursorTarget(static_cast<int>(avatar->m_ID));
	}
}

void MainState::HandleGameKeys()
{
	HandlePartyPaperdollAndTargetKeys();

	if (IsKeyPressed(KEY_KP_ENTER))
	{
		AdvanceGameHour();
	}

	if (IsKeyPressed(KEY_SPACE))
	{
		// In combat, Space is owned by the active combat style; otherwise it pauses simulation.
		if (g_isCombatMode && m_combatMode)
			m_combatMode->HandleInput(*this);
		else if (!g_isCombatMode)
			m_paused = !m_paused;
	}

	if (IsKeyPressed(KEY_C))
	{
		if (g_isCombatMode)
			LeaveCombatModeByPlayer();
		else if (kCombatStateEnabled)
			EnterCombatMode();
	}

	if (g_isCombatMode)
		HandleCombatOrderKeys();

	// While combat orders are paused, H/A are Hold/Automatic (see HandleCombatOrderKeys).
	if (IsKeyPressed(KEY_H) && !IsCombatOrdersPaused())
	{
		if (m_gameMode == MainStateModes::MAIN_STATE_MODE_TRINSIC_DEMO)
		{
			m_demoHelpScreen->m_Active = true;
		}
		else
		{
			m_sandboxHelpScreen->m_Active = true;
		}
	}

	// Skip to next hour (Sandbox mode only)
	if (IsKeyPressed(KEY_RIGHT) && m_gameMode == MainStateModes::MAIN_STATE_MODE_SANDBOX)
	{
		AdvanceGameHour();
		g_minute = 0;
		AddConsoleString("Time skipped to " + std::to_string(g_hour) + ":00 (day "
			+ std::to_string(g_dayOfMonth) + "/" + std::to_string(g_month) + ")");
	}

	// Weather 10.2: cycle sky orrery 0..9 — Ctrl+7/8 snap; Ctrl+Shift+7/8 animated 3s (Phase F).
	if (m_gameMode == MainStateModes::MAIN_STATE_MODE_SANDBOX
		&& g_WeatherSystem
		&& IsKeyDown(KEY_LEFT_CONTROL)
		&& (IsKeyPressed(KEY_SEVEN) || IsKeyPressed(KEY_EIGHT)))
	{
		int state = g_WeatherSystem->GetOrreryState();
		if (IsKeyPressed(KEY_SEVEN))
		{
			state = (state + 9) % 10;
		}
		else
		{
			state = (state + 1) % 10;
		}
		const bool animated = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
		if (animated)
		{
			g_WeatherSystem->SetOrreryStateAnimated(state, 3.0f);
			AddConsoleString("Orrery sky state " + std::to_string(state) + "/9 (animated 3s)");
		}
		else
		{
			g_WeatherSystem->SetOrreryState(state);
			AddConsoleString("Orrery sky state " + std::to_string(state) + "/9 (debug)");
		}
	}

	// Weather 10.4 closeout sandbox (audited free of MainState/U7Globals gameplay binds):
	// Ctrl+Shift+T sun trail; +Y moon trail; +U/I/O meteor rate (halve/double/reset).
	// Avoids Ctrl+P camera, orrery 7/8, and unmodified -/ = time speed.
	if (m_gameMode == MainStateModes::MAIN_STATE_MODE_SANDBOX
		&& g_WeatherSystem
		&& IsKeyDown(KEY_LEFT_CONTROL)
		&& (IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT)))
	{
		if (IsKeyPressed(KEY_T))
		{
			g_WeatherSystem->ToggleDrawCelestialPathTrail();
			AddConsoleString(g_WeatherSystem->GetDrawCelestialPathTrail()
				? "Celestial path trail ON (30-min sun markers)"
				: "Celestial path trail OFF");
		}
		if (IsKeyPressed(KEY_Y))
		{
			g_WeatherSystem->ToggleDrawMoonPathTrail();
			AddConsoleString(g_WeatherSystem->GetDrawMoonPathTrail()
				? "Moon path trail ON (30-min + fine midnight/skirts/below)"
				: "Moon path trail OFF");
		}
		if (IsKeyPressed(KEY_U))
		{
			const float s = g_WeatherSystem->GetShootingStarRateScale() * 0.5f;
			g_WeatherSystem->SetShootingStarRateScale(s);
			AddConsoleString("Shooting-star rate scale " + std::to_string(s));
		}
		if (IsKeyPressed(KEY_I))
		{
			const float s = g_WeatherSystem->GetShootingStarRateScale() * 2.0f;
			g_WeatherSystem->SetShootingStarRateScale(s);
			AddConsoleString("Shooting-star rate scale " + std::to_string(s));
		}
		if (IsKeyPressed(KEY_O))
		{
			g_WeatherSystem->SetShootingStarRateScale(1.0f);
			AddConsoleString("Shooting-star rate scale 1.0 (reset)");
		}
	}

	if (IsKeyPressed(KEY_PAGE_UP) && m_gameMode == MainStateModes::MAIN_STATE_MODE_SANDBOX)
	{
		if (m_heightCutoff == 0.0f)
		{
			m_showObjects = true;
			m_heightCutoff = 4.0f;
			AddConsoleString("Viewing First Floor");
		}
		else if (m_heightCutoff == 4.0f)
		{
			m_heightCutoff = 10.0f;
			AddConsoleString("Viewing Second Floor");
		}
		else if (m_heightCutoff == 10.0f)
		{
			m_heightCutoff = 16.0f;
			AddConsoleString("Viewing Third Floor");
		}
	}

	if (IsKeyPressed(KEY_PAGE_DOWN) && m_gameMode == MainStateModes::MAIN_STATE_MODE_SANDBOX)
	{
		if (m_heightCutoff == 16.0f)
		{
			m_heightCutoff = 10.0f;
			AddConsoleString("Viewing Second Floor");
		}
		else if (m_heightCutoff == 10.0f)
		{
			m_heightCutoff = 4.0f;
			AddConsoleString("Viewing First Floor");
		}
		else if (m_heightCutoff == 4.0f)
		{
			m_heightCutoff = 0.0f;
			m_showObjects = false;
			AddConsoleString("Viewing Ground");
		}
	}

	if (IsKeyPressed(KEY_KP_SUBTRACT) || IsKeyPressed(KEY_MINUS))
	{
		g_secsPerMinute -= 0.1f;
		if (g_secsPerMinute < 0.1f)
			g_secsPerMinute = 0.1f;
		else
			AddConsoleString("Time Speed: " + to_string(g_secsPerMinute) + " seconds per minute");
	}

	if (IsKeyPressed(KEY_KP_ADD) || IsKeyPressed(KEY_EQUAL))
	{
		g_secsPerMinute += 0.1f;
		if (g_secsPerMinute > 5.0f)
			g_secsPerMinute = 5.0f;
		else
			AddConsoleString("Time Speed: " + to_string(g_secsPerMinute) + " seconds per minute");
	}
}

// What can be picked up and dragged in the world without hack moving, as in
// U7 and Exult: things with a weight (WGTVOL), and dead bodies. Not living
// NPCs, scenery, fixtures such as doors, or eggs.
static bool CanDragInWorld(const U7Object* obj)
{
	if (!obj)
		return false;
	switch (obj->m_UnitType)
	{
		case U7Object::UnitTypes::UNIT_TYPE_NPC:
		case U7Object::UnitTypes::UNIT_TYPE_MONSTER:
			return obj->IsDeathStatus();
		case U7Object::UnitTypes::UNIT_TYPE_STATIC:
		case U7Object::UnitTypes::UNIT_TYPE_EGG:
			return false;
		default:
			break;
	}
	const int shape = obj->m_ObjectType;
	return shape >= 0 && shape < 1024 && g_isObjectMoveable[shape] != 0;
}

static void StoreDraggedObjectInAvatarBackpack()
{
	if (!IsKeyPressed(KEY_B) || !g_gumpManager || !g_gumpManager->m_draggingObject)
		return;

	U7Object* object = GetObjectFromID(g_gumpManager->m_draggedObjectId);
	U7Object* avatar = g_Player ? g_Player->GetAvatarObject() : nullptr;
	if (!object || !avatar)
	{
		AddConsoleString("Could not store the held item.", RED);
		return;
	}

	const auto npcIt = g_NPCData.find(avatar->m_NPCID);
	const int backpackId = (npcIt != g_NPCData.end() && npcIt->second)
		? npcIt->second->GetEquippedItem(EquipmentSlot::SLOT_BACKPACK)
		: -1;
	U7Object* backpack = backpackId >= 0 ? GetObjectFromID(backpackId) : nullptr;
	if (!backpack)
	{
		AddConsoleString("Avatar has no backpack equipped.", RED);
		return;
	}

	std::unordered_set<int> visitedContainers;
	for (U7Object* container = backpack;
		container && visitedContainers.insert(container->m_ID).second;
		container = GetObjectFromID(container->m_containingObjectId))
	{
		if (container == object)
		{
			AddConsoleString("That would create a circular container.", RED);
			return;
		}
	}

	if (object->GetWeight() > avatar->GetRemainingCarryCapacity())
	{
		AddConsoleString("Too heavy!", RED);
		return;
	}

	if (!backpack->AddObjectToInventory(object->m_ID))
	{
		AddConsoleString("Could not put that item in the Avatar's backpack.", RED);
		return;
	}

	if (object->m_shapeData && object->m_shapeData->GetShape() == 641 && object->m_Quality == 253)
		g_ScriptingSystem->SetFlag(60, 1);

	AddConsoleString("Added " + GetObjectDisplayName(object) + " to the Avatar's backpack.", WHITE);
	g_SoundSystem->PlaySound(BuildU7SfxPath(74));
	g_gumpManager->m_draggingObject = false;
	g_gumpManager->m_draggedObjectId = -1;
	g_gumpManager->m_sourceGump = nullptr;
}

void MainState::HandleObjectDrag()
{
	StoreDraggedObjectInAvatarBackpack();

	if (!g_InputSystem->IsLButtonDown())
	{
		m_dragStart = { 0, 0 };
		m_pendingDragObjectId = -1;
		m_worldDragPressIgnored = false;
		return;
	}

	if (g_gumpManager->m_draggingObject || g_gumpManager->IsAnyGumpBeingDragged())
		return;

	// Only the object under the cursor on the press frame can be dragged.
	// Pressing empty space / UI / a gump and then sweeping onto a world object
	// must not pick that object up.
	if (m_pendingDragObjectId == -1 && !m_worldDragPressIgnored)
	{
		if (!g_InputSystem->IsLButtonJustDown())
			return;

		if (g_objectUnderMousePointer == nullptr || g_gumpManager->m_isMouseOverGump || g_mouseOverUI)
		{
			m_worldDragPressIgnored = true;
			return;
		}

		// Always sync Shape Editor selection on press — including statics.
		// (Drag permission for statics is separate and still gated by F7.)
		if (g_objectUnderMousePointer->m_shapeData)
		{
			g_selectedShape = g_objectUnderMousePointer->m_shapeData->m_shape;
			g_selectedFrame = g_objectUnderMousePointer->m_shapeData->m_frame;
		}

		if (!HackMoveEnabled() && !CanDragInWorld(g_objectUnderMousePointer))
		{
			m_worldDragPressIgnored = true;
			return;
		}

		m_pendingDragObjectId = g_objectUnderMousePointer->m_ID;
		m_dragStart = GetMousePosition();
		return;
	}

	if (m_pendingDragObjectId == -1)
		return;

	if (Vector2DistanceSqr(m_dragStart, GetMousePosition()) <= 4 * g_DrawScale)
		return;

	U7Object* object = GetObjectFromID(m_pendingDragObjectId);
	m_pendingDragObjectId = -1;
	if (object == nullptr)
		return;

	g_gumpManager->m_draggedObjectId = object->m_ID;
	g_gumpManager->m_draggingObject = true;
	g_gumpManager->m_dropValid = true;
	g_gumpManager->m_sourceGump = nullptr;
	g_gumpManager->m_sourceSlotIndex = -1;
	g_gumpManager->m_draggedObjectOriginalPos = object->m_Pos;
	g_gumpManager->m_draggedObjectOriginalDest = object->m_Dest;
	object->m_isContained = true;
	Log("Removed object " + std::to_string(object->m_ID) + " from world on drag start");
	g_gumpManager->CloseGumpForObject(object->m_ID);
}

void MainState::HandleRightDoubleClick()
{
	if (!g_InputSystem->WasRButtonDoubleClicked())
		return;

	if (g_objectUnderMousePointer != nullptr)
	{
		// Pathfind onto standable tops (crates, stairs, floors). Skip only true interactables
		// that should not be "walk onto" targets (doors, talkers, scripted use).
		if (g_objectUnderMousePointer->m_objectData && g_objectUnderMousePointer->m_objectData->m_isDoor)
			return;
		if (g_objectUnderMousePointer->m_hasConversationTree)
			return;
		if (g_objectUnderMousePointer->m_shapeData &&
		    g_objectUnderMousePointer->m_shapeData->m_luaScript != "default" &&
		    !PathfindingSystem::IsStandableObjectTop(g_objectUnderMousePointer))
			return;

		const int objTileX = (int)floor(g_objectUnderMousePointer->m_Pos.x);
		const int objTileZ = (int)floor(g_objectUnderMousePointer->m_Pos.z);

		float surfaceY = g_objectUnderMousePointer->m_Pos.y;
		if (PathfindingSystem::IsStandableObjectTop(g_objectUnderMousePointer))
			surfaceY = PathfindingSystem::GetObjectSurfaceY(g_objectUnderMousePointer);
		else if (g_objectUnderMousePointer->m_objectData)
			surfaceY += g_objectUnderMousePointer->m_objectData->m_height;

		if (g_pathfindingSystem)
		{
			auto heights = g_pathfindingSystem->GetWalkableSurfaceHeights(objTileX, objTileZ);
			// Prefer the standable height nearest the object's top.
			if (!heights.empty())
			{
				float best = heights[0];
				float bestD = fabsf(best - surfaceY);
				for (float h : heights)
				{
					const float d = fabsf(h - surfaceY);
					if (d < bestD) { bestD = d; best = h; }
				}
				surfaceY = best;
			}
		}

		U7Object* avatar = g_objectList[g_NPCData[0]->m_objectID].get();
		if (avatar)
		{
			avatar->ClearPendingUsecode(); // cancel walk-to-use
			avatar->PathfindToDest({ objTileX + 0.5f, surfaceY, objTileZ + 0.5f });
			SetWalkTarget(avatar);
			// Party stays on formation follow (MaybeUpdatePartyFollowing), not their own click-paths.
			ClearPartyFollowPaths();
		}
	}
	else if (!g_mouseOverUI && !g_gumpManager->m_isMouseOverGump)
	{
		int worldX = (int)floor(g_terrainUnderMousePointer.x);
		int worldZ = (int)floor(g_terrainUnderMousePointer.z);

		float goalY = 0.0f;
		if (g_pathfindingSystem)
		{
			auto heights = g_pathfindingSystem->GetWalkableSurfaceHeights(worldX, worldZ);
			U7Object* av = g_objectList[g_NPCData[0]->m_objectID].get();
			const float prefer = av ? av->m_Pos.y : 0.0f;
			if (!heights.empty())
			{
				goalY = heights[0];
				float bestD = fabsf(goalY - prefer);
				for (float h : heights)
				{
					const float d = fabsf(h - prefer);
					if (d < bestD) { bestD = d; goalY = h; }
				}
			}
		}

		U7Object* avatar = g_objectList[g_NPCData[0]->m_objectID].get();
		avatar->ClearPendingUsecode(); // cancel walk-to-use
		avatar->PathfindToDest({ worldX + 0.5f, goalY, worldZ + 0.5f });
		SetWalkTarget(avatar);
		// Followers trail the Avatar via formation steering while he pathfinds.
		ClearPartyFollowPaths();

		if (worldX >= 0 && worldX < 3072 && worldZ >= 0 && worldZ < 3072)
		{
			unsigned short shapeframe = g_World[worldZ][worldX];
			int shapeID = shapeframe & 0x3ff;
			int frameID = (shapeframe >> 10) & 0x3f;
			string terrainName = g_pathfindingSystem->GetTerrainName(shapeID);
			// AddConsoleString("=== " + terrainName + " (" + to_string(worldX) + ", " + to_string(worldZ) + ") ===", SKYBLUE);
			// AddConsoleString("  Shape ID: " + to_string(shapeID) + ", Frame: " + to_string(frameID), WHITE);
			// AddConsoleString("  Movement Cost: " + to_string(g_pathfindingSystem->GetMovementCost(worldX, worldZ)), GREEN);
			// AddConsoleString("  Walkable: YES", GREEN);
		}
	}
}

// The original's three walking speeds, in tiles a second, for its short, medium
// and long arrows: 400, 200 and 100 ms a tile. The keys and double-right-click
// walk at the last.
static constexpr float kSteerSpeeds[3] = { 2.5f, 5.0f, 10.0f };

// Remembers where the walk just planned ends. No way there: no marker.
void MainState::SetWalkTarget(const U7Object* avatar)
{
	m_walkTargetShown = !avatar->m_pathWaypoints.empty();
	if (m_walkTargetShown)
		m_walkTarget = avatar->m_pathWaypoints.back();
}

// While a double-right-click walk goes on, it is as fast as the long arrow and the
// keys. It ends when the Avatar gets there or does something else.
void MainState::UpdateWalkTarget()
{
	if (!m_walkTargetShown)
		return;

	// Any other move drops the path or replaces it with one that ends elsewhere.
	const U7Object* avatar = g_Player ? g_Player->GetAvatarObject() : nullptr;
	if (!avatar || g_isCombatMode || avatar->m_pathWaypoints.empty()
		|| Vector3Distance(avatar->m_pathWaypoints.back(), m_walkTarget) > 0.1f)
	{
		m_walkTargetShown = false;
		return;
	}
	g_Player->m_steerSpeed = kSteerSpeeds[2];
}

void MainState::HandleMouseHoldTimers()
{
	double now = GetTime();

	if (g_InputSystem->IsRButtonDown() && !g_mouseOverUI && !g_gumpManager->m_isMouseOverGump)
	{
		if (m_rightMouseHoldStart == 0.0f)
			m_rightMouseHoldStart = (float)now;
		else if (!m_rightMouseHeld && (now - m_rightMouseHoldStart) >= m_rightMouseHoldThreshold)
			m_rightMouseHeld = true;
	}
	else
	{
		m_rightMouseHoldStart = 0.0f;
		m_rightMouseHeld = false;
	}

	if (g_InputSystem->IsLButtonDown() && !g_mouseOverUI && !g_gumpManager->m_isMouseOverGump)
	{
		if (m_leftMouseHoldStart == 0.0f)
			m_leftMouseHoldStart = (float)now;
		else if (!m_leftMouseHeld && (now - m_leftMouseHoldStart) >= m_leftMouseHoldThreshold)
			m_leftMouseHeld = true;
	}
	else
	{
		m_leftMouseHoldStart = 0.0f;
		m_leftMouseHeld = false;
	}

	HandleRightMouseHoldMovement();
	HandleCameraDrag();
}

// Which way the pointer lies from the Avatar, along the ground. The length is the
// distance in tiles; zero when the pointer gives no direction.
static Vector3 GroundOffsetToPointer(const U7Object* avatar)
{
	const Ray ray = GetMouseRay(GetWorldPickScreenPosition(), g_camera);

	// First person: the view starts at the Avatar, so the way the pointer looks is
	// the way to go. It is often above the horizon, where there is no ground to hit.
	if (g_firstPersonEnabled)
	{
		const Vector3 flat = { ray.direction.x, 0.0f, ray.direction.z };
		if (Vector3Length(flat) < 0.0001f)
			return { 0.0f, 0.0f, 0.0f };
		constexpr float kFirstPersonDistance = 10.0f;
		return Vector3Scale(Vector3Normalize(flat), kFirstPersonDistance);
	}

	// Measure at the height of the Avatar's feet. g_terrainUnderMousePointer is on
	// the ground floor, which upstairs lies well away from what the pointer is over.
	const Vector3 feet = avatar->m_Pos;
	if (fabsf(ray.direction.y) < 0.0001f)
		return { 0.0f, 0.0f, 0.0f };
	const float t = (feet.y - ray.position.y) / ray.direction.y;
	if (t < 0.0f)
		return { 0.0f, 0.0f, 0.0f };

	const Vector3 hit = Vector3Add(ray.position, Vector3Scale(ray.direction, t));
	return { hit.x - feet.x, 0.0f, hit.z - feet.z };
}

// The original's green arrow for walking toward the pointer, which is at its tip:
// one of eight directions on screen, in one of three lengths (0-2).
static int WalkArrowFrame(const U7Object* avatar, int length)
{
	// First person: always onward, into the view.
	int direction = 0;
	if (!g_firstPersonEnabled)
	{
		const Vector2 from = GetWorldToScreen(avatar->m_Pos, g_camera);
		const Vector2 to = GetWorldPickScreenPosition();
		const float turn = atan2f(to.x - from.x, from.y - to.y) / (2.0f * PI);  // clockwise from up
		direction = static_cast<int>(roundf(turn * 8.0f)) & 7;
	}

	return kPointerGreenArrows + length * 8 + direction;
}

void MainState::HandleRightMouseHoldMovement()
{
	if (!m_rightMouseHeld || g_mouseOverUI || g_gumpManager->m_isMouseOverGump || !IsCameraLockedToAvatar())
		return;

	U7Object* avatar = g_Player ? g_Player->GetAvatarObject() : nullptr;
	if (!avatar)
		return;

	const Vector3 toMouse = GroundOffsetToPointer(avatar);
	float dist = Vector3Length(toMouse);

	const float DEADZONE = 0.25f;
	if (!g_isCombatMode && dist > DEADZONE)
	{
		Vector3 dir = Vector3Normalize(toMouse);

		const float MAX_EFFECT_DISTANCE = 10.0f;
		// The farther the pointer, the longer the arrow and the faster the walk,
		// with the original's steps.
		const float reach = dist / MAX_EFFECT_DISTANCE;
		const int step = (reach < 0.4f) ? 0 : (reach < 0.8f) ? 1 : 2;
		m_walkArrowFrame = WalkArrowFrame(avatar, step);

		if (g_Player)
			g_Player->m_steerSpeed = kSteerSpeeds[step];

		// Look-ahead Dest, but not past the pointer; UpdateMovement rate-limits.
		const float lookAhead = std::min(1.0f, dist);
		Vector3 desired = Vector3Add(avatar->GetPos(), Vector3Scale(dir, lookAhead));
		desired.x = std::fmax(0.0f, std::fmin(3072.0f, desired.x));
		desired.z = std::fmax(0.0f, std::fmin(3072.0f, desired.z));
		// Horizontal intent — TryMove/ValidateMove choose climb surfaces.
		desired.y = avatar->GetPos().y;

		if (g_Player)
			g_Player->TryMove(desired);
		else
			avatar->SetDest(desired);

		if (Vector3Length(dir) > 0.0001f)
		{
			Vector3 flatDir = Vector3Normalize(dir);
			avatar->m_Direction = flatDir;
		}
	}
}

// Turns the camera while the player drags with the middle button, or with left
// and right held together.
void MainState::HandleCameraDrag()
{
	const bool middleDrag = IsMiddleButtonCameraDrag();

	// Left+right is third-person only, with the camera on the Avatar.
	const bool leftRightDrag = m_leftMouseHeld && m_rightMouseHeld && !g_firstPersonEnabled
		&& !g_mouseOverUI && !g_gumpManager->m_isMouseOverGump && IsCameraLockedToAvatar();

	if (middleDrag || leftRightDrag)
	{
		if (!m_cameraDragging)
			StartCameraDrag();
		UpdateCameraDrag();
	}
	else if (m_cameraDragging)
	{
		EndCameraDrag();
	}
}

// True while the middle button is held after being pressed over the world and
// moved a few pixels, so a stray press does not disturb the camera.
bool MainState::IsMiddleButtonCameraDrag()
{
	// First-person mouse look already turns with every mouse move.
	if (!g_InputSystem->IsMButtonDown() || g_firstPersonMouseLookActive)
	{
		m_middlePressInWorld = false;
		m_middleDragged = false;
		return false;
	}

	if (g_InputSystem->IsMButtonJustDown())
	{
		m_middlePressPos = GetMousePosition();
		m_middlePressInWorld = !g_mouseOverUI && !g_gumpManager->m_isMouseOverGump;
		m_middleDragged = false;
	}

	constexpr float kDragPixels = 4.0f;
	if (m_middlePressInWorld && Vector2Distance(m_middlePressPos, GetMousePosition()) >= kDragPixels)
		m_middleDragged = true;
	return m_middleDragged;
}

// Input stopped, or another screen is about to open: give the pointer back, and
// do not carry on until the button is pressed again.
void MainState::CancelCameraDrag()
{
	m_middlePressInWorld = false;
	m_middleDragged = false;
	if (m_cameraDragging)
		EndCameraDrag();
}

bool MainState::IsUseCursorContainer(const U7Object* object) const
{
	if (!object || object->IsDeathStatus())
		return false;
	if (object->m_objectData && object->m_objectData->m_isDoor)
		return false;

	const auto unitType = object->m_UnitType;
	if (unitType == U7Object::UnitTypes::UNIT_TYPE_NPC
		|| unitType == U7Object::UnitTypes::UNIT_TYPE_MONSTER)
		return false;

	if (object->m_isContainer)
		return true;

	// Equipped backpack. The paperdoll opens this slot on a double-click.
	return object->m_shapeData && object->m_shapeData->m_shape == 801;
}

U7Object* MainState::ObjectUnderUseCursor(bool& fromEmbeddedPaperdoll)
{
	fromEmbeddedPaperdoll = false;

	if (g_gumpManager && g_gumpManager->m_isMouseOverGump && g_gumpManager->m_gumpUnderMouse)
		return g_gumpManager->m_gumpUnderMouse->GetObjectUnderMousePointer();

	// Stats-panel Equip doll is not in the gump list. Its backpack slot still
	// has to open while the green use cursor is up.
	if (m_statsPanelMode == StatsPanelMode::Equip && m_statsPanelPaperdoll
		&& m_statsPanelPaperdoll->IsInteractiveTopmost())
	{
		fromEmbeddedPaperdoll = true;
		return m_statsPanelPaperdoll->GetObjectUnderMousePointer();
	}

	if (!g_gumpManager || !g_gumpManager->m_isMouseOverGump)
		return g_objectUnderMousePointer;
	return nullptr;
}

static float SurfaceNear(int tx, int tz, float preferredY)
{
	if (!g_pathfindingSystem)
		return preferredY;
	const std::vector<float> heights = g_pathfindingSystem->GetWalkableSurfaceHeights(tx, tz);
	if (heights.empty())
		return preferredY;

	float best = heights[0];
	float bestDiff = fabsf(best - preferredY);
	for (float h : heights)
	{
		const float d = fabsf(h - preferredY);
		if (d < bestDiff)
		{
			bestDiff = d;
			best = h;
		}
	}
	return best;
}

// Tile a ground spell will use. A creature click uses that creature's feet.
// Any other click, including empty ground, uses the cell under the cursor.
static bool GroundSpellTileFrom(U7Object* selected, float preferredY, int& objId, int& tx, int& tz, float& y)
{
	objId = 0;
	const bool creature = selected
		&& !selected->m_isContained
		&& (selected->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC
			|| selected->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_MONSTER);
	if (creature)
	{
		objId = static_cast<int>(selected->m_ID);
		tx = static_cast<int>(std::floor(selected->m_Pos.x));
		tz = static_cast<int>(std::floor(selected->m_Pos.z));
		y = selected->m_Pos.y;
	}
	else
	{
		tx = static_cast<int>(std::floor(g_terrainUnderMousePointer.x));
		tz = static_cast<int>(std::floor(g_terrainUnderMousePointer.z));
		y = SurfaceNear(tx, tz, preferredY);
	}

	if (tx < 0 || tz < 0 || tx >= 3072 || tz >= 3072)
		return false;
	return true;
}

void MainState::StartObjectSelectionMode()
{
	m_objectSelectionMode = true;
	m_doingObjectSelection = true;
	m_pendingUseTargetId = -1;
	m_selectingGroundTile = false;
	// Inventory and paperdoll double-clicks run before ResolveUseCursorTarget
	// in the same frame. That click must not also become the target.
	m_deferGroundTileClick = true;
	AddConsoleString("Select a target or tile. Press B to select the Avatar (or its tile), or Esc to cancel.", SKYBLUE);
}

void MainState::StartTileSelectionMode(float preferredY)
{
	StartObjectSelectionMode();
	m_selectingGroundTile = true;
	m_tileSelectionPreferredY = preferredY;
	// CastSpell runs from the gump update, before this frame's click is resolved.
	// That double-click must not also choose the tile.
	m_deferGroundTileClick = true;
}

void MainState::CommitUseCursorTarget(int objectId)
{
	m_pendingUseTargetId = -1;
	if (!m_objectSelectionMode || !g_ScriptingSystem)
		return;
	if (!g_ScriptingSystem->IsCoroutineYielded(m_luaFunction))
		return;

	U7Object* object = GetObjectFromID(objectId);
	if (!object)
		return;

	m_objectSelectionMode = false;
	m_doingObjectSelection = false;
	m_selectingGroundTile = false;
	ClearObjectInfoTooltip();
	g_ScriptingSystem->ResumeCoroutine(m_luaFunction, { object->m_ID });
	m_luaFunction.clear();
}

void MainState::CommitTileSelection(U7Object* selected)
{
	m_pendingUseTargetId = -1;
	if (!m_objectSelectionMode || !m_selectingGroundTile || !g_ScriptingSystem)
		return;
	if (!g_ScriptingSystem->IsCoroutineYielded(m_luaFunction))
		return;

	int objId = 0;
	int tx = 0;
	int tz = 0;
	float y = m_tileSelectionPreferredY;
	if (!GroundSpellTileFrom(selected, m_tileSelectionPreferredY, objId, tx, tz, y))
		return;

	m_objectSelectionMode = false;
	m_doingObjectSelection = false;
	m_selectingGroundTile = false;
	m_deferGroundTileClick = false;
	ClearObjectInfoTooltip();
	g_ScriptingSystem->ResumeCoroutine(m_luaFunction, {
		static_cast<lua_Integer>(objId),
		static_cast<lua_Integer>(tx),
		static_cast<lua_Integer>(tz),
		static_cast<double>(y)
	});
	m_luaFunction.clear();
}

// Marks the spot a double-right-click is taking the Avatar to.
void MainState::DrawWalkTargetMarker()
{
	if (!m_walkTargetShown || !m_showUIElements || static_cast<int>(g_pointerFrames.size()) <= kPointerGreenSelect)
		return;

	// The original's green target pointer, flat on the ground, closing in and out.
	const Texture2D& texture = g_pointerFrames[kPointerGreenSelect].texture;
	const float half = 0.95f + 0.15f * sinf(static_cast<float>(GetTime()) * 6.0f);
	const float y = CombatGroundMarkerY(m_walkTarget.y);
	const float x0 = m_walkTarget.x - half;
	const float x1 = m_walkTarget.x + half;
	const float z0 = m_walkTarget.z - half;
	const float z1 = m_walkTarget.z + half;

	auto drawQuad = [&](unsigned char alpha)
	{
		rlSetTexture(texture.id);
		rlBegin(RL_QUADS);
		rlColor4ub(255, 255, 255, alpha);
		rlTexCoord2f(0.0f, 0.0f); rlVertex3f(x0, y, z0);
		rlTexCoord2f(0.0f, 1.0f); rlVertex3f(x0, y, z1);
		rlTexCoord2f(1.0f, 1.0f); rlVertex3f(x1, y, z1);
		rlTexCoord2f(1.0f, 0.0f); rlVertex3f(x1, y, z0);
		rlEnd();
		rlSetTexture(0);
		rlDrawRenderBatchActive();
	};

	// Faint through walls, trees and roofs, so it is never lost behind one, then
	// at full strength where it is in plain view.
	rlDrawRenderBatchActive();
	rlDisableDepthMask();
	rlDisableDepthTest();
	drawQuad(90);
	rlEnableDepthTest();
	drawQuad(255);
	rlEnableDepthMask();
}

void MainState::DrawGroundSpellTargetMarker()
{
	float preferredY = m_tileSelectionPreferredY;
	bool show = m_selectingGroundTile;
	if (!show && IsCombatSpellTargeting())
	{
		SpellData* spell = GetSpellData(m_combatSpellTargetingSpellId);
		if (spell && spell->groundTarget)
		{
			show = true;
			U7Object* caster = GetObjectFromID(m_combatSpellTargetingCasterId);
			if (caster)
				preferredY = caster->m_Pos.y;
		}
	}
	if (!show || m_paused)
		return;
	if (g_mouseOverUI)
		return;
	if (g_gumpManager && (g_gumpManager->m_isMouseOverGump || g_gumpManager->m_draggingObject))
		return;

	int objId = 0;
	int tx = 0;
	int tz = 0;
	float y = preferredY;
	if (!GroundSpellTileFrom(g_objectUnderMousePointer, preferredY, objId, tx, tz, y))
		return;

	const float yFill = CombatGroundMarkerY(y);
	const float x0 = static_cast<float>(tx);
	const float z0 = static_cast<float>(tz);
	const float x1 = x0 + 1.0f;
	const float z1 = z0 + 1.0f;

	auto emitEdge = [&](float ax, float az, float bx, float bz)
	{
		const float edx = bx - ax;
		const float edz = bz - az;
		const float len = sqrtf(edx * edx + edz * edz);
		if (len < 1e-6f)
			return;
		constexpr float kHalf = 0.035f;
		const float px = (-edz / len) * kHalf;
		const float pz = (edx / len) * kHalf;
		const float ye = yFill + 0.02f;
		rlVertex3f(ax + px, ye, az + pz);
		rlVertex3f(ax - px, ye, az - pz);
		rlVertex3f(bx - px, ye, bz - pz);
		rlVertex3f(ax + px, ye, az + pz);
		rlVertex3f(bx - px, ye, bz - pz);
		rlVertex3f(bx + px, ye, bz + pz);
	};

	rlDisableDepthMask();
	rlBegin(RL_TRIANGLES);
	rlColor4ub(255, 96, 24, 150);
	rlVertex3f(x0, yFill, z0);
	rlVertex3f(x1, yFill, z0);
	rlVertex3f(x1, yFill, z1);
	rlVertex3f(x0, yFill, z0);
	rlVertex3f(x1, yFill, z1);
	rlVertex3f(x0, yFill, z1);

	rlColor4ub(255, 220, 80, 230);
	emitEdge(x0, z0, x1, z0);
	emitEdge(x1, z0, x1, z1);
	emitEdge(x1, z1, x0, z1);
	emitEdge(x0, z1, x0, z0);
	rlEnd();
	rlEnableDepthMask();
}

void MainState::OpenUseCursorContainer(U7Object* object)
{
	if (!object)
		return;

	ClearObjectInfoTooltip();
	if (object->IsLocked())
	{
		Bark(object, "Locked");
		return;
	}

	Log("Use cursor - double-click container id=" + std::to_string(object->m_ID) + ", OpenGump");
	OpenGump(object->m_ID);
}

void MainState::ResolveUseCursorTarget()
{
	// The click that opened the use cursor is still this frame. Wait for a new one.
	if (m_deferGroundTileClick)
	{
		m_deferGroundTileClick = false;
		if (m_objectSelectionMode)
			return;
	}

	if (!m_objectSelectionMode)
	{
		m_pendingUseTargetId = -1;
		return;
	}

	// Paused combat owns the click for its own spell cursor.
	if (IsCombatOrdersPaused())
		return;

	const bool single = g_InputSystem->WasLButtonClicked();
	const bool dbl = g_InputSystem->WasLButtonDoubleClicked();
	const bool dragging = g_gumpManager && g_gumpManager->m_draggingObject;

	if (dragging)
		m_pendingUseTargetId = -1;

	bool fromEmbedded = false;
	U7Object* selected = nullptr;
	if ((single || dbl) && !dragging)
		selected = ObjectUnderUseCursor(fromEmbedded);

	const bool blockedByUi = g_mouseOverUI && !fromEmbedded;
	if ((single || dbl) && !dragging && blockedByUi)
		m_pendingUseTargetId = -1;

	if ((single || dbl) && !dragging && !blockedByUi)
	{
		m_handledDoubleLeftClickThisFrame = true;

		if (m_selectingGroundTile)
		{
			if (dbl && selected && IsUseCursorContainer(selected))
			{
				m_pendingUseTargetId = -1;
				OpenUseCursorContainer(selected);
				return;
			}
			if (selected && selected->m_isContained)
			{
				m_pendingUseTargetId = -1;
				return;
			}
			if (selected && IsUseCursorContainer(selected) && !dbl)
			{
				m_pendingUseTargetId = selected->m_ID;
				m_pendingUseTargetTime = g_InputSystem->m_LastLeftClickTime;
				return;
			}
			CommitTileSelection(selected);
			return;
		}

		if (dbl && selected && IsUseCursorContainer(selected))
		{
			m_pendingUseTargetId = -1;
			OpenUseCursorContainer(selected);
			return;
		}

		if (dbl || !selected)
		{
			m_pendingUseTargetId = -1;
			if (dbl && selected)
				CommitUseCursorTarget(selected->m_ID);
			return;
		}

		if (IsUseCursorContainer(selected))
		{
			m_pendingUseTargetId = selected->m_ID;
			m_pendingUseTargetTime = g_InputSystem->m_LastLeftClickTime;
			return;
		}

		m_pendingUseTargetId = -1;
		CommitUseCursorTarget(selected->m_ID);
		return;
	}

	if (m_pendingUseTargetId != -1
		&& GetTime() - m_pendingUseTargetTime >= g_InputSystem->m_DoubleClickTime)
	{
		if (m_selectingGroundTile)
			CommitTileSelection(GetObjectFromID(m_pendingUseTargetId));
		else
			CommitUseCursorTarget(m_pendingUseTargetId);
	}
}

void MainState::HandleLeftDoubleClick()
{
	if (!g_InputSystem->WasLButtonDoubleClicked())
		return;

	// ResolveUseCursorTarget already opened the container, or the green cursor
	// is still up and this click must not also use the object.
	if (m_objectSelectionMode || m_handledDoubleLeftClickThisFrame)
		return;

	// Gumps own the click (spellbook cast, bag items, etc.). Do not also talk to /
	// use a world NPC that happens to sit under the window.
	if (g_mouseOverUI || (g_gumpManager && g_gumpManager->m_isMouseOverGump))
		return;

	if (g_objectUnderMousePointer != nullptr)
	{
		// First click of a double-click may have shown the info tooltip; dismiss it
		// when the second click successfully uses/opens the object.
		ClearObjectInfoTooltip();

		// Dead NPCs/monsters are lootable corpses - open inventory, no talk/paperdoll.
		if (g_objectUnderMousePointer->IsDeathStatus())
		{
			m_handledDoubleLeftClickThisFrame = true;
			OpenGump(g_objectUnderMousePointer->m_ID);
			return;
		}

		bool isAvatar = g_objectUnderMousePointer->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC && g_objectUnderMousePointer->m_NPCID == 0;
		bool isPartyMember = g_objectUnderMousePointer->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC &&
			g_Player->NPCIDInParty(g_objectUnderMousePointer->m_NPCID);

		if (isAvatar || isPartyMember)
		{
			int npcId = g_objectUnderMousePointer->m_NPCID;
			bool anyPaperdollOpen = HasAnyPaperdollOpen();
			Log("Double-clicked NPC " + std::to_string(npcId) +
				", isAvatar=" + std::to_string(isAvatar) +
				", anyPaperdollOpen=" + std::to_string(anyPaperdollOpen));

			if (isAvatar || anyPaperdollOpen)
				TogglePaperdoll(npcId);
			else
			{
				Log("Running normal interaction for NPC " + std::to_string(npcId));
				m_handledDoubleLeftClickThisFrame = true;
				g_objectUnderMousePointer->Interact(1);
			}
		}
		else if (g_objectUnderMousePointer->m_objectData->m_isDoor ||
			g_objectUnderMousePointer->m_hasConversationTree ||
			g_objectUnderMousePointer->m_shapeData->m_luaScript != "default")
		{
			if (!m_objectSelectionMode)
			{
				m_handledDoubleLeftClickThisFrame = true;
				g_objectUnderMousePointer->Interact(1);
			}
		}
		else if (g_objectUnderMousePointer->m_isContainer && !g_objectUnderMousePointer->IsLocked())
		{
			// Living NPCs/monsters hold inventory for death loot; only open world containers here.
			// Corpses are handled above via IsDeathStatus(); party uses paperdoll.
			const auto ut = g_objectUnderMousePointer->m_UnitType;
			if (ut != U7Object::UnitTypes::UNIT_TYPE_NPC
				&& ut != U7Object::UnitTypes::UNIT_TYPE_MONSTER)
			{
				m_handledDoubleLeftClickThisFrame = true;
				OpenGump(g_objectUnderMousePointer->m_ID);
			}
		}
		else if (g_objectUnderMousePointer->m_isContainer)
		{
			const auto ut = g_objectUnderMousePointer->m_UnitType;
			if (ut != U7Object::UnitTypes::UNIT_TYPE_NPC
				&& ut != U7Object::UnitTypes::UNIT_TYPE_MONSTER)
			{
				m_handledDoubleLeftClickThisFrame = true;
				Bark(g_objectUnderMousePointer, "Locked");
			}
		}
	}
	else if (!g_mouseOverUI && !g_gumpManager->m_isMouseOverGump)
	{
		int worldX = (int)floor(g_terrainUnderMousePointer.x);
		int worldZ = (int)floor(g_terrainUnderMousePointer.z);
		if (worldX >= 0 && worldX < 3072 && worldZ >= 0 && worldZ < 3072)
		{
			unsigned short shapeframe = g_World[worldZ][worldX];
			int shapeID = shapeframe & 0x3ff;
			int frameID = (shapeframe >> 10) & 0x3f;
			string terrainName = g_pathfindingSystem->GetTerrainName(shapeID);
			// AddConsoleString("=== " + terrainName + " (" + to_string(worldX) + ", " + to_string(worldZ) + ") ===", SKYBLUE);
			// AddConsoleString("  Shape ID: " + to_string(shapeID) + ", Frame: " + to_string(frameID), WHITE);
			// AddConsoleString("  Movement Cost: " + to_string(g_pathfindingSystem->GetMovementCost(worldX, worldZ)), GREEN);
			// AddConsoleString("  Walkable: YES", GREEN);
		}
	}
}

void MainState::HandleLeftSingleClick()
{
	if (!g_InputSystem->WasLButtonClicked())
		return;

	if (g_gumpManager->m_draggingObject || g_mouseOverUI)
		return;

	// Double-click use/open already handled this frame — don't show info.
	if (m_handledDoubleLeftClickThisFrame)
		return;

	// Combat: orders click when the style allows it; otherwise swallow world clicks while frozen.
	if (IsCombatOrdersPaused())
	{
		if (AllowsCombatPlayerOrders())
			HandleCombatOrdersClick();
		return;
	}

	// Green use-cursor clicks are handled in ResolveUseCursorTarget.
	if (m_objectSelectionMode)
		return;

	if (g_gumpManager->m_isMouseOverGump)
		return;

	if (g_objectUnderMousePointer != nullptr)
	{
		ShowObjectInfoTooltip(g_objectUnderMousePointer);

		if (g_objectUnderMousePointer->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC && m_npcListWindow && m_npcListWindow->IsVisible())
			m_npcListWindow->SelectNPC(g_objectUnderMousePointer->m_NPCID);

		// F10 path debug: sticky-select this NPC's current waypoint path.
		if (m_showPathfindingDebug &&
			(g_objectUnderMousePointer->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC ||
			 g_objectUnderMousePointer->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_MONSTER ||
			 g_objectUnderMousePointer->m_usecodeObjectSchedule))
		{
			const int newId = g_objectUnderMousePointer->m_ID;
			if (m_pathDebugNpcObjectId != newId && g_pathfindingSystem)
				g_pathfindingSystem->ClearFrozenSearchGraph();
			m_pathDebugNpcObjectId = newId;
			const auto& wps = g_objectUnderMousePointer->m_pathWaypoints;
			std::string name = GetObjectDisplayName(g_objectUnderMousePointer);
			const bool hasFrozen = g_pathfindingSystem &&
				g_pathfindingSystem->GetFrozenSearchObjectId() == m_pathDebugNpcObjectId &&
				g_pathfindingSystem->HasFrozenSearchGraph();
			if (wps.empty())
			{
				AddConsoleString("Path debug: " + name + " (id " + std::to_string(m_pathDebugNpcObjectId) +
					") — no active path" +
					(g_objectUnderMousePointer->m_pathfindingPending ? " (pathfinding pending)" : "") +
					(g_objectUnderMousePointer->m_isMoving ? ", isMoving" : "") +
					(hasFrozen ? (" [frozen A* " + std::to_string(g_pathfindingSystem->GetFrozenSearchVisited().size()) + " nodes]") : ""),
					YELLOW);
			}
			else
			{
				const Vector3& dest = wps.back();
				AddConsoleString("Path debug: " + name + " (id " + std::to_string(m_pathDebugNpcObjectId) +
					") — " + std::to_string(wps.size()) + " waypoints, idx " +
					std::to_string(g_objectUnderMousePointer->m_currentWaypointIndex) +
					", dest (" + std::to_string((int)dest.x) + ", " +
					std::to_string(dest.y) + ", " + std::to_string((int)dest.z) + ")" +
					(g_objectUnderMousePointer->m_isSchedulePath ? " [schedule]" : " [activity]"),
					SKYBLUE);
			}
		}

		if (g_LuaDebug && g_objectUnderMousePointer->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC)
			DebugPrintNpcSchedule(g_objectUnderMousePointer);

		// TEMP debug: Print context-sensitive egg info on click
		if (g_objectUnderMousePointer->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_EGG)
		{
			g_objectUnderMousePointer->DebugPrintEggInfo();
		}

		// TEMP debug: Print monster stats on click
		if (g_objectUnderMousePointer->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_MONSTER)
		{
			g_objectUnderMousePointer->DebugPrintMonsterInfo();
		}
	}
	else
	{
		ClearObjectInfoTooltip();
	}
}

void MainState::DebugPrintNpcSchedule(U7Object* npc)
{
	int npcID = npc->m_NPCID;
	auto it = g_NPCData.find(npcID);
	if (it == g_NPCData.end() || !it->second || it->second->m_schedule.empty())
	{
		AddConsoleString("  No schedule data for this NPC");
	}
	else
	{
		NPCData* npcData = it->second.get();
		vector<int> sortedIndices(npcData->m_schedule.size());
		for (int i = 0; i < (int)sortedIndices.size(); i++)
			sortedIndices[i] = i;

		std::sort(sortedIndices.begin(), sortedIndices.end(),
			[npcData](int a, int b) {
				return npcData->m_schedule[a].m_time < npcData->m_schedule[b].m_time;
			});

		// Find the currently active schedule block
		int activeScheduleIndex = -1;
		for (int idx : sortedIndices)
		{
			if (npcData->m_schedule[idx].m_time <= g_scheduleTime)
				activeScheduleIndex = idx;
			else
				break;
		}
		if (activeScheduleIndex == -1 && !npcData->m_schedule.empty())
			activeScheduleIndex = sortedIndices.back();

		for (int idx : sortedIndices)
		{
			const auto& schedule = npcData->m_schedule[idx];
			string timeStr;
			switch (schedule.m_time)
			{
			case 0: timeStr = "0:00 (Midnight)"; break;
			case 1: timeStr = "3:00";  break;
			case 2: timeStr = "6:00";  break;
			case 3: timeStr = "9:00";  break;
			case 4: timeStr = "12:00 (Noon)"; break;
			case 5: timeStr = "15:00"; break;
			case 6: timeStr = "18:00"; break;
			case 7: timeStr = "21:00"; break;
			default: timeStr = to_string(schedule.m_time); break;
			}
			Color lineColor = (idx == activeScheduleIndex) ? GOLD : WHITE;
			AddConsoleString("  [" + to_string(idx) + "] Time: " + timeStr +
				", Dest: (" + to_string(schedule.m_destX) + ", " + to_string(schedule.m_destY) + ")" +
				", Activity: " + to_string(schedule.m_activity), lineColor);
		}
	}

	if (npc->m_pathWaypoints.empty())
		AddConsoleString("No active waypoints", GRAY);
}

void MainState::HandleAvatarMovement()
{
	if (!IsCameraLockedToAvatar())
		return;

	U7Object* avatarCheck = g_Player ? g_Player->GetAvatarObject() : nullptr;
	if (avatarCheck && (avatarCheck->IsDeathStatus() || avatarCheck->IsKnockedOut()
	                    || (avatarCheck->m_flags & kObjFlagAsleep) != 0))
		return;

	// Pose scripts (stumble, cast, item anim) own the Avatar until they finish.
	// Keyboard and click-to-move wait. Ordinary Lua scripts do not set this.
	if (avatarCheck && (avatarCheck->IsInUsecodeScript() || avatarCheck->IsTrembling()))
	{
		avatarCheck->m_pathWaypoints.clear();
		avatarCheck->m_currentWaypointIndex = 0;
		avatarCheck->m_pathfindingPending = false;
		avatarCheck->m_isMoving = false;
		avatarCheck->SetDest(avatarCheck->GetPos());
		MaybeUpdatePartyFollowing();
		return;
	}

	if (g_firstPersonEnabled)
	{
		U7Object* avatar = g_Player->GetAvatarObject();
		if (!avatar) return;

		Vector3 camForward = Vector3Subtract(g_camera.target, g_camera.position);
		camForward.y = 0.0f;
		if (Vector3Length(camForward) < 0.0001f)
		{
			camForward = avatar->m_Direction;
			camForward.y = 0.0f;
		}
		Vector3 flatForward = Vector3Normalize(camForward);
		Vector3 right = Vector3Normalize(Vector3{ flatForward.z, 0.0f, -flatForward.x });

		Vector3 move = { 0.0f, 0.0f, 0.0f };
		if (IsKeyDown(KEY_W)) move = Vector3Add(move, flatForward);
		if (IsKeyDown(KEY_S)) move = Vector3Add(move, Vector3Negate(flatForward));
		if (IsKeyDown(KEY_D)) move = Vector3Add(move, Vector3Negate(right));
		if (IsKeyDown(KEY_A)) move = Vector3Add(move, right);

		if (move.x != 0.0f || move.z != 0.0f)
		{
			move = Vector3Normalize(move);
			// Look-ahead Dest; UpdateMovement rate-limits with the steering speed.
			Vector3 finalDest = Vector3Add(avatar->GetPos(), Vector3Scale(move, 1.0f));
			finalDest.x = std::fmax(0.0f, std::fmin(3072.0f, finalDest.x));
			finalDest.z = std::fmax(0.0f, std::fmin(3072.0f, finalDest.z));
			finalDest.y = avatar->GetPos().y;

			g_Player->m_steerSpeed = kSteerSpeeds[2];
			g_Player->TryMove(finalDest);

			if (Vector3Length(move) > 0.0001f)
				avatar->m_Direction = move;
		}
		else
		{
			StopAvatarKeyboardSteer(avatar);
		}
	}
	else
	{
		// Rotation-based movement
		Vector3 direction = { 0, 0, 0 };
		bool avatarMoved = false;

		if (IsKeyDown(KEY_A)) { direction = Vector3Add(direction, { -1,  0, 1 }); avatarMoved = true; }
		if (IsKeyDown(KEY_D)) { direction = Vector3Add(direction, {  1,  0, -1 }); avatarMoved = true; }
		if (IsKeyDown(KEY_W)) { direction = Vector3Add(direction, { -1,  0, -1 }); avatarMoved = true; }
		if (IsKeyDown(KEY_S)) { direction = Vector3Add(direction, {  1,  0,  1 }); avatarMoved = true; }

		U7Object* avatar = g_Player->GetAvatarObject();
		if (!avatar) return;

		if (avatarMoved)
		{
			direction = Vector3RotateByAxisAngle(direction, Vector3{ 0, 1, 0 }, g_cameraRotation);
			direction = Vector3Normalize(direction);
			// Look-ahead goal only — UpdateMovement applies the steering speed.
			// Dest = Pos + speed*dt made the goal one frame away; same-frame arrival /
			// ValidateMove then under-delivered travel (felt like ~half speed; *2 was a hack).
			const float lookAhead = 1.0f;
			Vector3 desired = Vector3Add(avatar->GetPos(), Vector3Scale(direction, lookAhead));
			desired.x = std::fmax(0.0f, std::fmin(3072.0f, desired.x));
			desired.z = std::fmax(0.0f, std::fmin(3072.0f, desired.z));
			// Keep Y as feet; ValidateMove / TryMove pick climb surfaces (crates, etc.).
			desired.y = avatar->GetPos().y;

			g_Player->m_steerSpeed = kSteerSpeeds[2];
			g_Player->TryMove(desired);
			if (Vector3Length(direction) > 0.0001f)
				avatar->m_Direction = direction;
		}
		else
		{
			StopAvatarKeyboardSteer(avatar);
		}
	}

	MaybeUpdatePartyFollowing();
}

void MainState::StopAvatarKeyboardSteer(U7Object* avatar)
{
	if (!avatar)
		return;
	// WASD stop must not wipe right-hold Dest or double-click waypoints — that ran
	// every frame with no keys and cancelled mouse move (turn in place, no walk).
	if (m_rightMouseHeld || !avatar->m_pathWaypoints.empty() || avatar->m_pathfindingPending)
		return;
	avatar->SetDest(avatar->GetPos());
	avatar->m_isMoving = false;
}

void MainState::KeepAvatarWalkAnimIfSteering()
{
	if (!IsCameraLockedToAvatar() || !g_Player)
		return;
	U7Object* avatar = g_Player->GetAvatarObject();
	// Do not reassert the walk flag while a pose script owns the body.
	if (!avatar || avatar->IsInUsecodeScript())
		return;

	const bool steering =
		IsKeyDown(KEY_W) || IsKeyDown(KEY_A) || IsKeyDown(KEY_S) || IsKeyDown(KEY_D) ||
		m_rightMouseHeld ||
		!avatar->m_pathWaypoints.empty() ||
		avatar->m_pathfindingPending;
	if (steering)
		avatar->m_isMoving = true;
}

void MainState::ProcessCameraInput()
{
	if (!g_allowInput)
		return;

	CameraInput();
	HandleMouseHoldTimers();
}

void MainState::StartCameraDrag()
{
	// Record lock point (use current mouse pos by default)
	m_cameraDragLockPos = GetMousePosition();
	// Center-locking option: set to screen center instead if you prefer
	// m_cameraDragLockPos = { float(GetScreenWidth())/2.0f, float(GetScreenHeight())/2.0f };

	// Initialize state
	m_cameraDragging = true;
	m_cameraDragLockPos.x = std::round(m_cameraDragLockPos.x);
	m_cameraDragLockPos.y = std::round(m_cameraDragLockPos.y);

	// Disable/hide OS cursor (raylib)
	DisableCursor();
	m_cursorLocked = true;

	// Ensure pointer visually stays at lock pos
	SetMousePosition((int)m_cameraDragLockPos.x, (int)m_cameraDragLockPos.y);
}

void MainState::UpdateCameraDrag()
{
	if (!m_cameraDragging) return;

	// Use raylib delta for smooth rotation while cursor is locked
	Vector2 delta = GetMouseDelta();

	// Apply horizontal drag to camera rotation (yaw)
	if (g_firstPersonEnabled)
	{
		g_firstPersonYaw += delta.x * g_firstPersonMouseSensitivity;
	}
	else if (delta.x != 0.0f)
	{
		// Dragging takes over from a Ctrl+Q / Ctrl+E turn still under way.
		g_autoRotate = false;
		g_CameraRotateSpeed = 0.0f;
		g_cameraRotation += -delta.x * m_cameraDragSensitivity; // flip sign if direction feels reversed
		g_cameraRotation = fmodf(g_cameraRotation, 2.0f * PI);
		if (g_cameraRotation < 0.0f)
			g_cameraRotation += 2.0f * PI;
	}
	g_CameraMoved = true;

	// Keep cursor pinned (safety) so it doesn't wander visually on some platforms
	SetMousePosition((int)m_cameraDragLockPos.x, (int)m_cameraDragLockPos.y);
}

void MainState::EndCameraDrag()
{
	m_cameraDragging = false;
	const bool wasLocked = m_cursorLocked;
	m_cursorLocked = false;
	// First-person mouse look has taken the pointer over and keeps it.
	if (g_firstPersonMouseLookActive)
		return;

	if (wasLocked)
	{
		EnableCursor();
		HideCursor();  // The engine draws its own.
	}
	SetMousePosition((int)m_cameraDragLockPos.x, (int)m_cameraDragLockPos.y);
}
void MainState::ClearBarks()
{
	m_barkObject = nullptr;
	m_barkText.clear();
	m_barkDuration = 0;
	m_barkAutoUpdate = false;
	m_barkQueue.clear();
}

void MainState::ShowBarkNow(U7Object* object, const std::string& text, float duration, bool autoUpdate)
{
	m_barkObject = object;
	m_barkDuration = (duration > 0.0f) ? duration : kDefaultBarkSeconds;
	m_barkAutoUpdate = autoUpdate;
	m_barkText = text;
	if (autoUpdate && object)
		m_barkText = GetObjectDisplayName(object);
}

void MainState::AdvanceBarkQueue()
{
	m_barkObject = nullptr;
	m_barkText.clear();
	m_barkDuration = 0;
	m_barkAutoUpdate = false;

	while (!m_barkQueue.empty())
	{
		PendingBark next = std::move(m_barkQueue.front());
		m_barkQueue.pop_front();
		// Skip entries whose object was destroyed while queued.
		if (next.object == nullptr && !next.autoUpdate && next.text.empty())
			continue;
		if (next.object != nullptr)
		{
			auto it = g_objectList.find(next.object->m_ID);
			if (it == g_objectList.end() || it->second.get() != next.object)
				continue;
		}
		ShowBarkNow(next.object, next.text, next.duration, next.autoUpdate);
		return;
	}
}

// NPC proximity barks. The original keeps lines for sleeping, preaching,
// farming, children's games and more in each NPC's proximity event (0) and in
// the shared remark routine 0x42E, so it must have run that event for nearby
// NPCs whatever they were doing. Exult only runs it from a few schedules. The
// check timing is Exult's Npc_proximity_handler (every 2 to 6 seconds for each
// NPC on or near the screen); the chance of running it at each check is ours.
namespace
{
	constexpr float kProximityBarkRange = 20.0f;   // tiles from the Avatar
	constexpr int kProximityBarkOdds = 6;          // 1 in this many checks
	constexpr int kProximityCheckMinMs = 2000;
	constexpr int kProximityCheckMaxMs = 6000;
}

void MainState::UpdateNpcProximityBarks()
{
	// Not during cutscenes (the intro holds input), except the release tour.
	if (!g_Player || (!g_allowInput && !g_releaseTourRunning))
		return;
	U7Object* avatar = g_Player->GetAvatarObject();
	if (!avatar)
		return;

	const double now = GetTime();
	const Vector3 apos = avatar->GetPos();
	for (const auto& [npcId, npcData] : g_NPCData)
	{
		if (npcId <= 0 || !npcData)
			continue;
		U7Object* npc = GetObjectFromID(npcData->m_objectID);
		const bool near = npc && npc->m_followingSchedule && !npc->IsDeathStatus()
			&& !g_Player->NPCIDInParty(npcId)
			&& std::fabs(npc->m_Pos.x - apos.x) <= kProximityBarkRange
			&& std::fabs(npc->m_Pos.z - apos.z) <= kProximityBarkRange;
		if (!near)
		{
			m_npcProximityNextTime.erase(npcId);
			continue;
		}

		auto it = m_npcProximityNextTime.find(npcId);
		const double wait = GetRandomValue(kProximityCheckMinMs, kProximityCheckMaxMs) / 1000.0;
		if (it == m_npcProximityNextTime.end())
		{
			m_npcProximityNextTime[npcId] = now + wait;
			continue;
		}
		if (now < it->second)
			continue;
		it->second = now + wait;
		if (GetRandomValue(1, kProximityBarkOdds) == 1)
			RunNpcProximityUsecode(npcId);
	}
}

void MainState::Bark(U7Object* object, const std::string& text, float duration)
{
	const float showDuration = (duration > 0.0f) ? duration : kDefaultBarkSeconds;

	bool autoUpdate = false;
	std::string cleaned = text;
	if (text.empty() && object)
	{
		autoUpdate = true;
		cleaned = GetObjectDisplayName(object);
	}
	else
	{
		// Usecode barks are delimited with @...@; the markers are not drawn.
		while (!cleaned.empty() && cleaned.front() == '@')
			cleaned.erase(cleaned.begin());
		while (!cleaned.empty() && cleaned.back() == '@')
			cleaned.pop_back();
	}

	// Nothing on screen — show immediately.
	if (m_barkDuration <= 0.0f || m_barkObject == nullptr)
	{
		m_barkQueue.clear();
		ShowBarkNow(object, cleaned, showDuration, autoUpdate);
		return;
	}

	// Already showing a bark — queue so sequential says stay readable (~1.5s each).
	PendingBark pending;
	pending.object = object;
	pending.text = cleaned;
	pending.duration = showDuration;
	pending.autoUpdate = autoUpdate;
	m_barkQueue.push_back(std::move(pending));
}

void MainState::ShowObjectInfoTooltip(U7Object* object)
{
	if (!object)
	{
		ClearObjectInfoTooltip();
		return;
	}

	m_objectInfoTooltipName = GetObjectDisplayName(object);
	if (!m_objectInfoTooltipName.empty())
		m_objectInfoTooltipName[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(m_objectInfoTooltipName[0])));
	m_objectInfoTooltipWeight.clear();
	m_objectInfoTooltipVolume.clear();
	m_objectInfoTooltipCombat.clear();

	// Weight/volume only for items that can be picked up / dragged into inventory.
	const int shapeId = (object->m_shapeData) ? object->m_shapeData->m_shape : -1;
	const bool canPickUp = (shapeId >= 0 && shapeId < 1024 && g_isObjectMoveable[shapeId] != 0);
	if (canPickUp)
	{
		float weight = object->GetWeight();
		std::ostringstream weightStream;
		weightStream << std::fixed << std::setprecision(weight >= 10.0f ? 0 : 1) << weight;
		m_objectInfoTooltipWeight = "Weight: " + weightStream.str();

		float volume = (object->m_objectData) ? object->m_objectData->m_volume : 0.0f;
		std::ostringstream volumeStream;
		volumeStream << "Volume: " << static_cast<int>(volume);
		m_objectInfoTooltipVolume = volumeStream.str();
	}

	// Compact combat stats from WEAPONS.DAT / ARMOR.DAT when present.
	if (shapeId >= 0)
	{
		if (const WeaponData* w = GetWeaponData(shapeId))
		{
			std::string dmg = "Damage: " + std::to_string(static_cast<int>(w->damage));
			if (w->damageType != WeaponDamageType::Normal)
			{
				const char* typeName = "Special";
				switch (w->damageType)
				{
				case WeaponDamageType::Fire: typeName = "Fire"; break;
				case WeaponDamageType::Magic: typeName = "Magic"; break;
				case WeaponDamageType::Lightning: typeName = "Lightning"; break;
				case WeaponDamageType::Ethereal: typeName = "Ethereal"; break;
				case WeaponDamageType::Sonic: typeName = "Sonic"; break;
				default: break;
				}
				dmg += " (";
				dmg += typeName;
				dmg += ")";
			}
			m_objectInfoTooltipCombat.push_back(std::move(dmg));

			// Avoid "Ranged range"; melee/thrown keep a short mode prefix.
			std::string rangeLine;
			switch (w->uses)
			{
			case WeaponUses::PoorThrown:
			case WeaponUses::Thrown:
				rangeLine = "Thrown range: ";
				break;
			case WeaponUses::Ranged:
				rangeLine = "Range: ";
				break;
			default:
				rangeLine = "Melee range: ";
				break;
			}
			rangeLine += std::to_string(static_cast<int>(w->range));
			m_objectInfoTooltipCombat.push_back(std::move(rangeLine));

			std::string powers;
			auto appendPower = [&](unsigned char bit, const char* label) {
				if ((w->powers & bit) == 0)
					return;
				if (!powers.empty())
					powers += ", ";
				powers += label;
			};
			appendPower(WeaponPower::Sleep, "Sleep");
			appendPower(WeaponPower::Charm, "Charm");
			appendPower(WeaponPower::Curse, "Curse");
			appendPower(WeaponPower::Poison, "Poison");
			appendPower(WeaponPower::Paralyze, "Paralyze");
			appendPower(WeaponPower::Magebane, "Magebane");
			appendPower(WeaponPower::NoDamage, "No damage");
			if (w->lucky)
			{
				if (!powers.empty())
					powers += ", ";
				powers += "Lucky";
			}
			if (w->autohit)
			{
				if (!powers.empty())
					powers += ", ";
				powers += "Autohit";
			}
			if (!powers.empty())
				m_objectInfoTooltipCombat.push_back("Powers: " + powers);
		}
		else if (const ArmorData* a = GetArmorData(shapeId))
		{
			m_objectInfoTooltipCombat.push_back(
				"Armor: " + std::to_string(static_cast<int>(a->prot)));
		}
	}

	m_objectInfoTooltipVisible = true;
	m_objectInfoTooltipDuration = kObjectInfoTooltipSeconds;
}

void MainState::ClearObjectInfoTooltip()
{
	m_objectInfoTooltipVisible = false;
	m_objectInfoTooltipDuration = 0.0f;
	m_objectInfoTooltipName.clear();
	m_objectInfoTooltipWeight.clear();
	m_objectInfoTooltipVolume.clear();
	m_objectInfoTooltipCombat.clear();
}

void MainState::UpdateObjectInfoTooltip()
{
	if (!m_objectInfoTooltipVisible)
		return;

	m_objectInfoTooltipDuration -= g_Engine->LastFrameInSeconds();
	if (m_objectInfoTooltipDuration <= 0.0f)
		ClearObjectInfoTooltip();
}

void MainState::DrawObjectInfoTooltip()
{
	if (!m_objectInfoTooltipVisible || m_objectInfoTooltipName.empty())
		return;

	Font* font = g_SmallFont.get();
	if (!font)
		return;

	const float fontSize = static_cast<float>(font->baseSize);
	const float lineGap = 2.0f;
	const int padX = 6;
	const int padY = 4;

	std::vector<std::pair<std::string, Color>> lines;
	lines.push_back({ m_objectInfoTooltipName, YELLOW });
	if (!m_objectInfoTooltipWeight.empty())
		lines.push_back({ m_objectInfoTooltipWeight, WHITE });
	if (!m_objectInfoTooltipVolume.empty())
		lines.push_back({ m_objectInfoTooltipVolume, WHITE });
	for (const std::string& combatLine : m_objectInfoTooltipCombat)
		lines.push_back({ combatLine, LIGHTGRAY });

	float maxTextWidth = 0.0f;
	for (const auto& line : lines)
	{
		float w = MeasureTextEx(*font, line.first.c_str(), fontSize, 1).x;
		if (w > maxTextWidth)
			maxTextWidth = w;
	}

	const int lineCount = static_cast<int>(lines.size());
	const float boxWidth = maxTextWidth + padX * 2;
	const float boxHeight = fontSize * lineCount + lineGap * (lineCount - 1) + padY * 2;

	// Sit just left of the party name stretchbutton column, bottom-aligned above the version string.
	const float partyColumnLeft = kStatsPanelBoxLeft - MeasurePartyNameColumnWidth();
	constexpr float kTooltipGap = 8.0f;
	const float boxX = partyColumnLeft - kTooltipGap - boxWidth;
	const float boxY = 336.0f + StatsPanelExtraHeight() - boxHeight;

	DrawRectangle(static_cast<int>(boxX), static_cast<int>(boxY),
		static_cast<int>(boxWidth), static_cast<int>(boxHeight), Color{ 0, 0, 0, 220 });
	DrawRectangleLines(static_cast<int>(boxX), static_cast<int>(boxY),
		static_cast<int>(boxWidth), static_cast<int>(boxHeight), Color{ 220, 220, 200, 255 });

	float textY = boxY + padY;
	for (size_t i = 0; i < lines.size(); ++i)
	{
		DrawTextEx(*font, lines[i].first.c_str(), { boxX + padX, textY }, fontSize, 1, lines[i].second);
		textY += fontSize + lineGap;
	}
}

void MainState::EnqueueSchedulePathRequest(int npcID, Vector3 start, Vector3 dest)
{
	(void)start;  // planned from wherever the NPC stands when its turn comes
	auto itNpc = g_NPCData.find(npcID);
	if (itNpc == g_NPCData.end() || !itNpc->second)
		return;
	U7Object* npc = GetObjectFromID(itNpc->second->m_objectID);
	if (npc)
		EnqueueNpcPathRequest(npc, dest, /*activity=*/false, /*continuation=*/false);
}

int MainState::EnqueueNpcPathRequest(U7Object* npc, Vector3 dest, bool activity, bool continuation)
{
	if (!npc)
		return 0;

	const int requestId = m_nextNpcPathRequestId++;
	if (m_nextNpcPathRequestId <= 0)
		m_nextNpcPathRequestId = 1;

	if (!continuation)
	{
		npc->m_pathLegs = 0;
		npc->m_npcRepathCount = 0;
		npc->LeaveFurnitureToward(dest);
	}
	npc->m_pathFinalGoal = dest;
	npc->m_pathIsActivity = activity;
	npc->m_pathIsPartial = false;
	npc->m_pathWaypoints.clear();
	npc->m_currentWaypointIndex = 0;
	npc->m_isMoving = false;
	npc->m_pathfindingPending = true;
	if (activity)
		npc->m_isSchedulePath = false;
	// Any older request for this NPC is now stale.
	++npc->m_pathRequestSerial;

	SchedulePathRequest req;
	req.npcID = npc->m_NPCID;
	req.objectId = npc->m_ID;
	req.serial = npc->m_pathRequestSerial;
	req.activity = activity;
	req.requestId = requestId;
	req.start = npc->GetPos();
	req.dest = dest;
	{
		std::lock_guard<std::mutex> lk(m_scheduleMutex);
		m_schedulePathQueue.push_back(std::move(req));
	}
	m_pendingNpcPathRequestIds.insert(requestId);
	return requestId;
}

bool MainState::IsNpcPathRequestDone(int requestId) const
{
	return m_pendingNpcPathRequestIds.find(requestId) == m_pendingNpcPathRequestIds.end();
}

void MainState::ProcessNpcPathQueue(double budgetMs)
{
	const double t0 = GetTime();
	int processed = 0;

	for (;;)
	{
		// Always plan at least one request per frame so the queue drains.
		if (processed > 0 && (GetTime() - t0) * 1000.0 >= budgetMs)
			break;

		SchedulePathRequest req;
		{
			std::lock_guard<std::mutex> lk(m_scheduleMutex);
			if (m_schedulePathQueue.empty())
				break;
			req = std::move(m_schedulePathQueue.front());
			m_schedulePathQueue.pop_front();
		}

		SchedulePathResult result;
		result.npcID = req.npcID;
		result.objectId = req.objectId;
		result.serial = req.serial;
		result.activity = req.activity;
		result.requestId = req.requestId;
		result.dest = req.dest;

		U7Object* npc = GetObjectFromID(req.objectId);
		const bool current = npc && !npc->GetIsDead() && npc->m_pathRequestSerial == req.serial;
		if (current && g_pathfindingSystem)
		{
			// Plan from where the NPC stands now, not where it stood when queued.
			bool partial = false;
			result.path = g_pathfindingSystem->FindNpcPath(npc->GetPos(), req.dest, npc, partial);
			result.success = !result.path.empty();
			result.partial = partial;
			++processed;

			if (!result.success)
			{
				const auto& d = g_pathfindingSystem->m_lastPathDiag;
				result.closestDist = d.closestDistToGoal;
				result.closestX = d.closestX;
				result.closestZ = d.closestZ;
				result.startX = d.startX;
				result.startZ = d.startZ;
				result.goalX = d.goalX;
				result.goalZ = d.goalZ;
				std::ostringstream ss;
				ss << "start=(" << d.startX << "," << d.startZ << ")"
				   << " goal=(" << d.goalX << "," << d.goalZ << ") walkable=" << (d.goalWalkable ? "Y" : "N")
				   << " nodes=" << d.nodesExplored << "/" << d.nodeBudget
				   << (d.hitNodeBudget ? " BUDGET" : "")
				   << " closest=" << d.closestDistToGoal << " @(" << d.closestX << "," << d.closestZ << ")";
				result.failReason = ss.str();
			}
		}

		std::lock_guard<std::mutex> lk(m_resultMutex);
		m_scheduleResults.push_back(std::move(result));
	}
}

void MainState::ApplyNpcPathResults()
{
	for (;;)
	{
		SchedulePathResult res;
		{
			std::lock_guard<std::mutex> lk(m_resultMutex);
			if (m_scheduleResults.empty())
				break;
			res = std::move(m_scheduleResults.front());
			m_scheduleResults.pop_front();
		}
		++m_resultsAppliedThisSecond; // telemetry
		m_pendingNpcPathRequestIds.erase(res.requestId);

		U7Object* npc = GetObjectFromID(res.objectId);
		// Superseded by a newer request (schedule change, new activity walk).
		if (!npc || npc->m_pathRequestSerial != res.serial)
			continue;

		if (res.success)
		{
			npc->ApplyPathWaypoints(std::move(res.path));
			npc->m_pathIsPartial = res.partial && !npc->m_pathWaypoints.empty();
			npc->m_pathIsActivity = res.activity;
			++npc->m_pathLegs;
			if (!res.activity)
				npc->m_isSchedulePath = !npc->m_pathWaypoints.empty();
			if (g_pathfindingSystem && g_pathfindingSystem->GetFrozenSearchObjectId() == npc->m_ID)
				g_pathfindingSystem->ClearFrozenSearchGraph();

			//NPCDebugPrint(std::string(res.activity ? "Activity" : "Schedule") + ": NPC " +
			//	std::to_string(res.npcID) + " walking to (" +
			//	std::to_string((int)res.dest.x) + "," + std::to_string((int)res.dest.z) +
			//	") waypoints=" + std::to_string(npc->m_pathWaypoints.size()) +
			//	(npc->m_pathIsPartial ? " (leg " + std::to_string(npc->m_pathLegs) + ")" : ""));
		}
		else
		{
			// No way there: stand still. Schedule walks retry (NPCUpdate) and
			// give up after a few failures; activity walks report back to Lua.
			if (!res.activity)
				++npc->m_schedulePathFailures;
			npc->StopNpcWalk(false);
			//NPCDebugPrint(std::string(res.activity ? "Activity" : "Schedule") + ": NPC " +
			//	std::to_string(res.npcID) + " has no path to (" +
			//	std::to_string((int)res.dest.x) + "," + std::to_string((int)res.dest.z) + ")" +
			//	(res.failReason.empty() ? "" : (" | " + res.failReason)));
		}
	}
}

// Original roof cut (Exult Map_chunk::is_roof + set_above_main_actor): the roof
// is the lowest thing over the Avatar's tile from 4 lifts above his feet
// upward, and it and everything above it are not drawn. Under open sky
// everything is drawn. Returns the cutoff for ApplyObjectDrawVisibility
// (objects with a base above it are hidden).
static float FindRoofCutoff(U7Object* avatar)
{
	if (!avatar)
		return 16.0f;
	return FindRoofCutoffAt(avatar->m_Pos, avatar);
}

void MainState::RunPendingRoundTripCheck()
{
	m_roundTripCheckPending = false;

	// Same clean-up as a load from the Save/Load screen: nothing may still point
	// at objects the load replaces.
	if (g_gumpManager)
		g_gumpManager->CloseAllGumps();
	ClearBarks();
	g_objectUnderMousePointer = nullptr;
	g_doubleClickedObject = nullptr;

	std::string summary;
	const int differences = GameSerializer::RunRoundTripCheck(summary);
	AddConsoleString(summary, differences == 0 ? GREEN : (differences < 0 ? RED : YELLOW));
}

// Usecode function 0x60E, "Resurrect" (0x60E - 0x500 = 270).
static const char* kDeathSceneScript = "utility_music_0270";

void MainState::UpdateDeathScene()
{
	// Dying before leaving Trinsic starts the game over, as in the original.
	if (m_restartRequested)
	{
		ReturnToMainMenu();
		return;
	}

	if (m_deathSceneRunning)
	{
		// Finished, or stopped by a script error.
		if (!g_ScriptingSystem->IsCoroutineActive(kDeathSceneScript))
			EndDeathScene();
		return;
	}

	// The Avatar only truly dies once nobody else in the party is standing
	// (ApplyDeath), so this is the whole party's defeat, however it came about.
	const U7Object* avatar = g_Player ? g_Player->GetAvatarObject() : nullptr;
	if (avatar && avatar->IsDeathStatus() && !g_releaseTourRunning)
		StartDeathScene();
}

void MainState::StartDeathScene()
{
	Log("MainState::StartDeathScene");
	if (g_isCombatMode)
		LeaveCombatMode();
	if (g_gumpManager)
		g_gumpManager->CloseAllGumps();
	ClearBarks();
	StopCameraFlight();

	m_deathSceneFirstPerson = g_firstPersonEnabled;
	SetFirstPersonMouseLook(false);
	g_firstPersonEnabled = false;
	LockCameraToAvatar();

	m_deathSceneRunning = true;
	m_paused = false;
	m_showUIElements = false;
	g_allowInput = false;

	// Event 4 is the one the original runs this function with.
	const int avatarId = static_cast<int>(g_Player->GetAvatarObject()->m_ID);
	const std::string error = g_ScriptingSystem->CallScript(kDeathSceneScript, { lua_Integer(4), lua_Integer(avatarId) });
	if (!error.empty())
		AddConsoleString("Death scene: " + error, RED);
}

void MainState::EndDeathScene()
{
	Log("MainState::EndDeathScene");
	m_deathSceneRunning = false;
	m_showUIElements = true;
	g_allowInput = true;
	g_firstPersonEnabled = m_deathSceneFirstPerson;

	// The script does both of these. If it failed part way, don't leave the
	// player dead or looking at a black screen.
	U7Object* avatar = g_Player ? g_Player->GetAvatarObject() : nullptr;
	if (avatar && avatar->IsDeathStatus())
		avatar->ResurrectFromDeath();
	if (m_fadeHoldBlack || m_fadeState == FadeState::FADE_OUT)
	{
		m_fadeState = FadeState::FADE_IN;
		m_fadeDuration = 1.0f;
		m_fadeTime = 1.0f;
	}
}

void MainState::Update()
{
	UpdateDeathScene();
	if (m_restartRequested)
	{
		// The game has just ended; the title screen is next.
		m_restartRequested = false;
		return;
	}

	if (m_roundTripCheckPending)
		RunPendingRoundTripCheck();

	// Decrement error cursor frame counter
	if (m_errorCursorFramesRemaining > 0)
	{
		m_errorCursorFramesRemaining--;
	}

	UpdateTime();
	UpdateWizardEye();
	UpdateSixthCircleEffects();

	if (MainStateModes::MAIN_STATE_MODE_TRINSIC_DEMO == m_gameMode && m_ranIntroScript && g_allowInput && !m_helpConsoleLineShown)
	{
		AddConsoleString("Welcome to Ultima VII Revisited!", WHITE);
		AddConsoleString("Press H for help.", WHITE);
		m_helpConsoleLineShown = true;
	}

	m_demoHelpScreen->Update();
	if (m_demoHelpScreen->m_ActiveElement == GUI_DEMO_HELP_BACK)
	{
		m_demoHelpScreen->m_Active = false;
	}

	m_sandboxHelpScreen->Update();
	if (m_sandboxHelpScreen->m_ActiveElement == GUI_SANDBOX_HELP_BACK)
	{
		m_sandboxHelpScreen->m_Active = false;
	}

	U7Object* avatarForCutoff = (g_Player ? g_Player->GetAvatarObject() : nullptr);

	// Dungeon view: avatar under a mountain-top ceiling (Exult in_dungeon + skip_above).
	// Hide mountain roofs (height cutoff at ceiling) and exterior world (tile mask).
	g_dungeonViewActive = false;
	float dungeonCeilingY = -1.0f;
	if (avatarForCutoff && g_pathfindingSystem)
	{
		const int ax = static_cast<int>(std::floor(avatarForCutoff->m_Pos.x));
		const int az = static_cast<int>(std::floor(avatarForCutoff->m_Pos.z));
		const int ceilLift = g_pathfindingSystem->GetDungeonCeilingAt(ax, az);
		if (ceilLift >= 0 && avatarForCutoff->m_Pos.y < static_cast<float>(ceilLift) - 0.15f)
		{
			g_dungeonViewActive = true;
			dungeonCeilingY = static_cast<float>(ceilLift);
		}
	}

	if (MainStateModes::MAIN_STATE_MODE_SANDBOX != m_gameMode || g_releaseTourRunning)
	{
		if (g_dungeonViewActive)
		{
			// Skip drawing at and above the mountain ceiling (tops + surface world above).
			// Slightly under ceiling so y == ceiling (mountain tops) fail the y > cutoff test.
			m_heightCutoff = dungeonCeilingY - 0.001f;
			m_buildingCutoffGroup = -1;
			m_buildingCutoff = 16.0f;
		}
		else
		{
			// Only the building the Avatar is in loses its upper storeys and roof
			// (every tile of it, across chunks; see GetViewGroupAt); everything
			// else is drawn whole. First person keeps buildings whole.
			m_heightCutoff = 16.0f;
			m_buildingCutoffGroup = -1;
			m_buildingCutoff = 16.0f;
			if (!g_firstPersonEnabled && g_pathfindingSystem)
			{
				const int ax = static_cast<int>(floorf(avatarForCutoff->m_Pos.x));
				const int az = static_cast<int>(floorf(avatarForCutoff->m_Pos.z));
				const int group = g_pathfindingSystem->GetViewGroupAt(ax, az);
				const float cutoff = FindRoofCutoff(avatarForCutoff);
				if (group >= 0 && cutoff < 16.0f)
				{
					m_buildingCutoffGroup = group;
					m_buildingCutoff = cutoff;
				}
			}
		}
	}


	// Check if schedule time has changed and populate pathfinding queue
	if (g_scheduleTime != g_lastScheduleTimeCheck)
	{
		// Update last-checked value immediately to avoid re-entrancy in this frame
		g_lastScheduleTimeCheck = g_scheduleTime;

		// Moved schedule determination logic to U7Object::NPCUpdate
	}

	// Before gumps, so a click on the combat log is not also a gump click.
	UpdateCombatConsole();

	g_gumpManager->Update();

		g_CurrentUpdate++;

		if (g_isCombatMode)
			UpdateCombatMode();

		UpdateFloatingCombatTexts();

		// Reset per-frame scripting counters to enforce throttling budgets
		if (g_ScriptingSystem)
		{
			g_ScriptingSystem->ResetPerFrameScriptCounters();
		}

		m_NumberOfVisibleUnits = 0;
		m_numberofDrawnObjects = 0;
		m_numberofObjectsPassingFirstCheck = 0;

		// NPC walks: plan queued requests on the main thread (no worker thread
		// reading the world while it changes), then hand results to their NPCs.
		// While the screen is still black at game start there is time to spare.
		if (!m_paused)
		{
			ProcessNpcPathQueue(m_awaitingInitialScheduleSettle ? 40.0 : 4.0);
			ApplyNpcPathResults();
		}

		// Interest spheres (Option A): only sim-tick objects near players / camera.
		// Multiplayer later: AddInterestCenter per remote player; same path.
		//
		// Camera/teleport input MUST run before interest rebuild. Minimap party
		// teleport lives in CameraInput; if it runs after object updates, the
		// interest set stays on the old town for a frame (and feels stuck if you
		// expect Britain NPCs to pick up schedules immediately).
		// Avatar WASD stop must also run before object UpdateMovement — otherwise
		// a leftover Dest behind the feet can flip facing 180° for one frame.
		if (!m_paused && g_allowInput)
		{
			CameraInput();
			HandleAvatarMovement();
		}
		else if (!m_paused && g_releaseTourRunning)
		{
			// The tour blocks input and walks the Avatar by script.
			MaybeUpdatePartyFollowing();
		}
		CameraUpdate();

		// IMPORTANT: snapshot pointers first. object->Update() / SetPos can reassign
		// chunks (UpdateObjectChunk erases from g_chunkObjectMap), and eggs can spawn
		// into the same chunk — iterating the live vector crashes.
		const double tInterest0 = GetTime();
		g_interestObjectsUpdated = 0;
		if (!m_paused)
		{
			RebuildInterestCentersFromLocalPlayers();
			RebuildInterestChunkSet();
		}
		const double interestMs = (GetTime() - tInterest0) * 1000.0;
		g_perf.AddMs(g_perf.msInterest, g_perf.maxMsInterest, interestMs);

		const double tObjects0 = GetTime();
		if (!m_paused)
		{
			static std::vector<U7Object*> interestSnapshot;
			interestSnapshot.clear();
			interestSnapshot.reserve(8192);

			// Only walk stamped interest chunks (not a full 192×192 scan).
			for (int packed : g_interestChunkList)
			{
				const int cx = packed & 0xffff;
				const int cz = (packed >> 16) & 0xffff;
				if (cx < 0 || cx >= 192 || cz < 0 || cz >= 192)
				{
					continue;
				}
				for (U7Object* object : g_chunkObjectMap[cx][cz])
				{
					if (!object || object->m_isContained || object->GetIsDead())
					{
						continue;
					}
					interestSnapshot.push_back(object);
				}
			}

			// Every NPC in the world is simulated every frame, near a player or not:
			// schedules and walks keep running everywhere (and multiplayer needs
			// the whole world live). NPCs already listed above are skipped below.
			for (const auto& [npcId, npcData] : g_NPCData)
			{
				(void)npcId;
				if (!npcData || npcData->m_objectID < 0)
				{
					continue;
				}
				U7Object* npc = GetObjectFromID(npcData->m_objectID);
				if (!npc || npc->m_isContained || npc->GetIsDead())
				{
					continue;
				}
				interestSnapshot.push_back(npc);
			}

			for (U7Object* object : interestSnapshot)
			{
				// Object may have been destroyed mid-pass (rare); skip null/dead.
				if (!object || object->GetIsDead())
				{
					continue;
				}

				// Already updated this frame (an NPC in an interest chunk is listed twice).
				if (object->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC &&
					object->m_lastInterestUpdateFrame == g_CurrentUpdate)
				{
					continue;
				}

				// Statics have no per-frame sim; still refresh draw visibility.
				if (object->m_UnitType != U7Object::UnitTypes::UNIT_TYPE_STATIC)
				{
					switch (object->m_UnitType)
					{
					case U7Object::UnitTypes::UNIT_TYPE_NPC: ++g_perf.npcUpdates; break;
					case U7Object::UnitTypes::UNIT_TYPE_MONSTER: ++g_perf.monsterUpdates; break;
					case U7Object::UnitTypes::UNIT_TYPE_EGG: ++g_perf.eggUpdates; break;
					default: ++g_perf.otherUpdates; break;
					}
					object->Update();
				}
				else if (object->m_isGateEgg)
				{
					// Moongates are statics with an egg record: they hatch when
					// the Avatar steps in.
					object->GateEggUpdate();
				}
				// Re-check after Update (destroy/contain during hatch scripts).
				if (!object || object->GetIsDead() || object->m_isContained)
				{
					continue;
				}
				ApplyObjectDrawVisibility(object, m_heightCutoff, m_buildingCutoffGroup, m_buildingCutoff);
				++g_interestObjectsUpdated;
			}
		}
		const double objMs = (GetTime() - tObjects0) * 1000.0;
		m_msObjectsThisSec += objMs;
		if (objMs > m_maxMsObjects) m_maxMsObjects = objMs;
		g_perf.AddMs(g_perf.msObjects, g_perf.maxMsObjects, objMs);

		// Spell missiles (e.g. Vas Flam fire bolt 856) move/animate outside object Update.
		if (!m_paused)
			UpdateFlyingProjectiles();

		if (!m_paused)
			UpdateNpcProximityBarks();

		// Roof pop-off must run AFTER the global m_Visible=true pass above and BEFORE
		// UpdateSortedVisibleObjects (which builds the pick list). Otherwise invisible
		// roofs still catch mouse rays and bark as "wood roof" / "slate roof".
		// First-person keeps roofs drawn — perspective already handles occlusion.
		if (!g_firstPersonEnabled && g_pathfindingSystem && g_Player)
		{
			if (U7Object* avatar = g_Player->GetAvatarObject())
			{
				const Vector3 apos = avatar->GetPos();
				g_pathfindingSystem->UpdateBuildingRoofVisibility(apos.x, apos.z, apos.y);
			}
		}


		// Calculate g_mouseOverUI RIGHT BEFORE UpdateSortedVisibleObjects
		CalculateMouseOverUI();

		const double tSort0 = GetTime();
		UpdateSortedVisibleObjects();
		const double sortMs = (GetTime() - tSort0) * 1000.0;
		m_msSortThisSec += sortMs;
		if (sortMs > m_maxMsSort) m_maxMsSort = sortMs;
		g_perf.AddMs(g_perf.msSort, g_perf.maxMsSort, sortMs);

		// Object lighting uses g_Terrain->m_cellLighting in InteractiveDraw/NPCDraw.
		// The old per-object CheckLighting (O(visible × lights)) was unused for draw.

	// CameraInput already ran before the interest update pass (so teleports
	// rebuild the sim region same-frame). Follow-cam still needs a late update
	// after NPCs/Avatar move during object->Update().
	CameraUpdate();

	// Combat freecam: hard-stop after all pan/follow so the drawn frame never
	// overshoots the Avatar-on-screen border (early clamp bounced against WASD).
	if (g_isCombatMode && !g_releaseTourRunning)
		ClampCombatCameraKeepAvatarOnScreen();

	// Rotate U7 glisten bands (224-254); translucent shapes use static xform bake colors
	const double tPal0 = GetTime();
	UpdateRuntimePalette();
	const double palMs = (GetTime() - tPal0) * 1000.0;
	m_msPaletteThisSec += palMs;
	if (palMs > m_maxMsPalette) m_maxMsPalette = palMs;
	g_perf.msPalette += palMs;

	// Terrain::Update rebuilds lighting + ground RT only when dirty (camera tile,
	// day/night, dungeon view, palette step, nearby lights).
	const double tTer0 = GetTime();
	if (g_Terrain)
	{
		g_Terrain->Update();
	}
	const double terMs = (GetTime() - tTer0) * 1000.0;
	m_msTerrainThisSec += terMs;
	if (terMs > m_maxMsTerrain) m_maxMsTerrain = terMs;
	m_terrainUpdateTime = static_cast<int>(terMs);
	g_perf.AddMs(g_perf.msTerrainUp, g_perf.maxMsTerrainUp, terMs);

	const double sectionSum = interestMs + objMs + sortMs + palMs + terMs;
	if (sectionSum > m_maxMsFrameSections) m_maxMsFrameSections = sectionSum;
	if (sectionSum > g_perf.maxMsFrameSections) g_perf.maxMsFrameSections = sectionSum;
	++m_framesThisSec;

	UpdateStats();
	// Show/hide debug tools window based on game mode
	if (m_debugToolsWindow)
	{
		if (m_gameMode == MainStateModes::MAIN_STATE_MODE_SANDBOX && m_showUIElements)
		{
			if (!m_debugToolsWindow->IsVisible())
			{
				// Top of screen, 2px left of the minimap.
				int windowWidth, windowHeight;
				m_debugToolsWindow->GetSize(windowWidth, windowHeight);

				const int minimapLeft = GetScreenWidth() - int(g_minimapSize * g_DrawScale);
				const int x = minimapLeft - windowWidth - 2;
				const int y = 0;

				m_debugToolsWindow->MoveTo(x, y);
				m_debugToolsWindow->Show();
			}
		}
		else
		{
			if (m_debugToolsWindow->IsVisible())
				m_debugToolsWindow->Hide();
		}

		// Update debug tools window
		m_debugToolsWindow->Update();
		UpdateDebugToolsWindow();
		if (m_weatherDebugWindow && m_weatherDebugWindow->IsVisible())
			PositionWeatherDebugWindow();
		UpdateWeatherDebugWindow();
	}

	// Update NPC list window
	if (m_npcListWindow)
	{
		m_npcListWindow->Update(m_npcSchedulesEnabled);
	}

	// Process game input
	UpdateInput();
	UpdateWalkTarget();

	if (g_SpriteEffectSystem)
	{
		g_SpriteEffectSystem->Update(g_Engine->LastFrameInSeconds());
		if (g_WeatherSystem)
		{
			g_WeatherSystem->Update(g_Engine->LastFrameInSeconds());
		}
	}

	if (g_Engine)
	{
		UpdateTestFireworks(g_Engine->LastFrameInSeconds());
	}

	if (m_showObjects)
	{
		UpdatePoolAmbientSounds();
	}

	if (m_barkDuration > 0 && m_barkObject != nullptr)
	{
		m_barkDuration -= g_Engine->LastFrameInSeconds();
		if (m_barkDuration <= 0)
			AdvanceBarkQueue();
	}
	else if (m_barkDuration <= 0 && !m_barkQueue.empty())
	{
		AdvanceBarkQueue();
	}

	if (m_waitTime > 0)
	{
		m_waitTime -= g_Engine->LastFrameInSeconds();
		if (m_waitTime < 0)
		{
			m_waitTime = 0;
			g_ScriptingSystem->ResumeCoroutine(m_luaFunction, { 0 }); // Lua arrays are 1-indexed
		}
	}

	if (m_fadeState == FadeState::FADE_OUT)
	{
		m_fadeTime += g_Engine->LastFrameInSeconds();
		if (m_fadeTime > m_fadeDuration)
		{
			m_fadeTime = m_fadeDuration;
			m_fadeState = FadeState::FADE_NONE;
			// These scripts change scenes under the black; don't let it show
			// before the script fades back in.
			m_fadeHoldBlack = g_releaseTourRunning || m_deathSceneRunning;
		}
		m_currentFadeAlpha = int(255 * (m_fadeTime / m_fadeDuration));
	}

	else if (m_fadeState == FadeState::FADE_IN)
	{
		m_fadeHoldBlack = false;
		m_fadeTime -= g_Engine->LastFrameInSeconds();
		if (m_fadeTime < 0)
		{
			m_fadeTime = 0;
			m_fadeState = FadeState::FADE_NONE;
		}
		m_currentFadeAlpha = int(255 * (m_fadeTime / m_fadeDuration));
	}
	else if (m_fadeHoldBlack && (g_releaseTourRunning || m_deathSceneRunning))
	{
		m_currentFadeAlpha = 255;
	}
	else if (!m_awaitingInitialScheduleSettle)
	{
		m_fadeHoldBlack = false;
		m_currentFadeAlpha = 0;
	}
	// else: hold black (alpha 255) while initial schedule pathfinds drain

	if (m_awaitingInitialScheduleSettle)
	{
		m_currentFadeAlpha = 255;
		m_initialScheduleTimeout += g_Engine->LastFrameInSeconds();

		const bool schedulePassDone = (g_lastScheduleTimeCheck == static_cast<int>(g_scheduleTime));
		size_t queueSize = 0;
		size_t resultsSize = 0;
		{
			std::lock_guard<std::mutex> lk(m_scheduleMutex);
			queueSize = m_schedulePathQueue.size();
		}
		{
			std::lock_guard<std::mutex> lk(m_resultMutex);
			resultsSize = m_scheduleResults.size();
		}
		bool anyPending = false;
		if (schedulePassDone && queueSize == 0 && resultsSize == 0)
		{
			for (const auto& [id, npcData] : g_NPCData)
			{
				(void)id;
				if (!npcData || npcData->m_objectID < 0)
					continue;
				auto it = g_objectList.find(npcData->m_objectID);
				if (it != g_objectList.end() && it->second && it->second->m_pathfindingPending)
				{
					anyPending = true;
					break;
				}
			}
		}

		const bool quiet = schedulePassDone && queueSize == 0 && resultsSize == 0 && !anyPending;
		if (quiet)
			++m_initialScheduleQuietFrames;
		else
			m_initialScheduleQuietFrames = 0;

		constexpr int kQuietFramesNeeded = 3;
		constexpr float kTimeoutSec = 5.0f;
		const bool scheduleReady = m_initialScheduleQuietFrames >= kQuietFramesNeeded
			|| m_initialScheduleTimeout >= kTimeoutSec;
		// Keep the wash up for at least three seconds, and longer if schedules
		// are still settling, so the world does not pop in early.
		const bool plasmaReady = m_newGamePlasmaUntil <= 0.0 || GetTime() >= m_newGamePlasmaUntil;
		if (scheduleReady && plasmaReady)
		{
			m_awaitingInitialScheduleSettle = false;
			m_newGamePlasmaUntil = 0.0;
			EndBusyFrame();
			m_fadeState = FadeState::FADE_IN;
			m_fadeDuration = 1.5f;
			m_fadeTime = 1.5f;
			m_currentFadeAlpha = 255;
			g_SoundSystem->PlayMusic(BuildU7MusicPath(35));
		}
		else if (m_newGamePlasmaUntil > 0.0)
		{
			PumpBusyFrame();
		}
	}

	if (m_gameMode == MainStateModes::MAIN_STATE_MODE_TRINSIC_DEMO)
	{
		if (m_ranIntroScript && g_StateMachine->GetCurrentState() == STATE_CONVERSATIONSTATE)
		{
			m_introScriptRunning = true;
		}
		else if (!m_ranIntroScript
			&& !m_awaitingInitialScheduleSettle
			&& m_fadeState != FadeState::FADE_IN
			&& m_currentFadeAlpha == 0)
		{
			// Start the cutscene only after the title→game fade-in has finished.
			m_ranIntroScript = true;
			NPCDebugPrint(g_ScriptingSystem->CallScript("utility_intro_script", { 1, 0 }));
		}
	}

	if (int(g_terrainUnderMousePointer.x / 16) == 66 && int(g_terrainUnderMousePointer.z / 16 == 137) && g_ScriptingSystem->GetFlag(60) == false)
	{
		g_ScriptingSystem->SetFlag(60, true);
	}

	// Hover-bark disabled: it interfered with using objects. Object info is
	// shown via single-click tooltip instead (ShowObjectInfoTooltip).
	// if (g_objectUnderMousePointer == m_previousObjectUnderMousePointer && g_allowInput && g_mouseOverUI == false)
	// {
	// 	m_barkTimer -= g_Engine->LastFrameInSeconds();
	// 	if (m_barkTimer <= 0)
	// 	{
	// 		Bark(g_objectUnderMousePointer, GetObjectDisplayName(g_objectUnderMousePointer), 1.0f);
	// 	}
	// }
	// else
	// {
	// 	m_previousObjectUnderMousePointer = g_objectUnderMousePointer;
	// 	m_barkTimer = 1.25f;
	// }

	UpdateObjectInfoTooltip();

	// A conversation or another screen opens next frame. This state gets no more
	// updates until it closes, so it cannot let go of the pointer later.
	if (g_StateMachine->HasPendingTransition())
		CancelCameraDrag();
}

void MainState::OpenGump(int id)
{
	for (const auto& gump : g_gumpManager->m_GumpList)
	{
		if (gump.get()->GetContainerId() == id)
		{
			return; // Do not double-gump.
		}
	}

	auto gump = std::make_shared<Gump>();

	gump->SetContainerId(id);
	gump->OnEnter();

	g_gumpManager->AddGump(gump);
}

void MainState::OpenSpellbookGump(int npcId)
{
	// Check if this NPC already has a spellbook gump open
	for (auto& gump : g_gumpManager->m_GumpList)
	{
		GumpSpellbook* spellbook = dynamic_cast<GumpSpellbook*>(gump.get());
		if (spellbook && spellbook->GetNpcId() == npcId)
		{
			Log("MainState::OpenSpellbookGump - Spellbook already open for NPC " + std::to_string(npcId));
			return; // Spellbook already open for this NPC
		}
	}

	Log("MainState::OpenSpellbookGump - Creating spellbook gump for NPC " + std::to_string(npcId));
	auto spellbookGump = std::make_shared<GumpSpellbook>();
	spellbookGump->Setup(npcId);
	spellbookGump->Init();
	spellbookGump->OnEnter();
	g_gumpManager->AddGump(spellbookGump);
}

bool MainState::HasAnyPaperdollOpen() const
{
	for (const auto& gump : g_gumpManager->m_GumpList)
	{
		if (dynamic_cast<GumpPaperdoll*>(gump.get()))
		{
			return true;
		}
	}
	return false;
}

GumpPaperdoll* MainState::FindPaperdollByNpcId(int npcId) const
{
	for (const auto& gump : g_gumpManager->m_GumpList)
	{
		GumpPaperdoll* paperdoll = dynamic_cast<GumpPaperdoll*>(gump.get());
		if (paperdoll && paperdoll->GetNpcId() == npcId)
		{
			return paperdoll;
		}
	}
	return nullptr;
}

void MainState::TogglePaperdoll(int npcId)
{
	Log("TogglePaperdoll for NPC " + std::to_string(npcId));

	// Check if paperdoll already open for this NPC
	GumpPaperdoll* existing = FindPaperdollByNpcId(npcId);

	if (existing)
	{
		// Close existing paperdoll
		Log("Closing existing paperdoll for NPC " + std::to_string(npcId));
		existing->OnExit();
		return;
	}

	// Create new paperdoll
	Log("Creating new paperdoll for NPC " + std::to_string(npcId));
	auto paperdoll = std::make_shared<GumpPaperdoll>();
	paperdoll->Setup(npcId);
	paperdoll->OnEnter();
	g_gumpManager->AddGump(paperdoll);
}

void MainState::OpenMinimapGump(int npcId)
{
	// Check if a minimap gump is already open
	for (auto& gump : g_gumpManager->m_GumpList)
	{
		GumpMinimap* minimap = dynamic_cast<GumpMinimap*>(gump.get());
		if (minimap)
		{
			Log("MainState::OpenMinimapGump - Minimap already open, closing it");
			minimap->OnExit();
			return; // Close existing minimap
		}
	}

	Log("MainState::OpenMinimapGump - Creating minimap gump for NPC " + std::to_string(npcId));
	auto minimapGump = std::make_shared<GumpMinimap>();
	minimapGump->Setup(npcId);
	minimapGump->Init();
	minimapGump->OnEnter();
	g_gumpManager->AddGump(minimapGump);
}

void MainState::OpenStatsGump(int npcId)
{
	// Check if this NPC already has a stats gump open
	for (auto& gump : g_gumpManager->m_GumpList)
	{
		GumpStats* stats = dynamic_cast<GumpStats*>(gump.get());
		if (stats && stats->GetNpcId() == npcId)
		{
			Log("MainState::OpenStatsGump - Stats already open for NPC " + std::to_string(npcId));
			return; // Stats already open for this NPC
		}
	}

	Log("MainState::OpenStatsGump - Creating stats gump for NPC " + std::to_string(npcId));
	auto statsGump = std::make_shared<GumpStats>();
	statsGump->Setup(npcId);
	statsGump->Init();
	statsGump->OnEnter();
	g_gumpManager->AddGump(statsGump);
}

bool MainState::CanSaveNow(std::string& outReason) const
{
	if (m_introScriptRunning)
	{
		outReason = "the opening is still playing";
		return false;
	}
	if (!g_allowInput)
	{
		outReason = "a scene is playing";
		return false;
	}
	if (g_Player && g_Player->GetAvatarObject() && g_Player->GetAvatarObject()->IsInUsecodeScript())
	{
		outReason = "the Avatar is busy";
		return false;
	}
	outReason.clear();
	return true;
}

void MainState::OpenLoadSaveGump()
{
	if (!IsSaveLoadAllowed())
	{
		AddConsoleString("Saving and loading are disabled in Sandbox mode.", YELLOW);
		return;
	}
	Log("MainState::OpenLoadSaveGump - Pushing load/save state");
	g_StateMachine->PushState(STATE_LOADSAVESTATE);
}

void MainState::Draw()
{
	// New-game moongate. The world fade-in starts once this hold ends.
	if (m_newGamePlasmaUntil > 0.0)
	{
		DrawBusyWash();
		return;
	}

	// Legacy stencil outlines need the default framebuffer (RenderTextures often
	// lack a working stencil). Screen-space / pixelated modes use a world RT.
	const bool worldToRT = g_useScreenSpaceMeshOutline || g_pixelated;
	if (worldToRT)
		BeginTextureMode(GetWorldRenderTarget());

	// FP horizon stop (sky clear); third-person stays black via GetSkyClearColor.
	ClearBackground(g_WeatherSystem ? g_WeatherSystem->GetSkyClearColor() : Color{ 0, 0, 0, 255 });

	BeginWorldMode3D(g_camera);

	// FP-only sky fill + high cloud billboards behind terrain (Weather 07).
	if (g_WeatherSystem)
	{
		g_WeatherSystem->DrawSkyLayer(g_camera, true); // hemisphere; Title keeps panel via DrawGameWorldFrame
	}

	// A* timing deltas (telemetry; does not affect draw)
	uint64_t totalCalls = g_pathfindingSystem ? g_pathfindingSystem->m_astarTotalCalls.load() : 0;
	uint64_t totalMs = g_pathfindingSystem ? g_pathfindingSystem->m_astarTotalMs.load() : 0;
	uint64_t callsDelta = totalCalls - m_lastAstarTotalCalls;
	uint64_t msDelta = totalMs - m_lastAstarTotalMs;
	double avgAstarMs = callsDelta ? (double)msDelta / (double)callsDelta : 0.0;
	(void)avgAstarMs;
	m_lastAstarTotalCalls = totalCalls;
	m_lastAstarTotalMs = totalMs;

	// Shared terrain + object path (same as Conversation/Options overlays).
	DrawGameWorld(m_showObjects);

	// Hovering the Avatar or any other party member is an inventory drop target
	// (backpack handoff in GumpManager) — skip the world placement ghost.
	const bool hoveringPartyInventoryTarget =
		g_objectUnderMousePointer != nullptr
		&& g_Player
		&& g_objectUnderMousePointer->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC
		&& g_Player->NPCIDInParty(g_objectUnderMousePointer->m_NPCID);

	if (g_gumpManager->m_draggingObject && !g_gumpManager->m_isMouseOverGump && !hoveringPartyInventoryTarget)
	{
		U7Object* draggedObject = nullptr;
		{
			auto it = g_objectList.find(g_gumpManager->m_draggedObjectId);
			if (it != g_objectList.end()) draggedObject = it->second.get();
		}
		if (draggedObject && draggedObject->m_objectData && draggedObject->m_shapeData)
		{
			// SE-origin placement (matches SetPos / pathfinding footprints):
			// m_Pos is the SE corner tile; box extends west/north by TFA width/depth.
			const float w = std::max(1.0f, draggedObject->m_objectData->m_width);
			const float d = std::max(1.0f, draggedObject->m_objectData->m_depth);
			const float h = std::max(0.1f, draggedObject->m_objectData->m_height);

			// Prefer the Avatar's floor so indoor drops don't jump onto roofs /
			// upper stories (same idea as click-to-walk surface selection).
			// F7 hack moving: ignore floor band so you can place on any story.
			const bool hackMove = HackMoveEnabled();
			U7Object* avatar = g_Player ? g_Player->GetAvatarObject() : nullptr;
			float preferY = 0.0f;
			if (avatar)
				preferY = avatar->m_Pos.y;
			else
			{
				const float origY = g_gumpManager->m_draggedObjectOriginalPos.y;
				if (origY > -100.0f)
					preferY = origY;
			}

			// Roof / mountain-top decks are standable for walking, but while the
			// Avatar is below them the drop ghost must not snap onto them
			// (indoor gambling tables; dungeon mountain ceilings).
			auto isRoofAboveAvatar = [&](U7Object* obj) -> bool {
				if (hackMove || !obj || !obj->m_objectData)
					return false;
				const int shape = obj->m_ObjectType;
				if (!PathfindingSystem::IsRoofShape(shape)
					&& !PathfindingSystem::IsMountainTopShape(shape))
					return false;
				const float top = PathfindingSystem::GetObjectSurfaceY(obj);
				return top > preferY + 0.75f;
			};

			// Placement XZ must NOT use the y=0 ground pick alone: aiming at the top
			// of a crate stack makes that ray hit ground beside the stack, so the
			// ghost never sits on the upper crate. Intersect a horizontal plane at
			// the hovered support top (or Avatar feet) instead.
			U7Object* hoverForPick = g_objectUnderMousePointer;
			if (hoverForPick == draggedObject || hoverForPick == avatar ||
			    (hoverForPick && (hoverForPick->m_isContained ||
			     hoverForPick->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC ||
			     hoverForPick->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_MONSTER ||
			     hoverForPick->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_EGG ||
			     isRoofAboveAvatar(hoverForPick))))
			{
				hoverForPick = nullptr;
			}
			float pickPlaneY = preferY;
			if (hoverForPick && hoverForPick->m_objectData)
				pickPlaneY = PathfindingSystem::GetObjectSurfaceY(hoverForPick);

			int seTileX = (int)floorf(g_terrainUnderMousePointer.x);
			int seTileZ = (int)floorf(g_terrainUnderMousePointer.z);
			{
				Ray ray = GetMouseRay(GetWorldPickScreenPosition(), g_camera);
				const float denom = ray.direction.y;
				if (fabsf(denom) > 0.0001f)
				{
					const float t = (pickPlaneY - ray.position.y) / denom;
					if (t >= 0.0f)
					{
						const Vector3 hit = Vector3Add(ray.position, Vector3Scale(ray.direction, t));
						if (hit.x >= 0.0f && hit.x < 3072.0f && hit.z >= 0.0f && hit.z < 3072.0f)
						{
							seTileX = (int)floorf(hit.x);
							seTileZ = (int)floorf(hit.z);
						}
					}
				}
			}
			// Stacking same-size crates: snap SE to the hovered object's SE so the
			// ghost locks on instead of sliding off the footprint.
			if (hoverForPick)
			{
				const float hw = std::max(1.0f, hoverForPick->m_objectData->m_width);
				const float hd = std::max(1.0f, hoverForPick->m_objectData->m_depth);
				if (fabsf(hw - w) < 0.1f && fabsf(hd - d) < 0.1f)
				{
					seTileX = (int)floorf(hoverForPick->m_Pos.x);
					seTileZ = (int)floorf(hoverForPick->m_Pos.z);
				}
			}

			const int minTileX = seTileX - (int)w + 1;
			const int minTileZ = seTileZ - (int)d + 1;

			// Floor band (floors/roofs): stay near the Avatar's story indoors so
			// drops don't jump onto roofs. Object-stack band: allow crate stairs
			// (~5 high) even when the tile is flagged interior (cheat-room climb).
			// Dungeon tiles are not IsInteriorTile (that flag is building roofs),
			// but mountain ceilings must use the indoor band / ceiling clamp.
			bool underDungeonCeiling = g_dungeonViewActive;
			float dungeonCeilY = -1.0f;
			if (g_pathfindingSystem)
			{
				if (avatar)
				{
					const int ax = static_cast<int>(std::floor(avatar->m_Pos.x));
					const int az = static_cast<int>(std::floor(avatar->m_Pos.z));
					const int ceilLift = g_pathfindingSystem->GetDungeonCeilingAt(ax, az);
					if (ceilLift >= 0 && avatar->m_Pos.y < static_cast<float>(ceilLift) - 0.15f)
					{
						underDungeonCeiling = true;
						dungeonCeilY = static_cast<float>(ceilLift);
					}
				}
				if (!underDungeonCeiling
					&& g_pathfindingSystem->IsDungeonTile(seTileX, seTileZ))
				{
					underDungeonCeiling = true;
					const int ceilLift = g_pathfindingSystem->GetDungeonCeilingAt(seTileX, seTileZ);
					if (ceilLift >= 0)
						dungeonCeilY = static_cast<float>(ceilLift);
				}
			}
			const bool outdoorDrop = g_pathfindingSystem &&
				!g_pathfindingSystem->IsInteriorTile(seTileX, seTileZ) &&
				!underDungeonCeiling;
			const float kFloorBandUp = outdoorDrop ? 8.0f : 3.5f;
			constexpr float kStackOnObjectUp = 8.0f; // ~5 crate-heights from feet
			constexpr float kFloorBandDown = 0.5f;
			const float bandMin = hackMove ? -1000.0f : (preferY - kFloorBandDown);
			float bandMax = hackMove ? 1000.0f : (preferY + kFloorBandUp);
			float stackBandMax = hackMove ? 1000.0f : (preferY + kStackOnObjectUp);
			// Never offer supports at/above the mountain ceiling while underground.
			if (!hackMove && dungeonCeilY >= 0.0f)
			{
				const float ceilCap = dungeonCeilY - 0.25f;
				if (bandMax > ceilCap)
					bandMax = ceilCap;
				if (stackBandMax > ceilCap)
					stackBandMax = ceilCap;
			}

			float stackY = preferY;

			// Gather candidate support tops + objects in the footprint (for overhangs).
			std::vector<float> supportTops;
			struct FootprintObj { float base; float top; };
			std::vector<FootprintObj> footprintObjs;
			supportTops.push_back(preferY); // bare floor / feet level always allowed

			if (g_pathfindingSystem)
			{
				for (int tz = minTileZ; tz <= seTileZ; ++tz)
				{
					for (int tx = minTileX; tx <= seTileX; ++tx)
					{
						if (tx < 0 || tz < 0 || tx >= 3072 || tz >= 3072)
							continue;
						// Walkable floors: tighter story band. Skip roof heights
						// above the Avatar — those are walkable but not drop targets indoors.
						const auto overlapping = g_pathfindingSystem->GetOverlappingObjects(tx, tz);
						for (float hy : g_pathfindingSystem->GetWalkableSurfaceHeights(tx, tz))
						{
							if (hy < bandMin || hy > bandMax)
								continue;
							bool roofAbove = false;
							if (!hackMove)
							{
								for (const auto& o : overlapping)
								{
									if (!o.obj)
										continue;
									const int shape = o.obj->m_ObjectType;
									if (!PathfindingSystem::IsRoofShape(shape)
										&& !PathfindingSystem::IsMountainTopShape(shape))
										continue;
									const float roofTop = PathfindingSystem::GetObjectSurfaceY(o.obj);
									if (fabsf(roofTop - hy) <= 0.15f && roofTop > preferY + 0.75f)
									{
										roofAbove = true;
										break;
									}
								}
							}
							if (!roofAbove)
								supportTops.push_back(hy);
						}
						for (const auto& o : overlapping)
						{
							U7Object* obj = o.obj;
							if (!obj || obj == draggedObject || !obj->m_objectData || obj->m_isContained)
								continue;
							if (obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC ||
							    obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_MONSTER ||
							    obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_EGG)
								continue;
							if (isRoofAboveAvatar(obj))
								continue;

							const float top = PathfindingSystem::GetObjectSurfaceY(obj);
							const float base = obj->m_Pos.y;
							footprintObjs.push_back({ base, top });
							// Object tops (crates, tables): allow taller stacks.
							if (top >= bandMin && top <= stackBandMax)
								supportTops.push_back(top);
						}
					}
				}
			}

			// Overhang above a support top = lowest object *base* above that top
			// (mantle over hearth). Stacked crates are NOT overhangs: their bases
			// sit below the top you're stacking on.
			auto overheadAbove = [&](float supportTop) -> float {
				float oh = stackBandMax + 10.0f;
				for (const FootprintObj& fo : footprintObjs)
				{
					if (fo.base > supportTop + 0.05f && fo.base < oh)
						oh = fo.base;
				}
				return oh;
			};

			// Object under cursor wins when it's a valid support (hearth vs mantle).
			U7Object* hover = g_objectUnderMousePointer;
			bool haveStackY = false;
			if (hover && hover != draggedObject && hover->m_objectData &&
			    hover->m_UnitType != U7Object::UnitTypes::UNIT_TYPE_NPC &&
			    hover->m_UnitType != U7Object::UnitTypes::UNIT_TYPE_MONSTER &&
			    hover->m_UnitType != U7Object::UnitTypes::UNIT_TYPE_EGG &&
			    !hover->m_isContained &&
			    !isRoofAboveAvatar(hover))
			{
				const float top = PathfindingSystem::GetObjectSurfaceY(hover);
				if (top >= bandMin && top <= stackBandMax &&
				    top + h <= overheadAbove(top) + 0.05f)
				{
					stackY = top;
					haveStackY = true;
				}
			}

			// Otherwise pick the highest support that still fits under overhangs.
			// (Fits dough on the hearth under the mantle; won't pick the mantle itself
			// unless the cursor is on it and clearance allows.)
			if (!haveStackY)
			{
				float best = preferY;
				bool found = false;
				for (float hy : supportTops)
				{
					if (hy < bandMin || hy > stackBandMax)
						continue;
					if (hy + h > overheadAbove(hy) + 0.05f)
						continue; // object would intersect the overhang
					if (!found || hy > best)
					{
						best = hy;
						found = true;
					}
				}
				stackY = found ? best : preferY;
			}

			Vector3 sePos = { (float)seTileX, stackY, (float)seTileZ };

			// --- Placement validity: only wall-like solids block (not furniture) ---
			// F7 hack moving: skip blockers / LOS / indoor-outdoor — drop anywhere.
			bool dropValid = true;
			const float bodyMin = stackY + 0.05f;
			const float bodyMax = stackY + h;

			if (!hackMove)
			{
				// Tall vertical blockers (walls/columns). Short furniture/hearths/tables
				// must not forbid placing beside or under a shelf gap.
				auto isWallLikeBlocker = [&](U7Object* obj) -> bool
				{
					if (!obj || !obj->m_objectData || obj == draggedObject)
						return false;
					if (obj->m_isContained)
						return false;
					if (obj->m_objectData->m_isDoor)
						return false;
					const int shapeID = obj->m_shapeData ? obj->m_shapeData->GetShape() : -1;
					if (shapeID >= 0 && PathfindingSystem::IsPassThroughObject(shapeID))
						return false;
					if (shapeID >= 0 && PathfindingSystem::IsNonBlockingWalkSurface(shapeID))
						return false;
					if (shapeID >= 0 && (PathfindingSystem::IsRoofShape(shapeID)
						|| PathfindingSystem::IsMountainTopShape(shapeID)))
						return false;
					if (g_pathfindingSystem)
					{
						const ObjectWalkability walk = g_pathfindingSystem->GetObjectWalkability(shapeID, obj);
						if (walk == OW_WALKABLE || walk == OW_DOOR || walk == OW_CLIMBABLE)
							return false;
					}
					if (!obj->m_objectData->m_isNotWalkable)
						return false;

					const float surfaceY = PathfindingSystem::GetObjectSurfaceY(obj);
					const float baseY = obj->m_Pos.y;
					const float volH = surfaceY - baseY;

					// Short counters/hearths/mantle slabs — not walls.
					if (volH < 2.25f)
						return false;

					// Resting on this object's top.
					if (fabsf(surfaceY - stackY) <= 0.08f)
						return false;

					// Need real vertical overlap with the dropped object (not a hairline touch).
					constexpr float kEps = 0.12f;
					return surfaceY > bodyMin + kEps && baseY < bodyMax - kEps;
				};

				if (g_pathfindingSystem)
				{
					for (int tz = minTileZ; tz <= seTileZ && dropValid; ++tz)
					{
						for (int tx = minTileX; tx <= seTileX && dropValid; ++tx)
						{
							if (tx < 0 || tz < 0 || tx >= 3072 || tz >= 3072)
							{
								dropValid = false;
								break;
							}
							for (const auto& o : g_pathfindingSystem->GetOverlappingObjects(tx, tz))
							{
								if (isWallLikeBlocker(o.obj))
								{
									dropValid = false;
									break;
								}
							}
						}
					}

					// LOS through walls only (furniture must not block).
					if (dropValid && avatar)
					{
						const int ax = (int)floorf(avatar->m_Pos.x);
						const int az = (int)floorf(avatar->m_Pos.z);
						const int dx = seTileX - ax;
						const int dz = seTileZ - az;
						const int steps = std::max(std::abs(dx), std::abs(dz));
						// Skip LOS for adjacent drops — same-room furniture clutter.
						if (steps > 2)
						{
							for (int i = 1; i < steps && dropValid; ++i) // exclude endpoints
							{
								const int tx = ax + (dx * i) / steps;
								const int tz = az + (dz * i) / steps;
								for (const auto& o : g_pathfindingSystem->GetOverlappingObjects(tx, tz))
								{
									if (isWallLikeBlocker(o.obj))
									{
										dropValid = false;
										break;
									}
								}
							}
						}

						// Indoor → outdoor leak: only when dropping farther away.
						if (dropValid && steps > 3 && g_pathfindingSystem->IsInteriorTile(ax, az))
						{
							if (!g_pathfindingSystem->IsInteriorTile(seTileX, seTileZ))
								dropValid = false;
						}
					}
				}
			}

			BoundingBox box;
			box.min = Vector3{ sePos.x + (-w + 1.0f), sePos.y, sePos.z + (-d + 1.0f) };
			box.max = Vector3{ box.min.x + w, sePos.y + h, box.min.z + d };

			DrawBoundingBox(box, dropValid ? WHITE : RED);
			g_gumpManager->m_dropPosition = sePos;
			g_gumpManager->m_dropValid = dropValid;
		}
	}

	// Draw pathfinding debug overlay (tile-level - shows objects)
	if (m_showPathfindingDebug)
	{
		float lowerBound = 0.0f;
		if (m_heightCutoff == 4.0f) lowerBound = 0.0f;
		else if (m_heightCutoff == 10.0f) lowerBound = 4.0f;
		else if (m_heightCutoff == 16.0f) lowerBound = 10.0f;

		g_pathfindingSystem->DrawDebugOverlayTileLevel(lowerBound, m_heightCutoff);
	}

	// F10: chunk canReach graph — center→center lines on the ground near the camera.
	if (m_showPathfindingDebug && g_pathfindingSystem)
	{
		constexpr int kChunkRadius = 10; // chunks around camera target
		constexpr float kLineY = 0.12f;
		const int camCx = std::clamp((int)g_camera.target.x / 16, 0, 191);
		const int camCz = std::clamp((int)g_camera.target.z / 16, 0, 191);
		const Color reachColor = Color{ 0, 220, 255, 220 }; // Cyan = clear center hop

		for (int cz = camCz - kChunkRadius; cz <= camCz + kChunkRadius; ++cz)
		{
			for (int cx = camCx - kChunkRadius; cx <= camCx + kChunkRadius; ++cx)
			{
				if (cx < 0 || cx >= 192 || cz < 0 || cz >= 192)
					continue;

				const ChunkInfo& chunk = g_pathfindingSystem->m_chunkInfoMap[cx][cz];
				const Vector3 from = {
					(float)(cx * 16 + 8),
					kLineY,
					(float)(cz * 16 + 8)
				};

				// Small marker at chunk center so isolated nodes are still visible.
				DrawCube(from, 0.9f, 0.08f, 0.9f, Color{ 255, 255, 255, 180 });

				for (int dir = 0; dir < 8; ++dir)
				{
					if (!chunk.canReach[dir])
						continue;

					const Vector2 d = g_DirVectors[dir];
					const int ncx = cx + (int)d.x;
					const int ncz = cz + (int)d.y;
					if (ncx < 0 || ncx >= 192 || ncz < 0 || ncz >= 192)
						continue;

					// Draw to the midpoint so asymmetric edges still show without
					// fully double-drawing reciprocal canReach pairs.
					const Vector3 to = {
						(float)(ncx * 16 + 8),
						kLineY,
						(float)(ncz * 16 + 8)
					};
					const Vector3 mid = {
						(from.x + to.x) * 0.5f,
						kLineY,
						(from.z + to.z) * 0.5f
					};
					// Cylinder instead of DrawLine3D — GL lines are 1px and hard to see.
					DrawCylinderEx(from, mid, 0.35f, 0.35f, 6, reachColor);
				}
			}
		}
	}

	// F10: draw the sticky-selected NPC/monster path (click an NPC to select).
	if (m_showPathfindingDebug && m_pathDebugNpcObjectId >= 0)
	{
		U7Object* debugNpc = nullptr;
		auto it = g_objectList.find(m_pathDebugNpcObjectId);
		if (it != g_objectList.end())
			debugNpc = it->second.get();

		if (!debugNpc)
		{
			m_pathDebugNpcObjectId = -1;
			if (g_pathfindingSystem)
				g_pathfindingSystem->ClearFrozenSearchGraph();
		}
		else
		{
			// Highlight the selected unit.
			Vector3 selPos = debugNpc->m_centerPoint;
			selPos.y += 1.2f;
			DrawCircle3D(selPos, 0.7f, Vector3{ 0.0f, 1.0f, 0.0f }, 360.0f, MAGENTA);

			// Failed A* visited graph (frozen until success / reselect / F10 off).
			// Cap + camera-cull draws — full 5k+ DrawCube/frame was crashing/hanging.
			if (g_pathfindingSystem &&
				g_pathfindingSystem->GetFrozenSearchObjectId() == m_pathDebugNpcObjectId &&
				g_pathfindingSystem->HasFrozenSearchGraph())
			{
				const auto& visited = g_pathfindingSystem->GetFrozenSearchVisited();
				const Color visitColor = Color{ 180, 60, 255, 200 }; // Purple = explored
				const Vector3 cam = g_camera.target;
				constexpr float kCullRadius = 96.0f;
				constexpr float kCullRadiusSq = kCullRadius * kCullRadius;
				constexpr size_t kMaxDraw = 1800;

				const size_t n = visited.size();
				const size_t stride = (n > kMaxDraw) ? ((n + kMaxDraw - 1) / kMaxDraw) : 1;
				size_t drawn = 0;
				for (size_t i = 0; i < n; i += stride)
				{
					const Vector3& v = visited[i];
					const float dx = v.x - cam.x;
					const float dz = v.z - cam.z;
					if (dx * dx + dz * dz > kCullRadiusSq)
						continue;
					DrawCube(Vector3{ v.x, v.y + 0.08f, v.z }, 0.55f, 0.06f, 0.55f, visitColor);
					++drawn;
					if (drawn >= kMaxDraw)
						break;
				}

				// Always draw start / closest / goal so the sink is obvious even when culled.
				if (g_pathfindingSystem->HasFrozenSearchMarkers())
				{
					const Vector3 start = g_pathfindingSystem->GetFrozenSearchStart();
					const Vector3 closest = g_pathfindingSystem->GetFrozenSearchClosest();
					const Vector3 goal = g_pathfindingSystem->GetFrozenSearchGoal();

					DrawCube(Vector3{ start.x, start.y + 0.4f, start.z }, 1.1f, 0.5f, 1.1f, YELLOW);
					DrawCube(Vector3{ closest.x, closest.y + 0.5f, closest.z }, 1.2f, 0.6f, 1.2f, RED);
					DrawCube(Vector3{ goal.x, goal.y + 0.4f, goal.z }, 1.1f, 0.5f, 1.1f, GREEN);
					DrawLine3D(
						Vector3{ start.x, start.y + 0.5f, start.z },
						Vector3{ closest.x, closest.y + 0.5f, closest.z },
						ORANGE);
					DrawLine3D(
						Vector3{ closest.x, closest.y + 0.5f, closest.z },
						Vector3{ goal.x, goal.y + 0.5f, goal.z },
						RED);
				}
			}

			const auto& wps = debugNpc->m_pathWaypoints;
			if (!wps.empty())
			{
				const Color pathColor = debugNpc->m_isSchedulePath
					? Color{ 255, 140, 0, 255 }   // Orange = schedule
					: Color{ 50, 120, 255, 255 }; // Blue = activity
				const Color currentColor = Color{ 255, 255, 0, 255 }; // Yellow = current target wp
				const Color destColor = Color{ 0, 255, 80, 255 };     // Green = final dest

				// Line from NPC to current waypoint, then along remaining path.
				Vector3 prev = debugNpc->m_Pos;
				prev.y += 0.15f;
				for (size_t i = 0; i < wps.size(); ++i)
				{
					Vector3 wp = wps[i];
					wp.y += 0.15f;

					Color lineColor = pathColor;
					if ((int)i == debugNpc->m_currentWaypointIndex)
						lineColor = currentColor;
					else if (i + 1 == wps.size())
						lineColor = destColor;

					DrawLine3D(prev, wp, lineColor);

					Color cubeColor = pathColor;
					if ((int)i < debugNpc->m_currentWaypointIndex)
						cubeColor = Color{ 80, 80, 80, 200 }; // Already-passed waypoints
					else if ((int)i == debugNpc->m_currentWaypointIndex)
						cubeColor = currentColor;
					else if (i + 1 == wps.size())
						cubeColor = destColor;

					DrawCube(Vector3{ wp.x, wp.y, wp.z }, 0.85f, 0.12f, 0.85f, cubeColor);
					prev = wp;
				}
			}
		}
	}

	if (g_isCombatMode)
		DrawCombatSelectionCircles();

	if (g_isCombatMode && m_combatMode)
		m_combatMode->DrawWorld(*this);

	DrawGroundSpellTargetMarker();
	DrawWalkTargetMarker();

	// With the screen-space outline, fireworks go on after it (below), or the
	// outline pass draws other objects' black edges over the sparks.
	if (!worldToRT)
		DrawTestFireworks();

	EndMode3D();

	if (worldToRT)
	{
		EndTextureMode();
		DrawMeshOutlineIdPass(m_showObjects);
		BlitWorldWithMeshOutline();

		// Light in the air, in front of everything: no depth test.
		BeginWorldMode3D(g_camera);
		rlDisableDepthTest();
		DrawTestFireworks();
		rlEnableDepthTest();
		EndMode3D();
	}

	float ratio = float(g_Engine->m_ScreenWidth) / float(g_Engine->m_RenderWidth);

	//  Draw the GUI
	BeginTextureMode(g_guiRenderTarget);
	ClearBackground({ 0, 0, 0, 0 });

	// Set custom blend mode to preserve destination alpha while blending RGB
	rlSetBlendMode(BLEND_CUSTOM_SEPARATE);
	rlSetBlendFactorsSeparate(RL_SRC_ALPHA, RL_ONE_MINUS_SRC_ALPHA, RL_ONE, RL_ONE_MINUS_SRC_ALPHA, RL_FUNC_ADD, RL_MAX);

	// Weather (fog/precip/sparkle) under HUD chrome and gumps — not over paperdoll/stats.
	if (g_WeatherSystem)
	{
		g_WeatherSystem->Draw(g_camera);
	}

	//  Draw the minimap and marker

	if (!m_paused && m_showUIElements)
	{
		DrawConsole();

		//  Draw XY coordinates below the minimap
		string minimapXY = "X: " + to_string(int(g_camera.target.x)) + " Y: " + to_string(int(g_camera.target.z)) + " ";
		float textWidth = MeasureText(minimapXY.c_str(), g_Font->baseSize);
		DrawTextEx(*g_SmallFont, minimapXY.c_str(), Vector2{ 640.0f - g_minimapSize, g_minimapSize * 1.05f }, g_SmallFont->baseSize, 1, WHITE);

		string timeString = "Time: " + to_string(g_hour) + ":" + (g_minute < 10 ? "0" : "") + to_string(g_minute) + " (" + to_string(g_scheduleTime) + ")";
		DrawTextEx(*g_SmallFont, timeString.c_str(), Vector2{ 640.0f - g_minimapSize, g_minimapSize * 1.05f + g_SmallFont->baseSize }, g_SmallFont->baseSize, 1, WHITE);

		static const char* kMonthAbbr[12] = {
			"Jan", "Feb", "Mar", "Apr", "May", "Jun",
			"Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
		};
		const unsigned int mon = (g_month < 1u) ? 1u : ((g_month > 12u) ? 12u : g_month);
		string dateString = "Date: " + string(g_dayOfMonth < 10 ? "0" : "") + to_string(g_dayOfMonth)
			+ "/" + kMonthAbbr[mon - 1u];
		DrawTextEx(*g_SmallFont, dateString.c_str(), Vector2{ 640.0f - g_minimapSize, g_minimapSize * 1.05f + 2 * g_SmallFont->baseSize }, g_SmallFont->baseSize, 1, WHITE);

		// Draw character panel below xy/time
		DrawStats();

		// Object info tooltip sits just left of the party column.
		DrawObjectInfoTooltip();

		//  Draw version number in lower-right
		DrawOutlinedText(g_SmallFont, g_version.c_str(), Vector2{ 600, 340 + StatsPanelExtraHeight() }, g_SmallFont.get()->baseSize, 1, WHITE);

		//DrawOutlinedText(g_SmallFont, to_string(1000 * g_Engine->LastUpdateInSeconds()), Vector2{ 10, 240 }, g_SmallFont.get()->baseSize, 1, WHITE);

		// Draw FPS counter next to version
		//int fps = int(1.0f / g_Engine->LastUpdateInSeconds());
		//string fpsText = "FPS: " + to_string(fps);
		//Color fpsColor = fps >= 60 ? GREEN : (fps >= 30 ? YELLOW : RED);
		//DrawOutlinedText(g_SmallFont, fpsText.c_str(), Vector2{ 520, 340 }, g_SmallFont.get()->baseSize, 1, fpsColor);

		// Clamp camera coordinates to valid world bounds before accessing g_World
		int worldX = int(g_camera.target.x);
		int worldZ = int(g_camera.target.z);
		if (worldX < 0) worldX = 0;
		if (worldX >= 3072) worldX = 3071;
		if (worldZ < 0) worldZ = 0;
		if (worldZ >= 3072) worldZ = 3071;

		unsigned short shapeframe = g_World[worldZ][worldX];
		int shape = shapeframe & 0x3ff;

		if (m_gameMode == MainStateModes::MAIN_STATE_MODE_SANDBOX && m_showPerfCounter)
		{
			DrawPerfCounter(g_guiFont.get(), 0);
		}
	}

	float xoffset = g_Engine->m_ScreenWidth - float(g_minimapSize * g_DrawScale);

	// Draw bark text if active
	if (m_barkDuration > 0 && m_barkObject != nullptr && m_barkObject->m_shapeData != nullptr)
	{
		// If auto-update is enabled, regenerate bark text from current object state
		if (m_barkAutoUpdate)
		{
			m_barkText = GetObjectDisplayName(m_barkObject);
		}

		Vector3 textPos = { m_barkObject->m_Pos.x, m_barkObject->m_Pos.y + m_barkObject->m_shapeData->m_Dims.y, m_barkObject->m_Pos.z };

		// Convert 3D world position to 2D screen coordinates
		Vector2 screenPos = GetWorldToScreen(textPos, g_camera);
		screenPos.x /= g_DrawScale;
		screenPos.x = int(screenPos.x);
		screenPos.y /= g_DrawScale;
		screenPos.y = int(screenPos.y);
		screenPos.y -= g_ConversationFont->baseSize * 1.5f; // Offset above the object

		int xoffset = 8 * g_DrawScale;
		float width = MeasureTextEx(*g_ConversationFont, m_barkText.c_str(), g_ConversationFont->baseSize, 1).x + xoffset;
		screenPos.x -= width / 2;
		float height = g_ConversationFont->baseSize * 1.2;

		DrawRectangleRounded({ screenPos.x, screenPos.y, width, height }, 5, 100, { 0, 0, 0, 192 });
		DrawTextEx(*g_ConversationFont, m_barkText.c_str(), { float(screenPos.x) + xoffset / 2, float(screenPos.y) + (height * .1f) }, g_ConversationFont->baseSize, 1, YELLOW);
	}

	// Pulse a ring around the Object Finder result the camera just jumped to
	if (!m_finderObjectIds.empty() && GetTime() - m_finderJumpTime < 3.0)
	{
		U7Object* placed = GetOutermostContainer(GetObjectFromID(m_finderObjectIds[m_finderIndex]));
		if (placed != nullptr)
		{
			Vector2 center = Vector2Scale(GetWorldToScreen(placed->m_centerPoint, g_camera), 1.0f / g_DrawScale);
			float radius = 10.0f + 3.0f * sinf(float(GetTime()) * 8.0f);
			DrawRing(center, radius, radius + 1.5f, 0, 360, 32, YELLOW);
		}
	}

	if (g_SpriteEffectSystem && m_showObjects)
	{
		g_SpriteEffectSystem->Draw(g_camera);
	}

	// World-anchored overlays before gumps so bars/text sit under UI.
	// Floating heal/damage numbers also show outside combat (e.g. Mani).
	if (g_isCombatMode)
		DrawCombatHPBars();
	DrawFloatingCombatTexts();
	if (g_isCombatMode && m_combatMode)
		m_combatMode->DrawScreenMarkers(*this);

	if (!m_paused && m_showUIElements)
	{
		g_gumpManager->Draw();
	}
	DrawTourPack();

	// The release tour films combat without the banner across the top.
	if (g_isCombatMode && m_combatMode && !g_releaseTourRunning)
		m_combatMode->DrawHud(*this);

	DrawCombatConsole();

	// Restore default blend mode
	rlSetBlendMode(BLEND_ALPHA);

	m_demoHelpScreen->Draw();
	m_sandboxHelpScreen->Draw();

	EndTextureMode();

	DrawTexturePro(g_guiRenderTarget.texture,
		{ 0, 0, float(g_guiRenderTarget.texture.width), float(g_guiRenderTarget.texture.height) },
		{ 0, float(g_Engine->m_ScreenHeight), float(g_Engine->m_ScreenWidth), -float(g_Engine->m_ScreenHeight) },
		{ 0, 0 }, 0, WHITE);

	if (!m_paused && m_showUIElements  && !m_demoHelpScreen->m_Active && !m_sandboxHelpScreen->m_Active)
	{
		DrawTextureEx(*m_Minimap, { g_Engine->m_ScreenWidth - float(g_minimapSize * g_DrawScale), 0 }, 0, float(g_minimapSize * g_DrawScale) / float(m_Minimap->width), WHITE);

		float _ScaleX = (g_minimapSize * g_DrawScale) / float(g_Terrain->m_width) * g_camera.target.x;
		float _ScaleZ = (g_minimapSize * g_DrawScale) / float(g_Terrain->m_height) * g_camera.target.z;

		// Object Finder results
		float minimapScale = (g_minimapSize * g_DrawScale) / float(g_Terrain->m_width);
		for (int id : m_finderObjectIds)
		{
			U7Object* placed = GetOutermostContainer(GetObjectFromID(id));
			if (placed != nullptr)
			{
				Vector2 dot = { g_Engine->m_ScreenWidth - float(g_minimapSize * g_DrawScale) + placed->m_Pos.x * minimapScale, placed->m_Pos.z * minimapScale };
				DrawRectangleV({ dot.x - 2 * g_DrawScale, dot.y - 2 * g_DrawScale }, { 4 * g_DrawScale, 4 * g_DrawScale }, BLACK);
				DrawRectangleV({ dot.x - g_DrawScale, dot.y - g_DrawScale }, { 2 * g_DrawScale, 2 * g_DrawScale }, MAGENTA);
			}
		}

		// Draw minimap arrow rotated by camera angle around its center
		float centerX = g_Engine->m_ScreenWidth - float(g_minimapSize * g_DrawScale) + _ScaleX;
		float centerZ = _ScaleZ;
		float rotation = -g_cameraRotation * RAD2DEG - 45.0f;  // Negate to match camera rotation direction, subtract 45° for isometric offset

		// Setup source and destination rectangles for proper centered rotation
		Rectangle source = { 0, 0, (float)m_MinimapArrow->width, (float)m_MinimapArrow->height };
		Rectangle dest = { centerX, centerZ, m_MinimapArrow->width * g_DrawScale, m_MinimapArrow->height * g_DrawScale };
		Vector2 origin = { m_MinimapArrow->width * g_DrawScale / 2.0f, m_MinimapArrow->height * g_DrawScale / 2.0f };

		DrawTexturePro(*m_MinimapArrow, source, dest, origin, rotation, WHITE);
	}

	// Draw debug tools window if valid
	if (m_debugToolsWindow)
	{
		m_debugToolsWindow->Draw();
	}

	if (m_weatherDebugWindow)
	{
		m_weatherDebugWindow->Draw();
	}

	// Draw NPC list window if valid
	if (m_npcListWindow)
	{
		m_npcListWindow->Draw();
	}

	// Draw the selector cursor at the crosshair in mouse-look, otherwise at the mouse.
	if (!m_paused && m_showUIElements
		&& (!g_firstPersonMouseLookActive || m_objectSelectionMode))
	{
		const float cursorX = g_firstPersonMouseLookActive
			? static_cast<float>(GetScreenWidth()) * 0.5f
			: static_cast<float>(GetMouseX());
		const float cursorY = g_firstPersonMouseLookActive
			? static_cast<float>(GetScreenHeight()) * 0.5f
			: static_cast<float>(GetMouseY());
		if (m_errorCursorFramesRemaining > 0 && m_errorCursor != nullptr)
		{
			// Show error cursor for 5 frames after drag/drop error
			DrawTextureEx(*m_errorCursor, { cursorX, cursorY }, 0, g_DrawScale, WHITE);
		}
		else if (m_objectSelectionMode && g_objectSelectCursor)
		{
			// Crosshair hotspot is the center of the 9x9 use cursor, not its top-left.
			const float halfW = g_objectSelectCursor->width * g_DrawScale * 0.5f;
			const float halfH = g_objectSelectCursor->height * g_DrawScale * 0.5f;
			DrawTextureEx(*g_objectSelectCursor,
				{ cursorX - halfW, cursorY - halfH },
				0, g_DrawScale, WHITE);
		}
		else if (m_walkArrowFrame >= 0 && m_walkArrowFrame < static_cast<int>(g_pointerFrames.size()))
		{
			// The arrow's tip is where the pointer is.
			const SpriteFrame& arrow = g_pointerFrames[m_walkArrowFrame];
			DrawTextureEx(arrow.texture,
				{ float(GetMouseX()) - arrow.xOffset * g_DrawScale, float(GetMouseY()) - arrow.yOffset * g_DrawScale },
				0, g_DrawScale, WHITE);
		}
		else
		{
			Texture* cursorTex = g_Cursor;
			Color cursorTint = WHITE;
			constexpr Color kGreyCursor = Color{ 140, 140, 140, 255 };
			if (g_isCombatMode && m_combatMode)
			{
				using Kind = CombatMode::OrdersCursorKind;
				switch (m_combatMode->GetOrdersCursor())
				{
				case Kind::Default:
					cursorTex = g_defaultCursor ? g_defaultCursor : g_Cursor;
					cursorTint = WHITE;
					break;
				case Kind::DefaultGrey:
					cursorTex = g_defaultCursor ? g_defaultCursor : g_Cursor;
					cursorTint = kGreyCursor;
					break;
				case Kind::Combat:
					cursorTex = g_combatCursor ? g_combatCursor : g_Cursor;
					cursorTint = WHITE;
					break;
				case Kind::CombatGrey:
					cursorTex = g_combatCursor ? g_combatCursor : g_Cursor;
					cursorTint = kGreyCursor;
					break;
				case Kind::None:
				default:
					break;
				}
			}
			if (cursorTex)
				DrawTextureEx(*cursorTex, { float(GetMouseX()), float(GetMouseY()) }, 0, g_DrawScale, cursorTint);
		}
	}
	else if (!m_paused && g_firstPersonMouseLookActive)
	{
		// Simple center crosshair while looking.
		const float cx = GetScreenWidth() * 0.5f;
		const float cy = GetScreenHeight() * 0.5f;
		const float arm = 6.0f * g_DrawScale;
		DrawLineEx({ cx - arm, cy }, { cx + arm, cy }, 2.0f, Fade(WHITE, 0.7f));
		DrawLineEx({ cx, cy - arm }, { cx, cy + arm }, 2.0f, Fade(WHITE, 0.7f));
	}

	DrawTourTitle();
	DrawTourPointer();

	if (g_WeatherSystem && g_WeatherSystem->IsUsecodeLightningActive())
	{
		DrawRectangle(0, 0, g_Engine->m_ScreenWidth, g_Engine->m_ScreenHeight, { 255, 255, 255, 210 });
	}

	DrawRectangle(0, 0, g_Engine->m_ScreenWidth, g_Engine->m_ScreenHeight, { 0, 0, 0, m_currentFadeAlpha });

	// Per-second subsystem dump (also runs during combat — Draw still executes).
	PerfTelemetryOnFrame();

	// Keep legacy per-sec accumulators from growing forever (dump moved to g_perf).
	m_msObjectsThisSec = 0.0;
	m_msSortThisSec = 0.0;
	m_msPaletteThisSec = 0.0;
	m_msTerrainThisSec = 0.0;
	m_maxMsObjects = 0.0;
	m_maxMsSort = 0.0;
	m_maxMsPalette = 0.0;
	m_maxMsTerrain = 0.0;
	m_maxMsFrameSections = 0.0;
	m_framesThisSec = 0;
	m_resultsAppliedThisSecond = 0;
	m_syncFindPathCalls.exchange(0);
}

void MainState::SetupGame()
{
	// Safe minimal setup to ensure subsystems are initialized.
	if (!g_gumpManager)
	{
		g_gumpManager = std::make_unique<GumpManager>();
		g_gumpManager->Init(std::string(""));
	}

	// Ensure chunk mapping is consistent
	for (int cx = 0; cx < 192; ++cx)
		for (int cz = 0; cz < 192; ++cz)
			g_chunkObjectMap[cx][cz].clear();

	for (const auto& p : g_objectList)
	{
		if (p.second)
			AssignObjectChunk(p.second.get());
	}

	// Load optional configs
	LoadSpellData();
	LoadEquipmentSlotsConfig();
	LoadWeaponData();
	LoadWeaponInHandData();
	LoadAmmoData();
	LoadArmorData();
	LoadEquipData();
}

void MainState::RebuildWorldFromLoadedData()
{
	const double rebuildStart = GetTime();
	Log("MainState::RebuildWorldFromLoadedData - Rebuilding world after load");

	// ---- OnLoadReset: clear transient runtime state ----
	g_sortedVisibleObjects.clear();
	m_finderObjectIds.clear();
	if (g_ScriptingSystem)
		g_ScriptingSystem->ClearAllCoroutines();
	// Drop any in-flight pathfind / schedule path queues
	{
		std::lock_guard<std::mutex> lk(m_scheduleMutex);
		m_schedulePathQueue.clear();
	}
	{
		std::lock_guard<std::mutex> lk(m_resultMutex);
		m_scheduleResults.clear();
	}
	m_pendingNpcPathRequestIds.clear();
	// Party follow starts over around the loaded Avatar.
	m_partyFollowState.clear();
	m_avatarTrail.Clear();
	m_partyFacing = -1;
	m_partyAnchorX = INT_MIN;
	m_partyAnchorZ = INT_MIN;
	m_partyGoalsMembers.clear();
	m_partyGoals.clear();
	// Pending NPC path flags were cleared on objects during LoadFromJson; double-clear paths.
	for (auto& [id, obj] : g_objectList)
	{
		if (!obj) continue;
		if (obj->m_preserveLoadedMotion)
		{
			obj->m_preserveLoadedMotion = false;
			continue;
		}
		if (obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC ||
		    obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_MONSTER)
		{
			obj->m_pathWaypoints.clear();
			obj->m_currentWaypointIndex = 0;
			obj->m_pathfindingPending = false;
			obj->m_isMoving = false;
			obj->SetDest(obj->m_Pos);
		}
	}

	// Clear chunk object map (contains dangling pointers to deleted objects)
	for (int x = 0; x < 192; x++)
	{
		for (int y = 0; y < 192; y++)
		{
			g_chunkObjectMap[x][y].clear();
		}
	}

	// Repopulate chunk object map with ALL objects (static and dynamic)
	// BUT skip contained objects (they're in inventories, not in the world).
	// SetPos refreshes bbox/center and re-registers via UpdateObjectChunk (which also
	// ensures membership when the chunk index did not change — critical after a full clear).
	// Pathfinding is off here: one SetPos used to refresh a 9x9 around every wall,
	// which is a full rebake done thousands of times. Bake the walk map once below.
	int worldTotal = 0;
	for (const auto& [id, obj] : g_objectList)
	{
		if (obj && !obj->m_isContained)
			++worldTotal;
	}

	int staticCount = 0;
	int dynamicCount = 0;
	int containedCount = 0;
	int npcCount = 0;
	int placed = 0;
	const double placeStart = GetTime();
	PresentBusyFrame("Placing objects... 0 / " + std::to_string(worldTotal));
	for (auto& [id, obj] : g_objectList)
	{
		if (obj != nullptr)
		{
			if (obj->m_isContained)
			{
				containedCount++;
			}
			else
			{
				if (obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_STATIC)
					staticCount++;
				else if (obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC)
					npcCount++;
				else
					dynamicCount++;

				obj->SetPos(obj->m_Pos, false);
				++placed;
				if ((placed & 63) == 0)
				{
					PumpBusyFrame("Placing objects... " + std::to_string(placed) + " / " + std::to_string(worldTotal));
				}
			}
		}
	}
	const int placeMs = static_cast<int>((GetTime() - placeStart) * 1000.0 + 0.5);
	Log("MainState::RebuildWorldFromLoadedData - Assigned to chunks: " + std::to_string(staticCount) + " static, " + std::to_string(dynamicCount) + " objects, " + std::to_string(npcCount) + " NPCs, " + std::to_string(containedCount) + " contained (skipped)");

	RestackGlassCounterDisplays();

	int walkMs = 0;
	int roofMs = 0;
	// Rebuild roof groups / interior map against the restored object list.
	// One ground-cost bake covers doors and crates that moved since the map build.
	if (g_pathfindingSystem)
	{
		PresentBusyFrame("Building walk map...");
		const double walkStart = GetTime();
		g_pathfindingSystem->PopulateGroundCostMap();
		walkMs = static_cast<int>((GetTime() - walkStart) * 1000.0 + 0.5);

		PresentBusyFrame("Building roofs...");
		const double roofStart = GetTime();
		g_pathfindingSystem->BuildChunkBuildingData();
		roofMs = static_cast<int>((GetTime() - roofStart) * 1000.0 + 0.5);
	}

	// Camera: if session restore did not set a target, snap to avatar.
	if (g_Player && g_Player->GetAvatarObject())
	{
		U7Object* avatar = g_Player->GetAvatarObject();
		// If camera is nowhere near the avatar, re-home (missing session camera data).
		float dx = g_camera.target.x - avatar->m_Pos.x;
		float dz = g_camera.target.z - avatar->m_Pos.z;
		if ((dx * dx + dz * dz) > (64.0f * 64.0f))
		{
			g_camera.target = avatar->m_Pos;
			Vector3 camPos = { g_cameraDistance, g_cameraDistance, g_cameraDistance };
			camPos = Vector3RotateByAxisAngle(camPos, Vector3{ 0, 1, 0 }, g_cameraRotation);
			g_camera.position = Vector3Add(g_camera.target, camPos);
		}
	}

	if (std::optional<std::string> pending = GameSerializer::TakePendingSessionJson())
	{
		nlohmann::ordered_json session = nlohmann::ordered_json::parse(*pending, nullptr, false);
		if (session.is_discarded() || !session.is_object())
		{
			Log("MainState::RebuildWorldFromLoadedData - session JSON was unreadable; leaving combat");
			ClearCombatSessionForLoad();
		}
		else
		{
			ApplyLoadedSession(session);
		}
	}

	// Force immediate update of visible objects after loading
	Log("MainState::RebuildWorldFromLoadedData - Calling UpdateSortedVisibleObjects now...");
	UpdateSortedVisibleObjects();
	Log("MainState::RebuildWorldFromLoadedData - UpdateSortedVisibleObjects returned, g_sortedVisibleObjects.size() = " + std::to_string(g_sortedVisibleObjects.size()));

	int finalStatic = 0, finalObjects = 0, finalNpcs = 0, finalTotal = 0;
	for (const auto& [id, obj] : g_objectList)
	{
		if (obj != nullptr)
		{
			finalTotal++;
			if (obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_STATIC)
				finalStatic++;
			else if (obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC)
				finalNpcs++;
			else
				finalObjects++;
		}
	}
	Log("MainState::RebuildWorldFromLoadedData - g_objectList after rebuild: " + std::to_string(finalTotal) +
		" total (" + std::to_string(finalStatic) + " static, " + std::to_string(finalObjects) +
		" objects, " + std::to_string(finalNpcs) + " NPCs)");

	const int rebuildMs = static_cast<int>((GetTime() - rebuildStart) * 1000.0 + 0.5);
	Log("Save rebuild took " + std::to_string(rebuildMs) + " ms (place " + std::to_string(placeMs)
		+ " ms, walk map " + std::to_string(walkMs) + " ms, roofs " + std::to_string(roofMs) + " ms)");

	Log("MainState::RebuildWorldFromLoadedData - Complete");
	EndBusyFrame();
}

void MainState::SetStatsPanelMode(StatsPanelMode mode)
{
	m_statsPanelMode = mode;
	if (mode == StatsPanelMode::Equip)
		EnsureStatsPanelPaperdoll();
}

void MainState::EnsureStatsPanelPaperdoll()
{
	if (!g_Player)
		return;
	const int selectedNpcId = g_Player->GetSelectedPartyMember();
	if (!m_statsPanelPaperdoll)
		m_statsPanelPaperdoll = std::make_shared<GumpPaperdoll>();
	if (m_statsPanelPaperdollNpcId != selectedNpcId || !m_statsPanelPaperdoll->IsEmbedded())
	{
		// Nudge 5px left so the paperdoll sits flush with the stats box body.
		m_statsPanelPaperdoll->SetupEmbedded(selectedNpcId, Vector2{ kStatsPanelX - 5.0f, kPartyNameBtnTop });
		m_statsPanelPaperdollNpcId = selectedNpcId;
	}
}

void MainState::DrawStats()
{
	// Mode tabs above the panel (Equip / Stats / Backpack).
	for (int i = 0; i < kStatsPanelTabCount; ++i)
	{
		const auto mode = static_cast<StatsPanelMode>(i);
		const Rectangle btn = StatsPanelTabRect(i);
		DrawPartyNameStretchButton(btn.x, btn.y, btn.width, StatsPanelTabLabel(mode),
			mode == m_statsPanelMode);
	}

	// Party member name stretchbuttons — fixed-width column flush to the stats box body.
	const float partyColW = MeasurePartyNameColumnWidth();
	for (int i = 0; i < int(g_Player->GetPartyMemberIds().size()); ++i)
	{
		const int npcId = g_Player->GetPartyMemberIds()[i];
		const Rectangle btn = PartyNameButtonRect(i, partyColW);
		const bool selected = (npcId == g_Player->GetSelectedPartyMember());
		DrawPartyNameStretchButton(btn.x, btn.y, btn.width, PartyMemberDisplayName(npcId), selected);
	}

	if (m_statsPanelMode == StatsPanelMode::Equip)
	{
		EnsureStatsPanelPaperdoll();
		if (m_statsPanelPaperdoll)
			m_statsPanelPaperdoll->Draw();
		return;
	}

	// Stats and Backpack-stub both use the stats background; Backpack has no content yet.
	DrawStatsPanelBackground();

	if (m_statsPanelMode == StatsPanelMode::Backpack)
		return;

	//  Draw stat numbers
	int str;
	int dex;
	int iq;
	int combat;
	int magic;
	int trainingpoints;
	unsigned int xp = 0;
	const int selectedNpcId = g_Player->GetSelectedPartyMember();

	if (selectedNpcId == 0) // Avatar
	{
		str = g_Player->GetStr();
		dex = g_Player->GetDex();
		iq = g_Player->GetInt();
		combat = g_Player->GetCombat();
		magic = g_Player->GetMagic();
		trainingpoints = g_Player->GetTrainingPoints();

		DrawOutlinedText(g_SmallFont, g_Player->GetPlayerName().c_str(), { 546, 206 }, g_SmallFont.get()->baseSize, 1, WHITE);
	}
	else
	{
		str = g_NPCData[selectedNpcId]->str;
		dex = g_NPCData[selectedNpcId]->dex;
		iq = g_NPCData[selectedNpcId]->iq;
		combat = g_NPCData[selectedNpcId]->combat;
		magic = g_NPCData[selectedNpcId]->magic;
		trainingpoints = g_NPCData[selectedNpcId]->training;

		DrawOutlinedText(g_SmallFont, g_NPCData[selectedNpcId]->name, { 546, 206 }, g_SmallFont.get()->baseSize, 1, WHITE);
	}

	int hitsCurrent = 0;
	int manaCurrent = 0;
	int armor = 0;
	auto selectedNpcIt = g_NPCData.find(selectedNpcId);
	if (selectedNpcIt != g_NPCData.end() && selectedNpcIt->second)
	{
		xp = selectedNpcIt->second->xp;
		auto selectedObjIt = g_objectList.find(selectedNpcIt->second->m_objectID);
		if (selectedObjIt != g_objectList.end() && selectedObjIt->second)
		{
			hitsCurrent = int(selectedObjIt->second->m_hp);
			manaCurrent = int(selectedObjIt->second->m_mana);
			// Same total combat uses: ARMOR.DAT protection of every piece worn.
			armor = GetTotalArmorPoints(selectedObjIt->second.get());
		}
	}
	// U7: max Hits = Strength, max Mana = Magic.
	const int hitsMax = str;
	const int manaMax = magic;
	const int level = LevelFromExperience(xp);

	std::string values[kStatsRowCount];
	values[kStatsRowStr] = to_string(str);
	values[kStatsRowDex] = to_string(dex);
	values[kStatsRowInt] = to_string(iq);
	values[kStatsRowCombat] = to_string(combat);
	values[kStatsRowMagic] = to_string(magic);
	values[kStatsRowHits] = to_string(hitsCurrent) + "/" + to_string(hitsMax);
	values[kStatsRowMana] = to_string(manaCurrent) + "/" + to_string(manaMax);
	values[kStatsRowArmor] = to_string(armor);
	values[kStatsRowExp] = to_string(xp);
	values[kStatsRowLevel] = to_string(level);
	values[kStatsRowTraining] = to_string(trainingpoints);

	const float labelSize = float(g_SmallFont.get()->baseSize);
	for (int row = 0; row < kStatsRowCount; ++row)
	{
		const float y = StatsRowY(row);
		// Drawn twice a pixel apart, like the original art's labels, whose
		// strokes are two pixels wide. A full outline fills the letters in.
		DrawTextEx(*g_SmallFont, kStatsRows[row].label, Vector2{ kStatsLabelLeft, y }, labelSize, 1, BLACK);
		DrawTextEx(*g_SmallFont, kStatsRows[row].label, Vector2{ kStatsLabelLeft + 1.0f, y }, labelSize, 1, BLACK);
		DrawStatsValueRight(values[row], y);
	}

	// Status icons in the bottom strip (Exult gumps/statatts). Weight lives on Equip (CARRY).
	DrawSelectedMemberStatusIcons(selectedNpcId);

	// Backpack icon — click handled in UpdateStats (opens selected member's inventory).
	if (Texture* backpackTex = g_shapeTable[801][0].GetTexture())
		DrawTextureEx(*backpackTex, Vector2{ 610, 314 + StatsPanelExtraHeight() }, 0, 1, WHITE);
}

void MainState::UpdateStats()
{
	// Mode tabs (mutually exclusive).
	for (int i = 0; i < kStatsPanelTabCount; ++i)
	{
		const Rectangle logical = StatsPanelTabRect(i);
		const Rectangle hitRect = {
			logical.x * g_DrawScale,
			logical.y * g_DrawScale,
			logical.width * g_DrawScale,
			logical.height * g_DrawScale
		};
		if (g_InputSystem->WasLButtonClickedInRegion(hitRect.x, hitRect.y, hitRect.width, hitRect.height))
			SetStatsPanelMode(static_cast<StatsPanelMode>(i));
	}

	const float partyColW = MeasurePartyNameColumnWidth();
	for (int i = 0; i < int(g_Player->GetPartyMemberIds().size()); ++i)
	{
		const int npcId = g_Player->GetPartyMemberIds()[i];
		const Rectangle logical = PartyNameButtonRect(i, partyColW);
		const Rectangle hitRect = {
			logical.x * g_DrawScale,
			logical.y * g_DrawScale,
			logical.width * g_DrawScale,
			logical.height * g_DrawScale
		};

		// Double-click still opens/closes that member's floating paperdoll.
		if (g_InputSystem->WasLButtonDoubleClicked() && CheckCollisionPointRec(GetMousePosition(), hitRect))
		{
			TogglePaperdoll(npcId);
		}
		else if (g_InputSystem->WasLButtonClickedInRegion(hitRect.x, hitRect.y, hitRect.width, hitRect.height))
		{
			g_Player->SetSelectedPartyMember(npcId);
			if (m_statsPanelMode == StatsPanelMode::Equip)
				EnsureStatsPanelPaperdoll();
		}
	}

	if (m_statsPanelMode == StatsPanelMode::Equip)
	{
		EnsureStatsPanelPaperdoll();
		if (m_statsPanelPaperdoll)
			m_statsPanelPaperdoll->Update();
		return;
	}

	if (m_statsPanelMode != StatsPanelMode::Stats)
		return;

	if (g_InputSystem->WasLButtonClickedInRegion(610 * g_DrawScale, (314 + StatsPanelExtraHeight()) * g_DrawScale, 16 * g_DrawScale, 10 * g_DrawScale ))
	{
		// Open the equipped backpack, not the NPC itself
		int npcIndex = g_Player->GetSelectedPartyMember();
		int backpackId = g_NPCData[npcIndex]->GetEquippedItem(EquipmentSlot::SLOT_BACKPACK);
		int npcId = g_NPCData[npcIndex]->m_objectID;

		if (backpackId != -1)
		{
			Log("Opening backpack: backpackId=" + std::to_string(backpackId) + ", npcId=" + std::to_string(npcId));
			OpenGump(backpackId);
		}
		else
		{
			Log("No backpack equipped, opening NPC inventory: npcId=" + std::to_string(npcId));
			// Fallback to NPC inventory if no backpack equipped
			OpenGump(npcId);
		}
	}
}

void MainState::DumpNpcScheduleStats()
{
	try
	{
		NPCDebugPrint("DumpNpcScheduleStats: ENTER");
		// Defensive: ensure globals exist / initialized
		if (g_NPCData.empty())
		{
			AddConsoleString("DumpNpcScheduleStats: No NPC data loaded");
			NPCDebugPrint("DumpNpcScheduleStats: g_NPCData is empty");
			return;
		}

		int totalNpc = 0;
		int following = 0;
		int pendingPath = 0;
		int schedulePath = 0;
		int noSchedule = 0;
		int inParty = 0;

		std::vector<int> samplePending;
		std::vector<int> sampleNotFollowing;

		for (const auto& kv : g_NPCData)
		{
			if (!kv.second) continue;
			int npcId = kv.first;
			++totalNpc;

			int objId = kv.second->m_objectID;
			if (objId < 0) continue;

			auto it = g_objectList.find(objId);
			if (it == g_objectList.end() || !it->second)
			{
				NPCDebugPrint("DumpNpcScheduleStats: missing object for NPC " + std::to_string(npcId) + " (objId=" + std::to_string(objId) + ")");
				continue;
			}

			U7Object* obj = it->second.get();
			if (!obj)
			{
				NPCDebugPrint("DumpNpcScheduleStats: null object pointer for NPC " + std::to_string(npcId));
				continue;
			}

			bool hasSchedule = (!kv.second->m_schedule.empty());
			if (!hasSchedule) ++noSchedule;

			if (obj->m_followingSchedule) ++following;
			else if (sampleNotFollowing.size() < 8) sampleNotFollowing.push_back(npcId);

			if (obj->m_pathfindingPending)
			{
				++pendingPath;
				if (samplePending.size() < 8) samplePending.push_back(npcId);
			}

			if (obj->m_isSchedulePath) ++schedulePath;

			if (g_Player && g_Player->NPCIDInParty(npcId)) ++inParty;
		}

		std::stringstream ss;
		ss << "NPC schedule stats: total=" << totalNpc
			<< " following=" << following
			<< " pendingPath=" << pendingPath
			<< " schedulePath=" << schedulePath
			<< " noSchedule=" << noSchedule
			<< " inParty=" << inParty;

		NPCDebugPrint(ss.str());

		if (!samplePending.empty())
		{
			std::stringstream s2; s2 << "Sample pending NPCs:";
			for (int id : samplePending) s2 << " " << id;
			NPCDebugPrint(s2.str());
		}
		if (!sampleNotFollowing.empty())
		{
			std::stringstream s3; s3 << "Sample not-following NPCs:";
			for (int id : sampleNotFollowing) s3 << " " << id;
			NPCDebugPrint(s3.str());
		}
	}
	catch (const std::exception& e)
	{
		Log(std::string("Exception in DumpNpcScheduleStats: ") + e.what());
		AddConsoleString("Error: DumpNpcScheduleStats threw an exception; see debug log", RED);
	}
	catch (...)
	{
		Log("Unknown exception in DumpNpcScheduleStats");
		AddConsoleString("Error: DumpNpcScheduleStats crashed with unknown error; see debug log", RED);
	}
}

void MainState::HandleScheduleButton()
{
	m_npcSchedulesEnabled = !m_npcSchedulesEnabled;

	// Update NPCs: when enabling, skip party members; when disabling, clear for all.
	for (const auto& [id, npcData] : g_NPCData)
	{
		if (!npcData || npcData->m_objectID < 0) continue;

		// If schedules were just enabled, only enable for NPCs not in player's party.
		if (m_npcSchedulesEnabled)
		{
			if (g_Player && g_Player->NPCIDInParty(id))
				continue;
			g_objectList[npcData->m_objectID]->m_followingSchedule = true;
		}
		else
		{
			// When disabling, turn off for everyone.
			g_objectList[npcData->m_objectID]->m_followingSchedule = false;
		}
	}

	AddConsoleString(m_npcSchedulesEnabled ? "NPC Schedules ENABLED" : "NPC Schedules DISABLED");
}

void MainState::HandlePathfindButton()
{
	m_npcPathfindingEnabled = !m_npcPathfindingEnabled;

	// Distance-based heuristic: teleport NPCs that are far from the camera
	// to avoid consuming A* resources for objects the player won't see.
	// Tune this threshold as needed (tiles).
	const float TELEPORT_DISTANCE_THRESHOLD = 120.0f; // tiles (tunable)
	for (const auto& [id, npcDataPtr] : g_NPCData)
	{
		if (!npcDataPtr) continue;
		NPCData* npcData = npcDataPtr.get();
		if (npcData->m_objectID < 0) continue;

		U7Object* npcObj = nullptr;
		auto objIt = g_objectList.find(npcData->m_objectID);
		if (objIt != g_objectList.end())
			npcObj = objIt->second.get();

		if (!npcObj) continue;

		// Distance check
		float dist = Vector2Distance({ npcObj->m_Pos.x, npcObj->m_Pos.z }, { g_camera.target.x, g_camera.target.z });
		if (dist > TELEPORT_DISTANCE_THRESHOLD)
		{
			// Teleport directly: avoid pathfinding and mark schedule state accordingly.
			npcObj->SetPos(npcObj->m_Dest);
			npcObj->SetDest(npcObj->m_Dest);
			npcObj->m_isSchedulePath = false;
			npcObj->m_pathfindingPending = false;

			//NPCDebugPrint("Schedule: NPC " + std::to_string(npcData->m_objectID) +
			//	" far (" + std::to_string((int)dist) + " tiles), teleported to (" +
			//	std::to_string((int)npcObj->m_Dest.x) + "," + std::to_string((int)npcObj->m_Dest.z) + ")");
		}
	}

	AddConsoleString(m_npcPathfindingEnabled ? "NPC Pathfinding ENABLED" : "NPC Pathfinding DISABLED");
}

void MainState::HandleShapeTableButton()
{
	// Open shape editor (same as F1 key)
	g_StateMachine->MakeStateTransition(STATE_SHAPEEDITORSTATE);
}

void MainState::HandleGhostButton()
{
	Log("HandleGhostButton: Launching Ghost editor");

	// Check if Ghost executable exists
#ifdef _WIN32
	const char* ghostPath = "Ghost.exe";
#else
	const char* ghostPath = "./Ghost";
#endif

	std::ifstream ghostFile(ghostPath);
	if (!ghostFile.good())
	{
		Log("ERROR: Ghost executable not found: " + std::string(ghostPath));
		AddConsoleString("ERROR: Ghost.exe not found - please build Ghost first", RED);
		return;
	}
	ghostFile.close();

	AddConsoleString("Launching Ghost GUI Editor...");

	// Launch Ghost in a background thread so it doesn't block the game
	// Thread is detached so it cleans up automatically when Ghost exits
	std::thread([=]() {
#ifdef _WIN32
		// Windows: Use start command to launch in new window
		int result = system("start Ghost.exe");
#else
		// Linux/Mac: Launch in background
		int result = system("./Ghost &");
#endif

		if (result != 0)
		{
			Log("ERROR: Failed to launch Ghost - system() returned error code " + std::to_string(result));
		}
		}).detach();
}

void MainState::HandleRenameButton()
{
	Log("HandleRenameButton called");
	AddConsoleString("Rename button clicked - opening rename dialog");

	// Clear hover text from debug tools window
	if (m_debugToolsWindow)
	{
		m_debugToolsWindow->ClearHoverText();
	}

	// Push the script rename dialog state
	g_StateMachine->PushState(STATE_SCRIPTRENAMESTATE);
	Log("PushState(STATE_SCRIPTRENAMESTATE) called");
}

void MainState::HandleNPCListButton()
{
	Log("HandleNPCListButton called");

	// Clear hover text from debug tools window
	if (m_debugToolsWindow)
	{
		m_debugToolsWindow->ClearHoverText();
	}

	// Toggle NPC list window visibility
	if (m_npcListWindow)
	{
		m_npcListWindow->Toggle();
		if (m_npcListWindow->IsVisible())
		{
			AddConsoleString("NPC list window opened");
		}
		else
		{
			AddConsoleString("NPC list window closed");
		}
	}
}

void MainState::HandleObjectFinderButton()
{
	// Clear hover text from debug tools window
	if (m_debugToolsWindow)
	{
		m_debugToolsWindow->ClearHoverText();
	}

	// Combat keeps the camera near the Avatar, so jumps wouldn't stick
	if (g_isCombatMode)
	{
		AddConsoleString("Leave combat to use the Object Finder.", YELLOW);
		return;
	}

	g_StateMachine->PushState(STATE_OBJECTFINDERSTATE);
}

void MainState::HandleWeatherButton()
{
	if (m_debugToolsWindow)
	{
		m_debugToolsWindow->ClearHoverText();
	}

	if (!m_weatherDebugWindow)
	{
		AddConsoleString("Weather debug window not loaded.", RED);
		return;
	}

	m_weatherDebugWindow->Toggle();
	if (m_weatherDebugWindow->IsVisible())
	{
		PositionWeatherDebugWindow();
		if (Gui* gui = m_weatherDebugWindow->GetGui())
		{
			const int sliderId = m_weatherDebugWindow->GetElementID("SLIDER_INTENSITY");
			if (sliderId != -1)
			{
				auto se = gui->GetElement(sliderId);
				if (se && se->m_Type == GUI_SCROLLBAR)
				{
					static_cast<GuiScrollBar*>(se.get())->m_Value =
						std::clamp(m_weatherIntensitySliderValue, 0, 2);
				}
			}
			const int windSliderId = m_weatherDebugWindow->GetElementID("SLIDER_WIND_SPEED");
			if (windSliderId != -1 && g_WeatherSystem)
			{
				auto se = gui->GetElement(windSliderId);
				if (se && se->m_Type == GUI_SCROLLBAR)
				{
					static_cast<GuiScrollBar*>(se.get())->m_Value =
						std::clamp(static_cast<int>(g_WeatherSystem->GetWindSpeed()), 0, 3);
				}
			}
		}
		AddConsoleString("Weather picker ON", SKYBLUE);
	}
	else
	{
		AddConsoleString("Weather picker OFF", SKYBLUE);
	}
}

void MainState::PositionWeatherDebugWindow()
{
	if (!m_weatherDebugWindow || !m_weatherDebugWindow->IsValid())
		return;

	int ww = 0, wh = 0;
	m_weatherDebugWindow->GetSize(ww, wh);

	const int minimapLeft = GetScreenWidth() - int(g_minimapSize * g_DrawScale);
	int x = minimapLeft - ww - 2;
	int y = 2;

	// Sit just under debug tools, same column next to the minimap.
	if (m_debugToolsWindow && m_debugToolsWindow->IsValid())
	{
		int dw = 0, dh = 0;
		m_debugToolsWindow->GetSize(dw, dh);
		x = minimapLeft - ww - 2;
		y = dh + 2;
	}

	m_weatherDebugWindow->MoveTo(x, y);
}

void MainState::ApplyWeatherDebugPreset(int type, int intensity, const char* label)
{
	if (!g_WeatherSystem)
	{
		AddConsoleString("WeatherSystem not ready.", RED);
		return;
	}

	if (type == 0)
	{
		g_WeatherSystem->SetWeather(255);
	}
	else
	{
		g_WeatherSystem->SetWeather(type, 0, false, { 0, 0, 0 }, -1, intensity);
	}

	if (g_WeatherSystem->HasPendingWeather())
	{
		AddConsoleString(std::string("Weather queued: ") + label + " (fading out current)", YELLOW);
	}
	else
	{
		AddConsoleString(std::string("Weather: ") + label, SKYBLUE);
	}
}

void MainState::UpdateWeatherDebugWindow()
{
	if (!m_weatherDebugWindow || !m_weatherDebugWindow->IsVisible())
		return;

	m_weatherDebugWindow->Update();

	Gui* gui = m_weatherDebugWindow->GetGui();
	if (!gui || !g_WeatherSystem)
		return;

	struct WeatherBtn
	{
		const char* name;
		int type;
		const char* label;
	};
	static const WeatherBtn kBtns[] = {
		{ "BTN_RAIN", 2, "Rain" },
		{ "BTN_SNOW", 1, "Snow" },
		{ "BTN_FOG", 4, "Fog" },
		{ "BTN_SPARKLE", 3, "Sparkle" },
		{ "BTN_OVERCAST", 5, "Overcast" },
		{ "BTN_CLOUDY", 6, "Cloudy" },
		{ "BTN_CLEAR", 0, "Clear" },
	};

	auto intensityName = [](int intensity) -> const char* {
		switch (intensity)
		{
		case 0: return "Light";
		case 2: return "Heavy";
		default: return "Medium";
		}
	};

	auto weatherTypeName = [](WeatherType t) -> const char* {
		switch (t)
		{
		case WeatherType::Snow: return "Snow";
		case WeatherType::Rain: return "Rain";
		case WeatherType::Sparkle: return "Sparkle";
		case WeatherType::Fog: return "Fog";
		case WeatherType::Overcast: return "Overcast";
		case WeatherType::Cloudy: return "Cloudy";
		case WeatherType::Clear:
		default: return "Clear";
		}
	};

	const int sliderId = m_weatherDebugWindow->GetElementID("SLIDER_INTENSITY");
	GuiScrollBar* slider = nullptr;
	if (sliderId != -1)
	{
		auto se = gui->GetElement(sliderId);
		if (se && se->m_Type == GUI_SCROLLBAR)
			slider = static_cast<GuiScrollBar*>(se.get());
	}

	if (slider)
	{
		// Keep slider in 0..2; default Medium if somehow unset on first open.
		if (slider->m_Value < 0 || slider->m_Value > 2)
			slider->m_Value = m_weatherIntensitySliderValue;
	}

	const WeatherType curType = g_WeatherSystem->GetWeatherType();
	const bool intensityActive = (curType == WeatherType::Rain
		|| curType == WeatherType::Snow
		|| curType == WeatherType::Fog)
		&& !g_WeatherSystem->HasPendingWeather();

	if (slider)
	{
		const int sliderVal = std::clamp(slider->m_Value, 0, 2);
		if (sliderVal != m_weatherIntensitySliderValue)
		{
			m_weatherIntensitySliderValue = sliderVal;
			if (intensityActive)
			{
				const char* label = weatherTypeName(curType);
				std::string full = std::string(label) + " " + intensityName(sliderVal);
				ApplyWeatherDebugPreset(static_cast<int>(curType), sliderVal, full.c_str());
			}
		}
		else if (intensityActive)
		{
			const int weatherInt = static_cast<int>(g_WeatherSystem->GetIntensity());
			if (slider->m_Value != weatherInt)
			{
				slider->m_Value = weatherInt;
				m_weatherIntensitySliderValue = weatherInt;
			}
		}
	}

	const int intensity = std::clamp(m_weatherIntensitySliderValue, 0, 2);

	for (const WeatherBtn& b : kBtns)
	{
		const int id = m_weatherDebugWindow->GetElementID(b.name);
		if (id == -1)
			continue;
		auto elem = gui->GetElement(id);
		if (!elem || elem->m_Type != GUI_TEXTBUTTON)
			continue;
		if (elem->m_Clicked)
		{
			if (b.type == 2 || b.type == 1 || b.type == 4)
			{
				std::string full = std::string(b.label) + " " + intensityName(intensity);
				ApplyWeatherDebugPreset(b.type, intensity, full.c_str());
			}
			else
			{
				ApplyWeatherDebugPreset(b.type, intensity, b.label);
			}
		}

		auto* btn = static_cast<GuiTextButton*>(elem.get());
		const bool active = (b.type == static_cast<int>(curType));
		if (active)
		{
			btn->m_TextColor = Color{ 255, 255, 180, 255 };
			btn->m_BackgroundColor = Color{ 70, 90, 140, 255 };
			btn->m_BorderColor = Color{ 220, 220, 120, 255 };
		}
		else
		{
			btn->m_TextColor = Color{ 255, 255, 255, 255 };
			btn->m_BackgroundColor = Color{ 0, 0, 0, 255 };
			btn->m_BorderColor = Color{ 255, 255, 255, 255 };
		}
	}

	// Status + intensity labels
	const int statusId = m_weatherDebugWindow->GetElementID("TXT_STATUS");
	if (statusId != -1)
	{
		auto elem = gui->GetElement(statusId);
		if (elem && elem->m_Type == GUI_TEXTAREA)
		{
			auto* area = static_cast<GuiTextArea*>(elem.get());
			std::string status;
			if (g_WeatherSystem->HasPendingWeather())
			{
				status = std::string("> ") + weatherTypeName(g_WeatherSystem->GetPendingWeatherType()) + "...";
			}
			else if (curType == WeatherType::Rain || curType == WeatherType::Snow
				|| curType == WeatherType::Fog)
			{
				// ASCII only — babyblocks.ttf has no middle-dot / arrow glyphs (show as '?').
				status = std::string(weatherTypeName(curType)) + " - "
					+ intensityName(static_cast<int>(g_WeatherSystem->GetIntensity()));
			}
			else
			{
				status = weatherTypeName(curType);
			}
			area->m_String = status;
		}
	}

	const int intenLabelId = m_weatherDebugWindow->GetElementID("TXT_INTENSITY");
	if (intenLabelId != -1)
	{
		auto elem = gui->GetElement(intenLabelId);
		if (elem && elem->m_Type == GUI_TEXTAREA)
		{
			auto* area = static_cast<GuiTextArea*>(elem.get());
			area->m_String = intensityName(intensity);
			// Dim label when intensity does not apply to current weather.
			area->m_Color = intensityActive
				? Color{ 200, 200, 220, 255 }
				: Color{ 120, 120, 130, 255 };
		}
	}

	if (slider)
	{
		slider->m_SpurColor = intensityActive
			? Color{ 128, 160, 255, 255 }
			: Color{ 80, 80, 100, 255 };
	}

	// Wind: 8-way direction + L/M/H speed. Text only (babyblocks has no arrow glyphs).
	static const char* kWindDirNames[] = { "N", "NE", "E", "SE", "S", "SW", "W", "NW" };

	auto windSpeedAbbrev = [](int speed) -> const char* {
		switch (speed)
		{
		case 0: return "Off";
		case 1: return "L";
		case 3: return "H";
		default: return "M";
		}
	};

	auto windSpeedName = [](int speed) -> const char* {
		switch (speed)
		{
		case 0: return "Off";
		case 1: return "Light";
		case 3: return "Heavy";
		default: return "Medium";
		}
	};

	// Direction cycle buttons ("< Dir" / "Dir >" — match label sense on compass).
	const int ccwId = m_weatherDebugWindow->GetElementID("BTN_WIND_CCW");
	if (ccwId != -1)
	{
		auto elem = gui->GetElement(ccwId);
		if (elem && elem->m_Type == GUI_TEXTBUTTON && elem->m_Clicked)
		{
			const int dir = (g_WeatherSystem->GetWindDir() + 1) % 8;
			g_WeatherSystem->SetWeatherWind(dir, -1);
		}
	}
	const int cwId = m_weatherDebugWindow->GetElementID("BTN_WIND_CW");
	if (cwId != -1)
	{
		auto elem = gui->GetElement(cwId);
		if (elem && elem->m_Type == GUI_TEXTBUTTON && elem->m_Clicked)
		{
			const int dir = (g_WeatherSystem->GetWindDir() + 7) % 8;
			g_WeatherSystem->SetWeatherWind(dir, -1);
		}
	}

	const int windSliderId = m_weatherDebugWindow->GetElementID("SLIDER_WIND_SPEED");
	GuiScrollBar* windSlider = nullptr;
	if (windSliderId != -1)
	{
		auto se = gui->GetElement(windSliderId);
		if (se && se->m_Type == GUI_SCROLLBAR)
			windSlider = static_cast<GuiScrollBar*>(se.get());
	}

	const int curWindSpeed = static_cast<int>(g_WeatherSystem->GetWindSpeed());
	if (windSlider)
	{
		if (windSlider->m_Value < 0 || windSlider->m_Value > 3)
			windSlider->m_Value = curWindSpeed;

		const int sliderVal = std::clamp(windSlider->m_Value, 0, 3);
		if (sliderVal != curWindSpeed)
		{
			g_WeatherSystem->SetWeatherWind(g_WeatherSystem->GetWindDir(), sliderVal);
		}
		else if (windSlider->m_Value != curWindSpeed)
		{
			windSlider->m_Value = curWindSpeed;
		}
	}

	const int windDir = ((g_WeatherSystem->GetWindDir() % 8) + 8) % 8;
	const int windSpeed = static_cast<int>(g_WeatherSystem->GetWindSpeed());

	const int markerId = m_weatherDebugWindow->GetElementID("TXT_WIND_MARKER");
	if (markerId != -1)
	{
		auto elem = gui->GetElement(markerId);
		if (elem && elem->m_Type == GUI_TEXTAREA)
		{
			auto* area = static_cast<GuiTextArea*>(elem.get());
			area->m_String = std::string(kWindDirNames[windDir]) + "  "
				+ windSpeedAbbrev(windSpeed);
		}
	}

	const int windSpeedLabelId = m_weatherDebugWindow->GetElementID("TXT_WIND_SPEED");
	if (windSpeedLabelId != -1)
	{
		auto elem = gui->GetElement(windSpeedLabelId);
		if (elem && elem->m_Type == GUI_TEXTAREA)
		{
			auto* area = static_cast<GuiTextArea*>(elem.get());
			area->m_String = std::string("Wind ") + windSpeedName(windSpeed);
		}
	}

	// Append wind to status line so type + wind are visible together.
	if (statusId != -1)
	{
		auto elem = gui->GetElement(statusId);
		if (elem && elem->m_Type == GUI_TEXTAREA)
		{
			auto* area = static_cast<GuiTextArea*>(elem.get());
			area->m_String += std::string(" | ") + kWindDirNames[windDir];
		}
	}
}

void MainState::JumpToFinderResult(int index)
{
	const int count = int(m_finderObjectIds.size());
	m_finderIndex = (index + count) % count;

	U7Object* placed = GetOutermostContainer(GetObjectFromID(m_finderObjectIds[m_finderIndex]));
	if (placed == nullptr)
	{
		return;
	}

	JumpCameraTo(placed->m_Pos);
	m_finderJumpTime = GetTime();
	AddConsoleString(m_finderLabel + ": " + to_string(m_finderIndex + 1) + " of " + to_string(count) +
		" at (" + to_string(int(placed->m_Pos.x)) + ", " + to_string(int(placed->m_Pos.z)) + ")", SKYBLUE);
}

void MainState::UpdateDebugToolsWindow()
{
	if (!m_debugToolsWindow || !m_debugToolsWindow->IsVisible())
		return;

	Gui* gui = m_debugToolsWindow->GetGui();
	if (!gui)
		return;

	// Check SCHEDULE_BUTTON
	int scheduleButtonID = m_debugToolsWindow->GetElementID("SCHEDULE_BUTTON");
	if (scheduleButtonID != -1)
	{
		auto elem = gui->GetElement(scheduleButtonID);
		if (elem && (elem->m_Type == GUI_ICONBUTTON || elem->m_Type == GUI_CHECKBOX))
		{
			if (elem->m_Type == GUI_ICONBUTTON)
			{
				auto button = static_cast<GuiIconButton*>(elem.get());
				if (button->m_Clicked)
				{
					HandleScheduleButton();
				}
			}
			else if (elem->m_Type == GUI_CHECKBOX)
			{
				auto checkbox = static_cast<GuiCheckBox*>(elem.get());

				// Check if user clicked and toggled the checkbox
				if (checkbox->m_Selected != m_npcSchedulesEnabled)
				{
					// User toggled the checkbox, so toggle the flag
					HandleScheduleButton();
				}
			}
		}
	}

	// Check PATHFIND_BUTTON
	int pathfindButtonID = m_debugToolsWindow->GetElementID("PATHFIND_BUTTON");
	if (pathfindButtonID != -1)
	{
		auto elem = gui->GetElement(pathfindButtonID);
		if (elem && (elem->m_Type == GUI_ICONBUTTON || elem->m_Type == GUI_CHECKBOX))
		{
			if (elem->m_Type == GUI_ICONBUTTON)
			{
				auto button = static_cast<GuiIconButton*>(elem.get());
				if (button->m_Clicked)
				{
					HandlePathfindButton();
				}
			}
			else if (elem->m_Type == GUI_CHECKBOX)
			{
				auto checkbox = static_cast<GuiCheckBox*>(elem.get());

				// Check if user clicked and toggled the checkbox
				if (checkbox->m_Selected != m_npcPathfindingEnabled)
				{
					// User toggled the checkbox, so toggle the flag
					HandlePathfindButton();
				}
			}
		}
	}

	// Check SHAPETABLE_BUTTON
	int shapeTableButtonID = m_debugToolsWindow->GetElementID("SHAPETABLE_BUTTON");
	if (shapeTableButtonID != -1)
	{
		auto elem = gui->GetElement(shapeTableButtonID);
		if (elem && elem->m_Type == GUI_ICONBUTTON)
		{
			auto button = static_cast<GuiIconButton*>(elem.get());
			if (button->m_Clicked)
			{
				HandleShapeTableButton();
			}
		}
	}

	// Check GHOST_BUTTON
	int ghostButtonID = m_debugToolsWindow->GetElementID("GHOST_BUTTON");
	if (ghostButtonID != -1)
	{
		auto elem = gui->GetElement(ghostButtonID);
		if (elem && elem->m_Type == GUI_ICONBUTTON)
		{
			auto button = static_cast<GuiIconButton*>(elem.get());
			if (button->m_Clicked)
			{
				HandleGhostButton();
			}
		}
	}

	// Check RENAME_BUTTON
	int renameButtonID = m_debugToolsWindow->GetElementID("RENAME_BUTTON");
	if (renameButtonID != -1)
	{
		auto elem = gui->GetElement(renameButtonID);
		if (elem && elem->m_Type == GUI_ICONBUTTON)
		{
			auto button = static_cast<GuiIconButton*>(elem.get());
			if (button->m_Clicked)
			{
				HandleRenameButton();
			}
		}
	}

	// Check NPC_LIST_BUTTON
	int npcListButtonID = m_debugToolsWindow->GetElementID("NPC_LIST_BUTTON");
	if (npcListButtonID != -1)
	{
		auto elem = gui->GetElement(npcListButtonID);
		if (elem && elem->m_Type == GUI_ICONBUTTON)
		{
			auto button = static_cast<GuiIconButton*>(elem.get());
			if (button->m_Clicked)
			{
				HandleNPCListButton();
			}
		}
	}

	// Check FINDER_BUTTON
	int finderButtonID = m_debugToolsWindow->GetElementID("FINDER_BUTTON");
	if (finderButtonID != -1)
	{
		auto elem = gui->GetElement(finderButtonID);
		if (elem && elem->m_Type == GUI_ICONBUTTON)
		{
			auto button = static_cast<GuiIconButton*>(elem.get());
			if (button->m_Clicked)
			{
				HandleObjectFinderButton();
			}
		}
	}

	// Check WEATHER_BUTTON — cycle debug weather presets
	int weatherButtonID = m_debugToolsWindow->GetElementID("WEATHER_BUTTON");
	if (weatherButtonID != -1)
	{
		auto elem = gui->GetElement(weatherButtonID);
		if (elem && elem->m_Type == GUI_ICONBUTTON)
		{
			auto button = static_cast<GuiIconButton*>(elem.get());
			if (button->m_Clicked)
			{
				HandleWeatherButton();
			}
		}
	}
}


void MainState::SetFollowingScheduleForNpc(int npcId, bool follow)
{
	auto itNpc = g_NPCData.find(npcId);
	if (itNpc == g_NPCData.end() || !itNpc->second) return;
	int objId = itNpc->second->m_objectID;
	if (objId < 0) return;
	auto itObj = g_objectList.find(objId);
	if (itObj == g_objectList.end() || !itObj->second) return;
	itObj->second->m_followingSchedule = follow;
	if (follow)
	{
		// Enabling mid-scene: pathfind to dest, don't teleport via a stale wake-snap.
		itObj->second->m_scheduleWakeSnapPending = false;
		itObj->second->m_lastSchedule = -1;
	}
}

bool MainState::IsNpcSchedulesEnabled() const
{
	return m_npcSchedulesEnabled;
}

bool MainState::IsCombatOrdersPaused() const
{
	if (!g_isCombatMode || !m_combatMode)
		return false;
	return m_combatMode->IsSimulationPaused();
}

bool MainState::AllowsCombatPlayerOrders() const
{
	if (!g_isCombatMode || !m_combatMode)
		return false;
	return m_combatMode->AllowsPlayerOrders();
}

bool MainState::CanCombatUnitAct(const U7Object* obj) const
{
	if (!g_isCombatMode || !m_combatMode || !obj)
		return false;
	return m_combatMode->ShouldUnitSimulate(obj);
}

bool MainState::IsCombatPartyMemberObject(const U7Object* obj) const
{
	if (!obj || !g_Player)
		return false;
	if (obj->m_UnitType != U7Object::UnitTypes::UNIT_TYPE_NPC)
		return false;
	return g_Player->NPCIDInParty(obj->m_NPCID);
}

bool MainState::IsCombatEnemyObject(const U7Object* obj) const
{
	if (!obj || obj->IsDeathStatus())
		return false;
	if (const_cast<U7Object*>(obj)->GetIsDead())
		return false;
	if (IsCombatPartyMemberObject(obj))
		return false;
	// Team 2 = party summons (Swarm); allied, never clickable as enemies.
	if (obj->m_Team == 2)
		return false;
	// Living and knocked-out (downed) non-party NPC/monsters are valid targets.
	// KO'd foes can be finished into true death; lootable corpses stay excluded
	// via IsDeathStatus / GetIsDead above.
	return obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC
		|| obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_MONSTER;
}

void MainState::StopCombatUnitActions(U7Object* member)
{
	if (!member)
		return;
	member->m_target = 0;
	member->m_combatSpellId = -1;
	member->m_combatSpellTargetId = 0;
	member->m_combatSpellHasTile = false;
	member->m_combatMoveOrder = false;
	member->m_combatPathTargetId = 0;
	member->m_pathWaypoints.clear();
	member->m_currentWaypointIndex = 0;
	member->m_pathfindingPending = false;
	member->m_isSchedulePath = false;
	member->m_moveStuckFrames = 0;
	member->ClearPendingUsecode();
	member->SetDest(member->GetPos());
	member->m_isMoving = false;
}

void MainState::ClearCombatPartyTargets()
{
	if (!g_Player)
		return;
	for (int npcId : g_Player->GetPartyMemberIds())
	{
		auto itNpc = g_NPCData.find(npcId);
		if (itNpc == g_NPCData.end() || !itNpc->second)
			continue;
		auto itObj = g_objectList.find(itNpc->second->m_objectID);
		if (itObj == g_objectList.end() || !itObj->second)
			continue;

		U7Object* member = itObj->second.get();
		StopCombatUnitActions(member);
		member->m_combatOrderMode = CombatOrderMode::Automatic;
		member->m_cooldownTimer = 0.0;
	}
}

const char* MainState::CombatOrderModeName(CombatOrderMode mode)
{
	switch (mode)
	{
	case CombatOrderMode::Hold: return "Hold";
	case CombatOrderMode::Attack: return "Attack";
	case CombatOrderMode::Move: return "Move";
	case CombatOrderMode::Automatic:
	default: return "Automatic";
	}
}

bool MainState::HasManualCombatOrder(const U7Object* member) const
{
	return member && member->m_combatOrderMode != CombatOrderMode::Automatic;
}

std::string MainState::DescribeCombatOrder(const U7Object* member) const
{
	if (!member)
		return "Automatic";
	switch (member->m_combatOrderMode)
	{
	case CombatOrderMode::Hold:
		return "Hold";
	case CombatOrderMode::Move:
		return "Move";
	case CombatOrderMode::Attack:
	{
		if (member->m_combatSpellId >= 0)
		{
			SpellData* spell = GetSpellData(member->m_combatSpellId);
			const std::string spellName = spell ? spell->name : "spell";
			if (spell && !spell->targeted)
				return "Cast " + spellName;
			if (member->m_combatSpellHasTile)
			{
				return "Cast " + spellName + " at ("
					+ std::to_string(member->m_combatSpellTileX) + ", "
					+ std::to_string(member->m_combatSpellTileZ) + ")";
			}
			U7Object* target = GetObjectFromID(member->m_combatSpellTargetId);
			const std::string targetName = (target && !target->m_name.empty()) ? target->m_name : "target";
			return "Cast " + spellName + " on " + targetName;
		}
		U7Object* target = GetObjectFromID(member->m_target);
		const std::string targetName = (target && !target->m_name.empty()) ? target->m_name : "target";
		return "Attack " + targetName;
	}
	case CombatOrderMode::Automatic:
	default:
		return "Automatic";
	}
}

void MainState::SetCombatOrderMode(U7Object* member, CombatOrderMode mode)
{
	if (!member)
		return;
	member->m_combatOrderMode = mode;
}

void MainState::IssueCombatHoldOrder(U7Object* member)
{
	if (!member)
		return;
	StopCombatUnitActions(member);
	member->m_combatOrderMode = CombatOrderMode::Hold;
	const std::string name = member->m_name.empty() ? "Party member" : member->m_name;
	AddCombatConsoleString(name + " will hold position.", GREEN);
}

void MainState::IssueCombatAutomaticOrder(U7Object* member)
{
	if (!member)
		return;
	StopCombatUnitActions(member);
	member->m_combatOrderMode = CombatOrderMode::Automatic;
	const std::string name = member->m_name.empty() ? "Party member" : member->m_name;
	AddCombatConsoleString(name + " returns to automatic behavior.", GREEN);
}

void MainState::IssueCombatAttackOrder(U7Object* member, U7Object* enemy)
{
	if (!member || !enemy)
		return;
	// Player chose this target (ranged / finish) — enroll even without a walk path.
	EnsureCombatParticipant(static_cast<int>(enemy->m_ID), false);
	member->m_target = enemy->m_ID;
	member->m_combatSpellId = -1;
	member->m_combatSpellTargetId = 0;
	member->m_combatSpellHasTile = false;
	member->m_combatMoveOrder = false;
	member->m_combatOrderMode = CombatOrderMode::Attack;

	const std::string memberName = member->m_name.empty() ? "Party member" : member->m_name;
	const std::string enemyName = enemy->m_name.empty() ? "enemy" : enemy->m_name;
	AddCombatConsoleString(
		memberName + " will attack " + enemyName + " with "
		+ CombatWeaponDisplayNameForUnit(member) + ".",
		GREEN);
}

void MainState::HandleCombatOrderKeys()
{
	if (!IsCombatOrdersPaused() || !AllowsCombatPlayerOrders())
		return;
	// Turn-Based uses Space to end turn; Hold/Automatic are RTwP-only.
	if (m_combatMode && m_combatMode->GetStyle() == CombatStyle::TurnBased)
		return;
	// Manual is the only original stance the player orders. Any other stance
	// plays out, so drop the selection. A spell being aimed keeps its caster.
	if (m_combatMode && m_combatMode->GetStyle() == CombatStyle::Original)
	{
		if (!AvatarHasManualOrders())
		{
			if (!IsCombatSpellTargeting())
				m_combatSelectedPartyMemberObjectId = -1;
			return;
		}
		if (!IsCombatSpellTargeting())
			SelectAvatarForOriginalOrders();
	}
	if (g_gumpManager && !g_gumpManager->m_GumpList.empty())
		return;

	const bool firstPersonCombatCamera = g_firstPersonEnabled && m_combatMode
		&& m_combatMode->GetStyle() != CombatStyle::TurnBased;
	const bool autoOrderPressed = IsKeyPressed(KEY_A)
		&& (!firstPersonCombatCamera || IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL));
	if (!IsKeyPressed(KEY_H) && !autoOrderPressed)
		return;

	if (m_combatSelectedPartyMemberObjectId < 0)
	{
		AddCombatConsoleString(firstPersonCombatCamera
			? "Select a party member first, then press H (Hold) or Ctrl+A (Automatic)."
			: "Select a party member first (click them), then press H (Hold) or A (Automatic).", YELLOW);
		return;
	}

	U7Object* member = GetObjectFromID(m_combatSelectedPartyMemberObjectId);
	if (!member || !IsCombatPartyMemberObject(member))
		return;

	if (IsKeyPressed(KEY_H))
		IssueCombatHoldOrder(member);
	else if (autoOrderPressed)
		IssueCombatAutomaticOrder(member);
}

void MainState::EnsureCombatParticipant(int objectId, bool requireWalkPath)
{
	if (objectId <= 0)
		return;

	if (!requireWalkPath)
		m_combatForceEnrolledIds.insert(objectId);

	if (std::find(m_combatParticipants.begin(), m_combatParticipants.end(), objectId)
		!= m_combatParticipants.end())
		return;

	if (requireWalkPath)
	{
		U7Object* obj = GetObjectFromID(objectId);
		if (obj && IsHostileCombatUnit(obj)
			&& (!HasCombatLineOfSightToParty(obj) || !HasCombatWalkPathToParty(obj)))
			return;
	}

	m_combatParticipants.push_back(objectId);
}

void MainState::EnrollNearbyCombatHostiles()
{
	U7Object* avatar = g_Player ? g_Player->GetAvatarObject() : nullptr;
	if (!avatar)
		return;

	auto consider = [&](U7Object* obj) {
		if (!obj || !IsHostileCombatUnit(obj))
			return;
		if (!AreUnitsOnSameDungeonLayer(avatar, obj))
			return;
		const float distSqr = Vector2DistanceSqr(
			{ obj->m_Pos.x, obj->m_Pos.z },
			{ avatar->m_Pos.x, avatar->m_Pos.z });
		// Short enroll range — chase leash (32) is separate once engaged.
		if (distSqr > kHostileCombatEnrollRangeSqr)
			return;
		// Skip path check for units already enrolled (flood every frame is costly).
		const int id = static_cast<int>(obj->m_ID);
		if (std::find(m_combatParticipants.begin(), m_combatParticipants.end(), id)
			!= m_combatParticipants.end())
			return;
		if (!HasCombatLineOfSightToParty(obj))
			return;
		if (!HasCombatWalkPathToParty(obj))
			return;
		EnsureCombatParticipant(id);
	};

	// Swarm insects fight on the party's side. Enroll them so turn-based
	// initiative gives each one a turn. They are not player-controlled.
	auto considerAlly = [&](U7Object* obj) {
		if (!IsAlliedSummonUnit(obj))
			return;
		if (!AreUnitsOnSameDungeonLayer(avatar, obj))
			return;
		const float distSqr = Vector2DistanceSqr(
			{ obj->m_Pos.x, obj->m_Pos.z },
			{ avatar->m_Pos.x, avatar->m_Pos.z });
		if (distSqr > kHostileCombatEnrollRangeSqr)
			return;
		const int id = static_cast<int>(obj->m_ID);
		if (std::find(m_combatParticipants.begin(), m_combatParticipants.end(), id)
			!= m_combatParticipants.end())
			return;
		EnsureCombatParticipant(id, false);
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
			{
				consider(object);
				considerAlly(object);
			}
		}
	}
	else
	{
		for (const auto& [id, obj] : g_objectList)
		{
			(void)id;
			consider(obj.get());
			considerAlly(obj.get());
		}
	}
}

namespace
{
	void ReadIdList(const nlohmann::ordered_json& node, const char* key, std::vector<int>& out)
	{
		out.clear();
		if (!node.contains(key) || !node[key].is_array())
		{
			return;
		}
		for (const auto& item : node[key])
		{
			const int id = item.get<int>();
			if (GetObjectFromID(id))
			{
				out.push_back(id);
			}
		}
	}

	FlyingProjectile ProjectileFromJson(const nlohmann::ordered_json& j)
	{
		FlyingProjectile proj;
		proj.objectId = j.value("objectId", -1);
		proj.targetId = j.value("targetId", -1);
		proj.attackerId = j.value("attackerId", -1);
		proj.damage = j.value("damage", 0);
		proj.damageType = j.value("damageType", 1);
		proj.weaponShape = j.value("weaponShape", -1);
		proj.ammoShape = j.value("ammoShape", -1);
		proj.speed = j.value("speed", 16.0f);
		proj.animAccum = j.value("animAccum", 0.0f);
		proj.animIndex = j.value("animIndex", 0);
		proj.directionalFrames = j.value("directionalFrames", false);
		proj.pauseCasterOrdersOnHit = j.value("pauseCasterOrdersOnHit", false);
		if (j.contains("targetPos") && j["targetPos"].is_array() && j["targetPos"].size() == 3)
		{
			proj.targetPos.x = j["targetPos"][0].get<float>();
			proj.targetPos.y = j["targetPos"][1].get<float>();
			proj.targetPos.z = j["targetPos"][2].get<float>();
		}
		if (j.contains("animFrameList") && j["animFrameList"].is_array())
		{
			for (const auto& frame : j["animFrameList"])
			{
				proj.animFrameList.push_back(frame.get<int>());
			}
		}
		return proj;
	}
}

void MainState::WriteSessionCombat(nlohmann::ordered_json& session) const
{
	if (!g_flyingProjectiles.empty())
	{
		nlohmann::ordered_json bolts = nlohmann::ordered_json::array();
		for (const FlyingProjectile& proj : g_flyingProjectiles)
		{
			nlohmann::ordered_json j;
			j["objectId"] = proj.objectId;
			j["targetId"] = proj.targetId;
			j["attackerId"] = proj.attackerId;
			j["targetPos"] = { proj.targetPos.x, proj.targetPos.y, proj.targetPos.z };
			j["damage"] = proj.damage;
			j["damageType"] = proj.damageType;
			j["weaponShape"] = proj.weaponShape;
			j["ammoShape"] = proj.ammoShape;
			j["speed"] = proj.speed;
			j["animAccum"] = proj.animAccum;
			j["animIndex"] = proj.animIndex;
			j["animFrameList"] = proj.animFrameList;
			j["directionalFrames"] = proj.directionalFrames;
			j["pauseCasterOrdersOnHit"] = proj.pauseCasterOrdersOnHit;
			bolts.push_back(j);
		}
		session["projectiles"] = bolts;
	}

	if (!g_isCombatMode)
	{
		return;
	}

	nlohmann::ordered_json combat;
	const CombatStyle style = m_combatMode ? m_combatMode->GetStyle() : GetCombatStylePreference();
	combat["style"] = CombatStyleConfigToken(style);
	combat["paused"] = m_combatPaused;
	combat["selectedPartyMember"] = m_combatSelectedPartyMemberObjectId;
	combat["participants"] = m_combatParticipants;
	// Sorted, because the set's order changes from one run to the next.
	std::vector<int> forceEnrolled(m_combatForceEnrolledIds.begin(), m_combatForceEnrolledIds.end());
	std::sort(forceEnrolled.begin(), forceEnrolled.end());
	combat["forceEnrolled"] = forceEnrolled;
	if (m_combatSpellTargetingSpellId >= 0)
	{
		combat["spellTargetingSpellId"] = m_combatSpellTargetingSpellId;
		combat["spellTargetingCasterId"] = m_combatSpellTargetingCasterId;
	}
	if (m_forcedSpellTargetObjectId > 0)
	{
		combat["forcedSpellTarget"] = m_forcedSpellTargetObjectId;
	}

	nlohmann::ordered_json mode = nlohmann::ordered_json::object();
	if (m_combatMode)
	{
		m_combatMode->SaveState(mode);
	}
	combat["mode"] = mode;
	session["combat"] = combat;
}

void MainState::ClearCombatSessionForLoad()
{
	m_combatMode.reset();
	m_combatParticipants.clear();
	m_combatForceEnrolledIds.clear();
	m_combatSelectedPartyMemberObjectId = -1;
	m_combatPaused = true;
	m_combatApproachMessage.clear();
	CancelCombatSpellTargeting();
	m_forcedSpellTargetObjectId = -1;
	m_forcedSpellTileValid = false;
	g_isCombatMode = false;
	if (g_defaultCursor)
	{
		g_Cursor = g_defaultCursor;
	}
}

void MainState::RestoreCombatEncounter(const nlohmann::ordered_json& combat)
{
	const CombatStyle style = CombatStyleFromToken(combat.value("style", std::string("realtime_pause")));

	if (g_Player && g_Player->GetAvatarObject())
	{
		const Vector3& pos = g_Player->GetAvatarObject()->GetPos();
		NotifyPathfindingGridUpdate(static_cast<int>(pos.x), static_cast<int>(pos.z), 32);
	}

	g_isCombatMode = true;
	ClearCombatConsole();
	AddCombatConsoleString(std::string("Combat restored (") + CombatStyleDisplayName(style) + ").", GREEN);
	m_combatPaused = combat.value("paused", true);
	ReadIdList(combat, "participants", m_combatParticipants);

	m_combatForceEnrolledIds.clear();
	if (combat.contains("forceEnrolled") && combat["forceEnrolled"].is_array())
	{
		for (const auto& item : combat["forceEnrolled"])
		{
			const int id = item.get<int>();
			if (GetObjectFromID(id))
			{
				m_combatForceEnrolledIds.insert(id);
			}
		}
	}

	const int selected = combat.value("selectedPartyMember", -1);
	m_combatSelectedPartyMemberObjectId = GetObjectFromID(selected) ? selected : -1;

	const int spellId = combat.value("spellTargetingSpellId", -1);
	const int casterId = combat.value("spellTargetingCasterId", -1);
	if (spellId >= 0 && GetObjectFromID(casterId))
	{
		m_combatSpellTargetingSpellId = spellId;
		m_combatSpellTargetingCasterId = casterId;
	}

	const int forcedTarget = combat.value("forcedSpellTarget", -1);
	if (forcedTarget > 0 && GetObjectFromID(forcedTarget))
	{
		m_forcedSpellTargetObjectId = forcedTarget;
	}

	m_combatMode = CreateCombatMode(style);
	if (m_combatMode)
	{
		const nlohmann::ordered_json mode = combat.contains("mode") ? combat["mode"] : nlohmann::ordered_json::object();
		m_combatMode->RestoreState(*this, mode);
	}
	if (style == CombatStyle::Original && m_combatPaused && m_combatSpellTargetingSpellId < 0)
	{
		if (AvatarHasManualOrders())
			SelectAvatarForOriginalOrders();
		else
			m_combatSelectedPartyMemberObjectId = -1;
	}

	if (g_combatCursor)
	{
		g_Cursor = g_combatCursor;
	}

	for (int id : m_combatParticipants)
	{
		U7Object* obj = GetObjectFromID(id);
		if (!obj || !obj->m_pathfindingPending || !obj->m_pathWaypoints.empty())
		{
			continue;
		}
		const bool party = obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC
			&& g_Player && g_Player->NPCIDInParty(obj->m_NPCID);
		obj->PathfindToDest(obj->GetDest(), true, party ? PathCallerTag::AvatarParty : PathCallerTag::Monster);
	}

	Log(std::string("MainState::RestoreCombatEncounter style=") + CombatStyleConfigToken(style)
		+ " paused=" + (m_combatPaused ? "1" : "0")
		+ " participants=" + std::to_string(m_combatParticipants.size()));
}

void MainState::ApplyLoadedSession(const nlohmann::ordered_json& session)
{
	g_flyingProjectiles.clear();
	if (session.contains("projectiles") && session["projectiles"].is_array())
	{
		for (const auto& item : session["projectiles"])
		{
			FlyingProjectile proj = ProjectileFromJson(item);
			U7Object* bolt = GetObjectFromID(proj.objectId);
			if (!bolt)
			{
				continue;
			}
			bolt->m_isProjectile = true;
			bolt->m_Visible = true;
			bolt->m_ShouldDraw = true;
			if (proj.speed > 0.1f)
			{
				bolt->m_speed = proj.speed;
			}
			g_flyingProjectiles.push_back(proj);
		}
	}

	const bool wantCombat = session.value("combatMode", false);
	if (!wantCombat || !kCombatStateEnabled)
	{
		ClearCombatSessionForLoad();
		if (!wantCombat && g_Player && (!session.contains("camera") || !session["camera"].contains("lockObjectId")))
		{
			LockCameraToAvatar();
		}
	}
	else if (!session.contains("combat") || !session["combat"].is_object())
	{
		ClearCombatSessionForLoad();
		Log("MainState::ApplyLoadedSession - legacy combat flag, starting a fresh encounter");
		EnterCombatMode();
	}
	else
	{
		ClearCombatSessionForLoad();
		RestoreCombatEncounter(session["combat"]);
	}

	if (session.contains("camera") && session["camera"].contains("lockObjectId"))
	{
		int lockId = session["camera"]["lockObjectId"].get<int>();
		if (lockId >= 0 && !GetObjectFromID(lockId))
		{
			lockId = -1;
		}
		g_cameraLockObjectId = lockId;
	}
}

void MainState::EnterCombatMode()
{
	if (!kCombatStateEnabled || g_isCombatMode)
		return;
	if (g_releaseTourRunning && !g_releaseTourFight)
		return;

	Log("MainState::EnterCombatMode");
	SetFirstPersonMouseLook(false);

	// The release tour picks the combat style itself, whatever the player's setting.
	const CombatStyle style = !g_releaseTourRunning ? GetCombatStylePreference()
		: g_releaseTourOriginalCombat ? CombatStyle::Original : CombatStyle::TurnBased;
	m_combatMode = CreateCombatMode(style);

	g_isCombatMode = true;
	ClearCombatConsole();
	m_combatPaused = true;
	m_combatSelectedPartyMemberObjectId = -1;
	m_combatParticipants.clear();
	m_combatForceEnrolledIds.clear();
	ClearCombatPartyTargets();

	if (g_combatCursor)
		g_Cursor = g_combatCursor;

	if (g_Player)
	{
		for (int pid : g_Player->GetPartyMemberIds())
		{
			auto itNpc = g_NPCData.find(pid);
			if (itNpc == g_NPCData.end() || !itNpc->second)
				continue;
			// Exult readies the best carried weapon when an NPC enters combat.
			ReadyBestWeapon(pid);
			EnsureCombatParticipant(itNpc->second->m_objectID);
		}
	}

	EnrollNearbyCombatHostiles();

	if (!m_combatApproachMessage.empty())
	{
		AddCombatConsoleString(m_combatApproachMessage, YELLOW);
		m_combatApproachMessage.clear();
	}

	if (m_combatMode)
		m_combatMode->OnEnter(*this);
	// Camera lock/unlock is owned by the active combat style (RTwP unlocks).
}

void MainState::LeaveCombatModeByPlayer()
{
	if (!g_isCombatMode)
		return;
	LeaveCombatMode();
	SuppressAutomaticCombat(kManualCombatExitCooldown);
}

void MainState::LeaveCombatMode()
{
	if (!g_isCombatMode)
		return;

	Log("MainState::LeaveCombatMode");
	AddConsoleString("Leaving combat.", GREEN);

	if (m_combatMode)
		m_combatMode->OnLeave(*this);
	m_combatMode.reset();

	// Clear chase/move leftovers on everyone who fought — hostiles used to keep
	// TB Hold/path flags and then walk-in-place in the next RTwP fight.
	for (int id : m_combatParticipants)
	{
		auto it = g_objectList.find(id);
		if (it == g_objectList.end() || !it->second)
			continue;
		U7Object* obj = it->second.get();
		StopCombatUnitActions(obj);
		obj->m_combatOrderMode = CombatOrderMode::Automatic;
		obj->m_cooldownTimer = 0.0;
	}

	m_combatParticipants.clear();
	m_combatForceEnrolledIds.clear();
	m_combatSelectedPartyMemberObjectId = -1;
	m_combatPaused = true;
	g_isCombatMode = false;
	m_combatApproachMessage.clear();
	CancelCombatSpellTargeting();
	m_forcedSpellTargetObjectId = -1;
	m_forcedSpellTileValid = false;
	ClearCombatPartyTargets();
	// Drop leftover combat chase paths so companions resume formation follow.
	ClearPartyFollowPaths();

	// Party following requires an Avatar-locked camera.
	if (!IsCameraLockedToAvatar())
		LockCameraToAvatar();

	if (g_defaultCursor)
		g_Cursor = g_defaultCursor;
}

void MainState::BeginCombatFighting()
{
	CancelCombatSpellTargeting();
	m_combatPaused = false;
	// Keep selection so ground rings / target highlight stay visible while fighting.
	AddCombatConsoleString("Fight!", RED);
	FireQueuedCombatSpells();
}

bool MainState::AvatarHasManualOrders() const
{
	if (!m_combatMode || m_combatMode->GetStyle() != CombatStyle::Original)
		return false;
	U7Object* avatar = g_Player ? g_Player->GetAvatarObject() : nullptr;
	return avatar && avatar->m_attackMode == static_cast<int>(AttackMode::Manual);
}

void MainState::SelectAvatarForOriginalOrders()
{
	if (!AvatarHasManualOrders())
		return;
	U7Object* avatar = g_Player ? g_Player->GetAvatarObject() : nullptr;
	if (!avatar)
		return;
	m_combatSelectedPartyMemberObjectId = static_cast<int>(avatar->m_ID);
}

void MainState::PauseCombatForOrders()
{
	m_combatPaused = true;
	if (m_combatMode && m_combatMode->GetStyle() == CombatStyle::Original)
	{
		AddCombatConsoleString("Combat paused.", YELLOW);
		if (AvatarHasManualOrders())
		{
			SelectAvatarForOriginalOrders();
			AddCombatConsoleString("Press Space to fight. Companions use their combat mode. You control the Avatar.", WHITE);
		}
		else
		{
			m_combatSelectedPartyMemberObjectId = -1;
			AddCombatConsoleString("Press Space to fight. Everyone fights on their own.", WHITE);
		}
		return;
	}
	AddCombatConsoleString("Combat paused.", YELLOW);
	AddCombatConsoleString("Click a party member, then click an enemy or the ground to assign orders.", WHITE);
	const bool firstPersonCombatCamera = g_firstPersonEnabled && m_combatMode
		&& m_combatMode->GetStyle() != CombatStyle::TurnBased;
	AddCombatConsoleString(firstPersonCombatCamera
		? "H: Hold   Ctrl+A: Automatic   Spellbook: cast on any target."
		: "H: Hold   A: Automatic   Spellbook: cast on any target.", WHITE);
	AddCombatConsoleString("Press Space when ready to resume.", WHITE);
}

bool MainState::BeginCombatSpellTargeting(int spellId, int casterObjectId)
{
	SpellData* spell = GetSpellData(spellId);
	if (!spell)
		return false;

	m_combatSpellTargetingSpellId = spellId;
	m_combatSpellTargetingCasterId = casterObjectId;
	m_combatSelectedPartyMemberObjectId = casterObjectId;

	const std::string label = spell->words.empty()
		? spell->name
		: (spell->name + " (" + spell->words + ")");
	if (spell->groundTarget)
		AddCombatConsoleString("Select a tile for " + label + " (B: Avatar tile, Esc: cancel).", SKYBLUE);
	else
		AddCombatConsoleString("Select a target for " + label + " (B: Avatar, Esc: cancel).", SKYBLUE);
	return true;
}

void MainState::CancelCombatSpellTargeting()
{
	m_combatSpellTargetingSpellId = -1;
	m_combatSpellTargetingCasterId = -1;
}

int MainState::TakeForcedSpellTarget()
{
	const int id = m_forcedSpellTargetObjectId;
	m_forcedSpellTargetObjectId = -1;
	return id;
}

void MainState::SetForcedSpellTile(int objId, int tileX, int tileZ, float tileY)
{
	m_forcedSpellTileValid = true;
	m_forcedSpellTileObjId = objId;
	m_forcedSpellTileX = tileX;
	m_forcedSpellTileZ = tileZ;
	m_forcedSpellTileY = tileY;
}

bool MainState::TakeForcedSpellTile(int& objId, int& tileX, int& tileZ, float& tileY)
{
	if (!m_forcedSpellTileValid)
		return false;
	objId = m_forcedSpellTileObjId;
	tileX = m_forcedSpellTileX;
	tileZ = m_forcedSpellTileZ;
	tileY = m_forcedSpellTileY;
	m_forcedSpellTileValid = false;
	return true;
}

void MainState::IssueCombatSpellOrder(U7Object* caster, int spellId, U7Object* target)
{
	if (!caster)
		return;

	SpellData* spell = GetSpellData(spellId);
	if (!spell)
		return;

	// Untargeted spells (Swarm, etc.) use the caster as a placeholder target id.
	if (!target)
		target = caster;

	// Turn-Based: one free act per turn (shared with attacks); casting ends the turn.
	if (m_combatMode && m_combatMode->GetStyle() == CombatStyle::TurnBased)
	{
		auto* tb = static_cast<TurnBasedCombatMode*>(m_combatMode.get());
		if (tb->GetPhase() != TurnBasedCombatMode::Phase::Planning)
		{
			AddCombatConsoleString("Cannot cast while resolving an action.", YELLOW);
			return;
		}
		if (tb->GetActiveUnitId() != static_cast<int>(caster->m_ID))
		{
			AddCombatConsoleString("Only the active unit can cast this turn.", YELLOW);
			return;
		}
		if (!tb->TryCommitAct())
		{
			if (tb->GetApRemaining() + 0.001f < tb->GetHalfApThreshold())
				AddCombatConsoleString("Moved too far to act this turn.", YELLOW);
			else
				AddCombatConsoleString("Already acted this turn.", YELLOW);
			return;
		}

		caster->m_combatSpellId = -1;
		caster->m_combatSpellTargetId = 0;
		caster->m_combatSpellHasTile = false;
		caster->m_target = 0;
		caster->m_combatPathTargetId = 0;
		caster->m_pathWaypoints.clear();
		caster->m_currentWaypointIndex = 0;
		caster->m_pathfindingPending = false;
		caster->m_isMoving = false;
		caster->SetDest(caster->GetPos());
		caster->m_combatOrderMode = CombatOrderMode::Hold;
		caster->m_combatMoveOrder = false;

		const std::string casterName = caster->m_name.empty() ? "Caster" : caster->m_name;
		const std::string label = spell->words.empty()
			? spell->name
			: (spell->name + " (" + spell->words + ")");
		AddCombatConsoleString(casterName + " casts " + label + ".", GREEN);

		caster->m_pauseOrdersOnNextSpellProjectile = true;
		GumpSpellbook::RunSpellCast(spellId, caster, static_cast<int>(target->m_ID));
		if (MarkNewestFlyingProjectilePauseCasterOnHit(static_cast<int>(caster->m_ID)))
			caster->m_pauseOrdersOnNextSpellProjectile = false;
		else if (!caster->IsInUsecodeScript())
			caster->m_pauseOrdersOnNextSpellProjectile = false;
		tb->EndActiveTurn();
		return;
	}

	caster->m_combatSpellId = spellId;
	caster->m_combatSpellTargetId = target->m_ID;
	caster->m_combatSpellHasTile = false;
	caster->m_target = spell->targeted ? target->m_ID : 0;
	caster->m_combatMoveOrder = false;
	// Queued cast is the current manual order; do not fall into Auto/melee.
	caster->m_combatOrderMode = CombatOrderMode::Attack;

	const std::string casterName = caster->m_name.empty() ? "Caster" : caster->m_name;
	const std::string label = spell->words.empty()
		? spell->name
		: (spell->name + " (" + spell->words + ")");
	if (!spell->targeted || target == caster)
		AddCombatConsoleString(casterName + " will cast " + label + ".", GREEN);
	else
	{
		const std::string targetName = target->m_name.empty() ? "target" : target->m_name;
		AddCombatConsoleString(casterName + " will cast " + label + " on " + targetName + ".", GREEN);
	}
}

void MainState::IssueCombatGroundSpellOrder(U7Object* caster, int spellId, int tileX, int tileZ, float tileY)
{
	if (!caster)
		return;

	SpellData* spell = GetSpellData(spellId);
	if (!spell)
		return;

	if (tileX < 0 || tileZ < 0 || tileX >= 3072 || tileZ >= 3072)
		return;

	if (m_combatMode && m_combatMode->GetStyle() == CombatStyle::TurnBased)
	{
		auto* tb = static_cast<TurnBasedCombatMode*>(m_combatMode.get());
		if (tb->GetPhase() != TurnBasedCombatMode::Phase::Planning)
		{
			AddCombatConsoleString("Cannot cast while resolving an action.", YELLOW);
			return;
		}
		if (tb->GetActiveUnitId() != static_cast<int>(caster->m_ID))
		{
			AddCombatConsoleString("Only the active unit can cast this turn.", YELLOW);
			return;
		}
		if (!tb->TryCommitAct())
		{
			if (tb->GetApRemaining() + 0.001f < tb->GetHalfApThreshold())
				AddCombatConsoleString("Moved too far to act this turn.", YELLOW);
			else
				AddCombatConsoleString("Already acted this turn.", YELLOW);
			return;
		}

		caster->m_combatSpellId = -1;
		caster->m_combatSpellTargetId = 0;
		caster->m_combatSpellHasTile = false;
		caster->m_target = 0;
		caster->m_combatPathTargetId = 0;
		caster->m_pathWaypoints.clear();
		caster->m_currentWaypointIndex = 0;
		caster->m_pathfindingPending = false;
		caster->m_isMoving = false;
		caster->SetDest(caster->GetPos());
		caster->m_combatOrderMode = CombatOrderMode::Hold;
		caster->m_combatMoveOrder = false;

		const std::string casterName = caster->m_name.empty() ? "Caster" : caster->m_name;
		const std::string label = spell->words.empty()
			? spell->name
			: (spell->name + " (" + spell->words + ")");
		AddCombatConsoleString(casterName + " casts " + label + " at ("
			+ std::to_string(tileX) + ", " + std::to_string(tileZ) + ").", GREEN);

		caster->m_pauseOrdersOnNextSpellProjectile = true;
		SetForcedSpellTile(0, tileX, tileZ, tileY);
		GumpSpellbook::RunSpellCast(spellId, caster, -1);
		if (MarkNewestFlyingProjectilePauseCasterOnHit(static_cast<int>(caster->m_ID)))
			caster->m_pauseOrdersOnNextSpellProjectile = false;
		else if (!caster->IsInUsecodeScript())
			caster->m_pauseOrdersOnNextSpellProjectile = false;
		tb->EndActiveTurn();
		return;
	}

	caster->m_combatSpellId = spellId;
	caster->m_combatSpellTargetId = 0;
	caster->m_combatSpellHasTile = true;
	caster->m_combatSpellTileX = tileX;
	caster->m_combatSpellTileZ = tileZ;
	caster->m_combatSpellTileY = tileY;
	caster->m_target = 0;
	caster->m_combatMoveOrder = false;
	caster->m_combatOrderMode = CombatOrderMode::Attack;

	const std::string casterName = caster->m_name.empty() ? "Caster" : caster->m_name;
	const std::string label = spell->words.empty()
		? spell->name
		: (spell->name + " (" + spell->words + ")");
	AddCombatConsoleString(casterName + " will cast " + label + " at ("
		+ std::to_string(tileX) + ", " + std::to_string(tileZ) + ").", GREEN);
}

void MainState::FireQueuedCombatSpells()
{
	if (!g_Player)
		return;

	for (int npcId : g_Player->GetPartyMemberIds())
	{
		auto itNpc = g_NPCData.find(npcId);
		if (itNpc == g_NPCData.end() || !itNpc->second)
			continue;
		auto itObj = g_objectList.find(itNpc->second->m_objectID);
		if (itObj == g_objectList.end() || !itObj->second)
			continue;

		U7Object* caster = itObj->second.get();
		const bool tileCast = caster->m_combatSpellHasTile;
		if (caster->m_combatSpellId < 0)
			continue;
		if (!tileCast && caster->m_combatSpellTargetId <= 0)
			continue;

		const int spellId = caster->m_combatSpellId;
		const int targetId = caster->m_combatSpellTargetId;
		const int tileX = caster->m_combatSpellTileX;
		const int tileZ = caster->m_combatSpellTileZ;
		const float tileY = caster->m_combatSpellTileY;
		caster->m_combatSpellId = -1;
		caster->m_combatSpellTargetId = 0;
		caster->m_combatSpellHasTile = false;

		// Spell was the attack order — do not fall through into melee on the same target.
		caster->m_target = 0;
		caster->m_combatPathTargetId = 0;
		caster->m_pathWaypoints.clear();
		caster->m_currentWaypointIndex = 0;
		caster->m_pathfindingPending = false;
		caster->m_isMoving = false;
		caster->SetDest(caster->GetPos());
		caster->m_combatOrderMode = CombatOrderMode::Hold;

		if (!tileCast)
		{
			U7Object* target = GetObjectFromID(targetId);
			if (!target || target->GetIsDead() || target->IsDeathStatus())
			{
				AddCombatConsoleString(
					(caster->m_name.empty() ? "Caster" : caster->m_name) + " spell fizzled — target is gone.",
					YELLOW);
				NotifyCombatantCannotContinue(caster, "needs a new order!");
				continue;
			}
		}
		else
		{
			SetForcedSpellTile(0, tileX, tileZ, tileY);
		}

		// Projectile spells defer the bolt until UC_ATTACK mid-cast; mark so the
		// eventual missile pauses orders on hit. Instant spells pause when the
		// cast script finishes (see UpdateUsecodeScript).
		caster->m_pauseOrdersOnNextSpellProjectile = true;
		GumpSpellbook::RunSpellCast(spellId, caster, tileCast ? -1 : targetId);
		if (MarkNewestFlyingProjectilePauseCasterOnHit(static_cast<int>(caster->m_ID)))
		{
			caster->m_pauseOrdersOnNextSpellProjectile = false;
		}
		else if (!caster->IsInUsecodeScript())
		{
			caster->m_pauseOrdersOnNextSpellProjectile = false;
			NotifyCombatantCannotContinue(caster, "needs a new order!");
		}
	}
}

void MainState::NotifyCombatantCannotContinue(U7Object* member, const std::string& reason)
{
	if (!g_isCombatMode || !member)
		return;

	// Release tour: nobody is there to give orders, so fight on by itself.
	if (g_releaseTourRunning)
	{
		member->m_combatOrderMode = CombatOrderMode::Automatic;
		member->m_combatMoveOrder = false;
		member->m_combatSpellId = -1;
		member->m_combatSpellTargetId = 0;
		member->m_combatSpellHasTile = false;
		return;
	}

	// Finished/blocked manual action → Hold until the player gives a new order.
	member->m_combatOrderMode = CombatOrderMode::Hold;
	member->m_combatMoveOrder = false;
	member->m_target = 0;
	member->m_combatSpellId = -1;
	member->m_combatSpellTargetId = 0;
	member->m_combatSpellHasTile = false;

	const std::string name = member->m_name.empty() ? "Party member" : member->m_name;
	AddCombatConsoleString(name + " " + reason, YELLOW);

	// Turn-Based owns its own AP/turn flow; do not force an RTwP pause prompt.
	if (m_combatMode && m_combatMode->GetStyle() == CombatStyle::TurnBased)
		return;

	m_combatPaused = true;
	m_combatSelectedPartyMemberObjectId = member->m_ID;
	AddCombatConsoleString("Combat paused. Give a new order, then press Space.", WHITE);
}

void MainState::IssueCombatMoveOrder(U7Object* member, const Vector3& dest)
{
	if (!member)
		return;

	Vector3 moveDest = dest;
	moveDest.y = member->m_Pos.y;

	member->m_target = 0;
	member->m_combatSpellId = -1;
	member->m_combatSpellTargetId = 0;
	member->m_combatSpellHasTile = false;
	member->m_combatMoveOrder = true;
	member->m_combatOrderMode = CombatOrderMode::Move;
	member->PathfindToDest(moveDest, /*allowHierarchical=*/true, PathCallerTag::AvatarParty);

	AddCombatConsoleString(
		member->m_name + " moving to ("
		+ std::to_string((int)moveDest.x) + ", "
		+ std::to_string((int)moveDest.z) + ").",
		GREEN);
}

void MainState::HandleCombatOrdersClick()
{
	if (!IsCombatOrdersPaused())
		return;

	// Mark/Recall keep packs open. A click on a stone in that pack is the spell target.
	// A ground spell does not place its field on an item inside a bag.
	if (IsCombatSpellTargeting() && g_gumpManager && g_gumpManager->m_isMouseOverGump &&
		g_gumpManager->m_gumpUnderMouse && !g_gumpManager->m_draggingObject)
	{
		SpellData* spell = GetSpellData(m_combatSpellTargetingSpellId);
		if (spell && spell->groundTarget)
			return;

		U7Object* selected = g_gumpManager->m_gumpUnderMouse->GetObjectUnderMousePointer();
		if (selected)
		{
			U7Object* caster = GetObjectFromID(m_combatSpellTargetingCasterId);
			if (!caster && m_combatSelectedPartyMemberObjectId >= 0)
				caster = GetObjectFromID(m_combatSelectedPartyMemberObjectId);
			if (caster)
				IssueCombatSpellOrder(caster, m_combatSpellTargetingSpellId, selected);
			CancelCombatSpellTargeting();
		}
		return;
	}

	if (g_gumpManager && (g_gumpManager->m_isMouseOverGump || g_gumpManager->m_draggingObject))
		return;
	if (g_mouseOverUI)
		return;

	U7Object* clicked = g_objectUnderMousePointer;

	// Spellbook targeting wins over TB attack/move — otherwise clicking an enemy
	// for Vas Flam (etc.) is treated as an out-of-range weapon attack and wastes AP.
	// U7 allows any spell on any target (party, self, enemy, etc.).
	if (IsCombatSpellTargeting())
	{
		U7Object* caster = GetObjectFromID(m_combatSpellTargetingCasterId);
		if (!caster)
			caster = (m_combatSelectedPartyMemberObjectId >= 0)
				? GetObjectFromID(m_combatSelectedPartyMemberObjectId)
				: nullptr;

		SpellData* spell = GetSpellData(m_combatSpellTargetingSpellId);
		if (spell && spell->groundTarget && caster)
		{
			int ignoredObj = 0;
			int tileX = 0;
			int tileZ = 0;
			float tileY = caster->m_Pos.y;
			if (GroundSpellTileFrom(clicked, caster->m_Pos.y, ignoredObj, tileX, tileZ, tileY))
				IssueCombatGroundSpellOrder(caster, m_combatSpellTargetingSpellId, tileX, tileZ, tileY);
			CancelCombatSpellTargeting();
			return;
		}

		if (clicked && caster)
			IssueCombatSpellOrder(caster, m_combatSpellTargetingSpellId, clicked);

		if (!clicked)
			AddCombatConsoleString("Spell targeting cancelled.", YELLOW);
		CancelCombatSpellTargeting();
		return;
	}

	// Turn-Based owns its own click rules (active unit only, AP-limited move).
	if (m_combatMode && m_combatMode->HandleOrdersClick(*this))
		return;

	if (clicked && IsCombatPartyMemberObject(clicked))
	{
		const bool original = m_combatMode && m_combatMode->GetStyle() == CombatStyle::Original;
		const bool orderingAvatar = clicked->m_NPCID == 0 && AvatarHasManualOrders();
		if (original && !orderingAvatar)
		{
			const std::string name = clicked->m_name.empty() ? "Companion" : clicked->m_name;
			AddCombatConsoleString(
				name + " fights on their own (" + AttackModeName(clicked->m_attackMode) + ").",
				SKYBLUE);
			return;
		}
		m_combatSelectedPartyMemberObjectId = clicked->m_ID;
		if (original)
		{
			AddCombatConsoleString(
				"Selected " + clicked->m_name + " — click an enemy or the ground.",
				SKYBLUE);
		}
		else
		{
			const bool firstPersonCombatCamera = g_firstPersonEnabled && m_combatMode
				&& m_combatMode->GetStyle() != CombatStyle::TurnBased;
			AddCombatConsoleString(
				"Selected " + clicked->m_name + " (" + DescribeCombatOrder(clicked)
				+ (firstPersonCombatCamera
					? ") — enemy/ground, or H Hold / Ctrl+A Automatic."
					: ") — enemy/ground, or H Hold / A Automatic."),
				SKYBLUE);
		}
		return;
	}

	if (m_combatMode && m_combatMode->GetStyle() == CombatStyle::Original)
	{
		if (!AvatarHasManualOrders())
		{
			if (clicked && IsCombatEnemyObject(clicked))
			{
				AddCombatConsoleString(
					"The party fights on its own. Set the Avatar to manual to give orders.",
					SKYBLUE);
			}
			return;
		}
		SelectAvatarForOriginalOrders();
	}

	if (m_combatSelectedPartyMemberObjectId < 0)
	{
		AddCombatConsoleString("Select a party member first.", YELLOW);
		return;
	}

	auto itMember = g_objectList.find(m_combatSelectedPartyMemberObjectId);
	if (itMember == g_objectList.end() || !itMember->second)
		return;

	U7Object* member = itMember->second.get();

	if (clicked && IsCombatEnemyObject(clicked))
	{
		IssueCombatAttackOrder(member, clicked);
		return;
	}

	IssueCombatMoveOrder(member, g_terrainUnderMousePointer);
}

void MainState::UpdateCombatMode()
{
	if (!g_isCombatMode)
		return;

	const double tOther0 = GetTime();
	EnrollNearbyCombatHostiles();

	// Prune despawned / dead / unreachable auto-enrolled hostiles.
	// Destard drakes that pass crow-fly but cannot ValidateMove to the party
	// must leave the list so they do not eat initiative turns doing nothing.
	auto it = m_combatParticipants.begin();
	while (it != m_combatParticipants.end())
	{
		auto objIt = g_objectList.find(*it);
		if (objIt == g_objectList.end() || !objIt->second ||
		    objIt->second->GetIsDead() || objIt->second->IsDeathStatus())
		{
			it = m_combatParticipants.erase(it);
			continue;
		}
		U7Object* obj = objIt->second.get();
		const int id = *it;
		const bool forceEnrolled = m_combatForceEnrolledIds.count(id) > 0;
		// Prune with the chase leash so valid mid-fight chases past 16 tiles stay.
		// Destard drakes with no ValidateMove path still fail and drop out.
		if (!forceEnrolled && IsHostileCombatUnit(obj)
			&& !HasCombatWalkPathToParty(obj, kHostileAggroRangeTiles, kHostileAggroRangeTiles))
		{
			it = m_combatParticipants.erase(it);
			continue;
		}
		++it;
	}
	g_perf.msCombatOther += (GetTime() - tOther0) * 1000.0;

	if (m_combatMode)
		m_combatMode->Update(*this);

	// Combat ends only when the player leaves (C / Esc / paperdoll). Do not
	// auto-leave when every foe is KO'd — outside combat, sleep-mend wakes them.
}

void MainState::ClearPartyFollowPaths()
{
	if (!g_Player)
		return;
	for (int npcId : g_Player->GetPartyMemberIds())
	{
		if (npcId == 0)
			continue;
		auto itNpc = g_NPCData.find(npcId);
		if (itNpc == g_NPCData.end() || !itNpc->second)
			continue;
		auto itObj = g_objectList.find(itNpc->second->m_objectID);
		if (itObj == g_objectList.end() || !itObj->second)
			continue;
		U7Object* member = itObj->second.get();
		member->m_pathWaypoints.clear();
		member->m_currentWaypointIndex = 0;
		member->m_pathfindingPending = false;
		member->m_isSchedulePath = false;
		member->ClearPendingUsecode();
	}
	// Followers re-plan from scratch on the next update.
	m_partyFollowState.clear();
}

bool MainState::IsWorldPosOnScreen(Vector3 pos) const
{
	const Vector2 s = GetWorldToScreen(Vector3{ pos.x, pos.y + 1.0f, pos.z }, g_camera);
	return s.x >= 0.0f && s.y >= 0.0f &&
		s.x <= (float)GetScreenWidth() && s.y <= (float)GetScreenHeight();
}

void MainState::HoldPartyFollower(U7Object* member)
{
	member->m_pathWaypoints.clear();
	member->m_currentWaypointIndex = 0;
	member->SetDest(member->GetPos());
	member->m_isMoving = false;
}

bool MainState::PlanPartyFollowerPath(U7Object* member, const Vector3& goal)
{
	const Vector3 pos = member->GetPos();
	auto xzDist = [](const Vector3& a, const Vector3& b)
	{
		return sqrtf((a.x - b.x) * (a.x - b.x) + (a.z - b.z) * (a.z - b.z));
	};

	// 1. A* to the slot. Accept it only if it really ends there; a near miss
	//    on the wrong side of a rail or a river is how followers used to end
	//    up walking into bridges.
	auto path = g_pathfindingSystem->FindPath(pos, goal, member, true, PathCallerTag::AvatarParty);
	if (!path.empty() && xzDist(path.back(), goal) <= 1.5f && fabsf(path.back().y - goal.y) <= 1.1f)
	{
		member->m_isSchedulePath = false;
		member->ApplyPathWaypoints(std::move(path));
		return true;
	}

	// 2. The Avatar's own trail: every point on it is a tile he stood on, at
	//    the height he stood at, so it crosses bridges and gaps A* missed.
	const auto& trail = m_avatarTrail.Points();
	const int from = m_avatarTrail.FindNear(pos, 1.5f, 1.1f);
	const int to = m_avatarTrail.FindNear(goal, 3.0f, 1.1f);
	if (from < 0 || to < 0 || from == to)
		return false;

	std::vector<Vector3> waypoints;
	waypoints.push_back(pos);
	const int stepDir = from < to ? 1 : -1;
	for (int i = from; ; i += stepDir)
	{
		waypoints.push_back(trail[i]);
		if (i == to)
			break;
	}
	if (xzDist(trail[to], goal) > 0.1f)
		waypoints.push_back(goal);
	member->m_isSchedulePath = false;
	member->ApplyPathWaypoints(std::move(waypoints));
	return !member->m_pathWaypoints.empty();
}

void MainState::MaybeUpdatePartyFollowing()
{
	// Original party follow (partymov.c): the Avatar leads, rows of 2, 3 and 2
	// behind, turned in quarter turns. Each follower walks a path (or the
	// Avatar's trail) to a slot that has been checked as reachable, or stands
	// still. Nobody walks straight at a slot that has not been checked.
	if (!g_Player || !g_pathfindingSystem)
		return;
	if (!g_releaseTourRunning && (!IsCameraLockedToAvatar() || !g_allowInput))
		return;

	U7Object* avatar = g_Player->GetAvatarObject();
	if (!avatar)
		return;

	const Vector3 avatarPos = avatar->GetPos();
	const float now = (float)GetTime();
	const float dt = g_Engine->LastFrameInSeconds();

	// Anchor tile with a little hysteresis: the Avatar moves freely, and one
	// stopped on a tile edge must not flip the whole formation back and forth.
	{
		const float cx = m_partyAnchorX + 0.5f;
		const float cz = m_partyAnchorZ + 0.5f;
		const bool keep = m_partyAnchorX != INT_MIN &&
			fabsf(avatarPos.x - cx) < 0.75f && fabsf(avatarPos.z - cz) < 0.75f &&
			fabsf(avatarPos.y - m_partyAnchorY) < 0.5f;
		if (!keep)
		{
			m_partyAnchorX = (int)floorf(avatarPos.x);
			m_partyAnchorZ = (int)floorf(avatarPos.z);
			m_partyAnchorY = avatarPos.y;
			m_partyAnchorSince = now;
		}
	}
	const int ax = m_partyAnchorX;
	const int az = m_partyAnchorZ;
	// Resting: the Avatar has not left his tile for a moment.
	const bool avatarResting = now - m_partyAnchorSince > 0.4f && !avatar->m_isMoving;

	m_avatarTrail.Record(avatarPos);

	// Facing comes from where the Avatar has been walking, not his exact
	// facing, so a small turn does not swing every slot into a wall.
	if (m_partyFacing < 0)
	{
		m_partyFacing = PartyFormation::UpdateFacing(-1,
			PartyFormation::HeadingFromDelta(avatar->m_Direction.x * 4.0f, avatar->m_Direction.z * 4.0f));
	}
	m_partyFacing = PartyFormation::UpdateFacing(m_partyFacing, m_avatarTrail.RecentHeading(3));

	// Formation members in party order. Downed and sleeping members drop out
	// of the formation, as in the original, and the rest close up.
	std::vector<U7Object*> following;
	for (int npcId : g_Player->GetPartyMemberIds())
	{
		if (npcId == 0)
			continue;
		auto itNpc = g_NPCData.find(npcId);
		if (itNpc == g_NPCData.end() || !itNpc->second)
			continue;
		auto itObj = g_objectList.find(itNpc->second->m_objectID);
		if (itObj == g_objectList.end() || !itObj->second)
			continue;
		U7Object* member = itObj->second.get();
		if (member == avatar || member->IsDeathStatus() || member->GetIsDead())
			continue;
		if (member->IsKnockedOut() || (member->m_flags & kObjFlagAsleep) != 0)
			continue;
		following.push_back(member);
	}
	if (following.empty())
		return;
	const int partySize = std::min(1 + (int)following.size(), PartyFormation::kMaxPartySize);

	// Work the formation out again only when the anchor tile, facing or party
	// changes. While the Avatar stands still the spots stay put.
	std::vector<int> memberIds;
	for (U7Object* member : following)
		memberIds.push_back(member->m_NPCID);
	const bool formationChanged = !m_partyReach.IsBuiltAt(ax, az, m_partyAnchorY) ||
		m_partyGoalsFacing != m_partyFacing || m_partyGoalsMembers != memberIds;
	if (formationChanged)
	{
		m_partyReach.Build(*g_pathfindingSystem, ax, az, m_partyAnchorY, 8, avatar);
		m_partyGoals = PartyFormation::AssignGoals(*g_pathfindingSystem, m_partyReach, m_avatarTrail,
			ax, az, m_partyFacing, partySize);
		m_partyGoalsFacing = m_partyFacing;
		m_partyGoalsMembers = memberIds;
		for (auto& entry : m_partyFollowState)
			entry.second.settled = false;
	}
	const auto& goals = m_partyGoals;

	int replansLeft = m_partyFollowReplansPerFrame;
	for (int k = 0; k < (int)following.size(); ++k)
	{
		U7Object* member = following[k];
		PartyFollowState& st = m_partyFollowState[member->m_NPCID];

		// Same pose-script lock as the Avatar. Formation must not pull them
		// out of a stumble or cast. Other Lua scripts do not set this.
		if (member->IsInUsecodeScript())
		{
			member->m_pathfindingPending = false;
			HoldPartyFollower(member);
			continue;
		}

		// Manual combat orders own the actor; do not yank them into formation.
		if (HasManualCombatOrder(member) || member->m_pathfindingPending)
			continue;

		const Vector3 pos = member->GetPos();
		const float distAvatar = sqrtf((pos.x - avatarPos.x) * (pos.x - avatarPos.x) +
			(pos.z - avatarPos.z) * (pos.z - avatarPos.z));
		const bool onScreen = IsWorldPosOnScreen(pos);
		const PartyFormation::Goal goal = (k + 1 < (int)goals.size()) ? goals[k + 1] : PartyFormation::Goal{};

		if (!goal.valid)
		{
			// Nowhere checked to stand near the Avatar right now (crowded
			// ledge, mid-teleport). Wait rather than walk at nothing.
			HoldPartyFollower(member);
			st.lostSeconds += dt;
			continue;
		}

		// The original only teleports followers the player cannot see.
		const bool farBehind = distAvatar > m_partyFollowWarpDistance;
		const bool lostLong = st.lostSeconds > m_partyFollowLostSeconds;
		if ((!onScreen && (farBehind || lostLong)) || st.lostSeconds > m_partyFollowGiveUpSeconds)
		{
			member->m_pathWaypoints.clear();
			member->m_currentWaypointIndex = 0;
			member->SetPos(goal.pos);
			member->SetDest(goal.pos);
			member->m_isMoving = false;
			st = PartyFollowState{};
			continue;
		}

		const float goalDist = sqrtf((pos.x - goal.pos.x) * (pos.x - goal.pos.x) +
			(pos.z - goal.pos.z) * (pos.z - goal.pos.z));
		const bool sameLevel = fabsf(pos.y - goal.pos.y) < 0.6f;

		// Settled followers stay put until the formation changes (the Avatar
		// moves on). They do not shuffle to perfect their spot.
		if (st.settled)
		{
			if (member->m_pathWaypoints.empty())
				HoldPartyFollower(member);
			st.lostSeconds = 0.0f;
			continue;
		}

		// Arrived: within about a tile's width of the spot. A follower that
		// stops a hair short, over a tile edge, is not sent back for it.
		const bool arrived = sameLevel && goalDist <= 0.75f;

		// With the Avatar resting, a follower close to its spot that has
		// nowhere left to go (path done, or blocked by a friend) stops there.
		const bool closeEnough = avatarResting && sameLevel &&
			((member->m_pathWaypoints.empty() && goalDist <= 1.5f) ||
			 (member->m_moveStuckFrames >= 15 && goalDist <= 2.5f));

		if (arrived || closeEnough)
		{
			if (member->m_pathWaypoints.empty() || closeEnough)
				HoldPartyFollower(member);
			st.goal = goal.pos;
			st.hasGoal = true;
			st.lostSeconds = 0.0f;
			if (avatarResting)
				st.settled = true;
			continue;
		}

		// Keep walking the current path unless the slot has moved off its end
		// or the follower is stuck.
		bool needPlan = member->m_pathWaypoints.empty() || !st.hasGoal;
		if (!needPlan)
		{
			const Vector3& end = member->m_pathWaypoints.back();
			const float drift = sqrtf((end.x - goal.pos.x) * (end.x - goal.pos.x) +
				(end.z - goal.pos.z) * (end.z - goal.pos.z));
			needPlan = drift >= 1.5f || fabsf(end.y - goal.pos.y) > 1.1f || member->m_moveStuckFrames >= 15;
		}

		if (needPlan && replansLeft > 0 && now >= st.nextReplanTime)
		{
			--replansLeft;
			st.nextReplanTime = now + 0.25f;
			st.goal = goal.pos;
			st.hasGoal = true;
			if (!PlanPartyFollowerPath(member, goal.pos))
				HoldPartyFollower(member);
		}
		else if (needPlan && member->m_pathWaypoints.empty())
		{
			// Waiting for a planning slot: stand rather than walk blind.
			HoldPartyFollower(member);
		}

		if (member->m_pathWaypoints.empty())
			st.lostSeconds += dt;
		else
			st.lostSeconds = 0.0f;
	}
}

void MainState::BuildDemoHelpGUI()
{
    m_demoHelpScreen = new Gui();
    m_demoHelpScreen->m_Font = g_SmallFont;

    // Panel size adjusted to comfortably fit the new layout
    m_demoHelpScreen->SetLayout(20, 30, 600, 300, g_DrawScale, Gui::GUIP_USE_XY);
    m_demoHelpScreen->AddOctagonBox(GUI_DEMO_HELP_PANEL, 0, 0, 600, 300, g_Borders);

    m_demoHelpScreen->AddTextArea(GUI_DEMO_HELP_TITLE, g_SmallFont.get(), "How to play Ultima VII Revisited", 320, 12, 0, 0,
                              Color{255, 255, 255, 255}, GuiTextArea::CENTERED, 0, 1, true);

	int idOffset = 1;
	int textY = 18;

	m_demoHelpScreen->AddTextArea(GUI_DEMO_HELP_TITLE + idOffset++, g_SmallFont.get(), "MOVEMENT:\nTo move the Avatar, you can:\n* Double-Right-Click to move to a location.\n* Use the WASD keys to move, and Q and E to rotate the camera (or hold the middle mouse button and drag).\n* Hold the right mouse button to make the Avatar move towards the mouse cursor.", 10, textY,
	                           0, 0, WHITE, GuiTextArea::LEFT, 0, 1, false);

	textY += 76;

	m_demoHelpScreen->AddTextArea(GUI_DEMO_HELP_TITLE + idOffset++, g_SmallFont.get(), "CHARACTER SCREENS:\nDouble-Click the Avatar to open the Avatar's character screen.\nDouble-click the backpack to open it. From here, you can drag items onto the Avatar or into the world.\nClick the heart icon on a character's screen to see that character's stats.\nClick the disk icon to bring up the Save/Load screen.\nClick the check mark to close any open screen.", 10, textY,
									0, 0, WHITE, GuiTextArea::LEFT, 0, 1, false);

	textY += 92;

	m_demoHelpScreen->AddTextArea(GUI_DEMO_HELP_TITLE + idOffset++, g_SmallFont.get(), "INTERACTIONS:\nHold the mouse over an object to get a popup saying what it is.\nDrag objects and drop them on the Avatar or a party member (or an open backpack) to add them to inventory.\nDouble-click objects in the world to interact with them. If you can use an object on another object (like a key),\n     you get a green target cursor. Use this to select the target.\nDouble-click NPCs to talk to them.\n", 10, textY,
								0, 0, WHITE, GuiTextArea::LEFT, 0, 1, false);


    // Back button at bottom center
	 m_demoHelpScreen->AddStretchButtonCentered(GUI_DEMO_HELP_BACK, 280,
	 	 "Back to Game",
	 	 g_ActiveButtonL, g_ActiveButtonR, g_ActiveButtonM,
	 	 g_ActiveButtonL, g_ActiveButtonR, g_ActiveButtonM, 0);

    m_demoHelpScreen->m_Active = false;
    m_demoHelpScreen->m_Draggable = false;
}


void MainState::BuildSandboxHelpGUI()
{
    m_sandboxHelpScreen = new Gui();
    m_sandboxHelpScreen->m_Font = g_SmallFont;

    m_sandboxHelpScreen->SetLayout(20, 30, 600, 300, g_DrawScale, Gui::GUIP_USE_XY);
    m_sandboxHelpScreen->AddOctagonBox(GUI_DEMO_HELP_PANEL, 0, 0, 600, 300, g_Borders);

    m_sandboxHelpScreen->AddTextArea(GUI_DEMO_HELP_TITLE, g_SmallFont.get(), "Welcome to Ultima VII Revisited Sandbox Mode!", 300, 12, 0, 0,
                              Color{255, 255, 255, 255}, GuiTextArea::CENTERED, 0, 1, true);

	int idOffset = 1;
	auto addText = [&](const char* text, int x, int y)
	{
		m_sandboxHelpScreen->AddTextArea(GUI_DEMO_HELP_TITLE + idOffset++, g_SmallFont.get(), text, x, y,
			0, 0, WHITE, GuiTextArea::LEFT, 0, 1, false);
	};

	addText("In sandbox mode, you can pick the game apart and see how it works behind the scenes.", 10, 30);
	addText("Click anywhere on the minimap to go there.\nTry out the debug menu on the right to turn NPC schedules on/off, find specific NPCs and rename scripts.", 10, 52);

	// The keys go in two columns, function keys on the left, so that they all
	// fit above the button. Each column is a list of keys and a list of what
	// they do, line for line.
	const int keysY = 96;
	addText("F1\nF2\nShift+F2\nF4\nF5\nF7\nF8\nF9\nF10\nF11", 10, keysY);
	addText("Shape Editor\nObject Editor\nDrop a test firework (goes off in 3 seconds)\nSUPER PIXELLATION MODE\nLock camera to unit under cursor (or Avatar)\nAllow hack moving (move anything)\nLua script debug text\nShow object bounding boxes\nShow pathfinding info\nHighlight objects with scripts", 70, keysY);
	addText("PageUp\nPageDown\nMinus Key\nPlus Key\nKeypad Enter\nCtrl+O\nCtrl+F", 330, keysY);
	addText("Move the camera up one floor\nMove the camera down one floor\nSpeed up time\nSlow down time\nJump time forward one hour\nToggle perf counter\nObject Finder", 415, keysY);

    // Back button at bottom center
	 m_sandboxHelpScreen->AddStretchButtonCentered(GUI_SANDBOX_HELP_BACK, 280,
	 	 "Back to Game",
	 	 g_ActiveButtonL, g_ActiveButtonR, g_ActiveButtonM,
	 	 g_ActiveButtonL, g_ActiveButtonR, g_ActiveButtonM, 0);

    m_sandboxHelpScreen->m_Active = false;
    m_sandboxHelpScreen->m_Draggable = false;
}

int MainState::SpawnMonster(int monsterType, int x, int y, int z)
{
		if (monsterType < 0 || monsterType >= (int)g_monsterData.size())
			return -1;

		unsigned int newId = GetNextID();

		MonsterData monData = g_monsterData[monsterType];

		// Tile centers (NPCs use the same convention); MonsterInit also snaps.
		U7Object* spawned = AddObject(monData.m_shape, 0, newId,
			x + 0.5f, static_cast<float>(y), z + 0.5f);

		if (!spawned)
			return -1;

		spawned->m_UnitType = U7Object::UnitTypes::UNIT_TYPE_MONSTER;

		// Pull real stats from MONSTERS.DAT record when available (hp ~ strength, etc.)
		spawned->m_hp = monData.m_hitPoints;
		spawned->m_BaseMaxHP = monData.m_hitPoints > 0 ? static_cast<float>(monData.m_hitPoints) : spawned->m_hp;
		if (spawned->m_BaseMaxHP < 1.0f)
			spawned->m_BaseMaxHP = 1.0f;
		spawned->m_BaseAttack = static_cast<float>(monData.m_damage);
		spawned->m_BaseDefense = monData.m_armor; // natural armor from MONSTERS.DAT
		spawned->m_combat = monData.m_combat;
		// Original: a creature's Magic and Mana both start at its Intelligence.
		spawned->m_magic = static_cast<float>(monData.m_intelligence);
		spawned->m_mana = spawned->m_magic;

		spawned->m_currentActivity = 0; // Default to combat activity

		// Hostile (combat activity)
		spawned->m_Team = 1; // 0 = neutral/player, 1 = hostile

		// Add the newly spawned (hostile/combat) monster to the combat participant list.
		if (g_isCombatMode)
			EnsureCombatParticipant(static_cast<int>(newId));

		if (g_LuaDebug || g_showEggs)
		{
			DebugPrint("MonsterSpawnerEgg hatched @ (" + std::to_string(x) + "," + std::to_string(z) +
				") -> spawned shape " + std::to_string(monData.m_shape) + " id=" + std::to_string(newId));
		}

		spawned->MonsterInit();
		return static_cast<int>(newId);
}

void MainState::SpawnDebugDuelingField()
{
	constexpr int kFieldX = 967;
	constexpr int kFieldZ = 2032;
	constexpr int kPirateShape = 401; // TEXT.FLX / MONSTERS.DAT humanoid pirate
	constexpr int kPirateCount = 4;
	// Pirates sit 8–14 tiles south of the anchor. Step the party north of that
	// so the nearest foe is far enough for a ranged spell, still inside aggro.
	constexpr int kPartyStandoffTiles = 6;

	if (!g_Player)
	{
		AddConsoleString("Dueling field: no player.", RED);
		return;
	}

	int pirateType = -1;
	for (size_t i = 0; i < g_monsterData.size(); ++i)
	{
		if (g_monsterData[i].m_shape == kPirateShape)
		{
			pirateType = static_cast<int>(i);
			break;
		}
	}
	if (pirateType < 0)
	{
		AddConsoleString("Dueling field: pirate (shape 401) not found in MONSTERS.DAT.", RED);
		return;
	}

	// Clear previous debug spawns so re-pressing the hotkey resets the arena.
	// Corpses stay lootable in normal play; arena reset hard-despawns them.
	for (int id : m_debugDuelFieldObjectIds)
	{
		auto it = g_objectList.find(id);
		if (it == g_objectList.end() || !it->second)
			continue;
		U7Object* obj = it->second.get();
		if (!obj->GetIsDead() && !obj->IsDeathStatus())
			obj->ApplyDeath();
		UnassignObjectChunk(obj);
		obj->SetIsDead(true);
		obj->m_Visible = false;
		obj->m_ShouldDraw = false;
	}
	m_debugDuelFieldObjectIds.clear();

	auto groundY = [](int tileX, int tileZ) -> float {
		if (!g_pathfindingSystem)
			return 0.0f;
		auto heights = g_pathfindingSystem->GetWalkableSurfaceHeights(tileX, tileZ);
		return heights.empty() ? 0.0f : heights.front();
	};

	auto teleportUnit = [](U7Object* unit, const Vector3& pos) {
		if (!unit)
			return;
		unit->ClearPendingUsecode();
		unit->m_pathWaypoints.clear();
		unit->m_currentWaypointIndex = 0;
		unit->m_pathfindingPending = false;
		unit->m_isMoving = false;
		unit->m_isSchedulePath = false;
		unit->m_target = 0;
		unit->m_combatMoveOrder = false;
		unit->m_combatOrderMode = CombatOrderMode::Automatic;
		unit->SetPos(pos);
		unit->SetDest(pos);
	};

	const int partyZ = kFieldZ - kPartyStandoffTiles;
	const float fieldY = groundY(kFieldX, partyZ);
	const Vector3 avatarPos{ kFieldX + 0.5f, fieldY, partyZ + 0.5f };

	U7Object* avatar = g_Player->GetAvatarObject();
	teleportUnit(avatar, avatarPos);

	int offset = 1;
	for (int npcId : g_Player->GetPartyMemberIds())
	{
		if (npcId == 0)
			continue;
		auto nit = g_NPCData.find(npcId);
		if (nit == g_NPCData.end() || !nit->second)
			continue;
		U7Object* member = GetObjectFromID(nit->second->m_objectID);
		if (!member)
			continue;
		Vector3 memberPos = avatarPos;
		memberPos.x += (npcId % 2 == 0) ? float(offset) : float(-offset);
		// Behind the avatar, away from the pirates, so nobody spawns in the gap.
		memberPos.z -= 1.0f;
		memberPos.y = groundY((int)floorf(memberPos.x), (int)floorf(memberPos.z));
		teleportUnit(member, memberPos);
		++offset;
	}

	// Hostiles south of the party so the field is readable in the isometric view.
	static const int kOffsets[][2] = {
		{ 0, 8 },
		{ -4, 10 },
		{ 4, 10 },
		{ 0, 14 },
	};
	const int spawnCount = std::min(kPirateCount, (int)(sizeof(kOffsets) / sizeof(kOffsets[0])));
	for (int i = 0; i < spawnCount; ++i)
	{
		const int sx = kFieldX + kOffsets[i][0];
		const int sz = kFieldZ + kOffsets[i][1];
		const int sy = (int)groundY(sx, sz);
		const int id = SpawnMonster(pirateType, sx, sy, sz);
		if (id >= 0)
		{
			m_debugDuelFieldObjectIds.push_back(id);
		}
	}

	g_camera.target = avatarPos;
	g_CameraMoved = true;
	if (!IsCameraLockedToAvatar())
		LockCameraToAvatar();

	AddConsoleString(
		"Dueling field ready @ (" + std::to_string(kFieldX) + ", " + std::to_string(kFieldZ)
		+ ") - " + std::to_string((int)m_debugDuelFieldObjectIds.size())
		+ " pirates. Press C to fight.",
		YELLOW);
	AddConsoleString("Debug: Ctrl+Shift+D reloads the arena.", WHITE);
}

void MainState::ReturnToMainMenu()
{
	Log("MainState::ReturnToMainMenu - ending the game in progress");

	// Whatever is running ends first, while its objects still exist.
	if (g_releaseTourRunning)
		EndReleaseTour();
	m_deathSceneRunning = false;
	if (g_isCombatMode)
		LeaveCombatMode();
	if (g_gumpManager)
		g_gumpManager->CloseAllGumps();
	ClearBarks();
	SetFirstPersonMouseLook(false);
	g_firstPersonEnabled = false;
	StopCameraFlight();
	g_openBuildings.clear();
	g_allRoofsOpen = false;
	for (FireworkShell& shell : g_fireworkShells)
		shell = FireworkShell{};
	if (g_ScriptingSystem)
		g_ScriptingSystem->ClearAllCoroutines();
	ClearSeventhCirclePending();
	g_flyingProjectiles.clear();
	if (g_SoundSystem)
		g_SoundSystem->StopWorldSounds();

	// The world as a new game starts it: objects, NPCs, party, flags, time,
	// weather. Same path as loading a save.
	PresentBusyFrame("Returning to the main menu...");
	{
		SpellClockHold holdTimers;
		if (GameSerializer::RestoreNewGameSnapshot())
			RebuildWorldFromLoadedData();
		else
		{
			EndBusyFrame();
			Log("MainState::ReturnToMainMenu - could not restore the new game: " + GameSerializer::GetLastError());
		}
	}

	// This state's own record of the session, as at first entry.
	m_ranIntroScript = false;
	m_introScriptRunning = false;
	m_newGamePlasmaUntil = 0.0;
	m_awaitingInitialScheduleSettle = false;
	m_initialScheduleQuietFrames = 0;
	m_initialScheduleTimeout = 0.0f;
	m_showUIElements = true;
	m_hasShownWelcomeMessages = false;
	m_helpConsoleLineShown = false;
	m_npcSchedulesEnabled = false;
	m_npcPathfindingEnabled = false;
	m_loadOnEntry = false;
	m_paused = false;
	m_isPopupShowing = false;
	m_fadeState = FadeState::FADE_NONE;
	m_fadeHoldBlack = false;
	m_currentFadeAlpha = 255;
	m_allowMovingStaticObjects = false;
	m_selectedObject = 0;
	m_heightCutoff = 16.0f;
	m_statsPanelMode = StatsPanelMode::Stats;
	m_statsPanelPaperdollNpcId = -1;
	g_allowInput = true;
	g_cameraLockObjectId = -1;
	// The title screen's camera, as at start-up (Main.cpp).
	g_cameraDistance = 26.0f;
	g_cameraRotation = 0.0f;
	g_CameraMovementSpeed = Vector3{ 0.0f, 0.0f, 0.0f };
	g_camera.target = Vector3{ 1071.0f, 0.0f, 2209.0f };
	g_camera.position = Vector3Add(g_camera.target, Vector3{ g_cameraDistance, g_cameraDistance, g_cameraDistance });
	g_camera.fovy = g_cameraDistance;
	if (auto* loadSave = dynamic_cast<LoadSaveState*>(g_StateMachine->GetState(STATE_LOADSAVESTATE)))
		loadSave->SetAllowSaving(true);
	ClearConsole();

	g_StateMachine->MakeStateTransition(STATE_TITLESTATE);
}
