#!/usr/bin/env python3
"""Spoken dialogue for U7Revisited through a local VoiceStudio (OmniVoice) server.

  u7voice.py cast   VOICE_DIR [SPEAKER ...]     design one reference voice per speaker of cast.txt
  u7voice.py speak  OUT_BASE SPEAKER TEXT_FILE   make OUT_BASE.ogg (called by the engine)
  u7voice.py say    VOICE_DIR SPEAKER "text"     make a clip by hand and print its path
  u7voice.py prewarm VOICE_DIR SCRIPTS_DIR [--recheck-short] [NPC_NUMBER ...]
                                               make the fixed add_dialogue lines of NPC scripts
                                               ahead of time (all NPCs in number order by default)
  u7voice.py prewarm-barks VOICE_DIR SCRIPTS_DIR  make the fixed barks of all scripts ahead of time

VOICE_DIR is Data/Lang/<lang>/Voice. It holds cast.txt, refs/<speaker>.wav + .txt (made by
"cast") and the clips. Settings come from the environment or VOICE_DIR/voicestudio.cfg:
  VOICESTUDIO_URL      default http://127.0.0.1:3900
  VOICESTUDIO_KEY_FILE file with the API key (KEY or NAME=KEY), default ~/.config/voicestudio-key
  VOICE_LANGUAGE       default German

Text inside quotes is spoken by the speaker, text outside by the narrator. A line without
quotes is narration, unless it reads like speech (I/we, formal "Ihr"/"Euch") and does not
address the player as "du" the way narration does. Barks ("SPEAKER|bark") are all speech.
Barks are said by any NPC whose schedule calls for them, so they are made once per voice
(default_m / default_f by the speaker's gender in cast.txt, own voice for children) in
VOICE_DIR/bark and linked to the clip the engine asked for.

Sound words ("Rülps!", "*hicks*") are not read out, and neither is English text left in a
German game (an untranslated script line): those get a silent clip, so nothing is made again.
"""
import hashlib
import os
import re
import subprocess
import sys
import tempfile
import time
import wave

HERE = os.path.dirname(os.path.abspath(__file__))

AGES = {'child': 'child', 'teen': 'teenager', 'young': 'young adult', 'middle': 'middle-aged', 'old': 'elderly'}
# OmniVoice's 'low pitch' is barely below average (~150 Hz for a man); 'very low pitch' is ~100 Hz.
PITCHES = {'-': '', 'low': 'very low pitch', 'vlow': 'very low pitch', 'high': 'high pitch', 'vhigh': 'very high pitch'}

REF_TEXT = {
    'narrator': 'Die Sonne versinkt hinter den Hügeln von Britannia. In der Ferne läuten die Glocken von '
                'Trinsic, und ein kühler Wind streicht über die alten Mauern der Stadt.',
    'child': 'Hallo! Willst du mit mir spielen? Ich kenne ein ganz geheimes Versteck hinter der Scheune!',
    'gargoyle': 'Zu begrüßen dich, Mensch. Zu hoffen, dass du in Frieden kommst, denn mein Volk hat '
                'genug gelitten.',
    'default': 'Seid gegrüßt, Reisender. Ich lebe schon lange in dieser Gegend und habe viel gesehen. '
               'Was kann ich heute für Euch tun?',
}


def settings(voice_dir):
    cfg = {}
    path = os.path.join(voice_dir, 'voicestudio.cfg')
    if os.path.exists(path):
        for line in open(path, encoding='utf-8'):
            if '=' in line and not line.lstrip().startswith('#'):
                k, v = line.split('=', 1)
                cfg[k.strip()] = v.strip()
    get = lambda k, d: os.environ.get(k) or cfg.get(k) or d  # noqa: E731
    key_file = os.path.expanduser(get('VOICESTUDIO_KEY_FILE', '~/.config/voicestudio-key'))
    key = open(key_file).read().strip().split('=', 1)[-1].strip().strip('"\'')
    return get('VOICESTUDIO_URL', 'http://127.0.0.1:3900'), key, get('VOICE_LANGUAGE', 'German')


def read_cast(voice_dir):
    cast = {}
    for line in open(os.path.join(voice_dir, 'cast.txt'), encoding='utf-8'):
        if not line.strip() or line.startswith('#'):
            continue
        parts = line.split(None, 4)
        speaker = parts[0] if not parts[0].isdigit() else 'npc:' + parts[0]
        cast[speaker] = {'gender': parts[1], 'age': parts[2], 'pitch': parts[3],
                         'role': parts[4].strip() if len(parts) > 4 else ''}
    return cast


