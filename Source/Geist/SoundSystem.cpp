#include "Globals.h"
#include "SoundSystem.h"
#include <assert.h>
#include <sstream>
#include <algorithm>
#include <cmath>
#include <vector>

#include "Engine.h"
#include "Logging.h"
#include "ResourceManager.h"
#include "raymath.h"

#define NUM_CHANNELS 16

using namespace std;

SoundSystem::~SoundSystem()
{
   Shutdown();
}

void SoundSystem::Shutdown()
{
   ClearOneShotAliases();
   ClearAllInstruments();
   ClearAllLoopingSfx();
   UnloadVoices();
   m_hooks = {};
}

float SoundSystem::LoadVoice(const std::string& path)
{
   auto it = m_voices.find(path);
   if (it != m_voices.end())
   {
      if (m_currentVoice == path)
         m_currentVoice.clear();
      ::StopSound(it->second);
      UnloadSound(it->second);
      m_voices.erase(it);
   }

   if (!FileExists(path.c_str()))
      return 0.0f;

   Sound sound = LoadSound(path.c_str());
   if (sound.frameCount == 0 || sound.stream.sampleRate == 0)
   {
      Log("Could not load voice " + path);
      return 0.0f;
   }
   m_voices[path] = sound;
   return static_cast<float>(sound.frameCount) / static_cast<float>(sound.stream.sampleRate);
}

bool SoundSystem::PlayVoice(const std::string& path)
{
   auto it = m_voices.find(path);
   if (it == m_voices.end())
      return false;

   if (!m_currentVoice.empty())
      ::StopSound(m_voices[m_currentVoice]);
   m_currentVoice = path;
   SetSoundVolume(it->second, 1.0f);
   ::PlaySound(it->second);
   return true;
}

void SoundSystem::UnloadVoices()
{
   for (auto& voice : m_voices)
   {
      ::StopSound(voice.second);
      UnloadSound(voice.second);
   }
   m_voices.clear();
   m_currentVoice.clear();   // UpdateMusicLevel brings the music back up
}

// Eases the music down under a voice and back up after it, and runs the fades
// ChangeMusic asks for.
void SoundSystem::UpdateMusicLevel(float dt)
{
   if (!m_currentVoice.empty() && !IsSoundPlaying(m_voices[m_currentVoice]))
      m_currentVoice.clear();

   constexpr float kMusicUnderVoice = 0.35f;
   const bool speaking = !m_currentVoice.empty();
   if (!speaking && m_voiceDuck >= 1.0f && m_musicFadeRate <= 0.0f)
      return;

   // Down in about a third of a second, back up in about a second, so short
   // gaps between lines don't make the music jump about.
   if (speaking)
      m_voiceDuck = std::max(kMusicUnderVoice, m_voiceDuck - dt * 2.0f);
   else
      m_voiceDuck = std::min(1.0f, m_voiceDuck + dt * 0.7f);

   if (m_musicFadeRate > 0.0f)
   {
      m_musicFade -= m_musicFadeRate * dt;
      if (m_musicFade <= 0.0f)
      {
         const std::string next = m_nextMusic;   // StopMusic clears it
         if (!m_currentMusicName.empty())
            StopMusic(m_currentMusicName);
         CancelMusicFade();
         if (!next.empty())
            PlayMusic(next, -1, true);
      }
   }

   if (m_currentMusicName.empty())
      return;
   if (Music* music = g_ResourceManager->GetMusic(m_currentMusicName))
   {
      // An instrument being played has already turned the music down further.
      const float level = m_isDuckingBgm ? std::min(m_instrumentDuckFactor, m_voiceDuck) : m_voiceDuck;
      SetMusicVolume(*music, float(m_GlobalMusicVolume) / 100.0f * level * m_musicFade);
   }
}

void SoundSystem::ChangeMusic(const std::string& musicName, float fadeSeconds)
{
   std::string next = musicName;
   if (!next.empty() && !FileExists(next.c_str()))
   {
      Log("No music file " + next);
      next.clear();
   }

   // Playing already and not on its way out: nothing to do.
   if (next == m_currentMusicName && m_musicFadeRate <= 0.0f)
      return;

   m_nextMusic = next;
   // With nothing to fade out, or no time to do it in, change on the next update.
   if (m_currentMusicName.empty() || fadeSeconds <= 0.0f)
      m_musicFade = 0.0f;
   m_musicFadeRate = fadeSeconds > 0.0f ? 1.0f / fadeSeconds : 1.0f;
}

