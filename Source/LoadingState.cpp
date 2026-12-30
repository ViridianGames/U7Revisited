#include "Geist/Globals.h"
#include "Geist/StateMachine.h"
#include "Geist/Logging.h"
#include "Geist/Engine.h"
#include "Geist/ResourceManager.h"
#include "U7Globals.h"
#include "U7VgaFont.h"
#include "LoadingState.h"
#include "GameSerializer.h"
#include "PathfindingSystem.h"
#include "RoofMeshes.h"
#include "WeatherSystem.h"
#include "CombatState.h"

#include <cstring>
#include <list>
#include <string>
#include <sstream>
#include <iomanip>
#include <math.h>
#include <fstream>
#include <algorithm>
#include <unordered_map>
#include <filesystem>

#include <iostream>
#include <fstream>
#include <memory_resource>
#include <sstream>
#include <string>
#include <regex>

using namespace std;
using namespace std::filesystem;

////////////////////////////////////////////////////////////////////////////////
//  Free helper functions (like LoadSpellData)
////////////////////////////////////////////////////////////////////////////////

void LoadMonsterData()
{
	g_monsterData.clear();

	std::string dataPath = g_Engine->m_EngineConfig.GetString("data_path");
	std::string monstersPath = dataPath + "/STATIC/MONSTERS.DAT";

	std::ifstream file(monstersPath, std::ios::binary);
	if (!file.good())
	{
		Log("WARNING: Could not open " + monstersPath + " - monster spawning will use defaults.");
		AddConsoleString("WARNING: monsters.dat not found - monster data unavailable", RED);
		return;
	}

	// Format from Exult (matches original U7 MONSTERS.DAT):
	// Leading byte: record count (usually 65).
	// Each record: 25 bytes = u16 LE shapeID + 23 bytes packed data.
	// The shape for the monster info is the u16 prefix (not embedded elsewhere).
	// Stats are bit-packed starting at "byte 2" of the record (after shape u16).
	// See shapes/shapeinf/monstinf.cc in Exult for exact parsing.
	unsigned char recCount = 0;
	file.read(reinterpret_cast<char*>(&recCount), 1);
	if (recCount == 0) recCount = 65; // fallback

	g_monsterData.reserve(recCount);

	for (int i = 0; i < recCount; ++i)
	{
		unsigned short shapeID = 0;
		file.read(reinterpret_cast<char*>(&shapeID), 2);

		unsigned char dataPart[23];
		file.read(reinterpret_cast<char*>(dataPart), 23);

		MonsterData md;
		// Store full 25-byte record in raw for reference (shape + data)
		md.m_raw[0] = shapeID & 0xFF;
		md.m_raw[1] = (shapeID >> 8) & 0xFF;
		std::memcpy(&md.m_raw[2], dataPart, 23);

		md.m_shape = shapeID;
		md.m_frame = 0;

		// Parse the 23-byte dataPart exactly as Exult does (ptr[0] == original byte 2 of record).
		// Main stats + alignment. Other fields (safes, flags, equip, sfx) left in raw or unknowns for now.
		uint8_t* ptr = dataPart;
		uint8_t value = *ptr++;  // Byte 2
		md.m_strength = (value >> 2) & 63;
		// (low bits: sleep_safe, charm_safe - not stored in current MonsterData bools)

		value = *ptr++;  // Byte 3
		md.m_dexterity = (value >> 2) & 63;

		value = *ptr++;  // Byte 4
		md.m_intelligence = (value >> 2) & 63;

		value = *ptr++;  // Byte 5
		md.m_alignmentFlags = value & 3;  // alignment
		md.m_combat = (value >> 2) & 63;

		value = *ptr++;  // Byte 6
		md.m_armor = (value >> 4) & 15;

		ptr++;  // Byte 7: unknown

		value = *ptr++;  // Byte 8: weapon/reach
		md.m_damage = (value >> 4) & 15;  // weapon damage as proxy

		md.m_flagsByte = *ptr++;  // Byte 9: Exult Monster_info::flags (fly=bit0, …)
		md.m_flies = (md.m_flagsByte & 1) != 0;
		md.m_swims = (md.m_flagsByte & 2) != 0;
		md.m_unknown0A = *ptr++;  // Byte 10: vulnerable
		md.m_unknown0B = *ptr++;  // Byte 11: immune

		value = *ptr++;  // Byte 12: cant_yell bit5, cant_bleed bit6
		md.m_cantYell = (value & (1u << 5)) != 0;
		md.m_cantBleed = (value & (1u << 6)) != 0;
		value = *ptr++;  // Byte 13
		md.m_monsterCategory = value;  // includes attack mode low bits etc.

		md.m_equipOffset = *ptr++;  // Byte 14: 1-based EQUIP.DAT index (0 = none)
		ptr++;  // Byte 15: exult flags
		ptr++;  // Byte 16: unknown
		// Byte 17 would be sfx (ptr now at it)

		// Approximations for fields not directly stored (hp often == strength in practice)
		md.m_hitPoints = (md.m_strength > 0 ? md.m_strength : 10);
		md.m_magic = 0;

		md.m_name = (md.m_shape < 1024 ? g_objectDataTable[md.m_shape].m_name : "");

		g_monsterData.push_back(md);
	}

	file.close();

	if (g_LuaDebug && !g_monsterData.empty())
	{
		DebugPrint("=== MonsterData sample (first 8) ===");
		for (int i = 0; i < std::min(8, (int)g_monsterData.size()); ++i)
		{
			const auto& m = g_monsterData[i];
			std::stringstream ss;
			ss << "  [" << i << "] shape=" << (m.m_shape)
			   << " frame=" << (int)m.m_frame
			   << " name='" << m.m_name << "'"
			   << " str=" << (int)m.m_strength << " dex=" << (int)m.m_dexterity
			   << " combat=" << (int)m.m_combat << " hp=" << (int)m.m_hitPoints
			   << " cat=" << (int)m.m_monsterCategory;
			DebugPrint(ss.str());
		}
		// Also log the record for shape 514 (headless) if present
		for (size_t k = 0; k < g_monsterData.size(); ++k)
		{
			if (g_monsterData[k].m_shape == 514)
			{
				const auto& m = g_monsterData[k];
				std::stringstream ss;
				ss << "  [dat#" << k << "] shape=514 (headless) name='" << m.m_name
				   << "' str=" << (int)m.m_strength << " combat=" << (int)m.m_combat;
				DebugPrint(ss.str());
				break;
			}
		}
	}
}

////////////////////////////////////////////////////////////////////////////////
//  LoadingState
////////////////////////////////////////////////////////////////////////////////

LoadingState::~LoadingState()
{
	Shutdown();
}

void LoadingState::Init(const string& configfile)
{
	g_minimapSize = g_Engine->m_RenderWidth / 4.5f;

	m_red = 1.0;
	m_angle = 0.0;

	xSlant = .01;

}

void LoadingState::OnEnter()
{
	#ifdef DEBUG_MODE
    AddConsoleString("Debug Build", RED);
    #elif defined(RELEASE_MODE)
    AddConsoleString("Release Build");
    #else
	AddConsoleString("No build defined, please fix this.");
    #endif
}

void LoadingState::OnExit()
{

}

void LoadingState::Shutdown()
{

}

void LoadingState::Update()
{
	if (IsKeyPressed(KEY_ESCAPE))
	{
		g_Engine->m_Done = true;
	}

	UpdateLoading();
}


void LoadingState::Draw()
{
	if (m_loadingFailed == true)
	{
		BeginTextureMode(g_guiRenderTarget);
		ClearBackground(BLACK);
		std::string missingDataText = "Ultima VII files not found.  They should go into the " + g_Engine->m_EngineConfig.GetString("data_path") + " folder.";
		DrawTextEx(*g_SmallFont, missingDataText.c_str(), Vector2{0, 0}, g_SmallFont->baseSize, 1, WHITE);
		DrawTextEx(*g_SmallFont, "Press ESC to exit.", Vector2{ 0, g_SmallFont->baseSize * 2.0f }, g_SmallFont->baseSize, 1, WHITE);
		EndTextureMode();

		DrawTexturePro(g_guiRenderTarget.texture,
			{ 0, 0, float(g_guiRenderTarget.texture.width), float(g_guiRenderTarget.texture.height) },
			{ 0, float(g_Engine->m_ScreenHeight), float(g_Engine->m_ScreenWidth), -float(g_Engine->m_ScreenHeight) },
			{ 0, 0 }, 0, WHITE);
		return;
	}

	// The load stages run inside Update, which already showed the plasma.
	// Drawing the console here covered it for one frame between each stage.
	DrawBusyWash();
}


namespace
{

// Shows the moongate wash before the work, then logs how long the stage took.
struct LoadStageTimer
{
	const char* m_label;
	double m_started;

	explicit LoadStageTimer(const char* label)
		: m_label(label)
		, m_started(GetTime())
	{
		PresentBusyFrame(m_label);
	}

	~LoadStageTimer()
	{
		const int ms = static_cast<int>((GetTime() - m_started) * 1000.0 + 0.5);
		Log(std::string(m_label) + " took " + std::to_string(ms) + " ms");
	}

	LoadStageTimer(const LoadStageTimer&) = delete;
	LoadStageTimer& operator=(const LoadStageTimer&) = delete;
};

}

void LoadingState::UpdateLoading()
{

	if (!m_loadingFailed)
	{
		if (!m_loadingVersion)
		{
			LoadStageTimer stage("Loading version...");
			AddConsoleString(std::string("Loading version..."));
			//splitUsecodeDis();
			LoadVersion();
			m_loadingVersion = true;
			return;
		}

		if (!m_loadingChunks)
		{
			LoadStageTimer stage("Loading chunks...");
			AddConsoleString(std::string("Loading chunks..."));
			LoadChunks();
			m_loadingChunks = true;
			return;
		}

		if (!m_loadingMap)
		{
			LoadStageTimer stage("Loading mapfile...");
			AddConsoleString(std::string("Loading mapfile..."));
			LoadMap();
			m_loadingMap = true;
			return;
		}

		if (!m_loadingObjects)
		{
			LoadStageTimer stage("Loading objects...");
			CreateObjectTable();
			AddConsoleString(std::string("Loading objects..."));
			DebugPrint(std::string("Loading objects..."));
			//AnalyzeGlobalObjectList();
			m_loadingObjects = true;
			return;
		}

		if(!m_loadingModels)
		{
			LoadStageTimer stage("Loading models...");
			AddConsoleString(std::string("Loading models..."));
			LoadModels();
			m_loadingModels = true;
			return;
		}

		if (!m_loadingShapes)
		{
			LoadStageTimer stage("Loading shapes...");
			AddConsoleString(std::string("Loading shapes..."));
			CreateShapeTable();
			m_loadingShapes = true;
			return;
		}

		if (!m_loadingSprites)
		{
			LoadStageTimer stage("Loading sprites...");
			AddConsoleString(std::string("Loading sprites..."));
			LoadSprites();
			LoadPointers();
			ExtractGumps();
			if (!m_palettes.empty())
			{
				LoadU7VgaFonts(m_palettes[0]);
			}
			m_loadingSprites = true;
			return;
		}

		if(!m_loadingFaces)
		{
			LoadStageTimer stage("Loading faces...");
			AddConsoleString(std::string("Loading faces..."));
			LoadFaces();
			m_loadingFaces = true;
			return;
		}

		if (!m_makingMap)
		{
			LoadStageTimer stage("Making map...");
			AddConsoleString(std::string("Making map..."));
			MakeMap();
			m_makingMap = true;
			return;
		}

		if (!m_loadingIFIX)
		{
			LoadStageTimer stage("Loading IFIX...");
			LoadIFIX();
			AddConsoleString(std::string("Loading IFIX..."));
			DebugPrint(std::string("Loading IFIX..."));
			//AnalyzeGlobalObjectList();
			m_loadingIFIX = true;
			return;
		}

		if (!m_loadingInitialGameState)
		{
			LoadStageTimer stage("Loading Initial Game State...");
			LoadInitialGameState();
			AddConsoleString(std::string("Loading Initial Game State..."));
			DebugPrint(std::string("Loading Initial Game State..."));
			m_loadingInitialGameState = true;

			g_Player->SetAvatarObject(g_objectList[g_NPCData[0]->m_objectID].get());
			//AnalyzeGlobalObjectList();
			return;
		}

		if (!m_loadingRoofs)
		{
			LoadStageTimer stage("Loading Roofs (flat tiles only)...");
			// Flat roof tiles only for now. Morph/GLB roofs (roofload.csv, roof_*.glb,
			// baked Images/roof composites) are disabled — they UV-skewed iso art and
			// hid the underlying tiles. We'll fix z-fighting/gaps/clipping on flats first.
			AddConsoleString(std::string("Loading Roofs (flat tiles only)..."));
			DebugPrint(std::string("Loading Roofs (flat tiles only; 3D morph roofs disabled)..."));
			LoadRoofImages("Data/roofimages.csv");
			// LoadRoofMorphs("Data/roofload.csv"); // disabled: hide+morphroof 3D path
			m_loadingRoofs = true;
			return;
		}

		if (!m_loadingNPCSchedules)
		{
			LoadStageTimer stage("Loading NPC Schedules...");
			AddConsoleString(std::string("Loading NPC Schedules..."));
			LoadNPCSchedules();
			m_loadingNPCSchedules = true;
			return;
		}

		if (!m_loadingSpells)
		{
			LoadStageTimer stage("Loading spell data...");
			AddConsoleString(std::string("Loading spell data..."));
			LoadSpellData();
			m_loadingSpells = true;
			return;
		}

		if (!m_loadingMonsters)
		{
			LoadStageTimer stage("Loading monsters...");
			AddConsoleString(std::string("Loading monsters..."));
			LoadMonsterData();
			m_loadingMonsters = true;
			return;
		}

		if (!m_buildingPathfindingGrid)
		{
			LoadStageTimer stage("Initializing pathfinding system...");
			AddConsoleString(std::string("Initializing pathfinding system..."));
			AddConsoleString(std::string("Pathfinding thread pool initialized with 4 workers"));

			//  Start Pathfinding system
			if (!g_pathfindingSystem)
			{
				g_pathfindingSystem = std::make_unique<PathfindingSystem>();
				g_pathfindingSystem->Init(std::string(""));
			}

			if (!g_WeatherSystem)
			{
				g_WeatherSystem = std::make_unique<WeatherSystem>();
				g_WeatherSystem->Init();
			}

			m_buildingPathfindingGrid = true;
		}
	}
	else
	{
		EndBusyFrame();
		return;
	}

	// 3D roofs from the roof tiles (needs the view groups built above).
	{
		LoadStageTimer stage("Building roofs...");
		RoofMeshes::Build();
	}

	{
		LoadStageTimer stage("Preparing animated models...");
		PrepareModelPaletteTextures();
	}

	EndBusyFrame();
	// Drop the original data's known stray objects before the pristine copy.
	ApplyOriginalDataFixes();
	// The world as a fresh start has it: a load resets to this first, so
	// loading in the same session matches loading after a restart.
	GameSerializer::CapturePristineWorld();
	// And all of it, before any game changes it: "Back to Main Menu" puts it back.
	GameSerializer::CaptureNewGameSnapshot();
	g_StateMachine->MakeStateTransition(STATE_TITLESTATE);
}

