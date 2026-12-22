# The model format

Issue #261. The guide for people who make mods is [models.md](../models.md). This page has the study and
how the tool works. All numbers in the files are big-endian. The facts come from the headers of all models
of the USA disc and from the code that loads and draws them.

## Where the models are

- The models are the `NUDC` entries of the `nud_pack_*.pac` files. An `.fpc` file has copies of whole
  packs ([the mod loader](mods.md)).
- The disc has 7,020 different ones, with 46.7 MB together.
- Each entry has a **model id**, a number that is the same in all packs. The table at `0x80221C7C` has, for
  each pack, the address of a list of 16-bit ids. A negative number ends the list.
- When a pack is in memory, `0x8001710C` gives each entry its id (`0x80160A74`). The draw functions find a
  model by its id (`0x80169320`). The number of models in memory has a maximum too.
- So a model keeps its id by its place in the pack. A mod can replace a model, but it cannot add one.

## The file

### Header, 32 bytes

| Offset | Type | Contents |
|---|---|---|
| 0 | 4 bytes | `NUDC` |
| 4 | u32 | size of the file |
| 8 | u8, u8 | version: 4, and 3. 35 models have an older second number: their materials have 40 bytes, and the game converts them |
| 10 | u16 | number of meshes |
| 16 | 4 f32 | a sphere around the model: x, y, z, radius |

### Mesh, 128 bytes for each, from offset 32

| Offset | Type | Contents |
|---|---|---|
| 0 | 4 f32 | a sphere around the mesh. The game does not draw a mesh whose sphere is out of view |
| 16 | u32 | flags. The top 4 bits move the mesh in depth |
| 20 | u32 | the kind of drawing |
| 25 | u8 | 1 if the game can keep the material's commands in the block of offset 120 |
| 26 | u8 | number of sets of texture coordinates |
| 27 | u8 | number of materials, 8 at most |
| 28 | u32 | table of the sets: 8 bytes for each, with an offset, a u16 count and the type |
| 32 | u32 | materials, 32 bytes for each |
| 36 | u32 | joints, or 0 |
| 40 | floats | colours of the mesh, and other settings |
| 88 | u32, u32 | triangle strips, and their size, a multiple of 32 |
| 96 | u32, u16, u16 | positions: offset, count and type. 3 f32 for each |
| 104 | the same | normals, 3 f32 |
| 112 | the same | colours, 4 bytes (RGBA) |
| 120 | u32, u16 | an empty block of 320 bytes, which the game fills with commands, or 0 |

The game writes to some other bytes when it loads the model. They are 0 in the file.

### Strips

- All 405,470 primitives are triangle strips: the byte `0x98`, a u16 count, then the corners. Zeros fill the
  end. No other kind of command is in them.
- A corner has one u16 index for each kind of data that the mesh has, in the order position, normal, colour,
  then each set of texture coordinates. A set with a count of 0 has an index too.
- So a mesh can have 65,535 of each kind.
- The front of a triangle is anticlockwise, as in glTF.

### Material, 32 bytes

| Offset | Type | Contents |
|---|---|---|
| 0 | u32 | the kind. Bits 8 to 11 choose texture coordinates that the game makes, for example for a shine |
| 4 | u32 | the number of a texture |
| 8 | u32 | repeat and filter |
| 16 | u32 | bits for the blocks at offset 20 |
| 20 | u32 | blocks: bit 0, the size of the texture, which the game can also move (24 bytes). Bit 1, its speed (24). Bits 2 and 3, others (8 each) |
| 24 | 8 bytes | others. Offset 25 is the set of texture coordinates |

A texture's number is in the `GIDX` part of its header in a `.nut` file. `Picture` in the tool has the
header, the formats and the palettes. A few numbers are used twice, for different pictures in different packs.

### Joints

The block has 560 bytes, and most of them are room for the game:

| Offset | Contents |
|---|---|
| 0 | 8 joint numbers, 1 byte for each. 255 is an empty place |
| 528 | weights: offset, count, type. 4 f32 for each position |
| 536 | places: offset, count, type. 4 u16 for each position, each a place in the 8 joint numbers |

