# Hearthpuzzle

An SKSE plugin for **Skyrim Special Edition / Anniversary Edition**: jigsaw puzzles made from your own pictures and from
screenshots you take in the game. Buy them from general goods merchants or find them on the people you kill, set the box
down on a table, open it and play: the game pauses and the pieces are tipped out on a table with real tabs and blanks,
snapping together as you fit them. Stop whenever you like and carry on later. Finished, it's framed (still looking
like a jigsaw) and hangs on a wall in one of [Hearthframe](https://github.com/evodube/Hearthframe)'s 59 frames, placed
and managed the way Hearthframe does it. The frames come with Hearthpuzzle (copied from Hearthframe by
`tools/import_frames.py`), so Hearthframe isn't needed.

See `assets/download/README.txt` for how to play, and `Hearthpuzzle.ini` for the settings.

## Building

GitHub Actions builds on every push (Windows, Visual Studio 2022, vcpkg) and runs the jigsaw tests on Linux. A commit
message with `[dist]` (or running the workflow by hand) puts the installable package on the `dist` branch.

The plugin file, meshes, textures and sounds are made by scripts (Python 3 + Pillow):

```
python3 tools/make_assets.py   # meshes (with collision) and textures, tools/bounds.json
python3 tools/import_frames.py <Hearthframe mod folder>   # the 59 frames: meshes (texture paths moved), textures, previews
python3 tools/make_esp.py      # Hearthpuzzle.esp + src/plugin/EspIds.h + src/plugin/Frames.h (form IDs never change once released)
python3 tools/make_sounds.py   # the table's sounds
```

The puzzle itself (`src/sim/Jigsaw.*`) is plain C++, tested without the game:

```
g++ -std=c++20 -O2 -Wall -Wextra -Werror -o build/jigsaw_test tests/jigsaw_test.cpp src/sim/Jigsaw.cpp && ./build/jigsaw_test
```

## License

GPL-3.0 (`LICENSE.txt`). Built on the plumbing of SkyrimYacht, SkyrimPainter and Hearthshop (same author, same license).
Third-party parts: CommonLibSSE-NG (GPL-3.0 with exceptions), Dear ImGui (MIT), stb (MIT / public domain),
Barlow Condensed and Fondamento fonts (SIL Open Font License 1.1). The tab shape follows Draradech's jigsaw generator.
The frame meshes and textures are Artisanix's (the "ax paintings" set, as shipped with Hearthframe); they are not covered
by the GPL (`CREDITS.txt`).
