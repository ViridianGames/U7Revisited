#include "Geist/Globals.h"
#include "Geist/Engine.h"
#include "Geist/SoundSystem.h"
#include "raylib.h"
#include "OptionsState.h"
#include "U7Globals.h"
#include "CombatMode.h"
#include "MainState.h"
#include "rlgl.h"
#include <list>
#include <string>
#include <sstream>
#include <math.h>
#include <fstream>
#include <algorithm>

#include "StateMachine.h"

using namespace std;

namespace
{
	constexpr int kCameraSpeedStep = 5;   // percent, one notch of the camera sliders

	struct Resolution
	{
		int width;
		int height;
	};

	Resolution CurrentResolution()
	{
		return { int(g_Engine->m_EngineConfig.GetNumber("h_res")), int(g_Engine->m_EngineConfig.GetNumber("v_res")) };
	}

	bool SameShape(const Resolution& a, const Resolution& b)
	{
		const float shapeA = float(a.width) / float(a.height);
		const float shapeB = float(b.width) / float(b.height);
		return std::fabs(shapeA / shapeB - 1.0f) < 0.02f;
	}

	// The sizes to offer on this monitor, smallest first: the usual ones that fit and
	// have the monitor's shape, and the monitor's own size. In a window the usual 16:9
	// sizes are offered as well.
	std::vector<Resolution> OfferedResolutions(const Resolution& monitor, bool fullScreen)
	{
		static const Resolution kUsual[] = {
			{ 640, 360 }, { 1280, 720 }, { 1600, 900 }, { 1920, 1080 }, { 2560, 1440 }, { 3200, 1800 }, { 3840, 2160 },
			{ 1280, 800 }, { 1440, 900 }, { 1680, 1050 }, { 1920, 1200 }, { 2560, 1600 },   // 16:10
			{ 2560, 1080 }, { 3440, 1440 }, { 3840, 1600 },                                 // ultrawide
			{ 2560, 720 }, { 3840, 1080 }, { 5120, 1440 },                                  // 32:9
			{ 1024, 768 }, { 1280, 960 }, { 1400, 1050 }, { 1600, 1200 }, { 1280, 1024 }    // older monitors
		};
		std::vector<Resolution> sizes;
		if (monitor.width <= 0 || monitor.height <= 0)
			return { std::begin(kUsual), std::begin(kUsual) + 7 };
		for (const Resolution& size : kUsual)
		{
			if (size.width > monitor.width || size.height > monitor.height)
				continue;
			if (SameShape(size, monitor) || (!fullScreen && SameShape(size, { 16, 9 })))
				sizes.push_back(size);
		}
		sizes.push_back(monitor);
		// An unusual shape has no usual sizes: offer parts of the monitor's own.
		if (std::count_if(sizes.begin(), sizes.end(), [&](const Resolution& size) { return SameShape(size, monitor); }) == 1)
		{
			sizes.push_back({ monitor.width / 2, monitor.height / 2 });
			sizes.push_back({ monitor.width * 3 / 4, monitor.height * 3 / 4 });
		}
		std::sort(sizes.begin(), sizes.end(), [](const Resolution& a, const Resolution& b)
		{
			return a.height != b.height ? a.height < b.height : a.width < b.width;
		});
		sizes.erase(std::unique(sizes.begin(), sizes.end(), [](const Resolution& a, const Resolution& b)
		{
			return a.width == b.width && a.height == b.height;
		}), sizes.end());
		return sizes;
	}
}

////////////////////////////////////////////////////////////////////////////////
//  OptionsState
////////////////////////////////////////////////////////////////////////////////

OptionsState::~OptionsState()
{
	Shutdown();
}

void OptionsState::Init(const string& configfile)
{
	CreateOptionsGUI();
}

void OptionsState::OnEnter()
{
	SetFirstPersonMouseLook(false);

	m_openedFromTitle = (g_StateMachine && g_StateMachine->GetPreviousState() == STATE_TITLESTATE);
	m_hideSaveLoad = m_openedFromTitle || (g_mainState && !g_mainState->IsSaveLoadAllowed());

	// From the title screen there is no game to go back to or leave.
	if (auto* back = m_Gui->GetElement(GUI_OPTIONS_BACK_TO_GAME_BUTTON).get())
		back->m_String = m_openedFromTitle ? "Back" : "Back to Game";

	SyncCombatStyleRadios();
	// F9 can flip the keyhole while playing; show its current state.
	if (auto* keyhole = m_Gui->GetElement(GUI_OPTIONS_KEYHOLE_CHECKBOX).get())
		keyhole->m_Selected = g_cutawayEnabled;
	SetActiveTab(OptionsTab::System);
}