void SoundSystem::CancelMusicFade()
{
   m_musicFade = 1.0f;
   m_musicFadeRate = 0.0f;
   m_nextMusic.clear();
}

void SoundSystem::ClearAllLoopingSfx()
{
   for (auto& pair : m_loopingSfxByObject)
   {
      if (pair.second.sound.frameCount > 0)
      {
         if (IsSoundPlaying(pair.second.sound))
         {
            ::StopSound(pair.second.sound);
         }
         UnloadSoundAlias(pair.second.sound);
      }
   }
   m_loopingSfxByObject.clear();
}

void SoundSystem::ClearAllInstruments()
{
   for (auto& pair : m_playingInstruments)
   {
      NotifyInstrumentStopped(pair.first);
   }

   for (auto& pair : m_playingInstruments)
   {
      if (pair.second.sound.frameCount > 0)
      {
         if (IsSoundPlaying(pair.second.sound))
         {
            ::StopSound(pair.second.sound);
         }
         UnloadSoundAlias(pair.second.sound);
      }
   }
   m_playingInstruments.clear();
   RestoreBgmFromInstrumentDuck();
}

bool SoundSystem::IsInstrumentPlaying(int objectId)
{
   auto it = m_playingInstruments.find(objectId);
   if (it == m_playingInstruments.end())
   {
      return false;
   }

   return it->second.sound.frameCount > 0 && IsSoundPlaying(it->second.sound);
}

float SoundSystem::ResolveSpatialRange(float maxRange) const
{
   return (maxRange > 0.0f) ? maxRange : m_defaultSpatialRange;
}

void SoundSystem::ComputeSpatialTargets(float& outVolume, float& outPan, const Vector3& worldPos, float maxRange) const
{
   if (!m_hooks.getListenerCamera)
   {
      outVolume = m_GlobalSoundVolume / 100.0f;
      outPan = 0.5f;
      return;
   }

   const Camera listener = m_hooks.getListenerCamera();
   const float listenerX = listener.target.x;
   const float listenerZ = listener.target.z;

   const float dx = worldPos.x - listenerX;
   const float dz = worldPos.z - listenerZ;
   const float dist = sqrtf(dx * dx + dz * dz);

   float t = 1.0f - dist / maxRange;
   if (t < 0.0f)
   {
      t = 0.0f;
   }

   const float attenuation = t * t;
   outVolume = attenuation * (m_GlobalSoundVolume / 100.0f);

   if (dist < 0.0001f)
   {
      outPan = 0.5f;
      return;
   }

   Vector3 camForward = Vector3Subtract(listener.target, listener.position);
   camForward.y = 0.0f;
   float forwardLen = Vector3Length(camForward);
   if (forwardLen < 0.0001f)
   {
      const float yaw = m_hooks.getListenerYaw ? m_hooks.getListenerYaw() : 0.0f;
      camForward = Vector3{ sinf(yaw), 0.0f, cosf(yaw) };
      forwardLen = Vector3Length(camForward);
   }

   if (forwardLen > 0.0001f)
   {
      camForward = Vector3Scale(camForward, 1.0f / forwardLen);
   }

   const Vector3 camRight = Vector3{ camForward.z, 0.0f, -camForward.x };
   const Vector3 toSource = Vector3{ dx / dist, 0.0f, dz / dist };
   float lateral = Vector3DotProduct(toSource, camRight);
   lateral = std::clamp(lateral, -1.0f, 1.0f);
   outPan = 0.5f + lateral * 0.5f;
}

void SoundSystem::InitSpatialStateFromWorld(float& currentVolume, float& currentPan, const Vector3& worldPos, float maxRange)
{
   ComputeSpatialTargets(currentVolume, currentPan, worldPos, maxRange);
}

void SoundSystem::ApplySpatial(Sound& sound, const Vector3& worldPos, float maxRange)
{
   float volume = 0.0f;
   float pan = 0.5f;
   ComputeSpatialTargets(volume, pan, worldPos, maxRange);
   SetSoundVolume(sound, volume);
   SetSoundPan(sound, pan);
}

