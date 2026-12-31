#include "VRSystem.h"

#include "Geist/Globals.h"
#include "Geist/Engine.h"
#include "Geist/Logging.h"
#include "Geist/StateMachine.h"
#include "GumpManager.h"
#include "MainState.h"
#include "RoofMeshes.h"
#include "U7Globals.h"
#include "U7GumpPaperdoll.h"
#include "U7Object.h"
#include "U7Player.h"
#include "WeatherSystem.h"
#include "raymath.h"
#include "rlgl.h"
#include "glad.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#ifdef U7_ENABLE_VR
#if defined(__linux__)
#include <dlfcn.h>
// The few X11/GLX types OpenXR's header needs. The real X headers define names
// (Font, ...) that clash with raylib's.
typedef struct _XDisplay Display;
typedef struct __GLXFBConfigRec* GLXFBConfig;
typedef unsigned long GLXDrawable;
typedef struct __GLXcontextRec* GLXContext;
#define XR_USE_PLATFORM_XLIB
#define XR_USE_GRAPHICS_API_OPENGL
#define XR_NO_PROTOTYPES
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
// OpenXR's structs are filled in after naming only their type.
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#else
#undef U7_ENABLE_VR
#endif
#endif

namespace
{
	// ---- Settings ----------------------------------------------------------

	// Vertical field of view of the panel, and of g_camera with it.
	constexpr float kPanelFov = 45.0f;
	// Wider at the table, so the HUD stays clear of it.
	constexpr float kTablePanelFov = 50.0f;
	constexpr float kPanelDistance = 1.6f; // metres
	// The first-person eye is 3.5 units up; at this scale that is 1.67 m.
	constexpr float kDefaultUnitsPerMetre = 2.1f;
	constexpr float kEyeNear = 0.1f; // game units
	constexpr float kEyeFar = 1000.0f;
	constexpr float kSnapTurn = 30.0f * DEG2RAD;
	// How far the head turns before the panel comes along.
	constexpr float kFollowYaw = 28.0f * DEG2RAD;
	constexpr float kFollowPitch = 16.0f * DEG2RAD;
	constexpr float kMaxPanelPitch = 65.0f * DEG2RAD;

	// The table, in metres. Its middle is this far below and in front of the head
	// at the last recenter, which gives about the original game's viewing angle.
	constexpr float kTableRadius = 0.55f;
	constexpr float kTableDrop = 0.52f;
	constexpr float kTableAhead = 0.78f;
	constexpr float kRimWidth = 0.035f;
	constexpr float kRimHeight = 0.010f;
	constexpr float kTableThickness = 0.05f;
	constexpr float kFloorDrop = 0.75f; // table top to floor
	// How much of the world fits on the table, in tiles from the middle.
	constexpr float kTableNearest = 10.0f;
	constexpr float kTableFarthest = 48.0f;

	// Darkened edges while the view travels: how far from straight ahead stays
	// clear at vr_vignette 0 and 1, and how wide the fade to black is.
	constexpr float kVignetteWidest = 60.0f * DEG2RAD;
	constexpr float kVignetteTightest = 25.0f * DEG2RAD;
	constexpr float kVignetteFade = 14.0f * DEG2RAD;
	constexpr float kVignetteWalk = 2.5f;           // tiles a second for the full effect
	constexpr float kVignetteTurn = 40.0f * DEG2RAD; // and radians a second

	// How close to a thing the tip of a hand has to be to touch it, in metres.
	constexpr float kTouchReach = 0.10f;
	constexpr float kTableTouchReach = 0.018f;
	// How far off (tiles) the laser can fetch a thing into the hand in first person.
	constexpr float kFetchReach = 9.0f;
	// The longest side of a thing carried in first person, in metres. Life size, a
	// bucket held up would hide everything else.
	constexpr float kCarriedSize = 0.24f;

	struct Pose
	{
		Vector3 position{ 0, 0, 0 };          // metres, play space (-Z ahead)
		Quaternion rotation{ 0, 0, 0, 1 };
	};

	struct Eye
	{
		Pose pose;
		float left = -1, right = 1, up = 1, down = -1; // tangents of the view angles
		RenderTexture2D picture{};
	};

	struct Hand
	{
		bool tracked = false;
		Pose aim;
		bool trigger = false;
		bool grip = false;
	};

	struct Controls
	{
		Hand hands[2];           // left, right
		Vector2 move{ 0, 0 };
		Vector2 turn{ 0, 0 };
		bool a = false;
		bool b = false;
		bool x = false;
		bool y = false;
		bool menu = false;
		bool viewToggle = false; // left stick click
		bool recenter = false;   // right stick click
	};

	bool s_requested = false;
	bool s_simulate = false;
	bool s_ready = false;         // headset (or simulation) set up
	bool s_active = false;        // this frame is shown in the headset
	bool s_eyesDrawn = false;     // the world went to the eyes this frame
	bool s_wantFirstPerson = true;
	bool s_tableWanted = true;    // third person as a tabletop, not a flat screen
	bool s_tableShown = false;    // g_camera was set up for the table last frame
	int s_currentEye = -1;
	int s_eyeWidth = 0;
	int s_eyeHeight = 0;
	float s_unitsPerMetre = kDefaultUnitsPerMetre;
	float s_windowFov = 75.0f;    // g_firstPersonFOV outside VR
	// How far to see, in tiles. Shorter than in the window (128): a headset wants
	// at least 72 frames a second, each drawn twice.
	float s_drawRange = 96.0f;
	float s_windowDrawRange = 128.0f;

	Eye s_eyes[2];
	Pose s_head;
	Controls s_controls;
	Controls s_lastControls;
	int s_pointerHand = 1;

	RenderTexture2D s_eyeWorld{};
	RenderTexture2D s_eyeMeshId{};
	RenderTexture2D s_ui{};       // everything drawn in 2D

	// Turn of the play space in the world, and the panel's turn within it
	// (radians about +Y, OpenXR's sense: positive is to the left).
	float s_playYaw = 0.0f;
	float s_panelYaw = 0.0f;
	float s_panelPitch = 0.0f;
	bool s_panelFollowing = false;
	bool s_snapReady = true;

	Vector3 s_tablePlace{ 0, -kTableDrop, -kTableAhead }; // its middle, play space
	float s_tableRadius = kTableRadius;
	bool s_beamOnTable = false;   // the laser touches something on the table...
	Vector3 s_beamEnd{ 0, 0, 0 }; // ...here, in play space
	Shader s_tableShader{};

	float s_vignetteStrength = 0.4f; // vr_vignette: 0 is off, 1 the narrowest view
	float s_vignette = 0.0f;         // how far it has closed now, 0 to 1
	float s_turnSpeed = 0.0f;        // of the room, apart from snap turns; radians a second
	bool s_lastPlaceValid = false;
	Vector3 s_lastPlace{ 0, 0, 0 };  // the Avatar's eye last frame, without the head's own movement
	Shader s_vignetteShader{};

	// What a hand is busy with. It is played to the game as mouse input, a step a
	// frame.
	enum class HandTask
	{
		None,
		Grab,   // button down on the thing, then a move, which starts the game's drag
		Carry,  // the drag, for as long as the grip is held
		LetGo,  // the frame of the drop
		Use     // a double-click (or a click, to choose a target)
	};
	bool s_handsWanted = true;    // vr_hands
	HandTask s_task = HandTask::None;
	int s_taskHand = 0;
	int s_taskStep = 0;
	int s_taskClicks = 0;
	int s_taskObject = -1;        // object id
	bool s_taskFromWindow = false; // grabbed out of an open bag
	bool s_handPicks = false;     // the game's pick is ours this frame...
	int s_handPickId = -1;        // ...and this is it, -1 for nothing
	int s_touched[2] = { -1, -1 }; // object id at each hand's tip
	int s_fetchable[2] = { -1, -1 }; // what each hand points at, if a grip would fetch it
	bool s_triggerTaken[2] = { false, false }; // this press belongs to the hand, not the mouse
	bool s_gripTaken[2] = { false, false };
	bool s_leftSent = false;
	bool s_rightSent = false;
	bool s_steady = false;        // the cursor rests where the trigger was pulled...
	Vector2 s_steadyMouse{ 0, 0 }; // ...here
	Vector3 s_steadyAim{ 0, 0, 0 }; // the way the laser pointed then, in play space
	double s_steadyTime = 0.0;    // when the trigger last was down
	double s_steadyPressed = 0.0; // when it was pulled
	bool s_atPack = false;        // the carrying hand is over the shoulder
	float s_pulse[2] = { 0, 0 };  // vibration to send, 0 to 1

	Vector3 s_headOffset{ 0, 0, 0 };        // for this frame, game units
	Vector3 s_appliedHeadOffset{ 0, 0, 0 }; // what g_camera carries now
	bool s_smoothEyeValid = false;
	float s_smoothEyeY = 0.0f;

	double s_lastFrameTime = 0.0;
	float s_dt = 0.0f;
	double s_statStart = 0.0;
	double s_statEyeSeconds = 0.0;
	int s_statFrames = 0;

	// ---- Catching the game's 2D drawing -------------------------------------

	// raylib binds framebuffer 0 for the window. While the game draws for the
	// headset, that is sent to s_ui instead, for every state without exception.
	unsigned int s_windowFramebuffer = 0;
	PFNGLBINDFRAMEBUFFERPROC s_realBindFramebuffer = nullptr;
	PFNGLBLENDFUNCPROC s_realBlendFunc = nullptr;

	void APIENTRY HookedBindFramebuffer(GLenum target, GLuint framebuffer)
	{
		s_realBindFramebuffer(target, framebuffer == 0 ? s_windowFramebuffer : framebuffer);
	}