unsigned char LoadingState::ReadU8(istream &buffer)
{
	unsigned char thisData = 0;
	buffer.read(reinterpret_cast<char*>(&thisData), 1);
	return thisData;
}

unsigned short LoadingState::ReadU16(istream &buffer)
{
	unsigned short thisData;
	buffer.read((char*)&thisData, sizeof(unsigned short));
	return thisData;
}

unsigned int LoadingState::ReadU32(istream &buffer)
{
	unsigned int thisData;
	buffer.read((char*)&thisData, sizeof(unsigned int));
	return thisData;
}

char LoadingState::ReadS8(istream &buffer)
{
	char thisData;
	buffer.read((char*)&thisData, sizeof(char));
	return thisData;
}

short LoadingState::ReadS16(istream &buffer)
{
	short thisData;
	buffer.read((char*)&thisData, sizeof(short));
	return thisData;
}

int LoadingState::ReadS32(istream &buffer)
{
	int thisData;
	buffer.read((char*)&thisData, sizeof(int));
	return thisData;
}

void LoadingState::LoadVersion()
{
	FILE* u7versionfile = fopen("Data/version.txt", "r");
	if (u7versionfile == nullptr)
	{
		// choose a default?
		g_version = "v0.0.1";
		return;
	}

	char buffer[20];
	fgets(buffer, 20, u7versionfile);
	g_version = buffer;

	fclose(u7versionfile);
}

void LoadingState::LoadChunks()
{
	std::string dataPath = g_Engine->m_EngineConfig.GetString("data_path");

	//  Load data for all chunks first
	std::string loadingPath(dataPath);
	loadingPath.append("/STATIC/U7CHUNKS");
	FILE* u7chunksfile = fopen(loadingPath.c_str(), "rb");
	if (u7chunksfile == nullptr)
	{
		Log("Ultima VII files not found.  They should go into the Data/U7 folder.");
		m_loadingFailed = true;
		return;
	}

	//  Each chunk should be an ID associated with 16 arrays, each 16 unsigned chars deep.
	for (int i = 0; i < 3072; ++i)
	{
		for (int j = 0; j < 16; ++j)
		{
			for (int k = 0; k < 16; ++k)
			{
				unsigned short thisdata;
				//unsigned char frontend;
				//unsigned char backend;
				fread(&thisdata, sizeof(unsigned short), 1, u7chunksfile);

				unsigned int shapenum = thisdata & 0x3ff;
				unsigned int framenum = thisdata >> 10;

				g_ChunkTypeList[i][j][k] = thisdata;
			}

		}
	}
	fclose(u7chunksfile);
}

void LoadingState::LoadMap()
{
	std::string dataPath = g_Engine->m_EngineConfig.GetString("data_path");
	std::string loadingPath(dataPath);
	loadingPath.append("/STATIC/U7MAP");
	FILE* u7mapfile = fopen(loadingPath.c_str(), "rb");

	//  Untangle the map and chunk files into a single array.
	//  Create the map of chunk ids and chunk data
	int k = 0;
	int l = 0;
	int j = 0;
	int i = 0;
	for (k = 0; k < 12; ++k)
	{
		for (l = 0; l < 12; ++l)
		{
			for (j = 0; j < 16; ++j)
			{
				for (i = 0; i < 16; ++i)
				{
					unsigned short thisdata = 0;
					fread(&thisdata, sizeof(unsigned short), 1, u7mapfile);

					g_chunkTypeMap[l * 16 + i][k * 16 + j] = thisdata;
				}
			}
		}
	}
	fclose(u7mapfile);
}

void LoadingState::LoadIFIX()
{
	std::string dataPath = g_Engine->m_EngineConfig.GetString("data_path");
	std::string loadingPath(dataPath);
	loadingPath.append("/STATIC/");

	for (int superchunky = 0; superchunky < 12; ++superchunky)
	{
		for (int superchunkx = 0; superchunkx < 12; ++superchunkx)
		{
			PumpBusyFrame();
			std::stringstream ss;
			int thissuperchunk = superchunkx + (superchunky * 12);
			if (thissuperchunk < 16)
			{
				ss << "U7IFIX0" << std::hex << thissuperchunk;
			}
			else
			{
				ss << "U7IFIX" << std::hex << thissuperchunk;
			}
			std::string s = ss.str();

            std::transform(s.begin(), s.end(), s.begin(), ::toupper);

						s.insert(0, loadingPath.c_str());

			FILE* u7thisifix = fopen(s.c_str(), "rb");

            if(u7thisifix == nullptr)
            {
                int stopper = 0;
            }

			//  Even though these files don't have an .flx description,
			//  these are flex files.  Flex files have a header of 80 bytes,
			//  which is the same for every file: "Ultima VII Data File (C) 1992 Origin Inc."
			char header[80];
			fread(&header, sizeof(char), 80, u7thisifix);

			//  This is followed two unsigned ints.  The first unsigned int is always the same, so we can ignore it.
			//  The second is the number of g_objecTable in the file.
			unsigned int throwaway;
			unsigned int entrycount;
			fread(&throwaway, sizeof(unsigned int), 1, u7thisifix);
			fread(&entrycount, sizeof(unsigned int), 1, u7thisifix);

			//  Now we have ten unsigned ints worth of data that we can ignore.
			for (int i = 0; i < 10; ++i)
			{
				fread(&throwaway, sizeof(unsigned int), 1, u7thisifix);
			}

			struct entrydata
			{
				unsigned int offest;
				unsigned int length;
			};

			unordered_map<unsigned int, entrydata> entrymap;
			//  Now we have the data we want.  Each entry is 8 bytes long.
			for (unsigned int i = 0; i < entrycount; ++i)
			{
				entrydata thisentry;
				fread(&thisentry.offest, sizeof(unsigned int), 1, u7thisifix);
				fread(&thisentry.length, sizeof(unsigned int), 1, u7thisifix);
				entrymap[i] = thisentry;
			}

			struct ShapeFrameIndex
			{
				unsigned int shape;
				unsigned int frame;
			};

			struct objectdata
			{
				ShapeFrameIndex shapeframe;
				char chunkx;
				char chunky;
			};

			//  Now, having processed the header, we can process the, you know, data.
			for (int chunky = 0; chunky < 16; ++chunky)
			{
				for (int chunkx = 0; chunkx < 16; ++chunkx)
				{
					int thischunk = chunkx + (chunky * 16);

					entrydata thisentry = entrymap[thischunk];
					if (thisentry.offest == 0)
					{
						continue; // Offset of 0 means no object here.
					}
					else
					{
						unsigned short* locationdata;
						locationdata = (unsigned short*)malloc(sizeof(unsigned short) * (thisentry.length / 2));
						fseek(u7thisifix, thisentry.offest * sizeof(char), SEEK_SET);
						fread(locationdata, sizeof(unsigned char), thisentry.length, u7thisifix);

						for (unsigned int w = 0; w < (thisentry.length / 2); w += 2)
						{
							unsigned short thisLocationData = locationdata[w];
							unsigned short shapeData = locationdata[w + 1];

							int shape = shapeData & 0x3ff;
							int frame = (shapeData >> 10) & 0x1f;

							int y = thisLocationData & 0xf;
							int x = (thisLocationData >> 4) & 0xf;
							int z = (thisLocationData >> 8) & 0xf;

							int nextId = GetNextID();
							AddObject(shape, frame, nextId, (superchunkx * 256) + (chunkx * 16) + x, z, (superchunky * 256) + (chunky * 16) + y);

							int stopper = 0;
						}
					}
				}
			}

			int stopper = 0;
			fclose(u7thisifix);
		}
	}
}

void LoadingState::LoadRoofImages(const std::string& filename)
{
	// should generate any missing roofs

	std::ifstream file(filename);
	if (!file.is_open())
	{
		AddConsoleString("WARNING: Could not open roof images load file: " + filename, YELLOW);
		return;
	}
	std::string line;
	std::getline(file, line);  // Skip header line

	int loadedCount = 0;
	int lineNum = 1;
	while (std::getline(file, line))
	{
		lineNum++;

		// Skip empty lines
		if (line.empty())
			continue;

		std::vector<size_t> commaPositions = findUnquotedCommas(line);
		std::vector<std::string> columns;
		size_t start = 0;
		for (size_t commaPos : commaPositions)
		{
			columns.push_back(line.substr(start, commaPos - start));
			start = commaPos + 1;
		}
		columns.push_back(line.substr(start));  // Last column after last comma
		if (columns.empty() || columns.size() < 11)
		{
			DebugPrint("WARNING: Invalid format in roof images load file at line " + std::to_string(lineNum) + ": " + line);
			continue;
		}

		try
		{
			int objId = std::stoi(columns[0]);
			std::string action = columns[1];
			std::string objtype = columns[2];
			int offsetx = std::stoi(columns[3]);
			int offsety = std::stoi(columns[4]);
			int offsetz = std::stoi(columns[5]);
			int tilesizex = std::stoi(columns[6]);
			int tilesizez = std::stoi(columns[7]);
			int bordersize = std::stoi(columns[8]);
			int tilecountx = std::stoi(columns[9]);
			int tilecountz = std::stoi(columns[10]);

			if (action == "bakeimage")
			{
				if (objtype == "roof")
				{
					// Disabled with morph roofs — composites of iso tiles for GLB UVs.
					continue;
				}
				else if (objtype == "shapeframes")
				{
					// Legacy: multi-frame anim uses native SHAPES.VGA frames + TFA isAnimated.
					// No longer bake Images/shapesprite strips.
					continue;
				}
				else
				{
					//DebugPrint("WARNING: Unknown object type in roof images load file at line " + std::to_string(lineNum) + ": " + objtype);
					continue;
				}
			}
			else if (action == "morphanim")
			{
				if (objtype == "flat")
				{
					// Optional: reinforce frame count from CSV (animation is SetFrame, not UV strips).
					MorphAnimFlat(objId, offsetx, tilecountx);
				}
				else
				{
					//DebugPrint("WARNING: Unknown object type in roof images load file at line " + std::to_string(lineNum) + ": " + objtype);
					continue;
				}
			}
			else
			{
				//DebugPrint("WARNING: Unknown action in roof images load file at line " + std::to_string(lineNum) + ": " + action);
				continue;
			}
			loadedCount++;
		}
		catch (const std::exception&)
		{
			DebugPrint("WARNING: Failed to parse room image on line " + std::to_string(lineNum) + ": " + line);
			continue;
		}
	}
	
	file.close();
	DebugPrint("Processed " + std::to_string(loadedCount) + " roof images commands from " + filename);
}

void LoadingState::LoadRoofMorphs(const std::string& filename)
{
	// initialize roof drawing system

	std::ifstream file(filename);
	if (!file.is_open())
	{
		AddConsoleString("WARNING: Could not open roof load file: " + filename, YELLOW);
		return;
	}
	std::string line;
	std::getline(file, line);  // Skip header line

	int loadedCount = 0;
	int lineNum = 1;
	while (std::getline(file, line))
	{
		lineNum++;

		// Skip empty lines
		if (line.empty())
			continue;

		std::vector<size_t> commaPositions = findUnquotedCommas(line);
		std::vector<std::string> columns;
		size_t start = 0;
		for (size_t commaPos : commaPositions)
		{
			columns.push_back(line.substr(start, commaPos - start));
			start = commaPos + 1;
		}
		columns.push_back(line.substr(start));  // Last column after last comma
		//AddConsoleString("WARNING: CSV Column Count " + std::to_string(columns.size()) + ": " + line, YELLOW);
		if (columns.empty() || columns.size() < 12)
		{
			DebugPrint("WARNING: Invalid format in roof images load file at line " + std::to_string(lineNum) + ": " + line);
			continue;
		}


		try
		{
			int objId = std::stoi(columns[0]);
			std::string action = columns[1];
			int shapeNum = std::stoi(columns[2]);
			int frameNum = std::stoi(columns[3]);
			float posX = std::stof(columns[4]);
			float posY = std::stof(columns[5]);
			float posZ = std::stof(columns[6]);
			float nudgeX = std::stof(columns[7]);
			float nudgeY = std::stof(columns[8]);
			float nudgeZ = std::stof(columns[9]);
			std::string modelPath = columns[10];
			std::string imagePath = columns[11];

			if (action == "hide")
			{
				HideObject(shapeNum, frameNum, posX, posY, posZ);
			}
			else if (action == "morphobj")
			{
				MorphObject(shapeNum, frameNum, posX, posY, posZ, nudgeX, 0.0, nudgeZ, modelPath, imagePath, ShapeDrawType::OBJECT_DRAW_CUSTOM_MESH);
			}
			else if (action == "morphroof")
			{
				MorphRoof(objId, shapeNum, frameNum, posX, posY, posZ, nudgeX, 0.0, nudgeZ);
			}

			loadedCount++;
		}
		catch (const std::exception&)
		{
			AddConsoleString("WARNING: Failed to parse roof morphs on line " + std::to_string(lineNum) + ": " + line, YELLOW);
			continue;
		}
	}

	file.close();
	DebugPrint("Processed " + std::to_string(loadedCount) + " roof load commands from " + filename);
}

