#include "Geist/Globals.h"
#include "Geist/Engine.h"
#include "Geist/StateMachine.h"
#include "Geist/ResourceManager.h"
#include "U7Globals.h"
#include "TitleState.h"
#include "MainState.h"
#include "rlgl.h"
#include "glad.h"

#include <list>
#include <string>
#include <sstream>
#include <math.h>
#include <fstream>
#include <algorithm>

#include "LoadSaveState.h"
#include "Logging.h"
#include "SoundSystem.h"

using namespace std;

////////////////////////////////////////////////////////////////////////////////
//  TitleState
////////////////////////////////////////////////////////////////////////////////

TitleState::~TitleState()
{
	Shutdown();
}

void TitleState::Init(const string& configfile)
{
	CreateTitleGUI();
	CreateCreditsGUI();
	m_title = g_ResourceManager->GetTexture("Images/title.png");
	m_mouseMoved = false;
}

void TitleState::OnEnter()
{
	g_CameraMovementSpeed = Vector3{0, 0, 0};
	CreateMaleFemaleGUI();
	ClearConsole();
	m_LastUpdate = 0;
	m_showNewGamePlasma = false;
	// Coming back from a game ("Back to Main Menu"): the menu as at start-up,
	// taking clicks again, faded in from the black the game left.
	m_TitleGui->m_Active = true;
	m_TitleGui->m_AcceptingInput = true;
	m_TitleGui->m_ActiveElement = -1;
	m_CreditsGui->m_Active = false;
	m_CreditsGui->m_ActiveElement = -1;
	m_MaleFemaleGui->m_Active = false;
	m_MaleFemaleGui->m_AcceptingInput = true;
	m_fadingOut = false;
	static bool s_firstEntry = true;   // the start-up cut from loading stays as it was
	if (!s_firstEntry)
		FadeIn(1.0f);
	s_firstEntry = false;
	g_SoundSystem->PlayMusic(BuildU7MusicPath(22));
}

void TitleState::OnExit()
{
	g_SoundSystem->StopMusic(BuildU7MusicPath(22));
}

void TitleState::Shutdown()
{
}

void TitleState::Update()
{
	UpdateSortedVisibleObjects();

	//  Slow rotate on the title screen
	g_CameraRotateSpeed = 0.001f;
	g_cameraRotation += g_CameraRotateSpeed;

	Vector3 current = g_camera.target;

	Vector3 finalmovement = Vector3RotateByAxisAngle(g_CameraMovementSpeed, Vector3{0, 1, 0}, g_cameraRotation);

	current = Vector3Add(current, finalmovement);

	if (current.x < 0) current.x = 0;
	if (current.x > 3072) current.x = 3072;
	if (current.z < 0) current.z = 0;
	if (current.z > 3072) current.z = 3072;

	Vector3 camPos = {g_cameraDistance, g_cameraDistance, g_cameraDistance};
	camPos = Vector3RotateByAxisAngle(camPos, Vector3{0, 1, 0}, g_cameraRotation);

	g_camera.target = current;
	g_camera.position = Vector3Add(current, camPos);
	g_camera.fovy = OverheadViewHeight();

	// Fade before UpdateTitle so the transition check sees this frame's alpha.
	if (m_fadeState == FadeState::FADE_OUT)
	{
		m_fadeTime += g_Engine->LastFrameInSeconds();
		if (m_fadeTime > m_fadeDuration)
			m_fadeTime = m_fadeDuration;
		// Stay fully black until MakeStateTransition; don't clear to FADE_NONE (that
		// would drop alpha to 0 for a frame before MainState takes over).
		m_currentFadeAlpha = int(255 * (m_fadeTime / m_fadeDuration));
	}
	else if (m_fadeState == FadeState::FADE_IN)
	{
		m_fadeTime -= g_Engine->LastFrameInSeconds();
		if (m_fadeTime < 0)
		{
			m_fadeTime = 0;
			m_fadeState = FadeState::FADE_NONE;
		}
		m_currentFadeAlpha = int(255 * (m_fadeTime / m_fadeDuration));
	}
	else if (!m_fadingOut)
	{
		m_currentFadeAlpha = 0;
	}

	UpdateTitle();
	TestUpdate();

	UpdateRuntimePalette();
	g_Terrain->Update();

	if (IsKeyPressed(KEY_F1))
	{
		g_StateMachine->MakeStateTransition(STATE_SHAPEEDITORSTATE);
	}
}