def instruct(entry):
    tags = ['male' if entry['gender'] == 'm' else 'female', AGES[entry['age']]]
    if PITCHES.get(entry['pitch']):
        tags.append(PITCHES[entry['pitch']])
    return ', '.join(tags)


def ref_text(speaker, entry):
    if speaker == 'narrator':
        return REF_TEXT['narrator']
    if entry['age'] == 'child':
        return REF_TEXT['child']
    if 'Gargoyle' in entry['role']:
        return REF_TEXT['gargoyle']
    return REF_TEXT['default']


def auth(key):
    # handed to curl on stdin, so the key shows up neither in the process list nor in error messages
    return 'header = "Authorization: Bearer %s"\n' % key


class VoiceError(Exception):
    pass


def generate(url, key, fields, out_path):
    args = ['curl', '-s', '-f', '-m', '600', '-K', '-', '-o', out_path]
    for k, v in fields:
        if k == 'ref_audio':
            args += ['-F', 'ref_audio=@' + v]
        else:
            args += ['--form-string', '%s=%s' % (k, v)]
    r = subprocess.run(args + [url + '/generate'], input=auth(key), text=True)
    if r.returncode:
        raise VoiceError('VoiceStudio request failed (curl exit %d)' % r.returncode)


def wait_for_server(url, key):
    while subprocess.run(['curl', '-s', '-f', '-m', '10', '-K', '-', '-o', os.devnull, url + '/health'],
                         input=auth(key), text=True).returncode:
        print('VoiceStudio not answering, waiting...', flush=True)
        time.sleep(60)


def pitch_of(path):
    import numpy as np
    with wave.open(path) as w:
        sr = w.getframerate()
        x = np.frombuffer(w.readframes(w.getnframes()), dtype=np.int16).astype(np.float32) / 32768
    frame, hop = int(sr * 0.04), int(sr * 0.01)
    f0s = []
    for i in range(0, len(x) - frame, hop):
        f = x[i:i + frame] * np.hanning(frame)
        if np.sqrt(np.mean(f ** 2)) < 0.02:
            continue
        ac = np.correlate(f, f, 'full')[frame - 1:]
        lo, hi = int(sr / 450), int(sr / 60)
        lag = lo + int(np.argmax(ac[lo:hi]))
        if ac[lag] > 0.3 * ac[0]:
            f0s.append(sr / lag)
    return float(np.median(f0s)) if f0s else 0.0


def pitch_ok(entry, f0):
    if entry['gender'] == 'f':
        return f0 >= (230 if entry['age'] == 'child' else 180)
    limit = {'child': 450, 'teen': 230}.get(entry['age'], 175)
    if entry['age'] not in ('child', 'teen'):
        limit = {'low': 125, 'vlow': 108}.get(entry['pitch'], limit)
    return 60 < f0 <= limit


def words(s):
    return set(re.findall(r'[a-zäöüß]+', s.lower()))


def transcribe(url, key, path, language):
    out = subprocess.run(['curl', '-s', '-m', '300', '-K', '-', '-F', 'file=@' + path,
                          '-F', 'model=whisper-1', '-F', 'language=' + ('de' if language == 'German' else ''),
                          url + '/v1/audio/transcriptions'], input=auth(key), capture_output=True, text=True).stdout
    m = re.search(r'"text"\s*:\s*"((?:[^"\\]|\\.)*)"', out)
    return m.group(1) if m else ''


def cmd_cast(voice_dir, only):
    url, key, language = settings(voice_dir)
    cast = read_cast(voice_dir)
    refs = os.path.join(voice_dir, 'refs')
    os.makedirs(refs, exist_ok=True)
    for speaker, entry in cast.items():
        name = speaker.replace(':', '_')
        if only and speaker not in only and name not in only:
            continue
        target = os.path.join(refs, name + '.wav')
        if os.path.exists(target) and not only:
            continue
        text = ref_text(speaker, entry)
        base = int(hashlib.sha1(speaker.encode()).hexdigest()[:6], 16)
        best = None
        for attempt in range(12):
            seed = base + attempt * 7919
            tmp = target + '.try.wav'
            generate(url, key, [('text', text), ('language', language), ('instruct', instruct(entry)),
                                ('seed', str(seed))], tmp)
            f0 = pitch_of(tmp)
            heard = transcribe(url, key, tmp, language)
            match = len(words(text) & words(heard)) / max(len(words(text)), 1)
            good = pitch_ok(entry, f0) and match >= 0.8
            score = (good, match)
            if best is None or score > best[0]:
                best = (score, f0, seed, match)
                os.replace(tmp, target)
            else:
                os.remove(tmp)
            if good:
                break
        with open(os.path.join(refs, name + '.txt'), 'w', encoding='utf-8') as fh:
            fh.write(text)
        (good, match), f0, seed, _ = best
        print('%-10s %-24s %-38s F0=%3.0f match=%.2f seed=%d %s' % (
            speaker, entry['role'][:24], instruct(entry), f0, match, seed, '' if good else 'CHECK'), flush=True)