	// Ordinary alpha blending squares the alpha it writes. Nobody sees that in a
	// window, but the panel is see-through and needs its real coverage.
	void APIENTRY HookedBlendFunc(GLenum source, GLenum destination)
	{
		if (source == GL_SRC_ALPHA && destination == GL_ONE_MINUS_SRC_ALPHA)
			glBlendFuncSeparate(source, destination, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
		else
			s_realBlendFunc(source, destination);
	}

	void InstallDrawHooks()
	{
		if (s_realBindFramebuffer)
			return;
		s_realBindFramebuffer = glad_glBindFramebuffer;
		s_realBlendFunc = glad_glBlendFunc;
		glad_glBindFramebuffer = HookedBindFramebuffer;
		glad_glBlendFunc = HookedBlendFunc;
		rlDrawRenderBatchActive();
		glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
	}

	void RemoveDrawHooks()
	{
		if (!s_realBindFramebuffer)
			return;
		s_windowFramebuffer = 0;
		glad_glBindFramebuffer = s_realBindFramebuffer;
		glad_glBlendFunc = s_realBlendFunc;
		s_realBindFramebuffer = nullptr;
		s_realBlendFunc = nullptr;
	}

	void CopyPicture(unsigned int from, int fromW, int fromH, unsigned int to, int toW, int toH)
	{
		glBindFramebuffer(GL_READ_FRAMEBUFFER, from);
		glBindFramebuffer(GL_DRAW_FRAMEBUFFER, to);
		glBlitFramebuffer(0, 0, fromW, fromH, 0, 0, toW, toH, GL_COLOR_BUFFER_BIT, GL_LINEAR);
		glBindFramebuffer(GL_FRAMEBUFFER, 0);
	}

	// ---- Directions ----------------------------------------------------------

	bool PlayerViewState();

	float WrapAngle(float angle)
	{
		while (angle > PI)
			angle -= 2 * PI;
		while (angle < -PI)
			angle += 2 * PI;
		return angle;
	}

	Quaternion YawPitch(float yaw, float pitch)
	{
		return QuaternionMultiply(QuaternionFromAxisAngle({ 0, 1, 0 }, yaw),
			QuaternionFromAxisAngle({ 1, 0, 0 }, pitch));
	}

	// The game's yaw runs from +X towards +Z; OpenXR's turns about +Y from -Z.
	float GameYaw(float vrYaw)
	{
		return -vrYaw - PI / 2;
	}

	// Third person, shown as a miniature on the table.
	bool TableShown()
	{
		return s_active && s_tableWanted && !g_firstPersonEnabled && g_Player && g_Player->GetAvatarObject()
			&& PlayerViewState();
	}

	// Tiles from the middle of the table to its rim: the ordinary zoom.
	float TableTiles()
	{
		return Clamp(g_cameraDistance, kTableNearest, kTableFarthest);
	}

	// Game units to a metre: life size in first person, tiny on the table.
	float Scale()
	{
		return TableShown() ? TableTiles() / s_tableRadius : s_unitsPerMetre;
	}

	// The near plane, in game units: things on the table need it farther out, or
	// their depths run together.
	float EyeNear()
	{
		return TableShown() ? 0.02f * Scale() : kEyeNear;
	}

	Quaternion PlayRotation()
	{
		return QuaternionFromAxisAngle({ 0, 1, 0 }, s_playYaw);
	}

	Vector3 PlayToWorldDirection(Vector3 v)
	{
		return Vector3RotateByQuaternion(v, PlayRotation());
	}

	Vector3 PlayToWorld(Vector3 metres)
	{
		if (TableShown())
		{
			// The ground under the camera's target lies at the middle of the table.
			const Vector3 middle = { g_camera.target.x, 0.0f, g_camera.target.z };
			return Vector3Add(middle, PlayToWorldDirection(
				Vector3Scale(Vector3Subtract(metres, s_tablePlace), Scale())));
		}
		// Where the seat is in the world: g_camera without the head's own movement.
		const Vector3 seat = Vector3Subtract(g_camera.position, s_headOffset);
		return Vector3Add(seat, PlayToWorldDirection(Vector3Scale(metres, s_unitsPerMetre)));
	}

	// The way back, for the table only.
	Vector3 TableToPlay(Vector3 world)
	{
		const Vector3 middle = { g_camera.target.x, 0.0f, g_camera.target.z };
		const Vector3 offset = Vector3RotateByQuaternion(Vector3Subtract(world, middle),
			QuaternionInvert(PlayRotation()));
		return Vector3Add(s_tablePlace, Vector3Scale(offset, 1.0f / Scale()));
	}

	float WindowAspect()
	{
		return float(GetScreenWidth()) / float(std::max(1, GetScreenHeight()));
	}

	// At the table the panel comes closer, to float between the player and it.
	float PanelDistance()
	{
		if (!TableShown())
			return kPanelDistance;
		return Clamp(0.8f * Vector3Distance(TableToPlay(g_camera.target), s_head.position), 0.45f, kPanelDistance);
	}

	float PanelHeight()
	{
		return 2.0f * PanelDistance() * tanf((TableShown() ? kTablePanelFov : kPanelFov) * 0.5f * DEG2RAD);
	}

	// The view from the head to the middle of the table, in play space. "Up" turns
	// from the ceiling to away-from-the-seat as the player leans over the top,
	// where the ceiling is no direction at all.
	void TableLook(Vector3& ahead, Vector3& up)
	{
		ahead = Vector3Normalize(Vector3Subtract(TableToPlay(g_camera.target), s_head.position));
		float over = Clamp((-ahead.y - 0.75f) / 0.2f, 0.0f, 1.0f);
		over = over * over * (3.0f - 2.0f * over);
		up = Vector3Normalize(Vector3Lerp({ 0, 1, 0 }, { 0, 0, -1 }, over));
	}

	Pose PanelPose()
	{
		Pose pose;
		if (TableShown())
		{
			// Exactly what g_camera sees, so picking and labels line up.
			Vector3 ahead, up;
			TableLook(ahead, up);
			const Vector3 right = Vector3Normalize(Vector3CrossProduct(ahead, up));
			up = Vector3CrossProduct(right, ahead);
			Matrix turn = MatrixIdentity();
			turn.m0 = right.x;
			turn.m1 = right.y;
			turn.m2 = right.z;
			turn.m4 = up.x;
			turn.m5 = up.y;
			turn.m6 = up.z;
			turn.m8 = -ahead.x;
			turn.m9 = -ahead.y;
			turn.m10 = -ahead.z;
			pose.rotation = QuaternionFromMatrix(turn);
			pose.position = Vector3Add(s_head.position, Vector3Scale(ahead, PanelDistance()));
			return pose;
		}
		pose.rotation = YawPitch(s_panelYaw, s_panelPitch);
		pose.position = Vector3Add(s_head.position,
			Vector3RotateByQuaternion({ 0, 0, -kPanelDistance }, pose.rotation));
		return pose;
	}

	bool PointerOnPanel(const Pose& aim, Vector2& mouse, Vector3& hit)
	{
		const Pose panel = PanelPose();
		const Quaternion inverse = QuaternionInvert(panel.rotation);
		const Vector3 origin = Vector3RotateByQuaternion(Vector3Subtract(aim.position, panel.position), inverse);
		const Vector3 direction = Vector3RotateByQuaternion(
			Vector3RotateByQuaternion({ 0, 0, -1 }, aim.rotation), inverse);
		if (direction.z > -0.01f || origin.z < 0.0f)
			return false;
		const float t = -origin.z / direction.z;
		const float height = PanelHeight();
		const float u = (origin.x + direction.x * t) / (height * WindowAspect()) + 0.5f;
		const float v = 0.5f - (origin.y + direction.y * t) / height;
		if (u < 0.0f || u >= 1.0f || v < 0.0f || v >= 1.0f)
			return false;
		mouse = { u * GetScreenWidth(), v * GetScreenHeight() };
		hit = Vector3Add(aim.position,
			Vector3Scale(Vector3RotateByQuaternion({ 0, 0, -1 }, aim.rotation), t));
		return true;
	}

	// Where the laser meets the miniature world: the nearest thing on the table, or
	// the ground. False when it passes the table by.
	bool PointerOnTable(const Pose& aim, Vector3& worldHit)
	{
		Ray ray;
		ray.position = PlayToWorld(aim.position);
		ray.direction = PlayToWorldDirection(Vector3RotateByQuaternion({ 0, 0, -1 }, aim.rotation));
		const float tiles = TableTiles();
		auto onTable = [&](Vector3 point)
		{
			return Vector2Distance({ point.x, point.z }, { g_camera.target.x, g_camera.target.z }) < tiles;
		};

		float nearest = 1e9f;
		if (ray.direction.y < -0.01f)
		{
			const float t = -ray.position.y / ray.direction.y;
			if (t > 0.0f && onTable(Vector3Add(ray.position, Vector3Scale(ray.direction, t))))
				nearest = t;
		}
		for (const U7Object* object : g_sortedVisibleObjects)
		{
			if (!object || !object->m_Visible || !object->m_ShouldDraw
				|| object->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_EGG)
				continue;
			const RayCollision hit = GetRayCollisionBox(ray, object->m_boundingBox);
			if (hit.hit && hit.distance > 0.0f && hit.distance < nearest && onTable(hit.point))
				nearest = hit.distance;
		}
		if (nearest > 1e8f)
			return false;
		worldHit = Vector3Add(ray.position, Vector3Scale(ray.direction, nearest));
		return true;
	}

	// Is there a window or a piece of the HUD at this spot on the panel? The mouse
	// must already be there.
	bool InterfaceUnderMouse(Vector2 mouse)
	{
		if (g_StateMachine->GetCurrentState() != STATE_MAINSTATE || !g_mainState || !g_gumpManager)
			return true;
		if (g_gumpManager->IsAnyGumpBeingDragged())
			return true;
		const Vector2 spot = { floorf(mouse.x / g_DrawScale), floorf(mouse.y / g_DrawScale) };
		for (const auto& gump : g_gumpManager->m_GumpList)
		{
			if (gump && !gump->GetIsDead() && CheckCollisionPointRec(spot, gump->m_gui.GetBounds())
				&& gump->IsMouseOverSolidPixel(spot))
				return true;
		}
		g_mainState->CalculateMouseOverUI();
		return g_mouseOverUI;
	}

	// ---- Controllers played as keyboard and mouse ----------------------------

	// raylib's automation events set its key and button state directly. The
	// numbers are its AutomationEventType, which raylib.h doesn't expose.
	enum
	{
		kEventKeyUp = 1,
		kEventKeyDown = 2,
		kEventMouseUp = 5,
		kEventMouseDown = 6,
		kEventMousePosition = 7
	};

	void SendInput(unsigned int type, int a, int b = 0)
	{
		AutomationEvent event{};
		event.type = type;
		event.params[0] = a;
		event.params[1] = b;
		PlayAutomationEvent(event);
	}

	// Only changes are sent, so the real keyboard keeps working alongside.
	void SendKey(int key, bool down, bool wasDown)
	{
		if (down != wasDown)
			SendInput(down ? kEventKeyDown : kEventKeyUp, key);
	}

	void SendButton(int button, bool down, bool wasDown)
	{
		if (down != wasDown)
			SendInput(down ? kEventMouseDown : kEventMouseUp, button);
	}

	// ---- Hands -----------------------------------------------------------------

	Vector3 HandTip(int hand)
	{
		return PlayToWorld(s_controls.hands[hand].aim.position);
	}

	bool HandsCanWork()
	{
		return s_handsWanted && s_active && g_allowInput && g_mainState && g_gumpManager
			&& g_StateMachine->GetCurrentState() == STATE_MAINSTATE && VR::ImmersiveView()
			&& !g_gumpManager->IsAnyGumpBeingDragged();
	}

	bool IsPerson(const U7Object* object)
	{
		return (object->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC
			|| object->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_MONSTER) && !object->IsDeathStatus();
	}

	// Things a hand can do something with. Walls and other scenery don't count, or
	// the hand would always be touching something.
	bool Touchable(U7Object* object)
	{
		if (!object || object->GetIsDead() || object->m_isContained || !object->m_Visible || !object->m_ShouldDraw
			|| !object->m_shapeData || !object->m_objectData
			|| object->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_EGG)
			return false;
		if (g_firstPersonEnabled && g_Player && object == g_Player->GetAvatarObject())
			return false;
		if (CanDragInWorld(object) || IsPerson(object) || object->m_objectData->m_isDoor)
			return true;
		return object->m_UnitType != U7Object::UnitTypes::UNIT_TYPE_STATIC
			&& (object->m_isContainer || object->m_shapeData->m_luaScript != "default");
	}

	float DistanceToBox(Vector3 point, const BoundingBox& box)
	{
		return Vector3Distance(point, Vector3Clamp(point, box.min, box.max));
	}

	// The nearest thing at the tip of this hand. Where several overlap (a cup on a
	// table), the smallest.
	int TouchedBy(int hand)
	{
		if (!s_controls.hands[hand].tracked)
			return -1;
		const bool table = TableShown();
		const Vector3 tip = HandTip(hand);
		if (table && Vector2Distance({ tip.x, tip.z }, { g_camera.target.x, g_camera.target.z }) > TableTiles())
			return -1;
		const float reach = (table ? kTableTouchReach : kTouchReach) * Scale();
		int best = -1;
		float bestDistance = reach;
		float bestSize = 1e9f;
		for (U7Object* object : g_sortedVisibleObjects)
		{
			if (!object)
				continue;
			const float distance = DistanceToBox(tip, object->m_boundingBox);
			if (distance > reach || distance > bestDistance + 0.01f || !Touchable(object))
				continue;
			const float size = Vector3Length(Vector3Subtract(object->m_boundingBox.max, object->m_boundingBox.min));
			if (distance > bestDistance - 0.01f && size >= bestSize)
				continue;
			best = object->m_ID;
			bestDistance = distance;
			bestSize = size;
		}
		return best;
	}

	// Behind the head and near the shoulders: where a backpack is.
	bool HandAtPack(int hand)
	{
		if (!s_controls.hands[hand].tracked)
			return false;
		const Vector3 ahead = Vector3RotateByQuaternion({ 0, 0, -1 }, s_head.rotation);
		const Vector3 level = Vector3Normalize({ ahead.x, 0.0f, ahead.z });
		const Vector3 offset = Vector3Subtract(s_controls.hands[hand].aim.position, s_head.position);
		return Vector3DotProduct(offset, level) < -0.03f && offset.y > -0.38f && offset.y < 0.30f;
	}

	U7Object* AvatarBackpack()
	{
		const auto avatar = g_NPCData.find(0);
		if (avatar == g_NPCData.end() || !avatar->second)
			return nullptr;
		const int id = avatar->second->GetEquippedItem(EquipmentSlot::SLOT_BACKPACK);
		return id >= 0 ? GetObjectFromID(id) : nullptr;
	}

	// An open bag, or the equipment figure, where this hand points on the panel.
	bool WindowAtHand(int hand, Vector2& mouse)
	{
		Vector3 hit;
		if (!s_controls.hands[hand].tracked || !PointerOnPanel(s_controls.hands[hand].aim, mouse, hit))
			return false;
		const Vector2 spot = { floorf(mouse.x / g_DrawScale), floorf(mouse.y / g_DrawScale) };
		for (const auto& gump : g_gumpManager->m_GumpList)
		{
			if (gump && !gump->GetIsDead() && CheckCollisionPointRec(spot, gump->m_gui.GetBounds())
				&& gump->IsMouseOverSolidPixel(spot))
				return true;
		}
		GumpPaperdoll* figure = g_mainState->GetStatsPanelPaperdoll();
		return figure && figure->IsMouseOverSolidPixel(spot);
	}

	// Out of the window, where nothing is under the mouse.
	void ParkMouse(int step)
	{
		SendInput(kEventMousePosition, -4000 - step * 400, -4000);
	}

	void Pulse(int hand, float strength)
	{
		s_pulse[hand] = fmaxf(s_pulse[hand], strength);
	}

	void StartTask(HandTask task, int hand, int object)
	{
		s_task = task;
		s_taskHand = hand;
		s_taskObject = object;
		s_taskStep = 0;
		s_taskFromWindow = false;
		Pulse(hand, 0.5f);
		Log(std::string("VR: ") + (hand ? "right" : "left") + " hand "
			+ (task == HandTask::Use ? "uses " : "takes ") + std::to_string(object)
			+ (object >= 0 && object == s_touched[hand] ? " by touch" : " from afar"));
	}

	// The loose thing this hand points straight at, if nothing is in front of it.
	// Works off the panel too, such as at the floor by the player's feet.
	int LooseThingAhead(int hand)
	{
		const Pose& aim = s_controls.hands[hand].aim;
		const Ray ray = { PlayToWorld(aim.position),
			PlayToWorldDirection(Vector3RotateByQuaternion({ 0, 0, -1 }, aim.rotation)) };
		const bool table = TableShown();
		const U7Object* avatar = g_Player ? g_Player->GetAvatarObject() : nullptr;
		const U7Object* first = nullptr;
		float nearest = table ? 1e9f : kFetchReach;
		for (const U7Object* object : g_sortedVisibleObjects)
		{
			if (!object || !object->m_Visible || !object->m_ShouldDraw || object->m_isContained
				|| object->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_EGG || (!table && object == avatar))
				continue;
			const RayCollision hit = GetRayCollisionBox(ray, object->m_boundingBox);
			if (!hit.hit || hit.distance < 0.0f || hit.distance >= nearest)
				continue;
			if (table && Vector2Distance({ hit.point.x, hit.point.z },
				{ g_camera.target.x, g_camera.target.z }) > TableTiles())
				continue;
			nearest = hit.distance;
			first = object;
		}
		return CanDragInWorld(first) ? first->m_ID : -1;
	}

	// Looks at what the hands touch and which buttons went down, and starts tasks.
	void StartHandTasks()
	{
		s_fetchable[0] = s_fetchable[1] = -1;
		const bool able = HandsCanWork();
		for (int hand = 0; hand < 2; ++hand)
		{
			const int before = s_touched[hand];
			s_touched[hand] = able && s_task == HandTask::None ? TouchedBy(hand) : -1;
			if (s_touched[hand] >= 0 && s_touched[hand] != before)
				Pulse(hand, 0.2f);
		}
		if (!able || s_task != HandTask::None)
			return;

		// The mouse still is where the laser put it last frame, so over the panel the
		// game's own pick, exact to the pixel, is what the laser touches.
		const bool overWindow = g_gumpManager->m_isMouseOverGump;
		const U7Object* pointed = g_objectUnderMousePointer;
		for (int hand = 0; hand < 2; ++hand)
		{
			Vector2 mouse;
			if (!s_controls.hands[hand].tracked || s_touched[hand] >= 0 || WindowAtHand(hand, mouse))
				continue;
			if (hand == s_pointerHand && pointed && !overWindow && !g_mouseOverUI && CanDragInWorld(pointed)
				&& (TableShown() || Vector3Distance(pointed->m_centerPoint, PlayToWorld(s_head.position)) < kFetchReach))
				s_fetchable[hand] = pointed->m_ID;
			else
				s_fetchable[hand] = LooseThingAhead(hand);
		}

		for (int hand = 0; hand < 2 && s_task == HandTask::None; ++hand)
		{
			const Hand& now = s_controls.hands[hand];
			const bool triggered = now.trigger && !s_lastControls.hands[hand].trigger;
			const bool gripped = now.grip && !s_lastControls.hands[hand].grip;
			if (!triggered && !gripped)
				continue;
			Vector2 mouse;
			const bool atWindow = WindowAtHand(hand, mouse);
			const U7Object* touched = s_touched[hand] >= 0 && !atWindow ? GetObjectFromID(s_touched[hand]) : nullptr;

			if (gripped && HandAtPack(hand))
			{
				// Reaching over the shoulder opens the backpack.
				s_gripTaken[hand] = true;
				if (const U7Object* pack = AvatarBackpack())
				{
					Pulse(hand, 0.5f);
					g_mainState->OpenGump(pack->m_ID);
				}
			}
			else if (gripped && touched && CanDragInWorld(touched))
			{
				s_gripTaken[hand] = true;
				StartTask(HandTask::Grab, hand, touched->m_ID);
			}
			else if (touched && (triggered || !IsPerson(touched)))
			{
				(triggered ? s_triggerTaken : s_gripTaken)[hand] = true;
				StartTask(HandTask::Use, hand, touched->m_ID);
				s_taskClicks = g_mainState->m_objectSelectionMode || g_mainState->IsCombatOrdersPaused() ? 1 : 2;
			}
			else if (gripped && hand == s_pointerHand && atWindow && overWindow && pointed)
			{
				s_gripTaken[hand] = true;
				StartTask(HandTask::Grab, hand, pointed->m_ID);
				s_taskFromWindow = true;
			}
			else if (gripped && s_fetchable[hand] >= 0)
			{
				s_gripTaken[hand] = true;
				StartTask(HandTask::Grab, hand, s_fetchable[hand]);
			}
		}
	}

	// Plays the running task to the game. Returns whether the left button is down.
	bool PlayHandTask()
	{
		const int step = s_taskStep++;
		const bool gone = GetObjectFromID(s_taskObject) == nullptr;
		s_handPicks = true;
		s_handPickId = s_taskObject;

		switch (s_task)
		{
			case HandTask::Use:
				ParkMouse(0);
				if (gone || step >= s_taskClicks * 2)
				{
					s_task = HandTask::None;
					s_handPicks = false;
					return false;
				}
				return step % 2 == 0;

			case HandTask::Grab:
				if (step == 0 && s_taskFromWindow)
				{
					// Press on the item in the bag; the mouse is already there.
					s_handPicks = false;
					return true;
				}
				ParkMouse(step);
				if (g_gumpManager->m_draggingObject && g_gumpManager->m_draggedObjectId == s_taskObject)
				{
					s_task = HandTask::Carry;
					s_atPack = false;
					s_handPickId = -1;
					Pulse(s_taskHand, 0.8f);
					return true;
				}
				if (gone || step > 4)
				{
					// The game wouldn't have it.
					s_task = HandTask::LetGo;
					s_handPickId = -1;
					return false;
				}
				return true;

			case HandTask::Carry:
			{
				s_handPickId = -1;
				// Put away with a key, or the game took it.
				const bool carrying = !gone && g_gumpManager->m_draggingObject;
				Vector2 mouse;
				if (carrying && WindowAtHand(s_taskHand, mouse))
				{
					// Over an open bag the mouse takes part, so it drops in there.
					SendInput(kEventMousePosition, int(mouse.x), int(mouse.y));
					s_handPicks = false;
				}
				else
				{
					ParkMouse(0);
					const bool wasAtPack = s_atPack;
					s_atPack = HandAtPack(s_taskHand);
					if (s_atPack && !wasAtPack)
						Pulse(s_taskHand, 0.6f);
					const U7Object* avatar = g_Player ? g_Player->GetAvatarObject() : nullptr;
					if (s_atPack && avatar)
						s_handPickId = avatar->m_ID;
					else if (carrying)
					{
						// Handing it to a companion.
						const Vector3 tip = HandTip(s_taskHand);
						for (const U7Object* object : g_sortedVisibleObjects)
						{
							if (object && object->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC && object != avatar
								&& g_Player->NPCIDInParty(object->m_NPCID)
								&& CheckCollisionBoxSphere(object->m_boundingBox, tip, 0.05f))
								s_handPickId = object->m_ID;
						}
					}
				}
				if (carrying && HandsCanWork() && s_controls.hands[s_taskHand].grip)
					return true;
				Pulse(s_taskHand, 0.4f);
				s_task = HandTask::LetGo;
				return false;
			}

			case HandTask::LetGo:
				// One frame with nothing under the mouse, or letting go would also count
				// as a click on what was just put down.
				ParkMouse(0);
				s_handPickId = -1;
				s_task = HandTask::None;
				return false;

			case HandTask::None:
				break;
		}
		return false;
	}

	// A hand in the air never is quite still, and the game takes a few pixels of
	// movement with the button down for a drag. So the cursor rests where the trigger
	// was pulled, through a double-click too, until the laser clearly turns away.
	void SteadyMouse(const Hand& pointer, bool pointing, Vector2& mouse)
	{
		constexpr float kSteadyAngle = 1.2f * DEG2RAD;
		// Held longer than a click, it is a drag, which may be a short one.
		constexpr float kHeldAngle = 0.4f * DEG2RAD;
		constexpr double kClick = 0.25;
		constexpr double kDoubleClick = 0.35; // as in the engine's InputSystem
		if (!pointing)
		{
			s_steady = false;
			return;
		}
		const double time = GetTime();
		const Vector3 aim = Vector3RotateByQuaternion({ 0, 0, -1 }, pointer.aim.rotation);
		const bool held = pointer.trigger && time - s_steadyPressed > kClick;
		if (s_steady && (Vector3Angle(aim, s_steadyAim) > (held ? kHeldAngle : kSteadyAngle)
			|| (!pointer.trigger && time - s_steadyTime > kDoubleClick)))
			s_steady = false;
		const bool pressed = pointer.trigger && !s_lastControls.hands[s_pointerHand].trigger;
		if (pressed)
			s_steadyPressed = time;
		if (!s_steady && pressed)
		{
			s_steady = true;
			s_steadyMouse = mouse;
			s_steadyAim = aim;
		}
		if (!s_steady)
			return;
		if (pointer.trigger)
			s_steadyTime = time;
		mouse = s_steadyMouse;
	}

	void PlayControls()
	{
		const Controls& now = s_controls;
		const Controls& last = s_lastControls;

		for (int hand = 0; hand < 2; ++hand)
		{
			if (now.hands[hand].trigger && !last.hands[hand].trigger)
				s_pointerHand = hand;
		}
		StartHandTasks();
		s_handPicks = false;
		bool handButton = false;
		const bool handsBusy = s_task != HandTask::None;
		if (handsBusy)
			handButton = PlayHandTask();

		Hand pointer = now.hands[s_pointerHand];
		if (handsBusy)
			pointer.tracked = false; // the mouse is the hand's for now
		Vector2 mouse;
		Vector3 hit;
		const bool onPanel = pointer.tracked && PointerOnPanel(pointer.aim, mouse, hit);
		bool pointing = onPanel;

		// At the table the laser touches the things themselves, unless a window is in
		// the way. The cursor goes where the player sees that spot.
		s_beamOnTable = false;
		Vector3 worldHit;
		if (TableShown() && pointer.tracked && !(onPanel && InterfaceUnderMouse(mouse))
			&& PointerOnTable(pointer.aim, worldHit))
		{
			mouse = GetWorldToScreen(worldHit, g_camera);
			if (mouse.x >= 0 && mouse.y >= 0 && mouse.x < GetScreenWidth() && mouse.y < GetScreenHeight())
			{
				pointing = true;
				s_beamOnTable = true;
				s_beamEnd = TableToPlay(worldHit);
			}
			else if (onPanel)
				PointerOnPanel(pointer.aim, mouse, hit);
		}

		SteadyMouse(pointer, pointing, mouse);
		if (pointing)
			SendInput(kEventMousePosition, int(mouse.x), int(mouse.y));

		// A press the hand made use of doesn't click as well, until it is let go.
		bool left = handButton;
		bool right = false;
		for (int hand = 0; hand < 2; ++hand)
		{
			if (handsBusy && now.hands[hand].trigger)
				s_triggerTaken[hand] = true;
			if (handsBusy && now.hands[hand].grip)
				s_gripTaken[hand] = true;
			s_triggerTaken[hand] = s_triggerTaken[hand] && now.hands[hand].trigger;
			s_gripTaken[hand] = s_gripTaken[hand] && now.hands[hand].grip;
			left = left || (now.hands[hand].trigger && !s_triggerTaken[hand]);
			right = right || (now.hands[hand].grip && !s_gripTaken[hand]);
		}
		SendButton(MOUSE_BUTTON_LEFT, left, s_leftSent);
		SendButton(MOUSE_BUTTON_RIGHT, right, s_rightSent);
		s_leftSent = left;
		s_rightSent = right;

		constexpr float kStick = 0.45f;
		SendKey(KEY_W, now.move.y > kStick, last.move.y > kStick);
		SendKey(KEY_S, now.move.y < -kStick, last.move.y < -kStick);
		SendKey(KEY_D, now.move.x > kStick, last.move.x > kStick);
		SendKey(KEY_A, now.move.x < -kStick, last.move.x < -kStick);
		SendKey(KEY_SPACE, now.a, last.a);
		SendKey(KEY_ESCAPE, now.b || now.menu, last.b || last.menu);
		SendKey(KEY_B, now.x, last.x);
		SendKey(KEY_C, now.y, last.y);

		s_lastControls = now;
	}

	void ReleaseControls()
	{
		s_controls = Controls{};
		PlayControls();
	}

	// ---- Per-frame head, panel and camera ------------------------------------

	// States whose first-person picture is the player's own view. The Patreon
	// shows and the title run their own cameras.
	bool PlayerViewState()
	{
		if (!g_StateMachine)
			return false;
		const int state = g_StateMachine->GetCurrentState();
		return state != STATE_TITLESTATE && state != STATE_LOADINGSTATE
			&& state != STATE_SHAPEEDITORSTATE && state != STATE_PATREONVILLAGESTATE
			&& state != STATE_PATREONPARADESTATE && state != STATE_INITIALSETUPSTATE;
	}

	void ChooseView()
	{
		if (g_StateMachine->GetCurrentState() != STATE_MAINSTATE || !g_allowInput)
			return;

		const bool ctrlP = IsKeyDown(KEY_LEFT_CONTROL) && IsKeyPressed(KEY_P);
		const bool stick = s_controls.viewToggle && !s_lastControls.viewToggle;
		if (ctrlP)
		{
			// CameraInput does the switch itself this frame.
			s_wantFirstPerson = !g_firstPersonEnabled;
			return;
		}
		if (stick)
			s_wantFirstPerson = !g_firstPersonEnabled;

		U7Object* avatar = g_Player ? g_Player->GetAvatarObject() : nullptr;
		if (s_wantFirstPerson && !g_firstPersonEnabled && avatar && IsCameraLockedToAvatar())
		{
			g_firstPersonEnabled = true;
			if (Vector3Length(avatar->m_Direction) >= 0.0001f)
				g_firstPersonYaw = atan2f(avatar->m_Direction.z, avatar->m_Direction.x);
			// The mouse is a pointer on the panel; looking around is the head's job.
			g_firstPersonMouseLookMode = false;
			SetFirstPersonMouseLook(false);
			s_smoothEyeValid = false;
			CameraUpdate(true);
		}
		else if (!s_wantFirstPerson && stick && g_firstPersonEnabled)
		{
			g_firstPersonEnabled = false;
			CameraUpdate(true);
		}
	}

	void FollowHead()
	{
		const Vector3 ahead = Vector3RotateByQuaternion({ 0, 0, -1 }, s_head.rotation);
		const float headPitch = asinf(Clamp(ahead.y, -1.0f, 1.0f));
		const float headYaw = atan2f(-ahead.x, -ahead.z);

		// Hold still while something is being dragged or pressed.
		if (IsMouseButtonDown(MOUSE_BUTTON_LEFT) && s_task == HandTask::None)
			return;

		const float yawOff = WrapAngle(headYaw - s_panelYaw);
		const float pitchOff = Clamp(headPitch, -kMaxPanelPitch, kMaxPanelPitch) - s_panelPitch;
		const bool walking = Vector2Length(s_controls.move) > 0.45f;
		if (fabsf(yawOff) > kFollowYaw || fabsf(pitchOff) > kFollowPitch || walking)
			s_panelFollowing = true;
		if (!s_panelFollowing)
			return;

		const float step = 1.0f - expf(-5.0f * s_dt);
		s_panelYaw = WrapAngle(s_panelYaw + yawOff * step);
		// Walking goes where the player looks, but needn't tip the panel.
		if (!walking || fabsf(pitchOff) > kFollowPitch)
			s_panelPitch += pitchOff * step;
		if (fabsf(yawOff) < 0.04f && fabsf(pitchOff) < 0.04f)
			s_panelFollowing = false;
	}

	// The right stick spins the table and brings the world closer.
	void TurnTable()
	{
		const Vector2 stick = s_controls.turn;
		if (g_allowInput)
		{
			constexpr float kDeadZone = 0.25f;
			if (fabsf(stick.x) > kDeadZone && fabsf(stick.x) > fabsf(stick.y))
			{
				g_cameraRotation -= stick.x * 1.8f * s_dt;
				g_autoRotate = false;
				g_CameraMoved = true;
			}
			else if (fabsf(stick.y) > kDeadZone)
			{
				g_cameraDistance = Clamp(TableTiles() * expf(-stick.y * 1.1f * s_dt), kTableNearest, kTableFarthest);
				g_CameraMoved = true;
			}
		}
		// The seat is on the side the third-person camera looks from, so W, A, S and
		// D (and the left stick) walk the way they point.
		s_playYaw = WrapAngle(g_cameraRotation + PI / 4);
		s_panelYaw = 0.0f;
		s_panelPitch = 0.0f;
		VR::AimTableCamera();
	}

	void UpdateRig()
	{
		s_turnSpeed = 0.0f;
		if (TableShown())
		{
			TurnTable();
			return;
		}
		const bool immersive = VR::ImmersiveView();
		g_firstPersonFOV = immersive ? kPanelFov : s_windowFov;
		g_firstPersonDrawRange = s_drawRange;

		if (immersive)
		{
			if (fabsf(s_controls.turn.x) < 0.3f)
				s_snapReady = true;
			else if (s_snapReady && fabsf(s_controls.turn.x) > 0.7f)
			{
				g_firstPersonYaw += s_controls.turn.x > 0 ? kSnapTurn : -kSnapTurn;
				s_snapReady = false;
			}
			// Whatever turned the view since last frame (keys, stick, a script)
			// turns the whole room; the head's own turning is left alone.
			const float before = s_playYaw;
			s_playYaw = WrapAngle(GameYaw(g_firstPersonYaw) - s_panelYaw);
			// A jump, like a snap turn, is over at once and needs no darkening.
			const float turned = fabsf(WrapAngle(s_playYaw - before));
			if (s_dt > 0.0f && turned < kSnapTurn * 0.7f)
				s_turnSpeed = turned / s_dt;
		}

		FollowHead();

		if (immersive)
		{
			g_firstPersonYaw = GameYaw(s_playYaw + s_panelYaw);
			while (g_firstPersonYaw < 0.0f)
				g_firstPersonYaw += 2 * PI;
			while (g_firstPersonYaw >= 2 * PI)
				g_firstPersonYaw -= 2 * PI;
			g_firstPersonPitch = s_panelPitch;
		}
	}

	// Closes the dark edges while the game moves or turns the player, and opens
	// them again after. The player's own head and steps don't count.
	void UpdateVignette(Vector3 place)
	{
		float wanted = 0.0f;
		const float moved = Vector2Distance({ place.x, place.z }, { s_lastPlace.x, s_lastPlace.z });
		// Anything over a few tiles in one frame is a teleport.
		if (s_lastPlaceValid && s_dt > 0.0f && moved < 3.0f)
			wanted = moved / s_dt / kVignetteWalk;
		wanted = Clamp(fmaxf(wanted, s_turnSpeed / kVignetteTurn), 0.0f, 1.0f);
		s_lastPlace = place;
		s_lastPlaceValid = true;
		// In quickly, out gently: it should be there before the motion is felt.
		const float speed = wanted > s_vignette ? 9.0f : 3.5f;
		s_vignette += (wanted - s_vignette) * (1.0f - expf(-speed * s_dt));
	}

	// Points g_camera through the panel, for states that don't call CameraUpdate.
	void AimCamera()
	{
		VR::UndoHeadOffset();
		if (TableShown())
		{
			VR::AimTableCamera();
			s_lastPlaceValid = false;
			s_vignette = 0.0f;
			return;
		}
		UpdateVignette(g_camera.position);

		// Steps and kerbs lift the Avatar in one frame. Ease the eye up instead.
		const float eyeY = g_camera.position.y;
		if (!s_smoothEyeValid || fabsf(eyeY - s_smoothEyeY) > 3.0f)
			s_smoothEyeY = eyeY;
		else
			s_smoothEyeY += (eyeY - s_smoothEyeY) * (1.0f - expf(-12.0f * s_dt));
		s_smoothEyeValid = true;

		s_headOffset = PlayToWorldDirection(Vector3Scale(s_head.position, s_unitsPerMetre));
		const float stepEase = s_smoothEyeY - eyeY;
		g_camera.position.y += stepEase;

		const float cp = cosf(g_firstPersonPitch);
		const Vector3 forward = { cosf(g_firstPersonYaw) * cp, sinf(g_firstPersonPitch), sinf(g_firstPersonYaw) * cp };
		g_camera.target = Vector3Add(g_camera.position, Vector3Scale(forward, 10.0f));
		g_camera.up = { 0, 1, 0 };
		g_camera.fovy = kPanelFov;
		VR::ApplyHeadOffset();
		// Undone with the head offset, so the easing can't build up.
		s_appliedHeadOffset.y += stepEase;
	}

	// Hands the ordinary third-person camera back.
	void LeaveTable()
	{
		if (!s_tableShown)
			return;
		s_tableShown = false;
		const float nearest = g_Engine->m_EngineConfig.GetNumber("camera_close_limit");
		const float farthest = g_Engine->m_EngineConfig.GetNumber("camera_far_limit");
		if (farthest > nearest)
			g_cameraDistance = Clamp(g_cameraDistance, nearest, farthest);
		CameraUpdate(true);
	}

	// The headset stopped showing the game: back to playing in the window.
	void LeaveHeadset()
	{
		VR::UndoHeadOffset();
		LeaveTable();
		g_firstPersonFOV = s_windowFov;
		g_firstPersonDrawRange = s_windowDrawRange;
		ReleaseControls();
	}

	// A render texture whose depth can be read in a shader (raylib's can't).
	RenderTexture2D LoadTargetWithDepth(int width, int height)
	{
		RenderTexture2D target{};
		target.id = rlLoadFramebuffer(width, height);
		target.texture.id = rlLoadTexture(nullptr, width, height, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, 1);
		target.texture.width = width;
		target.texture.height = height;
		target.texture.format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
		target.texture.mipmaps = 1;
		target.depth = target.texture;
		glGenTextures(1, &target.depth.id);
		glBindTexture(GL_TEXTURE_2D, target.depth.id);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, width, height, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, nullptr);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		glBindTexture(GL_TEXTURE_2D, 0);
		rlFramebufferAttach(target.id, target.texture.id, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_TEXTURE2D, 0);
		rlFramebufferAttach(target.id, target.depth.id, RL_ATTACHMENT_DEPTH, RL_ATTACHMENT_TEXTURE2D, 0);
		rlFramebufferComplete(target.id);
		rlDisableFramebuffer();
		return target;
	}

