# Mods

A mod replaces files of the game's disc: music, sounds, films, models and other data. It can also
replace the pictures that the game draws. Your disc image does not change. All mods are **off** until
you turn them on, and with no mods the game is exactly the original.

A [texture pack](texture-packs.md) also changes the pictures, and you can use it together with mods.

## Use a mod

1. Close the game.
2. Make a folder with the name `mods` in the project folder, beside `Play.bat`.
3. Extract the mod into its own folder in `mods`, for example `mods\Quiet menus`. The file
   `mod.txt` must be directly in that folder.
4. Start the game and press **F1**.
5. In **Mods**, select the box of the mod.
6. Select **Restart the game**. A mod starts to work, or stops, only when the game starts.

- The game looks for mods once, when it starts. It also looks in a `mods` folder beside
  `sfassault.exe`.
- **Up** and **Down** set the order. If two mods replace the same file, the lower one wins. The
  page and the log say which one.
- The same order applies to pictures. **A mod's picture always wins over the texture pack's.** So a
  pack can change most of the game, and a small mod can change a few pictures on top of it.
- `Play.bat -Update` does not change the `mods` folder.
- The project has no mods and does not download them.

**Save files.** A mod can change how the game plays, and your progress goes to your usual memory
card. The game makes a backup of the card each time it starts (**Game > Save data**).

**Is a mod safe?** A mod holds data only. The game does not run programs, scripts or DLLs from a mod,
and it refuses links to files outside the mod's folder. A mod with a bad file can still make the game
stop. Use mods from people that you trust.

## If a mod does not work

The **Mods** page shows the reason below the mod. For more, start the game from a terminal and look
for lines that start with `[mods]`.

| Message | What to do |
|---|---|
| it has no mod.txt | The mod is one folder too deep, or it is not a mod for this game. Look for `mod.txt`. |
| line 3 of mod.txt is not "key = value" | Correct that line, or ask the author. |
| it is for another game or version | The mod does not work with the USA version of the game. |
| the disc has no file with this path | The file has a wrong name or is in a wrong folder. |
| it is the game's code | A mod cannot replace `.rel` or `.dol` files. |
| it is a link | Put the file itself in the folder. |
| its name is not a texture's | The picture needs the name that the game gives to the texture. |

If a picture is damaged, a line that starts with `[textures]` gives the reason. The game then draws
its own texture.

If the game stops when a mod is on, turn the mod off. If you cannot get to the menu, move the mod's
folder out of `mods`.

## Make a mod

```
mods\
  Quiet menus\
    mod.txt
    files\
      bgm\A00000.dsp
    textures\
      tex1_64x64_0123456789abcdef_14.png
```

A mod can have `files`, `textures` or both.

`files` has the same folders and names as the disc. Each file in it replaces the disc's file at the
same path. Capital letters do not matter. Dolphin shows the disc's files and can extract them: open
the game's **Properties**, then **Filesystem**.

`mod.txt` is a text file (UTF-8) with one `key = value` on each line:

```
name = Quiet menus
version = 1.0
author = Your name
description = Softer music in the menus.
game = GF7E01
```

- `name` is necessary. The other lines are optional.
- `game` is the disc's ID. With it, the game refuses the mod on another version.
- A line that starts with `#` is a comment.

A file can have another size than the disc's. But the game keeps a fixed amount of memory for some
files, and a file that is too large can stop the game. Test each larger file.

A replaced file is replaced as a whole. The files with many models or pictures in them (`.pac`,
`.fpc`, `.nut`) are one file each, so two mods that change the same one do not work together.

**The missions have their own copies.** A file in `fpc` holds copies of the models, textures and other
data of its mission, and the game reads those copies. If you replace only a `nud_pack`, `tex_pack`,
`hit_pack` or `mot_pack` file, a mission can stay as it was. Replace the mission's `.fpc` file too.

`textures` has PNG or DDS pictures with the names that a texture pack uses, and it can have folders
in it. [Texture packs](texture-packs.md) tells you how to get the names and which files work. Use
`textures` for a few pictures: they load alone, and other mods can change other pictures of the same
file of the disc.

**Do not share a mod that has files made from the game's files.** They are the game's property, and
this includes files that you changed. Share only work that is fully your own.

## Replays and online play

A recording of a run (`saves\inputs`) has the names of the mods and a checksum of their files. A
replay uses the same mods, not the ones in your settings. If a mod is missing or different, the
log says so, and the replay can go wrong.

For online play, both players need the same mods with the same files. If they differ, the connection
stops with a message.

Pictures in `textures` do not change how the game plays. So a recording does not name them, and the
two players can have different ones. A replay draws the pictures of the mods that you have on now.

**Graphics > Textures > Texture pack memory** is the limit for the pictures of the pack and of all
mods together.

How it works: [the mod loader](dev/mods.md).
