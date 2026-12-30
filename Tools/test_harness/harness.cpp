// Test harness driver, linked only into the test build (see README.md).
//
// The link wraps raylib's clock and EndDrawing (-Wl,--wrap=...), so the game
// runs on a fixed 60 fps clock no matter how fast the machine draws. That makes
// runs repeatable and lets a slow headless run produce smooth stills or video.
//
// T_Tick is called every frame from MainState's release-tour update (a hook the
// patch script adds). After T_WAIT frames it starts the "release tour", which
// in the test run folder is the scene script being tested.

#include "raylib.h"
#include "rlgl.h"
#include "U7Globals.h"
#include "U7Object.h"
#include "U7Player.h"
#include "GameSerializer.h"
#include "PathfindingSystem.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

static long g_frame = 0;
static long g_started = -1;
static bool g_sceneRunning = false;
static FILE* g_filmPipe = nullptr;

static int EnvInt(const char* name, int fallback)
{
	const char* s = getenv(name);
	return s ? atoi(s) : fallback;
}

static std::string OutDir()
{
	const char* s = getenv("T_OUT");
	return s ? s : "shots";
}

// T_JITTER=1: the clock also moves on within a frame, by a different amount each
// frame, as it does in the real game. Shows up anything that moves unevenly.
extern "C" double __wrap_GetTime()
{
	static const bool jitter = EnvInt("T_JITTER", 0) != 0;
	if (!jitter)
		return g_frame / 60.0;

	static long frame = -1;
	static double spent = 0.0;
	if (frame != g_frame)
	{
		frame = g_frame;
		spent = (rand() % 1000) / 1000000.0;   // the frame starts up to 1 ms late
	}
	spent = std::min(spent + (rand() % 100) / 10000000.0, 0.008);
	return g_frame / 60.0 + spent;
}

extern "C" float __wrap_GetFrameTime()
{
	return 1.0f / 60.0f;
}

extern "C" void __wrap_SetTargetFPS(int)
{
}

// T_INPUT="R,900,360,2,5;W,0,0,6,8": hold a mouse button (L, R, M) or a letter key
// from one second to another after the scene starts. For a mouse button the
// pointer also sits at x,y (window pixels) from then on; a key leaves it alone.
struct HeldInput
{
	char what;
	float x, y, from, to;
	bool IsMouse() const { return what == 'L' || what == 'R' || what == 'M'; }
};

static const std::vector<HeldInput>& HeldInputs()
{
	static std::vector<HeldInput> inputs;
	static bool read = false;
	if (read)
		return inputs;

	read = true;
	const char* s = getenv("T_INPUT");
	while (s && *s)
	{
		HeldInput h;
		if (sscanf(s, "%c,%f,%f,%f,%f", &h.what, &h.x, &h.y, &h.from, &h.to) == 5)
			inputs.push_back(h);
		else
			fprintf(stderr, "TOUR bad T_INPUT entry: %s\n", s);
		while (*s && *s != ';')
			++s;
		if (*s)
			++s;
	}
	return inputs;
}

static float SceneSeconds()
{
	return g_started < 0 ? -1.f : (g_frame - g_started) / 60.f;
}

static bool IsInputHeld(char what)
{
	const float now = SceneSeconds();
	for (const HeldInput& h : HeldInputs())
	{
		if (h.what == what && now >= h.from && now < h.to)
			return true;
	}
	return false;
}

extern "C" bool __real_IsMouseButtonDown(int button);
extern "C" bool __wrap_IsMouseButtonDown(int button)
{
	const char what = button == MOUSE_BUTTON_LEFT ? 'L' : button == MOUSE_BUTTON_RIGHT ? 'R' : 'M';
	return IsInputHeld(what) || __real_IsMouseButtonDown(button);
}

