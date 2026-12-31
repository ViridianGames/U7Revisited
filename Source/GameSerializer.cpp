#include "GameSerializer.h"
#include "Geist/Logging.h"
#include "Geist/ScriptingSystem.h"
#include "Geist/SoundSystem.h"
#include "U7Globals.h"
#include "U7Player.h"
#include "U7Object.h"
#include "MainState.h"
#include "WeatherSystem.h"
#include "../ThirdParty/nlohmann/json.hpp"
#include <filesystem>
#include <optional>
#include <sstream>
#include <iomanip>
#include <unordered_map>
#include <vector>
#include <memory>
#include <map>
#include <unordered_set>
#include <functional>
#include <algorithm>
#include <sstream>

using u7json = nlohmann::json;
namespace fs = std::filesystem;

// Static member initialization
std::string GameSerializer::s_lastError = "";
static std::optional<std::string> s_pendingSessionJson;

// ============================================================================
// Pristine world: NPC records and fixed scenery as the map loaded them
// ============================================================================

namespace
{
	// The parts of an NPC's npc.dat record that play changes (scripts, combat,
	// training, death). Equipment is saved with the NPC object.
	struct NpcRecord
	{
		unsigned char str = 0;
		unsigned char dex = 0;
		unsigned char iq = 0;
		unsigned char combat = 0;
		unsigned char magic = 0;
		unsigned char DAM = 0;
		unsigned char training = 0;
		unsigned char food = 0;
		unsigned int xp = 0;
		unsigned short status = 0;
		unsigned short status2 = 0;
		unsigned short status3 = 0;
		unsigned short health = 0;
		unsigned short type = 0;
		unsigned short oppressor = 0;
		unsigned short shapeId = 0;
	};

	NpcRecord ReadNpcRecord(const NPCData& n)
	{
		NpcRecord r;
		r.str = n.str;
		r.dex = n.dex;
		r.iq = n.iq;
		r.combat = n.combat;
		r.magic = n.magic;
		r.DAM = n.DAM;
		r.training = n.training;
		r.food = n.food;
		r.xp = n.xp;
		r.status = n.status;
		r.status2 = n.status2;
		r.status3 = n.status3;
		r.health = n.health;
		r.type = n.type;
		r.oppressor = n.oppressor;
		r.shapeId = n.shapeId;
		return r;
	}

	void WriteNpcRecord(NPCData& n, const NpcRecord& r)
	{
		n.str = r.str;
		n.dex = r.dex;
		n.iq = r.iq;
		n.combat = r.combat;
		n.magic = r.magic;
		n.DAM = r.DAM;
		n.training = r.training;
		n.food = r.food;
		n.m_saidHungry = r.food < kWellFed;   // no second remark after loading
		n.xp = r.xp;
		n.status = r.status;
		n.status2 = r.status2;
		n.status3 = r.status3;
		n.health = r.health;
		n.type = r.type;
		n.oppressor = r.oppressor;
		n.shapeId = r.shapeId;
	}

	json NpcRecordToJson(int id, const NpcRecord& r)
	{
		json j;
		j["id"] = id;
		j["str"] = r.str;
		j["dex"] = r.dex;
		j["iq"] = r.iq;
		j["combat"] = r.combat;
		j["magic"] = r.magic;
		j["DAM"] = r.DAM;
		j["training"] = r.training;
		j["food"] = r.food;
		j["xp"] = r.xp;
		j["status"] = r.status;
		j["status2"] = r.status2;
		j["status3"] = r.status3;
		j["health"] = r.health;
		j["type"] = r.type;
		j["oppressor"] = r.oppressor;
		j["shapeId"] = r.shapeId;
		return j;
	}

	// Fields missing from the json keep r's current values.
	void NpcRecordFromJson(const json& j, NpcRecord& r)
	{
		r.str = j.value("str", r.str);
		r.dex = j.value("dex", r.dex);
		r.iq = j.value("iq", r.iq);
		r.combat = j.value("combat", r.combat);
		r.magic = j.value("magic", r.magic);
		r.DAM = j.value("DAM", r.DAM);
		r.training = j.value("training", r.training);
		r.food = j.value("food", r.food);
		r.xp = j.value("xp", r.xp);
		r.status = j.value("status", r.status);
		r.status2 = j.value("status2", r.status2);
		r.status3 = j.value("status3", r.status3);
		r.health = j.value("health", r.health);
		r.type = j.value("type", r.type);
		r.oppressor = j.value("oppressor", r.oppressor);
		r.shapeId = j.value("shapeId", r.shapeId);
	}

	// Fixed scenery (UNIT_TYPE_STATIC) as the map placed it.
	struct SceneryRecord
	{
		int shape = 0;
		int frame = 0;
		Vector3 pos{ 0.0f, 0.0f, 0.0f };
		int quality = 0;
		unsigned int flags = 0;
		bool visible = true;   // kept for rebuilding; not compared (roofs hide and show)
	};

	SceneryRecord ReadScenery(const U7Object& o)
	{
		SceneryRecord r;
		r.shape = o.m_ObjectType;
		r.frame = o.m_Frame;
		r.pos = o.m_Pos;
		r.quality = o.m_Quality;
		r.flags = o.m_flags;
		r.visible = o.m_Visible;
		return r;
	}

	bool SameScenery(const SceneryRecord& a, const SceneryRecord& b)
	{
		return a.shape == b.shape && a.frame == b.frame && a.quality == b.quality && a.flags == b.flags &&
			a.pos.x == b.pos.x && a.pos.y == b.pos.y && a.pos.z == b.pos.z;
	}

	bool s_hasPristine = false;
	// Fingerprint of which map object holds which id (see MapLayoutSignature).
	std::string s_mapLayoutSignature;

	// Saves find map objects by id. If a code change numbers the map's objects
	// differently, an old save would overwrite and remove the wrong ones. This
	// hashes every scenery id with its shape so a load can tell. Shape only:
	// it does not change with play, and frames or positions might.
	std::string MapLayoutSignature(const std::unordered_map<int, SceneryRecord>& scenery)
	{
		std::vector<std::pair<int, int>> idShapes;
		idShapes.reserve(scenery.size());
		for (const auto& [id, rec] : scenery)
			idShapes.emplace_back(id, rec.shape);
		std::sort(idShapes.begin(), idShapes.end());

		uint64_t hash = 1469598103934665603ull;   // FNV-1a
		auto mix = [&hash](uint32_t v)
		{
			for (int i = 0; i < 4; ++i)
			{
				hash ^= (v >> (8 * i)) & 0xffu;
				hash *= 1099511628211ull;
			}
		};
		for (const auto& [id, shape] : idShapes)
		{
			mix(static_cast<uint32_t>(id));
			mix(static_cast<uint32_t>(shape));
		}
		std::ostringstream out;
		out << std::hex << std::setw(16) << std::setfill('0') << hash << "-" << std::dec << idShapes.size();
		return out.str();
	}
	std::unordered_map<int, NpcRecord> s_pristineNpcRecords;
	std::unordered_map<int, SceneryRecord> s_pristineScenery;