void TitleState::FadeIn(float fadeTime)
{
	m_fadeState = FadeState::FADE_IN;
	m_fadeDuration = fadeTime;
	m_fadeTime = fadeTime;
	m_currentFadeAlpha = 255;
}

void TitleState::FadeOut(float fadeTime)
{
	m_fadeState = FadeState::FADE_OUT;
	m_fadeDuration = fadeTime;
	m_fadeTime = 0;
	m_currentFadeAlpha = 0;
}


void TitleState::Draw()
{
	// The engine frame would otherwise clear the plasma PresentBusyFrame just showed.
	if (m_showNewGamePlasma)
	{
		DrawBusyWash();
		return;
	}

	rlSetBlendMode(BLEND_ALPHA);

	// Shared with MainState / Conversation / Options for consistent world look.
	DrawGameWorldFrame(true);

	//  Draw GUI overlay
	BeginTextureMode(g_guiRenderTarget);
	ClearBackground({0, 0, 0, 0});

	//  Draw the minimap and marker

	DrawConsole();

	//  Draw version number in lower-right
	DrawOutlinedText(g_SmallFont, g_version.c_str(), Vector2{g_Engine->m_RenderWidth - 40, g_Engine->m_RenderHeight - 20}, g_SmallFont->baseSize, 1, WHITE);

	DrawRectangleRounded({0, 0, 206, 80}, .25, 100, {0, 0, 0, 224});

	if (m_mouseMoved)
	{
		m_TitleGui->Draw();
		m_CreditsGui->Draw();
		m_MaleFemaleGui->Draw();

		if (m_MaleFemaleGui->m_Active)
		{
			if (g_Player->GetIsMale())
			{
				DrawRectangleRoundedLines({270.0f + g_Engine->LayoutX(), 106.0f + g_Engine->LayoutY(), 40, 50}, .25, 100, 2, GOLD);
			}
			else
			{
				DrawRectangleRoundedLines({330.0f + g_Engine->LayoutX(), 106.0f + g_Engine->LayoutY(), 40, 50}, .25, 100, 2, GOLD);
			}
		}
	}

	//  Draw any tooltips
	EndTextureMode();
	DrawTexturePro(g_guiRenderTarget.texture,
	               {0, 0, float(g_guiRenderTarget.texture.width), float(g_guiRenderTarget.texture.height)},
	               {
		               0, float(g_Engine->m_ScreenHeight), float(g_Engine->m_ScreenWidth),
		               -float(g_Engine->m_ScreenHeight)
	               },
	               {0, 0}, 0, WHITE);

	//DrawTexture(*m_title, 0, 0, WHITE);

	DrawTexturePro(*m_title, Rectangle{0, 0, float(m_title->width), float(m_title->height)}, Rectangle{
		               g_DrawScale * 1.5f, g_DrawScale, float(m_title->width * g_DrawScale * .5f), float(m_title->height * g_DrawScale * .5f)
	               }, {0, 0}, 0, WHITE);

	if (m_mouseMoved)
	{
		DrawTextureEx(*g_Cursor, {float(GetMouseX()), float(GetMouseY())}, 0, g_DrawScale, WHITE);
	}

	DrawRectangle(0, 0, g_Engine->m_ScreenWidth, g_Engine->m_ScreenHeight, { 0, 0, 0, m_currentFadeAlpha });

	//DrawFPS(10, 300);
}

////////////////////////////////////////////////////////////////////////////////
///  CREATORS
////////////////////////////////////////////////////////////////////////////////

