#include "U7Localization.h"

#include "Geist/Globals.h"
#include "Geist/Engine.h"
#include "Geist/Logging.h"

#include <filesystem>
#include <fstream>
#include <unordered_map>

namespace
{
	std::string g_language = "en";
	std::unordered_map<std::string, std::string> g_strings;
	std::unordered_map<std::string, std::string> g_itemNames;

	std::string Trim(const std::string& s)
	{
		const size_t first = s.find_first_not_of(" \t\r\n");
		if (first == std::string::npos)
		{
			return "";
		}
		const size_t last = s.find_last_not_of(" \t\r\n");
		return s.substr(first, last - first + 1);
	}

	void LoadStrings(const std::string& path, std::unordered_map<std::string, std::string>& table, char separator)
	{
		std::ifstream in(path);
		if (!in.is_open())
		{
			return;
		}
		std::string line;
		while (std::getline(in, line))
		{
			// Strip a UTF-8 byte order mark on the first line.
			if (line.size() >= 3 && (unsigned char)line[0] == 0xEF && (unsigned char)line[1] == 0xBB && (unsigned char)line[2] == 0xBF)
			{
				line = line.substr(3);
			}
			line = Trim(line);
			if (line.empty() || line[0] == '#')
			{
				continue;
			}
			const size_t eq = line.find(separator);
			if (eq == std::string::npos)
			{
				continue;
			}
			table[Trim(line.substr(0, eq))] = Trim(line.substr(eq + 1));
		}
		Log("Localization: loaded " + std::to_string(table.size()) + " entries from " + path);
	}
}

namespace U7Localization
{
	void Init()
	{
		g_strings.clear();
		g_itemNames.clear();
		std::string language = Trim(g_Engine->m_EngineConfig.GetString("language"));
		g_language = language.empty() ? "en" : language;
		Log("Localization: language is '" + g_language + "'");
		if (g_language != "en")
		{
			LoadStrings("Data/Lang/" + g_language + "/strings.txt", g_strings, '=');
			// Item names: one "english raw TEXT.FLX entry<TAB>translated entry" per line.
			LoadStrings("Data/Lang/" + g_language + "/names.txt", g_itemNames, '\t');
		}
	}

	const std::string& GetLanguage()
	{
		return g_language;
	}

	std::string LocalizedPath(const std::string& path)
	{
		if (g_language == "en")
		{
			return path;
		}
		std::string normalized = path;
		for (char& c : normalized)
		{
			if (c == '\\')
			{
				c = '/';
			}
		}
		while (normalized.compare(0, 2, "./") == 0)
		{
			normalized = normalized.substr(2);
		}
		if (normalized.empty() || normalized[0] == '/' || normalized.find(':') != std::string::npos)
		{
			return path;
		}
		// Data/X -> Data/Lang/<lang>/X; any other relative path P -> Data/Lang/<lang>/P
		const std::string prefix = "Data/";
		const std::string relative = normalized.compare(0, prefix.size(), prefix) == 0 ? normalized.substr(prefix.size()) : normalized;
		std::string candidate = "Data/Lang/" + g_language + "/" + relative;
		std::error_code ec;
		if (!std::filesystem::is_regular_file(candidate, ec))
		{
			return path;
		}
		// Keep the caller's separator style (ScriptingSystem derives names from the last separator).
		if (path.find('\\') != std::string::npos)
		{
			for (char& c : candidate)
			{
				if (c == '/')
				{
					c = '\\';
				}
			}
		}
		return candidate;
	}

	std::string Tr(const std::string& key)
	{
		const auto it = g_strings.find(key);
		return it != g_strings.end() ? it->second : key;
	}

	std::string ItemName(const std::string& raw)
	{
		const auto it = g_itemNames.find(raw);
		return it != g_itemNames.end() ? it->second : raw;
	}

	const std::vector<int>& FontCodepoints()
	{
		static const std::vector<int> codepoints = []()
		{
			std::vector<int> cps;
			for (int c = 32; c <= 126; ++c)
			{
				cps.push_back(c);
			}
			for (int c = 160; c <= 255; ++c)
			{
				cps.push_back(c);
			}
			return cps;
		}();
		return codepoints;
	}
}