	// Rebuild one piece of scenery the way the map loader places it.
	void RecreateScenery(int id, const SceneryRecord& rec)
	{
		auto obj = std::make_unique<U7Object>();
		U7Object* raw = obj.get();
		raw->m_ID = id;
		raw->Init("Data/Units/Walker.cfg", rec.shape, rec.frame);
		raw->m_ID = id;
		raw->m_UnitType = U7Object::UnitTypes::UNIT_TYPE_STATIC;
		raw->m_Quality = rec.quality;
		raw->m_flags = rec.flags;
		raw->m_Visible = rec.visible;
		g_objectList[id] = std::move(obj);
		raw->SetInitialPos(rec.pos);
	}

	// Staging a loaded object (LoadFromJson -> SetPos) registers it in the chunk
	// lists. A load that fails before commit must take it out again before the
	// object is freed, or the chunk lists keep a dangling pointer.
	void UnregisterFromChunks(U7Object* o)
	{
		if (!o)
			return;
		const Vector2 c = o->GetChunkPos();
		const int x = static_cast<int>(c.x);
		const int y = static_cast<int>(c.y);
		if (x < 0 || x >= 192 || y < 0 || y >= 192)
			return;
		auto& chunk = g_chunkObjectMap[x][y];
		chunk.erase(std::remove(chunk.begin(), chunk.end(), o), chunk.end());
	}

	// Undo on scope exit unless disarmed (keeps a failed load from changing anything).
	struct UndoOnExit
	{
		std::function<void()> undo;
		bool armed = true;
		~UndoOnExit()
		{
			if (armed && undo)
				undo();
		}
	};
}

void GameSerializer::CapturePristineWorld()
{
	s_pristineNpcRecords.clear();
	for (const auto& [id, npc] : g_NPCData)
	{
		if (npc)
			s_pristineNpcRecords[id] = ReadNpcRecord(*npc);
	}

	s_pristineScenery.clear();
	for (const auto& [id, obj] : g_objectList)
	{
		if (obj && obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_STATIC && !obj->GetIsDead())
			s_pristineScenery[id] = ReadScenery(*obj);
	}
	s_hasPristine = true;
	s_mapLayoutSignature = MapLayoutSignature(s_pristineScenery);
	Log("GameSerializer::CapturePristineWorld - map layout " + s_mapLayoutSignature);
	Log("GameSerializer::CapturePristineWorld - " + std::to_string(s_pristineNpcRecords.size()) +
		" NPC records, " + std::to_string(s_pristineScenery.size()) + " scenery objects");
}

bool GameSerializer::HasPristineWorld()
{
	return s_hasPristine;
}

namespace
{
	std::string s_newGameSnapshot;
}

void GameSerializer::CaptureNewGameSnapshot()
{
	std::ostringstream stream;
	if (SaveToStream(stream, "New game"))
	{
		s_newGameSnapshot = stream.str();
		Log("GameSerializer::CaptureNewGameSnapshot - " + std::to_string(s_newGameSnapshot.size() / 1024) + " KB");
	}
	else
	{
		s_newGameSnapshot.clear();
		Log("GameSerializer::CaptureNewGameSnapshot - FAILED: " + s_lastError);
	}
}

bool GameSerializer::RestoreNewGameSnapshot()
{
	if (s_newGameSnapshot.empty())
	{
		SetError("No new-game snapshot");
		return false;
	}
	std::istringstream stream(s_newGameSnapshot);
	return LoadFromStream(stream);
}

std::optional<std::string> GameSerializer::TakePendingSessionJson()
{
	std::optional<std::string> pending = std::move(s_pendingSessionJson);
	s_pendingSessionJson.reset();
	return pending;
}

// ============================================================================
// Error Handling
// ============================================================================

void GameSerializer::SetError(const std::string& error)
{
	s_lastError = error;
	Log("GameSerializer Error: " + error);
}

std::string GameSerializer::GetLastError()
{
	return s_lastError;
}

// ============================================================================
// Filename Sanitization
// ============================================================================

std::string GameSerializer::SanitizeSaveName(const std::string& name)
{
	std::string sanitized;

	for (char c : name)
	{
		// Replace Windows reserved characters with underscore
		// Reserved: < > : " / \ | ? *
		// Also replace control characters (ASCII 0-31)
		if (c < 32 || c == '<' || c == '>' || c == ':' || c == '"' ||
		    c == '/' || c == '\\' || c == '|' || c == '?' || c == '*')
		{
			sanitized += '_';
		}
		else
		{
			sanitized += c;
		}
	}

	// Trim trailing spaces and periods (Windows doesn't allow these at end)
	while (!sanitized.empty() && (sanitized.back() == ' ' || sanitized.back() == '.'))
	{
		sanitized.pop_back();
	}

	// Ensure we have a valid filename
	if (sanitized.empty())
	{
		sanitized = "save";
	}

	return sanitized;
}

// ============================================================================
// File Path Helpers
// ============================================================================

std::string GameSerializer::BuildSaveFilePath(int slotNumber, const std::string& saveName)
{
	std::string sanitizedName = SanitizeSaveName(saveName);
	return "Saves/" + std::to_string(slotNumber) + "_" + sanitizedName + ".json";
}

std::string GameSerializer::GetSaveFilePath(int slotNumber)
{
	// Scan directory for file matching "{slot}_*.json" pattern
	std::string saveDir = "Saves";
	std::string slotPrefix = std::to_string(slotNumber) + "_";

	try
	{
		if (!fs::exists(saveDir))
		{
			return "";
		}

		for (const auto& entry : fs::directory_iterator(saveDir))
		{
			if (entry.is_regular_file())
			{
				std::string filename = entry.path().filename().string();
				// Check if filename starts with slot number and ends with .json
				if (filename.substr(0, slotPrefix.length()) == slotPrefix &&
					filename.length() > 5 &&
					filename.substr(filename.length() - 5) == ".json")
				{
					return entry.path().string();
				}
			}
		}
	}
	catch (const std::exception& e)
	{
		Log("GameSerializer::GetSaveFilePath - Exception: " + std::string(e.what()));
	}

	return "";
}

// ============================================================================
// Slot Query Methods
// ============================================================================

bool GameSerializer::DoesSaveExist(int slotNumber)
{
	// Validate slot number (0-9 for 10 slots)
	if (slotNumber < 0 || slotNumber > 9)
	{
		return false;
	}

	std::string filePath = GetSaveFilePath(slotNumber);
	return !filePath.empty();
}

std::string GameSerializer::GetSaveName(int slotNumber)
{
	// Validate slot number
	if (slotNumber < 0 || slotNumber > 9)
	{
		return "";
	}

	std::string filePath = GetSaveFilePath(slotNumber);
	if (filePath.empty())
	{
		return "";
	}

	// Extract filename from path
	fs::path path(filePath);
	std::string filename = path.filename().string();

	// Find the underscore after slot number
	size_t underscorePos = filename.find('_');
	if (underscorePos == std::string::npos)
	{
		return "";
	}

	// Extract the save name (between underscore and .json)
	size_t jsonPos = filename.rfind(".json");
	if (jsonPos == std::string::npos || jsonPos <= underscorePos + 1)
	{
		return "";
	}

	// Return the save name as-is (no decoding needed since we just sanitize, not encode)
	return filename.substr(underscorePos + 1, jsonPos - underscorePos - 1);
}

