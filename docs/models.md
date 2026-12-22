# Make a 3D model

`tools\model_files.py` takes a model from your own disc image and writes it as a `.glb` file. You can
change that file in a 3D program such as Blender. Then the tool makes a mod with the new model.
[Mods](mods.md) tells you how to use a mod.

**A mod that is made from the game's files or its text is for your own use only. You must not share it.**
This includes the files that this tool writes and each model that you made from one of them
([Share a mod](mods.md#share-a-mod)). Share only a model that is fully your own work. The project has no models.

## What you need

- your own disc image in `rom`, and Python 3.10 or later
- the project folder with `tools`, from the source code
- a 3D program that opens and saves glTF 2.0 (`.glb`)

## Change a model

1. Open a terminal in the project folder.
2. List the models of a pack:

   ```powershell
   python tools\model_files.py list nud_pack_31.pac
   ```

3. Export one model. The number after the pack is the number of the entry:

   ```powershell
   python tools\model_files.py export nud_pack_31.pac/77
   ```

4. Import `build\models\nud_pack_31.pac\77.glb` in your 3D program.
5. Change the model, and export it as `.glb` below `build`, for example `build\models\fox.glb`.
6. Build the mod. `--base` is the model that the new one replaces:

   ```powershell
   python tools\model_files.py build build\models\fox.glb --base nud_pack_31.pac/77
   ```

7. Copy the folder `build\models\mods\fox` to `mods`.
8. Start the game, press **F1**, and select the mod in **Mods**.

Many models are in more than one pack, for example one for each mission. The tool writes the new model
to each pack that has the same one. `--only` writes it to one pack.

## The people who talk

The talk box draws its own models. Nothing else in the missions uses them, so a new one changes only the
talk box. The exception is Peppy's head, which one more mission scene uses. Each person has two models:

- **the head**: the back of the head, the ears and similar parts
- **the face**: this one has a shape key with the name `shape`, which is the open mouth. The game mixes
  the two shapes with the level of the voice

| Person | Head | Face | Missions |
|---|---|---|---|
| Fox | `nud_pack_31.pac/76` | `nud_pack_31.pac/77` | all |
| Falco | `nud_pack_31.pac/25` | `nud_pack_31.pac/26` | all |
| Krystal | `nud_pack_31.pac/22` | `nud_pack_31.pac/23` | all |
| Slippy | `nud_pack_31.pac/33` | `nud_pack_31.pac/34` | all |
| Peppy | `nud_pack_31.pac/82` | `nud_pack_31.pac/83` | all |
| ROB | `nud_pack_31.pac/1` | `nud_pack_31.pac/0` | all |
| Oikonny | `nud_pack_31.pac/30` | `nud_pack_31.pac/31` | 1 |
| Pigma | `nud_pack_32.pac/32` | `nud_pack_32.pac/33` | 2, 4, 5, 10 |
| Wolf | `nud_pack_33.pac/118` | `nud_pack_33.pac/119` | 3, 7, 8, 10 |
| Panther | `nud_pack_33.pac/112` | `nud_pack_33.pac/113` | 3, 7, 8, 10 |
| Leon | `nud_pack_33.pac/109` | `nud_pack_33.pac/110` | 3, 7, 8, 10 |
| General Pepper | `nud_pack_37.pac/178` | `nud_pack_37.pac/179` | 7, 10 |
| Beltino | `nud_pack_38.pac/24` | `nud_pack_38.pac/25` | 8 |

[The table in the study](dev/models.md#the-talk-box) has the others.

**The eyes** are a part of the face, `mesh1` for most persons. For a blink, the game moves the texture on that
part to a picture of closed eyes. So keep the eyes in that part, and keep their place in the UV map.

Change the head and the face together: their edges must fit. To put both in one mod, give both the
same folder with `--out build\models\mods\Fox`.

## Rules

**The name of a material is important.** A model has parts, `mesh0`, `mesh1` and so on, and each part has
a material with the same name. The game needs settings that glTF does not have, for example how a part
shines. The tool takes them from the part of the base with that name.

- Give new parts one of the names of the base. `mesh3.001` counts as `mesh3`.
- A part that did not change keeps the game's data, byte for byte.
- A part that is not in the file is not in the new model.
- The game draws the parts in the order of their numbers. This is important for glass and other parts that
  you can see through.

| Subject | Rule |
|---|---|
| Pictures | A model uses the textures that its base uses. The pictures in the `.glb` are only for you to see. To change one, put it in the `textures` folder of the mod. The picture's name in the `.glb` is the name that the file needs |
| Texture coordinates | Each part needs as many UV maps as its base |
| Vertex colours | They make a part lighter or darker, and many parts have their shadows in them. If they are missing, the tool uses one colour for the part. In Blender 4.2 or later, set **Data > Mesh > Vertex Color** to **Active** when you export |
| Normals | If they are missing, the tool makes smooth ones |
| Joints | A vertex moves with 4 joints at most. Keep the names `joint0`, `joint1` and so on. You cannot add one |
| Shape key | Keep the name's place: the tool uses the first shape key. Without one, the mouth does not move |
| Size | 65,535 vertices for each part, and as many parts as necessary. The memory of the game is the real limit: see below |
| Compression | Export without Draco or Meshopt |

**The places of the joints are not the game's.** The tool puts each joint in the middle of the vertices
that move with it. The game has its own places, and the tool does not read yours. So you can change the
weights, but you cannot move a joint.

**How large can a model be?** All models of a mission share 5,029,888 bytes, and the largest mission uses
4,837,984 of them. When the game starts, it checks the sum. If a mission's models do not fit, the
mission keeps its own ones, and the **Mods** page says so. A head and a face with 4 times the triangles need
about 48 KB more. Models with joints have one more limit: all of them in one frame share 307,200 bytes in a
mission, with 24 bytes for each vertex. The tool and the game do not check this limit, so test the mod.

## If something is wrong

| Message or effect | What to do |
|---|---|
| a part has the material "Material" | Give the material the name of a part of the base, for example `mesh0`. |
| it has 0 UV maps, and its material needs 1 | Make a UV map for the part. |
| it needs KHR_draco_mesh_compression | Export without compression. |
| a joint has a wrong name | Use only the names of the base: `joint0`, `joint1` and so on. |
| only the other shape of the model before it | Export the model before this one. The shape is in it. |
| this model has an older version | The tool cannot make 35 of the disc's 7,020 models. Seven more have data that it cannot read. |
| The part has the wrong brightness | The vertex colours are missing in your file. |
| The mouth moves in a wrong way | The shape key must have the same vertices as the model, in the same order. |

How it works: [the model format](dev/models.md).
