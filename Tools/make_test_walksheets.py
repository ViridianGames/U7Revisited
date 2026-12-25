#!/usr/bin/env python3
"""Make stand-in character sheets from the original game's NPC shapes.

A character sheet is one PNG per character holding every animation it draws
upright; replacing that one file replaces the character. Until the
replacement models arrive, this makes them from the SHAPES.VGA frames: one
per character type ("sage", "noble", ...) and humanoid monster ("headless",
"troll", ...), shared by every NPC or monster of that shape through
Types/types.txt, plus the Avatar.

Sheet layout (what LoadCharacterSheet in the engine expects):
  8 rows, top to bottom: S, SE, E, NE, N, NW, W, SW (camera-relative).
  Square cells, all one size, the animations side by side as column strips:
    walk 4 (stand, step right, stand, step left), ready 1, attack1h 4,
    attack2h 4, shoot 2, cast 1, kneel 1, sit 1, up 1, out 1  = 20 columns.
  The bottom of every cell is the ground line.
  Art with other frame counts can say so in <sheet>.txt beside the PNG, one
  "<animation> <frames>" per line in column order.

Beside each sheet, <sheet>.hot records, for every cell made from an original
frame, that frame and where its hotspot landed, so the engine can put a held
weapon in the hand (WIHH.DAT offsets are relative to the hotspot):
  <column> <row> <frame> <mirrored 0/1> <hotspot x> <hotspot y> <turn> <scale>
in sheet-cell pixels from the cell's top-left; turn is the degrees the art was
rotated, anticlockwise on screen.

The original art has only north and south facings; the engine mirrors them
for the other directions. The rows here copy that mapping
(FillActionAllDirs in NpcAnimation.cpp) so a sheet shows what the game
already draws, only upright:
  NE, E = north block      NW, N = north block mirrored
  SW, W = south block      SE, S = south block mirrored

Every sheet uses the same pixel scale, so NPCs keep their sizes relative to
one another (Spark stays smaller than the adults); the engine draws them at
kSheetPixelsPerTile (U7Object.cpp), which is tuned for the default --scale 4.

Usage:
  python3 Tools/make_test_walksheets.py --data Redist/Data/U7/STATIC \\
      --out Redist/Images/WalkSheets
      (every character type into Types/ with Types/types.txt, and the Avatar)
  python3 Tools/make_test_walksheets.py ... --npc 12
      (a sheet for one NPC by name, which the engine prefers over its type)
"""

import argparse
import math
import os
import struct
import sys

from PIL import Image

WALK_POSES = [0, 1, 0, 2]  # stand, step right, stand, step left

# The other actions: sheet suffix -> pose nibbles per column, matching the
# engine's clips (PosesForAction in NpcAnimation.cpp). The engine loads these
# as Images/WalkSheets/<stem>_<suffix>.png. Sleep is left out: a sleeping or
# downed NPC is drawn lying flat on the ground, not as a billboard. Stand is
# left out too: without a stand sheet the walk sheet's first column is used.
ACTIONS = {
    "ready": [3],
    "attack1h": [3, 4, 5, 6],
    "attack2h": [3, 7, 8, 9],
    "shoot": [3, 11],
    "cast": [11],
    "kneel": [12],
    "sit": [10],
    "up": [14],
    "out": [15],
}

# Turn (degrees clockwise, unmirrored frame) that stands a pose up, for the
# north-facing and south-facing blocks. Walking and most poses lean like a
# standing figure and take 45. U7's oblique view folds height and depth
# together, so poses with depth lean differently: a figure sitting facing
# north has its thighs pointing into the screen and is drawn nearly flat
# (66 stands it up; 90 tips it over the other way), one facing south needs a
# little less than standing (40), and kneeling facing north is drawn upright
# already (0). Mirrored rows turn the other way. Chosen by eye.
TURN = {
    "sit": (66, 40),
    "kneel": (0, 45),
}
DEFAULT_TURN = (45, 45)
# Shapes whose pose is drawn at another angle than everyone else's.
SHAPE_TURN = {
    (466, "sit"): (45, 40),  # Lord British: his robe is drawn upright
    (528, "sit"): (45, 45),  # skeleton and toddler: standing figures
    (864, "sit"): (45, 45),
}
# Exult empty-frame substitutes within a 16-frame block (NpcVisiblePoseFrame).
VISIBLE_POSE = [0, 0, 0, 0, 6, 6, 9, 9, 9, 6, 0, 0, 0, 0, 0, 0]

