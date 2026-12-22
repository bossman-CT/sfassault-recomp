# Mods

A mod replaces files of the game's disc: music, sounds, films, models and other data. It can also
replace the pictures that the game draws, and the game's text. Your disc image does not change. All mods are **off** until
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
- Two mods can change different entries of one packed file. Then the game uses both. If both change the
  same entry, the lower one wins. This is also so for two texts with the same key.
- The same order applies to pictures. **A mod's picture always wins over the texture pack's.** So a
  pack can change most of the game, and a small mod can change a few pictures on top of it.
- `Play.bat -Update` does not change the `mods` folder.
- The project has no mods. It does not host them, link to them or download them.

**Save files.** A mod can change how the game plays, and your progress goes to your usual memory
card. The game makes a backup of the card each time it starts (**Game > Save data**).

**Is a mod safe?** A mod holds data only. The game does not run programs, scripts or DLLs from a mod,
and it refuses links to files outside the mod's folder. A mod with a bad file can still make the game
stop. Use mods from people that you trust.

**Size.** The game keeps a fixed amount of memory for models, sounds and other data. The game checks the
known limits when it starts, before it uses a mod:

- If an entry does not fit, the game uses its own entry. If a mission's data does not fit together, that
  mission keeps all its own data. The page and the log say which file, which limit, and how much too large.
- For some data, the game cannot check the limit. Then the page shows "The game can stop with this mod"
  and the files. You can use the mod, but save your progress often.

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
| the pack has no entry 90 | A mod can only replace an entry. It cannot add one. |
| its name is not the number of an entry | Give the file the number of the entry as its name, for example `12.bin`. |
| fpc/s_09_01.fpc keeps the disc's data | The mods that are on are too large together for this mission. Turn one off. |
| it must have the size of the disc's | The game has a fixed place for this file. Make it the same size. |
| the game has no text with the key ... | A text mod can only change a text that the game has. Correct the key. |
| the game's font does not have the character ... | Use another character. [Which ones work](#change-the-text) |
| its texts for ... are ... too large together | Make some texts of that file shorter. Until then, that part keeps the game's text. |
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

A mod can have `files`, `textures`, `text` or more than one of them.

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

A file can have another size than the disc's. The game refuses a file that is too large for a limit that
it knows, but it does not know all of them. Test each larger file.

### Change one entry of a packed file

A `.pac` or `.fpc` file holds many entries, for example the models of a mission. To change some of them,
make a **folder** with the name of the packed file, and put only those entries in it:

```
files\
  nud_pack_31.pac\
    12.bin                 entry 12 of the pack
  fpc\s_01_01.fpc\
    41\
      3.bin                entry 3 of entry 41, which is a pack too
```

- The name of the file is the number of the entry, from 0. The ending can be anything.
- The file has only the entry's data. The game makes the rest of the packed file.
- An entry can have another size, but it must fit (**Size**, above). It cannot be empty.
- You cannot add an entry, remove one or change its place. The game knows an entry by its place.
- The pictures in a `.nut` file are not entries. Use `textures` for them, or replace the whole file.

To see the entries of a pack and their numbers, use the tool of the project with your own disc image. It
needs Python:

```powershell
python tools\pack_files.py list nud_pack_31.pac
```

```powershell
python tools\pack_files.py extract nud_pack_31.pac/12
```

It writes to `build\packs`. These files are the game's property: do not share them.

To change a 3D model, for example a person in the talk box, see [Make a 3D model](models.md).

### The missions have copies

A file in `fpc` holds copies of the models, textures, sounds and other data of its mission. A story
mission reads those copies, and a versus match reads the files themselves. You do not have to change the
copies: **the game makes your change in each copy too.**

- This applies to an entry, and also to a whole file. So a mod with a whole `nud_pack`, `tex_pack` or `se`
  file works in the story missions too. In version 0.3.0 a mission used its own copy.
- To change only one mission, name the entry in that mission's `.fpc`. In one mod, this counts more than
  the change of the other file.
