#include "Geist/Globals.h"
#include "Geist/Engine.h"
#include "Geist/StateMachine.h"
#include "Geist/ResourceManager.h"
#include "U7Globals.h"
#include "U7Object.h"
#include "U7Player.h"
#include "MainState.h"
#include "PathfindingSystem.h"
#include "PatreonParadeState.h"
#include "rlgl.h"

#include <string>
#include <sstream>
#include <math.h>
#include <fstream>
#include <algorithm>
#include <set>

#include "Logging.h"
#include "U7Localization.h"
#include "SoundSystem.h"

using namespace std;

namespace
{
	// Used when Data/parade_route.txt is missing. North is -z: west along the
	// north side of the castle, south down its west side, then west into the
	// Royal Theater.
	const vector<Vector3> kDefaultRoute = {
		{ 892, 0, 1096 },
		{ 856, 0, 1096 },
		{ 856, 0, 1288 },
		{ 842, 0, 1288 },
	};

	// The Royal Theater. The stage is one step up, about 816-831 by 1280-1295.
	const Vector3 kStageCenter = { 824.0f, 0.0f, 1288.0f };
	constexpr float kStageY = 1.0f;
	// The aisle people walk around the stage.
	constexpr float kAisleWest = 813.0f;
	constexpr float kAisleEast = 836.0f;
	constexpr float kAisleNorth = 1277.5f;
	constexpr float kAisleSouth = 1297.5f;

	// Shapes.
	constexpr int kChair = 873;
	constexpr int kHarpsichord = 689;
	constexpr int kXylophone = 690;
	constexpr int kHarp = 745;
	constexpr int kStandingLamp = 338;       // frame 12, like the theater's own
	constexpr int kStandingLampFrame = 12;
	// A chair's frame & 3 is the way it faces.
	constexpr int kFacesNorth = 8;
	constexpr int kFacesEast = 9;
	constexpr int kFacesSouth = 10;
	constexpr int kFacesWest = 11;

	struct SeatSpot
	{
		int x;
		int z;
		int frame;
	};
	// Seats to add when the theater's own 20 aren't enough, best ones first.
	const vector<SeatSpot> kExtraSeats = {
		{ 819, 1299, kFacesNorth }, { 822, 1299, kFacesNorth }, { 826, 1299, kFacesNorth },
		{ 829, 1299, kFacesNorth }, { 816, 1299, kFacesNorth }, { 832, 1299, kFacesNorth },
		{ 808, 1279, kFacesEast }, { 808, 1282, kFacesEast },
		{ 808, 1294, kFacesEast }, { 808, 1297, kFacesEast },
		{ 838, 1279, kFacesWest }, { 838, 1282, kFacesWest },
		{ 838, 1294, kFacesWest }, { 838, 1297, kFacesWest },
		{ 819, 1275, kFacesSouth }, { 822, 1275, kFacesSouth }, { 827, 1275, kFacesSouth },
		{ 830, 1275, kFacesSouth }, { 816, 1275, kFacesSouth }, { 833, 1275, kFacesSouth },
		{ 819, 1304, kFacesNorth }, { 822, 1304, kFacesNorth }, { 826, 1304, kFacesNorth },
		{ 829, 1304, kFacesNorth },
		{ 819, 1270, kFacesSouth }, { 822, 1270, kFacesSouth }, { 826, 1270, kFacesSouth },
		{ 829, 1270, kFacesSouth },
	};

	// The band from the Blue Boar: Judith, Neno and Coop. Each sits behind the
	// instrument, facing north, toward the first-person view, with Coop in the
	// middle. The instruments also hide where the playing poses are joined. The
	// harp hides so much that Neno sits up higher, or we wouldn't see any hands.
	struct Musician
	{
		int npcId;
		int instrument;
		int instrumentX;
		int instrumentZ;
		int chairX;
		int chairZ;
		int chairFacing;
		// To put the upper body of a standing pose on the seated legs: where to
		// cut it, and how far to lower it (parts of the sheet cell's height).
		float waist;
		float drop;
	};
	const vector<Musician> kBand = {
		{ 40, kHarpsichord, 820, 1287, 819, 1289, kFacesNorth, 0.5f, 0.112f },
		{ 39, kHarp, 829, 1287, 829, 1289, kFacesNorth, 0.5f, 0.02f },
		{ 54, kXylophone, 824, 1287, 824, 1289, kFacesNorth, 0.542f, 0.093f },
	};

	// Lord British claps on the roof of the castle's north-west tower, which
	// the parade walks around. The spot is the tower's near corner to the road;
	// its battlements stand 3 tiles high around the edge.
	constexpr int kLordBritishNpc = 23;
	const Vector3 kLordBritishSpot = { 884.5f, 11.0f, 1124.5f };
	// North-west at first, to the corner the parade comes around (we see his
	// back); then south-west, after it down the road (we see his face).
	const Vector3 kLordBritishFirst = { -0.7071f, 0.0f, -0.7071f };
	const Vector3 kLordBritishThen = { -0.7071f, 0.0f, 0.7071f };
	// From behind, the hands-together picture sits this much lower in its sheet
	// cell (4 pixels of 28 to a tile). Without the lift he would bob.
	constexpr float kBehindLift = 4.0f / 28.0f;
	constexpr float kClapBeat = 0.2f;        // seconds the hands are apart, and together

	// The show in silhouette, black against a sunset glow, like the old Origin
	// intro. Off: the theater by lamplight, with everyone in it.
	constexpr bool kSilhouettes = false;

	// First person, looking south: over the heads of the audience from the back
	// of the theater, or for the silhouettes from right in front of the stage.
	const Vector3 kShowEye = kSilhouettes ? Vector3{ 824.5f, 3.6f, 1277.5f } : Vector3{ 824.5f, 6.0f, 1268.0f };
	constexpr float kLookStart = kSilhouettes ? 10.0f : -3.0f; // degrees above level
	constexpr float kLookEnd = 25.0f;
	constexpr float kShowYaw = 90.0f;        // degrees; south

	// The conductor, between the audience and the band. A little left of the
	// middle as we see it, in the gap between the harp and Coop: right in the
	// middle he would hide Coop.
	const Vector3 kConductorSpot = { 826.2f, kStageY, 1283.5f };

	// The show's cues, in seconds of Audio/Music/patron_finale.ogg.
	const float kBatonTaps[] = { 6.35f, 6.68f, 6.95f, 7.24f };
	constexpr float kBatonReadyAt = 5.8f;    // the orchestra has tuned up
	constexpr float kTapSeconds = 0.13f;     // the baton stays down this long
	constexpr float kMusicAt = 7.62f;        // the first bar
	constexpr float kBeat = 0.56f;           // three to a bar
	constexpr float kQuietAt = 16.1f;        // the music draws back
	constexpr float kRollAt = 17.98f;        // the crash and the long roll
	// Fireworks burst one by one, on the music's own hits where it has them.
	const float kBursts[] = { 16.2f, 16.64f, 16.9f, 17.24f, 17.6f, 17.98f, 18.28f,
		18.56f, 18.84f, 19.12f, 19.4f, 19.68f };
	// Then nine go up at once and burst together on the last chord.
	constexpr float kVolleyBurstAt = 21.32f;
	constexpr float kLookUpAt = 15.0f;       // the view tilts up to the fireworks
	constexpr float kLookUpSeconds = 3.0f;
	constexpr float kPlacardAt = 22.0f;      // "Thank you, Patrons!" and the names
	constexpr float kPlacardFade = 0.6f;
	constexpr float kArmsDownAt = 22.4f;
	constexpr float kShowEnd = 33.0f;        // time to read the names

	// The Avatar's conducting poses: a frame of his character sheet, seen from
	// behind, with where the baton hand is in its cell (pixels of 187) and which
	// way the baton points (degrees; 0 right, 90 up).
	struct ConductorPose
	{
		NpcAnimAction action;
		int phase;
		float handX;
		float handY;
		float batonAngle;
	};
	enum { POSE_REST, POSE_READY, POSE_HIGH, POSE_LOW, POSE_IN, POSE_BOTH_UP, POSE_WIDE };
	const ConductorPose kConductorPoses[] = {
		{ NpcAnimAction::Stand, 0, 124, 127, -50 },
		{ NpcAnimAction::Attack1H, 0, 132, 88, 55 },
		{ NpcAnimAction::Attack1H, 3, 120, 60, 70 },
		{ NpcAnimAction::Attack1H, 2, 128, 130, 10 },
		{ NpcAnimAction::Attack2H, 1, 116, 86, 110 },
		{ NpcAnimAction::Up, 0, 112, 45, 80 },
		{ NpcAnimAction::Out, 0, 157, 118, 15 },
	};

	// The band's playing poses, made from their character sheets: seated, with
	// the arms of a standing pose. In "right" the raised hand is on the right as
	// we see it.
	enum { PLAY_REST, PLAY_RIGHT, PLAY_LEFT, PLAY_IN, PLAY_COUNT };
	// Coop's hands in his sheet cell (pixels of 107) and where his mallets point.
	struct MalletPose
	{
		float leftX, leftY, leftAngle;
		float rightX, rightY, rightAngle;
	};
	const MalletPose kMalletPoses[PLAY_COUNT] = {
		{ 48, 72, -35, 66, 66, -35 },
		{ 48, 72, -55, 74, 42, 65 },
		{ 31, 42, 115, 64, 68, -55 },
		{ 46, 52, 110, 56, 52, 70 },
	};
	constexpr float kMalletCell = 107.0f;
	constexpr float kMalletLength = 0.8f;    // tiles
	constexpr Color kMalletColor = { 226, 206, 160, 255 };
	constexpr Color kMalletHeadColor = { 214, 60, 48, 255 };

	constexpr float kSheetCell = 187.0f;
	constexpr float kBatonLength = 1.3f;     // tiles
	constexpr Color kBatonColor = { 232, 222, 196, 255 };
	constexpr unsigned int kShowHour = 22;

	const char* kFinaleMusic[] = {
		"Audio/Music/patron_finale.ogg",
		"Audio/Music/patron_finale.mp3",
		"Audio/Music/patron_finale.wav",
	};
	// The final screen, in virtual pixels.
	const char* kThanksFont = "Data/Fonts/lantern.ttf"; // the conversation font
	constexpr float kThanksTitleTop = 6.0f;
	constexpr float kThanksTop = 47.0f;      // the first name
	constexpr float kThanksBottom = 5.0f;    // left free under the last one
	constexpr float kThanksGap = 10.0f;      // between columns, and at the edges
	constexpr float kThanksMaxSize = 18.0f;

	const char* kFinaleMusicFallback = "Audio/Music/endcr01.ogg";

	float Smooth(float t)
	{
		t = std::clamp(t, 0.0f, 1.0f);
		return t * t * (3.0f - 2.0f * t);
	}

	U7Object* ObjectById(int id)
	{
		auto it = g_objectList.find(id);
		return it == g_objectList.end() ? nullptr : it->second.get();
	}