# Sheet row -> (facing block base, mirrored).
ROWS = [
    (16, True),   # S  <- SE
    (16, True),   # SE: south mirrored
    (0, False),   # E  <- NE
    (0, False),   # NE: north
    (0, True),    # N  <- NW
    (0, True),    # NW: north mirrored
    (16, False),  # W  <- SW
    (16, False),  # SW: south
]


def read_flex(path):
    data = open(path, "rb").read()
    count = struct.unpack_from("<I", data, 84)[0]
    entries = [struct.unpack_from("<II", data, 128 + 8 * i) for i in range(count)]
    return data, entries


def shape_names(static):
    """Shape number -> name from TEXT.FLX (the first 1024 entries)."""
    data, entries = read_flex(os.path.join(static, "TEXT.FLX"))
    names = {}
    for shape, (off, length) in enumerate(entries[:1024]):
        names[shape] = data[off:off + length].split(b"\0")[0].decode("latin1") if length else ""
    return names


def load_palette(static):
    data, entries = read_flex(os.path.join(static, "PALETTES.FLX"))
    off, _ = entries[0]
    return [(data[off + 3 * i] * 4, data[off + 3 * i + 1] * 4, data[off + 3 * i + 2] * 4)
            for i in range(256)]


# Colours 244-254 are see-through in shapes that TFA.DAT marks translucent
# (ghosts are drawn with nothing else), and ordinary colours in all others.
# Same values as kU7XformBakeColors in U7Globals.cpp, except that half-clear
# (128) is 140 here: the engine doesn't draw billboard pixels under half
# opaque, and smoothing would put some of them just below it.
XFORM_COLORS = {
    244: (144, 40, 192, 140),
    245: (96, 40, 16, 140),
    246: (100, 108, 116, 192),
    247: (68, 132, 28, 140),
    248: (255, 208, 48, 64),
    249: (28, 52, 255, 140),
    250: (8, 68, 0, 140),
    251: (255, 8, 8, 118),
    252: (255, 244, 248, 140),
    253: (56, 40, 32, 140),
    254: (228, 224, 214, 82),
}


# Frames the original art has the wrong way round: (shape, frame) -> the frame
# to use instead. Facing north, the three-headed hydra only moves its heads when
# it walks and steps when it bites, so it slides along; facing south it is the
# other way round, as it should be.
SWAPPED_FRAMES = {
    (381, 1): 8, (381, 8): 1,
    (381, 2): 9, (381, 9): 2,
}


class Shapes:
    def __init__(self, static):
        self.data, self.entries = read_flex(os.path.join(static, "SHAPES.VGA"))
        self.tfa = open(os.path.join(static, "TFA.DAT"), "rb").read()

    def translucent(self, shape):
        """The shape's TFA.DAT translucency flag."""
        return bool(self.tfa[shape * 3 + 2] & 0x80)

    def frame(self, shape, frame):
        """Return (width, height, {(x, y): colour index}) or None."""
        frame = SWAPPED_FRAMES.get((shape, frame), frame)
        d = self.data
        off, length = self.entries[shape]
        if length == 0:
            return None
        total = struct.unpack_from("<I", d, off)[0]
        if total != length:
            return None  # flat 8x8 tiles, not a figure
        first = struct.unpack_from("<I", d, off + 4)[0]
        count = (first - 4) // 4
        if frame >= count:
            return None
        fo = off + struct.unpack_from("<I", d, off + 4 + 4 * frame)[0]
        xr, xl, ya, yb = struct.unpack_from("<hhhh", d, fo)
        w = xl + xr + 1
        h = ya + yb + 1
        px = {}
        p = fo + 8
        while True:
            block = struct.unpack_from("<H", d, p)[0]
            p += 2
            if block == 0:
                break
            run = block >> 1
            encoded = block & 1
            ox, oy = struct.unpack_from("<hh", d, p)
            p += 4
            x = ox + xl
            y = oy + ya
            if not encoded:
                for i in range(run):
                    px[(x + i, y)] = d[p + i]
                p += run
            else:
                done = 0
                while done < run:
                    b = d[p]
                    p += 1
                    n = b >> 1
                    if b & 1:
                        c = d[p]
                        p += 1
                        for i in range(n):
                            px[(x + done + i, y)] = c
                    else:
                        for i in range(n):
                            px[(x + done + i, y)] = d[p + i]
                        p += n
                    done += n
        if not px:
            return None
        return w, h, px, (xl, ya)


