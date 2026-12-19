#include "Geist/Globals.h"
#include "Geist/Engine.h"
#include "Geist/StateMachine.h"
#include "Geist/ResourceManager.h"
#include "U7Globals.h"
#include "U7Object.h"
#include "U7Player.h"
#include "PatreonParadeState.h"
#include "rlgl.h"

#include <string>
#include <sstream>
#include <math.h>
#include <fstream>
#include <algorithm>
#include <set>

#include "Logging.h"
#include "SoundSystem.h"

using namespace std;

namespace
{
	// Used when Data/parade_route.txt is missing. North is -z: up from the
	// start, east, north, west, south, then west into the Royal Theater.
	const vector<Vector3> kDefaultRoute = {
		{ 854, 0, 1550 },
		{ 854, 0, 1258 },
		{ 1014, 0, 1258 },
		{ 1014, 0, 1096 },
		{ 854, 0, 1096 },
		{ 854, 0, 1284 },
		{ 840, 0, 1284 },
	};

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

	LoadPatrons();
	LoadRoute();
	SetupMarchers();
	BuildRoutePath();

	m_leaderDistance = 0.0f;
	m_focusRow = 0;
	m_allBarked = false;
	m_focusTimer = kFocusSeconds;
	UpdateMarchers(0.0f);

	g_cameraRotation = 0;
	g_CameraRotateSpeed = 0;
	g_shouldCameraMoveToDestination = false;
	g_camera.target = m_routePath.empty() ? kDefaultRoute.front() : m_routePath.front();
	CameraUpdate(true);
	UpdateCamera(0.0f);

	g_SoundSystem->PlayMusic(BuildU7MusicPath(29));
}

