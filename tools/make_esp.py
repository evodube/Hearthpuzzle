#!/usr/bin/env python3
# Hearthpuzzle - jigsaw puzzles from your own pictures in Skyrim Special Edition.
# Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
"""Generates Hearthpuzzle.esp (ESL-flagged, master Skyrim.esm, no scripts) and src/plugin/EspIds.h.

Records (local form IDs; the DLL finds them by these numbers in Hearthpuzzle.esp):
  ACTI 0x800       the puzzle box set down in the world ("Open": the table opens)
  ACTI 0xA00 + i   a finished puzzle hung in frame i (59: Hearthframe's frames, copied in by tools/import_frames.py;
                   "Examine"). (0x801 / 0x802 were Hearthpuzzle's first frames: not to be reused.)
  BOOK 0x900 + i   puzzle slot i (150): one puzzle each, its picture and size given by the DLL (the name is set at
                   load). "Reading" it in the inventory starts setting it down (or hanging it, once it's framed).

Form IDs must never change once released: new records go after the last one.
Header 1.70 / form version 44: loads on every version from 1.5.97 up.

Usage: python3 tools/make_assets.py && python3 tools/make_esp.py
"""
import json, math, os, struct, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import frames as hf

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PLUGIN = "Hearthpuzzle.esp"
OWN = 0x01000000          # one master (Skyrim.esm): our own records are 01xxxxxx in the file
VENDOR_ITEM_CLUTTER = 0x000914E9
HIGH_POLY_NOTE = 0x00097788  # STAT the book menu shows (a note): the DLL closes it straight away
ITM_BOOK_UP = 0x000C7A54     # SNDR pick-up sound

ID_BOX = 0x800
ID_FRAME_FIRST = 0xA00
ID_SLOT_FIRST, SLOTS = 0x900, 150  # 0x900-0x995 (0xA00 up is the frames)
ID_BARE_FIRST = 0xA40  # ACTI: a finished puzzle hung with no frame, one per shape
ID_ART_BOX, ID_ART_FRAME = 0xA48, 0xA49  # STAT: the puzzle items' inventory art (the box; the framed puzzle)


def sub(tag, data): return tag.encode() + struct.pack("<H", len(data)) + data
def zstr(s): return s.encode("cp1252") + b"\0"
def u8(v): return struct.pack("<B", v)
def u16(v): return struct.pack("<H", v)
def u32(v): return struct.pack("<I", v)
def i32(v): return struct.pack("<i", v)
def f32(v): return struct.pack("<f", v)
def record(tag, formid, payload, flags=0):
    return tag.encode() + struct.pack("<IIIIHH", len(payload), flags, formid, 0, 44, 0) + payload
def group(label, payload):
    return b"GRUP" + struct.pack("<I4sIIHH", 24 + len(payload), label.encode(), 0, 0, 0, 0) + payload