void LoadingState::LoadFaces()
{
	std::string dataPath = g_Engine->m_EngineConfig.GetString("data_path");
	std::string loadingPath(dataPath);
	loadingPath.append("/STATIC/FACES.VGA");
	ifstream shapesFile(loadingPath.c_str(), ios::binary);

	if(shapesFile.fail())
	{
		Log("Ultima VII files not found.  They should go into the Data/U7 folder.");
		m_loadingFailed = true;
		return;
	}

	struct frameData
	{
		unsigned int fileOffset;
		short W2;
		short W1;
		short H1;
		short H2;
		unsigned int width;
		unsigned int height;
		int xDrawOffset;
		int yDrawOffset;
	};

	stringstream shapes;
	shapes << shapesFile.rdbuf();
	shapesFile.close();

	vector<LoadingState::FLXEntryData> shapeEntryMap = ParseFLXHeader(shapes);

	for (int thisShape = 0; thisShape < shapeEntryMap.size(); ++thisShape)
	{
		PumpBusyFrame();
		//  The next 874 entries (150-1023) are objects.

		//  Read the shape data.
		int thisOffset = shapeEntryMap[thisShape].offset;
		int thisLength = shapeEntryMap[thisShape].length;
		if(thisOffset == 0 && thisLength == 0)
		{
			continue; //  No data for this shape.
		}

		shapes.seekg(thisOffset);
		unsigned int headerStart = shapes.tellg();
		unsigned int firstData = ReadU32(shapes);

		//  If the first data is the same as the length of the shape entry, then this entry is run-length encoded.
		if (firstData == shapeEntryMap[thisShape].length)
		{
			//  Next four bytes tell length of the header.
			unsigned int headerLength = ReadU32(shapes);
			unsigned int frameCount = ((headerLength - 4) / 4);
			std::vector<frameData> frameOffsets;
			frameOffsets.resize(frameCount);
			frameOffsets[0].fileOffset = 0;
			for (unsigned int i = 1; i < frameCount; ++i)
			{
				frameOffsets[i].fileOffset = ReadU32(shapes);
			}

			//  Read the frame data.
			for (unsigned int i = 0; i < frameCount; ++i)
			{
				ShapeData& shapeData = g_shapeTable[thisShape][i];
				//  Seek to the start of this frame's data.
				if (i > 0)
				{
					shapes.seekg(headerStart + frameOffsets[i].fileOffset);
				}

				frameOffsets[i].W2 = ReadS16(shapes);
				frameOffsets[i].W1 = ReadS16(shapes);
				frameOffsets[i].H1 = ReadS16(shapes);
				frameOffsets[i].H2 = ReadS16(shapes);

				frameOffsets[i].height = frameOffsets[i].H1 + frameOffsets[i].H2 + 1;
				frameOffsets[i].width = frameOffsets[i].W2 + frameOffsets[i].W1 + 1;

				frameOffsets[i].xDrawOffset = frameOffsets[i].W2;
				frameOffsets[i].yDrawOffset = frameOffsets[i].H2;

				shapeData.CreateDefaultTexture();
				Image tempImage = GenImageColor(frameOffsets[i].width, frameOffsets[i].height, Color{ 0, 0, 0, 0 });
				//  Read each span.  Spans can be either RLE or raw pixel data.
				while (true)
				{
					unsigned short blockData = ReadU16(shapes);
					unsigned short spanLength = blockData >> 1;
					unsigned short spanType = blockData & 1;

					if (blockData == 0)
					{
						break; //  There are no more spans; we're done with this frame.
					}

					short xStart = ReadS16(shapes);
					short yStart = ReadS16(shapes);
					xStart += frameOffsets[i].width - frameOffsets[i].xDrawOffset - 1;
					yStart += frameOffsets[i].height - frameOffsets[i].yDrawOffset - 1;

					int paletteNumber = 0;

					if (spanType == 0) // Not RLE, raw pixel data.
					{
						for (int i = 0; i < spanLength; ++i)
						{
							unsigned char Value = ReadU8(shapes);
							ImageDrawPixel(&tempImage, xStart + i, yStart, m_palettes[paletteNumber][Value]);
						}
					}
					else // RLE.
					{
						int endX = xStart + spanLength;

						while (xStart < endX)
						{
							unsigned char runData = ReadU8(shapes);
							int runLength = runData >> 1;
							int runType = runData & 1;

							if (runType == 0) // Once again, non-RLE
							{
								for (int i = 0; i < runLength; ++i)
								{
									unsigned char Value = ReadU8(shapes);
									ImageDrawPixel(&tempImage, xStart + i, yStart, m_palettes[paletteNumber][Value]);
								}
							}
							else
							{
								unsigned char Value = ReadU8(shapes);
								for (int i = 0; i < runLength; ++i)
								{
									ImageDrawPixel(&tempImage, xStart + i, yStart, m_palettes[paletteNumber][Value]);
								}
							}
							xStart += runLength;
						}
					}
				}
				g_ResourceManager->AddTexture(tempImage, "U7FACES" + std::to_string(thisShape) + std::to_string(i));
				//shapeData.SetDefaultTexture(tempImage);
			}

			continue;
		}
		else  //  This entry is not encoded.
		{

		}


	}

	shapesFile.close();
}

void LoadingState::MakeMap()
{
	g_World.resize(3072);
	for (int i = 0; i < 3072; ++i)
	{
		g_World[i].resize(3072);
	}

	//  Now, finally, we can create the world map.
	for (int i = 0; i < 192; ++i)
	{
		for (int j = 0; j < 192; ++j)
		{
			PumpBusyFrame();
			int chunkid = g_chunkTypeMap[i][j];
			for (int k = 0; k < 16; ++k)
			{
				for (int l = 0; l < 16; ++l)
				{
					unsigned int thisdata = g_ChunkTypeList[chunkid][l][k];
					g_World[j * 16 + l][i * 16 + k] = g_ChunkTypeList[chunkid][l][k];
					
					unsigned short shapenum = thisdata & 0x3ff;
					unsigned short framenum = (thisdata >> 10) & 0x1f;

					if (shapenum >= 150)
					{
						int nextId = GetNextID();
						AddObject(shapenum, framenum, nextId, (i * 16 + k), 0, (j * 16 + l));
					}
				}
			}
		}
	}
}

