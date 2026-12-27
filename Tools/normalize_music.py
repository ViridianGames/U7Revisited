#!/usr/bin/env python3
"""Bring Ultima VII's music tracks to the same loudness.

The original tracks differ by more than 30 dB: the observatory's music (33) can
barely be heard next to the castle's (23). This measures each one the way
broadcasters do (ITU-R BS.1770, in LUFS) and writes it back louder or quieter.

    python3 Tools/normalize_music.py            only list what would change
    python3 Tools/normalize_music.py --write    change the files

Tracks already close to the target are left alone, so running it again does
nothing. Saving an Ogg file loses a little quality each time: to try another
target, get the original files back from git first.

Needs numpy and libsndfile (Linux: libsndfile1).
"""
import argparse
import ctypes
import os
import sys

import numpy as np

MUSIC = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "Redist", "Audio", "Music")

TARGET = -23.0      # LUFS: about where the louder original tracks already are
CLOSE_ENOUGH = 2.0  # dB
PEAK_LIMIT = -1.0   # dB: never raise a track so far that it distorts

# Not background music, so they keep their own level: 4-8 are rain, wind and
# birdsong, 41 and 55-59 are played by the music box and instruments in the world.
LEAVE = {4, 5, 6, 7, 8, 41, 55, 56, 57, 58, 59}
TRACKS = ["%02dbg.ogg" % n for n in range(60) if n not in LEAVE]
TRACKS += ["end01bg.ogg", "end02bg.ogg", "endcr01.ogg", "endcr02.ogg"]

SFM_READ, SFM_WRITE = 0x10, 0x20
OGG_VORBIS = 0x200000 | 0x0060
SFC_SET_VBR_ENCODING_QUALITY = 0x1300
QUALITY = 0.5
BLOCK = 4096        # libsndfile can crash on one huge Vorbis write


class Info(ctypes.Structure):
    _fields_ = [("frames", ctypes.c_int64), ("rate", ctypes.c_int), ("channels", ctypes.c_int),
                ("format", ctypes.c_int), ("sections", ctypes.c_int), ("seekable", ctypes.c_int)]


sf = ctypes.CDLL("libsndfile.so.1")
sf.sf_open.restype = ctypes.c_void_p
sf.sf_open.argtypes = [ctypes.c_char_p, ctypes.c_int, ctypes.POINTER(Info)]
for name in ("sf_readf_float", "sf_writef_float"):
    getattr(sf, name).restype = ctypes.c_int64
    getattr(sf, name).argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int64]
sf.sf_command.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_void_p, ctypes.c_int]
sf.sf_close.argtypes = [ctypes.c_void_p]
sf.sf_get_string.restype = ctypes.c_char_p
sf.sf_get_string.argtypes = [ctypes.c_void_p, ctypes.c_int]
sf.sf_set_string.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_char_p]
# The labels in a file: title, copyright, artist, comment, date, album, license,
# track number and genre.
LABELS = (0x01, 0x02, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x10)


def read(path):
    info = Info()
    f = sf.sf_open(path.encode(), SFM_READ, ctypes.byref(info))
    if not f:
        raise OSError("can't read " + path)
    blocks = []
    while True:
        block = np.zeros((65536, info.channels), np.float32)
        count = sf.sf_readf_float(f, block.ctypes.data, len(block))
        if count <= 0:
            break
        blocks.append(block[:count])
    sf.sf_close(f)
    return np.concatenate(blocks), info.rate


def read_labels(path):
    f = sf.sf_open(path.encode(), SFM_READ, ctypes.byref(Info()))
    labels = {label: sf.sf_get_string(f, label) for label in LABELS}
    sf.sf_close(f)
    return {label: text for label, text in labels.items() if text}


def write(path, sound, rate, labels):
    info = Info(0, rate, sound.shape[1], OGG_VORBIS, 0, 0)
    f = sf.sf_open(path.encode(), SFM_WRITE, ctypes.byref(info))
    if not f:
        raise OSError("can't write " + path)
    quality = ctypes.c_double(QUALITY)
    sf.sf_command(f, SFC_SET_VBR_ENCODING_QUALITY, ctypes.byref(quality), ctypes.sizeof(quality))
    for label, text in labels.items():
        sf.sf_set_string(f, label, text)
    for start in range(0, len(sound), BLOCK):
        block = np.ascontiguousarray(sound[start:start + BLOCK], dtype=np.float32)
        if sf.sf_writef_float(f, block.ctypes.data, len(block)) != len(block):
            raise OSError("write failed: " + path)
    sf.sf_close(f)


