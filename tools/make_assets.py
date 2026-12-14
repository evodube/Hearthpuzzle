#!/usr/bin/env python3
# Hearthpuzzle - jigsaw puzzles from your own pictures in Skyrim Special Edition.
# Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
"""Builds the meshes and textures (Python 3 + Pillow):

  Data/meshes/Hearthpuzzle/Box.nif            the puzzle box set down in the world (activator, static collision);
                                              a small iron-bound chest of boards (no picture on it)
  Data/meshes/Hearthpuzzle/BoxItem.nif        the same box as an item (falls and rolls: clutter collision)
  Data/meshes/Hearthpuzzle/FrameItem.nif      a framed puzzle as an item in your pack (on a wall it hangs in one of
                                              Hearthframe's frames: see tools/frames.py)
  Data/meshes/Hearthpuzzle/BoxItemInv.nif     the box as the inventory shows it: stood up, its lid toward +Y, the side
                                              the inventory looks at (FrameItem.nif already faces +Y)
  Data/textures/Hearthpuzzle/*.dds            the box's iron, the card, the frame's wood, the art shown before the DLL's is on

and tools/bounds.json (each mesh's bounds, for the plugin's OBND). Units are game units (about 1.4 cm), z up.

Usage: python3 tools/make_assets.py
"""
import io, json, math, os, random, struct, sys

from PIL import Image, ImageDraw, ImageFilter

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import nifwriter as nw

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MESHES = os.path.join(ROOT, "Data", "meshes", "Hearthpuzzle")
TEXTURES = os.path.join(ROOT, "Data", "textures", "Hearthpuzzle")
TEX = "textures\\Hearthpuzzle\\"
# the game's own furniture wood (vanilla, so a texture replacer that covers it covers the box too)
GAME_WOOD, GAME_WOOD_N = "textures\\clutter\\furniturewood01.dds", "textures\\clutter\\furniturewood01_n.dds"
# furniturewood01 is an atlas: its right half is six boards side by side, the grain running down (v); its left half has
# a metal plate, a painted panel and end grain. The box's wood only ever uses one of these boards (u, inside its edges).
WOOD_BOARDS = [(1048, 1163), (1187, 1311), (1335, 1458), (1482, 1608), (1632, 1756), (1780, 1907)]  # of 2048
WOOD_V = 80.0                                    # game units a board of the texture runs before it repeats
FLAT_N = TEX + "flat_n.dds"

# sizes (game units)
BOX_W, BOX_D, BOX_H = 24.0, 18.0, 6.0          # the box: wide, deep, high
BOARD, JOIN = 0.7, 0.1                           # the box's boards: thickness, and the gap between two of them
BASE_H, LID_H, LID_TOP, LID_OVER = 0.7, 1.7, 0.55, 0.3   # its plinth; the lid's height, its top boards, its overhang
LID_GAP = 0.18                                   # the dark line between the lid and the body
PIC_L = (64.0, 48.0)                             # the framed picture, lying (w, h); standing is (48, 64)
BORDER, FRAME_DEPTH, PIC_BACK = 3.6, 2.4, 1.2    # the frame's width, depth, and how far back the picture sits
BARE_DEPTH = 0.8                                 # a finished puzzle hung with no frame: its board's thickness
# the frames' pictures (Frames.h canvasW x canvasH): a bare puzzle is the same size as its picture in a frame
BARE_SHAPES = [("Landscape", 52.0, 32.0), ("Square", 32.3, 32.0), ("Portrait", 32.3, 45.9)]


