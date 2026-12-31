///////////////////////////////////////////////////////////////////////////
//
// Name:     ENGINE.H
// Author:   Anthony Salter
// Date:     2/03/05
// Purpose:  The master subsystem, which initializes, updates and destroys
//           all the others.  This subsystem also owns things lots of other
//           subsystems depend on, like the timer, logging, and RNG
//           subsystems.
//
///////////////////////////////////////////////////////////////////////////

#ifndef _ENGINE_H_
#define _ENGINE_H_

#include <unordered_map>
#include <chrono>
#include <functional>
#include "Object.h"
#include "Config.h"

class Engine : public Object
{
public:
	Engine()
		: m_Done(false)
		, m_CurrentFrame(0)
		, m_FrameRate(0.0f)
		, m_Frames{0}
		, m_DrawFrames{0}
		, m_UpdateFrames{0}
		, m_DrawTime(0)
		, m_debugDrawing(false)
		, m_RenderWidth(0.0f)
		, m_RenderHeight(0.0f)
		, m_ScreenWidth(0.0f)
		, m_ScreenHeight(0.0f)
	{}

	virtual void Init() { Init(std::string("")); }
	virtual void Init(const std::string &configfile);
	virtual void Shutdown();
	virtual void Update();
	virtual void Draw();

	void CaptureScreenshot();

	// Called around everything drawn in a frame (VR output uses these).
	std::function<void()> m_onDrawBegin;
	std::function<void()> m_onDrawEnd;

	Config m_EngineConfig;
	bool m_Done;
	bool m_askedToExit = false;  // Track if we've shown exit confirmation dialog
	std::string m_ConfigFileName;

	int m_GameUpdates = 0;
	int m_Frames[50];
	int m_CurrentFrame;
	float m_FrameRate;

	double m_DrawFrames[50];
	double m_UpdateFrames[50];

	double m_DrawTime;

	bool m_debugDrawing;

	float m_RenderWidth;
	float m_RenderHeight;

	float m_ScreenWidth;
	float m_ScreenHeight;

	// The size the menus are laid out for (h_renderres x v_renderres, 640x360).
	// m_RenderWidth x m_RenderHeight is that size grown to the screen's shape, so
	// one scale fits both axes: an ultrawide screen gets a wider canvas, a 16:10
	// one a taller canvas.
	float m_LayoutWidth = 0.0f;
	float m_LayoutHeight = 0.0f;

	// How much of the screen's own resolution the 3D view is drawn at (1 = all).
	// Only below 1 in full screen, when a lower resolution is picked in Options.
	float m_WorldDetail = 1.0f;

	// Set the canvas for the present m_ScreenWidth x m_ScreenHeight.
	void FitRenderSize();
	// Screen pixels to a canvas pixel.
	float m_DrawScale = 1.0f;
	// Where a full-screen menu starts, so that it sits in the middle.
	int LayoutX() const { return int(m_RenderWidth - m_LayoutWidth) / 2; }
	int LayoutY() const { return int(m_RenderHeight - m_LayoutHeight) / 2; }
	// How far things along the right-hand edge move over.
	int RightEdgeShift() const { return int(m_RenderWidth - m_LayoutWidth); }

	// Time tracking
	int64_t       GameTimeInMS(); // The master clock; everything else is derived from this.
	double        GameTimeInSeconds() { return GameTimeInMS() / 1000.0f; }
	double        LastFrameInSeconds() { return m_lastFrameInSecs; }
	int64_t       LastFrameInMS() { return m_lastFrameInMS; }


	unsigned int  GameUpdates();

	std::chrono::time_point<std::chrono::steady_clock> m_startTime;         //  The start time of the game, in seconds.

	double        m_gameTimeInSecs;

	int64_t       m_lastFrameTimeStamp;

	int64_t       m_lastFrameInMS;
	double		  m_lastFrameInSecs;
	int64_t       m_lastUpdateInMS;    //  Duration of the most recent update in MS.
	double        m_lastUpdateInSecs;   //  Duration of the most recent update in seconds.

	double        m_averageUpdate;     //  The average duration of an update, used to detect lag.



};

#endif