def hearing_curve(freq, rate):
    """BS.1770's two filters, which count each pitch about as loud as we hear it."""
    def biquad(b, a):
        z = np.exp(-2j * np.pi * freq / rate)
        return (b[0] + b[1] * z + b[2] * z * z) / (a[0] + a[1] * z + a[2] * z * z)

    gain, q, corner = 3.999843853973347, 0.7071752369554196, 1681.974450955533
    k = np.tan(np.pi * corner / rate)
    vh = 10 ** (gain / 20)
    vb = vh ** 0.4996667741545416
    a0 = 1 + k / q + k * k
    shelf = biquad([(vh + vb * k / q + k * k) / a0, 2 * (k * k - vh) / a0, (vh - vb * k / q + k * k) / a0],
                   [1, 2 * (k * k - 1) / a0, (1 - k / q + k * k) / a0])
    q, corner = 0.5003270373238773, 38.13547087602444
    k = np.tan(np.pi * corner / rate)
    a0 = 1 + k / q + k * k
    return shelf * biquad([1, -2, 1], [1, 2 * (k * k - 1) / a0, (1 - k / q + k * k) / a0])


def loudness(sound, rate):
    n = len(sound)
    size = n + rate
    spectrum = np.fft.rfft(sound, size, axis=0)
    heard = np.fft.irfft(spectrum * hearing_curve(np.fft.rfftfreq(size, 1 / rate), rate)[:, None], size, axis=0)[:n]
    # Power of overlapping 0.4 s windows, leaving out silence and then the
    # passages far quieter than the rest.
    total = np.concatenate([[0], np.cumsum((heard ** 2).sum(1))])
    window = int(0.4 * rate)
    starts = np.arange(0, max(1, n - window), window // 4)
    power = (total[np.minimum(starts + window, n)] - total[starts]) / window
    level = -0.691 + 10 * np.log10(power + 1e-12)
    audible = power[level > -70]
    if len(audible) == 0:
        return None
    gate = -0.691 + 10 * np.log10(audible.mean()) - 10
    return -0.691 + 10 * np.log10(power[(level > -70) & (level > gate)].mean())


def main():
    parser = argparse.ArgumentParser(description="Bring the music tracks to the same loudness.")
    parser.add_argument("--write", action="store_true", help="change the files (otherwise only list them)")
    parser.add_argument("--music", default=MUSIC, help="folder with the tracks")
    args = parser.parse_args()

    for name in TRACKS:
        path = os.path.join(args.music, name)
        if not os.path.exists(path):
            continue
        sound, rate = read(path)
        before = loudness(sound, rate)
        if before is None:
            continue
        peak = 20 * np.log10(np.abs(sound).max())
        change = min(TARGET - before, PEAK_LIMIT - peak) if before < TARGET else TARGET - before
        if abs(change) < CLOSE_ENOUGH:
            print("%-12s %6.1f LUFS  left alone" % (name, before))
            continue
        if not args.write:
            print("%-12s %6.1f LUFS  %+5.1f dB" % (name, before, change))
            continue

        # Write a copy and read it back before replacing the track.
        copy = path + ".new"
        labels = read_labels(path)
        write(copy, sound * 10 ** (change / 20), rate, labels)
        result, result_rate = read(copy)
        if result.shape != sound.shape or result_rate != rate:
            os.remove(copy)
            sys.exit(name + ": the new file came out a different length; nothing more was changed")
        if read_labels(copy) != labels:
            os.remove(copy)
            sys.exit(name + ": the new file lost its labels; nothing more was changed")
        os.replace(copy, path)
        print("%-12s %6.1f -> %6.1f LUFS  %+5.1f dB" % (name, before, loudness(result, rate), change))


if __name__ == "__main__":
    main()