def frame_image(shapes, palette, shape, frame):
    """Return (image, hotspot) or None. The hotspot is the frame's reference
    point at the feet; the game lines frames up on it, which keeps a walk
    from bobbing."""
    fr = shapes.frame(shape, frame)
    if fr is None:
        return None
    w, h, px, hot = fr
    see_through = XFORM_COLORS if shapes.translucent(shape) else {}
    im = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    for (x, y), c in px.items():
        if 0 <= x < w and 0 <= y < h and c != 255:
            im.putpixel((x, y), see_through.get(c, palette[c] + (255,)))
    return im, (hot[0] + 0.5, hot[1] + 0.5)


def tilt(im, hot, mirrored, scale, turn=45):
    """Rotate a frame upright the way the game tilts its billboards.

    U7 draws figures for an oblique view, leaning up-left (up-right once
    mirrored). The engine stands them up by rotating the billboard -45 deg
    (unmirrored) or +45 deg (mirrored) in the screen plane; this bakes that
    rotation into the sheet. Scaled up past the target size first so the
    rotated edges stay clean, then brought down to `scale`. The hotspot is
    moved along with the pixels."""
    over = 2
    k = scale * over
    big = im.resize((im.width * k, im.height * k), Image.NEAREST)
    hx, hy = hot[0] * k, hot[1] * k
    # Premultiplied alpha ("RGBa") so smoothing doesn't pull in the black of
    # the transparent pixels and leave a dark fringe.
    big = big.convert("RGBa")
    # PIL turns positive angles anticlockwise: -45 is clockwise.
    angle = turn if mirrored else -turn
    turned = big.rotate(angle, resample=Image.BICUBIC, expand=True)
    # Same turn for the hotspot (about the centre; image y points down).
    t = math.radians(angle)
    dx, dy = hx - big.width / 2, hy - big.height / 2
    hx = turned.width / 2 + dx * math.cos(t) + dy * math.sin(t)
    hy = turned.height / 2 - dx * math.sin(t) + dy * math.cos(t)
    small = turned.resize((max(1, turned.width // over), max(1, turned.height // over)), Image.LANCZOS)
    hx *= small.width / turned.width
    hy *= small.height / turned.height
    small = small.convert("RGBA")
    bbox = small.getchannel("A").point(lambda a: 255 if a > 8 else 0).getbbox()
    if bbox:
        small = small.crop(bbox)
        hx -= bbox[0]
        hy -= bbox[1]
    return small, (hx, hy)


def widen(im, hot, factor):
    """Stretch a frame sideways; the original figures read thin standing up."""
    if factor == 1.0:
        return im, hot
    wide = im.convert("RGBa").resize((max(1, round(im.width * factor)), im.height), Image.LANCZOS)
    return wide.convert("RGBA"), (hot[0] * wide.width / im.width, hot[1])


def pose_image(shapes, palette, shape, base, pose, with_frame=False):
    """Same fallback order as SourceFrameForPose."""
    for frame in (base + pose, base + VISIBLE_POSE[pose], base, 0):
        got = frame_image(shapes, palette, shape, frame)
        if got is not None:
            return (got[0], got[1], frame) if with_frame else got
    return None


def read_npcs(static):
    """Names, shapes and start tiles from INITGAME.DAT npc.dat (as LoadingState reads it)."""
    data, entries = read_flex(os.path.join(static, "INITGAME.DAT"))
    p = None
    for off, length in entries:
        if length and data[off:off + 13].split(b"\0")[0] == b"npc.dat":
            p = off + 13
            break
    if p is None:
        sys.exit("npc.dat not found in INITGAME.DAT")
    c1, c2 = struct.unpack_from("<HH", data, p)
    p += 4
    npcs = []
    for i in range(c1 + c2):
        x, y = data[p], data[p + 1]
        shape_id, kind = struct.unpack_from("<HH", data, p + 2)
        superchunk = data[p + 6]
        q = p + 18 + 11 + 1 + 2 + 4 + 1 + 16 + 5 + 1 + 29 + 4 + 9
        name = data[q:q + 16].split(b"\0")[0].decode("latin1")
        q += 16
        if kind != 0 and i not in (139, 148):
            while True:
                n = data[q]
                q += 1
                if n == 0:
                    break
                if n in (6, 12):
                    q += n
        p = q
        npcs.append({
            "id": i,
            "name": name,
            "shape": shape_id & 0x3FF,
            "pos": ((superchunk % 12) * 256 + x, (superchunk // 12) * 256 + y),
        })
    return npcs


def sheet_stem(name, limit=16):
    """Matches WalkSheetStemFromNpcName (NPC names: first 16 characters)."""
    out = ""
    for ch in (name[:limit] if limit else name):
        if ch.isalnum():
            out += ch.lower()
        elif ch in " -_":
            if out and out[-1] != "_":
                out += "_"
    return out.rstrip("_")


def build_cells(shapes, palette, shape, scale, width, poses, turn=DEFAULT_TURN,
                fallback_turn=DEFAULT_TURN):
    """cells[row][col] = (image, hotspot) or None: each pose turned upright.
    A pose with no frame of its own shows the standing frame at fallback_turn."""
    cells = []
    for base, mirrored in ROWS:
        row = []
        for pose in poses:
            got = pose_image(shapes, palette, shape, base, pose, with_frame=True)
            if got is not None:
                im, (hx, hy), frame = got
                if mirrored:
                    im = im.transpose(Image.FLIP_LEFT_RIGHT)
                    hx = im.width - hx
                # No frame of its own for this pose: it shows the standing
                # frame, which takes the standing turn.
                own = frame_image(shapes, palette, shape, base + pose) is not None
                pair = turn if own else fallback_turn
                t = pair[0] if base == 0 else pair[1]
                im, hot = tilt(im, (hx, hy), mirrored, scale, t)
                im, hot = widen(im, hot, width)
                # The turn as tilt() applies it: anticlockwise on screen.
                got = (im, hot, (frame, mirrored, t if mirrored else -t))
            row.append(got)
        cells.append(row)
    return cells


def band_x(im, top):
    """Centre of the opaque pixels in the top (or bottom) eighth of a frame."""
    alpha = im.getchannel("A")
    rows = max(1, im.height // 8)
    ys = range(rows) if top else range(im.height - rows, im.height)
    xs = [x for y in ys for x in range(im.width) if alpha.getpixel((x, y)) > 8]
    return sum(xs) / len(xs) if xs else im.width / 2


def cell_hot(col, row, x, y, got):
    """(col, row, frame, mirrored, hotspot x, hotspot y, turn) for <sheet>.hot:
    the frame placed with its top-left at (x, y) in its cell."""
    im, hot, (frame, mirrored, turn) = got
    return (col, row, frame, mirrored, x + hot[0], y + hot[1], turn)


def make_action_sheet(shapes, palette, shape, scale, width, poses, turn=DEFAULT_TURN):
    if shape in FLYERS:
        # Untouched art, lined up on the hotspot so the body holds still
        # while the wings beat.
        cells = build_cells(shapes, palette, shape, scale, width, poses,
                            turn=(0, 0), fallback_turn=(0, 0))
        pairs = [[None if g is None else (g[0], g[1]) for g in row] for row in cells]
        return layout_hotspot(pairs, poses), []
    """An action other than walking (and a four-legged creature's walk too).
    The feet stay planted, so every frame sits on the cell bottom (the ground
    in game) and lines up on its feet sideways; the first frame of each row is
    centred like the walk sheet's standing frame. Lining up on the head, as a
    person's walk does, fails here: in a swing the top of the frame is the
    raised arm."""
    if shape in QUADRUPEDS:
        # No hand positions: four-legged creatures hold no weapons.
        return layout_hotspot(build_two_way_cells(shapes, palette, shape, scale, width, poses), poses), []
    return layout_planted(build_cells(shapes, palette, shape, scale, width, poses, turn), poses)


def layout_planted(cells, poses):
    """Sheet from cells[row][col], each frame on the cell bottom and lined up
    on its feet (see make_action_sheet)."""
    present = [g for row in cells for g in row if g is not None]
    if not present:
        return None, []

    side_h = max(g[0].height for g in present)
    half = 0.0
    anchors = []
    for row in cells:
        first = next((g for g in row if g is not None), None)
        if first is None:
            anchors.append(None)
            continue
        im0 = first[0]
        shift = band_x(im0, top=False) - im0.width / 2  # feet offset from the frame centre
        anchors.append(shift)
        for g in row:
            if g is None:
                continue
            fx = band_x(g[0], top=False)
            half = max(half, fx - shift, g[0].width - fx + shift)
    side = int(math.ceil(max(side_h, 2 * half))) + 2

    sheet = Image.new("RGBA", (side * len(poses), side * len(ROWS)), (0, 0, 0, 0))
    hots = []
    for r, (row, shift) in enumerate(zip(cells, anchors)):
        if shift is None:
            continue
        anchor_x = side / 2 + shift
        for c, g in enumerate(row):
            if g is None:
                continue
            im = g[0]
            x = c * side + int(round(anchor_x - band_x(im, top=False)))
            sheet.alpha_composite(im, (x, r * side + side - im.height))
            hots.append(cell_hot(c, r, x - c * side, side - im.height, g))
    return sheet, hots


def make_sheet(shapes, palette, shape, scale, width):
    if shape in FLYERS:
        return make_action_sheet(shapes, palette, shape, scale, width, FLYERS[shape])
    if shape in QUADRUPEDS:
        # Lined up on the hotspot like the creature's other strips.
        return make_action_sheet(shapes, palette, shape, scale, width, WALK_POSES)
    cells = build_cells(shapes, palette, shape, scale, width, WALK_POSES)
    present = [g for row in cells for g in row if g is not None]
    if not present:
        return None, []

    # Line the frames up by the head, not the feet. Rotated, a stride reaches
    # down the screen (in the oblique view the leading foot is nearer the
    # camera), so bottom-aligned stride frames lift the whole body and the
    # walk bobs. Head-aligned, only the legs move.
    #
    # Each row's standing frame sits on the cell bottom (the ground in game).
    # A stride frame that reaches lower than that loses the tip of the
    # leading foot; the alternative is a figure that hovers while standing.
    def head_x(im):
        """Centre of the top rows, so the head also stays put sideways."""
        alpha = im.getchannel("A")
        rows = max(1, im.height // 8)
        xs = [x for y in range(rows) for x in range(im.width) if alpha.getpixel((x, y)) > 8]
        return sum(xs) / len(xs) if xs else im.width / 2

    info = []  # per row: (standing height, head x of standing frame, standing width)
    for row in cells:
        stand = row[0] if row[0] is not None else next((g for g in row if g is not None), None)
        if stand is None:
            info.append(None)
            continue
        im = stand[0]
        info.append((im.height, head_x(im), im.width))

    side_h = max(i[0] for i in info if i is not None)
    half = 0.0
    for row, inf in zip(cells, info):
        if inf is None:
            continue
        _, hx0, w0 = inf
        shift = hx0 - w0 / 2  # standing frame centred: head offset from cell centre
        for g in row:
            if g is None:
                continue
            im = g[0]
            hx = head_x(im)
            half = max(half, hx - shift, im.width - hx + shift)
    side = int(math.ceil(max(side_h, 2 * half))) + 2

    sheet = Image.new("RGBA", (side * len(WALK_POSES), side * len(ROWS)), (0, 0, 0, 0))
    hots = []
    for r, (row, inf) in enumerate(zip(cells, info)):
        if inf is None:
            continue
        stand_h, hx0, w0 = inf
        anchor_x = side / 2 + (hx0 - w0 / 2)
        head_y = side - stand_h
        for c, g in enumerate(row):
            if g is None:
                continue
            im = g[0]
            # Keep inside the cell: anything below the ground line is cut.
            keep = side - head_y
            if im.height > keep:
                im = im.crop((0, 0, im.width, keep))
            x = c * side + int(round(anchor_x - head_x(im)))
            sheet.alpha_composite(im, (x, r * side + head_y))
            hots.append(cell_hot(c, r, x - c * side, head_y, g))
    return sheet, hots


# Monsters drawn like people (leaning figures with the same pose frames), so
# the character-sheet treatment fits them. The engine gives a monster its
# type's sheet through Types/types.txt, as it does an NPC. Left out: ghosts,
# the ethereal monster, harpies, reapers, gazers and animals (not people
# shapes), and the wounded man (447), whose frames are already upright.
MONSTER_TYPES = [
    514,   # headless
    533,   # troll
    883,   # wingless gargoyle
    1015,  # golem
    354,   # liche
    401,   # pirate (hostile)
    501,   # cyclops
    946,   # guard
    929,   # Fellowship member
    884,   # Fellowship member
    513,   # gremlin
    784,   # emp
    952,   # the Ferryman
    403,   # Batlin (monster)
]


# Four-legged (and many-legged) creatures. Their bodies run along the ground,
# so the 45-degree turn that stands a person up instead swings the body into
# the air or the ground. They use only their east and west facings instead
# (see build_two_way_cells).
QUADRUPEDS = {
    375,   # unicorn
    381,   # three headed hydra
    476,   # Smith the Horse
    477,   # Frank the Fox
    478,   # Sherry the Mouse
    492,   # alligator
    495,   # cat
    496,   # dog
    500,   # cow
    502,   # deer
    504,   # dragon
    505,   # drake
    510,   # fox
    521,   # mouse
    523,   # rat
    537,   # wolf
    706,   # scorpion
    727,   # horse
    811,   # rabbit
    865,   # spider
    970,   # sheep
}


# Flying creatures. U7 draws them wings out across the screen, so their frames
# are used untouched: the 45-degree turn that stands a person up tips the wings
# onto a diagonal, and the animals' flip stands them on end. Value: the walk
# strip's frames, their wingbeat (the engine also plays it while hovering).
# Their strike is frames 7 to 9 (FLYER_ACTIONS); poses they have no frame for
# (sitting, kneeling, ...) show the first flap frame.
FLYERS = {
    493: [0, 1, 2, 1],   # bat
    494: [0, 1, 2, 1],   # bee
    661: [0, 1, 2, 3],   # mongbat
    716: [0, 1, 2, 3],   # bird
}
FLYER_ACTIONS = {
    "attack1h": [7, 8, 9, 8],
    "attack2h": [7, 8, 9, 8],
    "shoot": [7, 9],
}


def build_two_way_cells(shapes, palette, shape, scale, width, poses):
    """cells[row][col] for a four-legged creature: only its east and west
    facings, drawn upright and untouched as the original game draws them. The
    game makes those by flipping its south and north frames across the
    diagonal: the south frame flipped faces right, the north frame left. The
    straight north and south frames look poor upright, so they are not used.

    Sheet rows are camera-relative (E is moving screen-right), so the facing
    follows which way the creature crosses the screen: S, SE, E and NE face
    right, N, NW, W and SW face left (straight toward the camera counts as
    right, straight away as left)."""
    def frame(base, pose):
        got = pose_image(shapes, palette, shape, base, pose)
        if got is None:
            return None
        im, (hx, hy) = got
        return im, (hx, hy)

    def flip_diagonal(got):
        if got is None:
            return None
        im, (hx, hy) = got
        return im.transpose(Image.TRANSPOSE), (hy, hx)

    def finish(got):
        if got is None:
            return None
        im, (hx, hy) = got
        im = im.resize((im.width * scale, im.height * scale), Image.NEAREST)
        return widen(im, (hx * scale, hy * scale), width)

    right = [finish(flip_diagonal(frame(16, p))) for p in poses]   # east facing
    left = [finish(flip_diagonal(frame(0, p))) for p in poses]     # west facing

    # ROWS order: S, SE, E, NE, N, NW, W, SW
    return [right, right, right, right, left, left, left, left]


def layout_hotspot(cells, poses):
    """Sheet for a four-legged creature, frames lined up on their hotspot as
    the original game lines them up. (On its feet a stride throws the frames
    about.) The first frame of each row is centred; the lowest pixel of any
    frame touches the cell bottom."""
    present = [g for row in cells for g in row if g is not None]
    if not present:
        return None
    below = max(im.height - hot[1] for im, hot in present)
    above = max(hot[1] for im, hot in present)
    shifts = []
    half = 0.0
    for row in cells:
        first = next((g for g in row if g is not None), None)
        if first is None:
            shifts.append(None)
            continue
        im0, hot0 = first
        shift = hot0[0] - im0.width / 2  # hotspot offset from the cell centre
        shifts.append(shift)
        for g in row:
            if g is None:
                continue
            im, hot = g
            half = max(half, hot[0] - shift, im.width - hot[0] + shift)
    side = int(math.ceil(max(above + below, 2 * half))) + 2
    baseline = side - below
    sheet = Image.new("RGBA", (side * len(poses), side * len(ROWS)), (0, 0, 0, 0))
    for r, (row, shift) in enumerate(zip(cells, shifts)):
        if shift is None:
            continue
        anchor_x = side / 2 + shift
        for c, g in enumerate(row):
            if g is None:
                continue
            im, hot = g
            sheet.alpha_composite(im, (c * side + int(round(anchor_x - hot[0])),
                                       r * side + int(round(baseline - hot[1]))))
    return sheet


def type_stems(npcs, names):
    """Shape -> sheet stem for every NPC character type and humanoid monster:
    the shape's name ("sage", "headless"), with the shape number added where
    several shapes share a name ("peasant_319", "peasant_452"). The Avatar has
    its own sheets."""
    shapes = sorted({n["shape"] for n in npcs if n["name"] and n["shape"] not in (721, 989)}
                    | set(MONSTER_TYPES) | QUADRUPEDS | set(FLYERS))
    by_name = {}
    for sh in shapes:
        by_name.setdefault(sheet_stem(names.get(sh, ""), limit=0), []).append(sh)
    stems = {}
    for stem, group in by_name.items():
        for sh in group:
            base = stem or "shape"
            stems[sh] = base if len(group) == 1 and stem else "%s_%d" % (base, sh)
    return stems


def save_sheet(im, path):
    """8-bit palette PNG: about a fifth the size of RGBA for this art (the
    original 256 colours plus smoothed edges). raylib reads it back as RGBA."""
    im.quantize(colors=256, method=Image.Quantize.FASTOCTREE).save(path, optimize=True)


def combine_strips(strips, strip_hots):
    """Lay strip sheets side by side in one character sheet. Every cell takes the
    largest strip's cell size; smaller cells sit centred on the bottom, so the
    ground line and the pixel scale (the engine's kSheetPixelsPerTile) hold.
    The hotspot records move with their cells."""
    side = max(im.height // len(ROWS) for im in strips)
    columns = sum(im.width // (im.height // len(ROWS)) for im in strips)
    sheet = Image.new("RGBA", (columns * side, side * len(ROWS)), (0, 0, 0, 0))
    hots = []
    x0 = 0
    for im, strip in zip(strips, strip_hots):
        cell = im.height // len(ROWS)
        for c in range(im.width // cell):
            for r in range(len(ROWS)):
                src = im.crop((c * cell, r * cell, (c + 1) * cell, (r + 1) * cell))
                sheet.alpha_composite(src, (x0 + c * side + (side - cell) // 2, r * side + side - cell))
        for (col, row, frame, mirrored, hx, hy, turn) in strip:
            hots.append((x0 // side + col, row, frame, mirrored,
                         hx + (side - cell) // 2, hy + side - cell, turn))
        x0 += (im.width // cell) * side
    return sheet, hots


def save_hots(hots, scale, path):
    """<sheet>.hot: see the notes at the top of this file."""
    with open(path, "w") as f:
        f.write("# col row frame mirrored hotspot_x hotspot_y turn scale"
                " (Tools/make_test_walksheets.py)\n")
        for (col, row, frame, mirrored, hx, hy, turn) in sorted(hots, key=lambda h: (h[1], h[0])):
            f.write("%d %d %d %d %.2f %.2f %g %d\n" % (col, row, frame, int(mirrored), hx, hy, turn, scale))


def write_sheets(shapes, palette, stem, shape, label, args):
    """One character sheet: the walk strip, then each action's strip in the
    engine's default layout order (walk 4, ready 1, attack1h 4, attack2h 4,
    shoot 2, cast 1, kneel 1, sit 1, up 1, out 1)."""
    walk, walk_hots = make_sheet(shapes, palette, shape, args.scale, args.widen)
    if walk is None:
        print("skip %s: shape %d has no walk frames" % (label, shape))
        return False
    strips = [walk]
    strip_hots = [walk_hots]
    if not args.walk_only:
        for suffix, poses in ACTIONS.items():
            if shape in FLYERS:
                poses = FLYER_ACTIONS.get(suffix, [0] * len(poses))
            act, act_hots = make_action_sheet(shapes, palette, shape, args.scale, args.widen, poses,
                                              turn=SHAPE_TURN.get((shape, suffix), TURN.get(suffix, DEFAULT_TURN)))
            if act is None:
                # Keep the columns where the engine expects them.
                cell = walk.height // len(ROWS)
                act = Image.new("RGBA", (cell * len(poses), walk.height), (0, 0, 0, 0))
                act_hots = []
            strips.append(act)
            strip_hots.append(act_hots)
    sheet, hots = combine_strips(strips, strip_hots)
    save_sheet(sheet, os.path.join(args.out, stem + ".png"))
    save_hots(hots, args.scale, os.path.join(args.out, stem + ".hot"))
    print("%-28s shape %4d -> %s.png (%dx%d)" % (label, shape, stem, sheet.width, sheet.height))
    return True


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--data", required=True, help="the game's STATIC folder")
    ap.add_argument("--out", required=True, help="folder for the PNGs (Redist/Images/WalkSheets)")
    ap.add_argument("--npc", type=int, action="append", default=[],
                    help="make a sheet for this one NPC id instead (named after the NPC; "
                         "the engine prefers it over the NPC's type sheet)")
    ap.add_argument("--shape", type=int, action="append", default=[],
                    help="make the type sheet for this one shape (into Types/) and add it "
                         "to Types/types.txt, leaving the other sheets as they are")
    ap.add_argument("--scale", type=int, default=4,
                    help="whole-number pixel scale (default 4). The engine draws sheets at a "
                         "fixed kSheetPixelsPerTile, tuned for 4; change both together")
    ap.add_argument("--widen", type=float, default=1.0,
                    help="stretch frames sideways by this much (default 1.0: none)")
    ap.add_argument("--walk-only", action="store_true",
                    help="write only the walk strip (4 columns), not the other actions")
    args = ap.parse_args()

    npcs = read_npcs(args.data)
    shapes = Shapes(args.data)
    palette = load_palette(args.data)
    os.makedirs(args.out, exist_ok=True)

    if args.npc:
        for i in args.npc:
            n = npcs[i]
            stem = sheet_stem(n["name"])
            if stem:
                write_sheets(shapes, palette, stem, n["shape"], "%d %s" % (i, n["name"]), args)
        return

    # One sheet set per character type, and types.txt telling the engine which
    # shape uses which. NPC ids past 278 in npc.dat are unused junk entries.
    names = shape_names(args.data)

    if args.shape:
        types_dir = os.path.join(args.out, "Types")
        os.makedirs(types_dir, exist_ok=True)
        types_path = os.path.join(types_dir, "types.txt")
        header, entries = [], {}
        if os.path.exists(types_path):
            for line in open(types_path):
                parts = line.split()
                if line.startswith("#") or len(parts) < 2:
                    header.append(line)
                else:
                    entries[int(parts[0])] = parts[1]
        args.out = types_dir
        for sh in args.shape:
            stem = sheet_stem(names.get(sh, ""), limit=0) or "shape"
            if stem in entries.values() and entries.get(sh) != stem:
                stem = "%s_%d" % (stem, sh)
            if write_sheets(shapes, palette, stem, sh, names.get(sh, ""), args):
                entries[sh] = stem
        with open(types_path, "w") as f:
            f.writelines(header)
            for sh, stem in sorted(entries.items()):
                f.write("%d %s\n" % (sh, stem))
        return
    live = [n for n in npcs if n["id"] < 279]
    stems = type_stems(live, names)
    # Type sheets live in Types/ so a type name can never be mistaken for an
    # NPC's own sheet (NPC 246 is named Alagner; so is shape 227's type).
    npc_out = args.out
    args.out = os.path.join(npc_out, "Types")
    os.makedirs(args.out, exist_ok=True)
    written = {}
    for sh, stem in sorted(stems.items()):
        users = [n["name"] for n in live if n["shape"] == sh]
        who = "%d NPCs" % len(users) if users else "monster"
        if write_sheets(shapes, palette, stem, sh, "%s (%s)" % (names.get(sh, ""), who), args):
            written[sh] = stem
    with open(os.path.join(args.out, "types.txt"), "w") as f:
        f.write("# NPC or monster shape -> character sheet Images/WalkSheets/Types/<stem>.png.\n")
        f.write("# Written by Tools/make_test_walksheets.py.\n")
        f.write("# An NPC uses Images/WalkSheets/<its own name>.png instead when there is one;\n")
        f.write("# the Avatar uses Images/WalkSheets/avatar_male / avatar_female.\n")
        for sh, stem in sorted(written.items()):
            f.write("%d %s\n" % (sh, stem))
    print("Types/types.txt: %d types" % len(written))

    args.out = npc_out
    for stem, sh in (("avatar_male", 721), ("avatar_female", 989)):
        write_sheets(shapes, palette, stem, sh, "Avatar", args)



if __name__ == "__main__":
    main()