- A few small files on the disc are the same as another file. The game cannot know which one a copy is
  of, so it does not change the copy. The page tells you, and you can name the entry in the `.fpc`.

`textures` has PNG or DDS pictures with the names that a texture pack uses, and it can have folders
in it. [Texture packs](texture-packs.md) tells you how to get the names and which files work. Use
`textures` for a few pictures: they load alone, and other mods can change other pictures of the same
file of the disc.

### Change the text

A `text` folder has new texts, for example for a translation. **A text mod is for your own use only. You must not
share it** ([Share a mod](#share-a-mod)). It can change the talk box, the cutscenes, the
briefings, the films, the menus and the results. The voices do not change.

```
mods\
  My texts\
    mod.txt
    text\
      any name.txt
```

1. Put your own disc image in `rom`.
2. Run the tool of the project. It needs Python:

   ```powershell
   python tools\text_files.py list
   ```

3. Copy `build\text\new-texts.txt` to the `text` folder of your mod. It has the keys of all texts.
4. Write each new text below its key. Read the game's own text in `build\text\game-texts.txt`.
5. Check the mod:

   ```powershell
   python tools\text_files.py check "mods\My texts"
   ```

A text file looks like this:

```
# A line that starts with # is a comment.
[0000_0000001]
The first row of the new text
The second row

[a_menu_key]
Press {icon 4} to go on
```

- Save the file as UTF-8. The name can be anything that ends with `.txt`, and you can use more than one file.
- A key with nothing below it keeps the game's text. You can also remove it from your file.
- The new text applies in every place that has the key. `[fpc/select.fpc : a_menu_key]` changes it in one
  file of the disc only, and counts more.
- `{icon 4}` and `{wide icon 2}` are the game's pictures of buttons and signs. `game-texts.txt` shows where the game has them.
- For a row that starts with `[` or `#`, write `\[` or `\#`. Write `\{` for `{` and `\\` for `\`.
  A row with only `\` is an empty row at the end.

**Characters.** The game's font has the letters of English, French, German, Spanish, Italian, Portuguese, Dutch
and the Nordic languages, with all accents. It does not have Polish, Czech, Turkish, Greek, Cyrillic or Asian
letters.

**Rows.** The game does not start a new row by itself. Start each row yourself, and compare its length with the
game's own text:

| Place | Rows |
|---|---|
| the talk box in a mission | 3 |
| a cutscene | 3 |
| a briefing | the name of the speaker, and 3 more |
| a film | 2 |
| the menus and the results | as many as the game's own text |

The game does not show more rows, and a row that is too long goes over the edge. The tool and the **Mods** page
tell you about such texts, but the game uses them.

**What does not change:** the goal of the mission and the other text on the loading screen, a few words in the menus
and some messages about the memory card, and words that are part of a picture,
for example in the pause menu. For a picture, use `textures`.

### Share a mod

**A mod that is made from the game's files or its text is for your own use only. You must not share it.**

- This includes each file of the game that you changed: a model, a picture, a sound or other data.
- It includes **every mod with a `text` folder**, also a translation in your own words. A translation is made
  from the game's script.
- The project has no mods. It does not host mods, and it does not link to them.

Share only work that is fully your own.

## Replays and online play

A recording of a run (`saves\inputs`) has the names of the mods and a checksum of their files and texts. A
replay uses the same mods, not the ones in your settings. If a mod is missing or different, the
log says so, and the replay can go wrong.

This also applies to a run that you recorded in version 0.3.0 with a mod for a file that has copies. The
mod now changes the copies too, so the checksum is different.

For online play, both players need the same mods with the same files. If they differ, the connection
stops with a message.

Pictures in `textures` do not change how the game plays. So a recording does not name them, and the
two players can have different ones. A replay draws the pictures of the mods that you have on now.

**Graphics > Textures > Texture pack memory** is the limit for the pictures of the pack and of all
mods together.

How it works: [the mod loader](dev/mods.md).