	void MakeEyeTargets()
	{
		// The outline pass copies one's depth to the other, so they must match.
		s_eyeWorld = LoadTargetWithDepth(s_eyeWidth, s_eyeHeight);
		s_eyeMeshId = LoadTargetWithDepth(s_eyeWidth, s_eyeHeight);
		SetTextureFilter(s_eyeWorld.texture, TEXTURE_FILTER_BILINEAR);
		SetTextureFilter(s_eyeMeshId.texture, TEXTURE_FILTER_POINT);
		for (Eye& eye : s_eyes)
		{
			eye.picture = LoadRenderTexture(s_eyeWidth, s_eyeHeight);
			SetTextureFilter(eye.picture.texture, TEXTURE_FILTER_BILINEAR);
		}
	}

	// The panel's texture is the window's size, which the Options screen can change.
	bool MatchUiSize()
	{
		const int width = GetRenderWidth();
		const int height = GetRenderHeight();
		if (s_ui.id != 0 && s_ui.texture.width == width && s_ui.texture.height == height)
			return false;
		if (s_ui.id != 0)
			UnloadRenderTexture(s_ui);
		s_ui = LoadRenderTexture(width, height);
		SetTextureFilter(s_ui.texture, TEXTURE_FILTER_BILINEAR);
		return true;
	}

