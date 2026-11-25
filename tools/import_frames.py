#!/usr/bin/env python3
# Hearthpuzzle - jigsaw puzzles from your own pictures in Skyrim Special Edition.
# Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
"""Copies Hearthframe's frames into Hearthpuzzle, so it needs nothing of Hearthframe's installed.

    python3 tools/import_frames.py <Hearthframe mod folder>

From <folder>: Meshes\\Hearthframe\\<stem>.nif, Textures\\ax\\paintings\\frame*.dds and
SKSE\\Plugins\\Hearthframe\\FramePreviews\\<stem>.png (the 59 frames of tools/frames.py; Artisanix art, see CREDITS.txt).
Writes:
  Data/meshes/Hearthpuzzle/Frames/<stem>.nif   texture paths moved (below); everything else byte for byte
  Data/textures/Hearthpuzzle/Frames/frame*.dds the frames' own textures
  assets/frame-previews/<stem>.png             the frame menu's pictures
Texture paths: textures\\ax\\paintings\\frame* -> textures\\Hearthpuzzle\\Frames\\frame*; the canvas under the picture
(textures\\ax\\paintings\\canvas*, which the DLL always replaces with the finished puzzle) -> our own placeholder and flat
normal map. (The NIF rewriting is Hearthframe's tools/rebase_meshes.py, same author.)
"""
import glob, os, shutil, struct, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import frames as hf

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def remap(path):
    low = path.lower().replace("/", "\\")
    pre = "textures\\ax\\paintings\\"
    if not low.startswith(pre):
        return path
    name = low[len(pre):]
    if name.startswith("frame"):
        return "textures\\Hearthpuzzle\\Frames\\" + name
    if name.startswith("canvas"):
        return "textures\\Hearthpuzzle\\flat_n.dds" if name.endswith("_n.dds") else "textures\\Hearthpuzzle\\picture_blank.dds"
    return path


def rebase(data):
    nl = data.index(b"\n") + 1
    o = nl
    ver, = struct.unpack_from("<I", data, o); o += 4
    o += 1  # endian
    uver, nblocks = struct.unpack_from("<II", data, o); o += 8
    bsver, = struct.unpack_from("<I", data, o); o += 4
    if ver != 0x14020007 or uver != 12 or bsver != 100:
        raise ValueError(f"not a Skyrim SE nif (ver {ver:#x}, user {uver}, bs {bsver})")
    for _ in range(3):  # author, process script, export script (short strings)
        o += 1 + data[o]
    ntypes, = struct.unpack_from("<H", data, o); o += 2
    types = []
    for _ in range(ntypes):
        n, = struct.unpack_from("<I", data, o); o += 4
        types.append(data[o:o + n].decode("latin1")); o += n
    btypes = [types[v & 0x7FFF] for v in struct.unpack_from(f"<{nblocks}H", data, o)]; o += 2 * nblocks
    sizes_at = o
    sizes = list(struct.unpack_from(f"<{nblocks}I", data, o)); o += 4 * nblocks
    nstr, _maxlen = struct.unpack_from("<II", data, o); o += 8
    for _ in range(nstr):
        n, = struct.unpack_from("<I", data, o); o += 4 + n
    ngroups, = struct.unpack_from("<I", data, o); o += 4 + 4 * ngroups
    header = bytearray(data[:o])
    blocks_start = o

    out_blocks, changes = [], []
    for t, sz in zip(btypes, sizes):
        block = data[o:o + sz]; o += sz
        if t == "BSShaderTextureSet":
            k, = struct.unpack_from("<I", block, 0)
            p = 4; texs = []
            for _ in range(k):
                n, = struct.unpack_from("<I", block, p); p += 4
                texs.append(block[p:p + n].decode("latin1")); p += n
            if p != len(block):
                raise ValueError("unexpected BSShaderTextureSet layout")
            new = [remap(x) for x in texs]
            changes += [(a, b) for a, b in zip(texs, new) if a != b]
            block = struct.pack("<I", k) + b"".join(struct.pack("<I", len(x)) + x.encode("latin1") for x in new)
        out_blocks.append(block)
    footer = data[o:]
    struct.pack_into(f"<{nblocks}I", header, sizes_at, *[len(b) for b in out_blocks])
    return bytes(header) + b"".join(out_blocks) + footer, changes



def main():
    src = sys.argv[1]
    meshes = os.path.join(ROOT, "Data", "meshes", "Hearthpuzzle", "Frames")
    textures = os.path.join(ROOT, "Data", "textures", "Hearthpuzzle", "Frames")
    previews = os.path.join(ROOT, "assets", "frame-previews")
    for d in (meshes, textures, previews):
        os.makedirs(d, exist_ok=True)
    used = set()
    for shape, style in hf.FRAMES:
        st = hf.stem(shape, style)
        data, changes = rebase(open(os.path.join(src, "Meshes", "Hearthframe", st + ".nif"), "rb").read())
        open(os.path.join(meshes, st + ".nif"), "wb").write(data)
        for _, new in changes:
            if new.lower().startswith("textures\\hearthpuzzle\\frames\\"):
                used.add(new.split("\\")[-1])
        shutil.copyfile(os.path.join(src, "SKSE", "Plugins", "Hearthframe", "FramePreviews", st + ".png"), os.path.join(previews, st + ".png"))
    # where the picture goes in each preview (image size, then the cut-out), Hearthframe's: the frame menu draws the
    # puzzle inside the frame with it
    holes = os.path.join(src, "SKSE", "Plugins", "Hearthframe", "FramePreviews", "holes.txt")
    if os.path.exists(holes):
        shutil.copyfile(holes, os.path.join(previews, "holes.txt"))
    for name in sorted(used):
        shutil.copyfile(os.path.join(src, "Textures", "ax", "paintings", name), os.path.join(textures, name))
    print(f"{len(hf.FRAMES)} frames, {len(used)} textures, {len(hf.FRAMES)} previews copied")


if __name__ == "__main__":
    main()