void TitleState::CreateTitleGUI()
{
	m_TitleGui = make_shared<Gui>();
	m_TitleGui->m_Font = g_SmallFont;

	m_TitleGui->SetLayout(g_Engine->LayoutX(), g_Engine->LayoutY(), g_Engine->m_LayoutWidth, g_Engine->m_LayoutHeight, g_DrawScale, Gui::GUIP_USE_XY);
	// Height is set after the icons so the bottom inset matches the top inset.
	const int panelY = 148;
	auto* titlePanel = m_TitleGui->AddOctagonBox(GUI_TITLE_PANEL2, 220, panelY, 200, 1, g_Borders);
	//m_TitleGui->AddTextArea(GUI_TITLE_TITLE, g_Font.get(), "Ultima VII: Revisited", (320 - (MeasureText("Ultima VII: Revisited", g_Font->baseSize * g_DrawScale))) / 2, 20,
	//   (MeasureText("Ultima VII: Revisited", g_Font->baseSize * g_DrawScale)), 0, Color{255, 255, 255, 255}, true);

	int y = 166;
	const int topInset = y - panelY;
	int yoffset = 22;
	// One and a half normal steps between menu groups, the footer, and the social icons.
	int ybreak = (yoffset * 3) / 2;

	m_TitleGui->AddStretchButtonCentered(GUI_TITLE_BUTTON_START_TRINSIC_DEMO, y, "Start New Game",
	                                     g_ActiveButtonL, g_ActiveButtonR, g_ActiveButtonM,
	                                     g_ActiveButtonL, g_ActiveButtonR, g_ActiveButtonM, 0);

	y += yoffset;

	m_TitleGui->AddStretchButtonCentered(GUI_TITLE_BUTTON_LOAD_TRINSIC_DEMO, y, "Load Game",
									 g_ActiveButtonL, g_ActiveButtonR, g_ActiveButtonM,
									 g_ActiveButtonL, g_ActiveButtonR, g_ActiveButtonM, 0);

	y += ybreak;

	m_TitleGui->AddStretchButtonCentered(GUI_TITLE_BUTTON_SINGLE_PLAYER, y, "Sandbox Mode",
												 g_ActiveButtonL, g_ActiveButtonR, g_ActiveButtonM,
												 g_ActiveButtonL, g_ActiveButtonR, g_ActiveButtonM, 0);

	// y += yoffset;
	//
	// m_TitleGui->AddStretchButtonCentered(GUI_TITLE_BUTTON_SHAPE_EDITOR, y, "Shape Editor",
	//                                      g_ActiveButtonL, g_ActiveButtonR, g_ActiveButtonM,
	//                                      g_ActiveButtonL, g_ActiveButtonR, g_ActiveButtonM, 0);

	y += yoffset;
	m_TitleGui->AddStretchButtonCentered(GUI_TITLE_BUTTON_PATREON_VILLAGE, y, "Watch The Patreon Parade!",
	                                     g_ActiveButtonL, g_ActiveButtonR, g_ActiveButtonM,
	                                     g_ActiveButtonL, g_ActiveButtonR, g_ActiveButtonM, 0);

	y += ybreak;

	auto stretchWidth = [](const char* label) -> int
	{
		const float textWidth = float(MeasureText(label, g_SmallFont->baseSize));
		return int(g_ActiveButtonL->m_sourceRect.width + textWidth + g_ActiveButtonR->m_sourceRect.width);
	};
	const int creditsW = stretchWidth("Credits");
	const int optionsW = stretchWidth("Options");
	const int quitW = stretchWidth("Quit");
	const int footerGap = 8;
	const int footerW = creditsW + optionsW + quitW + footerGap * 2;
	int footerX = int((g_Engine->m_LayoutWidth - footerW) / 2.0f);

	m_TitleGui->AddStretchButton(GUI_TITLE_BUTTON_CREDITS, footerX, y, creditsW, "Credits",
	                             g_ActiveButtonL, g_ActiveButtonR, g_ActiveButtonM,
	                             g_ActiveButtonL, g_ActiveButtonR, g_ActiveButtonM, 0);
	footerX += creditsW + footerGap;
	m_TitleGui->AddStretchButton(GUI_TITLE_BUTTON_OPTIONS, footerX, y, optionsW, "Options",
	                             g_ActiveButtonL, g_ActiveButtonR, g_ActiveButtonM,
	                             g_ActiveButtonL, g_ActiveButtonR, g_ActiveButtonM, 0);
	footerX += optionsW + footerGap;
	m_TitleGui->AddStretchButton(GUI_TITLE_BUTTON_QUIT, footerX, y, quitW, "Quit",
	                             g_ActiveButtonL, g_ActiveButtonR, g_ActiveButtonM,
	                             g_ActiveButtonL, g_ActiveButtonR, g_ActiveButtonM, 0);

	y += ybreak;
	Texture* githubIcon = g_ResourceManager->GetTexture("Images/GUI/github.png");

	Texture* youtubeIcon = g_ResourceManager->GetTexture("Images/GUI/youtube.png");
	m_TitleGui->AddIconButton(GUI_TITLE_BUTTON_YOUTUBE, youtubeIcon, 238, y, 0, 0, githubIcon->width, githubIcon->height);

	Texture* xIcon = g_ResourceManager->GetTexture("Images/GUI/x.png");
	m_TitleGui->AddIconButton(GUI_TITLE_BUTTON_X, xIcon, 273, y, 0, 0, githubIcon->width, githubIcon->height);

	m_TitleGui->AddIconButton(GUI_TITLE_BUTTON_GITHUB, githubIcon, 308, y, 0, 0, githubIcon->width, githubIcon->height);

	Texture* patreonIcon = g_ResourceManager->GetTexture("Images/GUI/patreon.png");
	m_TitleGui->AddIconButton(GUI_TITLE_BUTTON_PATREON, patreonIcon, 343, y, 0, 0, githubIcon->width, githubIcon->height);

	Texture* kofiIcon = g_ResourceManager->GetTexture("Images/GUI/kofi.png");
	m_TitleGui->AddIconButton(GUI_TITLE_BUTTON_KOFI, kofiIcon, 378, y, 0, 0, githubIcon->width, githubIcon->height);

	const int socialBottom = y + githubIcon->height;
	titlePanel->SetSize(200, (socialBottom + topInset) - panelY);

	m_TitleGui->m_Active = true;

	m_TitleGui->m_Draggable = true;
}