void SoundSystem::ApplySpatialSmoothed(Sound& sound, float& currentVolume, float& currentPan,
   const Vector3& worldPos, float maxRange, float dt)
{
   float targetVolume = 0.0f;
   float targetPan = 0.5f;
   ComputeSpatialTargets(targetVolume, targetPan, worldPos, maxRange);

   const float alpha = std::min(1.0f, m_spatialSmoothSpeed * dt);
   currentVolume += (targetVolume - currentVolume) * alpha;
   currentPan += (targetPan - currentPan) * alpha;

   SetSoundVolume(sound, currentVolume);
   SetSoundPan(sound, currentPan);
}

void SoundSystem::PlaySound(std::string soundName, float volume)
{
   Sound* sound = g_ResourceManager->GetSound(soundName);
   if (sound)
   {
      if (volume == -1)
      {
         ::SetSoundVolume(*sound, float(m_GlobalSoundVolume) / 100.0f);
      }
      else
      {
         SetSoundVolume(*sound, volume);
      }
      SetSoundPan(*sound, 0.5f);
      ::PlaySound(*sound);
   }
}

void SoundSystem::PlaySoundAtObject(std::string soundName, int objectId, float maxRange)
{
   Sound* sound = g_ResourceManager->GetSound(soundName);
   if (!sound)
   {
      return;
   }

   Vector3 objectPos;
   if (!GetObjectPosition(objectId, objectPos))
   {
      PlaySound(soundName);
      return;
   }

   const float range = ResolveSpatialRange(maxRange);
   ApplySpatial(*sound, objectPos, range);
   ::PlaySound(*sound);
}

void SoundSystem::PlayMusic(std::string musicName, float volume, bool loop)
{
   Music* music = g_ResourceManager->GetMusic(musicName);
   if (music)
   {
      // The cached stream is shared, so a later play must set this every time.
      music->looping = loop;
      PlayMusicStream(*music);

      if (volume == -1)
      {
         float vol = float(m_GlobalMusicVolume) / 100.0f;
         SetMusicVolume(*music, vol);
      }
      else
      {
         SetMusicVolume(*music, volume);
      }

      m_currentMusicName = musicName;
      m_musicLoops = loop;
      CancelMusicFade();
   }
}

void SoundSystem::SetMusicLooping(bool loop)
{
   if (m_currentMusicName.empty())
   {
      return;
   }

   Music* music = g_ResourceManager->GetMusic(m_currentMusicName);
   if (!music)
   {
      return;
   }

   music->looping = loop;
   m_musicLoops = loop;
}

void SoundSystem::StopMusic(std::string musicName)
{
   Music* music = g_ResourceManager->GetMusic(musicName);
   if (music)
   {
      StopMusicStream(*music);
      // Stopping a song that is no longer the current one leaves the current one playing.
      if (musicName == m_currentMusicName)
      {
         m_currentMusicName.clear();
         m_musicLoops = false;
         CancelMusicFade();
      }
      ClearAllInstruments();
   }
}

void SoundSystem::StopSound(std::string soundName)
{
   Sound* sound = g_ResourceManager->GetSound(soundName);
   if (sound)
   {
      ::StopSound(*sound);
   }
}

void SoundSystem::EnsureInstrumentBgmDuck()
{
   if (m_isDuckingBgm || m_currentMusicName.empty())
   {
      return;
   }

   Music* music = g_ResourceManager->GetMusic(m_currentMusicName);
   if (music)
   {
      m_isDuckingBgm = true;
      SetMusicVolume(*music, float(m_GlobalMusicVolume) / 100.0f * m_instrumentDuckFactor);
   }
}

void SoundSystem::RestoreBgmFromInstrumentDuck()
{
   if (!m_isDuckingBgm)
   {
      return;
   }

   if (!m_currentMusicName.empty())
   {
      Music* music = g_ResourceManager->GetMusic(m_currentMusicName);
      if (music)
      {
         SetMusicVolume(*music, float(m_GlobalMusicVolume) / 100.0f);
      }
   }

   m_isDuckingBgm = false;
}

bool SoundSystem::StopInstrument(int objectId)
{
   auto it = m_playingInstruments.find(objectId);
   if (it == m_playingInstruments.end())
   {
      return false;
   }

   NotifyInstrumentStopped(objectId);

   if (it->second.sound.frameCount > 0)
   {
      if (IsSoundPlaying(it->second.sound))
      {
         ::StopSound(it->second.sound);
      }
      UnloadSoundAlias(it->second.sound);
   }

   m_playingInstruments.erase(it);

   if (m_playingInstruments.empty())
   {
      RestoreBgmFromInstrumentDuck();
   }

   return true;
}

