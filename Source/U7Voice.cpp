#include "U7Voice.h"
#include "U7Localization.h"
#include "U7Globals.h"
#include "U7Player.h"
#include "Geist/Engine.h"
#include "Geist/Logging.h"
#include "raylib.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <set>
#include <thread>
#include <algorithm>
#include <cctype>

extern std::unique_ptr<Engine> g_Engine;

namespace
{
	struct Request
	{
		std::string key;
		std::string speaker;
		std::string text;
	};

	// Shared with the worker thread; it outlives Shutdown so a detached worker never
	// touches freed memory.
	struct Worker
	{
		std::mutex mutex;
		std::condition_variable wake;
		std::deque<Request> queue;
		std::set<std::string> queued;   // keys waiting or being made
		bool quit = false;
	};

	bool g_enabled = false;
	float g_volume = 1.0f;
	std::string g_voiceDir;
	std::string g_command;
	std::shared_ptr<Worker> g_worker;

	Sound g_sound = {};
	bool g_soundLoaded = false;
	std::string g_pendingKey;   // asked to play, not made yet

#ifdef _WIN32
	std::string Quote(const std::string& s)
	{
		return "\"" + s + "\"";
	}
	const char* kQuiet = " >NUL 2>&1";
#else
	const char* kQuiet = " >/dev/null 2>&1";
	std::string Quote(const std::string& s)
	{
		std::string out = "'";
		for (char c : s)
		{
			if (c == '\'')
				out += "'\\''";
			else
				out += c;
		}
		return out + "'";
	}
#endif

	// The clips are made with "Avatar" in place of whatever name the player chose.
	std::string Normalize(const std::string& text)
	{
		std::string out = text;
		const std::string name = g_Player ? g_Player->GetPlayerName() : std::string();
		if (!name.empty() && name != "Avatar")
		{
			size_t pos = 0;
			while ((pos = out.find(name, pos)) != std::string::npos)
			{
				out.replace(pos, name.size(), "Avatar");
				pos += 6;
			}
		}
		return out;
	}

	std::string MakeKey(const std::string& speaker, const std::string& text)
	{
		uint64_t hash = 1469598103934665603ULL;   // FNV-1a
		const std::string data = speaker + "\n" + text;
		for (unsigned char c : data)
		{
			hash ^= c;
			hash *= 1099511628211ULL;
		}
		char buffer[17];
		snprintf(buffer, sizeof(buffer), "%016llx", static_cast<unsigned long long>(hash));
		return buffer;
	}

	std::string ClipPath(const std::string& key)
	{
		for (const char* ext : { ".ogg", ".wav" })
		{
			const std::string path = g_voiceDir + "/" + key + ext;
			if (std::filesystem::exists(path))
				return path;
		}
		return "";
	}

	void RunWorker(std::shared_ptr<Worker> worker, std::string command, std::string voiceDir)
	{
		for (;;)
		{
			Request request;
			{
				std::unique_lock<std::mutex> lock(worker->mutex);
				worker->wake.wait(lock, [&] { return worker->quit || !worker->queue.empty(); });
				if (worker->quit)
					return;
				request = worker->queue.front();
				worker->queue.pop_front();
			}
			const std::string textFile = voiceDir + "/tmp/" + request.key + ".txt";
			{
				std::ofstream out(textFile, std::ios::binary);
				out << request.text;
			}
			const std::string line = command + " " + Quote(voiceDir + "/" + request.key) + " " +
				Quote(request.speaker) + " " + Quote(textFile) + kQuiet;
			std::system(line.c_str());
			std::error_code ignored;
			std::filesystem::remove(textFile, ignored);
			std::lock_guard<std::mutex> lock(worker->mutex);
			worker->queued.erase(request.key);
		}
	}

	void Enqueue(const std::string& key, const std::string& speaker, const std::string& text, bool urgent)
	{
		if (!g_worker)
			return;
		std::lock_guard<std::mutex> lock(g_worker->mutex);
		if (g_worker->queued.count(key))
		{
			if (urgent)
			{
				// Move it to the front if it is still waiting.
				for (auto it = g_worker->queue.begin(); it != g_worker->queue.end(); ++it)
				{
					if (it->key == key)
					{
						Request request = *it;
						g_worker->queue.erase(it);
						g_worker->queue.push_front(request);
						break;
					}
				}
			}
			return;
		}
		g_worker->queued.insert(key);
		if (urgent)
			g_worker->queue.push_front({ key, speaker, text });
		else
			g_worker->queue.push_back({ key, speaker, text });
		g_worker->wake.notify_one();
	}

