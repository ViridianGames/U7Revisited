#ifndef _TitleState_H_
#define _TitleState_H_

#include "Geist/State.h"
#include "Geist/Gui.h"
#include "Geist/GuiManager.h"
#include <list>
#include <deque>
#include <math.h>

class GuiManager;

enum GUIIDS
{
   GUI_TITLE_PANEL1 = 0,
   GUI_TITLE_PANEL2,
   GUI_TITLE_TITLE,
   GUI_TITLE_BUTTON_SINGLE_PLAYER,
   GUI_TITLE_BUTTON_START_TRINSIC_DEMO,
   GUI_TITLE_BUTTON_LOAD_TRINSIC_DEMO,
   GUI_TITLE_BUTTON_SHAPE_EDITOR,
   GUI_TITLE_BUTTON_OBJECT_EDITOR,
   GUI_TITLE_BUTTON_WORLD_EDITOR,
   GUI_TITLE_BUTTON_PATREON_VILLAGE,
   GUI_TITLE_BUTTON_QUIT,
   GUI_TITLE_BUTTON_CREDITS,
   GUI_TITLE_BUTTON_OPTIONS,
   GUI_TITLE_BUTTON_X,
   GUI_TITLE_BUTTON_YOUTUBE,
   GUI_TITLE_BUTTON_PATREON,
   GUI_TITLE_BUTTON_KOFI,
   GUI_TITLE_BUTTON_GITHUB,

   GUI_TITLE_SCREEN_LAST
};

enum MALEFEMALEIDS
{
   GUI_MALEFEMALE_PANEL = 0,
   GUI_MALEFEMALE_BUTTON_MALE,
   GUI_MALEFEMALE_TEXTAREA_MALE,
   GUI_MALEFEMALE_BUTTON_FEMALE,
   GUI_MALEFEMALE_TEXTAREA_FEMALE,
   GUI_MALEFEMALE_NAME_TEXT_AREA,
   GUI_MALEFEMALE_TEXT_INPUT,
   GUI_MALEFEMALE_BUTTON_START,
   GUI_MALEFEMALE_BUTTON_BACK,
   GUI_MALEFEMALE_SCREEN_LAST = 1000
};

enum CREDITSIDS
{
   GUI_CREDITS_PANEL = 0,
   GUI_CREDITS_BUTTON_BACK,
   GUI_CREDITS_TITLE,
   GUI_CREDITS_SCREEN_LAST = 1000
};

class TitleState : public State
{
public:
   TitleState() { m_DrawCursor = false; }  // TitleState draws cursor only after mouse moves
   ~TitleState();


   virtual void Init(const std::string& configfile);
   virtual void Shutdown();
   virtual void Update();
   virtual void Draw();

   virtual void OnEnter();
   virtual void OnExit();
   
   void CreateTitleGUI();
   void CreateCreditsGUI();
   void CreateMaleFemaleGUI();
   void UpdateTitle();

   void FixObjectListForLoading();

   void TestUpdate();
   void TestDraw();

   void FadeOut(float fadeTime);
   void FadeIn(float fadeTime);
   
   std::shared_ptr<Gui> m_TitleGui;
   std::shared_ptr<Gui> m_CreditsGui;
   std::shared_ptr<Gui> m_MaleFemaleGui;

   float m_LastUpdate;

   bool m_mouseMoved;
   Texture* m_title;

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
   bool m_fadingOut = false;
   // One frame of plasma after the new-game fade, before MainState takes over.
   bool m_showNewGamePlasma = false;

   int m_targetState = 0;


};

#endif