	// Find an object at an exact tile (props keep whole-number positions).
	U7Object* ObjectAt(int shape, int x, int z)
	{
		for (U7Object* obj : g_chunkObjectMap[x / 16][z / 16])
		{
			if (obj && !obj->GetIsDead() && obj->m_ObjectType == shape
				&& int(obj->m_Pos.x) == x && int(obj->m_Pos.z) == z)
				return obj;
		}
		return nullptr;
	}

	// Change what an object is and where it stands (a door swinging open).
	void Reshape(U7Object* obj, int shape, int frame, Vector3 pos)
	{
		const Vector3 from = obj->m_Pos;
		obj->m_ObjectType = shape;
		obj->m_Frame = frame;
		obj->m_shapeData = &g_shapeTable[shape][frame];
		obj->m_objectData = &g_objectDataTable[shape];
		obj->m_drawType = obj->m_shapeData->GetDrawType();
		obj->SetPos(pos);
		NotifyPathfindingGridUpdate(int(from.x), int(from.z), 4);
		NotifyPathfindingGridUpdate(int(pos.x), int(pos.z), 4);
	}

	// Where a marcher's picture is on screen, in tiles from its feet.
	struct SpriteBounds
	{
		float left = 0.0f;
		float right = 0.0f;
		float bottom = 0.0f;
		float top = 0.0f;
	};

	// The parade's camera looks down at this angle from the south-east (see
	// PlaceCamera), so on screen upright things and the ground are both squashed.
	const float kCameraDown = atanf(1.0f / sqrtf(2.0f));

	// The bounds of an NPC walking in a direction, over all its steps, without
	// the empty margins of its pictures.
	SpriteBounds WalkBounds(const NPCData& npc, Vector3 heading)
	{
		SpriteBounds bounds;
		if (npc.m_walkTextures.size() < 8)
			return bounds;

		// The same pick, sizes and scales as U7Object::DrawWalkBillboard.
		const float turn = PI * 0.25f - atan2f(heading.x, heading.z);
		const int facing = (int(floorf(turn / (PI * 0.25f) + 0.5f)) + 15) % 8;
		const float tileY = npc.m_walkTexturesUpright ? 1.0f / 28.0f : 1.0f / 8.0f;
		const float tileX = npc.m_walkTexturesUpright ? tileY * 0.875f : tileY;
		const float squash = cosf(kCameraDown);
		for (const Texture* texture : npc.m_walkTextures[facing])
		{
			if (!texture)
				continue;
			Image image = LoadImageFromTexture(*texture);
			const Rectangle opaque = GetImageAlphaBorder(image, 0.1f);
			UnloadImage(image);
			const float middle = float(texture->width) * 0.5f;
			bounds.left = std::min(bounds.left, (opaque.x - middle) * tileX);
			bounds.right = std::max(bounds.right, (opaque.x + opaque.width - middle) * tileX);
			bounds.top = std::max(bounds.top, (float(texture->height) - opaque.y) * tileY * squash);
		}
		return bounds;
	}

	string Trim(const string& s)
	{
		const size_t b = s.find_first_not_of(" \t\r\n");
		if (b == string::npos)
			return string();
		const size_t e = s.find_last_not_of(" \t\r\n");
		return s.substr(b, e - b + 1);
	}

	U7Object* ObjectForNpc(int npcId)
	{
		auto it = g_NPCData.find(npcId);
		if (it == g_NPCData.end() || !it->second)
			return nullptr;
		auto obj = g_objectList.find(it->second->m_objectID);
		if (obj == g_objectList.end() || !obj->second)
			return nullptr;
		return obj->second.get();
	}

	// Give npc `to` the look of npc `from` (walk and action strips).
	void CopyNpcSprite(int from, int to)
	{
		if (from == to)
			return;
		auto src = g_NPCData.find(from);
		auto dst = g_NPCData.find(to);
		if (src == g_NPCData.end() || dst == g_NPCData.end() || !src->second || !dst->second)
			return;
		dst->second->m_walkTextures = src->second->m_walkTextures;
		dst->second->m_walkTexturesUpright = src->second->m_walkTexturesUpright;
		dst->second->m_actionTextures = src->second->m_actionTextures;
		dst->second->m_sheetActionTextures = src->second->m_sheetActionTextures;
	}
}

////////////////////////////////////////////////////////////////////////////////
//  PatreonParadeState
////////////////////////////////////////////////////////////////////////////////

PatreonParadeState::~PatreonParadeState()
{
	Shutdown();
}

void PatreonParadeState::Init(const string& configfile)
{
}

void PatreonParadeState::Shutdown()
{
}

void PatreonParadeState::OnEnter()
{
	ClearConsole();
	m_currentFadeAlpha = 255;
	m_ending = false;
	FadeIn(1.0f);

	m_savedCamera = g_camera;
	m_savedCameraRotation = g_cameraRotation;
	m_savedCameraRotateSpeed = g_CameraRotateSpeed;
	m_savedCameraMoveToDestination = g_shouldCameraMoveToDestination;
	m_savedCameraDistance = g_cameraDistance;
	m_savedFirstPerson = g_firstPersonEnabled;
	m_savedFirstPersonYaw = g_firstPersonYaw;
	m_savedFirstPersonPitch = g_firstPersonPitch;
	m_savedFirstPersonHeight = g_firstPersonHeight;
	m_savedHour = g_hour;
	m_savedMinute = g_minute;
	m_savedScheduleTime = g_scheduleTime;
	m_savedLastTime = g_lastTime;
	m_savedDayNightColor = g_dayNightColor;
	m_savedIsDay = g_isDay;

	m_finale = Finale::NOT_YET;
	m_finaleTime = 0.0f;
	m_settleTime = 0.0f;
	ClearFireworks();

	// Loaded now, so the show doesn't start with a hitch.
	m_finaleMusic = kFinaleMusicFallback;
	m_musicIsTimed = false;
	for (const char* track : kFinaleMusic)
	{
		if (FileExists(track))
		{
			m_finaleMusic = track;
			m_musicIsTimed = true;
			break;
		}
	}
	g_ResourceManager->GetMusic(m_finaleMusic);

	LoadPatrons();
	LoadThanks();
	LoadThanksFont();
	LoadRoute();
	SetupMarchers();
	BuildRoutePath();
	SpaceRows();
	// With fewer patrons the names are over sooner, so the parade walks faster:
	// otherwise there is a long stretch of road with nothing happening.
	m_marchSpeed = std::clamp(m_routeLength / (float(RowCount()) * kFocusSeconds + kFrontSeconds),
		kMinMarchSpeed, kMaxMarchSpeed);
	Log("PatreonParade: " + to_string(RowCount()) + " rows, marching at " + to_string(m_marchSpeed) + " tiles a second");
	SetupTheater();
	SetupLordBritish();

	m_leaderDistance = 0.0f;
	m_focusRow = 0;
	m_allBarked = false;
	m_focusTimer = kFocusSeconds;
	UpdateMarchers(0.0f);
	UpdateLordBritish(0.0f);

	g_cameraRotation = 0;
	g_CameraRotateSpeed = 0;
	g_shouldCameraMoveToDestination = false;
	g_camera.target = m_routePath.empty() ? kDefaultRoute.front() : m_routePath.front();
	CameraUpdate(true);
	UpdateCamera(0.0f);

	m_music = BuildU7MusicPath(29);
	// Looped: it is a little shorter than the march.
	g_SoundSystem->PlayMusic(m_music, -1, true);
}

void PatreonParadeState::OnExit()
{
	g_SoundSystem->StopMusic(m_music);
	ClearFireworks();
	UnloadFont(m_thanksFont);
	m_thanksFont = {};

	RestoreNpcs();
	DropPlayingPoses(); // nobody wears them any more
	RestoreTheater();
	g_cameraDistance = m_savedCameraDistance;
	g_firstPersonEnabled = m_savedFirstPerson;
	g_firstPersonYaw = m_savedFirstPersonYaw;
	g_firstPersonPitch = m_savedFirstPersonPitch;
	g_firstPersonHeight = m_savedFirstPersonHeight;
	g_hour = m_savedHour;
	g_minute = m_savedMinute;
	g_scheduleTime = m_savedScheduleTime;
	g_lastTime = m_savedLastTime;
	g_dayNightColor = m_savedDayNightColor;
	g_isDay = m_savedIsDay;
	g_camera = m_savedCamera;
	g_cameraRotation = m_savedCameraRotation;
	g_CameraRotateSpeed = m_savedCameraRotateSpeed;
	g_shouldCameraMoveToDestination = m_savedCameraMoveToDestination;
}

// Record an NPC before the parade changes anything on it.
void PatreonParadeState::SaveNpc(int npcId)
{
	const U7Object* obj = ObjectForNpc(npcId);
	if (!obj)
		return;
	const NPCData& npc = *g_NPCData[npcId];

	SavedNpc saved;
	saved.npcId = npcId;
	saved.name = obj->m_name;
	saved.pos = obj->m_Pos;
	saved.dest = obj->m_Dest;
	saved.direction = obj->m_Direction;
	saved.pathWaypoints = obj->m_pathWaypoints;
	saved.currentWaypointIndex = obj->m_currentWaypointIndex;
	saved.pathfindingPending = obj->m_pathfindingPending;
	saved.followingSchedule = obj->m_followingSchedule;
	saved.isMoving = obj->m_isMoving;
	saved.visible = obj->m_Visible;
	saved.contactFieldLastTx = obj->m_contactFieldLastTx;
	saved.contactFieldLastTz = obj->m_contactFieldLastTz;
	saved.animAction = obj->m_npcAnimAction;
	saved.animPhase = obj->m_npcAnimPhase;
	saved.animTimer = obj->m_npcAnimTimer;
	saved.animLooping = obj->m_npcAnimLooping;
	saved.animPlaying = obj->m_npcAnimPlaying;
	saved.animHitPhase = obj->m_npcAnimHitPhase;
	saved.animHitFired = obj->m_npcAnimHitFired;
	saved.angle = obj->m_Angle;
	saved.drawHeightOffset = obj->m_drawHeightOffset;
	saved.hideHeldWeapon = obj->m_hideHeldWeapon;
	saved.frameOverridden = obj->m_isFrameOverridden;
	saved.overrideFrame = obj->m_overrideFrame;
	saved.furnitureObjectId = obj->m_furnitureObjectId;
	saved.claimedFurnitureId = obj->m_claimedFurnitureId;
	saved.walkTextures = npc.m_walkTextures;
	saved.walkTexturesUpright = npc.m_walkTexturesUpright;
	saved.actionTextures = npc.m_actionTextures;
	saved.sheetActionTextures = npc.m_sheetActionTextures;
	m_savedNpcs.push_back(std::move(saved));
}