bool SoundSystem::PlayInstrument(int objectId, std::string musicPath, float maxRange)
{
   auto existing = m_playingInstruments.find(objectId);
   if (existing != m_playingInstruments.end())
   {
      if (existing->second.sound.frameCount > 0 && IsSoundPlaying(existing->second.sound))
      {
         StopInstrument(objectId);
         return false;
      }
      // A finished clip still owns an alias, effects, and possibly BGM ducking.
      StopInstrument(objectId);
   }

   Sound* baseSound = g_ResourceManager->GetSound(musicPath);
   if (!baseSound || baseSound->frameCount == 0)
   {
      return false;
   }

   Sound alias = LoadSoundAlias(*baseSound);
   if (alias.frameCount == 0)
   {
      return false;
   }

   InstrumentEntry entry;
   entry.musicPath = musicPath;
   entry.maxRange = ResolveSpatialRange(maxRange);
   entry.sound = alias;

   Vector3 objectPos;
   if (GetObjectPosition(objectId, objectPos))
   {
      InitSpatialStateFromWorld(entry.currentVolume, entry.currentPan, objectPos, entry.maxRange);
      SetSoundVolume(entry.sound, entry.currentVolume);
      SetSoundPan(entry.sound, entry.currentPan);
   }
   else
   {
      entry.currentVolume = float(m_GlobalSoundVolume) / 100.0f;
      entry.currentPan = 0.5f;
      SetSoundVolume(entry.sound, entry.currentVolume);
      SetSoundPan(entry.sound, entry.currentPan);
   }

   ::PlaySound(entry.sound);
   m_playingInstruments[objectId] = entry;

   if (m_hooks.onInstrumentStarted)
   {
      m_hooks.onInstrumentStarted(objectId);
   }

   EnsureInstrumentBgmDuck();
   return true;
}

SoundSystem::SoundSystem()
{
   m_GlobalSoundVolume = 0;
   m_GlobalMusicVolume = 0;
}

void SoundSystem::Init(const std::string& configfile)
{
   SetGlobalSoundVolume(g_Engine->m_EngineConfig.GetNumber("sound_volume"));
   SetGlobalMusicVolume(g_Engine->m_EngineConfig.GetNumber("music_volume"));

   float duckPercent = g_Engine->m_EngineConfig.GetNumber("instrument_duck_percent");
   if (duckPercent <= 0.0f)
      duckPercent = 15.0f;
   if (duckPercent > 100.0f)
      duckPercent = 100.0f;
   m_instrumentDuckFactor = duckPercent / 100.0f;

   m_defaultSpatialRange = g_Engine->m_EngineConfig.GetNumber("spatial_sound_default_range");
   if (m_defaultSpatialRange <= 0.0f)
   {
      m_defaultSpatialRange = 32.0f;
   }

   m_spatialSmoothSpeed = g_Engine->m_EngineConfig.GetNumber("spatial_sound_smooth_speed");
   if (m_spatialSmoothSpeed <= 0.0f)
   {
      m_spatialSmoothSpeed = 8.0f;
   }

   m_RNG = make_unique<RNG>();

   InitAudioDevice();
}

