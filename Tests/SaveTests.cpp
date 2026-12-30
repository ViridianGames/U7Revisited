// Save/load tests on a small synthetic world (no window, assets or game data).
// Checks NPC records, scenery changes, and that a refused load changes nothing.
// The full in-game check is Ctrl+Shift+R (GameSerializer::RunRoundTripCheck).
#include "GameSerializer.h"
#include "U7Globals.h"
#include "U7Object.h"
#include "U7Player.h"
#include "ShapeData.h"
#include "Geist/Globals.h"
#include "Geist/ResourceManager.h"
#include <cstring>
#include <iostream>
#include <sstream>
#include <unordered_set>

static int s_fail = 0;
static void Expect(bool ok, const std::string& what)
{
	std::cout << (ok ? "ok    " : "FAIL  ") << what << "\n";
	if (!ok)
		++s_fail;
}

static U7Object* Obj(int id)
{
	auto it = g_objectList.find(id);
	return it == g_objectList.end() ? nullptr : it->second.get();
}

static void RebuildChunks()
{
	for (int x = 0; x < 192; ++x)
		for (int y = 0; y < 192; ++y)
			g_chunkObjectMap[x][y].clear();
	for (auto& [id, o] : g_objectList)
		if (o && !o->m_isContained)
			o->SetPos(o->m_Pos, false);
}

static int StrayChunkPointers()
{
	std::unordered_set<const U7Object*> live;
	for (auto& [id, o] : g_objectList)
		live.insert(o.get());
	int stray = 0;
	for (int x = 0; x < 192; ++x)
		for (int y = 0; y < 192; ++y)
			for (auto* o : g_chunkObjectMap[x][y])
				if (!live.count(o))
					++stray;
	return stray;
}

