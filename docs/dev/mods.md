# The mod loader

Issue #224. The player's guide is [mods.md](../mods.md). The design for all steps is
[a comment on the issue](https://github.com/bossman-CT/sfassault-recomp/issues/224#issuecomment-7937848736).
The loader is in gcn-recomp and has nothing about this game in it: its `docs/mods.md` has the
mechanism, the checks and the log's format.

## What is built

| Step | State |
|---|---|
| 1. Whole files of the disc | done |
| 2. The `textures` folder of a mod, through the loader of the texture packs (#14) | done |
| 3. Single files inside `.pac` and `.fpc` | to do, needs a study of the formats |
| 4. Text | to do, needs a study of where it is |

Code is not planned. The game's 23 `.rel` files and `main.dol` are recompiled at build time, so a
changed copy could not run.

## This game's disc

It has 962 files. All of them are found by path through the file table in memory, so a new offset
and a new length there are enough.

| Files | What they are |
|---|---|
| `bgm/*.dsp` | music, 76 tracks |
| `se/*.cbd`, `.chd`, `.c3d` | sound effects and voices: the samples and their two tables |
| `movie/*.sfd` | films |
| `nud_pack_*.pac`, `tex_pack_*.nut`, `mot_pack_*.mot`, `hit_pack_*.pac` | models, textures, motions and collision, by number |
| `fpc/*.fpc` | packs for each mission |

The sizes of the game's own buffers are not known. A larger file can be too large for its buffer.

## Test

```powershell
python tools\test_mods.py            # needs a build, your disc image, Pillow, and the routes title-short and fortuna
python tools\test_mods.py textures   # only the pictures
```

It makes test mods from your own disc, and test pictures from a texture dump, in `build\mods-test`, replays the start of routes hidden, and
compares the state of the game's memory and the frames. The mods are game data: never commit or
attach them. gcn-recomp's `gcn_mods_test` tests the refused cases without a disc:

```powershell
ninja -C build gcn_mods_test
.\build\gcn_mods_test.exe
```

`tools\regress.ps1` replays routes, and a route's log says which mods it had. So your own mods never
change its result.
