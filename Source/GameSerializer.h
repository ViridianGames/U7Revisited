#ifndef _GAMESERIALIZER_H_
#define _GAMESERIALIZER_H_

#include <string>
#include <fstream>
#include <iosfwd>
#include <ctime>
#include <optional>

class GameSerializer
{
public:
	// Query save slot status
	static bool DoesSaveExist(int slotNumber);
	static std::string GetSaveName(int slotNumber);  // Parse save name from filename
	static time_t GetSaveTimestamp(int slotNumber);   // Read last modified time

	// Save/Load operations
	static bool SaveGame(int slotNumber, const std::string& saveName);
	static bool LoadGame(int slotNumber);

	// Session JSON from the load that just succeeded. Empty until the next successful load.
	// RebuildWorldFromLoadedData takes it once and restores combat.
	static std::optional<std::string> TakePendingSessionJson();

	// Error handling
	static std::string GetLastError();  // Returns user-friendly error message from last failed operation

	// Low-level serialization (called by Save/LoadGame)
	static bool SaveToStream(std::ostream& stream, const std::string& saveName);
	static bool LoadFromStream(std::istream& stream);

	// Record the world as it stands right after the map loads (NPC records and
	// fixed scenery). A load resets to this before applying the save, so loading
	// in the same session gives the same world as loading after a restart.
	static void CapturePristineWorld();
	static bool HasPristineWorld();
	// The whole world as a new game starts it, kept in memory (taken once the
	// map is loaded). Restoring it puts everything back as before any play, for
	// "Back to Main Menu". Call RebuildWorldFromLoadedData after restoring.
	static void CaptureNewGameSnapshot();
	static bool RestoreNewGameSnapshot();

	// Save to memory, load it back, and compare the world before and after,
	// field by field (independently of the save code), plus a second save
	// against the first. Writes Saves/roundtrip_report.txt. Returns the number
	// of differences, or -1 if the check could not run.
	static int RunRoundTripCheck(std::string& outSummary);

	// Filename sanitization (replaces Windows reserved characters with underscores)
	static std::string SanitizeSaveName(const std::string& name);

private:
	static std::string s_lastError;  // Stores last error message

	static void SetError(const std::string& error);  // Internal helper to set error message
	static std::string GetSaveFilePath(int slotNumber);  // Scans directory for "{slot}_*.json"
	static std::string BuildSaveFilePath(int slotNumber, const std::string& saveName);  // Returns "Saves/3_My_Save.json"
};

#endif // _GAMESERIALIZER_H_
