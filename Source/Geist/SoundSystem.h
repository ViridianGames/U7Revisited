///////////////////////////////////////////////////////////////////////////
//
// Name:     SOUND.H
// Author:   Anthony Salter
// Date:     2/03/05
// Purpose:  The Sound subsystem, which handles the playing of sounds.
//
///////////////////////////////////////////////////////////////////////////
#ifndef _SOUNDSYSTEM_H_
#define _SOUNDSYSTEM_H_

#include "Object.h"
#include "RNG.h"
#include "raylib.h"
#include <string>
#include <functional>
#include <memory>
#include <unordered_map>
#include <utility>
#include <vector>

// The sound system knows nothing about the game's objects or camera. The game
// fills these in so spatial audio can follow its world. Without both a listener
// and an object position, sounds play centered at the global sound volume.
struct SoundSystemHooks
{
   // Listener for spatial audio, normally the gameplay camera.
   std::function<Camera()> getListenerCamera;
   // Listener yaw in radians, used when the camera looks straight down.
   std::function<float()> getListenerYaw;
   // World position of an object; returns false if it doesn't exist.
   // Unset means no object tracking; loops continue until explicitly stopped.
   std::function<bool(int objectId, Vector3& outPos)> getObjectPosition;
   std::function<bool(int objectId)> isObjectDead;
   std::function<bool(int objectId)> isObjectOnScreen;
   std::function<void(int objectId)> onInstrumentStarted;
   std::function<void(int objectId)> onInstrumentStopped;
};

class SoundSystem : public Object
{
   //  For various effects
   std::unique_ptr<RNG> m_RNG;

   struct LoopingSfxEntry
   {
      std::string path;
      float maxRange = 32.0f;
      Sound sound{};
      float currentVolume = 0.0f;
      float currentPan = 0.5f;
      bool stopWhenNotVisible = false;
      // Only stop after the object has been on screen at least once (spawn scripts run after the visible pass).
      bool wasEverVisibleOnScreen = false;
   };

   struct InstrumentEntry
   {
      std::string musicPath;
      float maxRange = 32.0f;
      Sound sound{};
      float currentVolume = 0.0f;
      float currentPan = 0.5f;
   };

public:
   SoundSystem();
   ~SoundSystem();

   virtual void Init(const std::string& configfile);
   virtual void Shutdown();
   virtual void Update();
   virtual void Draw() {};

   void PlaySound(std::string fName, float volume = -1);
   // Spatial one-shot at object world position (distance attenuation + stereo pan).
   void PlaySoundAtObject(std::string fName, int objectId, float maxRange = -1.0f);
   void StopSound(std::string fName);
   // loop defaults to false. Pass true to repeat until StopMusic.
   void PlayMusic(std::string fName, float volume = -1, bool loop = false);
   void StopMusic(std::string fName);
   void SetMusicLooping(bool loop);
   // Fades out whatever is playing, then loops fName, or leaves silence if it
   // is empty. Asking for the music already playing just lets it play on.
   void ChangeMusic(const std::string& fName, float fadeSeconds);

   // One-shot instrument clip (Audio/Music/NNbg.ogg) via PlaySound; ducks BGM while any play.
   // Returns true if playback started; false if toggled off (same object was already playing).
   bool PlayInstrument(int objectId, std::string musicPath, float maxRange = -1.0f);
   bool StopInstrument(int objectId);
   bool IsInstrumentPlaying(int objectId);

   // Looped ambient SFX (e.g. pool water); replays while registered.
   void PlayLoopingSoundEffect(int objectId, const std::string& soundPath, float maxRange = -1.0f, bool stopWhenNotVisible = false);
   void StopLoopingSoundEffect(int objectId);
   // One-shot at a world position that can overlap copies of itself (several
   // fireworks bursting at once). pitch 1.0 is the recorded pitch.
   void PlaySoundAtPosition(const std::string& soundPath, Vector3 worldPos, float maxRange = -1.0f, float pitch = 1.0f);
   // Recorded narration, one line at a time, played at its recorded level
   // whatever the sound volume is. The music drops while a line plays.
   // Load lines ahead of time, so reading the file doesn't cause a hitch.
   // LoadVoice always reads the file again (it may have been re-recorded) and
   // returns the line's length in seconds, or 0 if it can't be loaded.
   float LoadVoice(const std::string& path);
   bool PlayVoice(const std::string& path);  // Cuts off a line still playing
   void UnloadVoices();                      // Stops the line and frees them all

   // Everything the game world is playing: music, instruments, looping effects.
   void StopWorldSounds();

   void SetGlobalSoundVolume(float newVolume);
   void SetGlobalMusicVolume(float newVolume);

   float GetGlobalSoundVolume() { return m_GlobalSoundVolume; }
   float GetGlobalMusicVolume() { return m_GlobalMusicVolume; }
   const std::string& GetCurrentMusicName() const { return m_currentMusicName; }
   bool IsMusicLooping() const { return m_musicLoops; }
   float GetSpatialDefaultRange() const { return m_defaultSpatialRange; }

   // Call Shutdown() while hook targets are still alive; it clears the hooks.
   void SetHooks(SoundSystemHooks hooks) { m_hooks = std::move(hooks); }

private:

   SoundSystemHooks m_hooks;

   float m_GlobalSoundVolume = 0;
   float m_GlobalMusicVolume = 0;
   float m_defaultSpatialRange = 32.0f;
   float m_spatialSmoothSpeed = 8.0f;

   std::string m_currentMusicName;
   bool m_musicLoops = false;

   // BGM ducking while any instrument clip is playing.
   bool m_isDuckingBgm = false;
   float m_instrumentDuckFactor = 0.15f;

   std::unordered_map<int, InstrumentEntry> m_playingInstruments;
   std::unordered_map<int, LoopingSfxEntry> m_loopingSfxByObject;
   // Aliases from PlaySoundAtPosition, freed once they finish.
   std::vector<Sound> m_oneShotAliases;

   std::unordered_map<std::string, Sound> m_voices;
   std::string m_currentVoice;       // Empty when nobody is speaking
   float m_voiceDuck = 1.0f;         // Music level: 1 is normal, less while a voice plays

   float m_musicFade = 1.0f;         // Falls to 0 while ChangeMusic fades out
   float m_musicFadeRate = 0.0f;     // Per second; 0 when not fading
   std::string m_nextMusic;          // Plays once the fade is over

   void UpdateMusicLevel(float dt);
   void CancelMusicFade();
   void ClearOneShotAliases();

   void ClearAllInstruments();
   void ClearAllLoopingSfx();
   void EnsureInstrumentBgmDuck();
   void RestoreBgmFromInstrumentDuck();
   float ResolveSpatialRange(float maxRange) const;
   void ComputeSpatialTargets(float& outVolume, float& outPan, const Vector3& worldPos, float maxRange) const;
   void ApplySpatial(Sound& sound, const Vector3& worldPos, float maxRange);
   void ApplySpatialSmoothed(Sound& sound, float& currentVolume, float& currentPan,
      const Vector3& worldPos, float maxRange, float dt);
   void InitSpatialStateFromWorld(float& currentVolume, float& currentPan, const Vector3& worldPos, float maxRange);
   bool GetObjectPosition(int objectId, Vector3& outPos) const;
   bool IsObjectVisibleOnScreen(int objectId) const;
   bool ShouldStopLoopingEntry(const LoopingSfxEntry& entry, bool objectFound, int objectId) const;
   void NotifyInstrumentStopped(int objectId);
};

#endif