	// Controllers as short rods, and a thin beam from the pointing one.
	// A box around what a hand touches, and around what a grip would fetch.
	void DrawTouched()
	{
		for (const int id : { s_touched[0], s_touched[1] })
		{
			if (const U7Object* object = id >= 0 ? GetObjectFromID(id) : nullptr)
				DrawBoundingBox(object->m_boundingBox, GOLD);
		}
		for (const int id : { s_fetchable[0], s_fetchable[1] })
		{
			if (const U7Object* object = id >= 0 ? GetObjectFromID(id) : nullptr)
				DrawBoundingBox(object->m_boundingBox, Color{ 255, 230, 150, 160 });
		}
	}

	// Draws the carried thing in the hand. For the game it stays out of the world
	// until it is let go, so everything about it is put back afterwards.
	void DrawCarried()
	{
		U7Object* object = s_task == HandTask::Carry ? GetObjectFromID(s_taskObject) : nullptr;
		if (!object || !object->m_objectData || !s_controls.hands[s_taskHand].tracked)
			return;
		const Vector3 position = object->m_Pos;
		const BoundingBox box = object->m_boundingBox;
		const Vector3 center = object->m_centerPoint;
		const Vector3 terrainCenter = object->m_terrainCenterPoint;
		const bool contained = object->m_isContained;
		const bool visible = object->m_Visible;
		const bool shouldDraw = object->m_ShouldDraw;

		const Pose& aim = s_controls.hands[s_taskHand].aim;
		const Vector3 at = PlayToWorld(Vector3Add(aim.position,
			Vector3RotateByQuaternion({ 0, 0, -0.03f }, aim.rotation)));
		const Vector3 size = { fmaxf(1.0f, object->m_objectData->m_width),
			fmaxf(0.1f, object->m_objectData->m_height), fmaxf(1.0f, object->m_objectData->m_depth) };
		// Its place is the south-east tile of its footprint; the middle goes in the hand.
		object->m_Pos = { at.x - 1.0f + size.x * 0.5f, at.y - size.y * 0.5f, at.z - 1.0f + size.z * 0.5f };
		object->m_boundingBox = { Vector3Subtract(at, Vector3Scale(size, 0.5f)),
			Vector3Add(at, Vector3Scale(size, 0.5f)) };
		object->m_centerPoint = at;
		object->m_terrainCenterPoint = { at.x, object->m_Pos.y, at.z };
		object->m_isContained = false;
		object->m_Visible = true;
		object->m_ShouldDraw = true;

		const float longest = fmaxf(size.x, fmaxf(size.y, size.z));
		const float shrink = TableShown() ? 1.0f : fminf(1.0f, kCarriedSize * Scale() / longest);
		rlPushMatrix();
		rlTranslatef(at.x, at.y, at.z);
		rlScalef(shrink, shrink, shrink);
		rlTranslatef(-at.x, -at.y, -at.z);
		object->Draw();
		rlPopMatrix();

		object->m_Pos = position;
		object->m_boundingBox = box;
		object->m_centerPoint = center;
		object->m_terrainCenterPoint = terrainCenter;
		object->m_isContained = contained;
		object->m_Visible = visible;
		object->m_ShouldDraw = shouldDraw;
	}

	void DrawHands()
	{
		const float scale = Scale();
		DrawTouched();
		for (int i = 0; i < 2; ++i)
		{
			const Hand& hand = s_controls.hands[i];
			if (!hand.tracked)
				continue;
			const Vector3 ahead = Vector3RotateByQuaternion({ 0, 0, -1 }, hand.aim.rotation);
			const Vector3 tip = hand.aim.position;
			const Vector3 back = Vector3Subtract(tip, Vector3Scale(ahead, 0.11f));
			DrawCylinderEx(PlayToWorld(back), PlayToWorld(tip), 0.016f * scale,
				0.010f * scale, 8, Color{ 120, 90, 55, 255 });
			// Off the panel there is no laser; show what a grip would fetch instead.
			Vector2 mouse;
			Vector3 hit;
			const bool onPanel = PointerOnPanel(hand.aim, mouse, hit);
			const Color beam = { 255, 230, 150, 255 };
			const U7Object* fetchable = s_fetchable[i] >= 0 ? GetObjectFromID(s_fetchable[i]) : nullptr;
			if (fetchable && (i != s_pointerHand || !(onPanel || s_beamOnTable)))
			{
				const BoundingBox& box = fetchable->m_boundingBox;
				DrawCylinderEx(PlayToWorld(tip), Vector3Scale(Vector3Add(box.min, box.max), 0.5f),
					0.0010f * scale, 0.0010f * scale, 4, beam);
			}
			if (i != s_pointerHand || (s_task != HandTask::None && s_handPicks))
				continue;
			if (s_beamOnTable)
			{
				DrawCylinderEx(PlayToWorld(tip), PlayToWorld(s_beamEnd), 0.0010f * scale, 0.0010f * scale, 4, beam);
				DrawSphereEx(PlayToWorld(s_beamEnd), 0.0035f * scale, 6, 8, beam);
			}
			else if (onPanel)
				DrawCylinderEx(PlayToWorld(tip), PlayToWorld(hit), 0.0015f * scale, 0.0015f * scale, 4, beam);
		}
	}

	// The current eye's matrices, with the eye at this place in the world.
	void EyeMatrices(Vector3 position, Matrix& view, Matrix& projection)
	{
		const Eye& eye = s_eyes[s_currentEye];

		// Headset lenses sit off center, so each side has its own angle.
		const float width = eye.right - eye.left;
		const float height = eye.up - eye.down;
		const float near = EyeNear();
		projection = Matrix{};
		projection.m0 = 2.0f / width;
		projection.m8 = (eye.right + eye.left) / width;
		projection.m5 = 2.0f / height;
		projection.m9 = (eye.up + eye.down) / height;
		projection.m10 = -(kEyeFar + near) / (kEyeFar - near);
		projection.m14 = -2.0f * kEyeFar * near / (kEyeFar - near);
		projection.m11 = -1.0f;

		const Quaternion rotation = QuaternionMultiply(PlayRotation(), eye.pose.rotation);
		const Vector3 right = Vector3RotateByQuaternion({ 1, 0, 0 }, rotation);
		const Vector3 up = Vector3RotateByQuaternion({ 0, 1, 0 }, rotation);
		const Vector3 back = Vector3RotateByQuaternion({ 0, 0, 1 }, rotation);
		view = {
			right.x, right.y, right.z, -Vector3DotProduct(right, position),
			up.x, up.y, up.z, -Vector3DotProduct(up, position),
			back.x, back.y, back.z, -Vector3DotProduct(back, position),
			0, 0, 0, 1 };
	}

	// ---- The table -------------------------------------------------------------

	// Leaves out what isn't on the table while the world is drawn, so nothing past
	// the near rim hides what is on it. Measured from the middle of the table: the
	// world's own coordinates are too large for the shader's precision.
	void ClipWorldToTable()
	{
		const Vector3 middle = { g_camera.target.x, 0.0f, g_camera.target.z };
		Matrix view, projection;
		EyeMatrices(Vector3Subtract(PlayToWorld(s_eyes[s_currentEye].pose.position), middle), view, projection);
		SetTableClip(TableTiles(), MatrixInvert(MatrixMultiply(view, projection)), float(s_eyeWidth), float(s_eyeHeight));
	}

	// Paints a dim room around the table, over whatever the clipping left (the
	// ground doesn't have it). Works from the eye's finished depth: every pixel knows where in the world it is.
	const char* kTableShader = R"(#version 330
in vec2 fragTexCoord;
in vec4 fragColor;
uniform sampler2D texture0;   // the world's depth, for this eye
uniform vec4 view;            // tangents of the view angles: left, right, down, up
uniform vec3 eye;             // from the middle of the table, in tiles
uniform vec3 right;
uniform vec3 up;
uniform vec3 ahead;
uniform vec4 table;           // radius, floor height (tiles); near and far plane
out vec4 finalColor;

void main()
{
	ivec2 size = textureSize(texture0, 0);
	vec2 at = gl_FragCoord.xy / vec2(size);
	vec3 ray = right * mix(view.x, view.y, at.x) + up * mix(view.z, view.w, at.y) + ahead;

	float depth = texelFetch(texture0, ivec2(gl_FragCoord.xy), 0).r;
	float distance = 2.0 * table.z * table.w / (table.w + table.z - (depth * 2.0 - 1.0) * (table.w - table.z));
	vec3 place = eye + ray * distance;
	if (depth < 1.0 && length(place.xz) < table.x)
	{
		// On the table: keep the picture, and its depth for the rim.
		finalColor = vec4(0.0);
		gl_FragDepth = depth;
		return;
	}

	gl_FragDepth = 1.0;
	vec3 look = normalize(ray);
	vec3 room = mix(vec3(0.050, 0.040, 0.036), vec3(0.022, 0.024, 0.040), smoothstep(-0.2, 0.7, look.y));
	if (look.y < -0.001)
	{
		// Lamplight on the floor under the table, and a round rug.
		vec3 floorAt = eye + look * ((table.y - eye.y) / look.y);
		float r = length(floorAt.xz) / table.x;
		vec3 wood = vec3(0.150, 0.100, 0.066);
		float rug = 1.0 - smoothstep(2.58, 2.60, r);
		float band = smoothstep(2.28, 2.30, r) * (1.0 - smoothstep(2.44, 2.46, r));
		wood = mix(wood, mix(vec3(0.170, 0.040, 0.045), vec3(0.260, 0.180, 0.070), band), rug);
		room = mix(room, wood, exp(-r * r * 0.10));
	}
	finalColor = vec4(room, 1.0);
}
)";

	// Fullscreen, into the eye's picture. Leaves it the depth of what it kept.
	void CutWorldToTable()
	{
		if (s_tableShader.id == 0)
			s_tableShader = LoadShaderFromMemory(nullptr, kTableShader);
		const Eye& eye = s_eyes[s_currentEye];
		const Quaternion rotation = QuaternionMultiply(PlayRotation(), eye.pose.rotation);
		const Vector3 middle = { g_camera.target.x, 0.0f, g_camera.target.z };
		const Vector3 from = Vector3Subtract(PlayToWorld(eye.pose.position), middle);
		const Vector3 right = Vector3RotateByQuaternion({ 1, 0, 0 }, rotation);
		const Vector3 up = Vector3RotateByQuaternion({ 0, 1, 0 }, rotation);
		const Vector3 ahead = Vector3RotateByQuaternion({ 0, 0, -1 }, rotation);
		const float view[4] = { eye.left, eye.right, eye.down, eye.up };
		const float table[4] = { TableTiles(), -kFloorDrop * Scale(), EyeNear(), kEyeFar };
		auto set = [](const char* name, const void* value, int type)
		{
			SetShaderValue(s_tableShader, GetShaderLocation(s_tableShader, name), value, type);
		};
		set("view", view, SHADER_UNIFORM_VEC4);
		set("eye", &from, SHADER_UNIFORM_VEC3);
		set("right", &right, SHADER_UNIFORM_VEC3);
		set("up", &up, SHADER_UNIFORM_VEC3);
		set("ahead", &ahead, SHADER_UNIFORM_VEC3);
		set("table", table, SHADER_UNIFORM_VEC4);

		rlDrawRenderBatchActive();
		rlEnableDepthTest();
		glDepthFunc(GL_ALWAYS);
		BeginShaderMode(s_tableShader);
		DrawTexturePro(s_eyeWorld.depth, { 0, 0, float(s_eyeWidth), float(s_eyeHeight) },
			{ 0, 0, float(s_eyeWidth), float(s_eyeHeight) }, { 0, 0 }, 0, WHITE);
		EndShaderMode();
		rlDrawRenderBatchActive();
		glDepthFunc(GL_LEQUAL);
		rlDisableDepthTest();
	}

	// The wooden rim, edge and foot, turned around the middle of the table.
	void DrawTable()
	{
		struct Ring
		{
			float radius, height; // metres, from the middle of the table top
			Color color;          // of the band from here to the next ring
		};
		const float outer = s_tableRadius + kRimWidth;
		const Ring rings[] = {
			{ s_tableRadius, -0.004f, { 70, 44, 26, 255 } },
			{ s_tableRadius, kRimHeight, { 134, 88, 50, 255 } },
			{ s_tableRadius + kRimWidth * 0.8f, kRimHeight, { 156, 106, 62, 255 } },
			{ outer, kRimHeight * 0.5f, { 104, 66, 38, 255 } },
			{ outer, -kTableThickness, { 40, 25, 16, 255 } },
			{ 0.09f, -kTableThickness - 0.03f, { 62, 40, 24, 255 } },
			{ 0.06f, -kFloorDrop * 0.6f, { 52, 33, 20, 255 } },
			{ 0.24f, -kFloorDrop, { 0, 0, 0, 0 } } };
		constexpr int kSides = 96;

		rlDrawRenderBatchActive();
		// Both sides show. Put back whatever the game had: it draws without culling.
		const bool culling = glIsEnabled(GL_CULL_FACE);
		rlDisableBackfaceCulling();
		rlBegin(RL_QUADS);
		for (size_t band = 0; band + 1 < sizeof(rings) / sizeof(rings[0]); ++band)
		{
			for (int i = 0; i < kSides; ++i)
			{
				const float angles[2] = { 2 * PI * i / kSides, 2 * PI * (i + 1) / kSides };
				auto corner = [&](const Ring& ring, float angle)
				{
					// Lit from behind the player's left shoulder.
					const float light = 0.82f + 0.18f * cosf(angle - 0.7f * PI);
					const Color& c = rings[band].color;
					rlColor4ub((unsigned char)(c.r * light), (unsigned char)(c.g * light),
						(unsigned char)(c.b * light), 255);
					const Vector3 at = PlayToWorld(Vector3Add(s_tablePlace,
						{ cosf(angle) * ring.radius, ring.height, sinf(angle) * ring.radius }));
					rlVertex3f(at.x, at.y, at.z);
				};
				corner(rings[band], angles[0]);
				corner(rings[band], angles[1]);
				corner(rings[band + 1], angles[1]);
				corner(rings[band + 1], angles[0]);
			}
		}
		rlEnd();
		rlDrawRenderBatchActive();
		if (culling)
			rlEnableBackfaceCulling();
	}

	// ---- Darkened edges -------------------------------------------------------

	const char* kVignetteShader = R"(#version 330
