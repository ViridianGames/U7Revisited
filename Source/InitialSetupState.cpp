#include "InitialSetupState.h"

#include "Geist/Engine.h"
#include "Geist/Logging.h"
#include "Geist/StateMachine.h"
#include "U7Globals.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include <unordered_map>

#ifdef _WIN32
// Declared here rather than including windows.h, whose names clash with raylib's.
extern "C" __declspec(dllimport) unsigned long __stdcall GetLogicalDrives(void);
#endif

namespace fs = std::filesystem;

extern std::unique_ptr<Engine> g_Engine;
extern std::unique_ptr<StateMachine> g_StateMachine;

namespace
{
	// What the loader can't run without. The rest of STATIC is copied too.
	const char* const kRequiredFiles[] = {
		"U7CHUNKS", "U7MAP", "SHAPES.VGA", "FACES.VGA", "GUMPS.VGA", "SPRITES.VGA",
		"FONTS.VGA", "PALETTES.FLX", "TEXT.FLX", "TFA.DAT", "INITGAME.DAT", "SCHEDULE.DAT"
	};

	constexpr int kSearchDepth = 8;          // below each "ultima" folder; GOG's Mac .app nests deep
	constexpr int kSearchDirBudget = 40000;  // folders looked at per top-level match

	const Color kGold = { 242, 204, 110, 255 };
	const Color kCream = { 232, 222, 196, 255 };
	const Color kDim = { 150, 140, 120, 255 };
	const Color kWarn = { 235, 110, 90, 255 };

	std::string Upper(std::string s)
	{
		for (char& c : s)
			c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
		return s;
	}

	std::string Lower(std::string s)
	{
		for (char& c : s)
			c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		return s;
	}

	std::string PathString(const fs::path& p)
	{
		return p.u8string();
	}

	fs::path PathFrom(const std::string& s)
	{
		return fs::u8path(s);
	}

	std::string HomeFolder()
	{
#ifdef _WIN32
		const char* home = std::getenv("USERPROFILE");
#else
		const char* home = std::getenv("HOME");
#endif
		return home ? std::string(home) : std::string();
	}

	bool IsDir(const fs::path& p)
	{
		std::error_code ec;
		return fs::is_directory(p, ec);
	}

