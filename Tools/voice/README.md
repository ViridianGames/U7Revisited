# Spoken dialogue (optional)

The engine can speak conversation pages and NPC barks. Clips are looked up in
`Data/Lang/<lang>/Voice/<key>.ogg` (or `Data/Voice` for English), where the key is a hash
of the speaker and the text. A missing clip is made in the background by `voice_command`
and played when it appears; the next pages of a conversation are made ahead of time.
The player's name is always replaced by "Avatar", so clips can be shared between saves.

`engine.cfg`:

    voice = 1
    voice_volume = 100
    voice_command = python3 -I Tools/u7voice.py speak

The command is called as `<voice_command> <out path without extension> <speaker> <text file>`
and must write `<out path>.ogg`. Speakers are `npc:<NPC number>`, `avatar_m`, `avatar_f`;
barks get a `|bark` suffix.

`u7voice.py` uses a local [VoiceStudio](https://github.com/debpalash/VoiceStudio)
(OmniVoice) server. Set it up once:

1. Copy `cast.txt` into the voice folder. It gives each NPC a gender, age and pitch.
2. `python3 Tools/u7voice.py cast Data/Lang/de/Voice` designs one reference voice per entry
   (refs/), trying seeds until the pitch fits the gender and a transcription of the clip
   matches the text.
3. Optionally `python3 Tools/u7voice.py prewarm Data/Lang/de/Voice Data/Lang/de/Scripts`
   makes all fixed conversation lines ahead of time.

Text in quotes is spoken in the character's voice, the rest by the narrator.