void LoadingState::ParseIREGFile(stringstream& ireg, int superchunkx, int superchunky)
{
	// Exult Game_map::read_ireg_objects — entry length byte then payload.
	// Critical fixes vs the old parser:
	//  - Length 0/1 end a nested container (or no-op at top level); previously
	//    every non-6/12/18 length popped the stack AND skipped no payload bytes,
	//    which desynced the stream after padding zeros.
	//  - Length 18 is a spellbook and must be *created*. The old code read it
	//    into a buffer then read another 18 bytes (dropping the cheat-room
	//    spellbook and the objects that followed).
	//  - Lengths 10/13/14 are valid object records (flags / bodies).
	unsigned char entryBuffer[32];
	unsigned char entryLength = 0;
	vector<int> containerStack;

	auto readLift = [](unsigned char zByte) -> float {
		// Standard U7: high nibble is lift (Exult nibble_swap then & 0xf for
		// non-extended entries yields the same high nibble).
		return static_cast<float>((zByte >> 4) & 0x0f);
	};

	// Shape 961 = barge (carts, wagons, ships). Children are cart parts / props that
	// must stay visible in the world — not hidden as m_isContained inventory.
	// Do NOT call AddObjectToInventory for these: that helper voids the child
	// (UnassignObjectChunk, park at -1000, m_Visible=false, m_isContained=true).
	auto isBargeShape = [](int shapenum) -> bool {
		return shapenum == 961;
	};

	auto parentIsBarge = [&]() -> U7Object* {
		if (containerStack.empty())
			return nullptr;
		U7Object* parent = GetObjectFromID(containerStack.back());
		if (parent && isBargeShape(parent->m_ObjectType))
			return parent;
		return nullptr;
	};

	auto attachBargeMember = [](U7Object* barge, U7Object* member, int memberId) {
		if (!barge || !member)
			return;
		barge->m_isContainer = true;
		barge->m_inventory.push_back(memberId);
		member->m_containingObjectId = barge->m_ID;
		member->m_isContained = false;
		// Keep world chunk assignment and visibility from AddObject().
		barge->InvalidateWeightCache();
	};

	for (entryLength = ReadU8(ireg); !ireg.eof(); entryLength = ReadU8(ireg))
	{
		// --- Markers (Exult: !entlen || entlen == 1) ---
		// Inside a container both 0 and 1 end the nested list. At top level,
		// bare 0 bytes are padding between entries (common in INITGAME ireg).
		if (entryLength == 0 || entryLength == 1)
		{
			if (!containerStack.empty())
				containerStack.pop_back();
			continue;
		}
		if (entryLength == 2)
		{
			// Ready-slot index id (equipment); soak and ignore for now.
			ReadU8(ireg);
			ReadU8(ireg);
			continue;
		}

		// Known object payloads. Length 10 = simple object + flag byte (rare in
		// BG INITGAME but required for save compatibility). 13/14 = bodies.
		const bool knownLen =
			entryLength == 6 || entryLength == 10 || entryLength == 12 ||
			entryLength == 13 || entryLength == 14 || entryLength == 18;
		if (!knownLen)
		{
			// Unknown — skip exactly entryLength bytes so the stream stays synced.
			for (unsigned int i = 0; i < entryLength && !ireg.eof(); ++i)
				ReadU8(ireg);
			continue;
		}

		if (entryLength > sizeof(entryBuffer))
		{
			for (unsigned int i = 0; i < entryLength && !ireg.eof(); ++i)
				ReadU8(ireg);
			continue;
		}

		ireg.read((char*)entryBuffer, entryLength);

		//  The first four bytes are always the position (either the world or gump position) of the object and its
		//  shape and frame data.

		int x = entryBuffer[0];
		int y = entryBuffer[1];

		int chunkx = x >> 4;
		int chunky = y >> 4;
		int intx = x & 0x0f;
		int inty = y & 0x0f;

		int actualx = 0;
		int actualy = 0;
		U7Object* bargeParent = parentIsBarge();
		if (bargeParent)
		{
			// Barge members store the low 8 bits of absolute world X/Z; the high
			// bits come from the barge's own position (Exult barge nesting).
			const int bx = static_cast<int>(floorf(bargeParent->m_Pos.x));
			const int bz = static_cast<int>(floorf(bargeParent->m_Pos.z));
			actualx = (bx & ~0xff) | (x & 0xff);
			actualy = (bz & ~0xff) | (y & 0xff);
		}
		else if (!containerStack.empty())
		{
			// True inventory / gump coords (chest, bag, etc.).
			actualx = x;
			actualy = y;
		}
		else
		{
			actualx = (superchunkx * 256) + (chunkx * 16) + intx;
			actualy = (superchunky * 256) + (chunky * 16) + inty;
		}

		if (actualx == 973 && actualy == 2295)
		{
			int stopper = 0;
		}

		if (actualx == 972 && actualy == 2291)
		{
			int stopper = 0;
		}

		if (actualx == 968 && actualy == 2296)
		{
			int stopper = 0;
		}


		// Exult: shnum = entry[2] + 256*(entry[3]&3); frnum = entry[3]>>2
		const int shape = entryBuffer[2] + 256 * (entryBuffer[3] & 3);
		const int frame = entryBuffer[3] >> 2;

		if (entryLength == 6 || entryLength == 10 ||
		    entryLength == 13 || entryLength == 14)
		{
			// Simple object (6/10) or body (13/14). Lift is high nibble of the
			// lift byte — index 4 for 6/10, index 9/10 for bodies.
			unsigned char zByte = entryBuffer[4];
			if (entryLength == 13)
				zByte = entryBuffer[9];
			else if (entryLength == 14)
				zByte = entryBuffer[10];
			const float lift1 = readLift(zByte);
			const int quality = entryBuffer[5];

			const int objectId = GetNextID();
			U7Object* newObject = AddObject(shape, frame, objectId, actualx, lift1, actualy);
			newObject->m_Quality = quality;

			if (shape == 607)
			{
				newObject->m_Visible = false;
			}

			if (bargeParent)
			{
				// Cart/wagon/ship parts: live in the world on the barge footprint.
				attachBargeMember(bargeParent, newObject, objectId);
			}
			else if (!containerStack.empty())
			{
				newObject->m_InventoryPos = { static_cast<float>(actualx), static_cast<float>(actualy)};
				newObject->m_isContained = true;
				newObject->m_containingObjectId = containerStack.back();
				GetObjectFromID(containerStack.back())->AddObjectToInventory(objectId);
			}
			continue;
		}
		else if (entryLength == 18)
		{
			// Spellbook (shape 761). Circles occupy bytes 4-8 and 10-13; lift at 9.
			const float lift1 = readLift(entryBuffer[9]);
			const int objectId = GetNextID();
			U7Object* newObject = AddObject(shape, frame, objectId, actualx, lift1, actualy);
			// Spells: circles 0-4 in bytes 4-8, circles 5-8 in bytes 10-13 (Exult read_ireg_objects).
			if (newObject)
			{
				for (int i = 0; i < 5; ++i)
					newObject->m_spellCircles[i] = entryBuffer[4 + i];
				for (int i = 0; i < 4; ++i)
					newObject->m_spellCircles[5 + i] = entryBuffer[10 + i];
			}
			if (bargeParent)
			{
				attachBargeMember(bargeParent, newObject, objectId);
			}
			else if (!containerStack.empty())
			{
				newObject->m_InventoryPos = { static_cast<float>(actualx), static_cast<float>(actualy)};
				newObject->m_isContained = true;
				newObject->m_containingObjectId = containerStack.back();
				GetObjectFromID(containerStack.back())->AddObjectToInventory(objectId);
			}
			continue;
		}
		else if (entryLength == 12) //  Container or Egg
		{
			// Exult: type = entry[4] + 256*entry[5]; type==0 means empty.
			const unsigned int type = entryBuffer[4] + 256u * entryBuffer[5];
			unsigned char quality = entryBuffer[7]; // Byte 8
			unsigned char z = entryBuffer[9]; // Byte 10

			const float lift1 = readLift(z);

			int id = GetNextID();
			if (id == 231164)
			{
				int stopper = 0;
			}

			U7Object* thisObject = AddObject(shape, frame, id, actualx, lift1, actualy);
			thisObject->m_Quality = quality;

			//  Egg or container?  01 Egg, 00 container.
			if (shape == 607)
			{
				//thisObject->m_Visible = false;
			}
			// Shape 275 is the egg. Missile (itype 6) and button (itype 10) traps are
			// also hatchable, usually shape 200, and use the same 12-byte record.
			// Shape 200 itype 1 drops a fire, poison, or sleep field. Shape 200
			// itype 5 function 1727 is a script-447 damage plate. The Black
			// Gate (305) stays an ordinary object. Moongates (776, 777) stay
			// ordinary visible objects too, but keep their egg record: in the
			// original the gate itself hatches when the Avatar steps into it.
			const int itypeLow = (static_cast<int>(entryBuffer[4]) | (static_cast<int>(entryBuffer[5]) << 8)) & 0x0f;
			const int data2Low = static_cast<int>(entryBuffer[10]) | (static_cast<int>(entryBuffer[11]) << 8);
			const bool hatchable = shape >= 0 && shape < 1024
				&& g_objectDataTable[shape].m_shapeType == kTfaShapeClassHatchable;
			const bool ordinaryHatchable = shape == 305 || shape == 776 || shape == 777;
			const bool fieldPlate = hatchable && !ordinaryHatchable && shape != 275 && itypeLow == 1;
			const bool damagePlate = hatchable && !ordinaryHatchable && shape != 275
				&& itypeLow == 5 && data2Low == 1727;
			const bool combatEgg = itypeLow == 6 || itypeLow == 10 || fieldPlate || damagePlate;
			const bool gateEgg = hatchable && (shape == 776 || shape == 777) && type != 0;
			if (shape == 275 || (hatchable && combatEgg) || gateEgg)
			{
				if (gateEgg)
				{
					thisObject->m_isGateEgg = true;
				}
				else
				{
					thisObject->m_UnitType = U7Object::UnitTypes::UNIT_TYPE_EGG;
					// Shape 275 stays visible while eggs are being debugged.
					// Shape 200 keeps the art AddObject already set.
					if (shape == 275)
						thisObject->m_Visible = true;
					if (shape == 200 && thisObject->m_name.empty())
						thisObject->m_name = g_objectDataTable[shape].m_name;
					thisObject->m_Pos = {float(actualx), lift1, float(actualy)};
				}

				EggData& egg = thisObject->m_eggData;

				// Exult itype word: bytes 4-5
				//  bits 0-3 type, 4-6 criteria, 7 nocturnal, 8 once, 9 hatched,
				//  10-14 distance, 15 auto_reset
				const uint16_t itype = static_cast<uint16_t>(entryBuffer[4])
					| (static_cast<uint16_t>(entryBuffer[5]) << 8);
				const uint8_t prob = entryBuffer[6];
				const uint16_t data1 = static_cast<uint16_t>(entryBuffer[7])
					| (static_cast<uint16_t>(entryBuffer[8]) << 8);
				const uint16_t data2 = static_cast<uint16_t>(entryBuffer[10])
					| (static_cast<uint16_t>(entryBuffer[11]) << 8);
				const uint8_t specVal = entryBuffer[7];

				// Display frame maps to our EggType enum (teleporter=frame 5, path=6, …).
				// Exult stores type in itype&0xf (teleport=7, weather=8); frame stays the visual id.
				egg.m_type = static_cast<EggType>(frame);
				const int itypeType = itype & 0x0f;
				if (itypeType == 7 || itypeType == 11) // teleport / intermap
				{
					egg.m_type = EggType::Teleporter;
				}
				else if (itypeType == 8) // Exult Egg_types::weather
				{
					egg.m_type = EggType::Weather;
				}
				else if (itypeType == 9 || (itypeType == 7 && frame == 6))
				{
					egg.m_type = EggType::Path;
				}
				// Path eggs are shape 275 frame 6 (Exult remaps teleport+frame6 → path).
				if (shape == 275 && frame == 6 && itypeType != 6 && itypeType != 10)
				{
					egg.m_type = EggType::Path;
				}

				// Frame is the trap's facing art. The behavior comes from itype.
				// Missile eggs ignore the hatched bit so they can fire again.
				if (itypeType == 6)
				{
					egg.m_type = EggType::Missile;
					egg.m_missileWeapon = static_cast<int>(data1);
					egg.m_missileDir = static_cast<uint8_t>(data2 & 0xff);
					egg.m_missileDelay = static_cast<uint8_t>(data2 >> 8);
				}
				else if (itypeType == 10)
				{
					egg.m_type = EggType::Button;
					egg.m_buttonRadius = static_cast<uint8_t>(data1 & 0xff);
				}
				else if (itypeType == 1)
				{
					// The frame is the picture. Itype 1 is a monster egg.
					// A shape-275 frame 7 would otherwise be read as usecode.
					egg.m_type = EggType::MonsterSpawner;
				}
				else if (itypeType == 5)
				{
					// Itype 5 is a usecode egg. Frame 0 would be a monster egg,
					// and frame 3 would be a voice egg. Shape 200 damage plates
					// (function 1727) land here too.
					egg.m_type = EggType::Usecode;
				}

				egg.m_probability = prob;
				egg.m_criteria = static_cast<EggCriteria>((itype >> 4) & 0x07);
				egg.m_distance = static_cast<uint8_t>((itype >> 10) & 0x1f);
				egg.m_nocturnal = ((itype >> 7) & 1) != 0;
				egg.m_onceOnly = ((itype >> 8) & 1) != 0;
				egg.m_hasTriggered = ((itype >> 9) & 1) != 0;
				egg.m_autoReset = ((itype >> 15) & 1) != 0;
				// Exult forces the hatched bit off for missile eggs so they can re-arm.
				if (egg.m_type == EggType::Missile)
					egg.m_hasTriggered = false;

				// Specific value (speech #, usecode param, path/teleport quality, etc.)
				egg.m_specificValue = specVal;

				// Weather eggs: data1 low = weather ID 0–6, high = duration minutes.
				if (egg.m_type == EggType::Weather || itypeType == 8)
				{
					egg.m_type = EggType::Weather;
					egg.m_specificValue = static_cast<uint8_t>(data1 & 0xff);
					egg.m_durationMinutes = static_cast<uint8_t>((data1 >> 8) & 0xff);
				}

				// Usecode special case
				if (egg.m_type == EggType::Usecode)
				{
					egg.m_usecodeFunc = data2;
				}

				// Path eggs: quality is the destination id teleporters jump to.
				if (egg.m_type == EggType::Path)
				{
					thisObject->m_Quality = data1 & 0xff;
					egg.m_specificValue = static_cast<uint8_t>(data1 & 0xff);
				}

				// Teleporter eggs: quality 255 → jump to absolute coords; else path egg id.
				// Superchunk is 256 tiles in this engine (12 schunks * 256 = 3072).
				if (egg.m_type == EggType::Teleporter)
				{
					thisObject->m_Quality = data1 & 0xff;
					egg.m_specificValue = static_cast<uint8_t>(data1 & 0xff);
					if (itypeType == 11)
					{
						egg.m_destMap = data1 & 0xff; // intermap map number
					}
					const int schunk = (data1 >> 8) & 0xff;
					const float destX = static_cast<float>((schunk % 12) * 256 + (data2 & 0xff));
					const float destZ = static_cast<float>((schunk / 12) * 256 + (data2 >> 8));
					// 12-byte IREG has no data3; dest lift stays 0 unless extended later.
					egg.m_teleportDest = Vector3{ destX, 0.0f, destZ };
				}

				// Voice eggs: data1 low byte is the speech number in U7SPEECH.SPC.
				if (egg.m_type == EggType::Voice)
				{
					const int clip = SpeechClipIndex(egg.m_specificValue);
					if (clip >= 0)
						egg.m_audioFile = BuildU7VoicePath(clip);
				}

				// Jukebox: data1 low byte is the music track. Bit 0 of the high
				// byte loops the track while the Avatar stays inside.
				if (egg.m_type == EggType::Jukebox)
				{
					egg.m_specificValue = static_cast<uint8_t>(data1 & 0xff);
					egg.m_durationMinutes = static_cast<uint8_t>((data1 >> 8) & 0x01);
				}

				// Monster spawner specific data 
				if (egg.m_type == EggType::MonsterSpawner)
				{
					// Per u7tech.txt layout for monster eggs (type 1):
					//   data1 (bytes 7-8): mode (align b0-1 + count b2-7), workType
					//   data2 (bytes 10-11): creature shape+frame
					uint8_t mode = entryBuffer[7];
					uint8_t workType = entryBuffer[8];
					egg.m_monsterAlignment = mode & 0x03;
					egg.m_monsterWorkType = workType;

					int countFromMode = (mode >> 2) & 0x3f;
					egg.m_spawnCount = (countFromMode > 0) ? countFromMode : 1;

					// Prefer creature shape directly from data2 when present (e.g. 0x0202 = 514 for headless)
					unsigned short shapeWord = entryBuffer[10] | (entryBuffer[11] << 8);
					int sh = shapeWord & 0x3ff;
					int fr = (shapeWord >> 10) & 0x1f;
					if (sh >= 1 && sh < 1024) {
						egg.m_monsterShape = sh;
						egg.m_monsterFrame = fr;
					} else {
						egg.m_monsterShape = thisObject->m_Quality;
					}

					// Capture monster type index (0-64) for MONSTERS.DAT stats lookup when provided
					// (often the generic "quality" byte [7] numeric value was used by older code as index)
					if (specVal > 0 && specVal < 65) {
						egg.m_monsterTypeIndex = specVal;
					} else if (sh > 0 && sh < 65) {
						egg.m_monsterTypeIndex = sh;
					}

					// If we captured an index but monsterShape is still the small index, resolve it now
					if (egg.m_monsterShape > 0 && egg.m_monsterShape < 65 && egg.m_monsterShape < (int)g_monsterData.size()) {
						if (egg.m_monsterTypeIndex == 0) egg.m_monsterTypeIndex = egg.m_monsterShape;
						egg.m_monsterShape = g_monsterData[egg.m_monsterShape].m_shape;
					}

					if (egg.m_monsterShape < 0 || egg.m_monsterShape > 1023)
						egg.m_monsterShape = 0; 

					// Resolve the true dat record index (0-64 file order) by shape for accurate stats lookup.
					// (Eggs do not store a "type index"; data1's small value is packed count+align.
					//  We search after shape is known so debug/handle always get the right record, e.g. 36 for headless 514.)
					if (egg.m_monsterShape > 0)
					{
						egg.m_monsterTypeIndex = -1;
						for (size_t k = 0; k < g_monsterData.size(); ++k)
						{
							if (g_monsterData[k].m_shape == egg.m_monsterShape)
							{
								egg.m_monsterTypeIndex = (int)k;
								break;
							}
						}
					}

					if (actualx == 773 && actualy == 2087)
					{
						DebugPrint("MONSTER EGG @773,2087 parsed: typeIndex=" + std::to_string(egg.m_monsterTypeIndex) +
							" shape=" + std::to_string(egg.m_monsterShape) +
							" frame=" + std::to_string(egg.m_monsterFrame) +
							" count=" + std::to_string(egg.m_spawnCount) +
							" prob=" + std::to_string((int)egg.m_probability) +
							" align=" + std::to_string((int)egg.m_monsterAlignment) +
							" work=" + std::to_string((int)egg.m_monsterWorkType));
					}
				}
			}
			else
			{
				// 12-byte IREG is used for containers AND for hatchables / virtue
				// stones / other shapes that store extra fields. Only TFA class 6
				// may own following records; otherwise nearby ground objects are
				// swallowed into a fake backpack (GitHub #77).
				const bool isContainerShape = IsTfaContainerShape(thisObject->m_objectData);

				if (isContainerShape)
					thisObject->m_isContainer = true;

				if (bargeParent)
				{
					// Chest/crate (or other 12-byte part) on a barge: world-visible.
					attachBargeMember(bargeParent, thisObject, id);
				}
				else if (!containerStack.empty()) // Nested in a normal container.
				{
					thisObject->m_InventoryPos = { static_cast<float>(actualx), static_cast<float>(actualy)};
					thisObject->m_isContained = true;
					thisObject->m_containingObjectId = containerStack.back();
					GetObjectFromID(containerStack.back())->AddObjectToInventory(id);
				}

				if (isContainerShape)
				{
					// Exult: type != 0 means nested entries until a length-0/1
					// terminator. Peek so we don't push when the file moved on.
					const int emptytest = ireg.peek();
					const bool nextLooksLikeObject =
						emptytest == 6 || emptytest == 10 || emptytest == 12 ||
						emptytest == 13 || emptytest == 14 || emptytest == 18;
					if (type != 0 && nextLooksLikeObject)
						containerStack.push_back(id);
				}
			}
		}
	}
}