extern "C" bool __real_IsKeyDown(int key);
extern "C" bool __wrap_IsKeyDown(int key)
{
	// L, R and M stand for the mouse buttons here.
	const bool letter = key >= 'A' && key <= 'Z' && key != 'L' && key != 'R' && key != 'M';
	return (letter && IsInputHeld((char)key)) || __real_IsKeyDown(key);
}

extern "C" Vector2 __real_GetMousePosition();
extern "C" Vector2 __wrap_GetMousePosition()
{
	Vector2 pos = __real_GetMousePosition();
	const float now = SceneSeconds();
	for (const HeldInput& h : HeldInputs())
	{
		if (h.IsMouse() && now >= h.from)
			pos = { h.x, h.y };
	}
	return pos;
}

extern "C" int __wrap_GetMouseX()
{
	return (int)__wrap_GetMousePosition().x;
}

extern "C" int __wrap_GetMouseY()
{
	return (int)__wrap_GetMousePosition().y;
}

// With T_INPUT set: where the Avatar is, ten times a second.
static void LogAvatarWalk()
{
	if (HeldInputs().empty() || g_started < 0 || g_frame % 6 != 0 || !g_Player || !g_Player->GetAvatarObject())
		return;
	const U7Object* av = g_Player->GetAvatarObject();
	float farthest = 0.0f;
	for (int id : g_Player->GetPartyMemberIds())
	{
		const U7Object* member = id != 0 && g_NPCData[id] ? GetObjectFromID(g_NPCData[id]->m_objectID) : nullptr;
		if (member)
			farthest = std::max(farthest, Vector2Distance({ member->m_Pos.x, member->m_Pos.z }, { av->m_Pos.x, av->m_Pos.z }));
	}
	fprintf(stderr, "WALK %.1f pos %.2f %.2f %.2f moving %d mouse at %.0f %.0f over ui %d party within %.1f\n", SceneSeconds(),
		av->m_Pos.x, av->m_Pos.y, av->m_Pos.z, (int)av->m_isMoving,
		g_terrainUnderMousePointer.x, g_terrainUnderMousePointer.z, (int)g_mouseOverUI, farthest);
}

extern "C" void __real_EndDrawing();

// One line on stderr: where the Avatar is and who is in the party.
static void LogState(const char* tag)
{
	if (!g_Player || !g_Player->GetAvatarObject())
		return;
	const Vector3 p = g_Player->GetAvatarObject()->m_Pos;
	fprintf(stderr, "TOUR %s avatar %.1f %.1f party", tag, p.x, p.z);
	for (int id : g_Player->GetPartyMemberIds())
		fprintf(stderr, " %d", id);
	fprintf(stderr, " combat %d\n", (int)g_isCombatMode);
}

// T_DUMP=1: write every object and the walkable map to T_OUT, then quit.
static void DumpWorld()
{
	const std::string dir = OutDir();
	FILE* f = fopen((dir + "/objects.csv").c_str(), "w");
	if (f)
	{
		for (auto& p : g_objectList)
		{
			U7Object* o = p.second.get();
			if (!o)
				continue;
			fprintf(f, "%d,%d,%d,%.1f,%.1f,%.1f,%d,%d,%s,%d\n", p.first, o->m_ObjectType, o->m_Frame,
				o->m_Pos.x, o->m_Pos.y, o->m_Pos.z, (int)o->m_UnitType, o->m_NPCID, o->m_name.c_str(),
				o->m_containingObjectId);
		}
		fclose(f);
	}
	// 3072 x 3072 bytes: 0 walkable, 254 blocked, 255 under a dungeon ceiling.
	f = fopen((dir + "/walkable.bin").c_str(), "wb");
	if (f)
	{
		for (int z = 0; z < 3072; z++)
		{
			for (int x = 0; x < 3072; x++)
			{
				if (g_pathfindingSystem->GetDungeonCeilingAt(x, z) >= 0)
					fputc(255, f);
				else
					fputc(g_pathfindingSystem->IsPositionWalkable(x, z, 0.f) ? 0 : 254, f);
			}
		}
		fclose(f);
	}
}