time_t GameSerializer::GetSaveTimestamp(int slotNumber)
{
	// Validate slot number
	if (slotNumber < 0 || slotNumber > 9)
	{
		return 0;
	}

	std::string filePath = GetSaveFilePath(slotNumber);
	if (filePath.empty())
	{
		return 0;
	}

	try
	{
		auto ftime = fs::last_write_time(filePath);
		// Convert file_time to time_t
		auto sctp = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
			ftime - fs::file_time_type::clock::now() + std::chrono::system_clock::now());
		return std::chrono::system_clock::to_time_t(sctp);
	}
	catch (const std::exception& e)
	{
		Log("GameSerializer::GetSaveTimestamp - Exception: " + std::string(e.what()));
		return 0;
	}
}

// ============================================================================
// Save/Load Operations
// ============================================================================

bool GameSerializer::SaveGame(int slotNumber, const std::string& saveName)
{
	if (g_mainState && !g_mainState->IsSaveLoadAllowed())
	{
		SetError("Saving is disabled in Sandbox mode");
		return false;
	}
	std::string busyReason;
	if (g_mainState && !g_mainState->CanSaveNow(busyReason))
	{
		SetError("You can't save right now - " + busyReason);
		return false;
	}

	// Validate slot number (0-9)
	if (slotNumber < 0 || slotNumber > 9)
	{
		SetError("Invalid save slot number");
		return false;
	}

	// Validate save name
	if (saveName.empty())
	{
		SetError("Save name cannot be empty");
		return false;
	}

	if (saveName.length() > 64)
	{
		SetError("Save name is too long - maximum 64 characters");
		return false;
	}

	try
	{
		// Ensure save directory exists
		std::string saveDir = "Saves";
		if (!fs::exists(saveDir))
		{
			fs::create_directories(saveDir);
		}

		// Atomic save: write to temp, then rename over the slot (crash-safe).
		std::string filePath = BuildSaveFilePath(slotNumber, saveName);
		std::string tempPath = filePath + ".tmp";

		{
			std::ofstream file(tempPath, std::ios::binary | std::ios::trunc);
			if (!file.is_open())
			{
				SetError("Cannot write to save folder - check permissions");
				return false;
			}

			if (!SaveToStream(file, saveName))
			{
				file.close();
				std::error_code ec;
				fs::remove(tempPath, ec);
				return false;
			}
			file.flush();
			if (!file.good())
			{
				file.close();
				std::error_code ec;
				fs::remove(tempPath, ec);
				SetError("Failed to write complete save file");
				return false;
			}
			file.close();
		}

		// Remove any other file occupying this slot (different save name).
		std::string existingFile = GetSaveFilePath(slotNumber);
		if (!existingFile.empty() && existingFile != filePath && fs::exists(existingFile))
		{
			std::error_code ec;
			fs::remove(existingFile, ec);
		}

		// Replace destination with temp (rename is atomic on same filesystem).
		std::error_code ec;
		fs::remove(filePath, ec); // ignore if missing
		fs::rename(tempPath, filePath, ec);
		if (ec)
		{
			// Fallback: copy then remove temp
			fs::copy_file(tempPath, filePath, fs::copy_options::overwrite_existing, ec);
			fs::remove(tempPath, ec);
			if (ec)
			{
				SetError("Failed to finalize save file - " + ec.message());
				return false;
			}
		}

		Log("GameSerializer::SaveGame - Successfully saved to " + filePath);
		return true;
	}
	catch (const std::exception& e)
	{
		SetError("Failed to save game - " + std::string(e.what()));
		return false;
	}
}

bool GameSerializer::LoadGame(int slotNumber)
{
	if (g_mainState && !g_mainState->IsSaveLoadAllowed())
	{
		SetError("Loading is disabled in Sandbox mode");
		return false;
	}

	// Validate slot number (0-9)
	if (slotNumber < 0 || slotNumber > 9)
	{
		SetError("Invalid save slot number");
		return false;
	}

	// Find save file
	std::string filePath = GetSaveFilePath(slotNumber);
	if (filePath.empty())
	{
		SetError("No save file found in this slot");
		return false;
	}

	try
	{
		// Open file for reading
		std::ifstream file(filePath);
		if (!file.is_open())
		{
			SetError("Cannot read save file");
			return false;
		}

		// Load save data
		if (!LoadFromStream(file))
		{
			file.close();
			return false;
		}

		file.close();
		Log("GameSerializer::LoadGame - Successfully loaded from " + filePath);
		return true;
	}
	catch (const std::exception& e)
	{
		SetError("Failed to load game - " + std::string(e.what()));
		return false;
	}
}

