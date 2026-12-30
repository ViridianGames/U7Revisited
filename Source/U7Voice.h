#ifndef _U7VOICE_H_
#define _U7VOICE_H_

#include <string>

// Optional spoken dialogue.
//
// Each spoken text is looked up as <voice dir>/<key>.ogg (or .wav), where the key is a hash
// of the speaker and the text (the player's name replaced by "Avatar"). The voice dir is
// Data/Lang/<language>/Voice, or Data/Voice for English.
//
// A missing clip can be made on the fly: engine.cfg "voice_command" is run in the background
// as  <voice_command> <output file without extension> <speaker> <text file>  and the clip is
// played when it appears, if its text is still on screen. Requests are queued in order, so
// the following lines of a conversation are made while the first one is read.
//
// engine.cfg: voice = 1 turns it on (default off), voice_volume = 0..100 (default 100).
namespace U7Voice
{
	void Init();
	void Shutdown();
	bool IsEnabled();

	// Speaker names: "npc:<id>" for an NPC, "avatar_m" / "avatar_f" for the player.
	std::string NpcSpeaker(int npcId);

	// Queue a clip without playing it (a line that will be shown soon).
	void Prepare(const std::string& speaker, const std::string& text);
	// Play the clip for this text now (stops the one playing). A clip still being made
	// starts as soon as it is ready.
	void Speak(const std::string& speaker, const std::string& text);
	// Like Speak, but never interrupts a clip that is playing (overhead barks).
	void SpeakIfIdle(const std::string& speaker, const std::string& text);
	void Stop();

	// Call once a frame: starts clips that became ready.
	void Update();
}

#endif
