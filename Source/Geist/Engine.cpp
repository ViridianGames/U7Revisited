#include <Geist/Globals.h>
#include <Geist/Engine.h>
#include <Geist/ResourceManager.h>
#include <Geist/StateMachine.h>
#include <Geist/ScriptingSystem.h>
#include <Geist/SoundSystem.h>
#include <Geist/InputSystem.h>
#include <Geist/Logging.h>
#include <algorithm>
#include <sstream>
#include <fstream>
#include <chrono>
#include <cmath>

using namespace std;
using namespace std::chrono;

void Engine::FitRenderSize()
{
	if (m_LayoutWidth < 1.0f || m_LayoutHeight < 1.0f || m_ScreenWidth < 1.0f || m_ScreenHeight < 1.0f)
		return;
	m_DrawScale = std::min(m_ScreenWidth / m_LayoutWidth, m_ScreenHeight / m_LayoutHeight);
	m_RenderWidth = std::max(m_LayoutWidth, roundf(m_ScreenWidth / m_DrawScale));
	m_RenderHeight = std::max(m_LayoutHeight, roundf(m_ScreenHeight / m_DrawScale));
}

// Resize the window and wait until it has happened: some systems only do it a
// moment later, and everything after this is sized from the window.
static void ResizeWindowAndWait(int width, int height)
{
	SetWindowSize(width, height);
	for (int i = 0; i < 40 && (GetScreenWidth() != width || GetScreenHeight() != height); ++i)
	{
		PollInputEvents();
		WaitTime(0.005);
	}
}

void Engine::Init(const std::string &configfile)
{
	Log("Starting Engine::Init()");
	m_Done = false;
	m_ConfigFileName = configfile;
	m_EngineConfig.Load(configfile);

	g_ResourceManager = make_unique<ResourceManager>();
	g_ResourceManager->Init(configfile);
	g_StateMachine = make_unique<StateMachine>();
	g_StateMachine->Init(configfile);
	g_ScriptingSystem = make_unique<ScriptingSystem>();
	g_ScriptingSystem->Init(configfile);
	g_InputSystem = make_unique<InputSystem>();
	g_InputSystem->Init(configfile);

	m_GameUpdates = 0;

	m_startTime = steady_clock::now();

	m_CurrentFrame = 0;

	m_debugDrawing = false;

	m_LayoutWidth = m_EngineConfig.GetNumber("h_renderres");
	m_LayoutHeight = m_EngineConfig.GetNumber("v_renderres");
	m_RenderWidth = m_LayoutWidth;
	m_RenderHeight = m_LayoutHeight;

	m_ScreenWidth = m_EngineConfig.GetNumber("h_res");
	m_ScreenHeight = m_EngineConfig.GetNumber("v_res");

	//  Initialize Raylib and the screen.
	std::string windowTitle = m_EngineConfig.GetString("name");
	//SetConfigFlags(FLAG_VSYNC_HINT);
	const bool fullScreen = m_EngineConfig.GetNumber("full_screen") == 1;
	if (fullScreen)
	{
		// Full screen always covers the display at the display's own resolution, so
		// the display never has to change mode (0 x 0 asks for that size). A lower
		// resolution picked in Options only makes the 3D view coarser.
#ifdef _WIN32
		// A frameless window, not ToggleFullscreen(): that takes the display over, and
		// Windows then stops applying the desktop's brightness, which makes the game
		// dim while HDR is on.
		SetConfigFlags(FLAG_WINDOW_UNDECORATED);
#endif
		InitWindow(0, 0, windowTitle.c_str());
		const int wantedHeight = int(m_ScreenHeight);
		m_ScreenWidth = GetScreenWidth();
		m_ScreenHeight = GetScreenHeight();
		if (wantedHeight > 0)
			m_WorldDetail = std::min(1.0f, wantedHeight / m_ScreenHeight);
#ifdef _WIN32
		// One row too tall, off the bottom edge: a window of exactly the display's size
		// may be promoted to exclusive full screen by the graphics driver, dimming it again.
		const Vector2 corner = GetMonitorPosition(GetCurrentMonitor());
		ResizeWindowAndWait(int(m_ScreenWidth), int(m_ScreenHeight) + 1);
		SetWindowPosition(int(corner.x), int(corner.y));
#else
		ToggleFullscreen();
#endif
	}
	else
	{
		InitWindow(int(m_ScreenWidth), int(m_ScreenHeight), windowTitle.c_str());
	}
	SetExitKey(KEY_NULL); // We'll handle exiting with ESC
#ifdef __APPLE__
	if (!fullScreen && m_LayoutWidth > 0 && m_LayoutHeight > 0)
	{
		// macOS shrinks a window that doesn't fit the display, leaving the render targets
		// (sized from m_ScreenWidth/Height) out of step with it. Pick the largest whole
		// multiple of the menus' layout size that fits.
		// Monitor sizes are in points; reserve the menu bar plus the window title bar.
		const int kMenuBarHeight = 40;
		const int kTitleBarHeight = 40;
		const int monitor = GetCurrentMonitor();
		const int maxW = GetMonitorWidth(monitor);
		const int maxH = GetMonitorHeight(monitor) - kMenuBarHeight - kTitleBarHeight;
		if (m_ScreenWidth > maxW || m_ScreenHeight > maxH)
		{
			const int scale = std::max(1, std::min(maxW / (int)m_LayoutWidth, maxH / (int)m_LayoutHeight));
			m_ScreenWidth = m_LayoutWidth * scale;
			m_ScreenHeight = m_LayoutHeight * scale;
			SetWindowSize((int)m_ScreenWidth, (int)m_ScreenHeight);
			SetWindowPosition((maxW - (int)m_ScreenWidth) / 2,
				kMenuBarHeight + kTitleBarHeight + (maxH - (int)m_ScreenHeight) / 2);
		}
	}
#else
	if (!fullScreen)
	{
		// A window bigger than the display (settings from another monitor) would be cut
		// off or shrunk by the system, and the mouse would no longer match the picture.
		const int monitor = GetCurrentMonitor();
		const float maxW = float(GetMonitorWidth(monitor));
		const float maxH = float(GetMonitorHeight(monitor));
		if (maxW > 0.0f && maxH > 0.0f && (m_ScreenWidth > maxW || m_ScreenHeight > maxH))
		{
			const float shrink = std::min(maxW / m_ScreenWidth, maxH / m_ScreenHeight);
			m_ScreenWidth = floorf(m_ScreenWidth * shrink);
			m_ScreenHeight = floorf(m_ScreenHeight * shrink);
			ResizeWindowAndWait(int(m_ScreenWidth), int(m_ScreenHeight));
			const Vector2 corner = GetMonitorPosition(monitor);
			SetWindowPosition(int(corner.x + (maxW - m_ScreenWidth) / 2.0f), int(corner.y + (maxH - m_ScreenHeight) / 2.0f));
		}
	}
#endif
	FitRenderSize();
	Log("Screen " + to_string(int(m_ScreenWidth)) + "x" + to_string(int(m_ScreenHeight)) + (fullScreen ? " full screen" : "")
		+ ", menus " + to_string(int(m_RenderWidth)) + "x" + to_string(int(m_RenderHeight))
		+ ", 3D view at " + to_string(int(m_WorldDetail * 100.0f + 0.5f)) + "%");
	SetTargetFPS(60);

	//  Relies on Raylib, so let's set it up after Raylib has started.
	g_SoundSystem = make_unique<SoundSystem>();
	g_SoundSystem->Init(configfile);

	HideCursor(); // We'll use our own.

	Log("Done with Engine::Init()");
}