bool GameSerializer::SaveToStream(std::ostream& stream, const std::string& saveName)
{
	try
	{
		json saveData;

		// Version and metadata. 1.1: NPC records, scenery changes, Light spell.
		// 1.2: food levels count.
		saveData["version"] = "1.2.0";

		// Timestamp (ISO 8601 format)
		auto now = std::chrono::system_clock::now();
		auto time = std::chrono::system_clock::to_time_t(now);
		std::tm tm;
#ifdef _WIN32
		localtime_s(&tm, &time);
#else
		localtime_r(&time, &tm);
#endif
		char timestamp[32];
		strftime(timestamp, sizeof(timestamp), "%Y-%m-%dT%H:%M:%S", &tm);
		saveData["timestamp"] = timestamp;

		// Game time
		saveData["gameTime"]["hour"] = g_hour;
		saveData["gameTime"]["minute"] = g_minute;
		saveData["gameTime"]["scheduleTime"] = g_scheduleTime;
		saveData["gameTime"]["dayOfMonth"] = g_dayOfMonth;
		saveData["gameTime"]["month"] = g_month;
		saveData["gameTime"]["britannianYear"] = g_britannianYear;
		saveData["gameTime"]["britannianDayIndex"] = g_britannianDayIndex;
		saveData["gameTime"]["seanceExpireAtMinute"] = g_seanceExpireAtMinute;
		saveData["gameTime"]["usecodeTimers"] = json::array();
		for (const int64_t timer : g_usecodeTimers)
			saveData["gameTime"]["usecodeTimers"].push_back(timer);

		// Weather state (akin to original WEATHER.DAT)
		if (g_WeatherSystem)
		{
			saveData["weather"] = g_WeatherSystem->SaveToJson();
		}

		// Session / camera (optional restore for continuity).
		// combatMode alone is not enough: the encounter (style, turn, orders) is session.combat.
		saveData["session"]["combatMode"] = g_isCombatMode;
		if (g_mainState)
		{
			g_mainState->WriteSessionCombat(saveData["session"]);
		}
		if (g_SoundSystem)
		{
			saveData["session"]["music"] = {
				{"song", g_SoundSystem->GetCurrentMusicName()},
				{"loops", g_SoundSystem->IsMusicLooping()}
			};
		}
		saveData["session"]["camera"] = {
			{"target", { g_camera.target.x, g_camera.target.y, g_camera.target.z }},
			{"position", { g_camera.position.x, g_camera.position.y, g_camera.position.z }},
			{"distance", g_cameraDistance},
			{"rotation", g_cameraRotation},
			{"lockObjectId", g_cameraLockObjectId}
		};

		// Player state
		if (g_Player != nullptr)
		{
			saveData["player"] = g_Player->SaveToJson();
		}
		else
		{
			SetError("Cannot save - player object is null");
			return false;
		}

		// Save dynamic objects: anything that is not permanent scenery.
		// UNIT_TYPE_STATIC = immovable + unusable scenery only (see U7Object::Init).
		// Doors, scripted fixtures, pickups, NPCs, eggs, monsters are all saved.
		json objectsArray = json::array();
		for (const auto& [id, obj] : g_objectList)
		{
			// Skip null, dead, or static scenery
			if (obj == nullptr || obj->GetIsDead())
				continue;

			if (obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_STATIC)
				continue;

			objectsArray.push_back(obj->SaveToJson());
		}
		saveData["objects"] = objectsArray;

		// NPC records (npc.dat fields that play changes), for every NPC.
		json npcRecords = json::array();
		for (const auto& [npcId, npc] : g_NPCData)
		{
			if (npc)
				npcRecords.push_back(NpcRecordToJson(npcId, ReadNpcRecord(*npc)));
		}
		saveData["npcRecords"] = npcRecords;

		// Fixed scenery that differs from the map: changed or created during
		// play (saved whole), or removed (ids only).
		if (s_hasPristine)
		{
			json sceneryObjects = json::array();
			json sceneryRemoved = json::array();
			for (const auto& [id, obj] : g_objectList)
			{
				if (!obj || obj->GetIsDead() || obj->m_UnitType != U7Object::UnitTypes::UNIT_TYPE_STATIC)
					continue;
				auto p = s_pristineScenery.find(id);
				if (p == s_pristineScenery.end() || !SameScenery(ReadScenery(*obj), p->second))
					sceneryObjects.push_back(obj->SaveToJson());
			}
			for (const auto& [id, rec] : s_pristineScenery)
			{
				auto it = g_objectList.find(id);
				const bool gone = it == g_objectList.end() || !it->second || it->second->GetIsDead() ||
					it->second->m_UnitType != U7Object::UnitTypes::UNIT_TYPE_STATIC;
				if (gone)
					sceneryRemoved.push_back(id);
			}
			saveData["scenery"]["objects"] = sceneryObjects;
			saveData["scenery"]["removed"] = sceneryRemoved;
		}

		// Light spell (game minutes left).
		saveData["spellLightRemaining"] = g_spellLightRemaining;

		// Global state
		saveData["nextObjectID"] = g_CurrentUnitID;
		if (s_hasPristine)
			saveData["mapLayout"] = s_mapLayoutSignature;

		// Save global flags
		json flagsArray = json::array();
		if (g_ScriptingSystem != nullptr)
		{
			for (const auto& [flagId, value] : g_ScriptingSystem->m_flags)
			{
				if (value)  // Only save flags that are set to true
					flagsArray.push_back(flagId);
			}
		}
		else
		{
			Log("GameSerializer::SaveToStream - WARNING: g_ScriptingSystem is null!");
		}
		saveData["flags"] = flagsArray;
		Log("GameSerializer::SaveToStream - Saved " + std::to_string(flagsArray.size()) + " true flags");

		//  Save NPCData structure


		// Write to stream with indentation for readability
		stream << saveData.dump(2);

		Log("GameSerializer::SaveToStream - Saved " + std::to_string(objectsArray.size()) + " objects");
		return true;
	}
	catch (const json::exception& e)
	{
		SetError("JSON serialization error - " + std::string(e.what()));
		return false;
	}
	catch (const std::exception& e)
	{
		SetError("Failed to create save file - " + std::string(e.what()));
		return false;
	}
}