void PatreonParadeState::OnExit()
{
	g_SoundSystem->StopMusic(BuildU7MusicPath(29));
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
	vector<int> pool;
	for (const auto& entry : g_NPCData)
	{
		const int id = entry.first;
		if (id <= 0 || !ObjectForNpc(id))
			continue;
		if (g_Player && g_Player->NPCIDInParty(id))
			continue;
		pool.push_back(id);
	}
	sort(pool.begin(), pool.end());

	set<int> used;
	// First pass: a patron whose sprite NPC is free uses that NPC directly.
	vector<int> bodyFor(m_patrons.size(), -1);
	for (size_t i = 0; i < m_patrons.size(); ++i)
	{
		const int want = m_patrons[i].spriteNpc;
		if (want > 0 && ObjectForNpc(want) && !used.count(want)
			&& !(g_Player && g_Player->NPCIDInParty(want)))
		{
			bodyFor[i] = want;
			used.insert(want);
		}
	}
	// Second pass: everyone else borrows a free NPC (and its look, unless they
	// asked for a particular one).
	size_t poolIndex = 0;
	for (size_t i = 0; i < m_patrons.size(); ++i)
	{
		if (bodyFor[i] >= 0)
			continue;
		while (poolIndex < pool.size() && used.count(pool[poolIndex]))
			++poolIndex;
		if (poolIndex >= pool.size())
		{
			Log("PatreonParade: out of NPCs at patron " + m_patrons[i].name);
			break;
		}
		bodyFor[i] = pool[poolIndex];
		used.insert(pool[poolIndex]);
		if (m_patrons[i].spriteNpc > 0)
			CopyNpcSprite(m_patrons[i].spriteNpc, bodyFor[i]);
	}

	for (size_t i = 0; i < m_patrons.size(); ++i)
	{
		if (bodyFor[i] < 0)
			continue;
		U7Object* obj = ObjectForNpc(bodyFor[i]);
		if (!obj)
			continue;
		obj->m_name = m_patrons[i].name;
		obj->m_followingSchedule = false;
		obj->m_pathWaypoints.clear();
		obj->m_currentWaypointIndex = 0;
		obj->m_pathfindingPending = false;
		obj->m_isMoving = false;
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
		if (m.row != row || m.finished || !m.object || !m.object->m_Visible)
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
	// Straight legs between the anchors, exactly as given.
	m_routePath = m_routeAnchors;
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
	{
		Vector3 d = Vector3Subtract(b, a);
		d.y = 0.0f;
		if (Vector3Length(d) > 0.0001f)
			*outDirection = Vector3Normalize(d);
	}
	return Vector3Lerp(a, b, t);
}

void PatreonParadeState::UpdateMarchers(float dt)
{
	m_leaderDistance += kMarchSpeed * dt;

	for (size_t i = 0; i < m_marchers.size(); ++i)
	{
		Marcher& m = m_marchers[i];
		U7Object* obj = m.object;
		if (!obj || m.finished)
			continue;

		const float distance = m_leaderDistance - float(m.row) * kRowSpacing;
		if (distance >= m_routeLength)
		{
			// Walked off the end: leave the parade.
			m.finished = true;
			obj->m_Visible = false;
			obj->m_isMoving = false;
			continue;
		}

		Vector3 dir = obj->m_Direction;
		Vector3 pos = RoutePointAt(distance, &dir);
		// Right of the direction of travel (x-z plane, y up).
		const Vector3 right = { -dir.z, 0.0f, dir.x };
		pos = Vector3Add(pos, Vector3Scale(right, m.lateral));
		obj->SetPos(pos, false);
		obj->m_Direction = dir;
		obj->m_Dest = Vector3Add(pos, dir);
		obj->m_isMoving = true;
		obj->m_Visible = true;
		obj->UpdateNpcAnim(dt);
	}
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

	// Next row still on the route (rows leave the route in order).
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
	if (m_allBarked)
	{
		// Front row: the first one still on the route.
		bool found = false;
		for (int row = 0; row < RowCount() && !found; ++row)
		{
			if (RowCenter(row, center))
			{
				goal = center;
				found = true;
			}
		}
		if (!found && !m_routePath.empty())
			goal = RoutePointAt(m_leaderDistance, nullptr);
	}
	else if (RowCenter(m_focusRow, center))
		goal = center;
	else if (!m_routePath.empty())
		goal = RoutePointAt(m_leaderDistance, nullptr);

	const float blend = (dt <= 0.0f) ? 1.0f : 1.0f - expf(-kCameraFollowRate * dt);
	Vector3 current = Vector3Lerp(g_camera.target, goal, blend);
	current.x = std::clamp(current.x, 0.0f, 3072.0f);
	current.z = std::clamp(current.z, 0.0f, 3072.0f);

	Vector3 camPos = { g_cameraDistance, g_cameraDistance, g_cameraDistance };
	camPos = Vector3RotateByAxisAngle(camPos, Vector3{ 0, 1, 0 }, g_cameraRotation);
	g_camera.target = current;
	g_camera.position = Vector3Add(current, camPos);
	g_camera.fovy = g_cameraDistance;
}

void PatreonParadeState::Update()
{
	const float dt = g_Engine->LastFrameInSeconds();

	if (IsKeyPressed(KEY_ESCAPE) && !g_Engine->m_askedToExit)
	{
		g_Engine->m_askedToExit = true;
		g_StateMachine->PushState(STATE_ASKEXITSTATE);
	}

	UpdateMarchers(dt);
	UpdateFocus(dt);
	UpdateCamera(dt);
	UpdateSortedVisibleObjects();
	g_Terrain->Update();

	// Everyone has walked off the end: fade out, then back to the title.
	if (!m_ending)
	{
		const bool allDone = m_marchers.empty() || all_of(m_marchers.begin(), m_marchers.end(),
			[](const Marcher& m) { return m.finished; });
		if (allDone)
		{
			m_ending = true;
			FadeOut(kEndFadeSeconds);
		}
	}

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
		}
		m_currentFadeAlpha = static_cast<unsigned char>(255 * (m_fadeTime / m_fadeDuration));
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

	DrawGameWorldFrame(true);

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
		if (m.row == m_focusRow && !m.finished && m.object && m.object->m_Visible)
			++onRoute;
	}
	const bool secondHalf = m_focusTimer < kFocusSeconds * 0.5f;
	int seen = 0;
	for (const Marcher& m : m_marchers)
	{
		U7Object* object = m.object;
		if (m_allBarked || m.row != m_focusRow || m.finished || !object || !object->m_Visible)
			continue;
		const int slot = seen++;
		if (onRoute > 1 && slot != (secondHalf ? 1 : 0))
			continue;

		const float height = object->m_shapeData ? object->m_shapeData->m_Dims.y : 2.0f;
		Vector3 textPos = { object->m_Pos.x, object->m_Pos.y + height * 1.25f, object->m_Pos.z };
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

	DrawOutlinedText(g_SmallFont, "Thank you to our patrons!", { 4, 4 }, g_SmallFont->baseSize, 1, WHITE);

	EndTextureMode();
	DrawTexturePro(g_guiRenderTarget.texture,
		{ 0, 0, float(g_guiRenderTarget.texture.width), float(g_guiRenderTarget.texture.height) },
		{ 0, float(g_Engine->m_ScreenHeight), float(g_Engine->m_ScreenWidth), -float(g_Engine->m_ScreenHeight) },
		{ 0, 0 }, 0, WHITE);

	DrawRectangle(0, 0, g_Engine->m_ScreenWidth, g_Engine->m_ScreenHeight, { 0, 0, 0, m_currentFadeAlpha });
}