void LoadingState::CreateShapeTable()
{
	//  Load palette data
	ifstream palette;
	std::string dataPath = g_Engine->m_EngineConfig.GetString("data_path");
	std::string loadingPath(dataPath);
	loadingPath.append("/STATIC/PALETTES.FLX");
	palette.open(loadingPath.c_str(), ios::binary);
	if (!palette.good())
	{
		Log("Ultima VII files not found.  They should go into the Data/U7/blackgate folder.");
		throw("Ultima VII files not found.  They should go into the Data/U7/blackgate folder.");
	}

	vector<FLXEntryData> paletteEntryMap = ParseFLXHeader(palette);

	for(int i = 0; i < paletteEntryMap.size(); ++i)
	{
		if(paletteEntryMap[i].length == 0)
		{
			continue;
		}
		palette.seekg(paletteEntryMap[i].offset);
		unsigned char* paletteData = (unsigned char*)malloc(paletteEntryMap[1].length);
		palette.read((char*)paletteData, paletteEntryMap[1].length);

		std::array<Color, 256> thisPalette;
		//  Currently only loading the base palette.  Other palettes are for lighting effects.
		//  Keep original RGB for 244-254 so opaque glisten (gems) can use the runtime LUT.
		//  Translucent blood/glass get xform bake colors only when shape TFA says translucent
		//  (see GetU7ShapePixelColor) — do not overwrite the game palette here.
		for (int j = 0; j < 256; ++j)
		{
			unsigned char r = paletteData[j * 3];
			unsigned char g = paletteData[j * 3 + 1];
			unsigned char b = paletteData[j * 3 + 2];
			thisPalette[j].r = r * 4;
			thisPalette[j].g = g * 4;
			thisPalette[j].b = b * 4;
			thisPalette[j].a = 255;
		}
		thisPalette[255] = Color{ 0, 0, 0, 0 };

		m_palettes.push_back(thisPalette);

		// Runtime palette LUT is driven from the base game palette (entry 0)
		if (i == 0)
		{
			InitRuntimePalette(thisPalette);
		}
	}


	palette.close();

	//  Load shape data
	ifstream shapesFile;
	std::string shapePath = dataPath.append("/STATIC/SHAPES.VGA");
	shapesFile.open(shapePath.c_str(), ios::binary);

	stringstream shapes;
	shapes << shapesFile.rdbuf();
	shapesFile.close();

	vector<FLXEntryData> shapeEntryMap = ParseFLXHeader(shapes);

	bool test = true;

		//  The first 150 entries (0-149) are terrain textures.  They are not
	//  rle-encoded.  Splat them directly to the terrain texture.
	//  Also build a parallel index atlas (R = palette index) for live palette animation.
	Image tempImage = GenImageColor(2048, 256, WHITE);
	Image terrainIndexImage = GenImageColor(2048, 256, Color{ 0, 0, 0, 0 });
	for (int thisShape = 0; thisShape < 150; ++thisShape)
	{
		shapes.seekg(shapeEntryMap[thisShape].offset);
		int numFrames = shapeEntryMap[thisShape].length / 64;
		for (int thisFrame = 0; thisFrame < numFrames; ++thisFrame)
		{
			ShapeData& shapeData = g_shapeTable[thisShape][thisFrame];
			//Log("Processing Shape " + std::to_string(thisShape) + " Frame " + std::to_string(thisFrame), "anims.log");
			for (int i = 0; i < 8; ++i)
			{
				for (int j = 0; j < 8; ++j)
				{
					unsigned char Value = ReadU8(shapes);
					// Shape 12 is a debug terrain tile.
					if (thisShape == 12)
					{
						ImageDrawPixel(&tempImage, (thisShape * 8) + j, (thisFrame * 8) + i, BLACK);
						continue;
					}
					ImageDrawPixel(&tempImage, (thisShape * 8) + j, (thisFrame * 8) + i, m_palettes[0][Value]);
					ImageDrawPixel(&terrainIndexImage, (thisShape * 8) + j, (thisFrame * 8) + i, Color{ Value, 0, 0, 255 });
					// Track glisten pixels only (224-243); xform 244-254 stay fixed in the LUT.
					if (IsU7PaletteCycleIndex(Value))
					{
						shapeData.CaptureSpecialPaletteReferences(j, i, int(Value));
					}
				}
			}
		}
	}

	g_Terrain->UpdateTerrainTexture(tempImage);
	g_Terrain->SetTerrainIndexImage(terrainIndexImage);
	g_Terrain->Init();
	Log("Done creating terrain.");
	UnloadImage(tempImage);

	struct frameData
	{
		unsigned int fileOffset;
		short W2;
		short W1;
		short H1;
		short H2;
		unsigned int width;
		unsigned int height;
		int xDrawOffset;
		int yDrawOffset;
		int xDrawLeft;
		int yDrawAbove;
	};

	float profilingTime = GetTime();

	for (int thisShape = 150; thisShape < 1024; ++thisShape)
	{
		PumpBusyFrame();
		//  The next 874 entries (150-1023) are objects.

		//  Read the shape data.

		shapes.seekg(shapeEntryMap[thisShape].offset);
		unsigned int headerStart = shapes.tellg();
		unsigned int firstData = ReadU32(shapes);

		//  If the first data is the same as the length of the shape entry, then this entry is run-length encoded.
		if (firstData == shapeEntryMap[thisShape].length)
		{
			//  Next four bytes tell length of the header.
			unsigned int headerLength = ReadU32(shapes);
			unsigned int frameCount = ((headerLength - 4) / 4);
			std::vector<frameData> frameOffsets;
			frameOffsets.resize(frameCount);
			frameOffsets[0].fileOffset = 0;
			for (unsigned int i = 1; i < frameCount; ++i)
			{
				frameOffsets[i].fileOffset = ReadU32(shapes);
			}

			//Log("Shape " + std::to_string(thisShape) + " has " + std::to_string(frameCount) + " frames.", "anims.log");


			//  Read the frame data.
			for (unsigned int i = 0; i < frameCount; ++i)
			{
				//Log("Processing Shape " + std::to_string(thisShape) + " Frame " + std::to_string(i), "anims.log");
				int paletteNumber = 0;
				// if(thisShape == 508 || thisShape == 512 || (thisShape == 732 && (i == 4 || i == 5))) // Stained glass
				// {
				// 	paletteNumber = 11;
				// }
				// if(thisShape == 912) // Blood
				// {
				// 	paletteNumber = 11;
				// }

				ShapeData& shapeData = g_shapeTable[thisShape][i];
				//  Seek to the start of this frame's data.
				if (i > 0)
				{
					shapes.seekg(headerStart + frameOffsets[i].fileOffset);
				}

				frameOffsets[i].W2 = ReadS16(shapes);
				frameOffsets[i].W1 = ReadS16(shapes);
				frameOffsets[i].H1 = ReadS16(shapes);
				frameOffsets[i].H2 = ReadS16(shapes);

				frameOffsets[i].height = frameOffsets[i].H1 + frameOffsets[i].H2 + 1;
				frameOffsets[i].width = frameOffsets[i].W2 + frameOffsets[i].W1 + 1;

				frameOffsets[i].xDrawOffset = frameOffsets[i].W2;
				frameOffsets[i].yDrawOffset = frameOffsets[i].H2;
				frameOffsets[i].xDrawLeft = frameOffsets[i].W1;
				frameOffsets[i].yDrawAbove = frameOffsets[i].H1;
				//Log("shapeData.SetPixelOffset Shape " + std::to_string(thisShape) + " Frame " + std::to_string(i) + " setting offset " + std::to_string(frameOffsets[i].xDrawLeft) + " " + std::to_string(frameOffsets[i].yDrawAbove) + " setting offset2 " + std::to_string(frameOffsets[i].xDrawOffset) + " " + std::to_string(frameOffsets[i].yDrawOffset));
				shapeData.SetPixelOffset(frameOffsets[i].xDrawLeft, frameOffsets[i].yDrawAbove);

				shapeData.CreateDefaultTexture();
				Image tempImage = GenImageColor(frameOffsets[i].width, frameOffsets[i].height, Color{ 0, 0, 0, 0 });
				Image indexImage = GenImageColor(frameOffsets[i].width, frameOffsets[i].height, Color{ 0, 0, 0, 0 });
				bool wrotePaletteIndex = false;
				// TFA translucent: 244-254 bake as fixed xform colors, no GPU glisten for those indices.
				// Opaque (gems): 244-254 use original palette + runtime LUT rotation.
				const bool shapeIsTranslucent = g_objectDataTable[thisShape].m_isTranslucent;
				//  Read each span.  Spans can be either RLE or raw pixel data.
				while (true)
				{
					unsigned short blockData = ReadU16(shapes);
					unsigned short spanLength = blockData >> 1;
					unsigned short spanType = blockData & 1;

					if (blockData == 0)
					{
						break; //  There are no more spans; we're done with this frame.
					}

					short xStart = ReadS16(shapes);
					short yStart = ReadS16(shapes);
					xStart += frameOffsets[i].width - frameOffsets[i].xDrawOffset - 1;
					yStart += frameOffsets[i].height - frameOffsets[i].yDrawOffset - 1;

					if (spanType == 0) // Not RLE, raw pixel data.
					{
						for (int i = 0; i < spanLength; ++i)
						{
							unsigned char Value = ReadU8(shapes);
							Color bakeColor = GetU7ShapePixelColor(m_palettes[paletteNumber], Value, shapeIsTranslucent);
							ImageDrawPixel(&tempImage, xStart + i, yStart, bakeColor);
							ImageDrawPixel(&indexImage, xStart + i, yStart, Color{ Value, 0, 0, 255 });
							if (IsU7PaletteGlistenIndex(Value, shapeIsTranslucent))
							{
								wrotePaletteIndex = true;
								shapeData.CaptureSpecialPaletteReferences(xStart + i, yStart, Value);
							}
						}
					}
					else // RLE.
					{
						int endX = xStart + spanLength;

						while (xStart < endX)
						{
							unsigned char runData = ReadU8(shapes);
							int runLength = runData >> 1;
							int runType = runData & 1;

							if (runType == 0) // Once again, non-RLE
							{
								for (int i = 0; i < runLength; ++i)
								{
									unsigned char Value = ReadU8(shapes);
									Color bakeColor = GetU7ShapePixelColor(m_palettes[paletteNumber], Value, shapeIsTranslucent);
									ImageDrawPixel(&tempImage, xStart + i, yStart, bakeColor);
									ImageDrawPixel(&indexImage, xStart + i, yStart, Color{ Value, 0, 0, 255 });
									if (IsU7PaletteGlistenIndex(Value, shapeIsTranslucent))
									{
										wrotePaletteIndex = true;
										shapeData.CaptureSpecialPaletteReferences(xStart + i, yStart, Value);
									}
								}
							}
							else
							{
								unsigned char Value = ReadU8(shapes);
								for (int i = 0; i < runLength; ++i)
								{
									Color bakeColor = GetU7ShapePixelColor(m_palettes[paletteNumber], Value, shapeIsTranslucent);
									ImageDrawPixel(&tempImage, xStart + i, yStart, bakeColor);
									ImageDrawPixel(&indexImage, xStart + i, yStart, Color{ Value, 0, 0, 255 });
									if (IsU7PaletteGlistenIndex(Value, shapeIsTranslucent))
									{
										wrotePaletteIndex = true;
										shapeData.CaptureSpecialPaletteReferences(xStart + i, yStart, Value);
									}
								}
							}
							xStart += runLength;
						}
					}
				}
				shapeData.SetDefaultTexture(tempImage);
				// GPU index map for shapes with glisten pixels (opaque gems include 244-254).
				if (wrotePaletteIndex || !shapeData.m_palettePixels.empty())
				{
					shapeData.SetIndexTexture(indexImage);
				}
				else
				{
					UnloadImage(indexImage);
				}
			}

			// Native multi-frame animation cycles 0..frameCount-1 via SetFrame.
			const int animFrameCount = static_cast<int>(std::min(frameCount, 32u));
			for (int f = 0; f < animFrameCount; ++f)
			{
				g_shapeTable[thisShape][f].m_numFrames = animFrameCount;
			}

			continue;
		}
		else  //  This entry is not encoded.
		{

		}
	}

	ifstream file("Data/shapetable.dat");
	if (file.is_open())
	{
		for (int i = 150; i < 1024; ++i)
		{
			for (int j = 0; j < 32; ++j)
			{
				ShapeData& shapeData = g_shapeTable[i][j];
				shapeData.Deserialize(file);
			}
		}
		file.close();
	}

	DisableBodyPaletteAnimation();

	// Legacy ANIMFLAT was for UV sprite strips. Multi-frame anim is native SetFrame now.
	// Keep ANIMFLAT only when the shape uses the palette LUT path on a single texture.
	for (int i = 150; i < 1024; ++i)
	{
		for (int j = 0; j < 32; ++j)
		{
			ShapeData& shapeData = g_shapeTable[i][j];
			if (shapeData.GetDrawType() == ShapeDrawType::OBJECT_DRAW_ANIMFLAT
				&& !shapeData.HasPaletteAnimation())
			{
				shapeData.SetDrawType(ShapeDrawType::OBJECT_DRAW_FLAT);
				if (shapeData.IsValid())
				{
					shapeData.SetupDrawTypes();
				}
			}
		}
	}

	profilingTime = GetTime() - profilingTime;
	Log("Time to load shapes: " + std::to_string(profilingTime));
}

void LoadingState::LoadSprites()
{
	std::string dataPath = g_Engine->m_EngineConfig.GetString("data_path");
	std::string spritePath = dataPath + "/STATIC/SPRITES.VGA";

	ifstream spritesFile;
	spritesFile.open(spritePath.c_str(), ios::binary);

	if (!spritesFile.good())
	{
		Log("SPRITES.VGA not found at: " + spritePath);
		return;
	}

	stringstream sprites;
	sprites << spritesFile.rdbuf();
	spritesFile.close();

	vector<FLXEntryData> spriteEntryMap = ParseFLXHeader(sprites);

	Log("Loading " + std::to_string(spriteEntryMap.size()) + " sprite shapes from SPRITES.VGA");

	float profilingTime = GetTime();

	struct frameData
	{
		unsigned int fileOffset;
		short W2;
		short W1;
		short H1;
		short H2;
		unsigned int width;
		unsigned int height;
		int xDrawOffset;
		int yDrawOffset;
	};

	// Process each sprite shape (same format as SHAPES.VGA)
	for (int thisSprite = 0; thisSprite < spriteEntryMap.size() && thisSprite < 32; ++thisSprite)
	{
		PumpBusyFrame();
		if (spriteEntryMap[thisSprite].offset == 0 && spriteEntryMap[thisSprite].length == 0)
		{
			continue; // Empty entry
		}

		sprites.seekg(spriteEntryMap[thisSprite].offset);
		unsigned int headerStart = sprites.tellg();
		unsigned int firstData = ReadU32(sprites);

		// Check if RLE-encoded (same format as SHAPES.VGA)
		if (firstData == spriteEntryMap[thisSprite].length)
		{
			// Next four bytes tell length of the header
			unsigned int headerLength = ReadU32(sprites);
			unsigned int frameCount = ((headerLength - 4) / 4);

			std::vector<frameData> frameOffsets;
			frameOffsets.resize(frameCount);
			frameOffsets[0].fileOffset = 0;

			for (unsigned int i = 1; i < frameCount; ++i)
			{
				frameOffsets[i].fileOffset = ReadU32(sprites);
			}

			// Read each frame
			for (unsigned int frameNum = 0; frameNum < frameCount; ++frameNum)
			{
				// Seek to the start of this frame's data
				if (frameNum > 0)
				{
					sprites.seekg(headerStart + frameOffsets[frameNum].fileOffset);
				}

				frameOffsets[frameNum].W2 = ReadS16(sprites);
				frameOffsets[frameNum].W1 = ReadS16(sprites);
				frameOffsets[frameNum].H1 = ReadS16(sprites);
				frameOffsets[frameNum].H2 = ReadS16(sprites);

				frameOffsets[frameNum].height = frameOffsets[frameNum].H1 + frameOffsets[frameNum].H2 + 1;
				frameOffsets[frameNum].width = frameOffsets[frameNum].W2 + frameOffsets[frameNum].W1 + 1;

				frameOffsets[frameNum].xDrawOffset = frameOffsets[frameNum].W2;
				frameOffsets[frameNum].yDrawOffset = frameOffsets[frameNum].H2;

				const int frameW = static_cast<int>(frameOffsets[frameNum].width);
				const int frameH = static_cast<int>(frameOffsets[frameNum].height);
				Image spriteImage = GenImageColor(frameW, frameH, Color{0, 0, 0, 0});

				// Sparkle / snow-splash frames 21-27 on shape 0: keep VGA index for live palette tint.
				const bool keepLivePaletteIndex = (thisSprite == 0 && frameNum >= 21 && frameNum <= 27);
				// BG weather.c edge clouds use shape id 1026 (= SPRITES.VGA #2); keep indices
				// so RefreshLivePaletteSprites can track the runtime day/weather palette.
				const bool storeCloudIndexMap = (thisSprite == 2);
				int livePaletteIndex = -1;
				std::vector<int16_t> cloudIndices;
				if (storeCloudIndexMap)
				{
					cloudIndices.assign(static_cast<size_t>(frameW * frameH), static_cast<int16_t>(-1));
				}

				auto plotSpritePixel = [&](int px, int py, unsigned char Value)
				{
					if (px < 0 || py < 0 || px >= frameW || py >= frameH)
					{
						return;
					}
					if (keepLivePaletteIndex)
					{
						livePaletteIndex = Value;
						ImageDrawPixel(&spriteImage, px, py, Color{255, 255, 255, 255});
					}
					else
					{
						ImageDrawPixel(&spriteImage, px, py, m_palettes[0][Value]);
					}
					if (storeCloudIndexMap)
					{
						cloudIndices[static_cast<size_t>(py * frameW + px)] = static_cast<int16_t>(Value);
					}
				};

				// Read each span - same format as SHAPES.VGA
				while (true)
				{
					unsigned short blockData = ReadU16(sprites);
					unsigned short spanLength = blockData >> 1;
					unsigned short spanType = blockData & 1;

					if (blockData == 0)
					{
						break; // No more spans; done with this frame
					}

					short xStart = ReadS16(sprites);
					short yStart = ReadS16(sprites);
					xStart += frameW - frameOffsets[frameNum].xDrawOffset - 1;
					yStart += frameH - frameOffsets[frameNum].yDrawOffset - 1;

					if (spanType == 0) // Not RLE, raw pixel data
					{
						for (int i = 0; i < spanLength; ++i)
						{
							unsigned char Value = ReadU8(sprites);
							plotSpritePixel(xStart + i, yStart, Value);
						}
					}
					else // RLE
					{
						int endX = xStart + spanLength;

						while (xStart < endX)
						{
							unsigned char runData = ReadU8(sprites);
							int runLength = runData >> 1;
							int runType = runData & 1;

							if (runType == 0) // Non-RLE
							{
								for (int i = 0; i < runLength; ++i)
								{
									unsigned char Value = ReadU8(sprites);
									plotSpritePixel(xStart + i, yStart, Value);
								}
							}
							else // RLE - repeat single pixel
							{
								unsigned char Value = ReadU8(sprites);
								for (int i = 0; i < runLength; ++i)
								{
									plotSpritePixel(xStart + i, yStart, Value);
								}
							}
							xStart += runLength;
						}
					}
				}

				// Create texture from image
				Texture2D spriteTexture = LoadTextureFromImage(spriteImage);

				// Store in sprite table
				SpriteFrame frame;
				frame.image = spriteImage;
				frame.texture = spriteTexture;
				frame.width = frameW;
				frame.height = frameH;
				frame.xOffset = frameOffsets[frameNum].xDrawOffset;
				frame.yOffset = frameOffsets[frameNum].yDrawOffset;
				frame.livePaletteIndex = livePaletteIndex;
				frame.paletteIndices = std::move(cloudIndices);

				g_spriteTable[thisSprite].push_back(frame);
			}
		}
	}

	profilingTime = GetTime() - profilingTime;
	Log("Time to load sprites: " + std::to_string(profilingTime));

	// Cloud shadows (BG id 1026 / SPRITES #2) track the live day palette.
	RefreshLivePaletteSprites();

//#define DEBUG_SPRITES 1
#if DEBUG_SPRITES
	// Create Debug/Sprites directory if needed
	std::filesystem::create_directories("Debug/Sprites");

	// Log sprite counts and export images for debugging
	for (int i = 0; i < 32; ++i)
	{
		if (!g_spriteTable[i].empty())
		{
			Log("Sprite " + std::to_string(i) + ": " + std::to_string(g_spriteTable[i].size()) + " frames");

			// Export each frame as PNG for inspection
			for (size_t frameNum = 0; frameNum < g_spriteTable[i].size(); ++frameNum)
			{
				std::string filename = "Debug/Sprites/sprite_" + std::to_string(i) + "_frame_" + std::to_string(frameNum) + ".png";
				ExportImage(g_spriteTable[i][frameNum].image, filename.c_str());
			}
		}
	}

	Log("Sprites exported to Debug/Sprites/ folder");
#endif
}