void SoundSystem::Update()
{
   const float dt = g_Engine->LastFrameInSeconds();

   for (size_t i = 0; i < m_oneShotAliases.size();)
   {
      if (IsSoundPlaying(m_oneShotAliases[i]))
      {
         ++i;
         continue;
      }
      UnloadSoundAlias(m_oneShotAliases[i]);
      m_oneShotAliases[i] = m_oneShotAliases.back();
      m_oneShotAliases.pop_back();
   }

   if (!m_currentMusicName.empty())
   {
      Music* music = g_ResourceManager->GetMusic(m_currentMusicName);
      if (music)
      {
         UpdateMusicStream(*music);
         // Raylib stops a non-looping stream once its last buffer is queued.
         if (!m_musicLoops && !IsMusicStreamPlaying(*music))
         {
            StopMusic(m_currentMusicName);
         }
      }
   }

   UpdateMusicLevel(dt);

   std::vector<int> instrumentsOutOfRange;

   for (auto it = m_playingInstruments.begin(); it != m_playingInstruments.end();)
   {
      const int objectId = it->first;
      InstrumentEntry& entry = it->second;
      if (entry.sound.frameCount == 0)
      {
         NotifyInstrumentStopped(objectId);
         it = m_playingInstruments.erase(it);
         continue;
      }

      if (!IsSoundPlaying(entry.sound))
      {
         NotifyInstrumentStopped(objectId);
         UnloadSoundAlias(entry.sound);
         it = m_playingInstruments.erase(it);
         continue;
      }

      Vector3 objectPos;
      if (GetObjectPosition(objectId, objectPos) && m_hooks.getListenerCamera)
      {
         const Camera listener = m_hooks.getListenerCamera();
         const float dist = Vector2Distance(
            { objectPos.x, objectPos.z },
            { listener.target.x, listener.target.z }
         );

         if (dist > entry.maxRange)
         {
            instrumentsOutOfRange.push_back(objectId);
         }
         else
         {
            ApplySpatialSmoothed(entry.sound, entry.currentVolume, entry.currentPan,
               objectPos, entry.maxRange, dt);
         }
      }
      else
      {
         entry.currentVolume = m_GlobalSoundVolume / 100.0f;
         entry.currentPan = 0.5f;
         SetSoundVolume(entry.sound, entry.currentVolume);
         SetSoundPan(entry.sound, entry.currentPan);
      }

      ++it;
   }

   for (int objectId : instrumentsOutOfRange)
   {
      StopInstrument(objectId);
   }

   if (m_playingInstruments.empty())
   {
      RestoreBgmFromInstrumentDuck();
   }

   for (auto it = m_loopingSfxByObject.begin(); it != m_loopingSfxByObject.end();)
   {
      const int objectId = it->first;
      LoopingSfxEntry& entry = it->second;

      if (entry.sound.frameCount == 0)
      {
         it = m_loopingSfxByObject.erase(it);
         continue;
      }

      Vector3 objectPos;
      const bool objectFound = GetObjectPosition(objectId, objectPos);
      if (entry.stopWhenNotVisible && objectFound && IsObjectVisibleOnScreen(objectId))
      {
         entry.wasEverVisibleOnScreen = true;
      }

      if (ShouldStopLoopingEntry(entry, objectFound, objectId))
      {
         ++it;
         StopLoopingSoundEffect(objectId);
         continue;
      }

      if (!objectFound)
      {
         entry.currentVolume = m_GlobalSoundVolume / 100.0f;
         entry.currentPan = 0.5f;
         SetSoundVolume(entry.sound, entry.currentVolume);
         SetSoundPan(entry.sound, entry.currentPan);
      }

      if (!IsSoundPlaying(entry.sound))
      {
         if (objectFound)
            InitSpatialStateFromWorld(entry.currentVolume, entry.currentPan, objectPos, entry.maxRange);
         SetSoundVolume(entry.sound, entry.currentVolume);
         SetSoundPan(entry.sound, entry.currentPan);
         ::PlaySound(entry.sound);
      }

      if (objectFound)
         ApplySpatialSmoothed(entry.sound, entry.currentVolume, entry.currentPan, objectPos, entry.maxRange, dt);

      ++it;
   }
}

bool SoundSystem::GetObjectPosition(int objectId, Vector3& outPos) const
{
   return m_hooks.getObjectPosition && m_hooks.getObjectPosition(objectId, outPos);
}

bool SoundSystem::IsObjectVisibleOnScreen(int objectId) const
{
   return m_hooks.isObjectOnScreen && m_hooks.isObjectOnScreen(objectId);
}

void SoundSystem::NotifyInstrumentStopped(int objectId)
{
   if (m_hooks.onInstrumentStopped)
   {
      m_hooks.onInstrumentStopped(objectId);
   }
}

bool SoundSystem::ShouldStopLoopingEntry(const LoopingSfxEntry& entry, bool objectFound, int objectId) const
{
   // An absent lookup means unpositioned playback; a failed lookup means the
   // tracked object has gone away.
   if ((m_hooks.getObjectPosition && !objectFound) ||
       (m_hooks.isObjectDead && m_hooks.isObjectDead(objectId)))
   {
      return true;
   }

   if (m_hooks.isObjectOnScreen && entry.stopWhenNotVisible &&
       entry.wasEverVisibleOnScreen && !IsObjectVisibleOnScreen(objectId))
   {
      return true;
   }

   return false;
}