in vec2 fragTexCoord;
in vec4 fragColor;
uniform sampler2D texture0;
uniform vec4 view;    // tangents of the view angles: left, right, down, up
uniform vec2 size;    // of the picture, in pixels
uniform vec3 ahead;   // where the head points, seen from this eye
uniform vec2 edge;    // angles where the dark begins and is complete
out vec4 finalColor;

void main()
{
	vec2 at = gl_FragCoord.xy / size;
	vec3 ray = normalize(vec3(mix(view.x, view.y, at.x), mix(view.z, view.w, at.y), -1.0));
	float angle = acos(clamp(dot(ray, ahead), -1.0, 1.0));
	finalColor = vec4(0.0, 0.0, 0.0, smoothstep(edge.x, edge.y, angle));
}
)";

	// Over the world, under the hands and the panel. Measured as an angle from
	// where the head points, so the edge sits in the same place for both eyes.
	void DrawVignette()
	{
		if (s_vignetteStrength <= 0.0f || s_vignette < 0.01f)
			return;
		if (s_vignetteShader.id == 0)
			s_vignetteShader = LoadShaderFromMemory(nullptr, kVignetteShader);
		const Eye& eye = s_eyes[s_currentEye];
		const float view[4] = { eye.left, eye.right, eye.down, eye.up };
		const float size[2] = { float(s_eyeWidth), float(s_eyeHeight) };
		const Vector3 ahead = Vector3RotateByQuaternion({ 0, 0, -1 },
			QuaternionMultiply(QuaternionInvert(eye.pose.rotation), s_head.rotation));
		// Starts outside the lenses' view, so it slides in from the rim.
		const float open = 80.0f * DEG2RAD;
		const float clear = Lerp(open, Lerp(kVignetteWidest, kVignetteTightest, s_vignetteStrength), s_vignette);
		const float edge[2] = { clear, clear + kVignetteFade };
		auto set = [](const char* name, const void* value, int type)
		{
			SetShaderValue(s_vignetteShader, GetShaderLocation(s_vignetteShader, name), value, type);
		};
		set("view", view, SHADER_UNIFORM_VEC4);
		set("size", size, SHADER_UNIFORM_VEC2);
		set("ahead", &ahead, SHADER_UNIFORM_VEC3);
		set("edge", edge, SHADER_UNIFORM_VEC2);
		BeginShaderMode(s_vignetteShader);
		DrawRectangle(0, 0, s_eyeWidth, s_eyeHeight, WHITE);
		EndShaderMode();
	}

	// ---- Simulation: no headset, both eyes side by side in the window ----------

	void ReadSimulatedHead()
	{
		// Degrees and metres from the environment, for scripted tests.
		auto number = [](const char* name, float fallback)
		{
			const char* text = getenv(name);
			return text ? float(atof(text)) : fallback;
		};
		const float yaw = number("U7_VR_SIM_YAW", 0.0f) * DEG2RAD;
		const float pitch = number("U7_VR_SIM_PITCH", 0.0f) * DEG2RAD;
		s_head.position = { number("U7_VR_SIM_X", 0.0f), number("U7_VR_SIM_Y", 0.0f), number("U7_VR_SIM_Z", 0.0f) };
		s_head.rotation = YawPitch(yaw, pitch);
		for (int i = 0; i < 2; ++i)
		{
			Eye& eye = s_eyes[i];
			eye.pose.rotation = s_head.rotation;
			eye.pose.position = Vector3Add(s_head.position,
				Vector3RotateByQuaternion({ i == 0 ? -0.032f : 0.032f, 0, 0 }, s_head.rotation));
			// About what a Quest or Index shows: wider outwards than towards the nose.
			eye.left = i == 0 ? -1.25f : -0.95f;
			eye.right = i == 0 ? 0.95f : 1.25f;
			eye.up = 1.05f;
			eye.down = -1.15f;
		}
	}

	// Puts the panel into an eye's picture, as the headset's compositor does: for
	// the simulation, and for the window's copy of the left eye.
	void DrawPanelIntoEye(int eye, bool seeThrough)
	{
		const Pose panel = PanelPose();
		const float h = PanelHeight() * 0.5f;
		const float w = h * WindowAspect();
		auto corner = [&](float x, float y)
		{
			return PlayToWorld(Vector3Add(panel.position, Vector3RotateByQuaternion({ x, y, 0 }, panel.rotation)));
		};
		const Vector3 corners[4] = { corner(-w, -h), corner(w, -h), corner(w, h), corner(-w, h) };
		const float uv[4][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };

		s_currentEye = eye;
		BeginTextureMode(s_eyes[eye].picture);
		if (!seeThrough)
			ClearBackground(BLACK);
		BeginMode3D(g_camera);
		VR::ApplyEyeMatrices();
		rlDisableDepthTest();
		rlSetBlendMode(seeThrough ? BLEND_ALPHA_PREMULTIPLY : BLEND_ALPHA);
		rlSetTexture(s_ui.texture.id);
		rlBegin(RL_QUADS);
		rlColor4ub(255, 255, 255, 255);
		for (int i = 0; i < 4; ++i)
		{
			rlTexCoord2f(uv[i][0], uv[i][1]);
			rlVertex3f(corners[i].x, corners[i].y, corners[i].z);
		}
		rlEnd();
		rlSetTexture(0);
		rlDrawRenderBatchActive();
		rlSetBlendMode(BLEND_ALPHA);
		EndMode3D();
		EndTextureMode();
		s_currentEye = -1;
	}

	void DrawPicture(const RenderTexture2D& picture, Rectangle to)
	{
		DrawTexturePro(picture.texture,
			{ 0, 0, float(picture.texture.width), -float(picture.texture.height) }, to, { 0, 0 }, 0, WHITE);
	}

	// The window shows what the player sees.
	void DrawWindow()
	{
		const float width = float(GetScreenWidth());
		const float height = float(GetScreenHeight());
		ClearBackground(BLACK);
		if (s_simulate)
		{
			const float eyeW = std::min(width * 0.5f, height * s_eyeWidth / s_eyeHeight);
			const float eyeH = eyeW * s_eyeHeight / s_eyeWidth;
			const float top = (height - eyeH) * 0.5f;
			DrawPicture(s_eyes[0].picture, { width * 0.5f - eyeW, top, eyeW, eyeH });
			DrawPicture(s_eyes[1].picture, { width * 0.5f, top, eyeW, eyeH });
			return;
		}
		if (s_eyesDrawn)
		{
			// Fill the window with the middle of the left eye.
			const float scale = std::max(width / s_eyeWidth, height / s_eyeHeight);
			const float w = s_eyeWidth * scale;
			const float h = s_eyeHeight * scale;
			DrawPicture(s_eyes[0].picture, { (width - w) * 0.5f, (height - h) * 0.5f, w, h });
			return;
		}
		rlDrawRenderBatchActive();
		rlSetBlendMode(BLEND_ALPHA_PREMULTIPLY);
		DrawPicture(s_ui, { 0, 0, width, height });
		rlDrawRenderBatchActive();
		rlSetBlendMode(BLEND_ALPHA);
	}

	// Wall-clock seconds, for the timing lines in the log.
	double ClockSeconds()
	{
		return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
	}

	// First person keeps everything around the player ready to draw, whichever way
	// they face. Each object is drawn several times a frame in VR, so leave out
	// what neither eye can see.
	std::vector<U7Object*> ObjectsInView()
	{
		// One view that holds both eyes': the widest angles, from a little behind.
		const Quaternion rotation = QuaternionMultiply(PlayRotation(), s_head.rotation);
		const Vector3 right = Vector3RotateByQuaternion({ 1, 0, 0 }, rotation);
		const Vector3 up = Vector3RotateByQuaternion({ 0, 1, 0 }, rotation);
		const Vector3 ahead = Vector3RotateByQuaternion({ 0, 0, -1 }, rotation);
		const Vector3 from = Vector3Subtract(PlayToWorld(s_head.position),
			Vector3Scale(ahead, 0.1f * Scale()));
		const float left = std::max(-s_eyes[0].left, -s_eyes[1].left);
		const float rightward = std::max(s_eyes[0].right, s_eyes[1].right);
		const float upward = std::max(s_eyes[0].up, s_eyes[1].up);
		const float downward = std::max(-s_eyes[0].down, -s_eyes[1].down);
		// Inward normals of the four sides, and room for art outside its box.
		const Vector3 sides[4] = {
			Vector3Normalize(Vector3Add(right, Vector3Scale(ahead, left))),
			Vector3Normalize(Vector3Add(Vector3Negate(right), Vector3Scale(ahead, rightward))),
			Vector3Normalize(Vector3Add(Vector3Negate(up), Vector3Scale(ahead, upward))),
			Vector3Normalize(Vector3Add(up, Vector3Scale(ahead, downward))) };
		constexpr float kMargin = 4.0f;
		const bool table = TableShown();
		const float tableTiles = TableTiles();

		std::vector<U7Object*> seen;
		seen.reserve(g_sortedVisibleObjects.size() / 2);
		for (U7Object* object : g_sortedVisibleObjects)
		{
			if (!object)
				continue;
			// Off the table. What stands across the rim is trimmed later.
			if (table && Vector2Distance({ object->m_centerPoint.x, object->m_centerPoint.z },
				{ g_camera.target.x, g_camera.target.z }) > tableTiles)
				continue;
			const Vector3 middle = Vector3Scale(Vector3Add(object->m_boundingBox.min, object->m_boundingBox.max), 0.5f);
			const float radius = Vector3Distance(object->m_boundingBox.min, object->m_boundingBox.max) * 0.5f + kMargin;
			const Vector3 offset = Vector3Subtract(middle, from);
			bool inside = true;
			for (const Vector3& side : sides)
				inside = inside && Vector3DotProduct(offset, side) > -radius;
			// Roof tiles stand for a whole roof (RoofMeshes), so they always stay.
			if (inside || RoofMeshes::OwnsTile(object))
				seen.push_back(object);
		}
		return seen;
	}

	void CountFrame()
	{
		++s_statFrames;
		const double now = ClockSeconds();
		if (now - s_statStart < 5.0)
			return;
		char line[160];
		snprintf(line, sizeof(line), "VR: %.1f fps, %.2f ms of it drawing both eyes",
			s_statFrames / (now - s_statStart), 1000.0 * s_statEyeSeconds / s_statFrames);
		Log(line);
		s_statStart = now;
		s_statEyeSeconds = 0.0;
		s_statFrames = 0;
	}
}

#ifdef U7_ENABLE_VR
// ---- OpenXR ------------------------------------------------------------------

namespace
{
	// The loader is opened at run time, so the game still starts on machines
	// without OpenXR.
	#define XR_FUNCTIONS(X) \
		X(xrAcquireSwapchainImage) X(xrApplyHapticFeedback) X(xrAttachSessionActionSets) X(xrBeginFrame) X(xrBeginSession) \
		X(xrCreateAction) X(xrCreateActionSet) X(xrCreateActionSpace) X(xrCreateReferenceSpace) \
		X(xrCreateSession) X(xrCreateSwapchain) X(xrDestroyInstance) X(xrDestroySession) \
		X(xrDestroySpace) X(xrDestroySwapchain) X(xrEndFrame) X(xrEndSession) \
		X(xrEnumerateSwapchainFormats) X(xrEnumerateSwapchainImages) X(xrEnumerateViewConfigurationViews) \
		X(xrGetActionStateBoolean) X(xrGetActionStateFloat) X(xrGetActionStateVector2f) \
		X(xrGetOpenGLGraphicsRequirementsKHR) X(xrGetSystem) X(xrGetSystemProperties) X(xrLocateSpace) \
		X(xrLocateViews) X(xrPollEvent) X(xrReleaseSwapchainImage) X(xrRequestExitSession) X(xrResultToString) \
		X(xrStringToPath) X(xrSuggestInteractionProfileBindings) X(xrSyncActions) \
		X(xrWaitFrame) X(xrWaitSwapchainImage)

	#define XR_DECLARE(name) PFN_##name name = nullptr;
	XR_FUNCTIONS(XR_DECLARE)
	#undef XR_DECLARE