// The original's mouse pointers: one shape on its own, not inside a FLX. The game
// runs without them (the ordinary pointer is used), so a bad file is only logged.
void LoadingState::LoadPointers()
{
	const std::string path = g_Engine->m_EngineConfig.GetString("data_path") + "/STATIC/POINTERS.SHP";
	ifstream file(path.c_str(), ios::binary);
	if (!file.good() || m_palettes.empty())
	{
		Log("POINTERS.SHP not found at: " + path);
		return;
	}

	// The file's length, then where each frame starts. The first frame comes
	// right after the list, which gives the number of frames.
	ReadU32(file);
	std::vector<unsigned int> offsets(1, ReadU32(file));
	const unsigned int frameCount = (offsets[0] - 4) / 4;
	if (!file.good() || frameCount == 0 || frameCount > 256)
	{
		Log("POINTERS.SHP is not a shape file: " + path);
		return;
	}
	while (offsets.size() < frameCount)
		offsets.push_back(ReadU32(file));

	std::vector<SpriteFrame> frames;
	for (unsigned int offset : offsets)
	{
		file.seekg(offset);
		const int right = ReadS16(file);
		const int left = ReadS16(file);
		const int above = ReadS16(file);
		const int below = ReadS16(file);
		const int width = left + right + 1;
		const int height = above + below + 1;
		if (!file.good() || width <= 0 || height <= 0 || width > 320 || height > 200)
		{
			Log("POINTERS.SHP is damaged: " + path);
			break;
		}

		Image image = GenImageColor(width, height, Color{ 0, 0, 0, 0 });

		// Spans of pixels, up to a zero. ImageDrawPixel ignores any outside the image.
		for (unsigned short span = ReadU16(file); span != 0 && file.good(); span = ReadU16(file))
		{
			int x = ReadS16(file) + left;
			const int y = ReadS16(file) + above;
			const int endX = x + (span >> 1);
			const bool packed = (span & 1) != 0;
			while (x < endX && file.good())
			{
				// A packed span is made of runs: one repeated pixel, or plain pixels.
				const unsigned char run = packed ? ReadU8(file) : 0;
				const int count = packed ? run >> 1 : endX - x;
				const bool repeated = packed && (run & 1) != 0;
				unsigned char value = repeated ? ReadU8(file) : 0;
				for (int i = 0; i < count; ++i, ++x)
				{
					if (!repeated)
						value = ReadU8(file);
					ImageDrawPixel(&image, x, y, m_palettes[0][value]);
				}
			}
		}

		SpriteFrame frame;
		frame.image = image;
		frame.texture = LoadTextureFromImage(image);
		frame.width = width;
		frame.height = height;
		frame.xOffset = left;
		frame.yOffset = above;
		frames.push_back(frame);
	}
	g_pointerFrames = std::move(frames);
	Log("Loaded " + std::to_string(g_pointerFrames.size()) + " mouse pointers from POINTERS.SHP");
}

void LoadingState::ExtractGumps()
{
	std::string dataPath = g_Engine->m_EngineConfig.GetString("data_path");
	std::string gumpsPath = dataPath + "/STATIC/GUMPS.VGA";

	ifstream gumpsFile;
	gumpsFile.open(gumpsPath.c_str(), ios::binary);

	if (!gumpsFile.good())
	{
		Log("GUMPS.VGA not found at: " + gumpsPath);
		return;
	}

	stringstream gumps;
	gumps << gumpsFile.rdbuf();
	gumpsFile.close();

	vector<FLXEntryData> gumpEntryMap = ParseFLXHeader(gumps);

	Log("Extracting " + std::to_string(gumpEntryMap.size()) + " gump shapes from GUMPS.VGA");

	// Debug: Log first few entries to verify offsets
	for (int i = 0; i < std::min(10, (int)gumpEntryMap.size()); ++i)
	{
		Log("  Gump " + std::to_string(i) + ": offset=" + std::to_string(gumpEntryMap[i].offset) +
			" length=" + std::to_string(gumpEntryMap[i].length));
	}

	// Create Debug/Gumps directory
	std::filesystem::create_directories("Debug/Gumps");

	struct frameData
	{
		unsigned int fileOffset;
		short W2;
		short W1;
		short H1;
		short H2;
		unsigned int width;
		unsigned int height;
		int xDrawOffset;
		int yDrawOffset;
	};

	// Process each gump shape (same format as SHAPES.VGA)
	for (int thisGump = 0; thisGump < gumpEntryMap.size(); ++thisGump)
	{
		if (gumpEntryMap[thisGump].offset == 0 && gumpEntryMap[thisGump].length == 0)
		{
			continue; // Empty entry
		}

		gumps.seekg(gumpEntryMap[thisGump].offset);
		unsigned int headerStart = gumps.tellg();
		unsigned int firstData = ReadU32(gumps);

		// Check if RLE-encoded
		if (firstData == gumpEntryMap[thisGump].length)
		{
			// Next four bytes tell length of the header
			unsigned int headerLength = ReadU32(gumps);
			unsigned int frameCount = ((headerLength - 4) / 4);

			std::vector<frameData> frameOffsets;
			frameOffsets.resize(frameCount);
			frameOffsets[0].fileOffset = 0;

			for (unsigned int i = 1; i < frameCount; ++i)
			{
				frameOffsets[i].fileOffset = ReadU32(gumps);
			}

			// Read each frame
			for (unsigned int frameNum = 0; frameNum < frameCount; ++frameNum)
			{
				// Seek to the start of this frame's data
				if (frameNum > 0)
				{
					gumps.seekg(headerStart + frameOffsets[frameNum].fileOffset);
				}

				frameOffsets[frameNum].W2 = ReadS16(gumps);
				frameOffsets[frameNum].W1 = ReadS16(gumps);
				frameOffsets[frameNum].H1 = ReadS16(gumps);
				frameOffsets[frameNum].H2 = ReadS16(gumps);

				frameOffsets[frameNum].height = frameOffsets[frameNum].H1 + frameOffsets[frameNum].H2 + 1;
				frameOffsets[frameNum].width = frameOffsets[frameNum].W2 + frameOffsets[frameNum].W1 + 1;
				frameOffsets[frameNum].xDrawOffset = frameOffsets[frameNum].W2;
				frameOffsets[frameNum].yDrawOffset = frameOffsets[frameNum].H2;

				if (frameOffsets[frameNum].width > 1024 || frameOffsets[frameNum].height > 1024 || frameOffsets[frameNum].width == 0 || frameOffsets[frameNum].height == 0)
				{
					Log("Invalid gump dimensions: " + std::to_string(frameOffsets[frameNum].width) + "x" + std::to_string(frameOffsets[frameNum].height));
					continue;
				}

				// Create image for this frame
				Image frameImage = GenImageColor(frameOffsets[frameNum].width, frameOffsets[frameNum].height, BLANK);

				// Decode gump RLE data (Exult format with 2-byte scanline headers)
				while (true)
				{
					// Read 2-byte scanline length
					unsigned short scanlen = ReadU16(gumps);

					if (scanlen == 0)
					{
						// End of shape
						break;
					}

					// Extract encoded flag and length
					bool encoded = (scanlen & 1) != 0;
					scanlen = scanlen >> 1;

					// Read scanline position (2 bytes each)
					short scanx = ReadS16(gumps);
					short scany = ReadS16(gumps);

					// Adjust coordinates based on frame offsets (same as SHAPES.VGA)
					scanx += frameOffsets[frameNum].width - frameOffsets[frameNum].xDrawOffset - 1;
					scany += frameOffsets[frameNum].height - frameOffsets[frameNum].yDrawOffset - 1;

					// Validate scanline position
					if (scany < 0 || scany >= (int)frameOffsets[frameNum].height)
						continue;

					if (encoded)
					{
						// RLE encoded scanline
						int x = scanx;

						while (scanlen > 0)
						{
							unsigned char bcnt = ReadU8(gumps);

							bool repeat = (bcnt & 1) != 0;
							bcnt = bcnt >> 1;

							if (repeat)
							{
								// Repeat single color
								unsigned char col = ReadU8(gumps);

								for (int i = 0; i < bcnt && x >= 0 && x < (int)frameOffsets[frameNum].width; ++i, ++x)
								{
									Color color = m_palettes[0][col];
									ImageDrawPixel(&frameImage, x, scany, color);
								}
							}
							else
							{
								// Copy literal pixels
								for (int i = 0; i < bcnt && x >= 0 && x < (int)frameOffsets[frameNum].width; ++i, ++x)
								{
									unsigned char col = ReadU8(gumps);

									Color color = m_palettes[0][col];
									ImageDrawPixel(&frameImage, x, scany, color);
								}
							}

						// Track remaining length like Exult does
						scanlen -= bcnt;
					}
				}
				else
					{
						// Unencoded scanline - copy pixels directly
						int x = scanx;
						for (int i = 0; i < scanlen && x >= 0 && x < (int)frameOffsets[frameNum].width; ++i, ++x)
						{
							unsigned char col = ReadU8(gumps);
							Color color = m_palettes[0][col];
							ImageDrawPixel(&frameImage, x, scany, color);
						}
					}
				}

				// Export frame as PNG
				std::string filename = "Debug/Gumps/gump_" + std::to_string(thisGump) + "_frame_" + std::to_string(frameNum) + ".png";
				ExportImage(frameImage, filename.c_str());

				UnloadImage(frameImage);
			}

			Log("Extracted gump " + std::to_string(thisGump) + " with " + std::to_string(frameCount) + " frames");
		}
	}

	Log("Gumps extracted to Debug/Gumps/ folder");
}

// Work out which models have animated colors now, not the first time each one
// is drawn: a shop sign coming into view froze the game for a moment.
void LoadingState::PrepareModelPaletteTextures()
{
	if (!g_paletteSystemReady)
		return;

	for (auto& frames : g_shapeTable)
	{
		PumpBusyFrame();
		for (ShapeData& shape : frames)
		{
			const ShapeDrawType drawType = shape.GetDrawType();
			if (drawType == ShapeDrawType::OBJECT_DRAW_CUSTOM_MESH ||
				drawType == ShapeDrawType::OBJECT_DRAW_CUSTOM_MESH_DEFER)
				shape.EnsureModelPaletteIndexTexture();
		}
	}
}

void LoadingState::LoadModels()
{
	string directoryPath("Models/3dmodels");

	for (const auto& entry : directory_iterator(directoryPath))
	{
		PumpBusyFrame();
        if (entry.is_regular_file())
		{
            std::string ext = entry.path().extension().string();

            //if (ext == ".obj" || ext == ".gltf" || ext == ".glb")
			//decentering the generated roof models causes misalignment issues with the roof placement, so only decenter non-roof models for now
			if (ext == ".obj" || ext == ".gltf")
			{
                std::string filepath = entry.path().generic_string();
					g_ResourceManager->AddModel(filepath);
            	RaylibModel* model = g_ResourceManager->GetModel(filepath);
            	if (filepath != "Models/3dmodels/flat.obj")
            	{
            		model->Decenter();
            	}
            }
        }
    }
}