# ------------------------------------------------------------------ textures
def dds(path, img, fmt="DXT1"):
    """A block-compressed DDS (DXT1, or DXT5 with alpha) with mips down to 4 x 4 (as SkyrimYacht writes them)."""
    img = img.convert("RGBA")
    levels = [img]
    while min(levels[-1].size) > 4:
        w, h = levels[-1].size
        levels.append(levels[-1].resize((w // 2, h // 2), Image.LANCZOS))
    body = b""
    for m in levels:
        buf = io.BytesIO()
        m.save(buf, format="DDS", pixel_format=fmt)
        body += buf.getvalue()[128:]
    w, h = img.size
    top = (w // 4) * (h // 4) * (8 if fmt == "DXT1" else 16)
    hdr = struct.pack("<4sIIIIIII11I", b"DDS ", 124, 0xA1007, h, w, top, 0, len(levels), *([0] * 11))
    hdr += struct.pack("<II4sIIIII", 32, 0x4, fmt.encode(), 0, 0, 0, 0, 0)
    hdr += struct.pack("<IIIII", 0x401008, 0, 0, 0, 0)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    open(path, "wb").write(hdr + body)


def flat_normal(path):
    """A 4 x 4 uncompressed flat normal map (128, 128, 255), no shine."""
    w = h = 4
    hdr = struct.pack("<4sIIIIIII11I", b"DDS ", 124, 0x100F, h, w, w * 4, 0, 1, *([0] * 11))
    hdr += struct.pack("<IIIIIIII", 32, 0x41, 0, 32, 0x00FF0000, 0x0000FF00, 0x000000FF, 0xFF000000)
    hdr += struct.pack("<IIIII", 0x1000, 0, 0, 0, 0)
    px = bytes((255, 128, 128, 0)) * (w * h)  # B G R A
    open(path, "wb").write(hdr + px)


def tab_profile(rng):
    """The same tab as the DLL cuts (src/sim/Jigsaw.cpp): (u, v) along an edge from (0, 0) to (1, 0)."""
    t = rng.uniform(0.085, 0.105)
    j = 0.045
    a, b, c, d, e = (rng.uniform(-j, j) for _ in range(5))
    P = [(0, 0), (0.2, a), (0.5 + b + d, -t + c), (0.5 - t + b, t + c), (0.5 - 2 * t + b - d, 3 * t + c),
         (0.5 + 2 * t + b - d, 3 * t + c), (0.5 + t + b, t + c), (0.5 + b + d, -t + c), (0.8, e), (1, 0)]
    out = [P[0]]
    for k0 in (0, 3, 6):
        p0, p1, p2, p3 = P[k0:k0 + 4]
        for s in range(1, 9):
            tt = s / 8
            u = 1 - tt
            co = (u ** 3, 3 * u * u * tt, 3 * u * tt * tt, tt ** 3)
            out.append((sum(co[i] * (p0, p1, p2, p3)[i][0] for i in range(4)), sum(co[i] * (p0, p1, p2, p3)[i][1] for i in range(4))))
    return out


def seams(img, cols, rows, seed, dark=(30, 24, 18, 120), light=(255, 245, 220, 70)):
    """Jigsaw cut lines over a picture."""
    rng = random.Random(seed)
    w, h = img.size
    cw, ch = w / cols, h / rows
    across = min(cw, ch)
    lines = []
    for r in range(1, rows):
        for c in range(cols):
            f = rng.choice((-1, 1))
            lines.append([(c * cw + u * cw, r * ch + v * across * f) for u, v in tab_profile(rng)])
    for c in range(1, cols):
        for r in range(rows):
            f = rng.choice((-1, 1))
            lines.append([(c * cw + v * across * f, r * ch + u * ch) for u, v in tab_profile(rng)])
    over = Image.new("RGBA", img.size, (0, 0, 0, 0))
    d = ImageDraw.Draw(over)
    for ln in lines:
        d.line([(x + 1, y + 1) for x, y in ln], fill=light, width=1)
        d.line(ln, fill=dark, width=2)
    return Image.alpha_composite(img.convert("RGBA"), over)


def painted_scene(w, h, seed=3):
    """A little made-up landscape (mountains, pines, a lake at dusk): the art on a box before its own picture is on."""
    rng = random.Random(seed)
    img = Image.new("RGB", (w, h))
    px = img.load()
    for y in range(h):
        t = y / h
        sky = (int(40 + 200 * t), int(60 + 120 * t), int(120 + 60 * t))
        for x in range(w):
            px[x, y] = sky
    d = ImageDraw.Draw(img)
    d.ellipse([w * 0.66, h * 0.16, w * 0.78, h * 0.32], fill=(255, 226, 160))
    for layer, (base, col) in enumerate([(0.52, (88, 96, 132)), (0.62, (64, 78, 96)), (0.72, (40, 60, 58))]):
        pts = [(0, h)]
        x = 0
        y = h * base
        while x <= w:
            pts.append((x, y))
            x += w / 14
            y = h * base + rng.uniform(-0.12, 0.06) * h * (1.0 - layer * 0.3)
        pts += [(w, h)]
        d.polygon(pts, fill=col)
        if layer == 0:  # snow on the far peaks
            for i in range(1, len(pts) - 2):
                (x0, y0), (x1, y1) = pts[i], pts[i + 1]
                if y1 < h * 0.5:
                    d.polygon([(x1 - w * 0.02, y1 + h * 0.03), (x1, y1), (x1 + w * 0.02, y1 + h * 0.03)], fill=(230, 236, 244))
    d.rectangle([0, h * 0.8, w, h], fill=(48, 80, 98))
    for i in range(40):  # sparkles on the water
        x, y = rng.uniform(0, w), rng.uniform(h * 0.81, h)
        d.line([(x, y), (x + rng.uniform(4, 14), y)], fill=(250, 214, 150), width=1)
    for i in range(22):  # pines
        x = rng.uniform(0, w)
        bottom = h * rng.uniform(0.78, 0.84)
        th = h * rng.uniform(0.12, 0.22)
        d.polygon([(x - th * 0.22, bottom), (x, bottom - th), (x + th * 0.22, bottom)], fill=(22, 40, 32))
    return img.filter(ImageFilter.GaussianBlur(0.8))


def box_art(w, h):
    """The lid: the scene, cut into pieces, set in dark walnut with a brass line (as the DLL's MakeLid)."""
    pic = seams(painted_scene(w, h), 8, 6, 11)
    out = Image.new("RGBA", (w, h), (46, 30, 18, 255))
    m = int(w * 0.035)
    out.paste(pic.resize((w - 2 * m, h - 2 * m), Image.LANCZOS), (m, m))
    d = ImageDraw.Draw(out)
    d.rectangle([m - 3, m - 3, w - m + 2, h - m + 2], outline=(212, 172, 84), width=2)
    return out


def card(w, h):
    """The box's sides: dark blue card with a gold band and fine fibres."""
    rng = random.Random(5)
    img = Image.new("RGB", (w, h), (24, 40, 62))
    d = ImageDraw.Draw(img)
    for i in range(1400):
        x, y = rng.uniform(0, w), rng.uniform(0, h)
        v = rng.randint(-10, 10)
        d.point((x, y), fill=(24 + v, 40 + v, 62 + v))
    d.rectangle([0, int(h * 0.42), w, int(h * 0.58)], fill=(186, 146, 70))
    d.line([(0, int(h * 0.40)), (w, int(h * 0.40))], fill=(212, 172, 84), width=2)
    d.line([(0, int(h * 0.60)), (w, int(h * 0.60))], fill=(212, 172, 84), width=2)
    return img.filter(ImageFilter.GaussianBlur(0.5))


def wood(w, h):
    """Dark stained wood, the grain along u."""
    rng = random.Random(9)
    img = Image.new("RGB", (w, h))
    px = img.load()
    waves = [(rng.uniform(0.5, 3.0), rng.uniform(0, 6.28), rng.uniform(2, 7)) for _ in range(5)]
    for y in range(h):
        for x in range(w):
            g = y + sum(a * math.sin(x / w * 6.28 * f + p) for f, p, a in waves)
            v = 0.5 + 0.5 * math.sin(g * 0.9) * math.sin(g * 0.13 + 1.0)
            n = rng.uniform(-0.05, 0.05)
            k = 0.55 + 0.35 * v + n
            px[x, y] = (int(92 * k), int(56 * k), int(32 * k))
    return img


def iron(w, h):
    """Old blackened iron: dark grey, hammered, a little rust."""
    rng = random.Random(13)
    img = Image.new("RGB", (w, h), (58, 56, 54))
    d = ImageDraw.Draw(img)
    for _ in range(900):
        x, y, r = rng.uniform(0, w), rng.uniform(0, h), rng.uniform(1, 5)
        v = rng.randint(-14, 14)
        d.ellipse([x - r, y - r, x + r, y + r], fill=(58 + v, 56 + v, 54 + v))
    for _ in range(14):
        x, y, r = rng.uniform(0, w), rng.uniform(0, h), rng.uniform(1.5, 4)
        d.ellipse([x - r, y - r, x + r, y + r], fill=(rng.randint(74, 88), rng.randint(54, 60), rng.randint(42, 48)))
    return img.filter(ImageFilter.GaussianBlur(1.2))


def textures():
    os.makedirs(TEXTURES, exist_ok=True)
    flat_normal(os.path.join(TEXTURES, "flat_n.dds"))
    art = box_art(512, 384)
    dds(os.path.join(TEXTURES, "picture_blank.dds"), seams(painted_scene(512, 384, 7), 8, 6, 3))
    dds(os.path.join(TEXTURES, "card.dds"), card(256, 256))
    dds(os.path.join(TEXTURES, "wood.dds"), wood(512, 128))
    dds(os.path.join(TEXTURES, "iron.dds"), iron(128, 128))
    art.save(os.path.join(ROOT, "assets", "box_art.png"))
    print("textures written")


# ------------------------------------------------------------------ meshes
def plank(m, rng, x0, x1, y0, y1, z0, z1, skip=()):
    """A box of the furniture wood: each face takes one of the texture's boards, its width across the face's short
    side and the grain along its long side (so nothing ever shows the atlas's plate, panel or end grain)."""
    def face(key, p0, p1, p2, p3, la, lb):
        if key in skip:
            return
        a, b = WOOD_BOARDS[rng.randrange(len(WOOD_BOARDS))]
        u0, u1 = a / 2048, b / 2048
        v0 = rng.uniform(0, 1)
        if la >= lb:  # grain along p0 -> p1: +V that way, +U p0 -> p3
            v1 = v0 + la / WOOD_V
            m.quad(p0, p1, p2, p3, ((u0, v0), (u0, v1), (u1, v1), (u1, v0)), u_along_side=True)
        else:  # grain along p0 -> p3: +U p0 -> p1, +V p3 -> p0 (as cuboid maps)
            v1 = v0 + lb / WOOD_V
            m.quad(p0, p1, p2, p3, ((u0, v1), (u1, v1), (u1, v0), (u0, v0)))
    dx, dy, dz = x1 - x0, y1 - y0, z1 - z0
    face("+y", (x1, y1, z0), (x0, y1, z0), (x0, y1, z1), (x1, y1, z1), dx, dz)
    face("-y", (x0, y0, z0), (x1, y0, z0), (x1, y0, z1), (x0, y0, z1), dx, dz)
    face("-x", (x0, y1, z0), (x0, y0, z0), (x0, y0, z1), (x0, y1, z1), dy, dz)
    face("+x", (x1, y0, z0), (x1, y1, z0), (x1, y1, z1), (x1, y0, z1), dy, dz)
    face("+z", (x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1), dx, dy)
    face("-z", (x0, y1, z0), (x1, y1, z0), (x1, y0, z0), (x0, y0, z0), dx, dy)


def cuboid(m, x0, x1, y0, y1, z0, z1, uscale=None, skip=(), uoff=0.0, voff=0.0):
    """A box with every face mapped (u along its longer side). skip: faces to leave out ('+z', '-y', ...);
    uoff, voff: where on the texture it starts (so boards cut from the same wood don't all show the same grain)."""
    def face(key, p0, p1, p2, p3, lu, lv):
        if key in skip:
            return
        if uscale:
            su, sv = lu / uscale, lv / uscale
        else:
            su, sv = 1.0, 1.0
        a, b = uoff, voff
        m.quad(p0, p1, p2, p3, ((a, b + sv), (a + su, b + sv), (a + su, b), (a, b)))
    dx, dy, dz = x1 - x0, y1 - y0, z1 - z0
    face("+y", (x1, y1, z0), (x0, y1, z0), (x0, y1, z1), (x1, y1, z1), dx, dz)
    face("-y", (x0, y0, z0), (x1, y0, z0), (x1, y0, z1), (x0, y0, z1), dx, dz)
    face("-x", (x0, y1, z0), (x0, y0, z0), (x0, y0, z1), (x0, y1, z1), dy, dz)
    face("+x", (x1, y0, z0), (x1, y1, z0), (x1, y1, z1), (x1, y0, z1), dy, dz)
    face("+z", (x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1), dx, dy)
    face("-z", (x0, y1, z0), (x1, y1, z0), (x1, y0, z0), (x0, y0, z0), dx, dy)


def box_meshes():
    """The puzzle box, bottom at z = 0, centred, its front (where you stand to look at it) toward -Y: a small chest of
    boards (the game's furniture wood) on a dark core that shows in the joins, a lid that overhangs the body a little,
    iron on the corners, a hasp and lock plate on the front, hinges at the back and a handle on each end."""
    rng = random.Random(21)
    hx, hy = BOX_W / 2, BOX_D / 2
    T, J = BOARD, JOIN                          # a board's thickness; the gap between two boards
    zb = BOX_H - LID_H - LID_GAP                # the body's top
    zl0, zl1 = zb + LID_GAP, BOX_H              # the lid, bottom and top
    o = LID_OVER

    wood = nw.Mesh("HPBox", GAME_WOOD, GAME_WOOD_N)
    wood.spec_strength, wood.glossiness = 0.3, 28.0

    def board(x0, x1, y0, y1, z0, z1, skip=()):
        # each board a shade of its own and its own stretch of the grain, so they read as boards
        k = rng.randint(212, 255)
        wood.tint = (k, k, k, 255)
        plank(wood, rng, x0, x1, y0, y1, z0, z1, skip=skip)

    out = [wood]
    # the core: the same wood, dark, just inside the boards (what you see in a join)
    core = wood
    wood.tint = (70, 56, 46, 255)
    i = 0.12
    plank(core, rng, -hx + i, hx - i, -hy + i, hy - i, 0.05, zl0 + 0.3, skip=("-z",))
    plank(core, rng, -hx - o + i, hx + o - i, -hy - o + i, hy + o - i, zl0, zl1 - i, skip=("-z",))
    # the body: two boards up each side (front and back run the full width, the ends fit between them)
    split = (zb - BASE_H) * 0.5 + BASE_H
    rows = [(BASE_H, split - J / 2), (split + J / 2, zb)]
    for z0, z1 in rows:
        board(-hx, hx, -hy, -hy + T, z0, z1)                   # front
        board(-hx, hx, hy - T, hy, z0, z1)                     # back
        board(-hx, -hx + T, -hy + T, hy - T, z0, z1, skip=("-y", "+y"))  # ends
        board(hx - T, hx, -hy + T, hy - T, z0, z1, skip=("-y", "+y"))
    # a plinth round the foot, standing out a little
    p = 0.18
    board(-hx - p, hx + p, -hy - p, -hy + T, 0.0, BASE_H)
    board(-hx - p, hx + p, hy - T, hy + p, 0.0, BASE_H)
    board(-hx - p, -hx + T, -hy + T, hy - T, 0.0, BASE_H, skip=("-y", "+y"))
    board(hx - T, hx + p, -hy + T, hy - T, 0.0, BASE_H, skip=("-y", "+y"))
    # the lid: a skirt round it, three boards across the top
    sk = zl1 - LID_TOP
    board(-hx - o, hx + o, -hy - o, -hy - o + T, zl0, sk)
    board(-hx - o, hx + o, hy + o - T, hy + o, zl0, sk)
    board(-hx - o, -hx - o + T, -hy - o + T, hy + o - T, zl0, sk, skip=("-y", "+y"))
    board(hx + o - T, hx + o, -hy - o + T, hy + o - T, zl0, sk, skip=("-y", "+y"))
    d = (BOX_D + 2 * o - 2 * J) / 3
    for k in range(3):
        y0 = -hy - o + k * (d + J)
        board(-hx - o, hx + o, y0, y0 + d, sk, zl1)

    # iron
    iron = nw.Mesh("HPBoxIron", TEX + "iron.dds", FLAT_N)
    iron.spec_strength, iron.glossiness = 0.9, 55.0

    def strap(m, *a, **k):  # (the iron's texture covers 6 units)
        cuboid(m, *a, uscale=6.0, **k)
    t, w, r = 0.1, 1.15, 0.24                   # a strap's thickness and width; a rivet

    def rivet(x, y, z, axis):
        a, b = r / 2, 0.08
        if axis == "x":
            strap(iron, x - b if x < 0 else x, x if x < 0 else x + b, y - a, y + a, z - a, z + a)
        elif axis == "y":
            strap(iron, x - a, x + a, y - b if y < 0 else y, y if y < 0 else y + b, z - a, z + a)
        else:
            strap(iron, x - a, x + a, y - a, y + a, z, z + b)

    for sx in (-1, 1):
        for sy in (-1, 1):
            X, Y = sx * hx, sy * hy
            # the body's corners: a strap round each, up from the plinth to the top
            z0, z1 = BASE_H + 0.15, zb - 0.1
            strap(iron, min(X, X - sx * w), max(X, X - sx * w), min(Y, Y + sy * t), max(Y, Y + sy * t), z0, z1)
            strap(iron, min(X, X + sx * t), max(X, X + sx * t), min(Y, Y - sy * w), max(Y, Y - sy * w), z0, z1)
            for zz in (z0 + 0.6, z1 - 0.6):
                rivet(X - sx * w * 0.5, Y + sy * t, zz, "y")
                rivet(X + sx * t, Y - sy * w * 0.5, zz, "x")
            # the lid's corners: down its skirt, and a square on top
            X2, Y2 = sx * (hx + o), sy * (hy + o)
            strap(iron, min(X2, X2 - sx * w), max(X2, X2 - sx * w), min(Y2, Y2 + sy * t), max(Y2, Y2 + sy * t), zl0 + 0.1, zl1)
            strap(iron, min(X2, X2 + sx * t), max(X2, X2 + sx * t), min(Y2, Y2 - sy * w), max(Y2, Y2 - sy * w), zl0 + 0.1, zl1)
            strap(iron, min(X2, X2 - sx * 1.5), max(X2, X2 - sx * 1.5), min(Y2, Y2 - sy * 1.5), max(Y2, Y2 - sy * 1.5), zl1, zl1 + t)
            rivet(X2 - sx * 0.8, Y2 - sy * 0.8, zl1 + t, "z")
    # the hasp down from the lid, over the lock plate on the front
    fy = -hy - o - t
    strap(iron, -0.75, 0.75, fy, -hy - o, zb - 1.0, zl1 - 0.15)
    rivet(0.0, fy, zl1 - 0.6, "y")
    strap(iron, -1.4, 1.4, -hy - t, -hy, zb - 2.3, zb - 0.35)            # lock plate
    strap(iron, -0.35, 0.35, -hy - t - 0.45, -hy - t, zb - 1.8, zb - 1.05)  # the lock's body
    strap(iron, -0.07, 0.07, -hy - t - 0.46, -hy - t - 0.45, zb - 1.65, zb - 1.3)  # keyhole (just a mark)
    for xx in (-1.05, 1.05):
        rivet(xx, -hy - t, zb - 0.7, "y")
        rivet(xx, -hy - t, zb - 1.95, "y")
    # hinges at the back: a strap across the join, onto the lid
    by = hy + o + t
    for xx in (-hx * 0.55, hx * 0.55):
        strap(iron, xx - 0.6, xx + 0.6, hy, hy + t, zb - 1.4, zb)
        strap(iron, xx - 0.6, xx + 0.6, hy + o, by, zl0, zl1 - 0.1)
        strap(iron, xx - 0.5, xx + 0.5, hy, by, zb - 0.05, zl0 + 0.05)   # the pin
    # a handle on each end: two posts and a bar
    for sx in (-1, 1):
        X = sx * hx
        for yy in (-1.4, 1.4):
            strap(iron, min(X, X + sx * 0.55), max(X, X + sx * 0.55), yy - 0.18, yy + 0.18, zb - 1.7, zb - 1.35)
        strap(iron, min(X + sx * 0.4, X + sx * 0.72), max(X + sx * 0.4, X + sx * 0.72), -1.6, 1.6, zb - 1.72, zb - 1.33)
    out.append(iron)
    return out


def frame_meshes(portrait):
    """The framed puzzle: front toward +Y, its back at y = 0, centred on x and z."""
    w, h = (PIC_L[1], PIC_L[0]) if portrait else PIC_L
    hw, hh = w / 2, h / 2
    b, dep = BORDER, FRAME_DEPTH
    frame = nw.Mesh("HPFrame", TEX + "wood.dds", FLAT_N)
    frame.spec_strength, frame.glossiness = 0.4, 40.0
    cuboid(frame, -hw - b, hw + b, 0.0, dep, hh, hh + b, uscale=20.0)          # top
    cuboid(frame, -hw - b, hw + b, 0.0, dep, -hh - b, -hh, uscale=20.0)        # bottom
    cuboid(frame, -hw - b, -hw, 0.0, dep, -hh, hh, uscale=20.0, skip=("+z", "-z"))  # sides
    cuboid(frame, hw, hw + b, 0.0, dep, -hh, hh, uscale=20.0, skip=("+z", "-z"))
    # a backing board behind the picture
    back = nw.Mesh("HPBacking", TEX + "card.dds", FLAT_N)
    back.quad((hw, 0.05, hh), (-hw, 0.05, hh), (-hw, 0.05, -hh), (hw, 0.05, -hh))  # facing -Y (the wall)
    # the picture, seen from the front (+Y): its right is -X
    pic = nw.Mesh("HPPicture", TEX + ("picture_blank_p.dds" if portrait else "picture_blank.dds"), FLAT_N)
    pic.spec_strength, pic.glossiness = 0.3, 25.0
    y = PIC_BACK
    pic.quad((hw, y, -hh), (-hw, y, -hh), (-hw, y, hh), (hw, y, hh))
    return [frame, back, pic]


def bare_meshes(w, h):
    """A finished puzzle with no frame: the picture ("SGPicture", as the frames' own, so the DLL puts the puzzle on it)
    on a thin board of card, front toward +Y, its back at y = 0, centred on x and z."""
    hw, hh, t = w / 2, h / 2, BARE_DEPTH
    edge = nw.Mesh("HPBareEdge", TEX + "card.dds", FLAT_N)
    edge.spec_strength, edge.glossiness = 0.2, 15.0
    cuboid(edge, -hw, hw, 0.0, t, -hh, hh, uscale=12.0, skip=("+y",))
    pic = nw.Mesh("SGPicture", TEX + "picture_blank.dds", FLAT_N)
    pic.spec_strength, pic.glossiness = 0.3, 25.0
    y = t + 0.02
    # seen from the front (+Y) its right is -X, as the frames' pictures
    pic.quad((hw, y, -hh), (-hw, y, -hh), (-hw, y, hh), (hw, y, hh))
    return [edge, pic]


def turned(meshes, rot):
    """Copies of meshes with every vertex (position, normal, tangent, bitangent) put through rot."""
    out = []
    for m in meshes:
        c = nw.Mesh(m.name, m.texture, m.normal_map, m.flags)
        c.__dict__.update({k: v for k, v in m.__dict__.items() if k not in ("verts", "tris")})
        c.verts = [(rot(p), uv, rot(n), rot(t), rot(b)) for p, uv, n, t, b in m.verts]
        c.tris = list(m.tris)
        out.append(c)
    return out


def stood_up(p):
    """Stood on its front edge, the lid (+Z) toward +Y, where the inventory looks from, and the lid's far side (+Y)
    up: seen from +Y the picture is the right way round."""
    return (-p[0], p[2], p[1])


def bbox(meshes):
    P = [v[0] for m in meshes for v in m.verts]
    return [min(p[i] for p in P) for i in range(3)], [max(p[i] for p in P) for i in range(3)]


BOUNDS = {}


def collision(meshes, dynamic, mass=1.0, pad=0.0):
    mn, mx = bbox(meshes)
    half = tuple(max(0.5, (mx[i] - mn[i]) / 2 + pad) for i in range(3))
    center = tuple((mx[i] + mn[i]) / 2 for i in range(3))
    return dict(half=half, center=center, layer=nw.LAYER_CLUTTER if dynamic else nw.LAYER_STATIC, mass=mass,
                material=nw.MAT_WOOD, dynamic=dynamic)


def write(stem, meshes, coll, inv=None):
    os.makedirs(MESHES, exist_ok=True)
    nw.build(os.path.join(MESHES, stem + ".nif"), "Hearthpuzzle_" + stem, meshes, coll, inv=inv)
    mn, mx = bbox(meshes)
    BOUNDS[stem] = {"min": mn, "max": mx}
    print(f"  {stem}.nif  {[round(mx[i] - mn[i], 1) for i in range(3)]}")


def main():
    textures()
    box = box_meshes()
    write("Box", box, collision(box, dynamic=False))
    write("BoxItem", box, collision(box, dynamic=True, mass=0.6))
    land = frame_meshes(False)
    write("FrameItem", land, collision(land, dynamic=True, mass=1.5))
    # the inventory art (STAT, no collision): the same models, turned so the inventory shows the picture
    write("BoxItemInv", turned(box, stood_up), None)
    for shape, w, h in BARE_SHAPES:
        bare = bare_meshes(w, h)
        write(os.path.join("Frames", shape + "_Bare"), bare, collision(bare, dynamic=False))
    json.dump({"bounds": BOUNDS, "picture": {"w": PIC_L[0], "h": PIC_L[1], "back": PIC_BACK}},
              open(os.path.join(ROOT, "tools", "bounds.json"), "w"), indent=1)


if __name__ == "__main__":
    main()
