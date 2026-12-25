#!/usr/bin/env python3
"""Puts stills from a run side by side in one image, labelled with their times.

    contact_sheet.py <shots dir> [--from S] [--to S] [--step N] [--crop L,T,R,B] [--out FILE]

--crop takes fractions of the frame (0.25,0.1,0.75,0.6 keeps the middle-top part).
Writes <shots dir>/sheet.jpg unless --out is given. Needs Pillow.
"""
import argparse
import glob
import os

from PIL import Image, ImageDraw

ap = argparse.ArgumentParser()
ap.add_argument("dir")
ap.add_argument("--from", dest="start", type=float, default=0.0)
ap.add_argument("--to", dest="end", type=float, default=1e9)
ap.add_argument("--step", type=int, default=1, help="use every Nth still")
ap.add_argument("--max", type=int, default=24)
ap.add_argument("--crop", default="")
ap.add_argument("--out", default="")
args = ap.parse_args()

shots = []
for path in sorted(glob.glob(os.path.join(args.dir, "*.png"))):
    try:
        t = float(os.path.basename(path)[:-4])
    except ValueError:
        continue
    if args.start <= t <= args.end:
        shots.append((t, path))
shots = shots[:: args.step][: args.max]
if not shots:
    raise SystemExit("no stills in range")

w, h = 480, 270
cols = 4
rows = -(-len(shots) // cols)
sheet = Image.new("RGB", (w * cols, h * rows))
draw = ImageDraw.Draw(sheet)
for i, (t, path) in enumerate(shots):
    im = Image.open(path).convert("RGB")
    if args.crop:
        l, tp, r, b = (float(v) for v in args.crop.split(","))
        W, H = im.size
        im = im.crop((int(W * l), int(H * tp), int(W * r), int(H * b)))
    x, y = (i % cols) * w, (i // cols) * h
    sheet.paste(im.resize((w, h)), (x, y))
    draw.text((x + 4, y + 4), f"{t:.1f}", fill="yellow")
out = args.out or os.path.join(args.dir, "sheet.jpg")
sheet.save(out, quality=88)
print(out)