void LoadingState::CreateObjectTable()
{
	//  Open the two files that define the objects in the object table.
	std::string dataPath = g_Engine->m_EngineConfig.GetString("data_path");

	std::stringstream tfa;
	tfa << dataPath.c_str() << "/STATIC/TFA.DAT";

	ifstream tfafile(tfa.str(), ios::binary);

	std::stringstream wgtvol;
	wgtvol << dataPath.c_str() << "/STATIC/WGTVOL.DAT";

	ifstream wgtvolfile(wgtvol.str(), ios::binary);

	std::stringstream text;
	text << dataPath.c_str() << "/STATIC/TEXT.FLX";

	ifstream textfile(text.str(), ios::binary);

	char header[80];
	textfile.read(header, sizeof(header));

	//  This is followed two unsigned ints.  The first unsigned int is always the same, so we can ignore it.
	//  The second is the number of g_objectTable in the file.
	unsigned int throwaway = 0;
	textfile.read((char*)&throwaway, sizeof(throwaway));

	unsigned int entrycount = 0;
	textfile.read((char*)&entrycount, sizeof(entrycount));

	//  Now we have ten unsigned ints worth of data that we can ignore.
	for (int i = 0; i < 10; ++i)
	{
		textfile.read((char*)&throwaway, sizeof(throwaway));
	}

	std::vector<FLXEntryData> entrymap;
	entrymap.resize(entrycount);
	//  Now we have the data we want.  Each entry is 8 bytes long.
	for (unsigned int i = 0; i < entrycount; ++i)
	{
		FLXEntryData thisentry;
		thisentry.length = 0;
		thisentry.offset = 0;
		textfile.read((char*)&thisentry.offset, sizeof(thisentry.offset));
		textfile.read((char*)&thisentry.length, sizeof(thisentry.length));
		entrymap[i] = thisentry;
	}

	std::vector<std::string> shapeNames;
	for (unsigned int i = 0; i < entrycount; ++i)
	{
		textfile.seekg(entrymap[i].offset);
		char* thisname = new char[entrymap[i].length + 1]; // +1 for null terminator
		textfile.read(thisname, entrymap[i].length);
		thisname[entrymap[i].length] = '\0'; // Null-terminate the string
		shapeNames.push_back(std::string(thisname));
		delete[] thisname;
	}

	// DEBUG: Write TEXT.FLX info to file
	std::ofstream debugFile("textflx_debug.txt");
	debugFile << "TEXT.FLX contains " << entrycount << " entries\n";
	debugFile << "First 1024 = shape names, rest = misc names\n\n";

	// Write shape names (0-1023)
	debugFile << "SHAPE NAMES (entries 0-1023):\n\n";
	int shapeLimit = (entrycount < 1024) ? entrycount : 1024;
	for (int i = 0; i < shapeLimit; ++i)
	{
		debugFile << "[" << i << "] (shape " << i << "): " << shapeNames[i] << "\n";
	}

	if (entrycount > 1024)
	{
		debugFile << "\nMISC NAMES (entries 1024+):\n";
		debugFile << "Food items should be at indices 1024+11 through 1024+42\n\n";
		for (unsigned int i = 1024; i < entrycount; ++i)
		{
			debugFile << "[" << i << "] (misc_name " << (i - 1024) << "): " << shapeNames[i] << "\n";
		}
	}
	else
	{
		debugFile << "WARNING: Only " << entrycount << " entries found. Expected more than 1024!\n";
	}
	debugFile.close();

	// Store misc names globally for frame-specific lookups
	g_miscNames.clear();
	if (entrycount > 1024)
	{
		for (unsigned int i = 1024; i < entrycount; ++i)
		{
			g_miscNames.push_back(shapeNames[i]);
		}
		AddConsoleString("Loaded " + std::to_string(g_miscNames.size()) + " misc names for frame lookups", GREEN);
	}

	//  Read the object table.

	for (int i = 0; i < 1024; ++i)
	{
		//  Read the object table entry.
		ObjectData thisObject;

		// Weight and volume from wgtvol.dat
		unsigned char weight;
		wgtvolfile.read((char*)&weight, sizeof(char));
		g_objectDataTable[i].m_weight = float(weight) * .10f;
		unsigned char volume;
		wgtvolfile.read((char*)&volume, sizeof(char));
		g_objectDataTable[i].m_volume = float(volume);

		//  All other data from tfa.dat
		unsigned char buffer[3]; // 3 bytes to store the 24 bits
		tfafile.read((char*)buffer, sizeof(buffer));

		// Byte 0: bits 0-7
		g_objectDataTable[i].m_hasSoundEffect = buffer[0] & 0x01;
		g_objectDataTable[i].m_rotatable = (buffer[0] >> 1) & 0x01;
		g_objectDataTable[i].m_isAnimated = (buffer[0] >> 2) & 0x01;
		g_objectDataTable[i].m_isNotWalkable = (buffer[0] >> 3) & 0x01;
		g_objectDataTable[i].m_isWater = (buffer[0] >> 4) & 0x01;
		g_objectDataTable[i].m_height = (buffer[0] >> 5) & 0x07;
		
		// Byte 1: bits 8-15
		g_objectDataTable[i].m_shapeType = buffer[1] & 0x0F;  // Lower 4 bits of byte 1
		g_objectDataTable[i].m_isTrap = (buffer[1] >> 4) & 0x01;
		g_objectDataTable[i].m_isDoor = (buffer[1] >> 5) & 0x01;
		g_objectDataTable[i].m_isVehiclePart = (buffer[1] >> 6) & 0x01;
		g_objectDataTable[i].m_isNotSelectable = (buffer[1] >> 7) & 0x01;
		g_objectDataTable[i].m_width = ((buffer[2]) & 0x07) + 1;
		g_objectDataTable[i].m_depth = ((buffer[2] >> 3) & 0x07) + 1;
		g_objectDataTable[i].m_isLightSource = (buffer[2] >> 6) & 0x01;
		g_objectDataTable[i].m_isTranslucent = (buffer[2] >> 7) & 0x01;
		g_objectDataTable[i].m_name = shapeNames[i];

		// Trust TFA NotWalkable (Exult is_solid). Do not wipe it based on
		// shapeType — that field is only 0–15, so a "< 150" clear wiped walls
		// and made pathfinding treat them as air while movement still collided.

		// Secret walls 845/828 have no door bit in TFA and are solid, as in the
		// original: one footprint fills the doorway and the other lies beside it,
		// so the lever's shape swap is what opens the way. Flagging them as doors
		// made every frame walk-through, since unlocked doors are pathable.
	}

	// After the 1024 entries, TFA.DAT holds a 4-bit animation type per shape:
	// low nibble for the even shape, high nibble for the odd one.
	{
		unsigned char animTypes[512] = {};
		tfafile.read((char*)animTypes, sizeof(animTypes));
		for (int i = 0; i < 1024; ++i)
		{
			const unsigned char b = animTypes[i / 2];
			g_objectDataTable[i].m_tfaAnimType = (i % 2) ? (b >> 4) : (b & 0x0F);
		}
	}

	// Door flags are parsed from TFA data (bit 5 of byte 1).

	wgtvolfile.close();
	tfafile.close();

	// READY.DAT: a count byte, then 9-byte records of shape (2 bytes), ready
	// byte and 6 unused. Bit 0 of the ready byte is Exult's spell_flag.
	{
		std::stringstream ready;
		ready << dataPath.c_str() << "/STATIC/READY.DAT";
		ifstream readyfile(ready.str(), ios::binary);
		unsigned char count = 0;
		if (readyfile.read((char*)&count, 1))
		{
			for (int i = 0; i < count; ++i)
			{
				unsigned char rec[9];
				if (!readyfile.read((char*)rec, sizeof(rec)))
					break;
				const int shape = rec[0] | (rec[1] << 8);
				if (shape >= 0 && shape < 1024 && (rec[2] & 1))
					g_objectDataTable[shape].m_isSpell = true;
			}
		}
	}
}


//  Most Ultima VII files are flex files.  Thus, a general function that can
//  parse flex file headers.  This function takes a FILE* and returns a vector
//  of FLXEntryData, which is a struct containing the offset and length of
//  each entry in the file.  It moves the file pointers to the point where
//  the calling code can immediately start reading out data.
std::vector<LoadingState::FLXEntryData> LoadingState::ParseFLXHeader(istream &file)
{
	char header[80];
	file.read(header, sizeof(header));

	//  This is followed two unsigned ints.  The first unsigned int is always the same, so we can ignore it.
	//  The second is the number of g_objecTable in the file.
	unsigned int throwaway;
	unsigned int entrycount;
	file.read(reinterpret_cast<char*>(&throwaway), sizeof(throwaway));
	file.read(reinterpret_cast<char*>(&entrycount), sizeof(entrycount));

	//  Now we have ten unsigned ints worth of data that we can ignore.
	for (int i = 0; i < 10; ++i)
	{
		unsigned int throwaway;
		file.read(reinterpret_cast<char*>(&throwaway), sizeof(unsigned int));
	}

	std::vector<FLXEntryData> entrymap;
	entrymap.resize(entrycount);
	//  Now we have the data we want.  Each entry is 8 bytes long.
	for (unsigned int i = 0; i < entrycount; ++i)
	{
		FLXEntryData thisentry;
		thisentry.offset = ReadS32(file);
		if (thisentry.offset == 0) //  Offset of 0 means no object here.
		{
			ReadS32(file); //  Soak this data or it will corrupt the next entry.
			thisentry.length = 0;
			continue;
		}
		thisentry.length = ReadS32(file);
		entrymap[i] = thisentry;
	}

	return entrymap;
}