# ---- speaking ---------------------------------------------------------------------------------

QUOTES = '"\u201e\u201c\u201d'
SPEECH_HINT = re.compile(r'\b(ich|mich|mir|mein\w*|wir|uns|unser\w*|Ihr|Euch|Euer|Eure\w*)\b')
NARRATION_HINT = re.compile(r'\b(du|dich|dir|dein\w*)\b', re.I)


SOUND_WORDS = re.compile(r'\b(rülps|hicks|hick|gähn|schnarch|hust|hüstel|seufz|schmatz|ächz|'
                         r'stöhn|grunz|kicher|schnief|würg|mu+h|miau|wau(?:wau)?|mäh|quiek|buu+h(?:[!.]* *buu+h)?|burp|hic|yawn|snore|sigh|cough)\b[!.?]*', re.I)
ENGLISH = set("the this these that those is are be not 'tis tis you your my me am what who too for of "
              "and it will need needs let some light have with day open shut closed better much "
              "can see again must there here".split())
GERMAN = set("der die das ist nicht ich du ihr und ein eine zu es wer mir mich sie wir den dem des auf "
             "mit so hat euch euer sein habe".split())


def drop_sound_words(text):
    text = re.sub(r'\*(?=\S)[^*]{1,25}(?<=\S)\*', ' ', text)  # *rülps* style stage directions
    return SOUND_WORDS.sub(' ', text)


def looks_english(text, language):
    if not language.lower().startswith(('german', 'de')):
        return False
    ws = re.findall(r"[a-zäöüß']+", text.lower())
    en = sum(w in ENGLISH for w in ws)
    return en >= 2 and en > 2 * sum(w in GERMAN for w in ws)


def write_silence(out_base):
    part_file = out_base + '.part.ogg'
    subprocess.run(['ffmpeg', '-v', 'error', '-y', '-f', 'lavfi', '-i', 'anullsrc=r=24000:cl=mono', '-t', '0.05',
                    '-c:a', 'libvorbis', part_file], check=True)
    os.replace(part_file, out_base + '.ogg')
    return out_base + '.ogg'


def bark_voice(voice_dir, speaker):
    entry = read_cast(voice_dir).get(speaker)
    if entry and entry['age'] == 'child':
        return speaker
    return 'default_f' if entry and entry['gender'] == 'f' else 'default_m'


def clean(text):
    text = text.replace('@', '"').replace('^', '').replace('*', ' ').replace('~', ' ')
    return re.sub(r'\s+', ' ', text).strip()


def segments(text, bark=False):
    """[(is_speech, text)] in order."""
    text = clean(text)
    if bark:
        return [(True, text.strip(QUOTES + ' '))]
    count = sum(text.count(q) for q in QUOTES)
    if count == 0:
        speech = bool(SPEECH_HINT.search(text)) and not NARRATION_HINT.search(text)
        return [(speech, text)]
    parts = re.split('[' + QUOTES + ']', text)
    # An odd number of quotes: either the speech goes on in the next line (starts with a
    # quote) or it started in the previous one (ends with a closing quote).
    speech = count % 2 == 1 and not text.startswith(tuple(QUOTES))
    out = []
    for i, part in enumerate(parts):
        if i > 0:
            speech = not speech
        part = part.strip()
        if re.search(r'\w', part):
            out.append((speech, part))
    return out


def voice_for(voice_dir, speaker):
    if os.path.basename(voice_dir) == 'bark':
        voice_dir = os.path.dirname(voice_dir)
    refs = os.path.join(voice_dir, 'refs')
    for name in (speaker.replace(':', '_'), 'default_m'):
        wav = os.path.join(refs, name + '.wav')
        if os.path.exists(wav):
            return wav, open(os.path.join(refs, name + '.txt'), encoding='utf-8').read().strip()
    raise SystemExit('no reference voice for ' + speaker + ' (run: u7voice.py cast ' + voice_dir + ')')


def heard_ok(url, key, language, text, path):
    want = words(text)
    return len(want & words(transcribe(url, key, path, language))) / max(len(want), 1) >= 0.75