// Put every marcher back as SaveNpc found it.
void PatreonParadeState::RestoreNpcs()
{
	m_marchers.clear();
	m_lordBritish = nullptr;
	m_conductor = nullptr;
	m_onStage.clear();
	for (const SavedNpc& saved : m_savedNpcs)
	{
		U7Object* obj = ObjectForNpc(saved.npcId);
		if (!obj)
			continue;

		// The pose and height first: SetPos works out the pick box and center
		// from them.
		obj->m_drawHeightOffset = saved.drawHeightOffset;
		obj->m_hideHeldWeapon = saved.hideHeldWeapon;
		obj->m_isFrameOverridden = saved.frameOverridden;
		obj->m_overrideFrame = saved.overrideFrame;
		obj->m_furnitureObjectId = saved.furnitureObjectId;
		obj->m_claimedFurnitureId = saved.claimedFurnitureId;

		// Already on its home tile as far as SetPos knows, so walking "back"
		// can't set off caltrops there.
		obj->m_contactFieldLastTx = static_cast<int>(floorf(saved.pos.x));
		obj->m_contactFieldLastTz = static_cast<int>(floorf(saved.pos.z));
		obj->SetPos(saved.pos, false);
		obj->m_contactFieldLastTx = saved.contactFieldLastTx;
		obj->m_contactFieldLastTz = saved.contactFieldLastTz;

		obj->m_name = saved.name;
		obj->m_Dest = saved.dest;
		obj->m_Direction = saved.direction;
		obj->m_Angle = saved.angle;
		obj->m_pathWaypoints = saved.pathWaypoints;
		obj->m_currentWaypointIndex = saved.currentWaypointIndex;
		obj->m_pathfindingPending = saved.pathfindingPending;
		obj->m_followingSchedule = saved.followingSchedule;
		obj->m_isMoving = saved.isMoving;
		obj->m_Visible = saved.visible;
		obj->m_npcAnimAction = saved.animAction;
		obj->m_npcAnimPhase = saved.animPhase;
		obj->m_npcAnimTimer = saved.animTimer;
		obj->m_npcAnimLooping = saved.animLooping;
		obj->m_npcAnimPlaying = saved.animPlaying;
		obj->m_npcAnimHitPhase = saved.animHitPhase;
		obj->m_npcAnimHitFired = saved.animHitFired;

		NPCData& npc = *g_NPCData[saved.npcId];
		npc.m_walkTextures = saved.walkTextures;
		npc.m_walkTexturesUpright = saved.walkTexturesUpright;
		npc.m_actionTextures = saved.actionTextures;
		npc.m_sheetActionTextures = saved.sheetActionTextures;
	}
	m_savedNpcs.clear();
}

void PatreonParadeState::LoadPatrons()
{
	m_patrons.clear();
	ifstream file("Data/patrons.txt");
	if (!file.is_open())
	{
		Log("PatreonParade: Data/patrons.txt not found");
		return;
	}

	string line;
	while (getline(file, line))
	{
		line = Trim(line);
		if (line.empty() || line[0] == '#')
			continue;

		Patron patron;
		const size_t comma = line.rfind(',');
		if (comma != string::npos)
		{
			const string tail = Trim(line.substr(comma + 1));
			if (!tail.empty() && all_of(tail.begin(), tail.end(), ::isdigit))
			{
				patron.spriteNpc = stoi(tail);
				line = Trim(line.substr(0, comma));
			}
		}
		patron.name = line;
		if (!patron.name.empty())
			m_patrons.push_back(patron);
	}
	Log("PatreonParade: " + to_string(m_patrons.size()) + " patrons");
}

// The names for the final screen. Not the marchers' own list: some of them march
// under a nickname, and there can be more patrons than marchers.
void PatreonParadeState::LoadThanks()
{
	m_thanks.clear();
	ifstream file("Data/patrons_thanks.txt");
	string line;
	while (getline(file, line))
	{
		line = Trim(line);
		if (!line.empty() && line[0] != '#')
			m_thanks.push_back(line);
	}
	if (m_thanks.empty())
	{
		for (const Patron& patron : m_patrons)
			m_thanks.push_back(patron.name);
	}
	Log("PatreonParade: " + to_string(m_thanks.size()) + " names to thank");
}

void PatreonParadeState::LoadRoute()
{
	m_routeAnchors.clear();
	ifstream file("Data/parade_route.txt");
	if (file.is_open())
	{
		string line;
		while (getline(file, line))
		{
			line = Trim(line);
			if (line.empty() || line[0] == '#')
				continue;
			istringstream in(line);
			float x = 0.0f;
			float z = 0.0f;
			if (in >> x >> z)
				m_routeAnchors.push_back({ x, 0.0f, z });
		}
	}
	if (m_routeAnchors.size() < 2)
		m_routeAnchors = kDefaultRoute;
}

void PatreonParadeState::SetupMarchers()
{
	m_marchers.clear();

	// Every NPC that may lend its body to the parade: has an object, isn't the
	// Avatar or in the party. Sorted so runs are repeatable.
	m_npcPool.clear();
	m_usedNpcs.clear();
	for (const auto& entry : g_NPCData)
	{
		const int id = entry.first;
		if (id <= 0 || !ObjectForNpc(id))
			continue;
		if (g_Player && g_Player->NPCIDInParty(id))
			continue;
		m_npcPool.push_back(id);
	}
	sort(m_npcPool.begin(), m_npcPool.end());

	// First pass: a patron whose sprite NPC is free uses that NPC directly.
	vector<int> bodyFor(m_patrons.size(), -1);
	for (size_t i = 0; i < m_patrons.size(); ++i)
	{
		const int want = m_patrons[i].spriteNpc;
		if (binary_search(m_npcPool.begin(), m_npcPool.end(), want) && !m_usedNpcs.count(want))
			bodyFor[i] = BorrowNpc(want);
	}
	// Second pass: the others who chose a character get its look on a free NPC's
	// body. Patrons who haven't chosen one don't march.
	for (size_t i = 0; i < m_patrons.size(); ++i)
	{
		if (bodyFor[i] >= 0 || m_patrons[i].spriteNpc < 0)
			continue;
		bodyFor[i] = BorrowNpc(m_patrons[i].spriteNpc);
		if (bodyFor[i] < 0)
		{
			Log("PatreonParade: out of NPCs at patron " + m_patrons[i].name);
			break;
		}
	}

	for (size_t i = 0; i < m_patrons.size(); ++i)
	{
		if (bodyFor[i] < 0)
			continue;
		U7Object* obj = ObjectForNpc(bodyFor[i]);
		if (!obj)
			continue;
		obj->m_name = m_patrons[i].name;
		HaltNpc(obj);
		obj->m_Visible = false;

		Marcher marcher;
		marcher.object = obj;
		marcher.name = m_patrons[i].name;
		m_marchers.push_back(marcher);
	}

	// Two abreast: left then right in each row. A lone last marcher walks the
	// center line.
	for (size_t i = 0; i < m_marchers.size(); ++i)
	{
		Marcher& m = m_marchers[i];
		m.row = static_cast<int>(i / 2);
		const bool alone = (i % 2 == 0) && (i + 1 == m_marchers.size());
		m.lateral = alone ? 0.0f : ((i % 2 == 0) ? -kAbreastOffset : kAbreastOffset);
	}
}

int PatreonParadeState::BorrowNpc(int spriteNpc)
{
	int body = -1;
	if (binary_search(m_npcPool.begin(), m_npcPool.end(), spriteNpc) && !m_usedNpcs.count(spriteNpc))
		body = spriteNpc;
	for (size_t i = 0; i < m_npcPool.size() && body < 0; ++i)
	{
		if (!m_usedNpcs.count(m_npcPool[i]))
			body = m_npcPool[i];
	}
	if (body < 0)
		return -1;

	m_usedNpcs.insert(body);
	SaveNpc(body);
	if (spriteNpc > 0)
		CopyNpcSprite(spriteNpc, body);
	// The body's own weapon wouldn't fit the hands of a borrowed look.
	if (spriteNpc > 0 && spriteNpc != body)
		ObjectForNpc(body)->m_hideHeldWeapon = true;
	return body;
}

void PatreonParadeState::HaltNpc(U7Object* obj)
{
	obj->m_followingSchedule = false;
	obj->m_pathWaypoints.clear();
	obj->m_currentWaypointIndex = 0;
	obj->m_pathfindingPending = false;
	obj->m_isMoving = false;
	obj->m_isFrameOverridden = false;
	obj->m_furnitureObjectId = -1;
	obj->m_claimedFurnitureId = -1;
}

////////////////////////////////////////////////////////////////////////////////
//  Lord British
////////////////////////////////////////////////////////////////////////////////

void PatreonParadeState::SetupLordBritish()
{
	// A patron may be wearing his look (and body): then another NPC stands in.
	m_lordBritish = ObjectForNpc(BorrowNpc(kLordBritishNpc));
	m_clapTime = 0.0f;
	if (!m_lordBritish)
		return;
	HaltNpc(m_lordBritish);
	m_lordBritish->m_hideHeldWeapon = true; // he claps with attack frames
	m_lordBritish->SetPos(kLordBritishSpot, false);
	m_lordBritish->m_Dest = kLordBritishSpot;
	m_lordBritish->m_Visible = true;
}

// He watches the parade come, turns when the front row is level with him, and
// claps the whole time.
void PatreonParadeState::UpdateLordBritish(float dt)
{
	if (!m_lordBritish)
		return;

	Vector3 front;
	const bool passing = RowCenter(0, front) && front.z >= kLordBritishSpot.z;
	m_lordBritish->m_Direction = passing ? kLordBritishThen : kLordBritishFirst;

	// The original has no clapping pose, but two frames of its attacks work as
	// one: hands apart, then together, with the legs in the same place. (A
	// standing frame in between would move them.) Which frame brings the hands
	// together depends on the side of him we see.
	m_clapTime = fmodf(m_clapTime + dt, 2.0f * kClapBeat);
	const bool together = m_clapTime >= kClapBeat;
	NpcAnimAction action = NpcAnimAction::Attack1H;
	int phase = 0;
	if (together && passing)
		phase = 3;
	else if (together)
	{
		action = NpcAnimAction::Attack2H;
		phase = 1;
	}
	m_lordBritish->m_npcAnimAction = action;
	m_lordBritish->m_npcAnimPhase = phase;
	m_lordBritish->m_drawHeightOffset = (together && !passing) ? kBehindLift : 0.0f;
}

////////////////////////////////////////////////////////////////////////////////
//  The theater
////////////////////////////////////////////////////////////////////////////////

void PatreonParadeState::SetupTheater()
{
	m_props.clear();
	m_savedDoors.clear();
	m_hiddenRoof.clear();
	m_doorsOpen = false;
	m_roofOff = false;
	m_firstPropId = g_CurrentUnitID;

	SetupBand();
	AssignSeats();
}