void TitleState::CreateCreditsGUI()
{
    m_CreditsGui = make_shared<Gui>();
    m_CreditsGui->m_Font = g_SmallFont;

    // Panel size adjusted to comfortably fit the new layout
    m_CreditsGui->SetLayout(g_Engine->LayoutX() + 90, g_Engine->LayoutY() + 75, 420, 250, g_DrawScale, Gui::GUIP_USE_XY);
    m_CreditsGui->AddOctagonBox(GUI_CREDITS_PANEL, 0, 0, 420, 250, g_Borders);

    m_CreditsGui->AddTextArea(GUI_CREDITS_TITLE, g_SmallFont.get(), "CREDITS!", 210, 12, 0, 0,
                              Color{255, 255, 255, 255}, GuiTextArea::CENTERED, 0, 1, true);

    int idOffset = 1;
    const int lineSpacing = 14;

    // ==================== ArtMages! (Centered under title) ====================
    int artY = 48;
    m_CreditsGui->AddTextArea(GUI_CREDITS_TITLE + idOffset++, g_SmallFont.get(), "ArtMages!", 210, artY,
                              0, 0, RED, GuiTextArea::CENTERED, 0, 1, true);

    const std::vector<std::string> artmages = {
        "1crash007", "Aiden", "clawjelly", "CYONN4D", "Donkko",
        "MementoMoree", "rsaarelm", "UrAnt", "Wudan07"
    };

    artY += lineSpacing;
    for (const auto& name : artmages)
    {
        m_CreditsGui->AddTextArea(GUI_CREDITS_TITLE + idOffset++, g_SmallFont.get(), name, 210,
                                  artY, 0, 0, RED, GuiTextArea::CENTERED, 0, 1, true);
        artY += lineSpacing;
    }

    // ==================== CodeTinkers (Left Column) ====================
    int leftY = 48;
    m_CreditsGui->AddTextArea(GUI_CREDITS_TITLE + idOffset++, g_SmallFont.get(), "CodeTinkers!", 110, leftY,
                              0, 0, BLUE, GuiTextArea::CENTERED, 0, 1, true);

    const std::vector<std::string> codetinkers = {
        "clawjelly", "daremon", "DLB", "Furroy", "Richard Szalay", "rsaarelm", "tibbonzero"
    };

    leftY += lineSpacing;
    for (const auto& name : codetinkers)
    {
        m_CreditsGui->AddTextArea(GUI_CREDITS_TITLE + idOffset++, g_SmallFont.get(), name, 110,
                                  leftY, 0, 0, BLUE, GuiTextArea::CENTERED, 0, 1, true);
        leftY += lineSpacing;
    }

    // ==================== Special Thanks (Right Column) ====================
    int rightY = 48;
    m_CreditsGui->AddTextArea(GUI_CREDITS_TITLE + idOffset++, g_SmallFont.get(), "Special Thanks!", 310, rightY,
                              0, 0, YELLOW, GuiTextArea::CENTERED, 0, 1, true);

    const std::vector<std::string> specialThanks = {
        "ScouterVee", "SolviteSekai"
    };

    rightY += lineSpacing;
    for (const auto& name : specialThanks)
    {
        m_CreditsGui->AddTextArea(GUI_CREDITS_TITLE + idOffset++, g_SmallFont.get(), name, 310,
                                  rightY, 0, 0, YELLOW, GuiTextArea::CENTERED, 0, 1, true);
        rightY += lineSpacing;
    }

    // ==================== Ko-Fi Buyers (Under Special Thanks) ====================
    rightY += lineSpacing * 1.2f;   // Small gap
    m_CreditsGui->AddTextArea(GUI_CREDITS_TITLE + idOffset++, g_SmallFont.get(), "Ko-Fi Buyers!", 310, rightY,
                              0, 0, WHITE, GuiTextArea::CENTERED, 0, 1, true);

    rightY += lineSpacing;

    const std::vector<std::string> kofi = {
        "Lord Brutish", "Pontifex", "Fabik_LPU"
    };

    for (const auto& name : kofi)
    {
        m_CreditsGui->AddTextArea(GUI_CREDITS_TITLE + idOffset++, g_SmallFont.get(), name, 310,
                                  rightY, 0, 0, WHITE, GuiTextArea::CENTERED, 0, 1, true);
        rightY += lineSpacing;
    }



    // Back button at bottom center
    m_CreditsGui->AddStretchButtonCentered(GUI_CREDITS_BUTTON_BACK, 216,
        "Wow, these are all such cool people!",
        g_ActiveButtonL, g_ActiveButtonR, g_ActiveButtonM,
        g_ActiveButtonL, g_ActiveButtonR, g_ActiveButtonM, 0);

    m_CreditsGui->m_Active = false;
    m_CreditsGui->m_Draggable = true;
}