def main():
    bounds = json.load(open(os.path.join(ROOT, "tools", "bounds.json")))["bounds"]

    def obnd(stem):
        b = bounds[stem]
        return sub("OBND", struct.pack("<6h", *[int(math.floor(v)) for v in b["min"]], *[int(math.ceil(v)) for v in b["max"]]))

    def model(stem): return sub("MODL", zstr(f"Hearthpuzzle\\{stem}.nif"))

    count = 0
    acti = b""
    acti += record("ACTI", OWN | ID_BOX, sub("EDID", zstr("HP_Box")) + obnd("Box") + sub("FULL", zstr("Jigsaw Puzzle")) + model("Box") +
                   sub("RNAM", zstr("Open")))
    count += 1
    # the finished puzzle, hung in one of the frames (Hearthframe's, copied in: Data/meshes/Hearthpuzzle/Frames)
    hfb = json.load(open(os.path.join(ROOT, "tools", "hearthframe_bounds.json")))
    for i, (shape, style) in enumerate(hf.FRAMES):
        st = hf.stem(shape, style)
        b = hfb[st]
        acti += record("ACTI", OWN | (ID_FRAME_FIRST + i),
                       sub("EDID", zstr("HP_Frame_" + st)) +
                       sub("OBND", struct.pack("<6h", *[int(math.floor(v)) for v in b["min"]], *[int(math.ceil(v)) for v in b["max"]])) +
                       sub("FULL", zstr("Framed Puzzle")) + sub("MODL", zstr(f"Hearthpuzzle\\Frames\\{st}.nif")) + sub("RNAM", zstr("Examine")))
        count += 1

    # the finished puzzle hung with no frame at all, one per shape (tools/make_assets.py: <Shape>_Bare.nif)
    for k, (shape, _, _) in enumerate(hf.SHAPES):
        st = os.path.join("Frames", shape + "_Bare")
        acti += record("ACTI", OWN | (ID_BARE_FIRST + k),
                       sub("EDID", zstr("HP_Bare_" + shape)) + obnd(st) + sub("FULL", zstr("Puzzle")) +
                       sub("MODL", zstr(f"Hearthpuzzle\\Frames\\{shape}_Bare.nif")) + sub("RNAM", zstr("Examine")))
        count += 1

    books = b""
    for i in range(SLOTS):
        books += record("BOOK", OWN | (ID_SLOT_FIRST + i),
                        sub("EDID", zstr(f"HP_Puzzle{i + 1:02}")) + obnd("BoxItem") + sub("FULL", zstr("Jigsaw Puzzle")) + model("BoxItem") +
                        sub("DESC", zstr("A boxed jigsaw puzzle. Use it to set it down, then open the box to play.")) +
                        sub("YNAM", u32(ITM_BOOK_UP)) + sub("KSIZ", u32(1)) + sub("KWDA", u32(VENDOR_ITEM_CLUTTER)) +
                        # flags, type (0 book), teaches nothing, value, weight
                        sub("DATA", u8(0) + u8(0) + u16(0) + i32(-1) + u32(60) + f32(1.0)) +
                        # the inventory shows this (a book with none shows a stock book): the box; the DLL makes it the
                        # framed puzzle's once it's done
                        sub("INAM", u32(OWN | ID_ART_BOX)) + sub("CNAM", zstr("")))
        count += 1

    stats = b""
    for fid, edid, stem in ((ID_ART_BOX, "HP_BoxItemArt", "BoxItemInv"), (ID_ART_FRAME, "HP_FrameItemArt", "FrameItem")):
        stats += record("STAT", OWN | fid, sub("EDID", zstr(edid)) + obnd(stem) + model(stem) + sub("DNAM", f32(90.0) + u32(0)))
        count += 1

    groups = [("ACTI", acti), ("BOOK", books), ("STAT", stats)]
    next_id = ID_ART_FRAME + 1
    tes4 = (sub("HEDR", struct.pack("<fiI", 1.70, count + len(groups), next_id)) + sub("CNAM", zstr("evodube")) +
            sub("SNAM", zstr("Hearthpuzzle - jigsaw puzzles from your own pictures (needs Hearthpuzzle.dll)")) +
            sub("MAST", zstr("Skyrim.esm")) + sub("DATA", b"\0" * 8))
    esp = record("TES4", 0, tes4, flags=0x200) + b"".join(group(l, p) for l, p in groups)
    open(os.path.join(ROOT, PLUGIN), "wb").write(esp)

    L = ["// Hearthpuzzle - jigsaw puzzles from your own pictures in Skyrim Special Edition.",
         "// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).",
         "#pragma once", "// Generated by tools/make_esp.py - keep in sync with Hearthpuzzle.esp.", "",
         "namespace EspIds", "{",
         f'\tinline constexpr const char* kPlugin = "{PLUGIN}";',
         f"\tinline constexpr RE::FormID  kBox = 0x{ID_BOX:X};          // ACTI: a box set down",
         f"\tinline constexpr RE::FormID  kFrameFirst = 0x{ID_FRAME_FIRST:X};  // ACTI: framed, one per frame (Frames.h)",
         f"\tinline constexpr RE::FormID  kSlotFirst = 0x{ID_SLOT_FIRST:X};  // BOOK, one per puzzle",
         f"\tinline constexpr RE::FormID  kBareFirst = 0x{ID_BARE_FIRST:X};  // ACTI: hung with no frame, one per shape",
         f"\tinline constexpr RE::FormID  kArtBox = 0x{ID_ART_BOX:X};  // STAT: the inventory art, a boxed puzzle",
         f"\tinline constexpr RE::FormID  kArtFrame = 0x{ID_ART_FRAME:X};  // STAT: the inventory art, a framed one",
         f"\tinline constexpr int         kSlots = {SLOTS};",
         "}", ""]
    open(os.path.join(ROOT, "src", "plugin", "EspIds.h"), "w").write("\n".join(L))
    shapes_first = {}
    for i, (shape, _) in enumerate(hf.FRAMES):
        shapes_first.setdefault(shape, i)
    F = ["// Hearthpuzzle - jigsaw puzzles from your own pictures in Skyrim Special Edition.",
         "// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).",
         "#pragma once", "// Generated by tools/make_esp.py from tools/frames.py (Hearthframe's frames) - keep in sync with Hearthpuzzle.esp.", "",
         "namespace Frames", "{",
         f"\tinline constexpr int kShapeCount = {len(hf.SHAPES)};",
         f"\tinline constexpr int kFrameCount = {len(hf.FRAMES)};",
         "",
         "\t// A shape's picture (the SGPicture canvas) in game units; its frames are contiguous: index = first + style",
         "\tstruct Shape { const char* name; float canvasW; float canvasH; int first; int count; };",
         "\tinline constexpr Shape kShapes[kShapeCount] = {"]
    for name, w, h in hf.SHAPES:
        F.append(f'\t\t{{ "{name}", {w}f, {h}f, {shapes_first[name]}, {sum(1 for s_, _ in hf.FRAMES if s_ == name)} }},')
    F += ["\t};", "", "\tinline constexpr const char* kStyleNames[kFrameCount] = {"]
    F += [f'\t\t"{style}",' for _, style in hf.FRAMES]
    F += ["\t};", "", "\t// file names: meshes\\Hearthpuzzle\\Frames\\<stem>.nif, SKSE\\Plugins\\Hearthpuzzle\\FramePreviews\\<stem>.png",
          "\tinline constexpr const char* kStems[kFrameCount] = {"]
    F += [f'\t\t"{hf.stem(sh, st)}",' for sh, st in hf.FRAMES]
    F += ["\t};", "",
          "\tconstexpr int ClampShape(int a_shape) { return a_shape < 0 ? 0 : (a_shape >= kShapeCount ? kShapeCount - 1 : a_shape); }",
          "\tconstexpr int StyleCount(int a_shape) { return kShapes[ClampShape(a_shape)].count; }",
          "\tconstexpr int ClampStyle(int a_shape, int a_style) { const int n = StyleCount(a_shape); return a_style < 0 ? 0 : (a_style >= n ? n - 1 : a_style); }",
          "\tconstexpr int Index(int a_shape, int a_style) { return kShapes[ClampShape(a_shape)].first + ClampStyle(a_shape, a_style); }",
          "\tconstexpr int ShapeOf(int a_index) { for (int s = 0; s < kShapeCount; ++s) { if (a_index < kShapes[s].first + kShapes[s].count) { return s; } } return kShapeCount - 1; }",
          "\tconstexpr int StyleOf(int a_index) { return a_index - kShapes[ShapeOf(a_index)].first; }",
          "\tconstexpr float Aspect(int a_shape) { return kShapes[ClampShape(a_shape)].canvasW / kShapes[ClampShape(a_shape)].canvasH; }",
          "}", ""]
    open(os.path.join(ROOT, "src", "plugin", "Frames.h"), "w").write("\n".join(F))
    print(f"wrote {PLUGIN} ({len(esp)} bytes, {count} records) and src/plugin/EspIds.h")


if __name__ == "__main__":
    main()