	// Upper-cased name -> real name, for the files directly in a folder.
	std::unordered_map<std::string, std::string> FilesIn(const fs::path& dir)
	{
		std::unordered_map<std::string, std::string> out;
		std::error_code ec;
		for (fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec))
		{
			std::error_code fec;
			if (it->is_regular_file(fec))
				out[Upper(PathString(it->path().filename()))] = PathString(it->path().filename());
		}
		return out;
	}

	// A Black Gate STATIC folder, any letter case. Serpent Isle's is turned away.
	bool IsBlackGateStatic(const fs::path& dir)
	{
		if (Upper(PathString(dir.filename())) != "STATIC")
			return false;

		const auto files = FilesIn(dir);
		for (const char* name : kRequiredFiles)
		{
			if (files.find(name) == files.end())
				return false;
		}

		if (files.find("SISPEECH.SPC") != files.end())
			return false;
		if (Lower(PathString(dir.parent_path().filename())).find("serpent") != std::string::npos)
			return false;
		return true;
	}

	// Looks for STATIC at, inside or up to `depth` levels below `root`.
	void FindStaticBelow(const fs::path& root, int depth, std::vector<fs::path>& out,
		const std::atomic<bool>* cancel, int& budget)
	{
		if (budget-- <= 0 || (cancel && *cancel))
			return;

		if (IsBlackGateStatic(root))
		{
			out.push_back(root);
			return;
		}
		if (depth <= 0)
			return;

		std::error_code ec;
		for (fs::directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec))
		{
			std::error_code fec;
			if (it->is_symlink(fec) || !it->is_directory(fec))
				continue;
			const std::string name = PathString(it->path().filename());
			if (name.empty() || name[0] == '.')
				continue;
			FindStaticBelow(it->path(), depth - 1, out, cancel, budget);
			if (budget <= 0 || (cancel && *cancel))
				return;
		}
	}

	bool LooksLikeUltima(const std::string& folderName)
	{
		const std::string n = Lower(folderName);
		return n.find("ultima") != std::string::npos || n == "u7" || n.rfind("u7 ", 0) == 0
			|| n.rfind("u7_", 0) == 0 || n.rfind("u7-", 0) == 0;
	}

	// Steam's own list of its library folders (one per drive the player set up).
	std::vector<std::string> SteamLibraries(const std::string& steamRoot)
	{
		std::vector<std::string> libs{ steamRoot };
		for (const char* rel : { "/steamapps/libraryfolders.vdf", "/config/libraryfolders.vdf" })
		{
			std::ifstream file(PathFrom(steamRoot + rel));
			std::string line;
			while (std::getline(file, line))
			{
				const size_t key = line.find("\"path\"");
				if (key == std::string::npos)
					continue;
				const size_t a = line.find('"', key + 6);
				const size_t b = (a == std::string::npos) ? a : line.find('"', a + 1);
				if (a == std::string::npos || b == std::string::npos)
					continue;
				std::string path;
				const std::string raw = line.substr(a + 1, b - a - 1);
				for (size_t i = 0; i < raw.size(); ++i)
				{
					if (raw[i] == '\\' && i + 1 < raw.size() && raw[i + 1] == '\\')
						++i;
					path += raw[i];
				}
				libs.push_back(path);
			}
		}
		return libs;
	}

	// Folders whose "ultima"-named children are searched.
	std::vector<std::string> SearchFolders()
	{
		std::vector<std::string> steamRoots;
		std::vector<std::string> folders;
		const std::string home = HomeFolder();

#ifdef _WIN32
		const unsigned long drives = GetLogicalDrives();
		for (int d = 0; d < 26; ++d)
		{
			if ((drives & (1ul << d)) == 0 || d < 2)
				continue;
			const std::string root = std::string(1, static_cast<char>('A' + d)) + ":";
			if (!IsDir(PathFrom(root + "/")))
				continue;
			folders.push_back(root + "/");
			folders.push_back(root + "/GOG Games");
			folders.push_back(root + "/Games");
			folders.push_back(root + "/GOG Galaxy/Games");
			folders.push_back(root + "/Program Files (x86)/GOG Galaxy/Games");
			folders.push_back(root + "/Program Files/GOG Galaxy/Games");
			folders.push_back(root + "/Program Files/EA Games");
			folders.push_back(root + "/Program Files (x86)/Origin Games");
			folders.push_back(root + "/SteamLibrary/steamapps/common");
			steamRoots.push_back(root + "/Program Files (x86)/Steam");
			steamRoots.push_back(root + "/Program Files/Steam");
			steamRoots.push_back(root + "/Steam");
		}
#elif defined(__APPLE__)
		folders.push_back("/Applications");
		if (!home.empty())
		{
			folders.push_back(home + "/Applications");
			folders.push_back(home + "/Games");
			folders.push_back(home);
			steamRoots.push_back(home + "/Library/Application Support/Steam");
		}
#else
		if (!home.empty())
		{
			folders.push_back(home);
			folders.push_back(home + "/Games");
			folders.push_back(home + "/Games/Heroic");
			folders.push_back(home + "/GOG Games");
			folders.push_back(home + "/.wine/drive_c/GOG Games");
			folders.push_back(home + "/.wine/drive_c/Program Files (x86)/GOG Galaxy/Games");
			steamRoots.push_back(home + "/.steam/steam");
			steamRoots.push_back(home + "/.local/share/Steam");
			steamRoots.push_back(home + "/.var/app/com.valvesoftware.Steam/.local/share/Steam");
		}
#endif

		for (const std::string& root : steamRoots)
		{
			if (!IsDir(PathFrom(root)))
				continue;
			for (const std::string& lib : SteamLibraries(root))
				folders.push_back(lib + "/steamapps/common");
		}

		// The same folder can turn up more than once (a Steam library and a drive root).
		std::vector<std::string> unique;
		std::set<std::string> seen;
		for (const std::string& f : folders)
		{
			std::error_code ec;
			const fs::path p = PathFrom(f);
			if (!IsDir(p))
				continue;
			const fs::path canon = fs::weakly_canonical(p, ec);
			const std::string key = ec ? f : PathString(canon);
			if (seen.insert(key).second)
				unique.push_back(f);
		}
		return unique;
	}

	bool SamePath(const fs::path& a, const fs::path& b)
	{
		std::error_code ec;
		return fs::equivalent(a, b, ec) && !ec;
	}
}