////////////////////////////////////////////////////////////////////////////////
///  UPDATERS
////////////////////////////////////////////////////////////////////////////////

void TitleState::UpdateTitle()
{
	m_TitleGui->Update();
	m_CreditsGui->Update();
	m_MaleFemaleGui->Update();

	if (m_fadingOut && int(m_currentFadeAlpha) >= 255) // Fully faded out — then leave title
	{
		m_fadingOut = false;
		m_fadeState = FadeState::FADE_NONE;
		m_currentFadeAlpha = 255; // hand off black to the next state
		// New game holds the red moongate plasma before the world fades in.
		// The parade and any other fade still leave immediately.
		if (m_targetState == STATE_MAINSTATE)
		{
			MainState* mainState = dynamic_cast<MainState*>(g_StateMachine->GetState(STATE_MAINSTATE));
			if (mainState)
			{
				mainState->m_newGamePlasmaUntil = GetTime() + 3.0;
				m_showNewGamePlasma = true;
				PresentBusyFrame("");
			}
		}
		g_StateMachine->MakeStateTransition(m_targetState);
	}

	if (m_TitleGui->m_ActiveElement == GUI_TITLE_BUTTON_QUIT)
	{
		g_Engine->m_Done = true;
	}

	if (m_TitleGui->m_ActiveElement == GUI_TITLE_BUTTON_SINGLE_PLAYER)
	{
		dynamic_cast<MainState*>(g_StateMachine->GetState(STATE_MAINSTATE))->m_gameMode = MainStateModes::MAIN_STATE_MODE_SANDBOX;
		g_StateMachine->MakeStateTransition(STATE_MAINSTATE);
	}

	if (m_TitleGui->m_ActiveElement == GUI_TITLE_BUTTON_START_TRINSIC_DEMO)
	{
		m_TitleGui->m_Active = false;
		m_MaleFemaleGui->m_Active = true;
	}

	if (m_TitleGui->m_ActiveElement == GUI_TITLE_BUTTON_LOAD_TRINSIC_DEMO)
	{
		// The load dialog opens over the title screen; closing it comes back
		// here, and a load starts the game (LoadSaveState).
		Log("TitleState - Load Game: pushing load/save state");
		m_TitleGui->m_ActiveElement = -1;
		MainState* mainState = dynamic_cast<MainState*>(g_StateMachine->GetState(STATE_MAINSTATE));
		mainState->m_gameMode = MainStateModes::MAIN_STATE_MODE_TRINSIC_DEMO;   // loading is off in Sandbox
		mainState->m_loadOnEntry = false;
		if (auto* loadSave = dynamic_cast<LoadSaveState*>(g_StateMachine->GetState(STATE_LOADSAVESTATE)))
		{
			loadSave->SetAllowSaving(false);
			loadSave->SetOpenedFromTitle(true);
		}
		g_StateMachine->PushState(STATE_LOADSAVESTATE);

		//		FixObjectListForLoading();
		// if (m_fadeState != FadeState::FADE_OUT)
		// {
		// 	m_fadingOut = true;
		// 	FadeOut(1.5);
		// 	dynamic_cast<MainState*>(g_StateMachine->GetState(STATE_MAINSTATE))->m_gameMode = MainStateModes::MAIN_STATE_MODE_TRINSIC_DEMO;
		// 	m_TitleGui->m_AcceptingInput = false;
		// }
	}

	if (m_TitleGui->m_ActiveElement == GUI_TITLE_BUTTON_PATREON_VILLAGE)
	{
		if (m_fadeState != FadeState::FADE_OUT)
		{
			m_fadingOut = true;
			FadeOut(1.5);
			m_TitleGui->m_AcceptingInput = false;
			m_targetState = STATE_PATREONPARADESTATE;
		}
	}

	if (m_TitleGui->m_ActiveElement == GUI_TITLE_BUTTON_SHAPE_EDITOR)
	{
		g_StateMachine->MakeStateTransition(STATE_SHAPEEDITORSTATE);
	}

	if (m_CreditsGui->m_ActiveElement == GUI_CREDITS_BUTTON_BACK)
	{
		m_TitleGui->m_Active = true;
		m_CreditsGui->m_Active = false;
		m_CreditsGui->m_ActiveElement = -1;
	}

	if (m_MaleFemaleGui->m_ActiveElement == GUI_MALEFEMALE_BUTTON_MALE)
	{
		g_Player->SetAvatarMale();
	}

	if (m_MaleFemaleGui->m_ActiveElement == GUI_MALEFEMALE_BUTTON_FEMALE)
	{
		g_Player->SetAvatarFemale();
	}

	if (m_MaleFemaleGui->m_ActiveElement == GUI_MALEFEMALE_BUTTON_START)
	{
		string textInput = dynamic_cast<GuiTextInput*>(m_MaleFemaleGui->GetElement(GUI_MALEFEMALE_TEXT_INPUT).get())->m_String;

		if (textInput != "")
		{
			g_Player->SetPlayerName(textInput);
		}

		m_fadingOut = true;
		FadeOut(1.5);
		MainState* mainState = dynamic_cast<MainState*>(g_StateMachine->GetState(STATE_MAINSTATE));
		mainState->m_gameMode = MainStateModes::MAIN_STATE_MODE_TRINSIC_DEMO;
		mainState->m_loadOnEntry = false;
		m_TitleGui->m_AcceptingInput = false;
		m_MaleFemaleGui->m_AcceptingInput = false;
		m_targetState = STATE_MAINSTATE;
	}

	if (m_MaleFemaleGui->m_ActiveElement == GUI_MALEFEMALE_BUTTON_BACK)
	{
		m_TitleGui->m_Active = true;
		m_MaleFemaleGui->m_Active = false;
		m_MaleFemaleGui->m_ActiveElement = -1;
	}

	if (m_TitleGui->m_ActiveElement == GUI_TITLE_BUTTON_CREDITS)
	{
		m_TitleGui->m_Active = false;
		m_CreditsGui->m_Active = true;
		m_TitleGui->m_ActiveElement = -1;
	}

	if (m_TitleGui->m_ActiveElement == GUI_TITLE_BUTTON_OPTIONS)
	{
		m_TitleGui->m_ActiveElement = -1;
		g_StateMachine->PushState(STATE_OPTIONSSTATE);
	}

	if (m_TitleGui->m_ActiveElement == GUI_TITLE_BUTTON_GITHUB)
	{
		OpenURL("https://github.com/ViridianGames/U7Revisited/?tab=readme-ov-file#ultima-vii-revisited");
		m_TitleGui->m_ActiveElement = -1;
	}

	if (m_TitleGui->m_ActiveElement == GUI_TITLE_BUTTON_YOUTUBE)
	{
		OpenURL("https://www.youtube.com/@viridiangames");
		m_TitleGui->m_ActiveElement = -1;
	}

	if (m_TitleGui->m_ActiveElement == GUI_TITLE_BUTTON_X)
	{
		OpenURL("https://x.com/ViridianGames");
		m_TitleGui->m_ActiveElement = -1;
	}

	if (m_TitleGui->m_ActiveElement == GUI_TITLE_BUTTON_PATREON)
	{
		OpenURL("https://www.patreon.com/ViridianGames");
		m_TitleGui->m_ActiveElement = -1;
	}

	if (m_TitleGui->m_ActiveElement == GUI_TITLE_BUTTON_KOFI)
	{
		OpenURL("https://ko-fi.com/viridiangames");
		m_TitleGui->m_ActiveElement = -1;
	}

	if (IsKeyPressed(KEY_ESCAPE))
	{
		g_Engine->m_Done = true;
	}

	if (abs(GetMouseDelta().x) > 25 || abs(GetMouseDelta().y) > 25)
	{
		m_mouseMoved = true;
	}
}