void T_Tick(bool running, void (*start)())
{
	static int n = 0;
	++n;
	const int wait = EnvInt("T_WAIT", 60);
	if (n == wait && g_started < 0)
	{
		if (getenv("T_DUMP"))
		{
			DumpWorld();
			exit(0);
		}
		LogState("start");
		g_started = g_frame;
		start();
		g_sceneRunning = true;
		fprintf(stderr, "TOUR start frame %ld\n", g_frame);
		return;
	}
	// The scene finished: quit, unless T_STAY asks to keep going until T_TO.
	if (g_sceneRunning && !running && n > wait + 2 && !getenv("T_STAY"))
	{
		LogState("end");
		fprintf(stderr, "TOUR end %.1f s\n", (g_frame - g_started) / 60.0);
		// Save, load back and compare the world; details go to runlog.txt.
		if (getenv("T_SAVECHECK"))
		{
			std::string summary;
			const int differences = GameSerializer::RunRoundTripCheck(summary);
			fprintf(stderr, "TSTATE save check: %d differences. %s\n", differences, summary.c_str());
		}
		if (g_filmPipe)
			pclose(g_filmPipe);
		exit(0);
	}
}

// T_CAMLOG=1: the camera as drawn, every frame: the angle it is really looking
// from, the angle the game believes, and where it looks (degrees and tiles).
static void LogCamera()
{
	const float dx = g_camera.position.x - g_camera.target.x;
	const float dz = g_camera.position.z - g_camera.target.z;
	fprintf(stderr, "CAM %ld %.4f %.4f %.4f %.4f %.4f\n", g_frame, atan2f(dx, dz) * RAD2DEG - 45.f,
		g_cameraRotation * RAD2DEG, g_camera.target.x, g_camera.target.z, g_camera.fovy);
}

// Every drawn frame: take a still every T_EVERY frames, or feed a video, between
// T_FROM and T_TO seconds after the scene starts. Quit after T_TO.
extern "C" void __wrap_EndDrawing()
{
	if (g_started < 0 && getenv("T_FROM_BOOT") && g_frame > 0)
		g_started = g_frame;

	LogAvatarWalk();

	static const bool logCamera = EnvInt("T_CAMLOG", 0) != 0;
	if (logCamera && g_started >= 0)
		LogCamera();

	if (g_started >= 0)
	{
		const long f = g_frame - g_started;
		const double t = f / 60.0;
		static const int every = EnvInt("T_EVERY", 120);
		static const long from = EnvInt("T_FROM", 0) * 60L;
		static const long to = EnvInt("T_TO", 99999) * 60L;
		const char* film = getenv("T_FILM");

		if (f >= from && f <= to)
		{
			if (film && f % 2 == 0)
			{
				// 30 fps video through ffmpeg.
				rlDrawRenderBatchActive();
				Image im = LoadImageFromScreen();
				if (!g_filmPipe)
				{
					char cmd[1024];
					snprintf(cmd, sizeof(cmd),
						"ffmpeg -y -loglevel error -f rawvideo -pix_fmt rgba -s %dx%d -r 30 -i - "
						"-c:v libx264 -crf 20 -preset veryfast -pix_fmt yuv420p \"%s\"",
						im.width, im.height, film);
					g_filmPipe = popen(cmd, "w");
				}
				if (g_filmPipe)
					fwrite(im.data, 4, im.width * im.height, g_filmPipe);
				UnloadImage(im);
			}
			if (!film && (f - from) % every == 0)
			{
				rlDrawRenderBatchActive();
				Image im = LoadImageFromScreen();
				ExportImage(im, TextFormat("%s/%06.1f.png", OutDir().c_str(), t));
				UnloadImage(im);
			}
		}
		if (f > to)
		{
			if (g_filmPipe)
				pclose(g_filmPipe);
			exit(0);
		}
	}
	__real_EndDrawing();
	++g_frame;
}
