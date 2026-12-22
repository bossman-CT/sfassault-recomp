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
| 3. Single files inside `.pac` and `.fpc` | studied ([below](#the-packed-files)), not built |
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

A larger file can be too large for its buffer. [Where the entries go](#where-the-entries-go) has the
sizes of the buffers for the packed files.

## The packed files

All numbers in these files are 32-bit and big-endian. Neither wrapper compresses its entries.
`python tools\pack_files.py check` reads all 158 `.pac` and 73 `.fpc` files of your disc, takes each
one apart and builds it again. Every one comes out with the same bytes.

### `.pac`: a chain of blocks

| Offset in a block | What it is |
|---|---|
| `0x00` | the name `NPAC`. The code that reads the packs does not compare it |
| `0x04` | the distance to the next block: `0x20` + the size, rounded up to 32. It is 0 in the last block |
| `0x08` | the size of the data. It is 0 in the last block |
| `0x0C` | the number of the block, from 0. In the last block it is the count, 0 or `0xFFFFFFFF` |
| `0x10` | 16 zero bytes |
| `0x20` | the data, then zeros up to a multiple of 32 |

The last block has no data. The chain has no table: a block is found from the one before it. The
158 files have 10,051 blocks together, at most 881 in one file, and 114 of them are empty.

### `.fpc`: a table and a chain

| Offset | What it is |
|---|---|
| `0x00` | the count of entries, without the last, empty block |
| `0x04` | the offset of each entry from the start of the file, then the offset of the last block |
| next multiple of 32 | the entries: a chain of `NPAC` blocks, as in a `.pac` |

- The offsets go up, and no space is between the entries.
- An entry can be a chain too.
- The most entries in one file are 64. This is also the length of the lists in the game's loader.

### An `.fpc` has copies

Many entries of an `.fpc` are copies of files that are also on the disc by themselves: 184 different
files, for example 39 `nud_pack`, 39 `tex_pack` and 22 `hit_pack` files. The other entries, such as
the models of the maps and the voices, are only in the `.fpc`.

A byte at `0x80386148` (sda-28632) says where the game reads from: 1 is an `.fpc`, 0 is the files by
themselves. The first story mission reads `fpc/s_01_01.fpc`, and not the files that it has copies of.
A versus match on Katina reads `fpc/s_02_01.fpc` in the same way.
**So a mod that replaces only a `nud_pack` file does nothing there.** Apart from sound, films
and code, both runs read only `nud_pack_00.pac`, `tex_pack_00.nut`, `ns_logos.nut` and `effect.efb` by
themselves.

### How the game reads an `.fpc`

One object reads all of them. Its pointer is at `0x8038614C` (sda-28628).

| Address | What it does |
|---|---|
| `0x800C4AF0` | opens a file and gets one buffer of `0x19000` bytes for the reads |
| `0x800C4C74` | runs each frame: the next step of the load |
| `0x800C50DC` | runs at the end of each read: copies the bytes to the entry's buffer |
| `0x800C53EC` | adds an entry to the list: its buffer and a function to call when it is complete |
| `0x800C535C` | the same for data that goes on to audio memory: the buffer is a ring of `0x19000`-byte parts |
| `0x800C54D8` | gives the size of the entry that comes next in the list |
| `0x800C551C` | the same for an entry further on |

1. It reads the first 32 bytes, for the count. Then it reads the table.
2. It reads the 32-byte header of an entry, then its data in parts of up to `0x19000` bytes.
3. It goes on with the next entry, in the order of the file. It does not seek.

The caller of the loader knows the order of the entries. It asks for the size of each one, gets a
buffer, and adds the entry to the list. That size comes from the table: the distance between two
offsets, less 32. But the number of bytes that the loader reads comes from the entry's header. So the
table and the headers must agree, and an entry cannot move to another place.

### How the game finds a block in a chain

`nud_pack` files are the example. `0x8001710C` runs when one is complete. It goes from block to block
by the distance at `0x04`, and with each block it takes the next number from a list in `main.dol`
(the table of lists is at `0x80221C7C`). That number is the model's number in the game. It stops at
the end of the chain or of the list. So:

- A block can have another size. Nothing else in the pack has its offset.
- The place of a block says which model it is. A block cannot be removed or added in the middle.
- A block more at the end has no number, so the game does not use it.

### Where the entries go

`main` gets one area of `0x634000` bytes at its start and parts it into the first three rows.

| Entries | Buffer | Size of the buffer | Check of the size | Code |
|---|---|---|---|---|
| `nud_pack` (models) | one area, one after the other | `0x4CC000` | yes | `0x80017958` |
| `hit_pack` (collision) | one area, one after the other | `0x140000` | yes | `0x80068420` |
| the tables (`.chd`) of sounds and voices | one area, one after the other | `0x28000` | yes | `0x80019344` |
| the samples of voices | the free part of the area of models, then audio memory | the free part, as a ring | the table's, before the samples | `0x80019344` |
| `tex_pack` (textures) | first the free part of the area of models, then each texture goes to one area for all textures. The models of the pack then use the free part | the free part, then `0x500000` with at most `0x400` textures | not for the free part. Yes for the area of textures | `0x80017958`, `0x800174CC`, `0x8017AF20`. `0x8000DE88` makes the area |
| other data of a level | the free part of the area of models, then audio memory from `0xB00000` | the free part | only of the free part, not of the audio memory | `0x800A94D4` |
| `mot_pack` (motions) | one area, one after the other | `0xCD000` or `0x7D000`, by the kind of level | yes | `0x800954EC` |
| `map_data` | one area, one after the other | set for each level | yes | `0x800715CC` |
| `sh_tpdata`, `sh_bpdata`, `sh_epdata`, `sh_hpdata`, `nk_enedm`, `comm` and others | a new one from the heap | the entry's size | the heap | `0x80104F84`, `0x80107498`, `0x80108E94`, `0x8010E6B8`, `0x801274EC`, `0x800B15AC` |
| `_vs_shot`, `_en_shot` and the like | a new one from the heap | **fixed**, `0x638` and `0x1448` | none | `0x8001F1BC` |
| `_rd*` | a variable at `0x802A50C0` | **fixed**, `0x1400` | none | `0x80020C78` |

If a check fails, the function returns -1 and the entry is not added to the list. The entries after
it then get the wrong data, because the loader goes by the order alone.

### How much is free

The largest use by one mission's `.fpc`, from the sizes of its entries:

| Area | Size | Largest use | Mission |
|---|---|---|---|
| models | `0x4CC000` | `0x49D260`, with `nud_pack_00` | `s_09_01` |
| collision | `0x140000` | `0x13A140` | `s_04_01` |
| textures | `0x500000` | `0x43CDA0`, without `tex_pack_00` | `s_03_01` |
| motions | `0xCD000` | `0x77D00` | `s_09_01` |

So `s_09_01` can have about 190 KB more models and `s_04_01` only about 24 KB more collision. In the
first mission, the heap has `0x1E1F60` bytes free, and `0x1C53E0` in one piece.

### What a changed entry does

Changed copies of `fpc/s_01_01.fpc`, with the route `fortuna` to frame 12000:

| Change | Result |
|---|---|
| built again without a change | the same frames |
| one model 64 KB larger | works. The load ends at another time, so the replay goes another way |
| 4 KB more on 42 entries, and on one block in each of 4 more, but not on the fixed-size ones | works. One of the 39 frames compared differs, by a few pixels |
| 4 models replaced by larger ones of the same pack | works, and one of 5 frames compared shows the change |
| the pixels of two texture packs changed, with the same sizes (to frame 8000) | works, and the picture shows it. The hit count is the same |
| headers of textures in one pack damaged | the game does not stop. The rest of that pack is not loaded, and its objects do not show |
| 4 KB more on 9 entries at the end, with fixed-size ones | the heap is damaged, and the picture is black |
| one model 5 MB larger, more than the area holds | the game stops with a memory fault |

`nud_pack_00.pac` with an entry 64 KB larger also works, to the title screen.

So a loader must know the areas and the fixed sizes, and refuse what does not fit before the game
starts. The game itself does not stop with a clear message.

### The tool

`tools\pack_files.py` reads the packs of your own disc image. It lists the entries of a pack and what
each one is a copy of, extracts an entry, and builds a pack with changed entries. It writes only below
`build\packs`. What it writes is game data: never commit, share or attach it.

## Test

```powershell
python tools\test_mods.py            # needs a build, your disc image, Pillow, and the routes title-short and fortuna
python tools\test_mods.py textures   # only the pictures
```

It makes test mods from your own disc, and test pictures from a texture dump, in `build\mods-test`.
It replays the start of routes hidden, and compares the state of the game's memory and the frames. The mods are game data: never commit or
attach them. gcn-recomp's `gcn_mods_test` tests the refused cases without a disc:

```powershell
ninja -C build gcn_mods_test
.\build\gcn_mods_test.exe
```

`tools\regress.ps1` replays routes, and a route's log says which mods it had. So your own mods never
change its result.