	struct Swapchain
	{
		XrSwapchain handle = XR_NULL_HANDLE;
		int width = 0;
		int height = 0;
		std::vector<unsigned int> textures;
		unsigned int framebuffer = 0;
	};

	XrInstance s_instance = XR_NULL_HANDLE;
	XrSystemId s_system = XR_NULL_SYSTEM_ID;
	XrSession s_session = XR_NULL_HANDLE;
	XrSpace s_localSpace = XR_NULL_HANDLE; // as the runtime set it up
	XrSpace s_playSpace = XR_NULL_HANDLE;  // centered on the player's head
	XrSpace s_headSpace = XR_NULL_HANDLE;
	bool s_sessionRunning = false;
	bool s_sessionFocused = false;
	bool s_frameOpen = false;
	bool s_centered = false;
	int64_t s_colorFormat = 0;
	XrTime s_displayTime = 0;
	XrView s_views[2];
	Swapchain s_eyeChains[2];
	Swapchain s_uiChain;

	XrActionSet s_actions = XR_NULL_HANDLE;
	XrPath s_handPaths[2];
	XrAction s_aimAction, s_triggerAction, s_gripAction, s_moveAction, s_turnAction;
	XrAction s_aAction, s_bAction, s_xAction, s_yAction, s_menuAction, s_viewAction, s_recenterAction, s_hapticAction;
	XrSpace s_aimSpaces[2];

	bool Check(XrResult result, const char* what)
	{
		if (XR_SUCCEEDED(result))
			return true;
		char name[XR_MAX_RESULT_STRING_SIZE] = "";
		if (s_instance != XR_NULL_HANDLE && xrResultToString)
			xrResultToString(s_instance, result, name);
		Log(std::string("VR: ") + what + " failed: " + name + " (" + std::to_string(int(result)) + ")");
		return false;
	}

	Pose FromXr(const XrPosef& pose)
	{
		return { { pose.position.x, pose.position.y, pose.position.z },
			{ pose.orientation.x, pose.orientation.y, pose.orientation.z, pose.orientation.w } };
	}

	XrPosef ToXr(const Pose& pose)
	{
		XrPosef out;
		out.position = { pose.position.x, pose.position.y, pose.position.z };
		out.orientation = { pose.rotation.x, pose.rotation.y, pose.rotation.z, pose.rotation.w };
		return out;
	}

	// The OpenGL context, as OpenXR wants it handed over. Some runtimes also
	// leave another context current after a call, so it is put back when needed.
	struct GlxContext
	{
		void* library = nullptr;
		Display* display = nullptr;
		GLXDrawable drawable = 0;
		GLXContext context = nullptr;
		GLXFBConfig config = nullptr;
		uint32_t visual = 0;
		GLXContext (*getCurrentContext)() = nullptr;
		int (*makeCurrent)(Display*, GLXDrawable, GLXContext) = nullptr;
	};
	GlxContext s_glx;

	bool FindGlContext()
	{
		s_glx.library = dlopen("libGL.so.1", RTLD_NOW);
		if (!s_glx.library)
			return false;
		auto getDisplay = reinterpret_cast<Display* (*)()>(dlsym(s_glx.library, "glXGetCurrentDisplay"));
		auto getDrawable = reinterpret_cast<GLXDrawable (*)()>(dlsym(s_glx.library, "glXGetCurrentDrawable"));
		auto queryContext = reinterpret_cast<int (*)(Display*, GLXContext, int, int*)>(dlsym(s_glx.library, "glXQueryContext"));
		auto chooseConfig = reinterpret_cast<GLXFBConfig* (*)(Display*, int, const int*, int*)>(dlsym(s_glx.library, "glXChooseFBConfig"));
		auto getAttribute = reinterpret_cast<int (*)(Display*, GLXFBConfig, int, int*)>(dlsym(s_glx.library, "glXGetFBConfigAttrib"));
		s_glx.getCurrentContext = reinterpret_cast<GLXContext (*)()>(dlsym(s_glx.library, "glXGetCurrentContext"));
		s_glx.makeCurrent = reinterpret_cast<int (*)(Display*, GLXDrawable, GLXContext)>(dlsym(s_glx.library, "glXMakeCurrent"));
		if (!getDisplay || !getDrawable || !queryContext || !chooseConfig || !getAttribute
			|| !s_glx.getCurrentContext || !s_glx.makeCurrent)
			return false;

		s_glx.display = getDisplay();
		s_glx.drawable = getDrawable();
		s_glx.context = s_glx.getCurrentContext();
		if (!s_glx.display || !s_glx.context)
			return false;

		constexpr int kGlxFbConfigId = 0x8013;
		constexpr int kGlxVisualId = 0x800B;
		int configId = 0;
		queryContext(s_glx.display, s_glx.context, kGlxFbConfigId, &configId);
		const int wanted[] = { kGlxFbConfigId, configId, 0 };
		int count = 0;
		// Screen 0: X servers with more than one screen are long gone.
		GLXFBConfig* configs = chooseConfig(s_glx.display, 0, wanted, &count);
		if (!configs || count == 0)
			return false;
		s_glx.config = configs[0];
		int visual = 0;
		getAttribute(s_glx.display, s_glx.config, kGlxVisualId, &visual);
		s_glx.visual = uint32_t(visual);
		return true;
	}

	void KeepGlContext()
	{
		if (s_glx.getCurrentContext() != s_glx.context)
			s_glx.makeCurrent(s_glx.display, s_glx.drawable, s_glx.context);
	}

	bool LoadOpenXr()
	{
		void* library = dlopen("libopenxr_loader.so.1", RTLD_NOW | RTLD_LOCAL);
		if (!library)
			library = dlopen("libopenxr_loader.so", RTLD_NOW | RTLD_LOCAL);
		if (!library)
		{
			Log("VR: the OpenXR loader (libopenxr_loader.so.1) is not installed.");
			return false;
		}
		auto getProc = reinterpret_cast<PFN_xrGetInstanceProcAddr>(dlsym(library, "xrGetInstanceProcAddr"));
		PFN_xrCreateInstance createInstance = nullptr;
		if (!getProc || XR_FAILED(getProc(XR_NULL_HANDLE, "xrCreateInstance",
			reinterpret_cast<PFN_xrVoidFunction*>(&createInstance))))
		{
			Log("VR: the OpenXR loader is not usable.");
			return false;
		}

		const char* extensions[] = { XR_KHR_OPENGL_ENABLE_EXTENSION_NAME };
		XrInstanceCreateInfo info{ XR_TYPE_INSTANCE_CREATE_INFO };
		strcpy(info.applicationInfo.applicationName, "Ultima VII Revisited");
		strcpy(info.applicationInfo.engineName, "Geist");
		info.applicationInfo.applicationVersion = 1;
		info.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 0, 0);
		info.enabledExtensionCount = 1;
		info.enabledExtensionNames = extensions;
		if (!Check(createInstance(&info, &s_instance), "starting OpenXR (is SteamVR running?)"))
			return false;