bool U7DataPresent(const std::string& dataPath)
{
	const fs::path dir = PathFrom(dataPath) / "STATIC";
	for (const char* name : kRequiredFiles)
	{
		std::error_code ec;
		if (!fs::is_regular_file(dir / name, ec))
			return false;
	}
	return true;
}

InitialSetupState::InitialSetupState()
{
	m_RenderStack = false;
}

InitialSetupState::~InitialSetupState()
{
	m_searchCancel = true;
	JoinSearch();
}

void InitialSetupState::Init(const std::string& configfile)
{
}

void InitialSetupState::Shutdown()
{
	m_searchCancel = true;
	JoinSearch();
}

void InitialSetupState::OnEnter()
{
	m_dataPath = g_Engine->m_EngineConfig.GetString("data_path");
	if (m_dataPath.empty())
		m_dataPath = "Data/U7";
	m_page = Page::WELCOME;
	m_message.clear();
	Log("InitialSetupState: Ultima VII files missing from " + m_dataPath + "; showing setup.");
}

void InitialSetupState::OnExit()
{
	m_searchCancel = true;
	JoinSearch();
}

void InitialSetupState::JoinSearch()
{
	if (m_searchThread.joinable())
		m_searchThread.join();
}

void InitialSetupState::StartSearch()
{
	m_searchCancel = true;
	JoinSearch();

	m_searchCancel = false;
	m_searchDone = false;
	{
		std::lock_guard<std::mutex> lock(m_searchMutex);
		m_candidates.clear();
		m_searchStatus = "Looking for Steam and GOG folders...";
	}
	m_resultsScroll = 0;
	m_page = Page::SEARCHING;

	const std::string dest = m_dataPath;
	m_searchThread = std::thread([this, dest]()
	{
		std::vector<fs::path> found;
		for (const std::string& folder : SearchFolders())
		{
			std::error_code ec;
			for (fs::directory_iterator it(PathFrom(folder), fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec))
			{
				if (m_searchCancel)
					break;
				std::error_code fec;
				if (!it->is_directory(fec) || !LooksLikeUltima(PathString(it->path().filename())))
					continue;
				{
					std::lock_guard<std::mutex> lock(m_searchMutex);
					m_searchStatus = PathString(it->path());
				}
				int budget = kSearchDirBudget;
				FindStaticBelow(it->path(), kSearchDepth, found, &m_searchCancel, budget);
			}
			if (m_searchCancel)
				break;
		}

		std::vector<Candidate> results;
		for (const fs::path& staticDir : found)
		{
			// Our own data folder isn't somewhere to copy from.
			if (SamePath(staticDir, PathFrom(dest) / "STATIC"))
				continue;
			bool dup = false;
			for (const Candidate& c : results)
				dup = dup || SamePath(PathFrom(c.m_staticPath), staticDir);
			if (dup)
				continue;
			results.push_back({ PathString(staticDir), PathString(staticDir.parent_path()) });
		}

		std::lock_guard<std::mutex> lock(m_searchMutex);
		m_candidates = std::move(results);
		m_searchDone = true;
	});
}

void InitialSetupState::OpenBrowser(const std::string& path)
{
	m_message.clear();
	m_page = Page::BROWSE;
	std::string start = path;
	if (start.empty() || !IsDir(PathFrom(start)))
		start = HomeFolder();
	if (start.empty())
		start = PathString(fs::current_path());
	ListFolder(start);
}