- 288 meshes have joints. The largest joint number is 32.
- The vertices are where they are in the model at rest. The game gives one matrix for each joint, and that
  matrix already includes the way back from the joint's place at rest. **So the model does not have the places
  of the joints.** This study did not find them. A lead: `0x80092FB8` multiplies two lists of matrices of one
  object, at offsets 72 and 1800, with room for 36 joints each. The second one is probably the way back.
- Positions and normals have the same count here, and share their numbering (`0x8016110C`).
- The larger weights come first. The first weight of 0 ends the list.
- The loader makes groups of vertices with the same joints. So the tool sorts the vertices by joints.

### Order in the file

First the header and all meshes. Then, for each mesh: strips, positions, normals, colours, texture
coordinates, the block of 320 bytes, the table of the sets, weights, places, the block of joints, the
blocks of the materials, and the materials. The first seven start at a multiple of 32, the others at a
multiple of 8. `write_model` does this, and gives the same bytes for all 6,952 models of version 4.3 that
have all their data.

## Shapes

26 entries have a header with a size that is larger than the entry. They have only the positions and the
normals, and no strips. Each is a second shape of a model one or two entries before it, with the same
counts. All are faces with an open mouth.

`0x80163878` and `0x80164184` mix a model and its shape, and draw the result with the strips of the first.
**So both must have the same vertices in the same order.** The tool puts the two in one `.glb`, as a shape
key, and builds both again from it. Its second file has all the data of a model, not only the positions.

## The talk box

`0x800B3B38` draws the speaker of the talk box as a 3D model, into a picture of 69 x 65 pixels, and then
draws that picture on the screen. The table at `0x802498B4` decides the models. It has 24 bytes for each
speaker:

| Offset | Type | Contents |
|---|---|---|
| 0 | s32 | id of the head |
| 4 | s32 | id of the face, or -1 |
| 8 | s32 | id of the open mouth |
| 12 | 2 f32 | how far the texture moves for closed eyes, across and down |
| 20 | f32 | scale |

- The voice's level (`0x800C3D54`, [lip-sync](lip-sync.md)) sets how much of the open mouth the face gets.
- For a blink, the game moves the texture of the materials with bit 0 (`0x80160D18`). In most faces this is
  `mesh1`, the eyes. The texture has the open eyes and the closed eyes, and the move goes from one to the other.

| Speaker | Head, face, shape | Packs |
|---|---|---|
| 1 Fox | 8034, 8035, 8036 | 31 to 40 |
| 2 Falco | 1797, 1798, 1799 | 31 to 40 |
| 3 Krystal | 1785, 1786, 1787 | 31 to 40 |
| 4 Slippy | 1822, 1823, 1824 | 31 to 40 |
| 5, 46 Peppy | 8060, 8061, 8062 | 31 to 40 |
| 6, 47 General Pepper | 8057, 8058, 8059 | 37, 40 |
| 7 Beltino | 1779, 1780, 1781 | 38 |
| 8 Wolf | 8087, 8088, 8089 | 33, 37, 38, 40 |
| 9 Panther | 8051, 8052, 8053 | 33, 37, 38, 40 |
| 10 Leon | 8048, 8049, 8050 | 33, 37, 38, 40 |
| 11, 40, 48 Pigma | 1815, 1816, 1817 | 32, 34, 35, 40 |
| 13, 27, 32 to 35, 44, 45 Oikonny's soldiers | from 697 to 714 | 31, 33 |
| 15, 26, 49 without a face | 5707, 1814, 1808 | 40, 34, 34 |
| 16 Oikonny | 1811, 1812, 1813 | 31 |
| 20, 50 ROB | 688, 687, 689 | 31 to 40 |
| 21, 28, 30, 41 to 43 Corneria's soldiers | from 8074 to 8082 | 38 |
| 23 a second one like Fox | 8045, 8046, 8047 | 40 |
| 36 Pigma, changed | 597, 598, 599 | 35 |

- The persons are known from the models themselves. Speakers 12 and 24 have ids that no pack has.
- Pack 31 is for mission 1, pack 32 for mission 2, and so on to pack 40.
- **The missions do not use these models for anything else.** Of the ids of the main persons, the code and
  the tables of the game have only this table. Peppy's head is the exception: `mb01b.rel` uses it too.
- A head has 60 to 120 positions, and a face 130 to 190. That is the reason for the look at a high
  resolution. The picture's size of 69 x 65 is a second reason. The port already draws it larger
  ([widescreen](widescreen.md)).

