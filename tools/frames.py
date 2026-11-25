# Hearthpuzzle - jigsaw puzzles from your own pictures in Skyrim Special Edition.
# Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
"""Hearthframe's frames (the same catalog as Hearthframe's tools/catalog.py, same author): framed puzzles hang in them.

The meshes are Hearthframe's own (meshes\\Hearthframe\\<Shape>_<Style>.nif, Artisanix art shipped with Hearthframe):
Hearthpuzzle doesn't ship them, it has activators of its own that point at them, so Hearthframe must be installed.
Each mesh's picture is the "SGPicture" shape, its front toward +Y, its back at y = 0.
tools/hearthframe_bounds.json is Hearthframe's tools/frames.json (each mesh's bounds).
"""
SHAPES = [("Landscape", 52.0, 32.0), ("Square", 32.3, 32.0), ("Portrait", 32.3, 45.9)]
LC = ["Driftwood", "Black Marble", "Grey Marble", "Birch", "Pale Birch", "Moss Grey", "Weathered Oak", "Dark Oak", "Rough Pine", "Gnarled Elm"]
FRAMES = []
for n in LC:
    FRAMES.append(("Landscape", "Rustic " + n))
for n in ["Blue, Copper Trim", "Blue, Gold Trim", "Oak, Blue Trim", "Painted Blue", "Terracotta", "Olive, Gold Trim", "Painted Taupe",
          "Teal, Copper Trim", "Green, Gold Trim", "Umber, Green Trim"]:
    FRAMES.append(("Landscape", "Painted " + n if not n.startswith("Painted") else n))
for n in ["Carved Ebony", "Carved Walnut Knotwork", "Carved Oak", "Mahogany", "Blackwood Knotwork", "Amber Burl", "Distressed Walnut",
          "Golden Teak", "Dark Walnut Knotwork"]:
    FRAMES.append(("Landscape", "Noble " + n))
for n in LC:
    FRAMES.append(("Square", "Rustic " + n))
for n in ["Dark Walnut", "Walnut", "Walnut, Blue Inlay", "Black, Gold Inlay", "Blackened Oak", "Honey Oak", "Golden Oak", "Cherry", "Rosewood", "Ebony"]:
    FRAMES.append(("Square", n))
for n in ["Olive Burl", "Dark Burl", "Burl, Pale Trim", "Pine, Blue Trim", "Pine", "Knotty Pine", "Red Cedar", "Smoked Oak", "Mahogany", "Black Walnut"]:
    FRAMES.append(("Portrait", n))


def stem(shape, style):
    return shape + "_" + "".join(ch for ch in style.title() if ch.isalnum())