void InitialSetupState::ListFolder(std::string path)
{
	// By value: callers pass a row's path, and the rows are cleared below.
	m_rows.clear();
	m_browseScroll = 0;
	m_showingDrives = false;

	std::error_code ec;
	fs::path dir = fs::absolute(PathFrom(path), ec);
	if (ec)
		dir = PathFrom(path);
	m_browsePath = PathString(dir.lexically_normal());

	for (fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec))
	{
		std::error_code fec;
		if (!it->is_directory(fec))
			continue;
		const std::string name = PathString(it->path().filename());
		if (name.empty() || name[0] == '.' || name[0] == '$')
			continue;

		FolderRow row;
		row.m_name = name;
		row.m_path = PathString(it->path());
		// A cheap look: the folder itself, or a STATIC one level in. Deeper is
		// found when the player picks "Use This Folder".
		int budget = 64;
		std::vector<fs::path> hits;
		FindStaticBelow(it->path(), 1, hits, nullptr, budget);
		row.m_hasGame = !hits.empty();
		m_rows.push_back(row);
	}

	std::sort(m_rows.begin(), m_rows.end(), [](const FolderRow& a, const FolderRow& b)
	{
		return Lower(a.m_name) < Lower(b.m_name);
	});
}

void InitialSetupState::ShowDrives()
{
	m_message.clear();
	m_rows.clear();
	m_browseScroll = 0;
	m_showingDrives = true;
#ifdef _WIN32
	const unsigned long drives = GetLogicalDrives();
	for (int d = 0; d < 26; ++d)
	{
		if ((drives & (1ul << d)) == 0)
			continue;
		const std::string root = std::string(1, static_cast<char>('A' + d)) + ":/";
		m_rows.push_back({ root, root, false });
	}
#endif
}

void InitialSetupState::ChooseSource(const std::string& staticPath)
{
	m_sourceStatic = staticPath;
	m_message.clear();
	m_page = Page::CONFIRM;
}

void InitialSetupState::StartCopy()
{
	m_copyFiles.clear();
	m_copyIndex = 0;
	m_copyBytesDone = 0;
	m_copyBytesTotal = 0;

	std::error_code ec;
	for (fs::directory_iterator it(PathFrom(m_sourceStatic), ec), end; !ec && it != end; it.increment(ec))
	{
		std::error_code fec;
		if (!it->is_regular_file(fec))
			continue;
		m_copyFiles.push_back(PathString(it->path()));
		m_copyBytesTotal += it->file_size(fec);
	}

	const fs::path dest = PathFrom(m_dataPath) / "STATIC";
	fs::create_directories(dest, ec);
	if (ec || !IsDir(dest))
	{
		m_message = "Couldn't create " + PathString(dest) + " (" + ec.message()
			+ "). The game folder may be read-only; try running the game from a folder you can write to.";
		m_page = Page::FAILED;
		return;
	}

	Log("InitialSetupState: copying " + std::to_string(m_copyFiles.size()) + " files from " + m_sourceStatic + " to " + PathString(dest));
	m_page = Page::COPYING;
}

void InitialSetupState::CopyNextFile()
{
	if (m_copyIndex >= m_copyFiles.size())
	{
		if (U7DataPresent(m_dataPath))
		{
			Log("InitialSetupState: copy finished.");
			m_page = Page::DONE;
		}
		else
		{
			m_message = "The files were copied but some are still missing. Is this the Black Gate's STATIC folder?";
			m_page = Page::FAILED;
		}
		return;
	}

	// The engine opens these by upper-case name, so they're stored that way.
	const fs::path src = PathFrom(m_copyFiles[m_copyIndex]);
	const fs::path dst = PathFrom(m_dataPath) / "STATIC" / Upper(PathString(src.filename()));
	std::error_code ec;
	fs::copy_file(src, dst, fs::copy_options::overwrite_existing, ec);
	if (ec)
	{
		m_message = "Couldn't copy " + PathString(src.filename()) + ": " + ec.message();
		m_page = Page::FAILED;
		return;
	}
	std::error_code sec;
	m_copyBytesDone += fs::file_size(src, sec);
	++m_copyIndex;
}