void SoundSystem::PlayLoopingSoundEffect(int objectId, const std::string& soundPath, float maxRange, bool stopWhenNotVisible)
{
   if (objectId < 0 || soundPath.empty())
   {
      return;
   }

   StopLoopingSoundEffect(objectId);

   Sound* baseSound = g_ResourceManager->GetSound(soundPath);
   if (!baseSound || baseSound->frameCount == 0)
   {
      return;
   }

   Sound alias = LoadSoundAlias(*baseSound);
   if (alias.frameCount == 0)
   {
      return;
   }

   LoopingSfxEntry entry;
   entry.path = soundPath;
   entry.maxRange = ResolveSpatialRange(maxRange);
   entry.stopWhenNotVisible = stopWhenNotVisible;
   entry.sound = alias;

   Vector3 objectPos;
   if (GetObjectPosition(objectId, objectPos))
   {
      InitSpatialStateFromWorld(entry.currentVolume, entry.currentPan, objectPos, entry.maxRange);
   }
   else
   {
      entry.currentVolume = float(m_GlobalSoundVolume) / 100.0f;
      entry.currentPan = 0.5f;
   }

   SetSoundVolume(entry.sound, entry.currentVolume);
   SetSoundPan(entry.sound, entry.currentPan);
   ::PlaySound(entry.sound);

   m_loopingSfxByObject[objectId] = entry;
}

void SoundSystem::PlaySoundAtPosition(const std::string& soundPath, Vector3 worldPos, float maxRange, float pitch)
{
   Sound* baseSound = g_ResourceManager->GetSound(soundPath);
   if (!baseSound || baseSound->frameCount == 0)
      return;

   Sound alias = LoadSoundAlias(*baseSound);
   if (alias.frameCount == 0)
      return;

   ApplySpatial(alias, worldPos, ResolveSpatialRange(maxRange));
   SetSoundPitch(alias, pitch);
   ::PlaySound(alias);
   m_oneShotAliases.push_back(alias);
}

void SoundSystem::ClearOneShotAliases()
{
   for (Sound& alias : m_oneShotAliases)
   {
      ::StopSound(alias);
      UnloadSoundAlias(alias);
   }
   m_oneShotAliases.clear();
}

void SoundSystem::StopLoopingSoundEffect(int objectId)
{
   auto it = m_loopingSfxByObject.find(objectId);
   if (it == m_loopingSfxByObject.end())
   {
      return;
   }

   if (it->second.sound.frameCount > 0)
   {
      if (IsSoundPlaying(it->second.sound))
      {
         ::StopSound(it->second.sound);
      }
      UnloadSoundAlias(it->second.sound);
   }

   m_loopingSfxByObject.erase(it);
}

void SoundSystem::SetGlobalSoundVolume(float newVolume)
{
   if (newVolume > 100)
      newVolume = 100;
   if (newVolume < 0)
      newVolume = 0;

   m_GlobalSoundVolume = newVolume;

   g_Engine->m_EngineConfig.SetNumber("sound_volume", m_GlobalSoundVolume);
}

void SoundSystem::SetGlobalMusicVolume(float newVolume)
{
   if (newVolume > 100)
      newVolume = 100;
   if (newVolume < 0)
      newVolume = 0;

   m_GlobalMusicVolume = newVolume;

   g_Engine->m_EngineConfig.SetNumber("music_volume", m_GlobalMusicVolume);

   if (!m_currentMusicName.empty() && !m_isDuckingBgm)
   {
      Music* music = g_ResourceManager->GetMusic(m_currentMusicName);
      if (music)
      {
         SetMusicVolume(*music, float(m_GlobalMusicVolume) / 100.0f);
      }
   }
   else if (!m_currentMusicName.empty() && m_isDuckingBgm)
   {
      Music* music = g_ResourceManager->GetMusic(m_currentMusicName);
      if (music)
      {
         SetMusicVolume(*music, float(m_GlobalMusicVolume) / 100.0f * m_instrumentDuckFactor);
      }
   }
}

void SoundSystem::StopWorldSounds()
{
   ClearOneShotAliases();
   ClearAllInstruments();
   ClearAllLoopingSfx();
   if (m_isDuckingBgm)
      RestoreBgmFromInstrumentDuck();
   if (!m_currentMusicName.empty())
      StopMusic(m_currentMusicName);
}