// Take away everything SetupTheater added and undo what it changed.
void PatreonParadeState::RestoreTheater()
{
	for (const SavedObject& door : m_savedDoors)
	{
		if (U7Object* obj = ObjectById(door.objectId))
			Reshape(obj, door.shape, door.frame, door.pos);
	}
	m_savedDoors.clear();

	for (int id : m_hiddenRoof)
	{
		if (U7Object* obj = ObjectById(id))
			obj->m_Visible = true;
	}
	m_hiddenRoof.clear();

	// These lists hold plain pointers to the objects about to go.
	g_sortedVisibleObjects.clear();
	g_objectUnderMousePointer = nullptr;
	const unsigned int nextId = m_firstPropId + static_cast<unsigned int>(m_props.size());
	for (int id : m_props)
	{
		U7Object* obj = ObjectById(id);
		if (!obj)
			continue;
		const Vector3 pos = obj->m_Pos;
		UnassignObjectChunk(obj);
		g_objectList.erase(id);
		NotifyPathfindingGridUpdate(int(pos.x), int(pos.z), 4);
	}
	m_props.clear();
	m_seats.clear();
	// Nothing else was created meanwhile: the next object gets the id it would
	// have had without the parade.
	if (g_CurrentUnitID == nextId)
		g_CurrentUnitID = m_firstPropId;
}

U7Object* PatreonParadeState::AddProp(int shape, int frame, float x, float y, float z)
{
	const int id = static_cast<int>(GetNextID());
	U7Object* obj = AddObject(shape, frame, id, x, y, z);
	m_props.push_back(id);
	if (obj)
		obj->m_Visible = true;
	return obj;
}

void PatreonParadeState::SetupBand()
{
	// The theater's own lamps don't reach the stage at night.
	for (int x : { 817, 831 })
	{
		for (int z : { 1284, 1292 })
			AddProp(kStandingLamp, kStandingLampFrame, float(x), kStageY, float(z));
	}

	m_onStage.clear();
	m_players.clear();
	for (const Musician& musician : kBand)
	{
		U7Object* instrument = AddProp(musician.instrument, 0, float(musician.instrumentX), kStageY,
			float(musician.instrumentZ));
		if (instrument)
			m_onStage.push_back(instrument);
		U7Object* chair = AddProp(kChair, musician.chairFacing, float(musician.chairX), kStageY, float(musician.chairZ));
		U7Object* player = ObjectForNpc(BorrowNpc(musician.npcId));
		if (!chair || !player)
			continue;
		HaltNpc(player);
		player->SetPos(chair->GetPos(), false);
		player->m_Visible = true;
		SitDown(player, chair->m_ID);
		m_onStage.push_back(chair);
		m_onStage.push_back(player);
		Player entry;
		entry.object = player;
		entry.instrument = musician.instrument;
		m_players.push_back(entry);
	}

	// The conductor has the Avatar's look, not the Avatar: that one stays put.
	m_conductor = ObjectForNpc(BorrowNpc(-1));
	if (m_conductor)
	{
		CopyNpcSprite(0, m_conductor->m_NPCID);
		HaltNpc(m_conductor);
		m_conductor->m_hideHeldWeapon = true; // he holds the baton
		m_conductor->SetPos(kConductorSpot, false);
		m_conductor->m_Dest = kConductorSpot;
		m_conductor->m_Direction = { 0.0f, 0.0f, 1.0f };
		m_conductor->m_Visible = true;
		m_conductor->m_npcAnimAction = NpcAnimAction::Stand;
		m_conductor->m_npcAnimPhase = 0;
	}
}

// Sit an NPC on a chair, facing the way the chair does. Not SitOnObject: that
// also cancels the NPC's pending scripts, which exit couldn't put back.
void PatreonParadeState::SitDown(U7Object* obj, int chairId)
{
	const U7Object* chair = ObjectById(chairId);
	if (!chair)
		return;
	static const Vector3 kFacing[4] = { { 0, 0, -1 }, { 1, 0, 0 }, { 0, 0, 1 }, { -1, 0, 0 } };
	const int facing = chair->m_Frame & 3;
	const Vector3 pos = { floorf(chair->m_Pos.x) + 0.5f, chair->m_Pos.y, floorf(chair->m_Pos.z) + 0.5f };
	obj->m_furnitureObjectId = chairId;
	obj->m_claimedFurnitureId = chairId;
	obj->SetPos(pos, false);
	obj->m_Direction = kFacing[facing];
	obj->m_Angle = float((facing * 90 + 180) % 360);
	obj->SetOverrideFrame(obj->GetSitFrameForFacing());
	obj->UpdateNpcAnim(0.001f);
}

// Find the theater's seats, add as many as are missing, and give everyone one.
void PatreonParadeState::AssignSeats()
{
	m_seats.clear();
	const int minX = 804, maxX = 843, minZ = 1269, maxZ = 1305;
	for (int cx = minX / 16; cx <= maxX / 16; ++cx)
	{
		for (int cz = minZ / 16; cz <= maxZ / 16; ++cz)
		{
			for (U7Object* obj : g_chunkObjectMap[cx][cz])
			{
				// Floor level only: the band's chairs are up on the stage.
				if (!obj || obj->GetIsDead() || obj->m_isContained || obj->m_ObjectType != kChair
					|| obj->m_Pos.y > 0.5f || obj->m_Pos.x < minX || obj->m_Pos.x > maxX
					|| obj->m_Pos.z < minZ || obj->m_Pos.z > maxZ)
					continue;
				m_seats.push_back({ obj->m_ID, obj->m_Pos });
			}
		}
	}
	for (const SeatSpot& spot : kExtraSeats)
	{
		if (m_seats.size() >= m_marchers.size())
			break;
		if (const U7Object* chair = AddProp(kChair, spot.frame, float(spot.x), 0.0f, float(spot.z)))
			m_seats.push_back({ chair->m_ID, chair->m_Pos });
	}

	// Where each marcher leaves the route, and the way from there to each seat.
	const Vector3 door = RoutePointAt(m_routeLength, nullptr);
	auto pathLength = [](const vector<Vector3>& path)
	{
		float length = 0.0f;
		for (size_t i = 1; i < path.size(); ++i)
			length += Vector3Distance(path[i - 1], path[i]);
		return length;
	};

	// The first ones in take the farthest seats, so nobody has to pass a full row.
	vector<pair<float, int>> order;
	for (size_t i = 0; i < m_seats.size(); ++i)
		order.push_back({ -pathLength(PathToSeat(door, m_seats[i].pos)), int(i) });
	sort(order.begin(), order.end());

	Vector3 dir = { -1, 0, 0 };
	RoutePointAt(m_routeLength, &dir);
	const Vector3 right = { -dir.z, 0.0f, dir.x };
	for (size_t i = 0; i < m_marchers.size(); ++i)
	{
		Marcher& m = m_marchers[i];
		Vector3 goal;
		if (i < order.size())
		{
			m.seat = order[i].second;
			goal = m_seats[m.seat].pos;
			goal.x = floorf(goal.x) + 0.5f;
			goal.z = floorf(goal.z) + 0.5f;
		}
		else
		{
			// More patrons than seats: stand at the back, by the west doors.
			const int extra = int(i - order.size());
			goal = { 811.5f - 1.5f * float(extra / 4), 0.0f, 1285.5f + 1.5f * float(extra % 4) };
		}
		m.seatPath = PathToSeat(Vector3Add(door, Vector3Scale(right, LateralAt(m, m_routeLength))), goal);
	}
}

// From inside the east doors to a seat: up to the aisle around the stage, along
// it the shorter way, then straight to the seat.
vector<Vector3> PatreonParadeState::PathToSeat(Vector3 from, Vector3 seat) const
{
	// Around the aisle from its north-east corner: west, south, east, north.
	const float width = kAisleEast - kAisleWest;
	const float depth = kAisleSouth - kAisleNorth;
	const float around = 2.0f * (width + depth);
	const float corners[4] = { 0.0f, width, width + depth, 2.0f * width + depth };
	auto pointAt = [&](float s)
	{
		if (s < width)
			return Vector3{ kAisleEast - s, 0.0f, kAisleNorth };
		if (s < width + depth)
			return Vector3{ kAisleWest, 0.0f, kAisleNorth + (s - width) };
		if (s < 2.0f * width + depth)
			return Vector3{ kAisleWest + (s - width - depth), 0.0f, kAisleSouth };
		return Vector3{ kAisleEast, 0.0f, kAisleSouth - (s - 2.0f * width - depth) };
	};
	// The aisle point nearest to p.
	auto nearest = [&](Vector3 p)
	{
		float best = 0.0f;
		float bestDistance = 1e9f;
		for (float s = 0.0f; s < around; s += 0.5f)
		{
			const float d = Vector3Distance(pointAt(s), p);
			if (d < bestDistance)
			{
				bestDistance = d;
				best = s;
			}
		}
		return best;
	};

	const float start = nearest(from);
	const float end = nearest(seat);
	const float ahead = fmodf(end - start + around, around);
	const bool forward = ahead <= around * 0.5f;
	const float length = forward ? ahead : around - ahead;

	// The corners passed on the way, in order.
	vector<pair<float, Vector3>> turns;
	for (float corner : corners)
	{
		const float s = fmodf((forward ? corner - start : start - corner) + around, around);
		if (s > 0.01f && s < length - 0.01f)
			turns.push_back({ s, pointAt(corner) });
	}
	sort(turns.begin(), turns.end(), [](const auto& a, const auto& b) { return a.first < b.first; });

	vector<Vector3> path = { from, pointAt(start) };
	for (const auto& turn : turns)
		path.push_back(turn.second);
	path.push_back(pointAt(end));
	path.push_back(seat);
	return path;
}

// Swing the east doors open. Same change as the door scripts make: the next
// frame of the open shape, and the second leaf moves to its own hinge.
void PatreonParadeState::OpenDoors()
{
	m_doorsOpen = true;
	struct Leaf { int closed, open, z, openZ; };
	for (const Leaf& leaf : { Leaf{ 376, 270, 1291, 1291 }, Leaf{ 433, 432, 1287, 1284 } })
	{
		U7Object* obj = ObjectAt(leaf.closed, 844, leaf.z);
		if (!obj)
			continue;
		m_savedDoors.push_back({ obj->m_ID, obj->m_ObjectType, obj->m_Frame, obj->m_Pos });
		Reshape(obj, leaf.open, (obj->m_Frame & ~3) + 1, { obj->m_Pos.x, obj->m_Pos.y, float(leaf.openZ) });
	}
}

// Hide everything above the theater's ground floor.
void PatreonParadeState::TakeRoofOff()
{
	m_roofOff = true;
	const int building = g_pathfindingSystem
		? g_pathfindingSystem->GetViewGroupAt(int(kStageCenter.x), int(kStageCenter.z)) : -1;
	if (building < 0)
		return;
	for (int cx = 49; cx <= 53; ++cx)
	{
		for (int cz = 78; cz <= 82; ++cz)
		{
			for (U7Object* obj : g_chunkObjectMap[cx][cz])
			{
				if (!obj || !obj->m_Visible || obj->m_isContained || obj->m_Pos.y < 3.9f || !obj->m_objectData)
					continue;
				// Its footprint runs west and north from its position.
				const int width = std::max(1, int(obj->m_objectData->m_width));
				const int depth = std::max(1, int(obj->m_objectData->m_depth));
				bool over = false;
				for (int dz = 0; dz < depth && !over; ++dz)
				{
					for (int dx = 0; dx < width && !over; ++dx)
						over = g_pathfindingSystem->GetViewGroupAt(int(obj->m_Pos.x) - dx, int(obj->m_Pos.z) - dz) == building;
				}
				if (!over)
					continue;
				obj->m_Visible = false;
				m_hiddenRoof.push_back(obj->m_ID);
			}
		}
	}
}