		bool complete = true;
		#define XR_LOAD(name) \
			if (XR_FAILED(getProc(s_instance, #name, reinterpret_cast<PFN_xrVoidFunction*>(&name)))) \
			{ \
				Log("VR: the runtime has no " #name); \
				complete = false; \
			}
		XR_FUNCTIONS(XR_LOAD)
		#undef XR_LOAD
		return complete;
	}

	XrPath Path(const std::string& text)
	{
		XrPath path = XR_NULL_PATH;
		xrStringToPath(s_instance, text.c_str(), &path);
		return path;
	}

	bool MakeAction(XrAction& action, const char* name, const char* title, XrActionType type, bool bothHands)
	{
		XrActionCreateInfo info{ XR_TYPE_ACTION_CREATE_INFO };
		strcpy(info.actionName, name);
		strcpy(info.localizedActionName, title);
		info.actionType = type;
		if (bothHands)
		{
			info.countSubactionPaths = 2;
			info.subactionPaths = s_handPaths;
		}
		return Check(xrCreateAction(s_actions, &info, &action), name);
	}

	struct Binding
	{
		XrAction action;
		const char* path;
	};

	void Suggest(const char* profile, const std::vector<Binding>& bindings)
	{
		std::vector<XrActionSuggestedBinding> list;
		for (const Binding& binding : bindings)
			list.push_back({ binding.action, Path(binding.path) });
		XrInteractionProfileSuggestedBinding info{ XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING };
		info.interactionProfile = Path(profile);
		info.countSuggestedBindings = uint32_t(list.size());
		info.suggestedBindings = list.data();
		Check(xrSuggestInteractionProfileBindings(s_instance, &info), profile);
	}

	bool MakeActions()
	{
		s_handPaths[0] = Path("/user/hand/left");
		s_handPaths[1] = Path("/user/hand/right");
		XrActionSetCreateInfo info{ XR_TYPE_ACTION_SET_CREATE_INFO };
		strcpy(info.actionSetName, "game");
		strcpy(info.localizedActionSetName, "Game");
		if (!Check(xrCreateActionSet(s_instance, &info, &s_actions), "xrCreateActionSet"))
			return false;

		const XrActionType button = XR_ACTION_TYPE_BOOLEAN_INPUT;
		if (!MakeAction(s_aimAction, "point", "Point", XR_ACTION_TYPE_POSE_INPUT, true)
			|| !MakeAction(s_triggerAction, "select", "Click", XR_ACTION_TYPE_FLOAT_INPUT, true)
			|| !MakeAction(s_gripAction, "right_click", "Right click", XR_ACTION_TYPE_FLOAT_INPUT, true)
			|| !MakeAction(s_moveAction, "walk", "Walk", XR_ACTION_TYPE_VECTOR2F_INPUT, false)
			|| !MakeAction(s_turnAction, "turn", "Turn", XR_ACTION_TYPE_VECTOR2F_INPUT, false)
			|| !MakeAction(s_aAction, "pause", "Pause (Space)", button, false)
			|| !MakeAction(s_bAction, "back", "Back (Esc)", button, false)
			|| !MakeAction(s_xAction, "b_key", "B key", button, false)
			|| !MakeAction(s_yAction, "combat", "Combat (C)", button, false)
			|| !MakeAction(s_menuAction, "menu", "Menu (Esc)", button, false)
			|| !MakeAction(s_viewAction, "view", "First person or tabletop", button, false)
			|| !MakeAction(s_recenterAction, "recenter", "Recenter", button, false)
			|| !MakeAction(s_hapticAction, "touch", "Touch (vibration)", XR_ACTION_TYPE_VIBRATION_OUTPUT, true))
			return false;

		const std::string l = "/user/hand/left/input/";
		const std::string r = "/user/hand/right/input/";
		#define L(x) "/user/hand/left/input/" x
		#define R(x) "/user/hand/right/input/" x
		const Binding leftHaptic = { s_hapticAction, "/user/hand/left/output/haptic" };
		const Binding rightHaptic = { s_hapticAction, "/user/hand/right/output/haptic" };
		const std::vector<Binding> sticks = {
			{ s_aimAction, L("aim/pose") }, { s_aimAction, R("aim/pose") },
			{ s_triggerAction, L("trigger/value") }, { s_triggerAction, R("trigger/value") },
			{ s_moveAction, L("thumbstick") }, { s_turnAction, R("thumbstick") },
			{ s_viewAction, L("thumbstick/click") }, { s_recenterAction, R("thumbstick/click") },
			leftHaptic, rightHaptic };

		std::vector<Binding> touch = sticks;
		touch.insert(touch.end(), {
			{ s_gripAction, L("squeeze/value") }, { s_gripAction, R("squeeze/value") },
			{ s_xAction, L("x/click") }, { s_yAction, L("y/click") },
			{ s_aAction, R("a/click") }, { s_bAction, R("b/click") }, { s_menuAction, L("menu/click") } });
		Suggest("/interaction_profiles/oculus/touch_controller", touch);

		std::vector<Binding> index = sticks;
		index.insert(index.end(), {
			{ s_gripAction, L("squeeze/force") }, { s_gripAction, R("squeeze/force") },
			{ s_xAction, L("a/click") }, { s_yAction, L("b/click") },
			{ s_aAction, R("a/click") }, { s_bAction, R("b/click") } });
		Suggest("/interaction_profiles/valve/index_controller", index);

		std::vector<Binding> mixedReality = sticks;
		mixedReality.insert(mixedReality.end(), {
			{ s_gripAction, L("squeeze/click") }, { s_gripAction, R("squeeze/click") },
			{ s_menuAction, L("menu/click") }, { s_yAction, R("menu/click") } });
		Suggest("/interaction_profiles/microsoft/motion_controller", mixedReality);

		Suggest("/interaction_profiles/htc/vive_controller", {
			{ s_aimAction, L("aim/pose") }, { s_aimAction, R("aim/pose") },
			{ s_triggerAction, L("trigger/value") }, { s_triggerAction, R("trigger/value") },
			{ s_gripAction, L("squeeze/click") }, { s_gripAction, R("squeeze/click") },
			{ s_moveAction, L("trackpad") }, { s_turnAction, R("trackpad") },
			{ s_menuAction, L("menu/click") }, { s_yAction, R("menu/click") }, leftHaptic, rightHaptic });

		Suggest("/interaction_profiles/khr/simple_controller", {
			{ s_aimAction, L("aim/pose") }, { s_aimAction, R("aim/pose") },
			{ s_triggerAction, L("select/click") }, { s_triggerAction, R("select/click") },
			{ s_menuAction, L("menu/click") }, leftHaptic, rightHaptic });
		#undef L
		#undef R

		XrSessionActionSetsAttachInfo attach{ XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO };
		attach.countActionSets = 1;
		attach.actionSets = &s_actions;
		if (!Check(xrAttachSessionActionSets(s_session, &attach), "xrAttachSessionActionSets"))
			return false;
		for (int i = 0; i < 2; ++i)
		{
			XrActionSpaceCreateInfo space{ XR_TYPE_ACTION_SPACE_CREATE_INFO };
			space.action = s_aimAction;
			space.subactionPath = s_handPaths[i];
			space.poseInActionSpace.orientation.w = 1.0f;
			if (!Check(xrCreateActionSpace(s_session, &space, &s_aimSpaces[i]), "xrCreateActionSpace"))
				return false;
		}
		return true;
	}

	XrSpace MakeSpace(XrReferenceSpaceType type, const Pose& pose)
	{
		XrReferenceSpaceCreateInfo info{ XR_TYPE_REFERENCE_SPACE_CREATE_INFO };
		info.referenceSpaceType = type;
		info.poseInReferenceSpace = ToXr(pose);
		XrSpace space = XR_NULL_HANDLE;
		Check(xrCreateReferenceSpace(s_session, &info, &space), "xrCreateReferenceSpace");
		return space;
	}

	bool MakeSwapchain(Swapchain& chain, int width, int height)
	{
		XrSwapchainCreateInfo info{ XR_TYPE_SWAPCHAIN_CREATE_INFO };
		info.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT
			| XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
		info.format = s_colorFormat;
		info.sampleCount = 1;
		info.width = uint32_t(width);
		info.height = uint32_t(height);
		info.faceCount = 1;
		info.arraySize = 1;
		info.mipCount = 1;
		if (!Check(xrCreateSwapchain(s_session, &info, &chain.handle), "xrCreateSwapchain"))
			return false;
		uint32_t count = 0;
		xrEnumerateSwapchainImages(chain.handle, 0, &count, nullptr);
		std::vector<XrSwapchainImageOpenGLKHR> images(count, { XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_KHR });
		if (!Check(xrEnumerateSwapchainImages(chain.handle, count, &count,
			reinterpret_cast<XrSwapchainImageBaseHeader*>(images.data())), "xrEnumerateSwapchainImages"))
			return false;
		KeepGlContext();
		chain.textures.clear();
		for (const XrSwapchainImageOpenGLKHR& image : images)
			chain.textures.push_back(image.image);
		chain.width = width;
		chain.height = height;
		if (chain.framebuffer == 0)
			glGenFramebuffers(1, &chain.framebuffer);
		return true;
	}

	void DropSwapchain(Swapchain& chain)
	{
		if (chain.handle != XR_NULL_HANDLE)
			xrDestroySwapchain(chain.handle);
		if (chain.framebuffer != 0)
			glDeleteFramebuffers(1, &chain.framebuffer);
		chain = Swapchain{};
	}

	bool SendPicture(Swapchain& chain, const RenderTexture2D& picture)
	{
		uint32_t index = 0;
		if (!Check(xrAcquireSwapchainImage(chain.handle, nullptr, &index), "xrAcquireSwapchainImage"))
			return false;
		XrSwapchainImageWaitInfo wait{ XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO };
		wait.timeout = XR_INFINITE_DURATION;
		const bool ready = Check(xrWaitSwapchainImage(chain.handle, &wait), "xrWaitSwapchainImage");
		KeepGlContext();
		if (ready)
		{
			glBindFramebuffer(GL_FRAMEBUFFER, chain.framebuffer);
			glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, chain.textures[index], 0);
			CopyPicture(picture.id, picture.texture.width, picture.texture.height,
				chain.framebuffer, chain.width, chain.height);
		}
		const bool released = Check(xrReleaseSwapchainImage(chain.handle, nullptr), "xrReleaseSwapchainImage");
		KeepGlContext();
		return ready && released;
	}

	bool StartHeadset()
	{
		if (!FindGlContext())
		{
			Log("VR: could not find the game's OpenGL (GLX) context.");
			return false;
		}
		if (!LoadOpenXr())
			return false;

		XrSystemGetInfo systemInfo{ XR_TYPE_SYSTEM_GET_INFO };
		systemInfo.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
		if (!Check(xrGetSystem(s_instance, &systemInfo, &s_system), "finding a headset"))
			return false;
		XrSystemProperties properties{ XR_TYPE_SYSTEM_PROPERTIES };
		if (XR_SUCCEEDED(xrGetSystemProperties(s_instance, s_system, &properties)))
			Log(std::string("VR: headset: ") + properties.systemName);

		XrGraphicsRequirementsOpenGLKHR requirements{ XR_TYPE_GRAPHICS_REQUIREMENTS_OPENGL_KHR };
		if (!Check(xrGetOpenGLGraphicsRequirementsKHR(s_instance, s_system, &requirements), "asking for OpenGL support"))
			return false;

		XrGraphicsBindingOpenGLXlibKHR binding{ XR_TYPE_GRAPHICS_BINDING_OPENGL_XLIB_KHR };
		binding.xDisplay = s_glx.display;
		binding.visualid = s_glx.visual;
		binding.glxFBConfig = s_glx.config;
		binding.glxDrawable = s_glx.drawable;
		binding.glxContext = s_glx.context;
		XrSessionCreateInfo sessionInfo{ XR_TYPE_SESSION_CREATE_INFO };
		sessionInfo.next = &binding;
		sessionInfo.systemId = s_system;
		const bool created = Check(xrCreateSession(s_instance, &sessionInfo, &s_session), "xrCreateSession");
		KeepGlContext();
		if (!created)
			return false;

		s_localSpace = MakeSpace(XR_REFERENCE_SPACE_TYPE_LOCAL, Pose{});
		s_playSpace = MakeSpace(XR_REFERENCE_SPACE_TYPE_LOCAL, Pose{});
		s_headSpace = MakeSpace(XR_REFERENCE_SPACE_TYPE_VIEW, Pose{});
		if (!s_localSpace || !s_playSpace || !s_headSpace || !MakeActions())
			return false;

		// The game's colors are already sRGB-encoded. An sRGB format says so, and
		// with GL_FRAMEBUFFER_SRGB off the copy leaves the numbers alone.
		uint32_t count = 0;
		xrEnumerateSwapchainFormats(s_session, 0, &count, nullptr);
		std::vector<int64_t> formats(count);
		xrEnumerateSwapchainFormats(s_session, count, &count, formats.data());
		for (int64_t wanted : { int64_t(GL_SRGB8_ALPHA8), int64_t(GL_RGBA8) })
		{
			if (s_colorFormat == 0 && std::find(formats.begin(), formats.end(), wanted) != formats.end())
				s_colorFormat = wanted;
		}
		if (s_colorFormat == 0)
		{
			Log("VR: the runtime offers no 8-bit color format.");
			return false;
		}

		XrViewConfigurationView views[2] = { { XR_TYPE_VIEW_CONFIGURATION_VIEW }, { XR_TYPE_VIEW_CONFIGURATION_VIEW } };
		if (!Check(xrEnumerateViewConfigurationViews(s_instance, s_system,
			XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 2, &count, views), "xrEnumerateViewConfigurationViews"))
			return false;
		float scale = 1.0f;
		if (g_Engine->m_EngineConfig.HasNumber("vr_render_scale"))
			scale = Clamp(g_Engine->m_EngineConfig.GetNumber("vr_render_scale"), 0.3f, 2.0f);
		s_eyeWidth = std::min(int(views[0].recommendedImageRectWidth * scale), int(views[0].maxImageRectWidth));
		s_eyeHeight = std::min(int(views[0].recommendedImageRectHeight * scale), int(views[0].maxImageRectHeight));
		for (Swapchain& chain : s_eyeChains)
		{
			if (!MakeSwapchain(chain, s_eyeWidth, s_eyeHeight))
				return false;
		}
		return true;
	}

	void PollEvents()
	{
		XrEventDataBuffer event{ XR_TYPE_EVENT_DATA_BUFFER };
		while (xrPollEvent(s_instance, &event) == XR_SUCCESS)
		{
			if (event.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED)
			{
				const XrSessionState state = reinterpret_cast<XrEventDataSessionStateChanged*>(&event)->state;
				Log("VR: session state " + std::to_string(int(state)));
				s_sessionFocused = state == XR_SESSION_STATE_FOCUSED;
				if (state == XR_SESSION_STATE_READY)
				{
					XrSessionBeginInfo begin{ XR_TYPE_SESSION_BEGIN_INFO };
					begin.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
					s_sessionRunning = Check(xrBeginSession(s_session, &begin), "xrBeginSession");
				}
				else if (state == XR_SESSION_STATE_STOPPING)
				{
					s_sessionRunning = false;
					Check(xrEndSession(s_session), "xrEndSession");
				}
				else if (state == XR_SESSION_STATE_EXITING || state == XR_SESSION_STATE_LOSS_PENDING)
				{
					// Closed from the headset's menu, or SteamVR quit: play on in the window.
					s_sessionRunning = false;
					s_ready = false;
				}
			}
			else if (event.type == XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING)
			{
				s_sessionRunning = false;
				s_ready = false;
			}
			event = { XR_TYPE_EVENT_DATA_BUFFER };
		}
		KeepGlContext();
	}

	bool Locate(XrSpace space, XrSpace base, Pose& pose)
	{
		XrSpaceLocation location{ XR_TYPE_SPACE_LOCATION };
		if (XR_FAILED(xrLocateSpace(space, base, s_displayTime, &location)))
			return false;
		const XrSpaceLocationFlags needed = XR_SPACE_LOCATION_ORIENTATION_VALID_BIT | XR_SPACE_LOCATION_POSITION_VALID_BIT;
		if ((location.locationFlags & needed) != needed)
			return false;
		pose = FromXr(location.pose);
		return true;
	}

	// Makes where the head is now the Avatar's eyes, facing ahead.
	void Recenter()
	{
		Pose head;
		if (!Locate(s_headSpace, s_localSpace, head))
			return;
		const Vector3 ahead = Vector3RotateByQuaternion({ 0, 0, -1 }, head.rotation);
		head.rotation = YawPitch(atan2f(-ahead.x, -ahead.z), 0.0f);
		XrSpace space = MakeSpace(XR_REFERENCE_SPACE_TYPE_LOCAL, head);
		if (space == XR_NULL_HANDLE)
			return;
		xrDestroySpace(s_playSpace);
		s_playSpace = space;
		// UpdateRig works the room's turn out again from g_firstPersonYaw, so what
		// was on the panel before is straight ahead now.
		s_panelYaw = 0.0f;
		s_panelPitch = 0.0f;
		s_centered = true;
	}

	float ReadFloat(XrAction action, XrPath hand)
	{
		XrActionStateGetInfo info{ XR_TYPE_ACTION_STATE_GET_INFO };
		info.action = action;
		info.subactionPath = hand;
		XrActionStateFloat state{ XR_TYPE_ACTION_STATE_FLOAT };
		xrGetActionStateFloat(s_session, &info, &state);
		return state.isActive ? state.currentState : 0.0f;
	}

	bool ReadButton(XrAction action)
	{
		XrActionStateGetInfo info{ XR_TYPE_ACTION_STATE_GET_INFO };
		info.action = action;
		XrActionStateBoolean state{ XR_TYPE_ACTION_STATE_BOOLEAN };
		xrGetActionStateBoolean(s_session, &info, &state);
		return state.isActive && state.currentState;
	}

	Vector2 ReadStick(XrAction action)
	{
		XrActionStateGetInfo info{ XR_TYPE_ACTION_STATE_GET_INFO };
		info.action = action;
		XrActionStateVector2f state{ XR_TYPE_ACTION_STATE_VECTOR2F };
		xrGetActionStateVector2f(s_session, &info, &state);
		return state.isActive ? Vector2{ state.currentState.x, state.currentState.y } : Vector2{ 0, 0 };
	}

	// Sends the vibrations asked for since last frame.
	void PlayPulses()
	{
		for (int hand = 0; hand < 2; ++hand)
		{
			if (s_pulse[hand] <= 0.0f)
				continue;
			XrHapticVibration vibration{ XR_TYPE_HAPTIC_VIBRATION };
			vibration.duration = 25 * 1000 * 1000; // nanoseconds
			vibration.frequency = XR_FREQUENCY_UNSPECIFIED;
			vibration.amplitude = Clamp(s_pulse[hand], 0.0f, 1.0f);
			XrHapticActionInfo info{ XR_TYPE_HAPTIC_ACTION_INFO };
			info.action = s_hapticAction;
			info.subactionPath = s_handPaths[hand];
			xrApplyHapticFeedback(s_session, &info, reinterpret_cast<XrHapticBaseHeader*>(&vibration));
			s_pulse[hand] = 0.0f;
		}
	}

	void ReadControls()
	{
		s_controls = Controls{};
		if (!s_sessionFocused)
			return; // the headset's own menu has the controllers
		const XrActiveActionSet active{ s_actions, XR_NULL_PATH };
		XrActionsSyncInfo sync{ XR_TYPE_ACTIONS_SYNC_INFO };
		sync.countActiveActionSets = 1;
		sync.activeActionSets = &active;
		if (xrSyncActions(s_session, &sync) != XR_SUCCESS)
			return;

		for (int i = 0; i < 2; ++i)
		{
			Hand& hand = s_controls.hands[i];
			hand.tracked = Locate(s_aimSpaces[i], s_playSpace, hand.aim);
			// Let go lower than it took to press, so a held button doesn't flutter.
			hand.trigger = ReadFloat(s_triggerAction, s_handPaths[i]) > (s_lastControls.hands[i].trigger ? 0.35f : 0.6f);
			hand.grip = ReadFloat(s_gripAction, s_handPaths[i]) > (s_lastControls.hands[i].grip ? 0.35f : 0.7f);
		}
		PlayPulses();
		s_controls.move = ReadStick(s_moveAction);
		s_controls.turn = ReadStick(s_turnAction);
		s_controls.a = ReadButton(s_aAction);
		s_controls.b = ReadButton(s_bAction);
		s_controls.x = ReadButton(s_xAction);
		s_controls.y = ReadButton(s_yAction);
		s_controls.menu = ReadButton(s_menuAction);
		s_controls.viewToggle = ReadButton(s_viewAction);
		s_controls.recenter = ReadButton(s_recenterAction);
	}

	// Waits for the headset's next frame. False when it isn't showing the game.
	bool OpenHeadsetFrame()
	{
		PollEvents();
		if (!s_ready || !s_sessionRunning)
			return false;

		XrFrameState frame{ XR_TYPE_FRAME_STATE };
		if (!Check(xrWaitFrame(s_session, nullptr, &frame), "xrWaitFrame")
			|| !Check(xrBeginFrame(s_session, nullptr), "xrBeginFrame"))
		{
			KeepGlContext();
			return false;
		}
		KeepGlContext();
		s_frameOpen = true;
		s_displayTime = frame.predictedDisplayTime;

		if (!s_centered)
			Recenter();
		ReadControls();
		if (s_controls.recenter && !s_lastControls.recenter)
			Recenter();
		Locate(s_headSpace, s_playSpace, s_head);
		return frame.shouldRender;
	}

	bool LocateEyes()
	{
		XrViewLocateInfo info{ XR_TYPE_VIEW_LOCATE_INFO };
		info.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
		info.displayTime = s_displayTime;
		info.space = s_playSpace;
		XrViewState state{ XR_TYPE_VIEW_STATE };
		s_views[0] = { XR_TYPE_VIEW };
		s_views[1] = { XR_TYPE_VIEW };
		uint32_t count = 0;
		if (!Check(xrLocateViews(s_session, &info, &state, 2, &count, s_views), "xrLocateViews"))
			return false;
		const XrViewStateFlags needed = XR_VIEW_STATE_ORIENTATION_VALID_BIT | XR_VIEW_STATE_POSITION_VALID_BIT;
		if ((state.viewStateFlags & needed) != needed)
			return false;
		for (int i = 0; i < 2; ++i)
		{
			s_eyes[i].pose = FromXr(s_views[i].pose);
			s_eyes[i].left = tanf(s_views[i].fov.angleLeft);
			s_eyes[i].right = tanf(s_views[i].fov.angleRight);
			s_eyes[i].up = tanf(s_views[i].fov.angleUp);
			s_eyes[i].down = tanf(s_views[i].fov.angleDown);
		}
		return true;
	}

	void CloseHeadsetFrame(bool show)
	{
		if (!s_frameOpen)
			return;
		s_frameOpen = false;

		std::vector<const XrCompositionLayerBaseHeader*> layers;
		XrCompositionLayerProjectionView projectionViews[2];
		XrCompositionLayerProjection projection{ XR_TYPE_COMPOSITION_LAYER_PROJECTION };
		XrCompositionLayerQuad quad{ XR_TYPE_COMPOSITION_LAYER_QUAD };

		if (show && s_eyesDrawn)
		{
			bool sent = true;
			for (int i = 0; i < 2; ++i)
			{
				sent = SendPicture(s_eyeChains[i], s_eyes[i].picture) && sent;
				projectionViews[i] = { XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW };
				projectionViews[i].pose = s_views[i].pose;
				projectionViews[i].fov = s_views[i].fov;
				projectionViews[i].subImage.swapchain = s_eyeChains[i].handle;
				projectionViews[i].subImage.imageRect = { { 0, 0 }, { s_eyeChains[i].width, s_eyeChains[i].height } };
			}
			projection.space = s_playSpace;
			projection.viewCount = 2;
			projection.views = projectionViews;
			if (sent)
				layers.push_back(reinterpret_cast<XrCompositionLayerBaseHeader*>(&projection));
		}
		if (show)
		{
			if (s_uiChain.width != s_ui.texture.width || s_uiChain.height != s_ui.texture.height)
			{
				DropSwapchain(s_uiChain);
				MakeSwapchain(s_uiChain, s_ui.texture.width, s_ui.texture.height);
			}
			if (s_uiChain.handle != XR_NULL_HANDLE && SendPicture(s_uiChain, s_ui))
			{
				// See-through over the world; a solid screen without it.
				quad.layerFlags = s_eyesDrawn ? XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT : 0;
				quad.space = s_playSpace;
				quad.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
				quad.subImage.swapchain = s_uiChain.handle;
				quad.subImage.imageRect = { { 0, 0 }, { s_uiChain.width, s_uiChain.height } };
				quad.pose = ToXr(PanelPose());
				quad.size = { PanelHeight() * WindowAspect(), PanelHeight() };
				layers.push_back(reinterpret_cast<XrCompositionLayerBaseHeader*>(&quad));
			}
		}

		XrFrameEndInfo end{ XR_TYPE_FRAME_END_INFO };
		end.displayTime = s_displayTime;
		end.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
		end.layerCount = uint32_t(layers.size());
		end.layers = layers.data();
		Check(xrEndFrame(s_session, &end), "xrEndFrame");
		KeepGlContext();
	}

	void StopHeadset()
	{
		if (s_instance == XR_NULL_HANDLE)
			return;
		// Leave in the order the runtime expects: ask to stop, keep the frames going
		// until it says so, then take things down. Two seconds at most.
		if (s_sessionRunning && XR_SUCCEEDED(xrRequestExitSession(s_session)))
		{
			const double giveUp = ClockSeconds() + 2.0;
			while (s_sessionRunning && ClockSeconds() < giveUp)
			{
				PollEvents();
				if (!s_sessionRunning)
					break;
				XrFrameState frame{ XR_TYPE_FRAME_STATE };
				if (XR_FAILED(xrWaitFrame(s_session, nullptr, &frame)) || XR_FAILED(xrBeginFrame(s_session, nullptr)))
					break;
				s_displayTime = frame.predictedDisplayTime;
				s_frameOpen = true;
				CloseHeadsetFrame(false);
			}
			KeepGlContext();
		}
		glFinish();
		if (s_session != XR_NULL_HANDLE)
		{
			for (Swapchain& chain : s_eyeChains)
				DropSwapchain(chain);
			DropSwapchain(s_uiChain);
		}
		// Destroying the instance takes the rest along.
		if (s_session != XR_NULL_HANDLE && xrDestroySession)
			xrDestroySession(s_session);
		if (xrDestroyInstance)
			xrDestroyInstance(s_instance);
		s_session = XR_NULL_HANDLE;
		s_instance = XR_NULL_HANDLE;
		s_sessionRunning = false;
		s_frameOpen = false;
		KeepGlContext();
	}
}
#else
namespace
{
	bool StartHeadset()
	{
		Log("VR: this build has no OpenXR support.");
		return false;
	}
	bool OpenHeadsetFrame() { return false; }
	bool LocateEyes() { return false; }
	void CloseHeadsetFrame(bool) {}
	void StopHeadset() {}
}
#endif

// ---- What the game calls -------------------------------------------------------

namespace VR
{
	void ParseCommandLine(int argc, char** argv)
	{
		const char* fromEnvironment = getenv("U7_VR");
		std::string mode = fromEnvironment ? fromEnvironment : "";
		for (int i = 1; i < argc; ++i)
		{
			if (strcmp(argv[i], "--vr") == 0)
				mode = "1";
			else if (strcmp(argv[i], "--vr-sim") == 0)
				mode = "sim";
		}
		s_simulate = mode == "sim";
		s_requested = s_simulate || mode == "1";

		#ifdef __linux__
		if (s_requested && FileExists("/proc/driver/nvidia/version"))
		{
			setenv("__NV_PRIME_RENDER_OFFLOAD", "1", 0);
			setenv("__GLX_VENDOR_LIBRARY_NAME", "nvidia", 0);
			// SteamVR hands OpenGL pictures over through Vulkan, inside this process,
			// and takes the first GPU Vulkan lists. If that is the other GPU, every
			// picture is refused and the headset stays black, without an error from
			// OpenXR (only in Steam's logs/xrclient_u7revisited.txt). The offload
			// settings above don't change the order, so offer only NVIDIA's driver.
			for (const char* driver : { "/usr/share/vulkan/icd.d/nvidia_icd.json",
				"/usr/share/vulkan/icd.d/nvidia_icd.x86_64.json", "/etc/vulkan/icd.d/nvidia_icd.json" })
			{
				if (!FileExists(driver))
					continue;
				setenv("VK_DRIVER_FILES", driver, 0);
				setenv("VK_ICD_FILENAMES", driver, 0); // the name older loaders know
				break;
			}
		}
		#endif
	}

	void Init()
	{
		if (!s_requested)
			return;
		Log(std::string("VR: drawing with ") + reinterpret_cast<const char*>(glGetString(GL_RENDERER)));
		if (g_Engine->m_EngineConfig.HasNumber("vr_units_per_metre"))
			s_unitsPerMetre = Clamp(g_Engine->m_EngineConfig.GetNumber("vr_units_per_metre"), 0.5f, 20.0f);
		if (g_Engine->m_EngineConfig.HasNumber("vr_draw_range"))
			s_drawRange = Clamp(g_Engine->m_EngineConfig.GetNumber("vr_draw_range"), 32.0f, 128.0f);
		if (g_Engine->m_EngineConfig.HasNumber("vr_vignette"))
			s_vignetteStrength = Clamp(g_Engine->m_EngineConfig.GetNumber("vr_vignette"), 0.0f, 1.0f);
		if (g_Engine->m_EngineConfig.HasNumber("vr_hands"))
			s_handsWanted = g_Engine->m_EngineConfig.GetNumber("vr_hands") != 0.0f;
		if (g_Engine->m_EngineConfig.HasNumber("vr_tabletop"))
			s_tableWanted = g_Engine->m_EngineConfig.GetNumber("vr_tabletop") != 0.0f;
		if (g_Engine->m_EngineConfig.HasNumber("vr_table_radius"))
			s_tableRadius = Clamp(g_Engine->m_EngineConfig.GetNumber("vr_table_radius"), 0.25f, 2.0f);
		if (g_Engine->m_EngineConfig.HasNumber("vr_table_drop"))
			s_tablePlace.y = -Clamp(g_Engine->m_EngineConfig.GetNumber("vr_table_drop"), 0.1f, 1.5f);
		if (g_Engine->m_EngineConfig.HasNumber("vr_table_ahead"))
			s_tablePlace.z = -Clamp(g_Engine->m_EngineConfig.GetNumber("vr_table_ahead"), 0.0f, 3.0f);

		if (s_simulate)
		{
			s_eyeWidth = 1832;
			s_eyeHeight = 1920;
			s_ready = true;
		}
		else
			s_ready = StartHeadset();

		if (!s_ready)
		{
			Log("VR: not available, playing in the window.");
			StopHeadset();
			return;
		}
		MakeEyeTargets();
		s_windowFov = g_firstPersonFOV;
		s_windowDrawRange = g_firstPersonDrawRange;
		// Keep running when the window is hidden, and don't wait for the monitor.
		SetWindowState(FLAG_WINDOW_ALWAYS_RUN);
		ClearWindowState(FLAG_VSYNC_HINT);
		Log("VR: ready, " + std::to_string(s_eyeWidth) + "x" + std::to_string(s_eyeHeight) + " per eye.");
	}

	void Shutdown()
	{
		RemoveDrawHooks();
		s_active = false;
		StopHeadset();
		s_ready = false;
	}

	int TargetFps()
	{
		return s_active ? 0 : 60;
	}

	void BeginFrame()
	{
		if (!s_ready)
		{
			if (s_active)
			{
				// The headset went away in mid-game.
				s_active = false;
				LeaveHeadset();
				SetTargetFPS(60);
			}
			return;
		}

		const double now = GetTime();
		s_dt = Clamp(float(now - s_lastFrameTime), 0.0f, 0.1f);
		s_lastFrameTime = now;

		const bool wasActive = s_active;
		if (s_simulate)
		{
			ReadSimulatedHead();
			s_active = true;
		}
		else
			s_active = OpenHeadsetFrame();

		if (s_active != wasActive)
			SetTargetFPS(TargetFps());
		if (!s_active)
		{
			if (wasActive)
				LeaveHeadset();
			return;
		}

		ChooseView();
		if (!TableShown())
			LeaveTable();
		UpdateRig();
		PlayControls();
	}

	void BeginDraw()
	{
		s_eyesDrawn = false;
		if (!s_active)
			return;
		if (!s_simulate && !LocateEyes())
		{
			s_active = false;
			return;
		}
		if (ImmersiveView())
			AimCamera();

		MatchUiSize();
		InstallDrawHooks();
		rlDrawRenderBatchActive();
		s_windowFramebuffer = s_ui.id;
		glBindFramebuffer(GL_FRAMEBUFFER, 0);
		ClearBackground(BLANK);
	}

	void EndDraw()
	{
		if (!s_active)
		{
			CloseHeadsetFrame(false);
			return;
		}
		rlDrawRenderBatchActive();
		s_windowFramebuffer = 0;
		glBindFramebuffer(GL_FRAMEBUFFER, 0);

		if (s_simulate)
		{
			DrawPanelIntoEye(0, s_eyesDrawn);
			DrawPanelIntoEye(1, s_eyesDrawn);
		}
		else
		{
			CloseHeadsetFrame(true);
			if (s_eyesDrawn)
				DrawPanelIntoEye(0, true);
		}

		DrawWindow();
		rlDrawRenderBatchActive();
		RemoveDrawHooks();
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		CountFrame();
	}

	bool TableView(float& radiusTiles)
	{
		if (!TableShown())
			return false;
		radiusTiles = TableTiles();
		return true;
	}

	bool HandPick(U7Object*& object)
	{
		if (!s_active || !s_handPicks)
			return false;
		object = s_handPickId >= 0 ? GetObjectFromID(s_handPickId) : nullptr;
		return true;
	}

	bool HandDropPoint(Vector3& world)
	{
		if (!s_active || s_task != HandTask::Carry || !s_handPicks)
			return false;
		world = HandTip(s_taskHand);
		return true;
	}

	void AimTableCamera()
	{
		if (!TableShown())
			return;
		s_tableShown = true;
		Vector3 ahead, up;
		TableLook(ahead, up);
		g_camera.position = PlayToWorld(s_head.position);
		g_camera.up = PlayToWorldDirection(up);
		g_camera.fovy = kTablePanelFov;
		g_camera.projection = CAMERA_PERSPECTIVE;
	}

	bool ImmersiveView()
	{
		if (TableShown())
			return true;
		return s_active && g_firstPersonEnabled && g_Player && g_Player->GetAvatarObject()
			&& g_camera.projection == CAMERA_PERSPECTIVE && PlayerViewState();
	}

	void DrawEyes(const std::function<void()>& drawScene, bool drawObjects,
		const std::function<void()>& drawOverlay)
	{
		// States stacked on each other may both ask; the world is the same.
		if (s_eyesDrawn)
			return;
		const double start = ClockSeconds();
		const bool table = TableShown();

		// The outline passes work on these globals; lend them the eye's.
		const RenderTexture2D windowWorld = g_renderTarget;
		const RenderTexture2D windowMeshId = g_meshIdTarget;
		const bool windowPixelated = g_pixelated;
		g_renderTarget = s_eyeWorld;
		g_meshIdTarget = s_eyeMeshId;
		g_pixelated = false;
		std::vector<U7Object*> allObjects = ObjectsInView();
		std::swap(allObjects, g_sortedVisibleObjects);

		for (int i = 0; i < 2; ++i)
		{
			s_currentEye = i;
			if (table)
				ClipWorldToTable();
			BeginTextureMode(g_renderTarget);
			ClearBackground(g_WeatherSystem ? g_WeatherSystem->GetSkyClearColor() : BLACK);
			BeginWorldMode3D(g_camera);
			drawScene();
			DrawCarried();
			if (g_WeatherSystem)
			{
				// Around the player, or falling on the table from a little above it.
				if (table)
					g_WeatherSystem->DrawPrecipitationInWorld(
						{ g_camera.target.x, 7.0f, g_camera.target.z }, TableTiles(), 14.0f);
				else
					g_WeatherSystem->DrawPrecipitationInWorld(g_camera.position, 0.0f, 24.0f);
			}
			EndMode3D();
			EndTextureMode();

			DrawMeshOutlineIdPass(drawObjects);

			BeginTextureMode(s_eyes[i].picture);
			ClearBackground(BLACK);
			BlitWorldWithMeshOutline();
			if (g_WeatherSystem)
				DrawRectangle(0, 0, s_eyeWidth, s_eyeHeight, g_WeatherSystem->GetVeilColor());
			if (table)
				CutWorldToTable();
			else
				DrawVignette();
			BeginWorldMode3D(g_camera);
			if (table)
				DrawTable();
			rlDisableDepthTest();
			if (drawOverlay)
				drawOverlay();
			// On top of the world: the panel often floats behind a nearby wall, and
			// the beam has to reach it.
			DrawHands();
			rlDrawRenderBatchActive();
			rlEnableDepthTest();
			EndMode3D();
			EndTextureMode();
		}

		if (table)
			SetTableClip(0.0f, MatrixIdentity(), 0.0f, 0.0f);
		s_currentEye = -1;
		std::swap(allObjects, g_sortedVisibleObjects);
		g_renderTarget = windowWorld;
		g_meshIdTarget = windowMeshId;
		g_pixelated = windowPixelated;
		s_eyesDrawn = true;
		s_statEyeSeconds += ClockSeconds() - start;
	}

	bool DrawingEye(int& width, int& height)
	{
		if (s_currentEye < 0)
			return false;
		width = s_eyeWidth;
		height = s_eyeHeight;
		return true;
	}

	void ApplyEyeMatrices()
	{
		if (s_currentEye < 0)
			return;
		Matrix view, projection;
		EyeMatrices(PlayToWorld(s_eyes[s_currentEye].pose.position), view, projection);
		rlSetMatrixProjection(projection);
		rlSetMatrixModelview(view);
	}

	void UndoHeadOffset()
	{
		g_camera.position = Vector3Subtract(g_camera.position, s_appliedHeadOffset);
		g_camera.target = Vector3Subtract(g_camera.target, s_appliedHeadOffset);
		s_appliedHeadOffset = { 0, 0, 0 };
	}

	void ApplyHeadOffset()
	{
		if (!g_firstPersonEnabled || !ImmersiveView())
			return;
		g_camera.position = Vector3Add(g_camera.position, s_headOffset);
		g_camera.target = Vector3Add(g_camera.target, s_headOffset);
		s_appliedHeadOffset = s_headOffset;
	}
}