int main()
{
	g_ResourceManager = std::make_unique<ResourceManager>();
	g_World.assign(3072, std::vector<unsigned short>(3072, 4));
	for (int s : { 721, 900, 901, 902 })
	{
		ObjectData& d = g_objectDataTable[s];
		d.m_width = 1; d.m_depth = 1; d.m_height = 1;
		for (int f = 0; f < 32; ++f)
			g_shapeTable[s][f].m_shape = s;
	}
	g_isObjectMoveable[901] = 1;   // a pickup; 900 and 902 are fixed scenery

	auto makeNpc = [](int npcId, int objId, float x, const char* name)
	{
		auto n = std::make_unique<NPCData>();
		std::memset(n->name, 0, sizeof(n->name));
		std::strncpy(n->name, name, 15);
		n->id = npcId; n->str = 20; n->dex = 15; n->iq = 12; n->combat = 10; n->magic = 5;
		n->health = 20; n->xp = 0; n->training = 0; n->food = 20; n->status = 0x0008;
		n->m_currentActivity = 0;
		for (int slot = 0; slot < 13; ++slot)
			n->m_equipment[static_cast<EquipmentSlot>(slot)] = -1;
		NPCData* raw = n.get();
		g_NPCData[npcId] = std::move(n);
		U7Object* o = AddObject(721, 0, objId, x, 0.0f, 100.5f);
		o->NPCInit(raw);
		raw->m_objectID = objId;
		return o;
	};
	U7Object* avatar = makeNpc(0, 10, 100.5f, "Avatar");
	makeNpc(5, 11, 102.5f, "Iolo");
	g_Player = std::make_unique<U7Player>();
	g_Player->SetAvatarObject(avatar);
	g_Player->SetPlayerName("Tester");

	AddObject(900, 0, 20, 110, 0, 110);   // scenery A (will change frame)
	AddObject(900, 0, 21, 111, 0, 110);   // scenery B (will be removed)
	AddObject(900, 0, 22, 112, 0, 110);   // scenery D (untouched)
	AddObject(901, 0, 30, 120, 0, 120);   // pickup
	g_CurrentUnitID = 100;
	Expect(Obj(20)->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_STATIC, "test scenery is fixed scenery");
	Expect(Obj(30)->m_UnitType != U7Object::UnitTypes::UNIT_TYPE_STATIC, "test pickup is not");

	GameSerializer::CapturePristineWorld();

	// Play happens.
	NPCData* iolo = g_NPCData[5].get();
	iolo->str = 30; iolo->xp = 500; iolo->training = 3; iolo->status |= kNpcDatStatusDead;
	Obj(20)->SetAbsoluteFrame(2);
	g_objectList.erase(21);
	AddObject(902, 0, 40, 130, 0, 130);   // scenery made during play
	Obj(30)->SetPos(Vector3{ 125, 0, 125 });
	RebuildChunks();

	std::stringstream saved;
	Expect(GameSerializer::SaveToStream(saved, "test"), "save succeeds");
	const std::string text = saved.str();
	Expect(text.find("\"npcRecords\"") != std::string::npos, "save has NPC records");
	Expect(text.find("\"scenery\"") != std::string::npos, "save has a scenery section");

	// More play after the save.
	g_Player->SetPlayerName("Someone Else");
	iolo->str = 99; iolo->xp = 9999; iolo->status &= ~kNpcDatStatusDead;
	Obj(20)->SetAbsoluteFrame(5);
	Obj(22)->SetAbsoluteFrame(7);
	g_objectList.erase(40);
	AddObject(902, 0, 41, 140, 0, 140);
	RebuildChunks();

	std::istringstream in(text);
	Expect(GameSerializer::LoadFromStream(in), "load succeeds");
	RebuildChunks();
	Expect(g_Player->GetPlayerName() == "Tester", "the Avatar's name comes back from the save");
	Expect(iolo->str == 30 && iolo->xp == 500 && iolo->training == 3, "NPC record stats come back from the save");
	Expect((iolo->status & kNpcDatStatusDead) != 0, "a dead NPC is still dead after loading");
	Expect(Obj(20) && Obj(20)->m_Frame == 2, "changed scenery has its saved frame");
	Expect(Obj(21) == nullptr, "removed scenery stays removed");
	Expect(Obj(22) && Obj(22)->m_Frame == 0, "scenery changed after the save is back to the map");
	Expect(Obj(40) && Obj(40)->m_ObjectType == 902 && Obj(40)->m_Pos.x == 130.0f, "scenery made before the save comes back");
	Expect(Obj(41) == nullptr, "scenery made after the save is gone");
	Expect(Obj(30) && Obj(30)->m_Pos.x == 125.0f, "pickup is where it was saved");

	// A second save of the loaded world matches the first.
	std::stringstream again;
	GameSerializer::SaveToStream(again, "test");
	auto strip = [](std::string t)
	{
		const size_t a = t.find("\"timestamp\"");
		const size_t b = t.find('\n', a);
		return t.erase(a, b - a);
	};
	Expect(strip(again.str()).size() == strip(text).size(), "saving the loaded world gives a save of the same size");

	// A save that fails to load changes nothing and leaves no dangling pointers.
	iolo->str = 77;
	std::string bad = text;
	const size_t objs = bad.find("\"objects\": [");
	bad.insert(objs + 12, "{\"id\": 30, \"shape\": 901}, {\"id\": 30, \"shape\": 901},");
	std::istringstream badIn(bad);
	const size_t before = g_objectList.size();
	Expect(!GameSerializer::LoadFromStream(badIn), "a save with a duplicate id is refused");
	Expect(iolo->str == 77, "a refused load leaves NPC records alone");
	Expect(g_objectList.size() == before, "a refused load leaves the objects alone");
	Expect(StrayChunkPointers() == 0, "a refused load leaves no dangling chunk pointers");

	std::cout << (s_fail == 0 ? "All save tests passed\n" : std::to_string(s_fail) + " FAILED\n");
	return s_fail == 0 ? 0 : 1;
}
