# Another character in a story mission (issue #260)

In the original, the player is Fox in all on-foot parts of the story. This page says how the game
chooses the character, where the data is, and what is necessary to play as another one. The setting
is off by default.

Addresses are for USA `GF7E01`, revision 0. Module addresses are those of `build/main_rels.dol`.

## Short result

- It works. The pilot code is the same in the story and in versus, and one byte chooses the character.
- The disc holds story models for Falco, Slippy, Krystal, Peppy and Wolf. No code that we found loads
  them.
- The data must be loaded with the mission, and the area for motions must be larger. All else has
  room.
- The setting offers all five in the six missions with a part on foot: 2, 3, 4, 6, 7 and 9. In tests,
  each of them gets from the start to the result screen.
- The cutscenes, the radio talk and the result screen stay as they are, with Fox.
- An emulator cheat that changes only the byte works in three missions. Those missions hold the
  models of Slippy or Krystal for another reason (see "Why a simple cheat works in three missions").

## How the game chooses the character

| What | Where |
|---|---|
| The character of each player, one byte | `0x802A2CA3` + player |
| Written before each level, by | `0x8001D5B4` |
| In versus, copied from the Select Player choice (`0x802A2E4B`) | `0x8001E508` |
| In the story, 0 for all four players | `0x8001D6B4` to `0x8001D6C0` |
| Read when the pilot is made (`0x800797EC`, character in `r5`) | the modules of the missions and of versus |
| Kept by the pilot | byte at `+0x1FB` |

The numbers are 0 Fox, 1 Falco, 2 Slippy, 3 Krystal, 4 Peppy and 5 Wolf.

The pilot takes all else from tables, by this number:

| Table | Address |
|---|---|
| health, speed and jump, as factors | `0x8022BDC8`, 12 bytes each |
| default weapons | `0x8022BD84` |
| joints | `0x8022BD98` |
| motions | `0x8022BDB0` |
| voice | `0x8022C364` |
| body model, in versus and in the story | `0x8022BE10`, `0x8022BE28` |
| hand model, in versus and in the story | `0x8022BE40`, `0x8022BE58` |

| Character | Health | Speed | Jump |
|---|---|---|---|
| Fox | 1.0 | 1.0 | 1.0 |
| Falco | 0.8 | 1.0 | 1.2 |
| Slippy | 1.1 | 1.2 | 0.75 |
| Krystal | 0.8 | 1.0 | 1.0 |
| Peppy | 0.8 | 1.4 | 0.7 |
| Wolf | 0.7 | 1.2 | 1.4 |

The names "speed" and "jump" come from the use of the values, not from the game.

The story also makes Slippy and Krystal as pilots that the computer moves (`0x8007323C`, missions 3, 6
and 9). So the story's own code already runs with other characters.

## Where the data is

| Data | Versus | Story | For another character in the story |
|---|---|---|---|
| models | `nud_pack_24` to `29` | Fox: in the packs of the mission | `nud_pack_62` to `66` and `tex_pack_62` to `66` |
| motions | `mot_pack_0N_4` | Fox: `mot_pack_00_2` | `mot_pack_0N_2`, 245 KB to 317 KB |
| voice | `vs_chrN` | Fox: `vs_chr1` | `vs_chrN` |

Versus and the story have different model numbers for each character. So the versus packs do not help
in a mission: the pilot asks for the story model.

The motions of the two sets have the same numbers. The game keeps one pointer for each number, so the
last pack that loads gives the motion.

Packs 62 to 66 are for Falco, Slippy, Krystal, Peppy and Wolf. Packs 62, 63 and 64 do not have the
second body model. The game uses that model for the shadow image during a roll. The draw code tests for
a model that is not loaded, so only that image is missing.

Versus loads each pack as a loose file (`0x8005F1D8`). A mission loads one `.fpc` file, and the script
of the level says which entry is which by the order alone (`0x8005ECA4`). So an entry cannot be added
to the `.fpc`. An entry must not be skipped either. If a pack with the same number is there already,
`0x800954EC` (motions) and `0x80019344` (sounds) do not take the entry, and all entries after it go to
the wrong place. Mission 3 asks for Slippy's motions itself (pack 1), so they must not load before it.
With them the game crashed.