void InitialSetupState::Update()
{
	if (m_goLoading)
	{
		m_goLoading = false;
		g_StateMachine->MakeStateTransition(STATE_LOADINGSTATE);
		return;
	}

	m_clicked = IsMouseButtonPressed(MOUSE_LEFT_BUTTON);
	m_wheel = GetMouseWheelMove();

	if (m_page == Page::SEARCHING && m_searchDone)
	{
		JoinSearch();
		std::lock_guard<std::mutex> lock(m_searchMutex);
		if (m_candidates.empty())
		{
			m_message = "Couldn't find Ultima VII in the usual GOG and Steam folders. Use Browse to point at it.";
			m_page = Page::WELCOME;
		}
		else
			m_page = Page::RESULTS;
	}

	if (m_page == Page::COPYING)
	{
		// A few files a frame keeps the bar moving without a long stall.
		const double until = GetTime() + 0.03;
		while (m_page == Page::COPYING && GetTime() < until)
			CopyNextFile();
	}

	if (IsKeyPressed(KEY_ESCAPE))
	{
		if (m_page == Page::WELCOME)
			g_Engine->m_Done = true;
		else if (m_page != Page::COPYING)
		{
			m_searchCancel = true;
			m_message.clear();
			m_page = Page::WELCOME;
		}
	}
}

Vector2 InitialSetupState::MouseInRenderSpace() const
{
	const Vector2 m = GetMousePosition();
	return { m.x * g_Engine->m_RenderWidth / g_Engine->m_ScreenWidth,
		m.y * g_Engine->m_RenderHeight / g_Engine->m_ScreenHeight };
}

bool InitialSetupState::Button(float x, float y, float w, float h, const std::string& label, bool enabled)
{
	const Rectangle r = { x, y, w, h };
	const bool hover = enabled && CheckCollisionPointRec(MouseInRenderSpace(), r);
	DrawRectangleRec(r, hover ? Color{ 92, 64, 32, 255 } : Color{ 58, 40, 22, 255 });
	DrawRectangleLinesEx(r, 1.0f, enabled ? kGold : kDim);

	const Font& font = *g_SmallFont;
	const Vector2 size = MeasureTextEx(font, label.c_str(), font.baseSize, 1);
	DrawTextEx(font, label.c_str(), { x + (w - size.x) / 2.0f, y + (h - size.y) / 2.0f }, font.baseSize, 1,
		enabled ? (hover ? WHITE : kCream) : kDim);

	if (hover && m_clicked)
	{
		m_clicked = false;   // one action per click, even if the page changes under it
		return true;
	}
	return false;
}

void InitialSetupState::DrawPanel(float x, float y, float w, float h)
{
	DrawRectangle(int(x), int(y), int(w), int(h), Color{ 24, 18, 12, 235 });
	DrawRectangleLinesEx({ x, y, w, h }, 1.0f, kGold);
}

void InitialSetupState::DrawTextLine(const std::string& text, float x, float y, Color color, float maxWidth)
{
	const Font& font = *g_SmallFont;
	std::string shown = text;
	// Long paths lose their start, where the least useful part is.
	if (maxWidth > 0.0f)
	{
		while (shown.size() > 4 && MeasureTextEx(font, shown.c_str(), font.baseSize, 1).x > maxWidth)
			shown = "..." + shown.substr(4);
	}
	DrawTextEx(font, shown.c_str(), { x, y }, font.baseSize, 1, color);
}

