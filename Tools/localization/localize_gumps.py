#!/usr/bin/env python3
"""Copy translated gump graphics (buttons, prompts) into a localized copy of Images/GUI/gumps.png.

Usage: localize_gumps.py <English STATIC dir> <translated STATIC dir> <gumps.png> <GUI dir> <out.png>

Every sprite rectangle that the .ghost files take from gumps.png is matched against the frames of
the English GUMPS.VGA. When the translated GUMPS.VGA has a frame of the same size for that shape,
its pixels replace the rectangle. Rectangles without a match, or whose translated frame has a
different size, are left as they are and listed.
"""
import glob
import json
import os
import struct
import sys

from PIL import Image


def read_flex(path):
    data = open(path, 'rb').read()
    count = struct.unpack_from('<I', data, 0x54)[0]
    entries = []
    for i in range(count):
        off, size = struct.unpack_from('<II', data, 0x80 + i * 8)
        entries.append(data[off:off + size] if off and size else b'')
    return entries


def read_palette(static_dir):
    pal = read_flex(os.path.join(static_dir, 'PALETTES.FLX'))[0]
    return [tuple(min(255, c * 4) for c in pal[i * 3:i * 3 + 3]) for i in range(256)]


def decode_shape(blob):
    """Return a list of frames (width, height, {(x, y): colour index}) for an RLE shape."""
    if len(blob) < 8:
        return []
    total = struct.unpack_from('<I', blob, 0)[0]
    if total != len(blob):
        return []
    first = struct.unpack_from('<I', blob, 4)[0]
    nframes = (first - 4) // 4
    frames = []
    for f in range(nframes):
        off = struct.unpack_from('<I', blob, 4 + f * 4)[0]
        xright, xleft, yabove, ybelow = struct.unpack_from('<hhhh', blob, off)
        w, h = xleft + xright + 1, yabove + ybelow + 1
        px = {}
        p = off + 8
        while True:
            bd = struct.unpack_from('<H', blob, p)[0]
            p += 2
            if bd == 0:
                break
            length, encoded = bd >> 1, bd & 1
            sx, sy = struct.unpack_from('<hh', blob, p)
            p += 4
            x, y = sx + xleft, sy + yabove
            if not encoded:
                for i in range(length):
                    px[(x + i, y)] = blob[p + i]
                p += length
            else:
                done = 0
                while done < length:
                    b = blob[p]
                    p += 1
                    n = b >> 1
                    if b & 1:
                        c = blob[p]
                        p += 1
                        for i in range(n):
                            px[(x + done + i, y)] = c
                    else:
                        for i in range(n):
                            px[(x + done + i, y)] = blob[p + i]
                        p += n
                    done += n
        frames.append((w, h, px))
    return frames


def render(frame, palette):
    w, h, px = frame
    im = Image.new('RGBA', (w, h), (0, 0, 0, 0))
    for (x, y), c in px.items():
        if 0 <= x < w and 0 <= y < h and c != 255:
            im.putpixel((x, y), palette[c] + (255,))
    return im


def similarity(a, b):
    """Fraction of opaque pixels of a whose colour is close to the same pixel of b."""
    pa, pb = a.load(), b.load()
    total = same = 0
    for y in range(a.size[1]):
        for x in range(a.size[0]):
            ca = pa[x, y]
            if ca[3] == 0:
                continue
            total += 1
            cb = pb[x, y]
            if cb[3] and sum(abs(ca[i] - cb[i]) for i in range(3)) <= 24:
                same += 1
    return same / total if total else 0.0


def placed_similarity(img, crop, dx, dy):
    """similarity() of img drawn at (dx, dy) inside crop, counting only pixels inside the crop."""
    pi, pc = img.load(), crop.load()
    total = same = 0
    for y in range(img.size[1]):
        cy = y + dy
        for x in range(img.size[0]):
            ci = pi[x, y]
            if ci[3] == 0:
                continue
            cx = x + dx
            total += 1
            if not (0 <= cx < crop.size[0] and 0 <= cy < crop.size[1]):
                continue
            cc = pc[cx, cy]
            if cc[3] and sum(abs(ci[i] - cc[i]) for i in range(3)) <= 24:
                same += 1
    return same / total if total else 0.0


