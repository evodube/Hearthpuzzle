Hearthpuzzle
============

Jigsaw puzzles in Skyrim, made from your own pictures and from screenshots you take in the game.

Requirements: SKSE64 and Address Library for SKSE Plugins for your game version. One DLL for Skyrim SE 1.5.97 and
every 1.6 (Anniversary) release, Steam and GOG. Not Skyrim VR. The plugin is ESL-flagged.
Optional: SKSE Menu Framework, for an in-game settings page (otherwise the settings are in the INI).
Finished puzzles hang in Hearthframe's 59 frames, which come with Hearthpuzzle: Hearthframe isn't needed.

Pictures: put png or jpg files in Data\SKSE\Plugins\Hearthpuzzle\Images. Press F11 in the game to take a
screenshot (without the HUD) for a puzzle; it's named after where you are. Each picture becomes a puzzle once.

Getting puzzles: general goods merchants have a couple for sale (new ones every few days), and now and then someone
killed was carrying one. Each box is one picture at one size: Small (48 pieces), Medium (108), Large (300) or
Extra Large (500). You can keep up to 150 puzzles.

Playing (keyboard and mouse / controller):
  - Use the puzzle in your inventory: the box follows your aim. Wheel or LB / RB turns it, left-click or RT sets it
    down on a table or the floor, right-click, Esc or B cancels.
  - Activate the box: the game pauses and the pieces are tipped out onto a table.
  - Drag pieces with the left mouse button (controller: the left stick moves the pointer, A drags). Near a neighbour
    they snap together, and a group moves as one.
  - The table: right mouse button turns it, Shift + right button slides it, wheel zooms, T looks straight down,
    F resets the view. Controller: right stick turns it, LT + right stick slides it, LB / RB zoom, D-pad down looks
    straight down, D-pad up resets the view.
  - Space / Y: the picture faintly on the board. E / Back: gather the edge pieces. R / D-pad: the frame round the
    table. B / right stick click: the cloth under the pieces.
  - D / left stick click: the difficulty. Re-cut the puzzle to another size right there (if you've joined pieces,
    it starts over).
  - Esc / B (or "Stop for now") puts it away as it is: open the box again later and carry on. "Pack up" puts the box
    back in your pack, pieces and all.
  - Finished, it's framed in the table's frame and goes into your pack. Use it to choose a frame (or none) and hang
    it on a wall: left-click / RT hangs it, wheel or Left / Right (LB / RB) size it, Shift with them (D-pad) changes
    the frame, Up / Down move it off the wall, right-click, Esc or B cancels.
  - Activate a hung puzzle for its frame menu: change the frame, size, closer / further, move, take down.

Settings: Data\SKSE\Plugins\Hearthpuzzle.ini, or the Hearthpuzzle page in SKSE Menu Framework.
Translations: Data\Interface\Translations\Hearthpuzzle_<LANGUAGE>.txt, picked by the game's language (TRANSLATING.txt).
Log: Documents\My Games\Skyrim Special Edition\SKSE\Hearthpuzzle.log

Source and license (GPL-3.0): https://github.com/evodube/Hearthpuzzle
Frame meshes and textures: Artisanix, by way of Hearthframe. Music: "Around the Fire". Fonts: SIL OFL. See CREDITS.txt.