bool GameSerializer::LoadFromStream(std::istream& stream)
{
	try
	{
		// Parse and validate fully BEFORE mutating live world state.
		json saveData = json::parse(stream);

		if (!saveData.contains("version"))
		{
			SetError("Save file is incomplete or corrupted");
			return false;
		}

		std::string version = saveData["version"];
		// Accept 1.0.0 and future 1.x with optional new fields.
		if (version != "1.0.0" && version.rfind("1.", 0) != 0)
		{
			SetError("Save file is from a different version of the game (" + version + ")");
			return false;
		}

		if (!saveData.contains("objects") || !saveData["objects"].is_array())
		{
			SetError("Save file is missing objects data");
			return false;
		}
		// The save's objects only line up with the map if both number the map's
		// objects the same way. Refuse rather than overwrite the wrong ones.
		// (Saves made before this check have no fingerprint and load as before.)
		if (s_hasPristine && saveData.contains("mapLayout") && saveData["mapLayout"].is_string() &&
		    saveData["mapLayout"].get<std::string>() != s_mapLayoutSignature)
		{
			SetError("This save was made by a build that numbers the map's objects differently, "
				"so loading it would damage the world.");
			Log("GameSerializer::LoadFromStream - map layout mismatch: save " +
				saveData["mapLayout"].get<std::string>() + ", world " + s_mapLayoutSignature);
			return false;
		}
		if (!saveData.contains("player"))
		{
			SetError("Save file is missing player data");
			return false;
		}
		if (g_Player == nullptr)
		{
			SetError("Cannot load - player object is null");
			return false;
		}

		// NPC records go back first: rebuilding a saved NPC object (NPCInit)
		// reads its record (max HP, death pose). Start from the records as the
		// map loaded them, so loading in this session matches loading after a
		// restart, then apply the save's. Undone if the load fails before commit.
		std::unordered_map<int, NpcRecord> npcBackup;
		for (const auto& [npcId, npc] : g_NPCData)
		{
			if (npc)
				npcBackup[npcId] = ReadNpcRecord(*npc);
		}
		UndoOnExit restoreNpcRecords;
		restoreNpcRecords.undo = [&npcBackup]()
		{
			for (const auto& [npcId, rec] : npcBackup)
			{
				auto it = g_NPCData.find(npcId);
				if (it != g_NPCData.end() && it->second)
					WriteNpcRecord(*it->second, rec);
			}
		};
		if (s_hasPristine)
		{
			for (const auto& [npcId, rec] : s_pristineNpcRecords)
			{
				auto it = g_NPCData.find(npcId);
				if (it != g_NPCData.end() && it->second)
					WriteNpcRecord(*it->second, rec);
			}
		}
		// Before 1.2 everyone started with no food and eating gave none. Raise
		// those saves to the starting level.
		const bool foodNeverCounted = version.rfind("1.0", 0) == 0 || version.rfind("1.1", 0) == 0;
		if (saveData.contains("npcRecords") && saveData["npcRecords"].is_array())
		{
			for (const auto& entry : saveData["npcRecords"])
			{
				const int npcId = entry.value("id", -1);
				auto it = g_NPCData.find(npcId);
				if (it == g_NPCData.end() || !it->second)
					continue;
				NpcRecord rec = ReadNpcRecord(*it->second);
				NpcRecordFromJson(entry, rec);
				if (foodNeverCounted && rec.food < kStartingFood)
					rec.food = kStartingFood;
				WriteNpcRecord(*it->second, rec);
			}
		}

		// Stage objects off-world first so a failed create does not wipe the live game.
		std::vector<std::unique_ptr<U7Object>> staged;
		staged.reserve(saveData["objects"].size());
		std::unordered_map<int, U7Object*> stagedById;
		UndoOnExit unregisterStaged;
		unregisterStaged.undo = [&staged]()
		{
			for (auto& up : staged)
				UnregisterFromChunks(up.get());
		};

		// Snapshot egg configs from the live world before wipe. Older saves only stored
		// hasTriggered/shouldReset; monster shape and criteria came from FIXED.DAT at
		// world load. Matching by object id restores that config for incomplete saves.
		std::unordered_map<int, EggData> liveEggConfigById;
		// Moongates carry an egg record the save does not store (it comes
		// from IREG at world load, like the eggs above).
		std::unordered_map<int, EggData> liveGateEggById;
		for (const auto& [id, obj] : g_objectList)
		{
			if (obj && obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_EGG)
				liveEggConfigById[id] = obj->m_eggData;
			if (obj && obj->m_isGateEgg)
				liveGateEggById[id] = obj->m_eggData;
		}
		auto restoreGateEgg = [&liveGateEggById](U7Object* raw)
		{
			auto it = liveGateEggById.find(raw->m_ID);
			if (it == liveGateEggById.end())
				return;
			raw->m_isGateEgg = true;
			raw->m_eggData = it->second;
			raw->m_eggData.m_hasTriggered = false;
		};

		for (const auto& objData : saveData["objects"])
		{
			PumpBusyFrame();
			U7Object* raw = U7Object::LoadFromJson(objData);
			if (raw == nullptr)
			{
				SetError("Save file contains an object that failed to load");
				return false;
			}
			if (stagedById.count(raw->m_ID))
			{
				const int dupId = raw->m_ID;
				UnregisterFromChunks(raw);
				delete raw;
				SetError("Save file has duplicate object id " + std::to_string(dupId));
				return false;
			}

			// Back-fill egg config when the save lacked full egg fields.
			if (raw->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_EGG &&
			    !objData.contains("m_monsterShape") &&
			    !objData.contains("m_eggType"))
			{
				auto eggIt = liveEggConfigById.find(raw->m_ID);
				if (eggIt != liveEggConfigById.end())
				{
					const bool hasTriggered = raw->m_eggData.m_hasTriggered;
					const bool shouldReset = raw->m_eggData.m_shouldReset;
					raw->m_eggData = eggIt->second;
					raw->m_eggData.m_hasTriggered = hasTriggered;
					raw->m_eggData.m_shouldReset = shouldReset;
				}
			}

			restoreGateEgg(raw);
			stagedById[raw->m_ID] = raw;
			staged.emplace_back(raw);
		}

		// Scenery that differs from the map (see SaveToStream).
		std::vector<std::unique_ptr<U7Object>> stagedScenery;
		std::vector<int> removedScenery;
		UndoOnExit unregisterScenery;
		unregisterScenery.undo = [&stagedScenery]()
		{
			for (auto& up : stagedScenery)
				UnregisterFromChunks(up.get());
		};
		if (saveData.contains("scenery") && saveData["scenery"].is_object())
		{
			const auto& scenery = saveData["scenery"];
			if (scenery.contains("objects") && scenery["objects"].is_array())
			{
				for (const auto& objData : scenery["objects"])
				{
					U7Object* raw = U7Object::LoadFromJson(objData);
					if (raw == nullptr)
					{
						SetError("Save file contains scenery that failed to load");
						return false;
					}
					raw->m_UnitType = U7Object::UnitTypes::UNIT_TYPE_STATIC;
					if (stagedById.count(raw->m_ID))
					{
						const int dupId = raw->m_ID;
						UnregisterFromChunks(raw);
						delete raw;
						SetError("Save file has duplicate object id " + std::to_string(dupId));
						return false;
					}
					restoreGateEgg(raw);
					stagedScenery.emplace_back(raw);
				}
			}
			if (scenery.contains("removed") && scenery["removed"].is_array())
				removedScenery = scenery["removed"].get<std::vector<int>>();
		}

		// ---- Commit point: mutate live world ----
		// From here the chunk lists are rebuilt (RebuildWorldFromLoadedData).
		restoreNpcRecords.armed = false;
		unregisterStaged.armed = false;
		unregisterScenery.armed = false;

		// Bolts are reattached from the session after the world rebuild.
		g_flyingProjectiles.clear();
		// Gold, blasts, charms, might delays, and mist do not survive a load.
		ClearSeventhCirclePending();

		// Stop scripts before destroying objects they may reference.
		if (g_ScriptingSystem)
			g_ScriptingSystem->ClearAllCoroutines();

		// Empty the chunk lists before their objects go. Placing scenery below
		// updates the walk map, which reads them, and would find freed objects.
		for (auto& column : g_chunkObjectMap)
		{
			for (auto& chunk : column)
				chunk.clear();
		}

		// Clear dynamic objects; keep permanent static scenery.
		auto it = g_objectList.begin();
		while (it != g_objectList.end())
		{
			if (it->second == nullptr || it->second->m_UnitType != U7Object::UnitTypes::UNIT_TYPE_STATIC)
				it = g_objectList.erase(it);
			else
				++it;
		}

		// Scenery: back to the map as loaded (drop scenery made or changed in
		// play, rebuild what was removed), then apply the save's changes.
		if (s_hasPristine)
		{
			int sceneryReset = 0;
			for (auto sit = g_objectList.begin(); sit != g_objectList.end(); )
			{
				U7Object* o = sit->second.get();
				if (o && o->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_STATIC)
				{
					auto p = s_pristineScenery.find(sit->first);
					if (p == s_pristineScenery.end() || o->GetIsDead() || !SameScenery(ReadScenery(*o), p->second))
					{
						sit = g_objectList.erase(sit);
						++sceneryReset;
						continue;
					}
				}
				++sit;
			}
			for (const auto& [id, rec] : s_pristineScenery)
			{
				if (g_objectList.find(id) == g_objectList.end())
				{
					RecreateScenery(id, rec);
					++sceneryReset;
				}
			}
			if (sceneryReset > 0)
				Log("GameSerializer::LoadFromStream - reset " + std::to_string(sceneryReset) + " scenery objects to the map");
		}
		for (int id : removedScenery)
		{
			auto sit = g_objectList.find(id);
			if (sit != g_objectList.end() && sit->second &&
			    sit->second->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_STATIC)
			{
				g_objectList.erase(sit);
			}
		}
		for (auto& up : stagedScenery)
		{
			const int id = up->m_ID;
			g_objectList[id] = std::move(up);
		}
		stagedScenery.clear();

		// Insert staged objects
		for (auto& up : staged)
		{
			int id = up->m_ID;
			g_objectList[id] = std::move(up);
		}
		staged.clear();
		stagedById.clear();

		// Game time
		if (saveData.contains("gameTime"))
		{
			g_hour = saveData["gameTime"].value("hour", 0);
			g_minute = saveData["gameTime"].value("minute", 0);
			g_scheduleTime = saveData["gameTime"].value("scheduleTime", 0);
			g_dayOfMonth = saveData["gameTime"].value("dayOfMonth", 1u);
			g_month = saveData["gameTime"].value("month", 1u);
			// Legacy saves without year: compatibility default only (do not reconstruct from dayIndex).
			g_britannianYear = saveData["gameTime"].value("britannianYear", 361u);
			if (g_dayOfMonth < 1 || g_dayOfMonth > 28)
			{
				g_dayOfMonth = 1;
			}
			if (g_month < 1 || g_month > 12)
			{
				g_month = 1;
			}
			if (saveData["gameTime"].contains("britannianDayIndex"))
			{
				g_britannianDayIndex = saveData["gameTime"]["britannianDayIndex"].get<uint64_t>();
			}
			else
			{
				// Legacy saves: derive from month/day, then continue ++ from there.
				SyncBritannianDayIndexFromCalendar();
			}
			g_seanceExpireAtMinute = saveData["gameTime"].value("seanceExpireAtMinute", static_cast<int64_t>(-1));
			// Older saves have no timers. They read as set when the game began.
			ResetUsecodeTimers();
			if (saveData["gameTime"].contains("usecodeTimers"))
			{
				const json& timers = saveData["gameTime"]["usecodeTimers"];
				for (size_t i = 0; i < timers.size() && i < static_cast<size_t>(kUsecodeTimerCount); ++i)
					g_usecodeTimers[i] = timers[i].get<int64_t>();
			}
		}

		if (g_WeatherSystem)
		{
			if (saveData.contains("weather"))
			{
				g_WeatherSystem->LoadFromJson(saveData["weather"]);
			}
			else
			{
				g_WeatherSystem->Init();
			}
		}

		if (saveData.contains("nextObjectID"))
			g_CurrentUnitID = saveData["nextObjectID"];

		// Older saves have no Light timer: the light goes out, as before.
		g_spellLightRemaining = saveData.value("spellLightRemaining", 0.0f);

		// Rewire NPCData -> object ID (map lookup, not size()).
		for (const auto& [id, obj] : g_objectList)
		{
			if (!obj || obj->m_UnitType != U7Object::UnitTypes::UNIT_TYPE_NPC)
				continue;
			auto npcIt = g_NPCData.find(obj->m_NPCID);
			if (npcIt != g_NPCData.end() && npcIt->second)
				npcIt->second->m_objectID = obj->m_ID;
		}

		// Player (uses SetPos for avatar; rebuilds party names)
		g_Player->LoadFromJson(saveData["player"]);

		// The player json just replaced the Avatar's panel stats. Write
		// base+bonus again so Might survives that overwrite.
		for (const auto& entry : g_objectList)
		{
			U7Object* unit = entry.second.get();
			if (unit && unit->m_mightEndsAt > 0.0f)
				unit->RestoreMightStats();
		}

		// Second pass: inventories + equipment (validate IDs exist)
		for (const auto& objData : saveData["objects"])
		{
			PumpBusyFrame();
			int objId = objData.value("id", -1);
			auto oit = g_objectList.find(objId);
			if (objId == -1 || oit == g_objectList.end() || !oit->second)
				continue;

			U7Object* obj = oit->second.get();

			if (objData.contains("inventoryIds") && objData["inventoryIds"].is_array())
			{
				obj->m_inventory.clear();
				for (int itemId : objData["inventoryIds"])
				{
					if (g_objectList.find(itemId) != g_objectList.end())
						obj->m_inventory.push_back(itemId);
					else
						Log("LoadFromStream: dropping missing inventory id " + std::to_string(itemId) +
							" from container " + std::to_string(objId));
				}
			}

			if (obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC &&
			    obj->m_NPCData != nullptr &&
			    objData.contains("equipment"))
			{
				const auto& equipment = objData["equipment"];
				auto setEq = [&](const char* key, EquipmentSlot slot)
				{
					if (!equipment.contains(key)) return;
					int itemId = equipment[key].get<int>();
					if (itemId == -1 || g_objectList.find(itemId) != g_objectList.end())
						obj->m_NPCData->SetEquippedItem(slot, itemId);
				};
				setEq("HEAD", EquipmentSlot::SLOT_HEAD);
				setEq("NECK", EquipmentSlot::SLOT_NECK);
				setEq("TORSO", EquipmentSlot::SLOT_TORSO);
				setEq("LEGS", EquipmentSlot::SLOT_LEGS);
				setEq("HANDS", EquipmentSlot::SLOT_HANDS);
				setEq("FEET", EquipmentSlot::SLOT_FEET);
				setEq("LEFT_HAND", EquipmentSlot::SLOT_LEFT_HAND);
				setEq("RIGHT_HAND", EquipmentSlot::SLOT_RIGHT_HAND);
				setEq("AMMO", EquipmentSlot::SLOT_AMMO);
				setEq("LEFT_RING", EquipmentSlot::SLOT_LEFT_RING);
				setEq("RIGHT_RING", EquipmentSlot::SLOT_RIGHT_RING);
				setEq("BELT", EquipmentSlot::SLOT_BELT);
				setEq("BACKPACK", EquipmentSlot::SLOT_BACKPACK);
				EnforceHandSlotRules(obj->m_NPCData);
			}
		}

		// Flags (only trues are stored)
		if (g_ScriptingSystem != nullptr)
		{
			g_ScriptingSystem->m_flags.clear();
			if (saveData.contains("flags") && saveData["flags"].is_array())
			{
				for (int flagId : saveData["flags"])
					g_ScriptingSystem->m_flags[flagId] = true;
				Log("GameSerializer::LoadFromStream - Restored " +
					std::to_string(saveData["flags"].size()) + " flags");
			}
			UpdateSeanceDeadline();
		}

		// Session / camera. Combat encounter is applied after the chunk rebuild,
		// once saved objects exist. Do not set g_isCombatMode here.
		if (saveData.contains("session"))
		{
			const auto& session = saveData["session"];
			if (session.contains("camera"))
			{
				const auto& cam = session["camera"];
				if (cam.contains("target") && cam["target"].is_array() && cam["target"].size() == 3)
				{
					g_camera.target.x = cam["target"][0];
					g_camera.target.y = cam["target"][1];
					g_camera.target.z = cam["target"][2];
				}
				if (cam.contains("position") && cam["position"].is_array() && cam["position"].size() == 3)
				{
					g_camera.position.x = cam["position"][0];
					g_camera.position.y = cam["position"][1];
					g_camera.position.z = cam["position"][2];
				}
				if (cam.contains("distance"))
					g_cameraDistance = cam["distance"].get<float>();
				if (cam.contains("rotation"))
					g_cameraRotation = cam["rotation"].get<float>();
				if (cam.contains("lockObjectId"))
					g_cameraLockObjectId = cam["lockObjectId"].get<int>();
			}
		}

		int staticCount = 0, objectCount = 0, npcCount = 0, totalCount = 0;
		for (const auto& [id, obj] : g_objectList)
		{
			if (!obj) continue;
			totalCount++;
			if (obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_STATIC)
				staticCount++;
			else if (obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC)
				npcCount++;
			else
				objectCount++;
		}

		Log("GameSerializer::LoadFromStream - g_objectList: " + std::to_string(totalCount) +
		    " (" + std::to_string(staticCount) + " static, " +
		    std::to_string(objectCount) + " objects, " + std::to_string(npcCount) + " NPCs)");

		// Saves made before a data fix still hold the stray objects.
		ApplyOriginalDataFixes();

		s_pendingSessionJson = saveData.contains("session") ? saveData["session"].dump() : std::string("{}");
		return true;
	}
	catch (const json::parse_error&)
	{
		SetError("Save file is corrupted or unreadable");
		return false;
	}
	catch (const json::exception& e)
	{
		SetError("Failed to parse save file - " + std::string(e.what()));
		return false;
	}
	catch (const std::exception& e)
	{
		SetError("Failed to load game - " + std::string(e.what()));
		return false;
	}
}