## Limits

| Limit | Value | Who checks it |
|---|---|---|
| positions, normals, colours or texture coordinates of a mesh | 65,535 | the tool: it makes more meshes |
| meshes of a model | 65,535. The disc has 79 at most | nobody |
| joints of a mesh | 8 | the tool: it makes more meshes |
| joints of a vertex | 4 | the tool: it uses the 4 largest weights |
| materials of a mesh | 8. The disc has 6 at most | the base has the materials, so they are right |
| all models of a mission | `0x4CC000` bytes. `s_09_01` uses `0x49D260` | the mod loader |
| vertices with joints, in one frame | 32 models, and `0x4B000` bytes in a mission: 12 for a position and 12 for a normal | nobody, see below |

- The largest model of the disc has 6,546 positions, and the largest mesh has 3,684.
- The buffer for the vertices with joints has `0x96000` bytes in a mission, and each frame uses one half of
  it. But `0x80092FB8` compares with the whole size. So too many vertices can write past the end.
- Another path of the game's start gives this buffer `0x10000` bytes. This study does not say which screens
  use it.
- A strip that the tool makes is about as good as one of the disc: all models built again have 1 % fewer bytes.

## The tool

`tools/model_files.py` needs only Python.

| Command | What it does |
|---|---|
| `list` | the models of a pack, with their counts |
| `export` | one model as `.glb`, with its pictures |
| `build` | a `.glb` to a mod folder, with the new model in each pack that has the base |
| `check` | the round trip of all models of the disc |

- **The base has what glTF does not have**: the flags, the kinds of the materials, and the movement of
  textures. A material's name, `mesh0` and so on, connects a part of the `.glb` with a mesh of the base.
- `build` compares each part with the base's mesh, with 4 decimals. If the triangles are the same, it keeps the
  mesh. If all are the same, the result is the file of the disc. `--rebuild` makes each mesh again, as a test.
- New spheres hold the new vertices. An old sphere stays if it is large enough, since an animated model needs
  the room.
- The pictures have the names that a texture pack uses. For 107 textures of a dump from the port, all with a
  file on the disc, the names are the same.
- A palette of 32-bit colours is in two halves, and the port sees two textures. So a texture pack cannot
  replace such a picture by one file.

## Test

```powershell
python tools\test_models.py          # made-up models, no disc needed
```

```powershell
python tools\model_files.py check    # your disc: about 2 minutes
```

`check` reads and writes each model, and compares the bytes. Then it goes to glTF and back, two times: one
time as a player does, which must keep each mesh, and one time with `--rebuild`, which must have the same
triangles.

| Models | Result |
|---|---|
| 6,952 | the same bytes, and the same triangles after glTF |
| 26 | shapes: tested with their models |
| 35 | an older version: the tool only reads them |
| 7 | data past the end of the entry: the tool refuses them |

### In the game

These runs used the mod loader for entries of packs (#224, step 3), and replayed routes hidden. Each run was
compared with a run without mods, one frame of every 60 or 100:

| Mod | Route | Result |
|---|---|---|
| 194 models of mission 1, all made again | `fortuna` to 7200 | 89 of 119 frames the same. In the others, at most 164 of 286,720 pixels differ, at edges |
| 1,016 models of mission 2 without joints, made again | `katina` to 14000 | 137 of 139 frames the same. In the others, no color differs by more than 6 of 255 |
| 6 models of mission 2 with joints, made again | `katina` to 14000 | 108 of 139 frames the same. In the others, at most 48 pixels differ by more than 8 of 255 |
| the same 6, with 5 joints for each mesh at most, so 42 meshes and not 27 | `katina` to 14000 | the same as the disc's models with zeros added to the same size, but for at most 45 pixels |
| Fox's head and face with 4 times the triangles | `fortuna` to 7200 | the talk box shows the new face, and the mouth moves |

- **A mod with larger models can change how long a mission loads**, by a frame. Then a replay without that mod
  goes out of step. The fourth test needed models of the same size to compare for this reason.
- The blue area in the talk box, when the speaker changes, is in the game without mods too.

### Not tested

- No file went through Blender or another 3D program: this PC has none. The tests change the `.glb` file by
  themselves.
- No model from new work, without a base from the disc.
- Versus matches with new models.