////////////////////////////////////////////////////////////////////////////////
//  The finale
////////////////////////////////////////////////////////////////////////////////

bool PatreonParadeState::EveryoneSeated() const
{
	return all_of(m_marchers.begin(), m_marchers.end(), [](const Marcher& m) { return !m.object || m.seated; });
}

void PatreonParadeState::UpdateFinale(float dt)
{
	// Before the first marchers turn in: big ones (the horses) would stick
	// through the edge of the roof.
	const float toTheater = m_routeLength - m_leaderDistance;
	if (!m_doorsOpen && toTheater < 24.0f)
		OpenDoors();
	if (!m_roofOff && toTheater < 20.0f)
		TakeRoofOff();

	m_finaleTime += dt;
	switch (m_finale)
	{
	case Finale::NOT_YET:
		UpdateCamera(dt);
		if (!m_allBarked && !m_marchers.empty())
			break;
		if (!EveryoneSeated())
			break;
		m_settleTime += dt;
		if (m_settleTime >= kSettleSeconds)
		{
			m_finale = Finale::ZOOM;
			m_finaleTime = 0.0f;
			m_zoomFrom = g_camera.target;
			m_zoomFromView = g_cameraDistance;
		}
		break;

	case Finale::ZOOM:
	{
		const float t = Smooth(m_finaleTime / kZoomSeconds);
		const Vector3 band = { kStageCenter.x + 0.5f, kStageY + 1.0f, kStageCenter.z };
		// Even steps in scale, not in tiles, look like a steady zoom.
		PlaceCamera(Vector3Lerp(m_zoomFrom, band, t), m_zoomFromView * powf(kZoomView / m_zoomFromView, t));
		// When this fade is done, Update calls StartShow.
		if (!m_ending && m_fadeState == FadeState::FADE_NONE && m_finaleTime >= kZoomSeconds - kDarkSeconds)
			FadeOut(kDarkSeconds);
		break;
	}

	case Finale::SHOW:
		UpdateShow(dt);
		break;
	}
}

// The screen is black: night falls and the view moves down among the audience.
void PatreonParadeState::StartShow()
{
	m_finale = Finale::SHOW;
	m_finaleTime = 0.0f;
	m_nextBurst = 0;
	m_volleyFired = false;

	g_hour = kShowHour;
	g_minute = 0;
	g_scheduleTime = g_hour / 3;
	g_lastTime = float(GetTime());
	if (kSilhouettes)
	{
		// Everything but the sky is black. "Day" keeps the lamps and the
		// fireworks from lighting anything.
		g_dayNightColor = BLACK;
		g_isDay = true;
	}
	else
	{
		g_dayNightColor = GetDayNightColorFromAmount(GetDayNightAmount());
		g_isDay = false;
	}
	// Turned a little to the right, so his baton arm is on that side.
	if (m_conductor)
		m_conductor->m_Direction = { -0.7071f, 0.0f, 0.7071f };

	MakePlayingPoses();

	g_firstPersonEnabled = true;
	g_firstPersonYaw = kShowYaw * DEG2RAD;
	g_firstPersonHeight = kShowEye.y;

	g_SoundSystem->StopMusic(m_music);
	m_music = m_finaleMusic;
	g_SoundSystem->PlayMusic(m_music);

	FadeIn(kShowFadeSeconds);
	UpdateShow(0.0f);
}

void PatreonParadeState::UpdateShow(float dt)
{
	// Follow the music's own clock if the two drift apart (a dropped frame, a
	// dragged window). A reading that is far off is not a drift; ignore it.
	if (m_musicIsTimed && m_finaleTime < kVolleyBurstAt)
	{
		const Music* music = g_ResourceManager->GetMusic(m_music);
		if (music && IsMusicStreamPlaying(*music))
		{
			const float played = GetMusicTimePlayed(*music);
			const float drift = fabsf(played - m_finaleTime);
			if (played > 0.0f && drift > 0.1f && drift < 3.0f)
				m_finaleTime = played;
		}
	}

	// Hold on the orchestra, then tilt up to the sky.
	const float t = Smooth((m_finaleTime - kLookUpAt) / kLookUpSeconds);
	g_firstPersonPitch = (kLookStart + (kLookEnd - kLookStart) * t) * DEG2RAD;
	const float level = cosf(g_firstPersonPitch);
	const Vector3 forward = { cosf(g_firstPersonYaw) * level, sinf(g_firstPersonPitch), sinf(g_firstPersonYaw) * level };
	g_camera.position = kShowEye;
	g_camera.target = Vector3Add(kShowEye, Vector3Scale(forward, 10.0f));
	g_camera.up = { 0.0f, 1.0f, 0.0f };
	g_camera.projection = CAMERA_PERSPECTIVE;
	g_camera.fovy = g_firstPersonFOV;

	UpdateConductor();
	UpdatePlayers();

	// Fireworks beyond the south wall. Each goes up early enough to burst on its
	// cue. They start 9 tiles up, clear of the wall.
	constexpr int kBurstCount = int(sizeof(kBursts) / sizeof(kBursts[0]));
	while (m_nextBurst < kBurstCount && m_finaleTime >= kBursts[m_nextBurst] - kFireworkFirstPersonRise)
	{
		// Left, right and middle in turn, so they don't pile up in one place.
		static const int kSide[3] = { 1, -1, 0 };
		const int x = int(kStageCenter.x) + kSide[m_nextBurst % 3] * 26 + GetRandomValue(-9, 9);
		SetOffFireworkAt(x, GetRandomValue(1320, 1338), 0.0f, m_nextBurst % 6, 9.0f);
		++m_nextBurst;
	}
	if (!m_volleyFired && m_finaleTime >= kVolleyBurstAt - kFireworkFirstPersonRise)
	{
		m_volleyFired = true;
		for (int i = -4; i <= 4; ++i)
			SetOffFireworkAt(int(kStageCenter.x) + i * 12, (i & 1) ? 1334 : 1322, 0.0f, (i + 4) % 6, 9.0f);
	}
	UpdateFireworks(dt);

	if (!m_ending && m_finaleTime >= kShowEnd)
	{
		m_ending = true;
		FadeOut(kEndFadeSeconds);
	}
}

// What the conductor is doing at this point in the music.
void PatreonParadeState::UpdateConductor()
{
	if (!m_conductor)
		return;

	const float t = m_finaleTime;
	int pose = POSE_REST;
	if (t < kBatonReadyAt)
		pose = POSE_REST;
	else if (t < kBatonTaps[0] - 0.2f)
		pose = POSE_READY;
	else if (t < kBatonTaps[3] + kTapSeconds)
	{
		pose = POSE_HIGH;
		for (float tap : kBatonTaps)
		{
			if (t >= tap && t < tap + kTapSeconds)
				pose = POSE_LOW;
		}
	}
	else if (t < kMusicAt)
		pose = POSE_BOTH_UP; // breathe in
	else if (t < kQuietAt)
	{
		// Down, out, up; every other bar with both arms. The hand comes back
		// between beats.
		static const int kBeats[6] = { POSE_LOW, POSE_WIDE, POSE_HIGH, POSE_LOW, POSE_IN, POSE_BOTH_UP };
		const float beats = (t - kMusicAt) / kBeat;
		pose = beats - floorf(beats) < 0.5f ? kBeats[int(beats) % 6] : POSE_READY;
	}
	else if (t < kRollAt)
		pose = int((t - kQuietAt) / kBeat * 2.0f) % 2 ? POSE_IN : POSE_READY;
	else if (t < kVolleyBurstAt)
		pose = int((t - kRollAt) / kBeat * 2.0f) % 2 ? POSE_WIDE : POSE_BOTH_UP;
	else if (t < kArmsDownAt)
		pose = POSE_WIDE;

	m_conductorPose = pose;
	m_conductor->m_npcAnimAction = kConductorPoses[pose].action;
	m_conductor->m_npcAnimPhase = kConductorPoses[pose].phase;
}

