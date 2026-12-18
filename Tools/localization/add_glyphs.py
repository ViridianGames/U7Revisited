#!/usr/bin/env python3
"""Add German glyphs (äöüÄÖÜß é) to pixel TTF fonts that only cover ASCII.

The new glyphs are built from the existing base letters plus "pixel" dots sized
like the font's own period, so they match the pixel grid of the font.
Usage: add_glyphs.py in.ttf out.ttf
The fonts are CC BY-SA (ChevyRay); derived fonts keep that license.
"""
import sys

from fontTools.pens.recordingPen import DecomposingRecordingPen
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.ttLib import TTFont

DIERESIS = {'ä': 'a', 'ö': 'o', 'ü': 'u', 'Ä': 'A', 'Ö': 'O', 'Ü': 'U'}


def bounds(font, name):
    g = font['glyf'][name]
    g.recalcBounds(font['glyf'])
    return g.xMin, g.yMin, g.xMax, g.yMax


def rect(pen, x, y, w, h):
    pen.moveTo((x, y))
    pen.lineTo((x, y + h))
    pen.lineTo((x + w, y + h))
    pen.lineTo((x + w, y))
    pen.closePath()


def base_pen(font, name, dx=0):
    rec = DecomposingRecordingPen(font.getGlyphSet())
    font.getGlyphSet()[name].draw(rec)
    pen = TTGlyphPen(font.getGlyphSet())
    for op, args in rec.value:
        args = tuple((x + dx, y) for x, y in args) if op != 'closePath' and op != 'endPath' else args
        getattr(pen, op)(*args)
    return pen


def add(font, ch, pen, advance):
    name = 'uni%04X' % ord(ch)
    glyph = pen.glyph()
    font['glyf'][name] = glyph
    order = font.getGlyphOrder()
    if name not in order:
        order.append(name)
        font.setGlyphOrder(order)
    font['hmtx'][name] = (advance, glyph.xMin if hasattr(glyph, 'xMin') else 0)
    for table in font['cmap'].tables:
        if table.isUnicode():
            table.cmap[ord(ch)] = name


def main(src, dst):
    font = TTFont(src)
    cmap = font.getBestCmap()
    gname = lambda c: cmap.get(ord(c))
    px0, py0, px1, py1 = bounds(font, gname('.'))
    dot_w, dot_h = px1 - px0, py1 - py0
    for ch, base in DIERESIS.items():
        if ord(ch) in cmap or not gname(base):
            continue
        bn = gname(base)
        x0, y0, x1, y1 = bounds(font, bn)
        width = x1 - x0
        if width >= 4 * dot_w:
            left, right = x0 + dot_w, x1 - 2 * dot_w
        else:
            left, right = x0, x1 - dot_w
        y = y1 + dot_h  # one pixel gap above the letter
        pen = base_pen(font, bn)
        rect(pen, left, y, dot_w, dot_h)
        rect(pen, right, y, dot_w, dot_h)
        add(font, ch, pen, font['hmtx'][bn][0])
    # é = e + two-pixel acute accent
    if ord('é') not in cmap and gname('e'):
        bn = gname('e')
        x0, y0, x1, y1 = bounds(font, bn)
        cx = (x0 + x1) // 2
        pen = base_pen(font, bn)
        rect(pen, cx, y1 + dot_h, dot_w, dot_h)
        rect(pen, cx + dot_w, y1 + 2 * dot_h, dot_w, dot_h)
        add(font, 'é', pen, font['hmtx'][bn][0])
    # ß drawn as "ss" (accepted German spelling variant), keeps the pixel style
    if ord('ß') not in cmap and gname('s'):
        bn = gname('s')
        adv = font['hmtx'][bn][0]
        pen = base_pen(font, bn)
        rec = DecomposingRecordingPen(font.getGlyphSet())
        font.getGlyphSet()[bn].draw(rec)
        for op, args in rec.value:
            if op in ('closePath', 'endPath'):
                getattr(pen, op)()
            else:
                getattr(pen, op)(*[(x + adv, y) for x, y in args])
        add(font, 'ß', pen, 2 * adv)
    # German low quote „ -> reuse the ASCII double quote glyph shape at baseline
    font.save(dst)


if __name__ == '__main__':
    main(sys.argv[1], sys.argv[2])