## Room in memory

| Area | Size | Largest use in a mission | One more character | Fits |
|---|---|---|---|---|
| models | `0x4CC000` | `0x49D260` | up to `0x221C0` | yes |
| textures | `0x500000` | `0x43CDA0` | up to `0x11680` | yes |
| tables of sounds | `0x28000` | not measured | `0x900` | yes in mission 2 |
| motions | `0x7D000` | `0x77D00` | up to `0x4D608` | **no** |

The story makes its area for motions smaller than versus does (`0xCD000`). With `0xCD000`, all on-foot
missions have room by the sizes: the largest total is about `0xC52E4`, in mission 9. The extra
`0x50000` bytes come from the heap.

## Order

The boss part of missions 2, 4, 5, 7 and 10 removes the last model pack and loads another one in its
place (`0x80017064`). So the character's pack must be on the stack before the packs of the mission. If
it is the last one, the boss part removes it.

The result screen (m3.rel, `0x81833988` and `0x81833A64`) keeps the first model pack of the mission
and removes the others (`0x80016ED0`). That pack has the portraits. With the character's pack before
it, the screen must keep one pack more. If not, the portraits are missing.

## Why a simple cheat works in three missions

Some players report that a cheat for an emulator works "only on 3 levels": Sauria, the Aparoid
homeworld and the Sargasso station. The packs agree with this:

| Mission | Level | Story models in its packs | Motions in its packs |
|---|---|---|---|
| 2 Katina | 5 to 8 | Fox | Fox |
| 3 Sargasso | 9, 10 | Fox, **Slippy** (pack 33) | Fox, Slippy |
| 4 Fichina | 11 to 14 | Fox | Fox |
| 6 Sauria | 19 | Fox, **Krystal** (pack 36) | Fox, Krystal (92 of 101) |
| 7 Corneria | 20 to 23 | Fox | Fox |
| 9 Aparoid homeworld | 27, 28 | Fox, **Krystal** (pack 39) | Fox, Krystal (92 of 101) |

Missions 1, 8 and 10 have no motions for a pilot on foot.
Missions 4 and 7 also put the player on a wing. The module of those parts (m10.rel) gives the number 0
as a constant (`0x8180BB64`, `0x8180BEA8`).

## Places that read number 0 as the player

The story code uses the pilot's number to know who the player is: 0 is Fox. With another character
these places take the wrong branch:

| Place | What it does for the player |
|---|---|
| `0x8005711C`, `0x80057218` | count the hits on a wingman (`0x802A2D40`), for the complaint on the radio |
| `0x8007919C`, `0x80077328`, `0x80087A8C` | write the health record of the team |
| `0x818C3564` | say who destroyed a target |

The health record has 16 bytes for each character, from `0x802A2D44`: the health is at `+4` and the
highest health at `+6`. The game writes it with the number of the pilot. The pilots of the computer
have player number 1 (byte at `+0x1FA` of the pilot). So with Krystal in missions 6 and 9, the player
and the computer's Krystal wrote the same record. Now player 1's pilot gives 0 in these places, and
the player has the record that Fox has.

## What each part of a mission does

| Part | With another character |
|---|---|
| on a wing (missions 4 and 7) | works |
| on foot: walk, jump, shoot, charge a shot, take hits, pick up a weapon | works |
| a lost life and the new start | works |
| the change to the next part of the mission, and the boss part | works |
| Landmaster and Arwing | works |
| cutscenes | show Fox. They have their own models and do not use the pilot |
| radio talk | the texts and voices are for Fox |
| result screen | the portraits of the original team, with Fox |
| health | the character's own, so the numbers differ from Fox |

## What is built

**Game > Story > On-foot character (changes play)**: Original, Falco, Slippy, Krystal, Peppy or Wolf.
Original is the default. The key is `game.story_character`, so a saved `krystal` stays valid, but it now
counts for all six missions.
The code is in `src/story_character.cpp`, with these patches in `recomp/patches.txt`:

| Patch | What it does |
|---|---|
| `0x8001D6B4` | gives the character for the level. It gives 0 with Original |
| `0x8005F510` | makes the area for motions `0xCD000` for a mission with another character |
| `0x8005F090` | loads the character's voice, motions and models as loose files, before the mission's `.fpc` steps. The loading task waits until they are in |
| `0x81833988`, `0x81833A64` | let the result screen keep one model pack more |
| `0x80057170`, `0x80057190`, `0x80057244`, `0x80057264`, `0x800773B8`, `0x80087D14`, `0x818C359C`, `0x818C35B4` | give 0 for player 1's pilot in the places that read 0 as the player |
| `0x8180BB64`, `0x8180BEA8` | give the character on a wing (missions 4 and 7) |

- The setting changes the game, so the input log records it (`AffectsGuest`). A run with it on is a
  modified run (`Cheat`).
- A mission keeps the character that it was loaded with. A change of the setting counts from the next
  load.
- If a pack does not fit, the mission stays with Fox and the log says so.
- It is off in online play.

For tests, `SFASSAULT_STORY_CHARACTER=<1 to 5>` chooses the character, whatever the setting says. The
input log does not record it.
`SFASSAULT_STORY_LOG=1` prints the packs and their room.

## Tested

All runs were hidden, in Mission mode. Most use the inputs of the route `katina`, at Bronze level.

- Original: `tools\regress.ps1` says SAME for `fortuna`, `title-short` and `katina`.
- Krystal in mission 2: the first part to frame 20000, with pictures. She walks, jumps and takes hits.
- Krystal with the inputs of a real recording of mission 2, to frame 80600, with no fault. She shoots
  enemies (the HIT count goes to 21), charges shots, picks up the blaster and the machine gun, loses
  lives and starts again as Krystal. The inputs are from a run as Fox, so they stop to fit after some
  time.
- Two replays with Krystal give the same frames (66 compared).
- A live run with the setting on, then the replay of its recording: the same frames (49 compared). The
  recording has the setting.
- Six live runs as Krystal and six as Fox, each with its recording: every replay equals its live run in
  all 580 state hashes (one each 20 frames, to frame 11600).
- Two live runs with the same scripted presses can differ, also as Fox. The main thread of the host
  reads the pad, so a press at a set frame reaches the game at one pad read or at a later one (read
  41302 or 41311 in the test). The recording has the read, so a replay is always the same.
- Each of the five characters in each of the six missions, from the mission menu to the result screen,
  with one lost life in each part. A temporary test patch ends each part early and is not in the code.
  So the runs show the loads, the starts, the changes of part and the end, but not the full fights.
- With another temporary patch: a start in the Landmaster and in the Arwing.
- Krystal in missions 6 and 9: she starts where Fox starts, with full health (480). In mission 9 the
  record of the computer's Krystal is separate. Slippy in mission 3: the same.
- Live runs with the setting and its recording, two replays of each: Wolf in mission 7 (600 state hashes
  a run), Slippy in mission 3 (450) and Krystal in mission 9 (450). All replays equal their live runs.
- A recording from before the other characters were added, with `krystal` in it, still plays Krystal.
- After a mission with Krystal, mission 2 again with Original: Fox is back.

## Not tested

- No person has played it with this setting on. The boss fight and the real ends of the parts are not played through.
- The sound: no person has listened to the voice.
- Story mode, a continue from a story save, Silver and Gold level, and the 60 fps setting on foot.
- The hits on a wingman (`0x802A2D40`): no test run hits one. The change comes from the code only.
- Mods with larger models together with this setting.
- The real fights of missions 3, 4, 6, 7 and 9 as another character. A character with less health or a
  lower jump can find a place harder than Fox does. We did not look for a place that they cannot reach.

## Next steps

1. Let a person play the missions to their ends, first mission 2 as Krystal.
2. Look for places that need Fox's jump: Peppy (0.7) and Slippy (0.75) jump lower.
