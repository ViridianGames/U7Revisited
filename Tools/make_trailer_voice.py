#!/usr/bin/env python3
"""Makes computer-voice stand-ins for the trailer's voiceover.

    python3 Tools/make_trailer_voice.py               make the lines that changed
    python3 Tools/make_trailer_voice.py --voice joe   use another voice for all
    python3 Tools/make_trailer_voice.py --speed 1.1   talk 10% faster
    python3 Tools/make_trailer_voice.py --all         make every line again

The words come from VOICE_LINES in Redist/Data/Scripts/utility_release_tour.lua:
edit them there, run this, then press Ctrl+Shift+V in the game.

Stand-ins go in Redist/Audio/Trailer/standin, which git ignores. This never
touches Redist/Audio/Trailer itself: a real recording there is always played
instead of the stand-in of the same name.

Needs Piper (https://github.com/OHF-Voice/piper1-gpl) in build/trailer_voice:
    python3 -m venv build/trailer_voice/venv
    build/trailer_voice/venv/bin/pip install piper-tts
and voices (a .onnx and its .onnx.json) from
https://huggingface.co/rhasspy/piper-voices in build/trailer_voice/voices.
"""
import argparse
import json
import os
import re
import sys
import wave
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
SCRIPT = REPO / "Redist/Data/Scripts/utility_release_tour.lua"
OUT = REPO / "Redist/Audio/Trailer/standin"
HOME = REPO / "build/trailer_voice"
VENV_PYTHON = HOME / "venv/bin/python"

# Words the voice would misread, and what it should be given instead.
SAY_AS = {
    "VII": "Seven",
    "Gaye": "Gay",
    "Moonglow": "Moon glow",
}
PAUSE = 0.35   # seconds between sentences


def read_lines(text):
    """[(name, words)] from the script's VOICE_LINES table."""
    block = re.search(r"^local VOICE_LINES = \{\n(.*?)^\}", text, re.S | re.M)
    if not block:
        sys.exit(f"No VOICE_LINES table in {SCRIPT}")
    lines = re.findall(r'^\s*\{\s*"([\w-]+)",\s*"((?:[^"\\]|\\.)*)"\s*\}', block.group(1), re.M)
    return [(name, re.sub(r"\\(.)", r"\1", words)) for name, words in lines]


def spoken(words):
    for written, said in SAY_AS.items():
        words = re.sub(rf"\b{re.escape(written)}\b", said, words)
    return words


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--voice", help="a voice in build/trailer_voice/voices, e.g. joe or john (default: the last one used)")
    parser.add_argument("--speed", type=float, help="1.0 is the voice's normal pace (default: the last one used)")
    parser.add_argument("--all", action="store_true", help="make every line again, changed or not")
    parser.add_argument("--out", type=Path, default=OUT, help="another folder, to compare voices")
    parser.add_argument("--phonemes", action="store_true", help="print how each new line is pronounced")
    args = parser.parse_args()

    try:
        from piper_tts import PiperVoice, SynthesisConfig
    except ImportError:
        # Run again with the Python that has Piper.
        if VENV_PYTHON.exists() and Path(sys.prefix) != HOME / "venv":
            os.execv(VENV_PYTHON, [str(VENV_PYTHON), *sys.argv])
        sys.exit("Piper isn't installed. How to install it is at the top of this file.")

    args.out.mkdir(parents=True, exist_ok=True)
    made_path = args.out / "made.json"   # what each file here was made from
    made = json.loads(made_path.read_text()) if made_path.exists() else {}
    voice_name = args.voice or made.get("voice", "joe")
    speed = args.speed or made.get("speed", 1.0)
    if speed <= 0:
        sys.exit("--speed must be more than 0")

    models = sorted((HOME / "voices").glob("*.onnx"))
    matches = [m for m in models if voice_name.lower() in m.stem.lower().split("-") or voice_name == m.stem]
    if len(matches) != 1:
        sys.exit(f"No single voice called {voice_name}. Voices here: {', '.join(m.stem for m in models) or 'none'}")

    text = SCRIPT.read_text(encoding="utf-8")
    lines = read_lines(text)
    before = made.get("lines", {})
    now = {}
    voice = None
    for name, words in lines:
        path = args.out / f"{name}.wav"
        made_from = [matches[0].stem, speed, spoken(words)]
        new = args.all or before.get(name) != made_from or not path.exists()
        if new:
            if voice is None:
                voice = PiperVoice.load(matches[0])
            if args.phonemes:
                print("   ", " | ".join("".join(p) for p in voice.phonemize(spoken(words))))
            config = SynthesisConfig(length_scale=voice.config.length_scale / speed)
            rate = voice.config.sample_rate
            silence = b"\0\0" * int(rate * PAUSE)
            audio = silence.join(c.audio_int16_bytes for c in voice.synthesize(spoken(words), config))
            with wave.open(str(path), "wb") as out:
                out.setnchannels(1)
                out.setsampwidth(2)
                out.setframerate(rate)
                out.writeframes(audio)
        now[name] = made_from
        with wave.open(str(path)) as f:
            seconds = f.getnframes() / f.getframerate()
        note = ""
        if any((OUT.parent / f"{name}{ending}").exists() for ending in (".wav", ".ogg", ".mp3")):
            note = "   (your own recording is played instead)"
        print(f"{'made' if new else 'same'}  {name:<14}{seconds:5.1f} s{note}")

    # Stand-ins for lines no longer in the script.
    for name in before:
        if name not in now:
            (args.out / f"{name}.wav").unlink(missing_ok=True)
            print(f"gone  {name}")
    made_path.write_text(json.dumps({"voice": voice_name, "speed": speed, "lines": now}, indent=1) + "\n")

    # A scene says a line with say("name"), the flight with say = "name".
    said = set(re.findall(r'\bsay(?:\(| = )"([\w-]+)"', text))
    for name in sorted(said - set(now)):
        print(f"Warning: the tour says {name}, but it isn't in VOICE_LINES.")
    for name in now:
        if name not in said:
            print(f"Warning: {name} is in VOICE_LINES, but no scene says it.")
    print(f"Voice: {matches[0].stem}, speed {speed:g}")


if __name__ == "__main__":
    main()
