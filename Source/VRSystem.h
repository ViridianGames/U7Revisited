#ifndef _VRSYSTEM_H_
#define _VRSYSTEM_H_

// Virtual reality output through OpenXR (SteamVR, Monado, ...).
//
// Off unless the game is started with --vr (or --vr-sim, which needs no headset
// and shows both eyes in the window, for testing the picture).
//
// How it fits in: everything the game draws in 2D (gumps, console, cursor) is
// caught in a texture and shown on a panel floating in front of the player. In
// first person the world is drawn once per eye behind it. Third person is a
// tabletop: the same world in miniature, a disc of it on a round table. Anything
// else (title, loading) shows the whole ordinary picture on the panel.
//
// The panel covers exactly what g_camera sees. That is why mouse picking,
// GetWorldToScreen labels and the cursor line up with the 3D world unchanged.

#include "raylib.h"
#include <functional>

class U7Object;

namespace VR
{
	// Before the window opens: reads the command line, and on Linux laptops with
	// two GPUs asks for the NVIDIA one, which is where SteamVR runs.
	void ParseCommandLine(int argc, char** argv);

	// After the window is open. Does nothing unless VR was asked for. If VR can't
	// start, says why in the log and the game carries on in the window.
	void Init();
	void Shutdown();

	// The frame limit to give raylib: none while the headset sets the pace.
	int TargetFps();

	// Main loop, before Engine::Update: waits for the headset, reads the head and
	// controllers, moves the panel.
	void BeginFrame();

	// Around everything the game draws in a frame (Engine's draw hooks).
	void BeginDraw();
	void EndDraw();

	// True when the world should be drawn with DrawEyes instead of to the window.
	bool ImmersiveView();

	// True while third person is shown as the tabletop. The radius is how much of the
	// world is on the table, in tiles around g_camera.target.
	bool TableView(float& radiusTiles);

	// Puts g_camera at the player's head, looking at the middle of the table. For
	// code that has just set up the ordinary third-person camera; does nothing
	// outside the tabletop view.
	void AimTableCamera();

	// Hands. A hand that touches, grabs or carries something works through the
	// game's own clicks and drags, so all its rules apply; these say what the click
	// is on (may be nothing) and where a carried thing would be let go. Both are
	// false while the hands are idle and the laser is the mouse as usual.
	bool HandPick(U7Object*& object);
	bool HandDropPoint(Vector3& world);

	// Draws the world for both eyes. drawScene is called once per eye inside 3D
	// mode; drawOverlay (may be empty) too, on top of everything, no depth test.
	void DrawEyes(const std::function<void()>& drawScene, bool drawObjects,
		const std::function<void()>& drawOverlay = nullptr);

	// True inside DrawEyes; gives the size of the eye picture.
	bool DrawingEye(int& width, int& height);

	// Replaces raylib's camera matrices with the current eye's (BeginWorldMode3D).
	void ApplyEyeMatrices();

	// The head's movement away from the seat, added to g_camera. CameraUpdate
	// takes it off before working out the camera and puts it back after.
	void UndoHeadOffset();
	void ApplyHeadOffset();
}

#endif
