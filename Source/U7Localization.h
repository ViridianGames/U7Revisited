#ifndef _U7LOCALIZATION_H_
#define _U7LOCALIZATION_H_

#include <string>
#include <vector>

// Optional language support.
//
// Set "language = de" (or any other code) in engine.cfg. When a language other
// than "en" is active, files under Data/Lang/<language>/ override the files at the
// same relative path under Data/, e.g.
//   Data/Lang/de/Scripts/npc_addom_0164.lua  overrides  Data/Scripts/npc_addom_0164.lua
//   Data/Lang/de/Fonts/lantern.ttf           overrides  Data/Fonts/lantern.ttf
//   Data/Lang/de/Images/GUI/gumps.png        overrides  Images/GUI/gumps.png
// Engine UI words come from Data/Lang/<language>/strings.txt ("Yes=Ja" per line).
// Without a language setting (or with "en") nothing changes.
namespace U7Localization
{
	// Reads the language from engine.cfg and loads strings.txt. Call once after the config is loaded.
	void Init();

	// Active language code, "en" by default.
	const std::string& GetLanguage();

	// Returns the language-specific override of a relative path if one exists, else the path itself.
	// "Data/X" maps to "Data/Lang/<lang>/X", any other relative path P (e.g. Images/GUI/gumps.png)
	// to "Data/Lang/<lang>/P".
	std::string LocalizedPath(const std::string& path);

	// Translates an engine UI string; returns the key itself when there is no translation.
	std::string Tr(const std::string& key);

	// Display name for a raw TEXT.FLX entry (shape or misc name), from Data/Lang/<lang>/names.txt.
	// Only for showing names: engine logic keeps comparing the original entries.
	std::string ItemName(const std::string& raw);

	// Code points to load for TTF fonts: printable ASCII plus Latin-1 (umlauts, accents).
	const std::vector<int>& FontCodepoints();
}

#endif