def make_segment(url, key, language, text, ref, rtext, path):
    """Short lines sometimes come out clipped ("Lebt wohl, Avatar!" -> "Lebt wohl."): those are
    checked with a transcription and made again with another seed."""
    tries = 4 if len(text.split()) <= 8 else 1
    for seed in range(1, tries + 1):
        generate(url, key, [('text', text), ('language', language), ('ref_audio', ref),
                            ('ref_text', rtext), ('seed', str(seed))], path)
        if tries == 1 or heard_ok(url, key, language, text, path):
            return True
    return False


def short_clip_ok(voice_dir, speaker, text, clip):
    """For prewarm: check an existing clip of a short line."""
    if len(clean(text).split()) > 8:
        return True
    url, key, language = settings(voice_dir)
    with tempfile.TemporaryDirectory() as tmp:
        wav = os.path.join(tmp, 'c.wav')
        subprocess.run(['ffmpeg', '-v', 'error', '-i', clip, wav], check=True)
        return heard_ok(url, key, language, ' '.join(p for _, p in segments(text)), wav)


def make_clip(voice_dir, speaker, text, out_base):
    url, key, language = settings(voice_dir)
    bark = speaker.endswith('|bark')
    speaker = speaker.split('|')[0]
    text = drop_sound_words(text)
    if not re.search(r'\w', text) or looks_english(text, language):
        return write_silence(out_base)
    if bark and os.path.basename(os.path.dirname(out_base)) != 'bark':
        # one clip per voice, shared by every NPC with that voice
        voice = bark_voice(voice_dir, speaker)
        shared_dir = os.path.join(voice_dir, 'bark')
        os.makedirs(shared_dir, exist_ok=True)
        shared = os.path.join(shared_dir, clip_key(voice + '|bark', text))
        if not os.path.exists(shared + '.ogg'):
            make_clip(shared_dir, voice + '|bark', text, shared)
        if os.path.exists(out_base + '.ogg'):
            os.remove(out_base + '.ogg')
        os.link(shared + '.ogg', out_base + '.ogg')
        return out_base + '.ogg'
    parts = segments(text, bark)
    if not parts:
        return write_silence(out_base)
    pieces = []
    with tempfile.TemporaryDirectory() as tmp:
        for i, (speech, part) in enumerate(parts):
            ref, rtext = voice_for(voice_dir, speaker if speech else 'narrator')
            path = os.path.join(tmp, '%03d.wav' % i)
            make_segment(url, key, language, part, ref, rtext, path)
            pieces.append(path)
        listing = os.path.join(tmp, 'list.txt')
        gap = os.path.join(tmp, 'gap.wav')
        subprocess.run(['ffmpeg', '-v', 'error', '-f', 'lavfi', '-i', 'anullsrc=r=24000:cl=mono', '-t', '0.3', gap],
                       check=True)
        with open(listing, 'w') as fh:
            for i, p in enumerate(pieces):
                if i:
                    fh.write("file '%s'\n" % gap)
                fh.write("file '%s'\n" % p)
        part_file = out_base + '.part.ogg'
        subprocess.run(['ffmpeg', '-v', 'error', '-y', '-f', 'concat', '-safe', '0', '-i', listing,
                        '-ar', '24000', '-ac', '1', '-c:a', 'libvorbis', '-q:a', '4', part_file], check=True)
        os.replace(part_file, out_base + '.ogg')
    return out_base + '.ogg'