void LoadingState::LoadInitialGameState()
{
	// Load equipment slot configuration
	LoadEquipmentSlotsConfig();
	LoadWeaponData();
	LoadWeaponInHandData();
	LoadAmmoData();
	LoadArmorData();
	LoadEquipData();

	//  Load shape data
	std::string dataPath = g_Engine->m_EngineConfig.GetString("data_path");
	ifstream initGameFile;
	std::string initGamePath = dataPath.append("/STATIC/INITGAME.DAT");
	initGameFile.open(initGamePath.c_str(), ios::binary);

	stringstream subFiles;
	subFiles << initGameFile.rdbuf();
	initGameFile.close();

	vector<FLXEntryData> subFileMap = ParseFLXHeader(subFiles);

	for (auto node = subFileMap.begin(); node != subFileMap.end(); ++node)
	{
		if (node->length == 0)
		{
			continue; // No actual data at this offset.
		}
		subFiles.seekg(node->offset);
		//  First thirteen characters are the filename.
		char filenamein[13];
		subFiles.read(filenamein, 13);
		string filename = string(filenamein);
		cout << "Loading " << filename << endl;

		//  Based on the filename, do...something.
		if (filename == "npc.dat")
		{
			short npcCount1 = ReadU16(subFiles);
			short npcCount2 = ReadU16(subFiles);
			int fullcount = npcCount1 + npcCount2;
			int filepos = subFiles.tellg();

			for (int i = 0; i < fullcount; ++i)
			{
				if (i == 257)
				{
					int stopper = 0;
				}

				int size = sizeof(NPCData);
				NPCData thisNPC;

				thisNPC.x = ReadU8(subFiles);
				thisNPC.y = ReadU8(subFiles);
				thisNPC.shapeId = ReadU16(subFiles);

				unsigned int shapenum = thisNPC.shapeId & 0x3ff;
				unsigned int framenum = thisNPC.shapeId >> 10;
				//Log("NPC " + std::to_string(i) + ": shapeId=" + std::to_string(thisNPC.shapeId) + " shapenum=" + std::to_string(shapenum) + " framenum=" + std::to_string(framenum), "anims.log");
				if (shapenum == 721)
				{
					if (!g_Player->GetIsMale())
					{
						shapenum = 989;
					}
				}

				thisNPC.type = ReadU16(subFiles);
				thisNPC.proba = ReadU8(subFiles);
				thisNPC.data1 = ReadU16(subFiles);
				thisNPC.lift = ReadU8(subFiles);
				thisNPC.health = ReadU16(subFiles);

				int chunkx = thisNPC.proba % 12;
				int chunky = thisNPC.proba / 12;

				thisNPC.index = ReadU16(subFiles);
				thisNPC.referent = ReadU16(subFiles);
				thisNPC.status = ReadU16(subFiles);

            unsigned int nextID = GetNextID();
				// Place NPCs at tile centers so m_Pos matches draw position.
			AddObject(shapenum, 16, nextID,
				float(chunkx * 16 * 16 + thisNPC.x) + 0.5f,
				thisNPC.lift >> 4,
				float(chunky * 16 * 16 + thisNPC.y) + 0.5f);
            g_objectList[nextID].get()->m_isContainer = true;
            g_objectList[nextID].get()->m_hasConversationTree = true;

				// Property block matches Exult Actor::read (original BG layout):
				//   str, dex, iq, combat, schedule_type, attack_mode,
				//   charmalign, unk0, unk1, then magic_val|mana_val as u16.
				// Only NPC 0 (Avatar) stores Magic/Mana in those last bytes;
				// other NPCs use them for ident/flags — Magic and Mana are 0.
				thisNPC.str = ReadU8(subFiles);
				thisNPC.dex = ReadU8(subFiles);
				thisNPC.iq = ReadU8(subFiles);
				thisNPC.combat = ReadU8(subFiles);
				const unsigned char scheduleType = ReadU8(subFiles); // not Magic
				thisNPC.DAM = ReadU8(subFiles); // attack mode

				subFiles.read(thisNPC.soak1, 3); // charmalign, unk0, unk1

				thisNPC.status2 = ReadU16(subFiles);
				const unsigned char magic_val = thisNPC.status2 & 0xFF;
				const unsigned char mana_val = (thisNPC.status2 >> 8) & 0xFF;
				unsigned char initialMana = 0;
				if (i == 0)
				{
					// Avatar: Magic = max mana; current mana clamped to max.
					thisNPC.magic = magic_val & 0x1f;
					initialMana = mana_val & 0x1f;
					if (initialMana > thisNPC.magic)
						initialMana = thisNPC.magic;
				}
				else
				{
					thisNPC.magic = 0;
					initialMana = 0;
				}
				// Kept for restore below. Exult restore_schedule uses this byte, not schedule.dat.

				thisNPC.id = ReadU8(subFiles);
				thisNPC.id = i;

				subFiles.read(thisNPC.soak2, 2);

				thisNPC.xp = ReadU32(subFiles);
				thisNPC.training = ReadU8(subFiles);
				thisNPC.primary = ReadU16(subFiles);
				thisNPC.secondary = ReadU16(subFiles);
				thisNPC.oppressor = ReadU16(subFiles);
				thisNPC.ivrx = ReadU16(subFiles);
				thisNPC.ivry = ReadU16(subFiles);
				thisNPC.svrx = ReadU16(subFiles);
			   thisNPC.svry = ReadU16(subFiles);
				thisNPC.status3 = ReadU16(subFiles);

				subFiles.read(thisNPC.soak3, 5);

				thisNPC.acty = ReadU8(subFiles);

				subFiles.read(thisNPC.soak4, 29);

				thisNPC.SN = ReadU8(subFiles);
				thisNPC.V1 = ReadU8(subFiles);
				thisNPC.V2 = ReadU8(subFiles);
				ReadU8(subFiles);   // food: 0 for everyone in npc.dat
				thisNPC.food = kStartingFood;

				subFiles.read(thisNPC.soak5, 9);

				subFiles.read(thisNPC.name, 16);

				// Build 8-direction walk textures: the NPC's own or its type's character
				// sheet when there is one, else its shape frames. Keep the plasma moving.
				PumpBusyFrame();
				const bool avatarMale = !g_Player || g_Player->GetIsMale();
				bool _is8Way = thisNPC.BuildWalkTextures(shapenum, avatarMale);
				if (!_is8Way)
				{
					Log("Warning: Skipping NPC with shape " + to_string(shapenum) + " - missing required animation frames");
				}

				thisNPC.m_objectID = nextID;

				int newfilepos = subFiles.tellg();

				g_NPCData[thisNPC.id] = make_unique<NPCData>(thisNPC);

				// Initialize equipment slots to empty
				for (int slot = 0; slot < static_cast<int>(EquipmentSlot::SLOT_COUNT); slot++)
				{
					g_NPCData[thisNPC.id]->m_equipment[static_cast<EquipmentSlot>(slot)] = -1;
				}

				// npc.dat schedule_type is the activity already in progress.
				// Wait (15) is a plot hold: schedule.dat must not relocate him.
				g_NPCData[thisNPC.id]->m_currentActivity =
					(scheduleType <= 31) ? (int)scheduleType : -1;
				g_NPCData[thisNPC.id]->m_lastActivity = -1;

				g_objectList[nextID].get()->NPCInit(g_NPCData[thisNPC.id].get());
				// NPCInit tops mana to Magic; apply the file's current mana (0 for non-Avatar).
				g_objectList[nextID].get()->m_mana = float(initialMana);
				if (!_is8Way)
				{
					g_objectList[nextID].get()->m_drawType = ShapeDrawType::OBJECT_DRAW_FLAT;
				}
				//g_ObjectList[nextID].get()->m_NPCID = thisNPC.id;
				//g_ObjectList[nextID]->m_UnitType = U7Object::UnitTypes::UNIT_TYPE_NPC; // commented out legacy


				if (thisNPC.type != 0 && i != 139 && i != 148) // This NPC has an inventory
				{
					unsigned char length = 99;
					bool incontainer = false;
					int currentContainerId = nextID; // Track which container items go into (starts as NPC)
					while (length != 0)
					{
						int pointerlocation = subFiles.tellg();
						length = ReadU8(subFiles);

						// Debug: Log all entries for Avatar to understand structure
						static int logCount = 0;
						if (logCount < 50 && thisNPC.id == 0 && length != 0)
						{
							std::string containerStatus = incontainer ? " (inside container)" : " (root level)";
							Log("NPC 0 - length: " + std::to_string(length) + containerStatus);
							logCount++;
						}

						// Helper lambda to auto-equip items - defined here so both length==6 and length==12 can use it
						auto AutoEquipItem = [&](int itemId, int shapeId) {
							std::vector<EquipmentSlot> validSlots = GetEquipmentSlotsForShape(shapeId);
							std::vector<EquipmentSlot> fillSlots = GetEquipmentSlotsFilled(shapeId);

							// Try each valid slot in order, use first where all required slots are empty
							for (EquipmentSlot slot : validSlots)
							{
								// If item has explicit fills, check all those slots are empty
								// Otherwise just check the single slot
								bool allEmpty = true;
								if (!fillSlots.empty())
								{
									for (EquipmentSlot fillSlot : fillSlots)
									{
										if (g_NPCData[thisNPC.id]->GetEquippedItem(fillSlot) != -1)
										{
											allEmpty = false;
											break;
										}
									}
								}
								else
								{
									// Single slot item - just check this one slot
									allEmpty = (g_NPCData[thisNPC.id]->GetEquippedItem(slot) == -1);
								}

								if (allEmpty)
								{
									// Equip: if fills is specified, use those slots; otherwise just the single slot
									if (!fillSlots.empty())
									{
										for (EquipmentSlot fillSlot : fillSlots)
										{
											g_NPCData[thisNPC.id]->SetEquippedItem(fillSlot, itemId);
										}
									}
									else
									{
										g_NPCData[thisNPC.id]->SetEquippedItem(slot, itemId);
									}
									return true;
								}
							}
							return false;
						};

						if (length == 6) //  Object.
						{
   						unsigned char x = ReadU8(subFiles);
      					unsigned char y = ReadU8(subFiles);

               		int chunkx = x >> 4;
                  	int chunky = y >> 4;
                     int intx = x & 0x0f;
                     int inty = y & 0x0f;

                     int actualx = (chunkx * 16) + intx;
                     int actualy = (chunky * 16) + inty;

                     unsigned short shapeData = ReadU16(subFiles);
                     int shape = shapeData & 0x3ff;
                     int frame = (shapeData >> 10) & 0x1f;

							// Debug: Log items for Avatar and Iolo
							static int shapeLogCount = 0;
							if (shapeLogCount < 50 && (thisNPC.id == 0 || thisNPC.id == 1))
							{
								std::string location = incontainer ? " IN CONTAINER" : " ROOT LEVEL";
								Log("NPC " + std::to_string(thisNPC.id) + location + " - shape: " + std::to_string(shape) + ", frame: " + std::to_string(frame));
								shapeLogCount++;
							}

                     unsigned char z = ReadU8(subFiles);
                     float lift1 = 0;
                     float lift2 = 0;
                     if (z != 0)
                     {
                        lift1 = z >> 4;
                        lift2 = z & 0x0f;
							//z *= 8;
                     }

                     unsigned char quality = ReadU8(subFiles);

                     int objectId = GetNextID();
							U7Object* thisObject = AddObject(shape, frame, objectId, actualx, lift1, actualy);
							thisObject->m_isContained = true;
							thisObject->m_Quality = quality;

							// Debug: Log where EVERY item goes for Avatar and Iolo
							if (thisNPC.id == 0 || thisNPC.id == 1)
							{
								std::string dest = (currentContainerId == nextID) ? "NPC" : "CONTAINER";
								Log("NPC " + std::to_string(thisNPC.id) + " - ADDING shape " + std::to_string(shape) + " (id=" + std::to_string(objectId) +
									") to " + dest + " (containerID=" + std::to_string(currentContainerId) + ", npcID=" + std::to_string(nextID) + ")");
							}

							AddObjectToContainer(objectId, currentContainerId);

							// If item is at root level (not in container), auto-equip based on shape ID
							// In original U7 format, root level items are the equipped items
							if (!incontainer)
							{
								std::vector<EquipmentSlot> validSlots = GetEquipmentSlotsForShape(shape);

								// Debug: Show ALL root level items for Avatar/Iolo
								if (thisNPC.id == 0 || thisNPC.id == 1)
								{
									if (!validSlots.empty())
									{
										const char* slotNames[] = {"HEAD", "NECK", "TORSO", "LEGS", "HANDS", "FEET",
											"LEFT_HAND", "RIGHT_HAND", "AMMO", "LEFT_RING", "RIGHT_RING", "BELT", "BACKPACK"};
										Log("NPC " + std::to_string(thisNPC.id) + " - Shape " + std::to_string(shape) +
											" mapped to slot " + std::to_string(static_cast<int>(validSlots[0])) + " (" + slotNames[static_cast<int>(validSlots[0])] + ")");
									}
									else
									{
										Log("NPC " + std::to_string(thisNPC.id) + " - Root level shape " + std::to_string(shape) +
											" has NO equipment slot mapping!");
									}
								}

								// Auto-equip the item
								AutoEquipItem(objectId, shape);
							}

						}
						else if (length == 12) // Container (backpack, bag, etc.)
						{
							// Read container object data (same format as regular objects, plus 6 extra bytes)
							unsigned char x = ReadU8(subFiles);
							unsigned char y = ReadU8(subFiles);

							int chunkx = x >> 4;
							int chunky = y >> 4;
							int intx = x & 0x0f;
							int inty = y & 0x0f;

							int actualx = (chunkx * 16) + intx;
							int actualy = (chunky * 16) + inty;

							unsigned short shapeData = ReadU16(subFiles);
							int shape = shapeData & 0x3ff;
							int frame = (shapeData >> 10) & 0x1f;

							// Bytes 4-11 use the 12-byte IREG layout, as the world loader
							// reads it (Exult read_ireg_objects): 4-5 type, 7 quality,
							// 9 lift in the high nibble. Byte 5 was read as the quality,
							// so Batlin's sealed box (quality 1) came in as 4 and Elynor
							// never recognised it.
							unsigned char extra[8];
							for (int i = 0; i < 8; ++i)
								extra[i] = ReadU8(subFiles);
							const unsigned char z = extra[5];
							const float lift1 = static_cast<float>(z >> 4);
							const unsigned char quality = extra[3];

							// Create the container object
							int containerId = GetNextID();
							U7Object* containerObject = AddObject(shape, frame, containerId, actualx, lift1, actualy);
							containerObject->m_isContainer = true;  // Mark as container so items can be added to it
							containerObject->m_isContained = true;
							containerObject->m_Quality = quality;

							// Debug: Log where container goes
							if (thisNPC.id == 0)
							{
								std::string dest = (currentContainerId == nextID) ? "NPC" : "CONTAINER";
								Log("NPC 0 - ADDING CONTAINER shape " + std::to_string(shape) + " (id=" + std::to_string(containerId) +
									") to " + dest + " (containerID=" + std::to_string(currentContainerId) + ", npcID=" + std::to_string(nextID) + ")");
								Log("NPC 0 - Setting currentContainerId to " + std::to_string(containerId) + " (was " + std::to_string(currentContainerId) + ")");
							}

							AddObjectToContainer(containerId, currentContainerId);

							// If container is at root level (not inside another container), auto-equip it
							if (!incontainer)
							{
								if (AutoEquipItem(containerId, shape))
								{
									std::vector<EquipmentSlot> validSlots = GetEquipmentSlotsForShape(shape);
									std::vector<EquipmentSlot> fillSlots = GetEquipmentSlotsFilled(shape);
									Log("NPC " + std::to_string(thisNPC.id) + " - Auto-equipped container shape " +
										std::to_string(shape) + " to slot " + std::to_string(static_cast<int>(validSlots[0])) +
										" (fills " + std::to_string(fillSlots.size()) + " slots)");
								}
							}

							// Mark that we're now reading items inside this container
							incontainer = true;
							currentContainerId = containerId; // Subsequent items go inside this container
						}
						else if(length == 1)
						{
							static int endContainerCount = 0;
							if (endContainerCount < 5 && thisNPC.id == 0)
							{
								Log("NPC 0 - Hit length==1 (end container), incontainer=" + std::string(incontainer ? "true" : "false") +
									", currentContainerId=" + std::to_string(currentContainerId) + ", nextID=" + std::to_string(nextID));
								endContainerCount++;
							}

							if (incontainer)
							{
								incontainer = false;
								currentContainerId = nextID; // Back to adding items to NPC

								if (endContainerCount <= 5 && thisNPC.id == 0)
								{
									Log("NPC 0 - Reset: incontainer=false, currentContainerId=" + std::to_string(currentContainerId));
								}
							}
						}
					}
				}
			}

			// The Avatar starts without a spellbook, as in the original (INITGAME has
			// none and no usecode creates one). Sandbox mode adds a full one.
			// Earlier builds created that spellbook here. The map's objects are
			// numbered after this point and saves find them by id, so the id it
			// took stays used, or every save would land on the wrong objects.
			GetNextID();

			// INITGAME keeps some companions' weapons in their packs (the Avatar's
			// dagger, Iolo's crossbow, Tseramed's arrows), but the original starts
			// them readied. Ready the best carried weapon and its ammo, as Exult does.
			{
				const int kCompanionNpcIds[] = { 0, 1, 2, 3, 4, 5, 7, 8, 9, 10 };
				for (int npcId : kCompanionNpcIds)
					ReadyBestWeapon(npcId);
			}

			stringstream npcData;
		}
		if (filename.substr(0, 6) == "u7ireg")
		{
			//  Get the superchunk coordinates from the filename.
			std::string hex_part = filename.substr(6, 2);

			int coord = std::stoi(hex_part, nullptr, 16);

			int schunkx = coord % 12;
			int schunky = coord / 12;

			//  Load the rest of the data into a stringstream.
			string buffer(node->length - 13, ' ');
			subFiles.read(&buffer[0], node->length - 13);
			stringstream ss(buffer);

			ParseIREGFile(ss, schunkx, schunky);
		}
	}
}

void LoadingState::LoadNPCSchedules()
{
	ifstream file(g_Engine->m_EngineConfig.GetString("data_path") + "/STATIC/SCHEDULE.DAT", ios::binary);
	if (file.is_open())
	{
		unsigned int npcCount = ReadU32(file); // Should be 256.

		unordered_map<unsigned char, unsigned short> schedulesPerNPC;

		int entriesLastIndex = 0;
		for (unsigned int i = 0; i < npcCount; ++i)
		{
			unsigned short entryIndex = ReadU16(file);
			unsigned int entriesThisIndex = entryIndex - entriesLastIndex;
			entriesLastIndex = entryIndex;
			schedulesPerNPC[i] = entriesThisIndex;
		}

		int location = file.tellg();

		//  Now that we know how many entries there are for each NPC, we can read the entries.
		for (unsigned int i = 1; i < npcCount; ++i)
		{
			unsigned short entryCount = schedulesPerNPC[i];
			for (int j = 0; j < entryCount; ++j)
			{
				NPCSchedule thisEntry;

				unsigned char timeAndActivity = ReadU8(file);
				unsigned char chunkX = ReadU8(file);
				unsigned char chunkY = ReadU8(file);
				unsigned char superChunk = ReadU8(file);

				thisEntry.m_destX = (superChunk % 12) * 256 + (chunkX);
				thisEntry.m_destY = (superChunk / 12) * 256 + (chunkY);

				// Highest 5 bits are the activity number, lowest 3 bits are the time of day.
				thisEntry.m_activity = (timeAndActivity >> 3) & 0x1F;
				thisEntry.m_time = timeAndActivity & 0x07;

				if (g_NPCData.find(i) != g_NPCData.end() && g_NPCData[i])
				{
					g_NPCData[i]->m_schedule.push_back(thisEntry);
				}
				location = file.tellg();
			}
		}

		file.close();

		// NOTE: NPC activities will be initialized in MainState::OnEnter() after g_scheduleTime is set to 1
		// Don't initialize here because g_scheduleTime is still 0 at this point
	}
// #define DEBUG_DUMP_SCHEDULES 1
#ifdef DEBUG_DUMP_SCHEDULES
	// Write schedules.csv for debugging
	// Format: name,0,3,6,9,12,15,18,21
	ofstream csvFile("schedules.csv");
	if (csvFile.is_open())
	{
		// CSV header
		csvFile << "npc_id,Name,0,3,6,9,12,15,18,21\n";

		// Write each NPC's schedule
		for (unsigned int npcID = 1; npcID < 256; ++npcID)
		{
			if (g_NPCData.find(npcID) == g_NPCData.end() || !g_NPCData[npcID])
				continue;

			csvFile << npcID << "," << g_NPCData[npcID]->name;

			// For each time block (0-7)
			for (int timeBlock = 0; timeBlock < 8; ++timeBlock)
			{
				csvFile << ",";

				// Find the schedule entry for this time block
				bool found = false;
				if (g_NPCData.find(npcID) != g_NPCData.end() && g_NPCData[npcID])
				{
					for (const auto& schedule : g_NPCData[npcID]->m_schedule)
					{
						if (schedule.m_time == timeBlock)
						{
							int activityId = schedule.m_activity;
							if (activityId >= 0 && activityId <= 31)
							{
								csvFile << g_activityNames[activityId];
							}
							else
							{
								csvFile << "Unknown(" << activityId << ")";
							}
							found = true;
							break;
						}
					}
				}

				if (!found)
				{
					csvFile << "None";
				}
			}

			csvFile << "\n";
		}

		csvFile.close();
		Log("Wrote schedules.csv with NPC schedule data");
	}


#endif
}