	void PlayFile(const std::string& path)
	{
		U7Voice::Stop();
		g_sound = LoadSound(path.c_str());
		if (g_sound.frameCount == 0)
			return;
		g_soundLoaded = true;
		SetSoundVolume(g_sound, g_volume);
		PlaySound(g_sound);
		Log("Voice: playing " + path);
	}

	bool HasSpeech(const std::string& text)
	{
		for (unsigned char c : text)
		{
			if (std::isalpha(c) || c >= 0x80)
				return true;
		}
		return false;
	}
}

namespace U7Voice
{
	void Init()
	{
		Config& config = g_Engine->m_EngineConfig;
		g_enabled = config.HasNumber("voice") && config.GetNumber("voice") > 0;
		if (!g_enabled)
			return;
		g_volume = config.HasNumber("voice_volume") ? std::max(0.0f, std::min(1.0f, config.GetNumber("voice_volume") / 100.0f)) : 1.0f;
		const std::string& language = U7Localization::GetLanguage();
		g_voiceDir = (language == "en") ? "Data/Voice" : "Data/Lang/" + language + "/Voice";
		g_command = g_Engine->m_EngineConfig.GetString("voice_command");
		std::error_code ignored;
		std::filesystem::create_directories(g_voiceDir + "/tmp", ignored);
		if (!g_command.empty())
		{
			g_worker = std::make_shared<Worker>();
			std::thread(RunWorker, g_worker, g_command, g_voiceDir).detach();
		}
		Log("Voice: on, clips in " + g_voiceDir + (g_command.empty() ? "" : ", missing ones made by: " + g_command));
	}

	void Shutdown()
	{
		Stop();
		if (g_worker)
		{
			std::lock_guard<std::mutex> lock(g_worker->mutex);
			g_worker->quit = true;
			g_worker->queue.clear();
			g_worker->wake.notify_all();
		}
		g_worker.reset();
	}

	bool IsEnabled()
	{
		return g_enabled;
	}

	std::string NpcSpeaker(int npcId)
	{
		if (npcId == 0 || npcId == -356)
			return (g_Player && !g_Player->GetIsMale()) ? "avatar_f" : "avatar_m";
		return "npc:" + std::to_string(npcId);
	}

	void Prepare(const std::string& speaker, const std::string& text)
	{
		if (!g_enabled || !HasSpeech(text))
			return;
		const std::string normalized = Normalize(text);
		const std::string key = MakeKey(speaker, normalized);
		if (ClipPath(key).empty())
			Enqueue(key, speaker, normalized, false);
	}

	void Speak(const std::string& speaker, const std::string& text)
	{
		if (!g_enabled)
			return;
		Stop();
		if (!HasSpeech(text))
			return;
		const std::string normalized = Normalize(text);
		const std::string key = MakeKey(speaker, normalized);
		const std::string path = ClipPath(key);
		if (!path.empty())
		{
			PlayFile(path);
			return;
		}
		g_pendingKey = key;
		Enqueue(key, speaker, normalized, true);
		Log("Voice: making " + key + " for " + speaker);
	}

	void SpeakIfIdle(const std::string& speaker, const std::string& text)
	{
		if (!g_enabled || (g_soundLoaded && IsSoundPlaying(g_sound)) || !g_pendingKey.empty())
			return;
		Speak(speaker, text);
	}

	void Stop()
	{
		g_pendingKey.clear();
		if (g_soundLoaded)
		{
			StopSound(g_sound);
			UnloadSound(g_sound);
			g_soundLoaded = false;
		}
	}

	void Update()
	{
		if (!g_enabled || g_pendingKey.empty())
			return;
		const std::string path = ClipPath(g_pendingKey);
		if (!path.empty())
		{
			g_pendingKey.clear();
			PlayFile(path);
		}
	}
}