void OptionsState::OnExit()
{
}

void OptionsState::Shutdown()
{
}

void OptionsState::SetActiveTab(OptionsTab tab)
{
	m_activeTab = tab;
	const bool showSystem = (tab == OptionsTab::System);
	const bool showGameplay = (tab == OptionsTab::Gameplay);

	for (int id : m_systemElementIds)
	{
		auto el = m_Gui->GetElement(id);
		if (!el)
			continue;
		el->m_Visible = showSystem;
		// Keep inactive notification inactive unless it has text.
		if (id == GUI_OPTIONS_CHANGE_RESOLUTION_NOTIFICATION_TEXT_AREA)
			continue;
		el->m_Active = showSystem;
	}

	for (int id : m_gameplayElementIds)
	{
		auto el = m_Gui->GetElement(id);
		if (!el)
			continue;
		el->m_Visible = showGameplay;
		el->m_Active = showGameplay;
	}

	// Tab buttons stay visible/active always.
	if (auto* sys = m_Gui->GetElement(GUI_OPTIONS_TAB_SYSTEM).get())
	{
		sys->m_Visible = true;
		sys->m_Active = true;
	}
	if (auto* gp = m_Gui->GetElement(GUI_OPTIONS_TAB_GAMEPLAY).get())
	{
		gp->m_Visible = true;
		gp->m_Active = true;
	}

	LayoutMenuButtons();
}

void OptionsState::LayoutMenuButtons()
{
	constexpr float kPanelCentreX = 320.0f;   // the panel runs 190-450
	constexpr float kTop = 212.0f;            // under the System rows
	constexpr float kStep = 16.0f;            // buttons are 12 high
	std::vector<GuiElement*> shown;
	for (int id : { GUI_OPTIONS_BACK_TO_GAME_BUTTON, GUI_OPTIONS_SAVE_GAME_BUTTON,
	                GUI_OPTIONS_MAIN_MENU_BUTTON, GUI_OPTIONS_QUIT_GAME_BUTTON })
	{
		GuiElement* el = m_Gui->GetElement(id).get();
		if (!el)
			continue;
		bool show = (m_activeTab == OptionsTab::System);
		if (id == GUI_OPTIONS_SAVE_GAME_BUTTON && m_hideSaveLoad)
			show = false;
		if (id == GUI_OPTIONS_MAIN_MENU_BUTTON && m_openedFromTitle)
			show = false;
		el->m_Visible = show;
		el->m_Active = show;
		if (show)
			shown.push_back(el);
	}
	// One width for all, the widest label's (as GuiStretchButton draws it:
	// 0.85 of the measured width), plus the caps and a margin.
	int width = 0;
	for (GuiElement* el : shown)
	{
		const Vector2 text = MeasureTextEx(*g_guiFont, el->m_String.c_str(), float(g_guiFont->baseSize), 1);
		width = std::max(width, int(text.x * 0.85f)
			+ int(g_ActiveButtonL->m_sourceRect.width + g_ActiveButtonR->m_sourceRect.width) + 14);
	}
	float y = kTop;
	for (GuiElement* el : shown)
	{
		el->m_Width = width;
		el->m_Pos.x = std::floor(kPanelCentreX - width * 0.5f);
		el->m_Pos.y = y;
		y += kStep;
	}
}


void OptionsState::SyncCombatStyleRadios()
{
	const CombatStyle style = GetCombatStylePreference();
	auto setSelected = [&](int id, bool selected) {
		auto el = m_Gui->GetElement(id);
		if (el)
			el->m_Selected = selected;
	};
	setSelected(GUI_OPTIONS_COMBAT_STYLE_ORIGINAL, style == CombatStyle::Original);
	setSelected(GUI_OPTIONS_COMBAT_STYLE_RTWP, style == CombatStyle::RealTimePause);
	setSelected(GUI_OPTIONS_COMBAT_STYLE_TURN, style == CombatStyle::TurnBased);
}

void OptionsState::ApplyCombatStyleFromRadios()
{
	auto isSelected = [&](int id) {
		auto el = m_Gui->GetElement(id);
		return el && el->m_Selected;
	};

	CombatStyle style = CombatStyle::RealTimePause;
	if (isSelected(GUI_OPTIONS_COMBAT_STYLE_ORIGINAL))
		style = CombatStyle::Original;
	else if (isSelected(GUI_OPTIONS_COMBAT_STYLE_TURN))
		style = CombatStyle::TurnBased;
	else
		style = CombatStyle::RealTimePause;

	SetCombatStylePreference(style);
}