void Engine::Shutdown()
{
	g_StateMachine->Shutdown();
	g_ResourceManager->Shutdown();
	g_InputSystem->Shutdown();
	CloseAudioDevice();
}

void Engine::Update()
{
	m_lastFrameInMS = GameTimeInMS() - m_lastFrameTimeStamp;
	m_lastFrameTimeStamp = GameTimeInMS();
	m_lastFrameInSecs = m_lastFrameInMS / 1000.0f;

	for (int i = 1; i < 50; ++i)
	{
		m_UpdateFrames[i - 1] = m_UpdateFrames[i];
	}
	m_UpdateFrames[49] = m_lastUpdateInMS;

	for (int i = 1; i < 50; ++i)
	{
		m_DrawFrames[i - 1] = m_DrawFrames[i];
	}
	m_DrawFrames[49] = m_lastFrameInMS - m_lastUpdateInMS;

	int64_t _updateTime = GameTimeInMS();

	g_InputSystem->Update();
	g_ResourceManager->Update();
	g_StateMachine->Update();
	g_ScriptingSystem->Update();
	g_SoundSystem->Update();

	if (WindowShouldClose())
	{
		m_Done = true;
	}

	// F12 takes a screenshot
	if (IsKeyPressed(KEY_F12))
	{
		CaptureScreenshot();
	}

	// F9 toggles the debug drawing
	if (IsKeyPressed(KEY_F9))
	{
		m_debugDrawing = !m_debugDrawing;
	}

	++m_GameUpdates;

	m_lastUpdateInMS = GameTimeInMS() - _updateTime;
	m_lastUpdateInSecs = m_lastUpdateInMS / 1000.0f;
}

void Engine::Draw()
{
	BeginDrawing();
	ClearBackground(BLACK);
	if (m_onDrawBegin)
		m_onDrawBegin();
	g_ResourceManager->Draw();
	g_StateMachine->Draw();
	g_ScriptingSystem->Draw();
	g_InputSystem->Draw();
	if (m_onDrawEnd)
		m_onDrawEnd();
	EndDrawing();
}

int64_t Engine::GameTimeInMS()
{
	return duration_cast<milliseconds>(steady_clock::now() - m_startTime).count();
}

void Engine::CaptureScreenshot()
{
	char filename[40];
	struct tm *timenow;

	time_t now = time(NULL);
	timenow = gmtime(&now);

	strftime(filename, sizeof(filename), "screenshot_%Y-%m-%d_%H_%M_%S.png", timenow);
	TakeScreenshot(filename);
}
