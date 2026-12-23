# Texture packs

The game can draw with the textures of a texture pack in Dolphin's format instead of its own.
The default is **Original**: the game's own textures, with no change.

## Use a pack

1. Close the game.
2. Make a folder with the name `textures` in the project folder, beside `Play.bat`.
3. Extract the pack into its own folder in `textures`, for example `textures\My pack`.
4. Start the game and press **F1**.
5. In **Graphics > Textures > Texture pack**, select the pack.
6. Close the menu. The pack shows after the menu closes.

To go back to the game's own textures, select **Original** in the same place.

- The game looks for packs once, when it starts. After you add a pack, start the game again.
- The game also looks in a `textures` folder beside `sfassault.exe`.
- A pack can have folders in it. The game reads all of them.
- A texture shows the game's own picture until the pack's picture is ready. The game does not
  stop to load.
- `Play.bat -Update` does not change the `textures` folder.
- A [mod](mods.md) can have pictures too. A mod's picture wins over the pack's.
- The project has no packs and does not download them.

**Texture pack memory** sets how much graphics memory a pack can use. The default is 1024 MB.
At the limit, the pictures that the game did not draw for the longest time go first. If a large
pack shows the game's own textures in some places, set a higher limit. If your graphics card has
little memory, set a lower limit.

## Pack files

The names are the names that Dolphin gives to dumped textures:

`tex1_<width>x<height>[_m]_<texture hash>[_<palette hash>]_<format>.png`

- The width and the height are those of the game's texture. The picture in the file can be
  larger, up to 8192 x 8192.
- `$` in the place of a hash matches every value.
- `_mip1`, `_mip2` and so on at the end of the name are the smaller sizes of the same picture.
  You do not need them: the game makes the smaller sizes of a PNG.
- A PNG or a DDS works. A DDS can have BC1, BC2, BC3, BC7 or 32-bit color, with or without
  smaller sizes. If both files are there, the game uses the DDS.
- DDS with BC7 loads fastest and uses a quarter of the memory of a PNG.
- Some packs have empty smaller sizes in a DDS. The game does not use those sizes. In v0.3.0 they
  made textures black.

A pack for another version of the game can have different names. Then some of the textures or all
of them stay Original.

## If a texture does not show

Start the game from a terminal. A line that starts with `[textures]` gives the reason for each
file that the game cannot use, for example a damaged file. The game then draws its own texture.

These pictures do not change:

- films,
- pictures that the game makes from the screen,
- pictures with buttons in them, when **Controls > Button prompts** is **Match my controller**.
  Select **Original** there to see the pack's pictures.

## Make a pack

1. Turn on **Developer > Options > Show developer options**.
2. Turn on **Developer > Textures > Dump textures**.
3. Play the part of the game that you want to change.
4. Turn the option off.

The game writes each texture that it draws to `saves\texture-dump\GF7E01\`, with the name that a
pack needs. Change the pictures and put them in a folder in `textures`.

**Do not share a dump.** The pictures in it are the game's artwork.

**A mod that is made from the game's files or its text is for your own use only. You must not share it.**
The same is true for a texture pack with pictures that you made from a dump ([Share a mod](mods.md#share-a-mod)).

How it works: [gcn-recomp's graphics.md](../gcn-recomp/docs/graphics.md), "Texture packs".