void TitleState::FixObjectListForLoading()
{
	//  We're about to load a save, so purge any non-static object from the object list.
	for (auto it = g_objectList.begin(); it != g_objectList.end(); )
	{
		U7Object* obj = it->second.get();
		if (obj && obj->m_UnitType != U7Object::UnitTypes::UNIT_TYPE_STATIC)
		{
			it = g_objectList.erase(it);
		}
		else
		{
			++it;
		}
	}
}

void TitleState::TestUpdate()
{
	ModTexture& modTexture = *g_shapeTable[150][0].m_texture;
	if (IsKeyPressed(KEY_A))
	{
		modTexture.ResizeImage(modTexture.m_Image.width - 1, modTexture.m_Image.height);
		modTexture.UpdateTexture();
	}

	if (IsKeyPressed(KEY_D))
	{
		modTexture.ResizeImage(modTexture.m_Image.width + 1, modTexture.m_Image.height);
		modTexture.UpdateTexture();
	}

	if (IsKeyPressed(KEY_W))
	{
		modTexture.ResizeImage(modTexture.m_Image.width, modTexture.m_Image.height - 1);
		modTexture.UpdateTexture();
	}

	if (IsKeyPressed(KEY_S))
	{
		modTexture.ResizeImage(modTexture.m_Image.width, modTexture.m_Image.height + 1);
		modTexture.UpdateTexture();
	}
}