void InitialSetupState::DrawWrapped(const std::string& text, float x, float y, float width, Color color)
{
	const Font& font = *g_SmallFont;
	const float lineH = font.baseSize + 3.0f;
	std::string line;
	std::string word;
	auto flush = [&]()
	{
		DrawTextEx(font, line.c_str(), { x, y }, font.baseSize, 1, color);
		y += lineH;
		line.clear();
	};
	for (size_t i = 0; i <= text.size(); ++i)
	{
		const char c = (i < text.size()) ? text[i] : ' ';
		if (c == '\n' || c == ' ')
		{
			const std::string trial = line.empty() ? word : line + " " + word;
			if (!line.empty() && MeasureTextEx(font, trial.c_str(), font.baseSize, 1).x > width)
			{
				flush();
				line = word;
			}
			else
				line = trial;
			word.clear();
			if (c == '\n')
				flush();
		}
		else
			word += c;
	}
	if (!line.empty())
		flush();
}

// Draws the frame of a scrolling list and handles the wheel. Returns the row
// under the mouse (or -1); the caller draws the row text.
int InitialSetupState::ListRows(float x, float y, float w, float h, int count, int& scroll, int hovered)
{
	const float rowH = 14.0f;
	const int visible = std::max(1, int(h / rowH));
	DrawRectangle(int(x), int(y), int(w), int(h), Color{ 12, 9, 6, 255 });
	DrawRectangleLinesEx({ x, y, w, h }, 1.0f, kDim);

	const Vector2 m = MouseInRenderSpace();
	const bool inside = CheckCollisionPointRec(m, { x, y, w, h });
	if (inside && m_wheel != 0.0f)
		scroll -= int(m_wheel) * 3;
	scroll = std::clamp(scroll, 0, std::max(0, count - visible));

	int under = -1;
	if (inside)
	{
		const int row = scroll + int((m.y - y) / rowH);
		if (row >= 0 && row < count && row < scroll + visible)
			under = row;
	}
	if (under >= 0)
		DrawRectangle(int(x + 1), int(y + (under - scroll) * rowH), int(w - 2), int(rowH), Color{ 70, 50, 26, 255 });
	if (count > visible)
	{
		const float barH = h * visible / float(count);
		const float barY = y + (h - barH) * scroll / float(count - visible);
		DrawRectangle(int(x + w - 4), int(barY), 3, int(barH), kDim);
	}
	return under;
}