static void SaveResolution(const Resolution& size)
{
	g_Engine->m_EngineConfig.SetNumber("h_res", size.width);
	g_Engine->m_EngineConfig.SetNumber("v_res", size.height);
	g_Engine->m_EngineConfig.Save();
}

void OptionsState::StepResolution(int direction)
{
	const int monitor = GetCurrentMonitor();
	const bool fullScreen = g_Engine->m_EngineConfig.GetNumber("full_screen") == 1;
	const std::vector<Resolution> sizes = OfferedResolutions({ GetMonitorWidth(monitor), GetMonitorHeight(monitor) }, fullScreen);

	// The next size up or down from the present one, which may not be in the list
	// itself (set by hand, or on another monitor).
	const Resolution now = CurrentResolution();
	auto order = [](const Resolution& size) { return size.height * 100000LL + size.width; };
	const Resolution* next = nullptr;
	for (const Resolution& size : sizes)
	{
		if (direction > 0 && order(size) > order(now))
		{
			next = &size;
			break;
		}
		if (direction < 0 && order(size) < order(now))
			next = &size;
	}
	if (!next)
		return;
	SaveResolution(*next);
	ShowRestartNotice();
}

void OptionsState::ShowRestartNotice()
{
	m_Gui->GetElement(GUI_OPTIONS_CHANGE_RESOLUTION_NOTIFICATION_TEXT_AREA)->m_String =
		"Please restart to change resolution.";
}

void OptionsState::ApplyCameraSlider(int sliderId, int valueId, const char* setting)
{
	const int percent = kCameraSpeedMin + m_Gui->GetElement(sliderId)->GetValue() * kCameraSpeedStep;
	m_Gui->GetElement(valueId)->m_String = to_string(percent) + "%";
	// Written to disk with the other settings, on leaving this screen.
	if (setting)
		g_Engine->m_EngineConfig.SetNumber(setting, float(percent));
}