void TitleState::TestDraw()
{
	DrawTexture(g_shapeTable[150][0].m_texture->m_Texture, 0, 0, WHITE);
}

void TitleState::CreateMaleFemaleGUI()
{
	if (m_MaleFemaleGui)
		return; // Already made

	m_MaleFemaleGui = make_shared<Gui>();
	m_MaleFemaleGui->m_Font = g_SmallFont;

	m_MaleFemaleGui->SetLayout(g_Engine->LayoutX(), g_Engine->LayoutY(), g_Engine->m_LayoutWidth, g_Engine->m_LayoutHeight, g_DrawScale, Gui::GUIP_USE_XY);
	m_MaleFemaleGui->AddOctagonBox(GUI_MALEFEMALE_PANEL, 250, 100, 140, 128, g_Borders);

	int y = 106;
	int yoffset = 22;

	//DrawTextureEx(*g_ResourceManager->GetTexture("U7FACES" + to_string(m_npcId) + to_string(m_npcFrame)), {4, 10}, 0, 2,
//				  WHITE);

	Texture* maleAvatar = g_ResourceManager->GetTexture("U7FACES00");

	m_MaleFemaleGui->AddIconButton(GUI_MALEFEMALE_BUTTON_MALE, maleAvatar,
		270, y, 0, 0, maleAvatar->width, maleAvatar->height);

	Texture* femaleAvatar = g_ResourceManager->GetTexture("U7FACES01");

	m_MaleFemaleGui->AddIconButton(GUI_MALEFEMALE_BUTTON_FEMALE, femaleAvatar,
	330, y, 0, 0, femaleAvatar->width, femaleAvatar->height);

	y += yoffset * 2.5;

	m_MaleFemaleGui->AddTextArea(GUI_MALEFEMALE_TEXTAREA_MALE, g_SmallFont.get(), "Male", 280, y, 0, 0);
	m_MaleFemaleGui->AddTextArea(GUI_MALEFEMALE_TEXTAREA_FEMALE, g_SmallFont.get(), "Female", 336, y, 0, 0);

	y += yoffset;

	m_MaleFemaleGui->AddTextArea(GUI_MALEFEMALE_NAME_TEXT_AREA, g_SmallFont.get(), "Name:", 274, y, 0, 0);

	m_MaleFemaleGui->AddTextInput(GUI_MALEFEMALE_TEXT_INPUT,310, y, 50, g_SmallFont->baseSize,
		g_SmallFont.get(), "", WHITE, BLACK, BLACK, 0, true);

	y += yoffset;

	m_MaleFemaleGui->AddStretchButton(GUI_MALEFEMALE_BUTTON_BACK, 270, y, 40, "Back",
								 g_ActiveButtonL, g_ActiveButtonR, g_ActiveButtonM,
								 g_ActiveButtonL, g_ActiveButtonR, g_ActiveButtonM, 0);

	m_MaleFemaleGui->AddStretchButton(GUI_MALEFEMALE_BUTTON_START, 330, y, 40,"Start",
									 g_ActiveButtonL, g_ActiveButtonR, g_ActiveButtonM,
									 g_ActiveButtonL, g_ActiveButtonR, g_ActiveButtonM, 0);

		m_MaleFemaleGui->m_Active = false;

	m_MaleFemaleGui->m_Draggable = false;
}
