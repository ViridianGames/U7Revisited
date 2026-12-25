#ifndef _INITIALSETUPSTATE_H_
#define _INITIALSETUPSTATE_H_

#include "Geist/State.h"
#include "raylib.h"

#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// True when <dataPath>/STATIC holds the original files the loader needs.
bool U7DataPresent(const std::string& dataPath);

// First-run setup, shown instead of the loading screen when the original
// Ultima VII files are missing. Finds them (common GOG and Steam places, or a
// folder browser), copies STATIC into data_path, then hands over to loading.
// It can't be opened again once the files are in place.
class InitialSetupState : public State
{
public:
	InitialSetupState();
	~InitialSetupState() override;

	void Init(const std::string& configfile) override;
	void Shutdown() override;
	void OnEnter() override;
	void OnExit() override;
	void Update() override;
	void Draw() override;

	struct Candidate
	{
		std::string m_staticPath;   // the STATIC folder itself
		std::string m_label;        // the game folder above it, for the list
	};

private:
	enum class Page
	{
		WELCOME,
		SEARCHING,
		RESULTS,
		BROWSE,
		CONFIRM,
		COPYING,
		DONE,
		FAILED
	};

	struct FolderRow
	{
		std::string m_name;
		std::string m_path;
		bool m_hasGame = false;
	};

	void StartSearch();
	void JoinSearch();
	void OpenBrowser(const std::string& path);
	void ListFolder(std::string path);
	void ShowDrives();
	void ChooseSource(const std::string& staticPath);
	void StartCopy();
	void CopyNextFile();

	// Immediate-mode pieces, all in render (GUI) space.
	Vector2 MouseInRenderSpace() const;
	bool Button(float x, float y, float w, float h, const std::string& label, bool enabled = true);
	void DrawPanel(float x, float y, float w, float h);
	void DrawTextLine(const std::string& text, float x, float y, Color color, float maxWidth = 0.0f);
	void DrawWrapped(const std::string& text, float x, float y, float width, Color color);
	int ListRows(float x, float y, float w, float h, int count, int& scroll, int hovered = -1);

	Page m_page = Page::WELCOME;
	std::string m_dataPath;
	std::string m_message;

	// Search runs on its own thread so the window keeps drawing.
	std::thread m_searchThread;
	std::atomic<bool> m_searchDone{ false };
	std::atomic<bool> m_searchCancel{ false };
	std::mutex m_searchMutex;
	std::string m_searchStatus;
	std::vector<Candidate> m_candidates;
	int m_resultsScroll = 0;

	std::string m_browsePath;
	std::vector<FolderRow> m_rows;
	int m_browseScroll = 0;
	bool m_showingDrives = false;

	std::string m_sourceStatic;
	std::vector<std::string> m_copyFiles;
	size_t m_copyIndex = 0;
	unsigned long long m_copyBytesDone = 0;
	unsigned long long m_copyBytesTotal = 0;

	bool m_goLoading = false;
	bool m_clicked = false;
	float m_wheel = 0.0f;
};

#endif