void OptionsState::Update()
{
	if (IsKeyPressed(KEY_ESCAPE))
	{
		g_Engine->m_EngineConfig.SetNumber("music_volume", g_SoundSystem->GetGlobalMusicVolume());
		g_Engine->m_EngineConfig.SetNumber("sound_volume", g_SoundSystem->GetGlobalSoundVolume());
		g_Engine->m_EngineConfig.Save();
		g_StateMachine->PopState();
		return;
	}

	m_Gui->Update();

	const int activeId = m_Gui->GetActiveElementID();

	if (activeId == GUI_OPTIONS_TAB_SYSTEM)
	{
		SetActiveTab(OptionsTab::System);
		return;
	}
	if (activeId == GUI_OPTIONS_TAB_GAMEPLAY)
	{
		SetActiveTab(OptionsTab::Gameplay);
		return;
	}

	if (activeId == GUI_OPTIONS_COMBAT_STYLE_ORIGINAL ||
	    activeId == GUI_OPTIONS_COMBAT_STYLE_RTWP ||
	    activeId == GUI_OPTIONS_COMBAT_STYLE_TURN)
	{
		ApplyCombatStyleFromRadios();
		return;
	}

	if (activeId == GUI_OPTIONS_COMBAT_AUTO_START_CHECKBOX)
	{
		GuiCheckBox* checkbox = static_cast<GuiCheckBox*>(
			m_Gui->GetElement(GUI_OPTIONS_COMBAT_AUTO_START_CHECKBOX).get());
		if (checkbox)
			SetCombatAutoStartOnAggro(checkbox->m_Selected);
		return;
	}

	if (activeId == GUI_OPTIONS_KEYHOLE_CHECKBOX)
	{
		GuiCheckBox* checkbox = static_cast<GuiCheckBox*>(
			m_Gui->GetElement(GUI_OPTIONS_KEYHOLE_CHECKBOX).get());
		if (checkbox)
		{
			g_cutawayEnabled = checkbox->m_Selected;
			g_Engine->m_EngineConfig.SetNumber("keyhole_transparency", g_cutawayEnabled ? 1.0f : 0.0f);
			g_Engine->m_EngineConfig.Save();
		}
		return;
	}

	if (activeId == GUI_OPTIONS_AUTO_EAT_CHECKBOX)
	{
		if (auto* checkbox = m_Gui->GetElement(GUI_OPTIONS_AUTO_EAT_CHECKBOX).get())
			SetAutoEatOnRest(checkbox->m_Selected);
		return;
	}

	if (activeId == GUI_OPTIONS_CAMERA_TURN_SLIDER)
	{
		ApplyCameraSlider(GUI_OPTIONS_CAMERA_TURN_SLIDER, GUI_OPTIONS_CAMERA_TURN_VALUE, "camera_turn_percent");
		return;
	}
	if (activeId == GUI_OPTIONS_CAMERA_MOVE_SLIDER)
	{
		ApplyCameraSlider(GUI_OPTIONS_CAMERA_MOVE_SLIDER, GUI_OPTIONS_CAMERA_MOVE_VALUE, "camera_move_percent");
		return;
	}

	if (activeId == GUI_OPTIONS_BACK_TO_GAME_BUTTON)
	{
		g_Engine->m_EngineConfig.SetNumber("music_volume", g_SoundSystem->GetGlobalMusicVolume());
		g_Engine->m_EngineConfig.SetNumber("sound_volume", g_SoundSystem->GetGlobalSoundVolume());
		g_Engine->m_EngineConfig.Save();
		g_StateMachine->PopState();
		return;
	}

	if (activeId == GUI_OPTIONS_MAIN_MENU_BUTTON && !m_openedFromTitle && g_mainState)
	{
		g_Engine->m_EngineConfig.SetNumber("music_volume", g_SoundSystem->GetGlobalMusicVolume());
		g_Engine->m_EngineConfig.SetNumber("sound_volume", g_SoundSystem->GetGlobalSoundVolume());
		g_Engine->m_EngineConfig.Save();
		g_StateMachine->PopState();
		g_mainState->ReturnToMainMenu();   // ends with the move to the title screen
		return;
	}

	if (activeId == GUI_OPTIONS_QUIT_GAME_BUTTON)
	{
		g_Engine->m_EngineConfig.SetNumber("music_volume", g_SoundSystem->GetGlobalMusicVolume());
		g_Engine->m_EngineConfig.SetNumber("sound_volume", g_SoundSystem->GetGlobalSoundVolume());
		g_Engine->m_EngineConfig.Save();
		// Ask first, as the other quit paths do; "No" comes back here.
		g_StateMachine->PushState(STATE_ASKEXITSTATE);
		return;
	}

	if (m_activeTab == OptionsTab::System)
	{
		m_Gui->GetElement(GUI_OPTIONS_MUSIC_CURRENT_MUSIC_VOLUME_TEXTAREA)->m_String =
			to_string(int(g_SoundSystem->GetGlobalMusicVolume()));
		m_Gui->GetElement(GUI_OPTIONS_SOUND_CURRENT_SOUND_VOLUME_TEXTAREA)->m_String =
			to_string(int(g_SoundSystem->GetGlobalSoundVolume()));
		m_Gui->GetElement(GUI_OPTIONS_CURRENT_RESOLUTION_TEXT_AREA)->m_String =
			to_string(int(g_Engine->m_EngineConfig.GetNumber("h_res"))) + " x " +
			to_string(int(g_Engine->m_EngineConfig.GetNumber("v_res")));

		if (activeId == GUI_OPTIONS_FULLSCREEN_CHECKBOX)
		{
			GuiCheckBox* checkbox = static_cast<GuiCheckBox*>(m_Gui->GetElement(GUI_OPTIONS_FULLSCREEN_CHECKBOX).get());
			const bool fullScreen = checkbox->GetValue() != 0;
			g_Engine->m_EngineConfig.SetNumber("full_screen", fullScreen ? 1 : 0);
			// Start from the sharpest picture in full screen, and in a window from one
			// that leaves room for the title bar.
			const int monitor = GetCurrentMonitor();
			const Resolution whole = { GetMonitorWidth(monitor), GetMonitorHeight(monitor) };
			if (fullScreen && whole.width > 0)
				SaveResolution(whole);
			else if (!fullScreen && CurrentResolution().height >= whole.height)
				StepResolution(-1);
			g_Engine->m_EngineConfig.Save();
			ShowRestartNotice();
		}

		if (activeId == GUI_OPTIONS_MUSIC_VOLUME_DOWN_BUTTON)
			g_SoundSystem->SetGlobalMusicVolume(g_SoundSystem->GetGlobalMusicVolume() - 1.0f);
		if (activeId == GUI_OPTIONS_MUSIC_VOLUME_UP_BUTTON)
			g_SoundSystem->SetGlobalMusicVolume(g_SoundSystem->GetGlobalMusicVolume() + 1.0f);
		if (activeId == GUI_OPTIONS_SOUND_VOLUME_DOWN_BUTTON)
			g_SoundSystem->SetGlobalSoundVolume(g_SoundSystem->GetGlobalSoundVolume() - 1.0f);
		if (activeId == GUI_OPTIONS_SOUND_VOLUME_UP_BUTTON)
			g_SoundSystem->SetGlobalSoundVolume(g_SoundSystem->GetGlobalSoundVolume() + 1.0f);

		if (activeId == GUI_OPTIONS_PREV_RESOLUTION_BUTTON)
			StepResolution(-1);
		if (activeId == GUI_OPTIONS_NEXT_RESOLUTION_BUTTON)
			StepResolution(1);

		if (activeId == GUI_OPTIONS_SAVE_GAME_BUTTON && !m_hideSaveLoad)
		{
			g_StateMachine->PopState();
			g_StateMachine->PushState(STATE_LOADSAVESTATE);
		}
	}
}