void InitialSetupState::Draw()
{
	const float W = g_Engine->m_RenderWidth;
	const float H = g_Engine->m_RenderHeight;
	const float px = 40.0f;
	const float py = 54.0f;
	const float pw = W - 80.0f;
	const float ph = H - 74.0f;
	const float tx = px + 14.0f;
	const float tw = pw - 28.0f;

	BeginTextureMode(g_guiRenderTarget);
	ClearBackground(Color{ 10, 7, 5, 255 });

	{
		const Font& title = *g_ConversationFont;
		const char* heading = "Ultima VII Revisited Setup";
		const Vector2 size = MeasureTextEx(title, heading, title.baseSize, 1);
		DrawTextEx(title, heading, { (W - size.x) / 2.0f, 18.0f }, title.baseSize, 1, kGold);
	}
	DrawPanel(px, py, pw, ph);

	const float bh = 18.0f;
	const float by = py + ph - bh - 12.0f;

	switch (m_page)
	{
	case Page::WELCOME:
	{
		DrawWrapped("Ultima VII Revisited needs the game files from your own copy of Ultima VII: The Black Gate "
			"(from GOG.com, Steam or the original disks).\n\n"
			"Find Existing Game Files looks in the usual GOG and Steam folders. If yours is somewhere else, "
			"use Browse to find the folder it's in.\n\n"
			"The files will be copied into " + m_dataPath + ", so the game keeps working even if the original "
			"is moved or uninstalled.", tx, py + 14.0f, tw, kCream);
		if (!m_message.empty())
			DrawWrapped(m_message, tx, by - 34.0f, tw, kWarn);

		const float bw = 150.0f;
		const float gap = 12.0f;
		const float bx = px + (pw - (bw * 3 + gap * 2)) / 2.0f;
		if (Button(bx, by, bw, bh, "Find Existing Game Files"))
		{
			m_message.clear();
			StartSearch();
		}
		if (Button(bx + bw + gap, by, bw, bh, "Browse..."))
			OpenBrowser(HomeFolder());
		if (Button(bx + (bw + gap) * 2, by, bw, bh, "Quit"))
			g_Engine->m_Done = true;
		break;
	}

	case Page::SEARCHING:
	{
		DrawTextLine("Searching for Ultima VII...", tx, py + 14.0f, kCream);
		std::string status;
		{
			std::lock_guard<std::mutex> lock(m_searchMutex);
			status = m_searchStatus;
		}
		DrawTextLine(status, tx, py + 32.0f, kDim, tw);
		const int dots = int(GetTime() * 3.0) % 4;
		DrawTextLine(std::string(dots, '.'), tx + 140.0f, py + 14.0f, kCream);
		if (Button(px + (pw - 100.0f) / 2.0f, by, 100.0f, bh, "Cancel"))
		{
			m_searchCancel = true;
			m_page = Page::WELCOME;
		}
		break;
	}

	case Page::RESULTS:
	{
		DrawTextLine("Found Ultima VII here. Pick the one to copy from:", tx, py + 12.0f, kCream);
		std::vector<Candidate> list;
		{
			std::lock_guard<std::mutex> lock(m_searchMutex);
			list = m_candidates;
		}
		const float ly = py + 30.0f;
		const float lh = by - ly - 10.0f;
		const int under = ListRows(tx, ly, tw, lh, int(list.size()), m_resultsScroll);
		const int visible = int(lh / 14.0f);
		for (int i = m_resultsScroll; i < int(list.size()) && i < m_resultsScroll + visible; ++i)
			DrawTextLine(list[i].m_label, tx + 6.0f, ly + (i - m_resultsScroll) * 14.0f + 3.0f, i == under ? WHITE : kCream, tw - 14.0f);
		if (under >= 0 && m_clicked)
		{
			m_clicked = false;
			ChooseSource(list[under].m_staticPath);
		}

		if (Button(px + pw / 2.0f - 130.0f, by, 120.0f, bh, "Browse Instead"))
			OpenBrowser(HomeFolder());
		if (Button(px + pw / 2.0f + 10.0f, by, 120.0f, bh, "Back"))
			m_page = Page::WELCOME;
		break;
	}

	case Page::BROWSE:
	{
		DrawTextLine(m_showingDrives ? "Drives" : m_browsePath, tx, py + 10.0f, kGold, tw);
		const float ly = py + 26.0f;
		const float lh = by - ly - (m_message.empty() ? 10.0f : 26.0f);
		const int under = ListRows(tx, ly, tw, lh, int(m_rows.size()), m_browseScroll);
		const int visible = int(lh / 14.0f);
		for (int i = m_browseScroll; i < int(m_rows.size()) && i < m_browseScroll + visible; ++i)
		{
			const float ry = ly + (i - m_browseScroll) * 14.0f + 3.0f;
			DrawTextLine(m_rows[i].m_name, tx + 6.0f, ry, i == under ? WHITE : kCream, tw - 110.0f);
			if (m_rows[i].m_hasGame)
				DrawTextLine("Ultima VII", tx + tw - 70.0f, ry, kGold);
		}
		if (m_rows.empty())
			DrawTextLine("(no folders here)", tx + 6.0f, ly + 3.0f, kDim);
		if (!m_message.empty())
			DrawTextLine(m_message, tx, by - 18.0f, kWarn, tw);

		if (under >= 0 && m_clicked)
		{
			m_clicked = false;
			m_message.clear();
			ListFolder(m_rows[under].m_path);
			break;
		}

		float bx = tx;
		const float gap = 6.0f;
		if (Button(bx, by, 50.0f, bh, "Up", !m_showingDrives))
		{
			m_message.clear();
			const fs::path parent = PathFrom(m_browsePath).parent_path();
			if (!parent.empty() && PathString(parent) != m_browsePath)
				ListFolder(PathString(parent));
#ifdef _WIN32
			else
				ShowDrives();
#endif
		}
		bx += 50.0f + gap;
		if (Button(bx, by, 60.0f, bh, "Home"))
		{
			m_message.clear();
			ListFolder(HomeFolder());
		}
		bx += 60.0f + gap;
#ifdef _WIN32
		if (Button(bx, by, 60.0f, bh, "Drives"))
			ShowDrives();
		bx += 60.0f + gap;
#endif
		if (Button(tx + tw - 230.0f, by, 130.0f, bh, "Use This Folder", !m_showingDrives))
		{
			std::vector<fs::path> hits;
			int budget = 4000;
			FindStaticBelow(PathFrom(m_browsePath), 4, hits, nullptr, budget);
			const fs::path ours = PathFrom(m_dataPath) / "STATIC";
			hits.erase(std::remove_if(hits.begin(), hits.end(), [&](const fs::path& h) { return SamePath(h, ours); }), hits.end());
			if (hits.empty())
				m_message = "No Ultima VII: The Black Gate files in or under this folder.";
			else
				ChooseSource(PathString(hits.front()));
		}
		if (Button(tx + tw - 90.0f, by, 90.0f, bh, "Back"))
		{
			m_message.clear();
			m_page = Page::WELCOME;
		}
		break;
	}

	case Page::CONFIRM:
	{
		DrawTextLine("Copy the Ultima VII files from:", tx, py + 16.0f, kCream);
		DrawTextLine(m_sourceStatic, tx + 10.0f, py + 32.0f, kGold, tw - 10.0f);
		DrawTextLine("into:", tx, py + 54.0f, kCream);
		std::error_code ec;
		const fs::path dest = fs::absolute(PathFrom(m_dataPath) / "STATIC", ec);
		DrawTextLine(PathString(dest), tx + 10.0f, py + 70.0f, kGold, tw - 10.0f);

		if (Button(px + pw / 2.0f - 130.0f, by, 120.0f, bh, "Copy Files"))
			StartCopy();
		if (Button(px + pw / 2.0f + 10.0f, by, 120.0f, bh, "Back"))
			m_page = Page::WELCOME;
		break;
	}

	case Page::COPYING:
	{
		DrawTextLine("Copying game files...", tx, py + 16.0f, kCream);
		if (m_copyIndex < m_copyFiles.size())
			DrawTextLine(PathString(PathFrom(m_copyFiles[m_copyIndex]).filename()), tx, py + 34.0f, kDim);
		const float frac = m_copyBytesTotal ? float(double(m_copyBytesDone) / double(m_copyBytesTotal)) : 0.0f;
		const Rectangle bar = { tx, py + 56.0f, tw, 12.0f };
		DrawRectangleRec(bar, Color{ 12, 9, 6, 255 });
		DrawRectangle(int(bar.x), int(bar.y), int(bar.width * std::clamp(frac, 0.0f, 1.0f)), int(bar.height), kGold);
		DrawRectangleLinesEx(bar, 1.0f, kDim);
		break;
	}

	case Page::DONE:
	{
		DrawWrapped("All set. The Ultima VII files are in place.", tx, py + 16.0f, tw, kCream);
		if (Button(px + (pw - 140.0f) / 2.0f, by, 140.0f, bh, "Start the Game"))
			m_goLoading = true;
		break;
	}

	case Page::FAILED:
	{
		DrawWrapped(m_message, tx, py + 16.0f, tw, kWarn);
		if (Button(px + (pw - 100.0f) / 2.0f, by, 100.0f, bh, "Back"))
		{
			m_message.clear();
			m_page = Page::WELCOME;
		}
		break;
	}
	}

	EndTextureMode();

	DrawTexturePro(g_guiRenderTarget.texture,
		{ 0, 0, float(g_guiRenderTarget.texture.width), float(g_guiRenderTarget.texture.height) },
		{ 0, float(g_Engine->m_ScreenHeight), float(g_Engine->m_ScreenWidth), -float(g_Engine->m_ScreenHeight) },
		{ 0, 0 }, 0, WHITE);

}
