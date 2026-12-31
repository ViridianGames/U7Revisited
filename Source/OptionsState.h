#ifndef _OptionsState_H_
#define _OptionsState_H_

#include "Geist/State.h"
#include <list>
#include <deque>
#include <math.h>
#include <vector>

#include "Gui.h"

enum OptionGuiElements
{
	GUI_OPTIONS_PANEL,
	GUI_OPTIONS_TITLE,

	GUI_OPTIONS_TAB_SYSTEM,
	GUI_OPTIONS_TAB_GAMEPLAY,

	GUI_OPTIONS_MUSIC_LABEL,
	GUI_OPTIONS_MUSIC_VOLUME_UP_BUTTON,
	GUI_OPTIONS_MUSIC_CURRENT_MUSIC_VOLUME_TEXTAREA,
	GUI_OPTIONS_MUSIC_VOLUME_DOWN_BUTTON,

	GUI_OPTIONS_SOUND_LABEL,
	GUI_OPTIONS_SOUND_VOLUME_UP_BUTTON,
	GUI_OPTIONS_SOUND_CURRENT_SOUND_VOLUME_TEXTAREA,
	GUI_OPTIONS_SOUND_VOLUME_DOWN_BUTTON,

	GUI_OPTIONS_RESOLUTION_LABEL,
	GUI_OPTIONS_PREV_RESOLUTION_BUTTON,
	GUI_OPTIONS_CURRENT_RESOLUTION_TEXT_AREA,
	GUI_OPTIONS_CHANGE_RESOLUTION_NOTIFICATION_TEXT_AREA,
	GUI_OPTIONS_NEXT_RESOLUTION_BUTTON,

	GUI_OPTIONS_FULLSCREEN_LABEL,
	GUI_OPTIONS_FULLSCREEN_CHECKBOX,
	GUI_OPTIONS_SAVE_GAME_BUTTON,
	GUI_OPTIONS_LOAD_GAME_BUTTON,
	GUI_OPTIONS_BACK_TO_GAME_BUTTON,
	GUI_OPTIONS_QUIT_GAME_BUTTON,

	GUI_OPTIONS_COMBAT_STYLE_LABEL,
	GUI_OPTIONS_COMBAT_STYLE_ORIGINAL,
	GUI_OPTIONS_COMBAT_STYLE_ORIGINAL_LABEL,
	GUI_OPTIONS_COMBAT_STYLE_RTWP,
	GUI_OPTIONS_COMBAT_STYLE_RTWP_LABEL,
	GUI_OPTIONS_COMBAT_STYLE_TURN,
	GUI_OPTIONS_COMBAT_STYLE_TURN_LABEL,

	GUI_OPTIONS_COMBAT_AUTO_START_LABEL,
	GUI_OPTIONS_COMBAT_AUTO_START_CHECKBOX,

	GUI_OPTIONS_KEYHOLE_LABEL,
	GUI_OPTIONS_KEYHOLE_CHECKBOX,

	GUI_OPTIONS_AUTO_EAT_LABEL,
	GUI_OPTIONS_AUTO_EAT_CHECKBOX,

	GUI_OPTIONS_CAMERA_TURN_LABEL,
	GUI_OPTIONS_CAMERA_TURN_SLIDER,
	GUI_OPTIONS_CAMERA_TURN_VALUE,
	GUI_OPTIONS_CAMERA_MOVE_LABEL,
	GUI_OPTIONS_CAMERA_MOVE_SLIDER,
	GUI_OPTIONS_CAMERA_MOVE_VALUE,

	GUI_OPTIONS_MAIN_MENU_BUTTON,
};

enum class OptionsTab
{
	System = 0,
	Gameplay = 1,
};

class OptionsState : public State
{
public:
	OptionsState() { m_RenderStack = true; m_DrawCursor = true; }
	~OptionsState();

	virtual void Init(const std::string& configfile);
	virtual void Shutdown();
	virtual void Update();
	virtual void Draw();

	virtual void OnEnter();
	virtual void OnExit();

	void CreateOptionsGUI();
	void SetActiveTab(OptionsTab tab);
	void SyncCombatStyleRadios();
	// The System tab's menu buttons, stacked and centred: Back to Game (Back
	// from the title screen), Save/Load, Back to Main Menu, Quit. Only those
	// that apply show, and only on the System tab.
	void LayoutMenuButtons();
	void ApplyCombatStyleFromRadios();
	// Picks the next larger (1) or smaller (-1) size offered for this monitor.
	void StepResolution(int direction);
	void ShowRestartNotice();
	// Takes over what a camera slider was set to, and shows it beside the slider.
	void ApplyCameraSlider(int sliderId, int valueId, const char* setting);

	std::shared_ptr<Gui> m_Gui = nullptr;

	bool m_openedFromTitle = false;
	// No Save/Load button from the title screen or in Sandbox mode.
	bool m_hideSaveLoad = false;
	OptionsTab m_activeTab = OptionsTab::System;

	std::vector<int> m_systemElementIds;
	std::vector<int> m_gameplayElementIds;
};

#endif