void OptionsState::Draw()
{
	rlSetBlendMode(BLEND_ALPHA);

	// Overlay only — Title or MainState draws underneath via m_RenderStack.
	BeginTextureMode(g_guiRenderTarget);
	ClearBackground({ 0, 0, 0, 0 });

	// Dim the screen behind the panel.
	DrawRectangle(0, 0, g_Engine->m_RenderWidth, g_Engine->m_RenderHeight, Color{ 0, 0, 0, 120 });

	m_Gui->Draw();

	EndTextureMode();
	DrawTexturePro(g_guiRenderTarget.texture,
	               { 0, 0, float(g_guiRenderTarget.texture.width), float(g_guiRenderTarget.texture.height) },
	               {
		               0, float(g_Engine->m_ScreenHeight), float(g_Engine->m_ScreenWidth),
		               -float(g_Engine->m_ScreenHeight)
	               },
	               { 0, 0 }, 0, WHITE);

	DrawTextureEx(*g_Cursor, { float(GetMouseX()), float(GetMouseY()) }, 0, g_DrawScale, WHITE);
}

void OptionsState::CreateOptionsGUI()
{
	m_Gui = make_shared<Gui>();
	m_Gui->m_Font = g_guiFont;

	m_Gui->SetLayout(g_Engine->LayoutX(), g_Engine->LayoutY(), g_Engine->m_LayoutWidth, g_Engine->m_LayoutHeight, g_DrawScale, Gui::GUIP_USE_XY);
	m_Gui->AddOctagonBox(GUI_OPTIONS_PANEL, 190, 60, 260, 240, g_Borders);

	int x = 210;
	int y = 70;

	m_Gui->AddTextArea(GUI_OPTIONS_TITLE, g_guiFont.get(), "Options", 320, y, 0, 0,
	                   Color{ 255, 255, 255, 255 }, GuiTextArea::CENTERED, 0, 1, true);

	y += 18;

	m_Gui->AddStretchButton(GUI_OPTIONS_TAB_SYSTEM, 210, y, 70, "System",
	                        g_ActiveButtonL, g_ActiveButtonR, g_ActiveButtonM,
	                        g_ActiveButtonL, g_ActiveButtonR, g_ActiveButtonM, 0);
	m_Gui->AddStretchButton(GUI_OPTIONS_TAB_GAMEPLAY, 290, y, 80, "Gameplay",
	                        g_ActiveButtonL, g_ActiveButtonR, g_ActiveButtonM,
	                        g_ActiveButtonL, g_ActiveButtonR, g_ActiveButtonM, 0);

	y += 28;
	const int contentTop = y;

	// ---- System tab content ----
	m_systemElementIds.clear();

	m_Gui->AddTextArea(GUI_OPTIONS_MUSIC_LABEL, g_guiFont.get(), "Music Volume:", x, y, 0, 0,
	                   Color{ 255, 255, 255, 255 }, GuiTextArea::LEFT, 0, 1, true);
	m_systemElementIds.push_back(GUI_OPTIONS_MUSIC_LABEL);
	GuiIconButton* downButton = m_Gui->AddIconButton(GUI_OPTIONS_MUSIC_VOLUME_DOWN_BUTTON, 300, y, g_LeftArrow);
	downButton->m_CanBeHeld = true;
	m_systemElementIds.push_back(GUI_OPTIONS_MUSIC_VOLUME_DOWN_BUTTON);
	GuiIconButton* upButton = m_Gui->AddIconButton(GUI_OPTIONS_MUSIC_VOLUME_UP_BUTTON, 340, y, g_RightArrow);
	upButton->m_CanBeHeld = true;
	m_systemElementIds.push_back(GUI_OPTIONS_MUSIC_VOLUME_UP_BUTTON);
	m_Gui->AddTextArea(GUI_OPTIONS_MUSIC_CURRENT_MUSIC_VOLUME_TEXTAREA, g_guiFont.get(), "0", 320, y, 0, 0);
	m_systemElementIds.push_back(GUI_OPTIONS_MUSIC_CURRENT_MUSIC_VOLUME_TEXTAREA);

	y += 20;

	m_Gui->AddTextArea(GUI_OPTIONS_SOUND_LABEL, g_guiFont.get(), "Sound Volume:", x, y, 0, 0,
	                   Color{ 255, 255, 255, 255 }, GuiTextArea::LEFT, 0, 1, true);
	m_systemElementIds.push_back(GUI_OPTIONS_SOUND_LABEL);
	GuiIconButton* downSButton = m_Gui->AddIconButton(GUI_OPTIONS_SOUND_VOLUME_DOWN_BUTTON, 300, y, g_LeftArrow);
	downSButton->m_CanBeHeld = true;
	m_systemElementIds.push_back(GUI_OPTIONS_SOUND_VOLUME_DOWN_BUTTON);
	GuiIconButton* upSButton = m_Gui->AddIconButton(GUI_OPTIONS_SOUND_VOLUME_UP_BUTTON, 340, y, g_RightArrow);
	upSButton->m_CanBeHeld = true;
	m_systemElementIds.push_back(GUI_OPTIONS_SOUND_VOLUME_UP_BUTTON);
	m_Gui->AddTextArea(GUI_OPTIONS_SOUND_CURRENT_SOUND_VOLUME_TEXTAREA, g_guiFont.get(), "0", 320, y, 0, 0);
	m_systemElementIds.push_back(GUI_OPTIONS_SOUND_CURRENT_SOUND_VOLUME_TEXTAREA);

	y += 20;

	m_Gui->AddTextArea(GUI_OPTIONS_RESOLUTION_LABEL, g_guiFont.get(), "Resolution:", x, y, 0, 0,
	                   Color{ 255, 255, 255, 255 }, GuiTextArea::LEFT, 0, 1, true);
	m_systemElementIds.push_back(GUI_OPTIONS_RESOLUTION_LABEL);
	m_Gui->AddIconButton(GUI_OPTIONS_PREV_RESOLUTION_BUTTON, 300, y, g_LeftArrow);
	m_systemElementIds.push_back(GUI_OPTIONS_PREV_RESOLUTION_BUTTON);
	m_Gui->AddIconButton(GUI_OPTIONS_NEXT_RESOLUTION_BUTTON, 400, y, g_RightArrow);
	m_systemElementIds.push_back(GUI_OPTIONS_NEXT_RESOLUTION_BUTTON);
	m_Gui->AddTextArea(GUI_OPTIONS_CURRENT_RESOLUTION_TEXT_AREA, g_guiFont.get(), "0", 320, y, 0, 0);
	m_systemElementIds.push_back(GUI_OPTIONS_CURRENT_RESOLUTION_TEXT_AREA);

	y += 20;

	m_Gui->AddTextArea(GUI_OPTIONS_FULLSCREEN_LABEL, g_guiFont.get(), "Fullscreen:", x, y, 0, 0,
	                   Color{ 255, 255, 255, 255 }, GuiTextArea::LEFT, 0, 1, true);
	m_systemElementIds.push_back(GUI_OPTIONS_FULLSCREEN_LABEL);
	GuiCheckBox* fullscreenCheckBox = m_Gui->AddCheckBox(GUI_OPTIONS_FULLSCREEN_CHECKBOX, 320, y, 10, 10, 1, 1, GRAY, 0, true);
	fullscreenCheckBox->m_Selected = g_Engine->m_EngineConfig.GetNumber("full_screen") == 1;
	m_systemElementIds.push_back(GUI_OPTIONS_FULLSCREEN_CHECKBOX);

	y += 20;
	GuiTextArea* reso = m_Gui->AddTextArea(GUI_OPTIONS_CHANGE_RESOLUTION_NOTIFICATION_TEXT_AREA, g_guiFont.get(), "", x, y, 0, 0);
	reso->m_Active = false;
	m_systemElementIds.push_back(GUI_OPTIONS_CHANGE_RESOLUTION_NOTIFICATION_TEXT_AREA);

	// Save/Load is placed with the other menu buttons (LayoutMenuButtons).
	m_Gui->AddStretchButton(GUI_OPTIONS_SAVE_GAME_BUTTON, 224, y, 70, "Save/Load",
	                        g_ActiveButtonL, g_ActiveButtonR, g_ActiveButtonM,
	                        g_ActiveButtonL, g_ActiveButtonR, g_ActiveButtonM, 0);

	// ---- Gameplay tab content (same contentTop) ----
	m_gameplayElementIds.clear();
	y = contentTop;

	m_Gui->AddTextArea(GUI_OPTIONS_COMBAT_STYLE_LABEL, g_guiFont.get(), "Combat Style:", x, y, 0, 0,
	                   Color{ 255, 255, 255, 255 }, GuiTextArea::LEFT, 0, 1, true);
	m_gameplayElementIds.push_back(GUI_OPTIONS_COMBAT_STYLE_LABEL);

	y += 22;
	constexpr int kCombatRadioGroup = 42;

	m_Gui->AddRadioButton(GUI_OPTIONS_COMBAT_STYLE_ORIGINAL, x, y, 10, 10, 1, 1, WHITE, kCombatRadioGroup, true);
	m_gameplayElementIds.push_back(GUI_OPTIONS_COMBAT_STYLE_ORIGINAL);
	m_Gui->AddTextArea(GUI_OPTIONS_COMBAT_STYLE_ORIGINAL_LABEL, g_guiFont.get(), "Original", x + 16, y - 1, 0, 0,
	                   Color{ 255, 255, 255, 255 }, GuiTextArea::LEFT, 0, 1, true);
	m_gameplayElementIds.push_back(GUI_OPTIONS_COMBAT_STYLE_ORIGINAL_LABEL);

	y += 18;
	m_Gui->AddRadioButton(GUI_OPTIONS_COMBAT_STYLE_RTWP, x, y, 10, 10, 1, 1, WHITE, kCombatRadioGroup, true);
	m_gameplayElementIds.push_back(GUI_OPTIONS_COMBAT_STYLE_RTWP);
	m_Gui->AddTextArea(GUI_OPTIONS_COMBAT_STYLE_RTWP_LABEL, g_guiFont.get(), "Real-Time-Pause", x + 16, y - 1, 0, 0,
	                   Color{ 255, 255, 255, 255 }, GuiTextArea::LEFT, 0, 1, true);
	m_gameplayElementIds.push_back(GUI_OPTIONS_COMBAT_STYLE_RTWP_LABEL);

	y += 18;
	m_Gui->AddRadioButton(GUI_OPTIONS_COMBAT_STYLE_TURN, x, y, 10, 10, 1, 1, WHITE, kCombatRadioGroup, true);
	m_gameplayElementIds.push_back(GUI_OPTIONS_COMBAT_STYLE_TURN);
	m_Gui->AddTextArea(GUI_OPTIONS_COMBAT_STYLE_TURN_LABEL, g_guiFont.get(), "Turn-Based", x + 16, y - 1, 0, 0,
	                   Color{ 255, 255, 255, 255 }, GuiTextArea::LEFT, 0, 1, true);
	m_gameplayElementIds.push_back(GUI_OPTIONS_COMBAT_STYLE_TURN_LABEL);

	y += 28;
	m_Gui->AddTextArea(GUI_OPTIONS_COMBAT_AUTO_START_LABEL, g_guiFont.get(),
	                   "Auto-start combat on aggro", x + 16, y - 1, 0, 0,
	                   Color{ 255, 255, 255, 255 }, GuiTextArea::LEFT, 0, 1, true);
	m_gameplayElementIds.push_back(GUI_OPTIONS_COMBAT_AUTO_START_LABEL);
	GuiCheckBox* autoStartBox = m_Gui->AddCheckBox(
		GUI_OPTIONS_COMBAT_AUTO_START_CHECKBOX, x, y, 10, 10, 1, 1, GRAY, 0, true);
	autoStartBox->m_Selected = GetCombatAutoStartOnAggro();
	m_gameplayElementIds.push_back(GUI_OPTIONS_COMBAT_AUTO_START_CHECKBOX);

	y += 18;
	m_Gui->AddTextArea(GUI_OPTIONS_KEYHOLE_LABEL, g_guiFont.get(),
	                   "Use Keyhole Transparency", x + 16, y - 1, 0, 0,
	                   Color{ 255, 255, 255, 255 }, GuiTextArea::LEFT, 0, 1, true);
	m_gameplayElementIds.push_back(GUI_OPTIONS_KEYHOLE_LABEL);
	GuiCheckBox* keyholeBox = m_Gui->AddCheckBox(
		GUI_OPTIONS_KEYHOLE_CHECKBOX, x, y, 10, 10, 1, 1, GRAY, 0, true);
	keyholeBox->m_Selected = g_cutawayEnabled;
	m_gameplayElementIds.push_back(GUI_OPTIONS_KEYHOLE_CHECKBOX);

	y += 18;
	m_Gui->AddTextArea(GUI_OPTIONS_AUTO_EAT_LABEL, g_guiFont.get(),
	                   "Auto-eat on rest", x + 16, y - 1, 0, 0,
	                   Color{ 255, 255, 255, 255 }, GuiTextArea::LEFT, 0, 1, true);
	m_gameplayElementIds.push_back(GUI_OPTIONS_AUTO_EAT_LABEL);
	GuiCheckBox* autoEatBox = m_Gui->AddCheckBox(
		GUI_OPTIONS_AUTO_EAT_CHECKBOX, x, y, 10, 10, 1, 1, GRAY, 0, true);
	autoEatBox->m_Selected = GetAutoEatOnRest();
	m_gameplayElementIds.push_back(GUI_OPTIONS_AUTO_EAT_CHECKBOX);

	auto addCameraSlider = [&](int labelId, int sliderId, int valueId, const char* label, float percent)
	{
		m_Gui->AddTextArea(labelId, g_guiFont.get(), label, x, y - 1, 0, 0,
		                   Color{ 255, 255, 255, 255 }, GuiTextArea::LEFT, 0, 1, true);
		GuiScrollBar* slider = m_Gui->AddScrollBar(sliderId, (kCameraSpeedMax - kCameraSpeedMin) / kCameraSpeedStep,
		                                           300, y, 100, 9, false, WHITE, Color{ 60, 30, 5, 255 }, 0, true);
		slider->m_Value = int(std::lround((percent - kCameraSpeedMin) / kCameraSpeedStep));
		m_Gui->AddTextArea(valueId, g_guiFont.get(), "", 406, y - 1, 0, 0);
		m_gameplayElementIds.insert(m_gameplayElementIds.end(), { labelId, sliderId, valueId });
	};
	y += 22;
	addCameraSlider(GUI_OPTIONS_CAMERA_TURN_LABEL, GUI_OPTIONS_CAMERA_TURN_SLIDER, GUI_OPTIONS_CAMERA_TURN_VALUE,
	                "Camera turning:", GetCameraTurnPercent());
	y += 16;
	addCameraSlider(GUI_OPTIONS_CAMERA_MOVE_LABEL, GUI_OPTIONS_CAMERA_MOVE_SLIDER, GUI_OPTIONS_CAMERA_MOVE_VALUE,
	                "Camera moving:", GetCameraMovePercent());
	ApplyCameraSlider(GUI_OPTIONS_CAMERA_TURN_SLIDER, GUI_OPTIONS_CAMERA_TURN_VALUE, nullptr);
	ApplyCameraSlider(GUI_OPTIONS_CAMERA_MOVE_SLIDER, GUI_OPTIONS_CAMERA_MOVE_VALUE, nullptr);

	// Menu buttons (System tab; LayoutMenuButtons places them)
	y = 240;
	m_Gui->AddStretchButton(GUI_OPTIONS_BACK_TO_GAME_BUTTON, 260, y, 50, "Back to Game",
	                        g_ActiveButtonL, g_ActiveButtonR, g_ActiveButtonM,
	                        g_ActiveButtonL, g_ActiveButtonR, g_ActiveButtonM, 0);
	m_Gui->AddStretchButton(GUI_OPTIONS_MAIN_MENU_BUTTON, 300, y, 50, "Back to Main Menu",
	                        g_ActiveButtonL, g_ActiveButtonR, g_ActiveButtonM,
	                        g_ActiveButtonL, g_ActiveButtonR, g_ActiveButtonM, 0);
	m_Gui->AddStretchButton(GUI_OPTIONS_QUIT_GAME_BUTTON, 320, y, 50, "Quit",
	                        g_ActiveButtonL, g_ActiveButtonR, g_ActiveButtonM,
	                        g_ActiveButtonL, g_ActiveButtonR, g_ActiveButtonM, 0);

	m_Gui->m_Active = true;
	m_Gui->m_Draggable = false;

	SyncCombatStyleRadios();
	SetActiveTab(OptionsTab::System);
}