// ============================================================================
// Round-trip check
// ============================================================================

namespace
{
	using Snapshot = std::map<std::string, std::string>;

	std::string Num(float v, int decimals)
	{
		std::ostringstream os;
		os << std::fixed << std::setprecision(decimals) << v;
		std::string s = os.str();
		if (s == "-0.0" || s == "-0.00" || s == "-0.000" || s == "-0.0000")
			s.erase(0, 1);
		return s;
	}

	std::string Vec(const Vector3& v, int decimals)
	{
		return Num(v.x, decimals) + "," + Num(v.y, decimals) + "," + Num(v.z, decimals);
	}

	template <typename T>
	std::string List(const T& items)
	{
		std::string s;
		for (const auto& item : items)
		{
			if (!s.empty())
				s += ",";
			s += std::to_string(item);
		}
		return s;
	}

	std::string Remaining(float endsAt)
	{
		const float left = endsAt - SpellClockNow();
		return left > 0.0f ? Num(left, 1) : "0";
	}

	// The world, read straight from the live objects and globals rather than
	// through SaveToJson, so a field the save forgets shows up as a difference.
	Snapshot TakeWorldSnapshot()
	{
		Snapshot s;
		auto put = [&s](const std::string& key, const std::string& value) { s[key] = value; };

		put("time.hour", std::to_string(g_hour));
		put("time.minute", std::to_string(g_minute));
		put("time.scheduleTime", std::to_string(g_scheduleTime));
		put("time.dayOfMonth", std::to_string(g_dayOfMonth));
		put("time.month", std::to_string(g_month));
		put("time.year", std::to_string(g_britannianYear));
		put("time.dayIndex", std::to_string(g_britannianDayIndex));
		put("time.seanceExpireAtMinute", std::to_string(g_seanceExpireAtMinute));
		for (int i = 0; i < kUsecodeTimerCount; ++i)
			put("time.usecodeTimer" + std::to_string(i), std::to_string(g_usecodeTimers[i]));
		put("spell.lightRemaining", Num(g_spellLightRemaining, 2));
		put("world.nextObjectID", std::to_string(g_CurrentUnitID));
		put("world.combatMode", g_isCombatMode ? "1" : "0");
		put("camera.lockObjectId", std::to_string(g_cameraLockObjectId));
		if (g_WeatherSystem)
			put("weather", g_WeatherSystem->SaveToJson().dump());

		if (g_ScriptingSystem)
		{
			std::vector<int> flags;
			for (const auto& [flagId, value] : g_ScriptingSystem->m_flags)
			{
				if (value)
					flags.push_back(flagId);
			}
			std::sort(flags.begin(), flags.end());
			put("flags", List(flags));
		}

		if (g_Player)
		{
			put("player.name", g_Player->GetPlayerName());
			put("player.male", g_Player->GetIsMale() ? "1" : "0");
			put("player.gold", std::to_string(GetPartyGold()));
			put("player.str", std::to_string(g_Player->GetStr()));
			put("player.dex", std::to_string(g_Player->GetDex()));
			put("player.int", std::to_string(g_Player->GetInt()));
			put("player.combat", std::to_string(g_Player->GetCombat()));
			put("player.magic", std::to_string(g_Player->GetMagic()));
			put("player.training", std::to_string(g_Player->GetTrainingPoints()));
			put("player.party", List(g_Player->GetPartyMemberIds()));
			put("player.selected", std::to_string(g_Player->GetSelectedPartyMember()));
			U7Object* avatar = g_Player->GetAvatarObject();
			put("player.avatarObject", std::to_string(avatar ? (int)avatar->m_ID : -1));
		}

		for (const auto& [npcId, npc] : g_NPCData)
		{
			if (!npc)
				continue;
			const std::string k = "npc." + std::to_string(npcId) + ".";
			put(k + "str", std::to_string(npc->str));
			put(k + "dex", std::to_string(npc->dex));
			put(k + "iq", std::to_string(npc->iq));
			put(k + "combat", std::to_string(npc->combat));
			put(k + "magic", std::to_string(npc->magic));
			put(k + "DAM", std::to_string(npc->DAM));
			put(k + "xp", std::to_string(npc->xp));
			put(k + "training", std::to_string(npc->training));
			put(k + "food", std::to_string(npc->food));
			put(k + "status", std::to_string(npc->status));
			put(k + "status2", std::to_string(npc->status2));
			put(k + "status3", std::to_string(npc->status3));
			put(k + "health", std::to_string(npc->health));
			put(k + "type", std::to_string(npc->type));
			put(k + "oppressor", std::to_string(npc->oppressor));
			put(k + "shapeId", std::to_string(npc->shapeId));
			put(k + "objectID", std::to_string(npc->m_objectID));
			std::string equipment;
			for (const auto& [slot, itemId] : npc->m_equipment)
			{
				if (itemId != -1)
					equipment += std::to_string(static_cast<int>(slot)) + ":" + std::to_string(itemId) + " ";
			}
			put(k + "equipment", equipment);
		}

		int objects = 0;
		for (const auto& [id, obj] : g_objectList)
		{
			if (!obj || obj->GetIsDead())
				continue;
			++objects;
			const U7Object& o = *obj;
			const std::string k = "obj." + std::to_string(id) + ".";
			put(k + "type", std::to_string(static_cast<int>(o.m_UnitType)));
			put(k + "shape", std::to_string(o.m_ObjectType));
			put(k + "frame", std::to_string(o.m_Frame));
			put(k + "quality", std::to_string(o.m_Quality));
			put(k + "flags", std::to_string(o.m_flags));
			if (o.m_isContained)
			{
				put(k + "in", std::to_string(o.m_containingObjectId));
				put(k + "invPos", Num(o.m_InventoryPos.x, 2) + "," + Num(o.m_InventoryPos.y, 2));
			}
			else
			{
				put(k + "pos", Vec(o.m_Pos, 3));
			}
			if (o.m_isContainer)
				put(k + "container", "1");
			if (!o.m_inventory.empty())
				put(k + "inventory", List(o.m_inventory));
			if (o.m_virtueMarked)
				put(k + "virtue", Num(o.m_virtueX, 2) + "," + Num(o.m_virtueY, 2) + "," + Num(o.m_virtueZ, 2));

			const bool creature = o.m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC ||
				o.m_UnitType == U7Object::UnitTypes::UNIT_TYPE_MONSTER;
			if (creature)
			{
				put(k + "dir", Vec(o.m_Direction, 3));
				put(k + "hp", Num(o.m_hp, 2));
				put(k + "maxHp", Num(o.m_BaseMaxHP, 2));
				put(k + "mana", Num(o.m_mana, 2));
				put(k + "combat", Num(o.m_combat, 2));
				put(k + "magic", Num(o.m_magic, 2));
				put(k + "team", std::to_string(o.m_Team));
				put(k + "speed", Num(o.m_speed, 2));
				put(k + "attackMode", std::to_string(o.m_attackMode));
				put(k + "protected", o.m_combatProtected ? "1" : "0");
				put(k + "fearOppressor", std::to_string(o.m_fearOppressorId));
				put(k + "sleep", std::to_string(o.m_sleepTurnsRemaining) + "/" + Remaining(o.m_sleepEndsAt));
				put(k + "dance", std::to_string(o.m_danceTurnsRemaining) + "/" + Remaining(o.m_danceEndsAt));
				put(k + "invisibility", Remaining(o.m_invisibilityEndsAt));
				put(k + "charm", Remaining(o.m_charmEndsAt));
				put(k + "might", Remaining(o.m_mightEndsAt));
			}
			if (o.m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC)
			{
				put(k + "npcId", std::to_string(o.m_NPCID));
				put(k + "lastSchedule", std::to_string(o.m_lastSchedule));
				put(k + "conversation", o.m_hasConversationTree ? "1" : "0");
			}
			if (o.m_fireFieldTurnsRemaining > 0 || o.m_fireFieldEndsAt > 0.0f)
				put(k + "fireField", std::to_string(o.m_fireFieldTurnsRemaining) + "/" + Remaining(o.m_fireFieldEndsAt));
			if (o.m_UnitType == U7Object::UnitTypes::UNIT_TYPE_EGG)
			{
				const EggData& e = o.m_eggData;
				put(k + "egg", std::to_string(static_cast<int>(e.m_type)) + " crit " +
					std::to_string(static_cast<int>(e.m_criteria)) + " dist " + std::to_string(e.m_distance) +
					" prob " + std::to_string(e.m_probability) + " trig " + std::to_string(e.m_hasTriggered) +
					" once " + std::to_string(e.m_onceOnly) + " reset " + std::to_string(e.m_shouldReset) +
					" auto " + std::to_string(e.m_autoReset) + " noct " + std::to_string(e.m_nocturnal) +
					" rolled " + std::to_string(e.m_rolledThisVisit) + " monster " +
					std::to_string(e.m_monsterShape) + ":" + std::to_string(e.m_monsterFrame) +
					" usecode " + std::to_string(e.m_usecodeFunc));
			}
		}
		put("world.objectCount", std::to_string(objects));

		// Every object on the map is in exactly the chunk its position says.
		int notInChunk = 0;
		int duplicated = 0;
		int stray = 0;
		std::unordered_map<const U7Object*, int> seen;
		for (int x = 0; x < 192; ++x)
		{
			for (int y = 0; y < 192; ++y)
			{
				for (const U7Object* o : g_chunkObjectMap[x][y])
					++seen[o];
			}
		}
		std::unordered_set<const U7Object*> live;
		for (const auto& [id, obj] : g_objectList)
		{
			if (!obj)
				continue;
			live.insert(obj.get());
			if (obj->m_isContained || obj->GetIsDead())
				continue;
			auto it = seen.find(obj.get());
			if (it == seen.end())
				++notInChunk;
			else if (it->second > 1)
				++duplicated;
		}
		for (const auto& [o, count] : seen)
		{
			if (!live.count(o))
				++stray;
		}
		put("chunks.notRegistered", std::to_string(notInChunk));
		put("chunks.registeredTwice", std::to_string(duplicated));
		put("chunks.strayPointers", std::to_string(stray));
		return s;
	}

