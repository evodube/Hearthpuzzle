Hearthpuzzle 0.1.0
==================

Jigsaw puzzles in Skyrim, made from your own pictures and from screenshots you take in the game.

Requirements: SKSE64 and Address Library for SKSE Plugins for your game version (1.5.97 and 1.6). The plugin is
ESL-flagged. Finished puzzles hang in Hearthframe's 59 frames, which come with Hearthpuzzle: Hearthframe isn't needed.

Pictures: put png or jpg files in Data\SKSE\Plugins\Hearthpuzzle\Images. Press F11 in the game to take a
screenshot (without the HUD) for a puzzle; it's named after where you are.

Getting puzzles: general goods merchants have a couple for sale (new ones every few days), and now and then someone
killed was carrying one. Each box is one picture at one size: Small (48 pieces), Medium (108), Large (300) or
Extra Large (500).

Playing:
  - Use the puzzle in your inventory: a preview of the box follows your aim. Wheel turns it, left-click sets it down
    on a table or the floor, right-click or Esc cancels.
  - Activate the box: the game pauses and the pieces are tipped out onto a table.
  - Drag pieces with the left mouse button. Near a neighbour they snap together, and a group moves as one.
    Right mouse button (held): move the table. Wheel: zoom. Space: the picture faintly on the board.
    E: gather the edge pieces. F: see the whole table.
  - Esc (or "Stop for now") puts it away as it is: open the box again later and carry on. "Pack up" puts the box back
    in your pack, pieces and all.
  - Finished, "Frame it": the framed puzzle (seams and all) goes into your pack. Use it to hang it on a wall in one of
    Hearthframe's frames, the way Hearthframe hangs pictures: left-click hangs it, wheel or Left / Right size it,
    Shift with them changes the frame, Up / Down move it off the wall (Shift: big steps), right-click or Esc cancels.
    The puzzle is cut to the frame shape closest to its picture: Landscape, Square or Portrait.
  - Activate a hung puzzle for its frame menu: Change frame (pick from Hearthframe's frames of its shape), size,
    Closer / Further, Move, Take down.

Settings: Data\SKSE\Plugins\Hearthpuzzle.ini. Log: Documents\My Games\Skyrim Special Edition\SKSE\Hearthpuzzle.log

Source and license (GPL-3.0): https://github.com/evodube/Hearthpuzzle
Fonts (OFL): Barlow Condensed, Fondamento. Frame meshes and textures: Artisanix, by way of Hearthframe (CREDITS.txt).