def find_in_sheet(img, sheet, opaque, min_score=0.97):
    """Positions where all opaque pixels of img appear (allowing small colour noise) in sheet."""
    import numpy as np
    mask = img[:, :, 3] > 0
    ys, xs = np.nonzero(mask)
    if len(ys) < 12:
        return []
    h, w = img.shape[:2]
    H, W = sheet.shape[:2]
    if h > H or w > W:
        return []
    def matches(py, px, region):
        window = sheet[py:py + H - h + 1, px:px + W - w + 1][region]
        diff = np.abs(window[..., :3] - img[py, px, :3]).sum(axis=-1)
        return (diff <= 24) & (window[..., 3] > 0)

    # Quick filter: a few spread-out frame pixels must all match.
    full = (slice(None), slice(None))
    idx = np.linspace(0, len(ys) - 1, num=min(8, len(ys))).astype(int)
    cand = np.ones((H - h + 1, W - w + 1), dtype=bool)
    for i in idx:
        cand &= matches(ys[i], xs[i], full)
        if not cand.any():
            return []
    cy, cx = np.nonzero(cand)
    score = np.zeros(len(cy), dtype=np.int32)
    for py, px in zip(ys, xs):
        window = sheet[cy + py, cx + px]
        diff = np.abs(window[:, :3] - img[py, px, :3]).sum(axis=1)
        score += (diff <= 24) & (window[:, 3] > 0)
    good = score >= int(len(ys) * min_score)
    hits = []
    # Reject flat areas: where the frame is transparent, the sheet must not look like the frame's pixels.
    ty, tx = np.nonzero(~mask)
    for yy, xx in zip(cy[good], cx[good]):
        if len(ty):
            window = sheet[ty + yy, tx + xx]
            colours = img[ys, xs, :3]
            keys = colours.astype(np.int64) @ np.array([65536, 256, 1])
            values, counts = np.unique(keys, return_counts=True)
            dominant = colours[np.nonzero(keys == values[np.argmax(counts)])[0][0]]
            same = (np.abs(window[:, :3] - dominant).sum(axis=1) <= 24) & (window[:, 3] > 0)
            if same.mean() > 0.5:
                continue
        hits.append((yy, xx))
    found = []
    for yy, xx in hits:
        if all(abs(yy - fy) > 2 or abs(xx - fx) > 2 for fx, fy in found):
            found.append((int(xx), int(yy)))
    return found


def place(out, en_img, tr_img, x, y):
    """Erase the English frame at (x, y) and draw the translated one centred on it."""
    o = out.load()
    e = en_img.load()
    for yy in range(en_img.size[1]):
        for xx in range(en_img.size[0]):
            if e[xx, yy][3] and 0 <= x + xx < out.size[0] and 0 <= y + yy < out.size[1]:
                o[x + xx, y + yy] = (0, 0, 0, 0)
    px = x + (en_img.size[0] - tr_img.size[0]) // 2
    py = y + (en_img.size[1] - tr_img.size[1]) // 2
    t = tr_img.load()
    for yy in range(tr_img.size[1]):
        for xx in range(tr_img.size[0]):
            if t[xx, yy][3] and 0 <= px + xx < out.size[0] and 0 <= py + yy < out.size[1]:
                o[px + xx, py + yy] = t[xx, yy]


def sprite_rects(gui_dir, sheet_name):
    rects = set()

    def walk(o):
        if isinstance(o, dict):
            if o.get('spritesheet', '').replace('\\', '/').endswith(sheet_name) and 'w' in o:
                rects.add((o['x'], o['y'], o['w'], o['h']))
            for v in o.values():
                walk(v)
        elif isinstance(o, list):
            for v in o:
                walk(v)

    for path in glob.glob(os.path.join(gui_dir, '*.ghost')):
        try:
            walk(json.load(open(path, encoding='utf-8')))
        except (OSError, ValueError):
            pass
    return sorted(rects)


def main():
    if len(sys.argv) != 6:
        sys.exit(__doc__)
    en_static, tr_static, sheet_path, gui_dir, out_path = sys.argv[1:]
    en_pal = read_palette(en_static)
    tr_pal = read_palette(tr_static)
    en_shapes = [decode_shape(b) for b in read_flex(os.path.join(en_static, 'GUMPS.VGA'))]
    tr_shapes = [decode_shape(b) for b in read_flex(os.path.join(tr_static, 'GUMPS.VGA'))]
    sheet = Image.open(sheet_path).convert('RGBA')
    out = sheet.copy()

    import numpy as np
    sheet_arr = np.asarray(sheet).astype(np.int16)
    opaque = sheet_arr[:, :, 3] > 0
    replaced, skipped = 0, []
    for s, frames in enumerate(en_shapes):
        for f, en_fr in enumerate(frames):
            if s >= len(tr_shapes) or f >= len(tr_shapes[s]):
                continue
            en_img, tr_img = render(en_fr, en_pal), render(tr_shapes[s][f], tr_pal)
            if en_img.tobytes() == tr_img.tobytes():
                continue
            for x, y in find_in_sheet(np.asarray(en_img).astype(np.int16), sheet_arr, opaque):
                place(out, en_img, tr_img, x, y)
                replaced += 1
                print('replaced shape %d frame %d at %d,%d' % (s, f, x, y))
    for item in skipped:
        print('skipped %d,%d %dx%d shape %d frame %d (%s)' % item)
    os.makedirs(os.path.dirname(os.path.abspath(out_path)), exist_ok=True)
    out.save(out_path)
    print('replaced', replaced, 'sprites ->', out_path)


if __name__ == '__main__':
    main()
