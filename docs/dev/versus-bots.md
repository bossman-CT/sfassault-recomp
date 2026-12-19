# Versus sparring bots

Issues #153, #155 and #159, the first steps of #50. The original game has no computer players:
versus needs two to four people. This adds an optional sparring bot that fights on foot,
finds its way round the stage and picks up weapons. The code is `src/versus_bots.cpp` (the
bot) and `src/bot_nav.cpp` (the map and the paths).

## What it does

- **Settings:** Game > Versus > **Versus bots** (0 to 3, default 0) and **Bot skill** (Easy,
  Normal, Hard; default Hard). In `settings.txt`: `game.versus_bots` and `game.bot_skill`.
  The setting is the number of bots at the start of each versus session.
- **On Select Player** (#159): player 1's **R** adds a CPU player to the next empty panel,
  and **L** removes the last one. On the keyboard (default keys): **W** and **Q**. On a
  controller: the right and left triggers. See "CPU players on Select Player".
- **Ports:** with N bots, the first N ports from port 2 that have no controller and no
  scripted presses are bots. A bot port reads as connected. A controller that you connect
  later takes its port back, and the bot moves to the next free port.
- **When:** bots take ports only from the versus menus to the next title or main menu. The
  story and the title see no extra controller, whatever the setting is.
- **Joining:** you choose VS Mode, the number of players, the setup, the stage and the
  vehicle as usual. On Select Player, each bot presses A by itself: profile (Guest),
  character (the port's default) and handicap. Then you press Start.
- **In the match, on foot:**
  - **Goal:** the nearest opponent. When the bot has only the blaster, the goal is the
    nearest item in range instead. When its health is low, the goal is the nearest item of
    a type that heals, or of a type that it has not tried yet (see "Items").
  - **Walking:** the bot follows a path to its goal over a map of the stage (see
    "Navigation"). It jumps up and drops down where the path says.
  - **Fighting:** with the opponent in sight, on its own level (within 4 units of height) and
    within 45 units, the bot fights. It pitches its aim at the opponent's chest, keeps a
    middle range (18 to 45 units) and dodges to the side (Single Stick: L + stick rolls; Dual
    Stick: the stick strafes). It shoots when its aim is close.
  - **No path:** when the map has no way to the opponent (for example to a high roof), the
    bot goes to the closest point that it can reach and fights from there.
  - **Stuck:** when the bot moves less than 2.5 units in 2.5 s, or gets no closer on its path
    for 6 s, it tells the map, which closes that step after two tries. After four such
    failures it stays where it is and fights from there for 15 s.
  - **Weapons:** the bot uses a picked weapon only with the opponent in clear sight, 25 to
    60 units away and within 3 units of its height. Some picked weapons blast: in the tests
    the bot hurt itself with them at 12 units, and with shots that hit a slope or a wall near
    it. On Single Stick it pushes the C-stick to change to a picked weapon when it may use
    one, and back toward the blaster when the opponent is closer than 20 units or more than
    5 units above or below. Each push goes to the next weapon.
- **Elsewhere:** in a vehicle, while paused and with no pilot, the bot holds the pad neutral.
- **Controls:** the bot plays with its profile's controller setting. The Guest profile is
  Single Stick. Dual Stick and R Button Run work too, but only Single Stick was tested.
- **Skill:**

  | Skill | Reaction delay | Aim error | Time between shots | Aim needed to shoot | Item range | Weak below |
  |---|---|---|---|---|---|---|
  | Easy | 0.5 s | 10 degrees | 1.1 s | 14 degrees | 25 units | 25 % health |
  | Normal | 0.25 s | 5 degrees | 0.55 s | 9 degrees | 40 units | 40 % health |
  | Hard | 0.1 s | 1.5 degrees | 0.3 s | 6 degrees | 55 units | 50 % health |

  The reaction delay is the age of the opponent positions that the bot acts on. The aim error
  is how far its aim wanders from the opponent.

With 0 bots the input filter does nothing, so Original play stays exact. It only reads guest
memory, to see the versus menus, so that R on Select Player can add a bot.

## CPU players on Select Player

Issue #159. You add and remove bots on the game's own Select Player screen, without the menu.

- **Buttons:** player 1's R adds a CPU player to the next empty panel. L removes the last
  CPU player. On the keyboard (port 1's default keys), R is W and L is Q. On a controller
  (default layout), R and L are the right and left triggers. The game does
  nothing with Z, L or R on this screen: frame dumps with each pressed on the profile, the
  character and the handicap step are identical to frame dumps without the press. X, Y,
  the D-pad and the stick all have a use there.
- **Panels:** the game shows a panel for each player of the number chosen on Number of
  Players (2 to 4). Number of Players does not need the controllers to be connected. A
  panel with no controller waits on the profile step, so the match cannot start. R adds a
  CPU only while a panel without a controller is free.
- **The count:** the setting gives the number when the versus menus open. R and L change it
  for this versus session only. The title or the main menu ends the session, and the next
  session starts from the setting again. A change of the setting in the menu during a
  session replaces the count. R and L do not change `settings.txt`. This keeps the saved
  setting as a known start, and you do not need the menu to play against fewer bots once.
- **Joining:** a new CPU joins as a bot from the setting does: Guest profile, the port's
  default character, no handicap.
- **Leaving:** the game keeps a panel's choices when its controller goes. So a removed CPU
  first presses B until its panel is back on the profile step, then lets its port go. It
  presses B only on the character, handicap and ready steps, because B on the profile step
  takes Select Player back to Select Stage. After 4 s it lets go in any case. A removal
  takes about 1 s from ready.
- **The tag:** the port draws "CPU - Hard" (the bot skill) at the top of each CPU's panel,
  in a box with the player's color. "W: add CPU" shows in the name row of the next empty
  panel, and "Q: remove CPU" at the foot of the last CPU's panel. The tags are drawn by the
  port's overlay (`menu::labels` in gcn-recomp) over the picture, so they are not in the
  game's frames, in frame dumps or in replays' frames. They follow the picture at 4:3, at
  16:9 and at all window sizes. Select Player is shown 4:3 at 16:9 (its frames have no 3D
  scene across them), with bars at the sides.
- **The names in the hints** (#183): `input_ports::prompt` in gcn-recomp gives what presses
  R and L for player 1 now. It follows the keyboard or the controller, whichever player 1
  used last, and each remap. Examples: "W", "RT" (Xbox), "R2" (PlayStation). With nothing
  bound, or in a target without the desktop frontend, the hint shows "R" and "L".
- **Replays:** the presses are read from the pad that the guest read (`pad_polled`), which
  the input log records. The bots' own pads are in the log too. So a replay gives the same
  frames whatever the setting is, and with the setting above 0 it also shows the same tags.
- **Netplay:** no CPU players, and R and L do nothing.
- **The CPU's character:** player 1 cannot choose it yet. It needs the character's index
  in the panel data, a control that the game does not use on the character step (Z is
  free), and a bot that waits on the character step and presses left and right to it. That
  is a task of its own, with a test for each character: a follow-up of #50.

## CPU screens

Issue #188. In a match where player 1 is the only person, the bots' views are of no use. The
port then shows only player 1's view, on the full screen. The code is `src/cpu_screens.cpp`
and gcn-recomp's solo view (`render_set_solo_view`, graphics.md, "Solo view").

- **Setting:** Game > Versus > **CPU screens**: **Hide** (default) or **Show** (the original
  split screen). In `settings.txt`: `game.cpu_screens`.
- **When:** the match has 2 to 4 players, and every port from 2 to the last player is a bot.
  A second person in the match gives the split screen back. In netplay there are no bots, so
  the split stays.
- **What you see:** player 1's view fills the frame, with the HUD at its full size.
  - At 3 and 4 players the view is a quarter of the frame, with the frame's shape. It is
    scaled by 2 in each direction, so the scene and the HUD are those of the quarter, sharper.
  - At 2 players the view is the left half, from the top to the bottom of the frame. The
    scene keeps its height and shows more at the sides, as widescreen does. The HUD keeps
    its size: each part keeps its distance from its side of the view. The markers over the
    scene (reticle, lock-on, labels) stay on it.
  - The widescreen setting applies on top, as for one player.
- **Why in the renderer:** the game has its own one-view mode for its cameras. It writes
  different display lists, its time per frame changes, and player 1's lock-on box follows
  the view's size. The match would then part from the console and from its recordings. The
  port changes only how the frame is drawn, so the guest runs exactly as with Show.
- **Culling:** at 2 players the scene is twice as wide as the game's view. The widescreen
  culling (`src/wide_cull.cpp`) draws the joints the game culls at the view's sides in its
  second pass, with the factor doubled (`cpu_screens::widen`). Nothing the guest sees changes.
- **How it decides:** each guest frame it reads the number of views (`0x802A2CB3`) and the
  bot ports from `src/versus_bots.cpp`. It asks for the view that holds the centre of
  player 1's camera viewport (camera pointer at `0x802B2B00`, viewport at `+0x6C`).
- **Replays:** the bots' pads are in the input log, but the bot ports are not. Replay a bot
  recording with `--set=game.versus_bots=N` to show the one view. The guest and the state
  hashes are the same with Hide and Show.
- **Logs:** `SFASSAULT_CPU_SCREENS_LOG=1` prints each change of the decision.
  `GCN_SOLO_LOG=1` prints the renderer's views and how many draws it maps and leaves out.

## How it works

The bot is one more input source for a port, like a gamepad or a `GCN_INPUT` script. It is a
game filter (`input_ports::add_filter`). The runtime calls it for every port, connected or
not, before the pad goes to the guest. On a bot port the filter sets `connected` and writes
the pad. It decides once a game update (a new submitted frame), reads the match from guest
memory, and holds its pad until the next update. Times are converted with the game's frame
rate (`frame_rate::target()`), so the bot acts the same at 60 and 120.

The game's code is not changed. One patch (`80078734` in `recomp/patches.txt`) calls the map
code at the start of each pilot's update. With 0 bots it returns at once.

### Navigation (`src/bot_nav.cpp`)

The map is not stage data from the disc. The bots build it at run time with the game's own
collision rays, and keep it until the next menu.

- **The ray:** fn_80061F84 is the function that the gun's lock-on uses. Arguments: r3 the
  origin (3 floats), r4 a unit direction, r5 a result block or 0, r6 an object to leave out,
  r7 a mask (0x10, as the gun), f1 a radius (0) and f2 the length. It returns in f1 the length
  left beyond the hit, or -1 for no hit. The result block holds the hit's normal at +8 and the
  hit point at +0x14. It hits only faces that point toward the ray. A ray costs about 35 us.
- **Where it runs:** the patch at 80078734 calls `sfa_bots_pilot` at the start of the pilot's
  update (fn_8007871C, r3 the pilot), on the guest thread. For a bot's pilot the rays run on
  a copy of the CPU, in an uncounted region (`clock_uncounted_begin`: no virtual time
  passes) and under a write journal (`mem_journal_begin`) that puts back every byte of RAM
  that they wrote. The ray's arguments and result live in host memory past RAM
  (`mem_host_block`), which the journal does not cover. So the game sees nothing of the rays.
- **The grid:** columns of 2 x 2 units in x and z. A downward ray from 40 units above finds
  the floors in a column, top to bottom (up to 4: a roof and the ground under it are two). A
  floor needs a normal y of 0.8 or more to stand on, and 2.2 units of room above it.
- **Steps:** from a floor to a floor in one of the 8 neighbour columns, a step is a walk (it
  climbs or falls at most 1 unit), a jump (it climbs at most 2.2 units) or a drop (it falls
  more). A level ray between the two cells tests if the step is open. For a jump or a drop a
  slanted ray tests the edge too, so that a floor under a solid block is not taken as open.
- **Paths:** A* over the known map. A column not scanned yet counts as a floor at the same
  height with open steps, at 1.15 times the cost, so that known ways win. Steps on the last
  path cost 0.8 times, so that the bot does not swap between two paths that are as good.
  Each failed step adds a cost to the next 6 columns of the path. The bot checks the first 14
  steps of a new path with rays and plans again when a check fails (up to 3 times an update).
- **Budget:** 1440 rays a second for each bot (about 5 % of a core), 5 times as many in the
  first 20 s of a match (the countdown). Spare rays scan the 4 rings of columns around the
  bot, then the stage in a spiral from the first bot's start, 320 units each way. Katina has
  about 100,000 cells when the spiral is complete (about 13 MB).
- **Line of sight:** one ray a bot update from the bot's head to the opponent's chest.

### Items

| Address | What |
|---|---|
| task kind (top byte of +4) 9, update `0x80023498` | An item object (the task list at `0x802B2900`) |
| item +0x70 | Position: x, y, z floats |
| item +0x168 | Item type, u16. It indexes a table of 14-byte entries at `0x80223B40` |
| table entry +6 | Not 0 for the items that bob and spin (the pickups). 0 for the rings in the air (type 0x14 on Katina) |
| pilot +0xDE | Health, u16. 600 at the start of a life (480 for the Guest profile in the tests), 60 less for each blaster hit |
| pilot +0x201 | Byte: 0 while the blaster is in hand. Byte +0x200 keeps the last picked weapon's value for a while |
| pilot +0x218 | The blaster's ammo, u16 (0xFFFF) |
| pilot +0x21C .. +0x226 | The ammo of the picked weapons, u16 each (item types 0 to 4 seen on Katina: 10, 5, 5, 10 and 200 at pickup) |
| pilot +0x632 | Byte: the weapon slots in use (1: the blaster only) |
| pilot +0x633 | Byte: the item type of the latest pickup (0xFF at the start) |

An item object goes away when a player takes it. A new one comes later, maybe in another
place. A pilot takes an item within about 3 units.

The bots learn which item types heal: when a bot's health goes up within 1 s after it takes an
item, that type heals. A type that did not heal, a weak bot leaves alone. What the bots learn
stays until the game closes. The bot keeps the item that it picked until
the item goes, or for at most 12 s (4 s when it has no path to it). It does not go back to an
item that it gave up on. With an opponent in sight within 18 units, a bot with good health
fights first.

### The stage

The byte at `0x802995E4` holds the stage ID (the next byte holds the same value). Select
Stage sets it, and it stays through the match. On the test card: 0 Katina, 2 Outer Sargasso, 10 Great Fox, 11 to 13 Simple Maps 1 to
3. Found by comparing RAM dumps after each right press on Select Stage. The log prints it.

### Addresses

main.dol, USA GF7E01 revision 0:

| Address | What |
|---|---|
| `0x802A2B60` + 0x48 × player | +0: the player's pilot ([onfoot-controls.md](onfoot-controls.md)) |
| pilot +0x70 | Position: x, y, z floats (the feet) |
| pilot +0x156 | Yaw, s16. The pilot faces (sin yaw, cos yaw) in x and z. Turning right lowers it |
| pilot +0x1E0 | Aim pitch, s16. Positive aims down ([free-aim.md](free-aim.md)) |
| pilot +0x136 | The profile's controller setting (`game_mode::controls_of`) |
| `0x802B2530` + 0x20 × player | +0: the ID of what the reticle locks on, or -1 ([free-aim.md](free-aim.md), "Lock-on") |
| `0x802B2900` | The task tree: first task at +0, next at +0x18, update function at +0x20 |
| `0x800030C8` | The SDK's module list: ID at +0, next at +4, section table at +0x10 |
| `0x80061F84` | The collision ray (see "Navigation") |
| `0x8007871C` | The pilot's update, r3 the pilot |

**Select Player's panels** (#159):

| Address | What |
|---|---|
| `0x802995FA` | Byte: the number of players chosen on Number of Players (2 to 4). In the versus block with the stage (`0x802995E4`). Found by comparing RAM dumps of 2, 3 and 4 player runs |
| menus' task +0x2DF + 0x3C × player | Byte: the player's step on Select Player. 1 the profile, 3 the character, 8 the handicap, 10 ready, then 11 a moment later. B from 11 gives 12, B from 12 gives 8, B from 8 gives 3, B from 3 gives 1. B on 1 leaves Select Player. Other values come between them. Found by comparing RAM dumps while ports 1 to 4 pressed A and B |

The panels' left edges in the 640 x 448 picture, from frame dumps: 114 and 379 for 2
players; 49, 244 and 436 for 3; 12, 167, 323 and 478 for 4. Each panel is 152 pixels wide,
from y 63 to 407. The header (Player N) is at the top, the profile's name row at y 88 to 112,
and the box with the choices and the character from y 118.

**The versus menus** are one task of m2.rel (module 6). Its update function is at 0x6918 into
the module's code section. The task runs from VS Mode to the start of the match. Like the
title's task (`game_mode::front_end`), it keeps the screen in the byte at +0x50 and a 1 at
+0x88 while that screen takes input. Screen 0x07 is Select Player; 0x06 is that screen as it
comes in. Found by logging the task tree and the task's words through the
`vs-katina-dual` route (VS Mode at frame 3616, Select Player at 4381, the match at 5185).

**The lock as a line-of-sight test:** the game locks only on a target that a ray from the gun
reaches. So when the bot aims at an opponent within the blaster's lock range (80 units) and
gets no lock for 1.5 s, something is in the way. In the test match the entry held 0xF8 while
the bot locked on player 1, and -1 while a wall was between them.

### Replays and netplay

- The input log records the pad that the filters leave, the bot's pad too. A replay plays the
  same match back, whatever the bot settings are at the time of the replay. The bot settings
  are not guest settings (`AffectsGuest`), so they are not in the log.
- The bot runs on the main thread, so a live run with a bot is not repeatable frame for frame:
  the bot can read the guest a frame earlier or later from run to run. Only the recording
  makes the match repeatable.
- The rays leave no trace in the guest (see "Navigation"), so a replay with 0 bots, which
  casts none, gives the same frames.
- In a netplay session (`netplay::wanted()`) there are no bots. The other side would not see
  them.

## Limits

- **Map:** the map starts empty in each match, so the first paths are guesses. Ledges with
  rails, thin walls, and slopes steeper than about 37 degrees can be wrong in the map. The
  bot finds out when it fails a step, and tries another way.
- **High places:** the bot cannot reach a place more than a jump above every floor near it
  (the roofs and high platforms on Katina). It waits below and fights from there.
- **Items:** the bot knows only which item types healed it before. The item range is
  horizontal; an item more than 6 units above or below is left.
  It does not know which weapon is which: it uses every picked weapon in the same way.
- **Weapon change:** only with Single Stick (the Guest's). Dual Stick uses the C-stick to aim.
- **Vehicles:** the bot does not enter vehicles. In a vehicle it holds the pad neutral.
- **Teams:** the bot attacks the nearest opponent, also a team mate.
- **Death:** the bot does not know an opponent's health. It treats every player with a
  pilot as alive.
- **Crates:** the rays do not hit the crates on Katina, and the gun's lock-on sees through
  them too. So the bot can shoot a crate close by. The crate blows up, and in the tests the
  bot lost 400 of its 480 health that way.
- **Filter order:** game filters run in the order they were added. Modern on-foot aiming
  (`onfoot_modern.cpp`) rebuilds the C-stick of a Dual Stick port from the controller's
  right stick. A bot port with a Dual Stick profile and Modern on can lose its C-stick.

## Follow-ups (#50)

- Vehicles: Arwing and Landmaster bots, and leaving a vehicle
- Bots in netplay: the host runs them and sends their input like a remote player's
- Teams, and an opponent's health (to skip a defeated opponent)
- Item types: a choice by weapon strength and need
- A map cache per stage under `saves/`, so that the first match on a stage starts with a map

## Tests

1. Build: `ninja -C build sfassault`.
2. Bots at 0: `.\tools\regress.ps1` (fortuna, title-short, katina) is SAME.
3. Routes to start from (under `saves\routes`, not in git):
   - `vs-katina-select`: the `vs-katina-dual` route cut at Select Player. Keep the log lines
     up to frame 4380 and end it with `# end 41100 4378`.
   - `vs-stage-select`: the same route cut at Select Stage. Keep the log lines before poll
     37272 (the A press at frame 4051) and end it with `# end 37200 4045`.
4. A match with one bot on each on-foot stage. From `vs-stage-select`, player 1 presses right
   on Select Stage 0, 3 or 4 times (Katina, Simple Map 1, Simple Map 2), then confirms the
   stage, the vehicle (on foot), Select Player and Start. Player 1 then stands still (s1),
   walks forward (s2), or turns and walks (s3):

   ```powershell
   $env:SDL_AUDIODRIVER = 'dummy'
   $env:SFASSAULT_BOT_LOG = '1'
   $env:GCN_EXIT_AT_FRAME = '7900'
   $env:GCN_INPUT = '4100:SR:6,4250:SR:6,4400:SR:6,4550:A:5,4700:A:5,4960:A:5,5100:A:5,5250:A:5,5450:START:5,6450:SU:90'
   .\build\sfassault.exe --replay=saves\routes\vs-stage-select --hidden --fast --scale=1 --set=game.versus_bots=1 2> bots.txt
   ```

   The countdown ends at about frame 6430. On foot the game runs 30 updates a second. From
   the log, measure when the bot first comes within 15 units of player 1, and the longest
   time that it stays within 2.5 units of one spot while farther than 15 units (stuck).
5. A match where the bot takes a weapon: in the log, the weapons word changes (byte +0x632
   to 2), and the ammo word of that weapon goes down to 0. The frames show the weapon's
   ammo counter.
6. CPU players on Select Player. `vs-players` is the `vs-katina-dual` route cut at frame 3700,
   before Number of Players (`# end 34113 3700`). From it, 4 players (two downs), the
   setup, the stage and the vehicle, then R twice, L twice and R once:

   ```powershell
   $env:GCN_DUMP_WINDOW = '1'
   $env:GCN_INPUT = '3715:SD:5,3735:SD:5,3750:A:5,3903:A:5,4051:A:5,4203:A:5,4460:R:5,4500:R:5,4800:L:5,5000:L:5,5200:R:5'
   .\build\sfassault.exe --replay=saves\routes\vs-players --hidden --fast --scale=1 --window=960x720 --dump-dir=build\cpu --dump-every=20 2> cpu.txt
   ```

   The `window_<n>.png` files show the tags. With `SFASSAULT_BOT_LOG=1` the log has each
   count change, each player's step, and each removed CPU's B presses and its exit. Also
   try `--aspect=16:9` and other window sizes.
7. A match with a CPU that R added: from `vs-katina-select` (2 players), press R, then A
   three times and Start (`4420:R:5,4450:A:5,4520:A:5,4590:A:5,4700:START:5`). Replay the
   recording with `--set=game.versus_bots=0` and compare the frames: in the test, 261 of
   261 frames from 4400 to 7000 were identical.
8. Replay a bot match's recording (`saves\inputs\<stamp>`) with bots at 0
   (`--set=game.versus_bots=0`) and the same dump arguments, and compare the frames with
   `tools\frame_diff.py`. They are identical.