	// Order arrays built from hash maps, so two saves of one world compare equal.
	void NormalizeSave(json& j)
	{
		j.erase("timestamp");
		auto sortById = [](json& arr)
		{
			if (!arr.is_array())
				return;
			std::vector<json> items(arr.begin(), arr.end());
			std::sort(items.begin(), items.end(), [](const json& a, const json& b)
			{
				return a.value("id", 0) < b.value("id", 0);
			});
			arr = json(items);
		};
		if (j.contains("objects"))
			sortById(j["objects"]);
		if (j.contains("npcRecords"))
			sortById(j["npcRecords"]);
		if (j.contains("scenery") && j["scenery"].contains("objects"))
			sortById(j["scenery"]["objects"]);
		auto sortInts = [](json& arr)
		{
			if (!arr.is_array())
				return;
			std::vector<int> v = arr.get<std::vector<int>>();
			std::sort(v.begin(), v.end());
			arr = v;
		};
		if (j.contains("flags"))
			sortInts(j["flags"]);
		if (j.contains("scenery") && j["scenery"].contains("removed"))
			sortInts(j["scenery"]["removed"]);
	}
}

int GameSerializer::RunRoundTripCheck(std::string& outSummary)
{
	if (!g_mainState || !g_Player)
	{
		outSummary = "Round-trip check: the game is not running";
		return -1;
	}

	const Snapshot before = TakeWorldSnapshot();

	std::stringstream first;
	if (!SaveToStream(first, "roundtrip"))
	{
		outSummary = "Round-trip check: save failed - " + GetLastError();
		return -1;
	}
	const std::string firstText = first.str();

	{
		SpellClockHold holdTimers;
		std::istringstream reload(firstText);
		if (!LoadFromStream(reload))
		{
			outSummary = "Round-trip check: load failed - " + GetLastError() + " (world unchanged)";
			return -1;
		}
		g_mainState->RebuildWorldFromLoadedData();
	}

	const Snapshot after = TakeWorldSnapshot();

	std::stringstream second;
	if (!SaveToStream(second, "roundtrip"))
	{
		outSummary = "Round-trip check: second save failed - " + GetLastError();
		return -1;
	}

	// World differences, key by key.
	std::vector<std::string> worldDiffs;
	for (const auto& [key, value] : before)
	{
		auto it = after.find(key);
		if (it == after.end())
			worldDiffs.push_back(key + ": " + value + " -> (missing)");
		else if (it->second != value)
			worldDiffs.push_back(key + ": " + value + " -> " + it->second);
	}
	for (const auto& [key, value] : after)
	{
		if (!before.count(key))
			worldDiffs.push_back(key + ": (missing) -> " + value);
	}

	// Save differences: anything the loader dropped shows up in the second save.
	std::vector<std::string> saveDiffs;
	json a = json::parse(firstText, nullptr, false);
	json b = json::parse(second.str(), nullptr, false);
	if (a.is_discarded() || b.is_discarded())
	{
		saveDiffs.push_back("(a save could not be parsed back)");
	}
	else
	{
		NormalizeSave(a);
		NormalizeSave(b);
		const json patch = json::diff(a, b);
		for (const auto& op : patch)
		{
			std::string line = op.value("op", std::string("?")) + " " + op.value("path", std::string("?"));
			if (op.contains("value"))
			{
				std::string v = op["value"].dump();
				if (v.size() > 160)
					v = v.substr(0, 160) + "...";
				line += " = " + v;
			}
			saveDiffs.push_back(line);
		}
	}

	const int total = (int)(worldDiffs.size() + saveDiffs.size());
	const std::string reportPath = "Saves/roundtrip_report.txt";
	try
	{
		fs::create_directories("Saves");
		std::ofstream report(reportPath, std::ios::trunc);
		report << "Save/load round-trip check\n";
		report << "Values compared: " << before.size() << " (" << before.at("world.objectCount") << " objects)\n";
		report << "World differences (live state before vs after the load): " << worldDiffs.size() << "\n";
		for (const auto& line : worldDiffs)
			report << "  " << line << "\n";
		report << "Save differences (first save vs a save made after loading it): " << saveDiffs.size() << "\n";
		for (const auto& line : saveDiffs)
			report << "  " << line << "\n";
	}
	catch (const std::exception& e)
	{
		Log("RunRoundTripCheck - could not write report: " + std::string(e.what()));
	}

	for (size_t i = 0; i < worldDiffs.size() && i < 50; ++i)
		Log("RoundTrip world: " + worldDiffs[i]);
	for (size_t i = 0; i < saveDiffs.size() && i < 50; ++i)
		Log("RoundTrip save: " + saveDiffs[i]);

	if (total == 0)
	{
		outSummary = "Round-trip check passed: " + std::to_string(before.size()) +
			" values identical after save and load";
	}
	else
	{
		outSummary = "Round-trip check: " + std::to_string(worldDiffs.size()) + " world and " +
			std::to_string(saveDiffs.size()) + " save differences - see " + reportPath;
	}
	Log(outSummary);
	return total;
}