def clip_key(speaker, text):
    """Same key as U7Voice.cpp (FNV-1a 64 of speaker + newline + text)."""
    h = 1469598103934665603
    for c in (speaker + '\n' + text).encode('utf-8'):
        h = ((h ^ c) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return '%016x' % h


LUA_LITERAL = re.compile(r'"((?:[^"\\\n]|\\.)*)"')
CALL = re.compile(r'\badd_dialogue\(\s*("(?:[^"\\\n]|\\.)*")\s*\)')


def lua_unescape(s):
    return re.sub(r'\\(.)', lambda m: {'n': '\n', 't': '\t', 'r': '\r'}.get(m.group(1), m.group(1)), s)


def capitalize_marks(s):
    """As ApplyCapitalizeMarks in U7LuaFuncs.cpp."""
    out, upper = [], False
    for ch in s:
        if ch == '^':
            upper = True
        elif ch == '@':
            out.append('"')
        elif upper and ch.isascii() and ch.isalpha():
            out.append(ch.upper())
            upper = False
        else:
            out.append(ch)
    return ''.join(out)


def cmd_prewarm(voice_dir, scripts_dir, only, recheck=False):
    jobs = []
    for fn in sorted(os.listdir(scripts_dir)):
        m = re.match(r'npc_.+_(\d{4})\.lua$', fn)
        if not m or int(m.group(1)) >= 300 or (only and str(int(m.group(1))) not in only):
            continue
        speaker = 'npc:%d' % int(m.group(1))
        src = open(os.path.join(scripts_dir, fn), encoding='utf-8', errors='replace').read()
        for call in CALL.finditer(src):
            line_start = src.rfind('\n', 0, call.start()) + 1
            if src[line_start:call.start()].lstrip().startswith('--'):
                continue  # commented out
            text = capitalize_marks(lua_unescape(call.group(1)[1:-1]))
            if re.search(r'\w', text):
                jobs.append((int(m.group(1)), speaker, text))
    jobs.sort(key=lambda j: j[0])
    done = made = 0
    for _, speaker, text in jobs:
        base = os.path.join(voice_dir, clip_key(speaker, text))
        if os.path.exists(base + '.ogg'):
            if not (recheck and not short_clip_ok(voice_dir, speaker, text, base + '.ogg')):
                done += 1
                continue
            print('remaking:', speaker, text[:60], flush=True)
        for attempt in range(2):
            try:
                make_clip(voice_dir, speaker, text, base)
                made += 1
                break
            except (VoiceError, subprocess.CalledProcessError) as e:
                print('failed:', speaker, text[:60], '-', e, flush=True)
                # a dead or restarting server should not turn every remaining line into a failure
                wait_for_server(*settings(voice_dir)[:2])
        if made % 50 == 0:
            print('%d made, %d already there, %d lines in all' % (made, done, len(jobs)), flush=True)
    print('finished: %d made, %d already there, %d lines in all' % (made, done, len(jobs)), flush=True)


BARK_CALL = re.compile(r'\bbark\w*\([^"\n]*?("(?:[^"\\\n]|\\.)*")')
TABLE_LINE = re.compile(r'^\s*("(?:[^"\\\n]|\\.)*")\s*,?\s*(--.*)?$', re.M)


def whole_bark(text):
    """As IsWholeBark in MainState.cpp."""
    t = text.lstrip(' \t"\'.')
    if not t or t[0].islower():
        return False
    return len(re.findall(r'\w+', t)) > 1 or bool(re.search('[!?]', t))


def cmd_prewarm_barks(voice_dir, scripts_dir):
    texts = set()
    for fn in sorted(os.listdir(scripts_dir)):
        if not fn.endswith('.lua'):
            continue
        src = open(os.path.join(scripts_dir, fn), encoding='utf-8', errors='replace').read()
        found = [m.group(1) for m in BARK_CALL.finditer(src)]
        if fn.startswith('activity_'):
            found += [m.group(1) for m in TABLE_LINE.finditer(src)]
        for lit in found:
            text = capitalize_marks(lua_unescape(lit[1:-1]))
            if '_' in text or '%' in text or not whole_bark(text):
                continue
            texts.add(text)
    shared_dir = os.path.join(voice_dir, 'bark')
    os.makedirs(shared_dir, exist_ok=True)
    made = done = 0
    for text in sorted(texts):
        for voice in ('default_m', 'default_f'):
            base = os.path.join(shared_dir, clip_key(voice + '|bark', text))
            if os.path.exists(base + '.ogg'):
                done += 1
                continue
            try:
                make_clip(shared_dir, voice + '|bark', text, base)
                made += 1
            except (VoiceError, subprocess.CalledProcessError) as e:
                print('failed:', voice, text[:60], '-', e, flush=True)
                wait_for_server(*settings(voice_dir)[:2])
        print('%d made, %d already there, %d barks in all' % (made, done, len(texts)), flush=True)
    print('finished: %d made, %d already there, %d barks in all' % (made, done, len(texts)), flush=True)


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    mode = sys.argv[1]
    if mode == 'cast':
        cmd_cast(sys.argv[2], set(sys.argv[3:]))
    elif mode == 'speak':
        out_base, speaker, text_file = sys.argv[2:5]
        make_clip(os.path.dirname(out_base), speaker, open(text_file, encoding='utf-8').read(), out_base)
    elif mode == 'prewarm':
        args = [a for a in sys.argv[4:] if a != '--recheck-short']
        cmd_prewarm(sys.argv[2], sys.argv[3], set(args), '--recheck-short' in sys.argv)
    elif mode == 'prewarm-barks':
        cmd_prewarm_barks(sys.argv[2], sys.argv[3])
    elif mode == 'say':
        voice_dir, speaker, text = sys.argv[2:5]
        print(make_clip(voice_dir, speaker, text, os.path.join(voice_dir, clip_key(speaker, text))))
    else:
        sys.exit(__doc__)


if __name__ == '__main__':
    main()