// Pictures of the band playing. The character sheets have only one seated pose,
// with the hands in the lap, so put the upper bodies of standing poses on the
// seated legs.
void PatreonParadeState::MakePlayingPoses()
{
	DropPlayingPoses();
	for (Player& player : m_players)
	{
		auto npc = g_NPCData.find(player.object->m_NPCID);
		auto musician = find_if(kBand.begin(), kBand.end(),
			[&player](const Musician& m) { return m.instrument == player.instrument; });
		if (npc == g_NPCData.end() || !npc->second || musician == kBand.end())
			continue;
		const NpcActionTextures& sheet = npc->second->m_sheetActionTextures;
		// Seen from the front, turned a little to one side or the other.
		constexpr int kFront = 7;
		constexpr int kFrontMirrored = 0;
		const Texture* seated = GetNpcSheetTexture(sheet, NpcAnimAction::Sit, kFront, 0, 0);
		const Texture* upper[PLAY_COUNT] = { nullptr,
			GetNpcSheetTexture(sheet, NpcAnimAction::Ready, kFront, 0, 0),
			GetNpcSheetTexture(sheet, NpcAnimAction::Ready, kFrontMirrored, 0, 0),
			GetNpcSheetTexture(sheet, NpcAnimAction::Attack2H, kFront, 1, 0) };
		if (!seated)
			continue; // no sheet: just sits there

		Image legs = LoadImageFromTexture(*seated);
		ImageFormat(&legs, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
		const int waist = int(float(legs.height) * musician->waist);
		const int drop = int(float(legs.height) * musician->drop);
		// The middle of what is drawn in the few rows from top down.
		auto middle = [](const Image& image, int top)
		{
			int left = image.width;
			int right = -1;
			for (int y = top; y < min(top + 8, image.height); ++y)
			{
				for (int x = 0; x < image.width; ++x)
				{
					if (GetImageColor(image, x, y).a == 0)
						continue;
					left = min(left, x);
					right = max(right, x);
				}
			}
			return right < 0 ? image.width / 2 : (left + right) / 2;
		};
		for (const Texture* top : upper)
		{
			Image picture = ImageCopy(legs);
			if (top && top->width == legs.width && top->height == legs.height)
			{
				Image body = LoadImageFromTexture(*top);
				ImageFormat(&body, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
				// The hips in line.
				const int shift = middle(legs, waist + drop) - middle(body, waist);
				for (int y = 0; y < waist + drop; ++y)
				{
					for (int x = 0; x < picture.width; ++x)
					{
						const int fromX = x - shift;
						const int fromY = y - drop;
						const bool inside = fromY >= 0 && fromX >= 0 && fromX < body.width;
						ImageDrawPixel(&picture, x, y, inside ? GetImageColor(body, fromX, fromY) : BLANK);
					}
				}
				UnloadImage(body);
			}
			Texture made = LoadTextureFromImage(picture);
			SetTextureFilter(made, TEXTURE_FILTER_POINT);
			player.poses.push_back(made);
			UnloadImage(picture);
		}
		UnloadImage(legs);
	}
}

void PatreonParadeState::DropPlayingPoses()
{
	for (Player& player : m_players)
	{
		for (Texture& pose : player.poses)
			UnloadTexture(pose);
		player.poses.clear();
		player.pose = -1;
	}
}

// What each player's hands are doing at this point in the music.
void PatreonParadeState::UpdatePlayers()
{
	const float t = m_finaleTime;
	for (size_t i = 0; i < m_players.size(); ++i)
	{
		Player& player = m_players[i];
		if (player.poses.empty())
			continue;

		// The hands move on every half beat, faster in the roll.
		static const int kKeys[4] = { PLAY_RIGHT, PLAY_REST, PLAY_LEFT, PLAY_REST };
		static const int kStrings[4] = { PLAY_RIGHT, PLAY_IN, PLAY_LEFT, PLAY_IN };
		static const int kBars[4] = { PLAY_RIGHT, PLAY_LEFT, PLAY_RIGHT, PLAY_LEFT };
		const int* moves = player.instrument == kHarpsichord ? kKeys : player.instrument == kHarp ? kStrings : kBars;

		int pose = PLAY_REST;
		if (t < kBatonReadyAt - 0.4f)
		{
			// Tuning up: each at their own pace, with pauses.
			const int step = int((t + 0.4f * float(i)) / (0.27f + 0.06f * float(i)));
			pose = (step / 4 + int(i)) % 3 == 0 ? PLAY_REST : moves[step % 4];
		}
		else if (t < kMusicAt)
			pose = PLAY_REST; // eyes on the conductor
		else if (t < kQuietAt)
			pose = moves[int((t - kMusicAt) / (kBeat * 0.5f)) % 4];
		else if (t < kRollAt)
			pose = moves[int((t - kQuietAt) / kBeat) % 4];
		else if (t < kVolleyBurstAt)
			pose = moves[int((t - kRollAt) / (kBeat * 0.25f)) % 4];
		else if (t < kArmsDownAt)
			pose = PLAY_RIGHT; // hold the last chord

		// The harp would hide hands in the lap. They wait at the strings.
		if (player.instrument == kHarp && pose == PLAY_REST)
			pose = PLAY_IN;

		if (pose == player.pose)
			continue;
		player.pose = pose;
		// RestoreNpcs puts the NPC's own pictures back.
		for (auto& facing : g_NPCData[player.object->m_NPCID]->m_sheetActionTextures.textures[size_t(NpcAnimAction::Sit)])
			facing = { &player.poses[pose] };
	}
}

// The same scale as U7Object::DrawWalkBillboard, on a card that faces the camera.
Vector3 PatreonParadeState::DrawStick(Vector3 feet, float handX, float handY, float cell, float angle, float length,
	Color color) const
{
	const Vector3 forward = Vector3Normalize(Vector3{ g_camera.target.x - g_camera.position.x, 0.0f,
		g_camera.target.z - g_camera.position.z });
	const Vector3 right = { -forward.z, 0.0f, forward.x };
	Vector3 hand = Vector3Add(feet, Vector3Scale(right, (handX - cell * 0.5f) / 28.0f * 0.875f));
	hand.y += (cell - handY) / 28.0f;
	Vector3 tip = Vector3Add(hand, Vector3Scale(right, cosf(angle * DEG2RAD) * length));
	tip.y += sinf(angle * DEG2RAD) * length;
	DrawCylinderEx(hand, tip, 0.05f, 0.025f, 6, color);
	return tip;
}

void PatreonParadeState::DrawMallets() const
{
	for (const Player& player : m_players)
	{
		if (player.instrument != kXylophone || player.poses.empty() || player.pose < 0)
			continue;
		const MalletPose& pose = kMalletPoses[player.pose];
		// Seated figures are drawn a little forward on their chairs.
		const Vector3 feet = Vector3Add(player.object->m_Pos, Vector3Scale(player.object->m_Direction, 0.4f));
		const Color stick = kSilhouettes ? BLACK : kMalletColor;
		const Color head = kSilhouettes ? BLACK : kMalletHeadColor;
		DrawSphere(DrawStick(feet, pose.leftX, pose.leftY, kMalletCell, pose.leftAngle, kMalletLength, stick), 0.11f, head);
		DrawSphere(DrawStick(feet, pose.rightX, pose.rightY, kMalletCell, pose.rightAngle, kMalletLength, stick), 0.11f, head);
	}
}

// A glow behind the stage, over the black south wall, for the orchestra to
// stand out against. It starts at the stage floor and melts into the night sky.
// Below the floor it is black, or the sky would show through under the theater.
void PatreonParadeState::DrawBackdrop()
{
	struct Band
	{
		float y;
		Color color;
	};
	static const Band kGlow[] = {
		{ -60.0f, BLACK },
		{ kStageY, BLACK },
		{ kStageY, { 214, 132, 62, 255 } },
		{ 4.0f, { 150, 78, 70, 255 } },
		{ 8.0f, { 62, 44, 84, 255 } },
		{ 16.0f, { 22, 26, 58, 0 } },
	};
	const float z = 1293.0f;                 // just behind the band
	const float left = kStageCenter.x + 60.0f;
	const float right = kStageCenter.x - 60.0f;

	BeginWorldMode3D(g_camera);
	rlDisableDepthTest();
	rlBegin(RL_QUADS);
	for (int i = 0; i + 1 < int(sizeof(kGlow) / sizeof(kGlow[0])); ++i)
	{
		const Band& low = kGlow[i];
		const Band& high = kGlow[i + 1];
		rlColor4ub(low.color.r, low.color.g, low.color.b, low.color.a);
		rlVertex3f(left, low.y, z);
		rlVertex3f(right, low.y, z);
		rlColor4ub(high.color.r, high.color.g, high.color.b, high.color.a);
		rlVertex3f(right, high.y, z);
		rlVertex3f(left, high.y, z);
	}
	rlEnd();
	rlDrawRenderBatchActive();
	rlEnableDepthTest();
	EndMode3D();
}

// Fireworks are drawn over the finished picture, so they shine through whoever
// is in front of them. Draw the orchestra again on top. In silhouette it is all
// black, so the order doesn't matter. By lamplight only the conductor stands
// tall enough to need it, and the ropes have to stay in front of the band. The
// baton is drawn here too.
void PatreonParadeState::DrawOrchestraOverFireworks()
{
	BeginWorldMode3D(g_camera);
	rlDisableDepthTest();
	if (kSilhouettes)
	{
		for (U7Object* obj : m_onStage)
			obj->Draw();
	}
	// Before the conductor, who stands in front of them.
	DrawMallets();
	if (m_conductor)
	{
		m_conductor->Draw();
		const ConductorPose& pose = kConductorPoses[m_conductorPose];
		DrawStick(m_conductor->m_Pos, pose.handX, pose.handY, kSheetCell, pose.batonAngle, kBatonLength,
			kSilhouettes ? BLACK : kBatonColor);
	}
	rlDrawRenderBatchActive();
	rlEnableDepthTest();
	EndMode3D();
}

// "Thank you, Patrons!". The names under it: DrawThanksNames.
void PatreonParadeState::DrawThanks()
{
	const float screenWidth = float(g_guiRenderTarget.texture.width);
	const float screenHeight = float(g_guiRenderTarget.texture.height);
	auto fade = [](Color c, float t)
	{
		c.a = static_cast<unsigned char>(255.0f * std::clamp(t, 0.0f, 1.0f));
		return c;
	};

	const char* title = "Thank you, Patrons!";
	const float titleSize = g_ConversationFont->baseSize * 2.0f;
	const float titleAlpha = (m_finaleTime - kPlacardAt) / kPlacardFade;
	if (titleAlpha <= 0.0f)
		return;
	// The lowest names cross the band and the crowd: darken those as the names
	// come up. The sky, and what is left of the fireworks, stay as they are.
	const int shadeTop = int(screenHeight * 0.6f);
	const int shadeMiddle = int(screenHeight * 0.78f);
	const Color shade = fade(BLACK, std::min(titleAlpha, 1.0f) * 0.65f);
	DrawRectangleGradientV(0, shadeTop, int(screenWidth), shadeMiddle - shadeTop, BLANK, shade);
	DrawRectangle(0, shadeMiddle, int(screenWidth), int(screenHeight) - shadeMiddle, shade);

	const float titleWidth = MeasureTextEx(*g_ConversationFont, title, titleSize, 1).x;
	DrawOutlinedText(g_ConversationFont, title, { floorf((screenWidth - titleWidth) * 0.5f), kThanksTitleTop },
		titleSize, 1, fade(GOLD, titleAlpha));
}

// Load the names' font at the largest size that fits them all on the screen. The
// names are drawn at the screen's own resolution, so any size comes out sharp.
void PatreonParadeState::LoadThanksFont()
{
	const float screenWidth = float(g_guiRenderTarget.texture.width);
	const float screenHeight = float(g_guiRenderTarget.texture.height);
	const float room = screenHeight - kThanksTop - kThanksBottom;
	const int count = int(m_thanks.size());
	float best = 0.0f;
	m_thanksRows = std::max(1, count);
	for (int columns = std::min(3, count); columns <= std::min(8, count) && columns > 0; ++columns)
	{
		const int rows = (count + columns - 1) / columns;
		vector<float> widths((count + rows - 1) / rows, 0.0f);
		float total = 0.0f;
		for (int i = 0; i < count; ++i)
		{
			float& width = widths[i / rows];
			width = std::max(width, MeasureTextEx(*g_ConversationFont, m_thanks[i].c_str(), 1.0f, 1.0f / 18.0f).x);
		}
		for (float width : widths)
			total += width;
		const float size = std::min({ kThanksMaxSize, room / float(rows),
			(screenWidth - kThanksGap * float(widths.size() + 1)) / std::max(total, 1.0f) });
		if (size > best)
		{
			best = size;
			m_thanksRows = rows;
		}
	}

	const float scale = float(g_Engine->m_ScreenHeight) / screenHeight;
	const vector<int>& codepoints = U7Localization::FontCodepoints();
	m_thanksFont = LoadFontEx(U7Localization::LocalizedPath(kThanksFont).c_str(), std::max(6, int(best * scale)),
		const_cast<int*>(codepoints.data()), int(codepoints.size()));
	Log("PatreonParade: names at size " + to_string(best) + ", " + to_string(m_thanksRows) + " to a column");
}

// Every name, running down the columns, each as wide as its own longest name.
void PatreonParadeState::DrawThanksNames()
{
	const float alpha = std::clamp((m_finaleTime - kPlacardAt) / kPlacardFade, 0.0f, 1.0f);
	const int count = int(m_thanks.size());
	if (alpha <= 0.0f || count == 0)
		return;

	const float scale = float(g_Engine->m_ScreenHeight) / float(g_guiRenderTarget.texture.height);
	const float size = float(m_thanksFont.baseSize);
	const float spacing = size / 18.0f;
	vector<float> nameWidths(count);
	vector<float> widths((count + m_thanksRows - 1) / m_thanksRows, 0.0f);
	for (int i = 0; i < count; ++i)
	{
		nameWidths[i] = MeasureTextEx(m_thanksFont, m_thanks[i].c_str(), size, spacing).x;
		float& width = widths[i / m_thanksRows];
		width = std::max(width, nameWidths[i]);
	}
	float total = 0.0f;
	for (float width : widths)
		total += width;
	const float gap = (float(g_Engine->m_ScreenWidth) - total) / float(widths.size() + 1);

	const float room = float(g_Engine->m_ScreenHeight) - (kThanksTop + kThanksBottom) * scale;
	const float rowHeight = std::min(room / float(m_thanksRows), size * 1.6f);
	const unsigned char opacity = static_cast<unsigned char>(255.0f * alpha);
	const Color outline = { 0, 0, 0, opacity };
	const Color white = { 255, 255, 255, opacity };
	const float edge = std::max(1.0f, floorf(size / 18.0f)); // as thick as the letters' own pixels
	float left = gap;
	for (int i = 0; i < count; ++i)
	{
		const int column = i / m_thanksRows;
		if (i > 0 && i % m_thanksRows == 0)
			left += widths[column - 1] + gap;
		const char* name = m_thanks[i].c_str();
		const Vector2 at = { floorf(left + (widths[column] - nameWidths[i]) * 0.5f),
			floorf(kThanksTop * scale + rowHeight * float(i % m_thanksRows)) };
		for (int dy = -1; dy <= 1; ++dy)
		{
			for (int dx = -1; dx <= 1; ++dx)
			{
				if (dx != 0 || dy != 0)
					DrawTextEx(m_thanksFont, name, { at.x + float(dx) * edge, at.y + float(dy) * edge }, size, spacing, outline);
			}
		}
		DrawTextEx(m_thanksFont, name, at, size, spacing, white);
	}
}

int PatreonParadeState::RowCount() const
{
	return static_cast<int>((m_marchers.size() + 1) / 2);
}

bool PatreonParadeState::RowCenter(int row, Vector3& outCenter) const
{
	Vector3 sum = { 0, 0, 0 };
	int count = 0;
	for (const Marcher& m : m_marchers)
	{
		if (m.row != row || !m.object || !m.object->m_Visible)
			continue;
		sum = Vector3Add(sum, m.object->GetPos());
		++count;
	}
	if (count == 0)
		return false;
	outCenter = Vector3Scale(sum, 1.0f / float(count));
	return true;
}

void PatreonParadeState::BuildRoutePath()
{
	// Straight legs between the anchors, with an arc at each corner. Without it
	// a wide row would jump sideways when the direction changes.
	auto headingFrom = [this](size_t i)
	{
		Vector3 d = Vector3Subtract(m_routeAnchors[i + 1], m_routeAnchors[i]);
		d.y = 0.0f;
		return Vector3Normalize(d);
	};
	const size_t last = m_routeAnchors.size() - 1;
	m_routePath = { m_routeAnchors.front() };
	m_routeHeading = { headingFrom(0) };
	for (size_t i = 1; i < last; ++i)
	{
		const Vector3 corner = m_routeAnchors[i];
		const Vector3 in = headingFrom(i - 1);
		const Vector3 out = headingFrom(i);
		const float angle = acosf(std::clamp(Vector3DotProduct(in, out), -1.0f, 1.0f));
		// Nothing to round when it goes straight on, and no arc fits a U-turn.
		if (angle < 0.01f || angle > 3.0f)
		{
			m_routePath.push_back(corner);
			m_routeHeading.push_back(out);
			continue;
		}
		// How far from the corner the arc starts and ends: at most half a leg,
		// to leave room for the next one.
		const float cut = std::min({ kCornerRadius * tanf(angle * 0.5f),
			Vector3Distance(m_routeAnchors[i - 1], corner) * 0.5f,
			Vector3Distance(corner, m_routeAnchors[i + 1]) * 0.5f });
		const float radius = cut / tanf(angle * 0.5f);
		const float side = (in.x * out.z - in.z * out.x) > 0.0f ? 1.0f : -1.0f; // 1: a right turn
		const Vector3 start = Vector3Subtract(corner, Vector3Scale(in, cut));
		const Vector3 toCenter = { -in.z * side, 0.0f, in.x * side };
		const Vector3 center = Vector3Add(start, Vector3Scale(toCenter, radius));
		const int steps = 16;
		for (int step = 0; step <= steps; ++step)
		{
			const float a = angle * float(step) / float(steps);
			const Vector3 heading = Vector3Add(Vector3Scale(in, cosf(a)), Vector3Scale(toCenter, sinf(a)));
			const Vector3 inward = Vector3Subtract(Vector3Scale(toCenter, cosf(a)), Vector3Scale(in, sinf(a)));
			m_routePath.push_back(Vector3Subtract(center, Vector3Scale(inward, radius)));
			m_routeHeading.push_back(heading);
		}
	}
	m_routePath.push_back(m_routeAnchors.back());
	m_routeHeading.push_back(headingFrom(last - 1));

	m_routeCumulative.clear();
	m_routeLength = 0.0f;

	m_routeCumulative.push_back(0.0f);
	for (size_t i = 1; i < m_routePath.size(); ++i)
	{
		Vector3 d = Vector3Subtract(m_routePath[i], m_routePath[i - 1]);
		d.y = 0.0f;
		m_routeLength += Vector3Length(d);
		m_routeCumulative.push_back(m_routeLength);
	}
}

// Place the rows behind each other from the front, each as close as it can be
// without its marchers hiding, or being hidden by, anyone ahead of them. Most
// rows keep the smallest spacing; the horses and other big ones get more.
void PatreonParadeState::SpaceRows()
{
	m_rowOffset.clear();

	// The ways the parade walks, except the last few steps through the door.
	vector<Vector3> headings;
	for (size_t i = 0; i + 2 < m_routeAnchors.size() || i == 0; ++i)
	{
		Vector3 d = Vector3Subtract(m_routeAnchors[i + 1], m_routeAnchors[i]);
		d.y = 0.0f;
		d = Vector3Normalize(d);
		if (none_of(headings.begin(), headings.end(),
			[&](const Vector3& h) { return Vector3DotProduct(h, d) > 0.99f; }))
			headings.push_back(d);
	}

	vector<vector<SpriteBounds>> bounds(headings.size());
	for (size_t h = 0; h < headings.size(); ++h)
	{
		for (const Marcher& m : m_marchers)
			bounds[h].push_back(WalkBounds(*m.object->m_NPCData, headings[h]));
	}
	for (size_t i = 0; i < m_marchers.size(); ++i)
	{
		float top = 0.0f;
		for (const vector<SpriteBounds>& heading : bounds)
			top = std::max(top, heading[i].top);
		if (top > 0.0f)
			m_marchers[i].height = top / cosf(kCameraDown);
	}

	// The part of the screen a marcher covers, `offset` tiles behind the front.
	auto onScreen = [&](size_t marcher, float offset, size_t h)
	{
		const Vector3 dir = headings[h];
		const float lateral = m_marchers[marcher].lateral;
		const float x = -dir.x * offset - dir.z * lateral;
		const float z = -dir.z * offset + dir.x * lateral;
		const float screenX = (x - z) * sqrtf(0.5f);
		const float screenY = -(x + z) * sqrtf(0.5f) * sinf(kCameraDown);
		SpriteBounds b = bounds[h][marcher];
		b.left += screenX;
		b.right += screenX;
		b.bottom += screenY;
		b.top += screenY;
		return b;
	};
	// A little overlap at the edges of two pictures hides nothing: figures
	// don't fill their corners.
	constexpr float kEdge = 0.6f;
	auto fits = [&](int row, float offset)
	{
		for (size_t h = 0; h < headings.size(); ++h)
		{
			for (size_t i = 0; i < m_marchers.size(); ++i)
			{
				if (m_marchers[i].row != row)
					continue;
				const SpriteBounds a = onScreen(i, offset, h);
				for (size_t j = 0; j < i; ++j)
				{
					// The spacing can't part two marchers in the same row.
					if (m_marchers[j].row == row)
						continue;
					const SpriteBounds b = onScreen(j, m_rowOffset[m_marchers[j].row], h);
					if (std::min(a.right, b.right) - std::max(a.left, b.left) > kEdge
						&& std::min(a.top, b.top) - std::max(a.bottom, b.bottom) > kEdge)
						return false;
				}
			}
		}
		return true;
	};

	for (int row = 0; row < RowCount(); ++row)
	{
		if (row == 0)
		{
			m_rowOffset.push_back(0.0f);
			continue;
		}
		float spacing = kRowSpacing;
		while (spacing < kMaxRowSpacing && !fits(row, m_rowOffset.back() + spacing))
			spacing += 0.25f;
		m_rowOffset.push_back(m_rowOffset.back() + spacing);
	}
}

float PatreonParadeState::LateralAt(const Marcher& m, float distance) const
{
	const float left = m_routeLength - distance;
	const float closed = Smooth((kCloseUpFrom - left) / (kCloseUpFrom - kCloseUpTo));
	return m.lateral * (1.0f + (kDoorOffset / kAbreastOffset - 1.0f) * closed);
}

Vector3 PatreonParadeState::RoutePointAt(float distance, Vector3* outDirection) const
{
	if (m_routePath.empty())
		return Vector3{ 0, 0, 0 };
	if (m_routePath.size() == 1)
		return m_routePath.front();
	if (distance <= 0.0f)
	{
		// The line-up: back along the first leg, facing the way it goes.
		Vector3 d = Vector3Subtract(m_routePath[1], m_routePath[0]);
		d.y = 0.0f;
		d = Vector3Normalize(d);
		if (outDirection)
			*outDirection = d;
		return Vector3Add(m_routePath.front(), Vector3Scale(d, distance));
	}
	if (distance >= m_routeLength)
	{
		const size_t n = m_routePath.size();
		if (outDirection)
			*outDirection = Vector3Normalize(Vector3Subtract(m_routePath[n - 1], m_routePath[n - 2]));
		return m_routePath.back();
	}

	const auto it = upper_bound(m_routeCumulative.begin(), m_routeCumulative.end(), distance);
	const size_t i = static_cast<size_t>(it - m_routeCumulative.begin());
	const Vector3& a = m_routePath[i - 1];
	const Vector3& b = m_routePath[i];
	const float segment = m_routeCumulative[i] - m_routeCumulative[i - 1];
	const float t = segment > 0.0001f ? (distance - m_routeCumulative[i - 1]) / segment : 0.0f;
	if (outDirection)
		*outDirection = Vector3Normalize(Vector3Lerp(m_routeHeading[i - 1], m_routeHeading[i], t));
	return Vector3Lerp(a, b, t);
}

void PatreonParadeState::UpdateMarchers(float dt)
{
	m_leaderDistance += m_marchSpeed * dt;

	for (size_t i = 0; i < m_marchers.size(); ++i)
	{
		Marcher& m = m_marchers[i];
		U7Object* obj = m.object;
		if (!obj || m.seated)
			continue;

		const float distance = m_leaderDistance - m_rowOffset[m.row];
		if (distance >= m_routeLength)
		{
			WalkToSeat(m, distance - m_routeLength, dt);
			continue;
		}

		Vector3 dir = obj->m_Direction;
		Vector3 pos = RoutePointAt(distance, &dir);
		// Right of the direction of travel (x-z plane, y up).
		const Vector3 right = { -dir.z, 0.0f, dir.x };
		pos = Vector3Add(pos, Vector3Scale(right, LateralAt(m, distance)));
		obj->SetPos(pos, false);
		obj->m_Direction = dir;
		obj->m_Dest = Vector3Add(pos, dir);
		obj->m_isMoving = true;
		obj->m_Visible = true;
		obj->UpdateNpcAnim(dt);
	}
}

// Past the end of the route: along the marcher's own path to a seat, and sit.
void PatreonParadeState::WalkToSeat(Marcher& m, float distance, float dt)
{
	U7Object* obj = m.object;
	Vector3 pos = m.seatPath.back();
	Vector3 dir = obj->m_Direction;
	bool arrived = true;
	for (size_t i = 1; i < m.seatPath.size(); ++i)
	{
		const Vector3 leg = Vector3Subtract(m.seatPath[i], m.seatPath[i - 1]);
		const float length = Vector3Length(leg);
		if (distance < length)
		{
			dir = Vector3Scale(leg, 1.0f / length);
			pos = Vector3Add(m.seatPath[i - 1], Vector3Scale(dir, distance));
			arrived = false;
			break;
		}
		distance -= length;
	}

	obj->SetPos(pos, false);
	obj->m_Visible = true;
	if (arrived)
	{
		m.seated = true;
		if (m.seat >= 0)
			SitDown(obj, m_seats[m.seat].objectId);
		else
		{
			// No seat left: stand and watch.
			obj->m_isMoving = false;
			obj->m_Direction = Vector3Normalize(Vector3Subtract(kStageCenter, pos));
			obj->UpdateNpcAnim(0.001f);
		}
		return;
	}
	obj->m_Direction = dir;
	obj->m_Dest = Vector3Add(pos, dir);
	obj->m_isMoving = true;
	obj->UpdateNpcAnim(dt);
}

void PatreonParadeState::UpdateFocus(float dt)
{
	const int rows = RowCount();
	if (rows == 0 || m_allBarked)
		return;

	m_focusTimer -= dt;
	Vector3 center;
	const bool currentOnRoute = RowCenter(m_focusRow, center);
	if (m_focusTimer > 0.0f && currentOnRoute)
		return;

	// The next row.
	for (int next = m_focusRow + 1; next < rows; ++next)
	{
		if (RowCenter(next, center))
		{
			m_focusRow = next;
			m_focusTimer = kFocusSeconds;
			return;
		}
	}
	// No row left to visit: every name has been barked.
	m_allBarked = true;
}

void PatreonParadeState::UpdateCamera(float dt)
{
	// Center between the two marchers of the focused row and follow it as it
	// marches. Both names are barked from here; the camera doesn't hop
	// between them.
	Vector3 goal = g_camera.target;
	Vector3 center;
	float view = m_savedCameraDistance;
	if (m_allBarked)
	{
		// The front row, until it is inside the theater. Then the whole theater,
		// while everyone finds a seat.
		if (m_leaderDistance >= m_routeLength)
		{
			goal = kStageCenter;
			view = kTheaterView;
		}
		else if (RowCenter(0, center))
			goal = center;
	}
	else if (RowCenter(m_focusRow, center))
		goal = center;
	else if (!m_routePath.empty())
		goal = RoutePointAt(m_leaderDistance, nullptr);

	const float blend = (dt <= 0.0f) ? 1.0f : 1.0f - expf(-kCameraFollowRate * dt);
	Vector3 current = Vector3Lerp(g_camera.target, goal, blend);
	current.x = std::clamp(current.x, 0.0f, 3072.0f);
	current.z = std::clamp(current.z, 0.0f, 3072.0f);

	g_cameraDistance += (view - g_cameraDistance) * (dt <= 0.0f ? 1.0f : 1.0f - expf(-kCameraFollowRate * 0.5f * dt));
	PlaceCamera(current, g_cameraDistance);
}

// The parade's third-person view: `view` tiles high, centered on `target`.
void PatreonParadeState::PlaceCamera(Vector3 target, float view)
{
	g_cameraDistance = view;
	Vector3 camPos = { g_cameraDistance, g_cameraDistance, g_cameraDistance };
	camPos = Vector3RotateByAxisAngle(camPos, Vector3{ 0, 1, 0 }, g_cameraRotation);
	g_camera.target = target;
	g_camera.position = Vector3Add(target, camPos);
	g_camera.fovy = OverheadViewHeight();
}

void PatreonParadeState::Update()
{
	const float dt = g_Engine->LastFrameInSeconds();

	// Esc leaves early: fade out, then back to the title like the normal ending.
	if (IsKeyPressed(KEY_ESCAPE) && !m_ending)
	{
		m_ending = true;
		const float alpha = m_currentFadeAlpha / 255.0f;
		FadeOut(kEscFadeSeconds);
		// Start from the current darkness, in case the opening fade isn't done.
		m_fadeTime = m_fadeDuration * alpha;
	}

	UpdateMarchers(dt);
	UpdateFocus(dt);
	UpdateLordBritish(dt);
	UpdateFinale(dt);
	UpdateSortedVisibleObjects();
	g_Terrain->Update();

	if (m_fadeState == FadeState::FADE_OUT)
	{
		m_fadeTime += dt;
		if (m_fadeTime >= m_fadeDuration)
		{
			m_fadeTime = m_fadeDuration;
			m_fadeState = FadeState::FADE_NONE;
			m_currentFadeAlpha = 255;
			if (m_ending)
			{
				g_StateMachine->MakeStateTransition(STATE_TITLESTATE);
				return;
			}
			// The dark between the zoom and the first-person view.
			if (m_finale == Finale::ZOOM)
				StartShow();
		}
		m_currentFadeAlpha = static_cast<unsigned char>(255 * std::min(1.0f, m_fadeTime / m_fadeDuration));
		// The music fades with the picture. PlayMusic sets the volume afresh, so
		// this doesn't carry over to the next track.
		if (m_fadeState == FadeState::FADE_OUT)
		{
			if (Music* music = g_ResourceManager->GetMusic(m_music))
				SetMusicVolume(*music, g_SoundSystem->GetGlobalMusicVolume() / 100.0f * (1.0f - m_fadeTime / m_fadeDuration));
		}
	}
	else if (m_fadeState == FadeState::FADE_IN)
	{
		m_fadeTime -= dt;
		if (m_fadeTime < 0)
		{
			m_fadeTime = 0;
			m_fadeState = FadeState::FADE_NONE;
		}
		m_currentFadeAlpha = static_cast<unsigned char>(255 * (m_fadeTime / m_fadeDuration));
	}
	else if (!m_ending)
	{
		m_currentFadeAlpha = 0;
	}
}

void PatreonParadeState::FadeIn(float fadeTime)
{
	m_fadeState = FadeState::FADE_IN;
	m_fadeDuration = fadeTime;
	m_fadeTime = fadeTime;
}

void PatreonParadeState::FadeOut(float fadeTime)
{
	m_fadeState = FadeState::FADE_OUT;
	m_fadeDuration = fadeTime;
	m_fadeTime = 0;
}

void PatreonParadeState::Draw()
{
	rlSetBlendMode(BLEND_ALPHA);

	const bool show = m_finale == Finale::SHOW;
	DrawGameWorldFrame(true, show);
	if (show)
	{
		if (kSilhouettes)
			DrawBackdrop();
		DrawFireworksOverWorld();
		DrawOrchestraOverFireworks();
	}

	BeginTextureMode(g_guiRenderTarget);
	ClearBackground({ 0, 0, 0, 0 });

	DrawConsole();

	// Bark one name of the focused row at a time: the left marcher for the
	// first half of the row's time, then the right one. The camera stays put.
	int onRoute = 0;
	for (const Marcher& m : m_marchers)
	{
		if (m_allBarked)
			break;
		if (m.row == m_focusRow && m.object && m.object->m_Visible)
			++onRoute;
	}
	const bool secondHalf = m_focusTimer < kFocusSeconds * 0.5f;
	int seen = 0;
	for (const Marcher& m : m_marchers)
	{
		U7Object* object = m.object;
		if (m_allBarked || m.row != m_focusRow || !object || !object->m_Visible)
			continue;
		const int slot = seen++;
		if (onRoute > 1 && slot != (secondHalf ? 1 : 0))
			continue;

		Vector3 textPos = { object->m_Pos.x, object->m_Pos.y + m.height, object->m_Pos.z };
		Vector2 screenPos = GetWorldToScreen(textPos, g_camera);
		screenPos.x = int(screenPos.x / g_DrawScale);
		screenPos.y = int(screenPos.y / g_DrawScale);
		screenPos.y -= g_ConversationFont->baseSize * 1.5f;

		const int xoffset = 8 * g_DrawScale;
		const float width = MeasureTextEx(*g_ConversationFont, m.name.c_str(), g_ConversationFont->baseSize, 1).x + xoffset;
		screenPos.x -= width / 2;
		const float boxHeight = g_ConversationFont->baseSize * 1.2f;

		DrawRectangleRounded({ screenPos.x, screenPos.y, width, boxHeight }, 5, 100, { 0, 0, 0, 192 });
		DrawTextEx(*g_ConversationFont, m.name.c_str(),
			{ screenPos.x + xoffset / 2, screenPos.y + boxHeight * 0.1f },
			g_ConversationFont->baseSize, 1, YELLOW);
	}

	if (m_finale == Finale::NOT_YET)
		DrawOutlinedText(g_SmallFont, "Thank you to our patrons!", { 4, 4 }, g_SmallFont->baseSize, 1, WHITE);
	else if (show)
		DrawThanks();

	EndTextureMode();
	DrawTexturePro(g_guiRenderTarget.texture,
		{ 0, 0, float(g_guiRenderTarget.texture.width), float(g_guiRenderTarget.texture.height) },
		{ 0, float(g_Engine->m_ScreenHeight), float(g_Engine->m_ScreenWidth), -float(g_Engine->m_ScreenHeight) },
		{ 0, 0 }, 0, WHITE);

	if (show)
		DrawThanksNames();

	DrawRectangle(0, 0, g_Engine->m_ScreenWidth, g_Engine->m_ScreenHeight, { 0, 0, 0, m_currentFadeAlpha });
}
