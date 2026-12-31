# 120 fps (issues #12, #59)

Status: **at the 120 setting, missions run at 120 frames a second at the game's own
speed.** Flight runs at twice its 60 (mission 1 checked). On foot and cutscenes run at four
times their 30 (VS mode on foot checked against the original, #12). The setting is off by
default. When it is off, the game is unchanged: the regression check reports SAME. Three
sets of patches do the work:

- The game's frames-per-second variable holds N times the game's value (N = 2 or 4).
  Everything that converts time to frames by this variable follows it.
- The game's retrace callback paces the game. It counts a retrace at N times 60 Hz as 1/N
  of a field.
- The game steps the pilot's movement by the square of its time step. Patches correct this
  movement to match the original (see "On foot at 2× and 4×").

The front end's
menus, loading screen and briefing keep the original rate, since they count frames these
don't reach. This page records what was found, the evidence, and what is left.

| Scene | Original | At 120 |
|---|---|---|
| Flight (mission 1) | 60 | 120 |
| On foot (mission 2, VS mode) | 30 | 120 |
| Cutscenes in missions | 30 | 120 |
| Boot logos | 30 | 120 |
| Title and menus (`m2.rel`, module 6) | 60 | 60 |
| Loading screen and briefing (`m5.rel`, module 9) | 30 | 30 |

The setting's help line in the menu gives these rates, since "60" and "120" read as frame
rates and the original's 30 on foot looks like a bug at "60". The option names stay "60"
and "120": a choice is saved by name in `settings.txt` and in input logs, and recordings
made at 120 must still replay.

## Turning it on

In the menu: **Graphics > Display > Frame rate: 120** (`graphics.frame_rate` in
`settings.txt`, or `--set=graphics.frame_rate=120` for one run). It is 60 by default. It can
change while the game runs. The change takes effect at the next frame boundary and is
logged in the input log like any setting the guest sees, so a replay switches where its
recording did and stays exact.

At 120, `src/frame_rate.cpp` picks a multiple N from the game's own frames-per-second
variable: 2 while the game runs at 60, 4 while it runs at 30, and 1 while the front end's
menus or briefing are loaded. It makes the VI retrace N times a field (`vi_set_rate(N)`),
makes the CPU N times as fast (`clock_set_cpu_scale(N)`), and sets the step scale to 1/N.
It decides at each frame boundary. It uses the guest's own module list (the SDK's at
`0x800030C8`) and the store to the game's fps variable. Thus a replay switches at the same
frames. These environment variables are for testing:

- `SFASSAULT_FPS=120` forces the 120 setting, and replays by virtual time
  (`input_replay_by_time`), so a route recorded at 60 lands its inputs at the same moments.
- `SFASSAULT_FPS_AT=<seconds>`, with it, holds off until that much virtual time has passed.
- `SFASSAULT_FRAMELOG=<file>` writes a line for each presented frame. The line holds the frame
  number, the virtual time, the multiple N, and the host time in microseconds.
- `SFASSAULT_FRAMELOG_PEEK=<addr>:<bytes>[,...]` adds guest memory, in hex words, to each
  line of the frame log. `*<addr>` first reads the address that `<addr>` holds. For
  example, `*802A2B60:400` gives player 1's pilot object.
  `**802A2B60+100:300` follows a second pointer, at +0x100 of that object: the vehicle it rides.
- `SFASSAULT_FPS_MULT=2` (or 4) holds the multiple at that value, outside the menus.
  `SFASSAULT_FPS_MULT=1` holds the game's own rate (Original) with the 120 setting on (#211).
- `SFASSAULT_FPS_MULT_FROM=<frame>`, with it, holds the multiple only from that guest frame
  on. A route recorded at 120 then replays as recorded and plays on at 2×: a 30 fps scene
  at 60 (#163). With 1, it plays on at Original.

The game's log (stderr) says when its frames per second or its pacers' retrace count
change: `[sfassault] game fps 30 (shown 60), 0 retraces a frame`.

## When the PC is too slow

Issue #312, `src/hold_speed.cpp`. The game makes one fixed step a frame. When the PC is late, the
runtime's clock jumps to the real time (gcn-recomp `docs/diagnostics.md`, "The clock"). A jump makes
no game frame. So the clock is right, but the game runs in slow motion. Do not compare virtual
seconds with host seconds to find this: they stay equal. Compare the frames made with the frames
that the rate asks for.

Four players run at the game's own 30. So 120 means four times the game updates there.

**Graphics > Display > Go to 60 if too slow** (`graphics.hold_speed`, off by default):

- The game's speed is measured for each second of play. Menus, pauses, loading and stalls over
  0.25 s do not count.
- A second counts only when the PC is late (`clock_shortfall_ns`) by half of the loss or more.
- When 4 of the last 5 seconds are below 85%, or the mean of the last 10 seconds is below 90%, the
  game goes from 120 to 60. All frames are real game updates.
- When 60 is too slow too, in a scene that the original runs at 30, the game goes to the original rate.
- The player gets one message for each of the two steps, once a run.
- The rate only goes down during a match or mission. It returns to 120 when the results, the menus
  or a loading screen come (modules 6 to 9), or when the player changes the option or the frame rate.
  After the player's own change of the frame rate, it does not go down again in that match or mission.

The decision is a setting of its own that the guest reads (`graphics.frame_rate_held`). The menu and
`settings.txt` do not show it. The input log has it at its frame, so a replay is exact on every PC.

With the option off, one hint a run names the cause and the settings. At the 60 setting, the hint
names the draw distance and the internal resolution. A replay and a `--hidden` run show no hint.
Online play has no measure, no change of rate and no hint, because both PCs need the same rate.

For testing: `SFASSAULT_BRAKE_US=<us>` adds that much time to each game frame of play, like a slower
PC. `SFASSAULT_SPEEDLOG=1` writes the speed of each second. `SFASSAULT_SPEED_HINT=1` shows the hints in
a `--hidden` run.

Measured on a Ryzen 7 9800X3D and an RTX 4090: four views on Zoness with three bots, draw distance
2x, scale 2, in real time. "Speed" is game seconds for each host second.

| Run | Frames a second | Speed | Clock against host |
|---|---|---|---|
| 120, no brake | 100 to 106 | 83 to 88% | 100% |
| 120, 5 ms brake, option off | 53 to 60 | 44 to 50% | 100% |
| The same, option on: before the switch | 66 to 69 | 55 to 57% | 100% |
| The same, held at 60 | 56 to 58 | 94 to 96% | 100% |
| The same, held at the original 30 | 30 | 99% | 100% |
| Mission 1 flight at 120, no brake: no switch, no hint | 115 | 96% | 100% |

A real-time run loses about 4% at 120 even where the PC is much faster than needed. The cause is not
known. A steady retrace after a late frame did not change it (six runs of the flight). So the limits
above leave room for it.

The guest thread sets the pace, not the graphics card. In a profile, the game's drawing of the views
is about 62% of its time, and the longer draw distance about 28%.

## 4-player matches run at 60

Issue #322, `src/hold_speed.cpp`. **Graphics > Display > 4-player matches** (`graphics.four_player_rate`):

- **60** (default): with Frame rate at 120, a versus match with four players runs at 60, twice the original's 30.
- **Same as Frame rate**: it runs at 120.

The players are the views that the camera code sets up (the byte at `0x802A2CB3`). So CPU players count, also with
their screens hidden. Missions and matches with 2 or 3 players do not change. A replay reads both settings from the
recording. An older recording has no `graphics.frame_rate_rules` line, so it replays without the limit. Online, both
PCs use the host's setting.

When 60 is too slow too, Go to 60 if too slow goes to the original rate. With that option off, the hint names the
draw distance and the internal resolution.

Measured at 120 without the limit, on the PC above: Zoness with bots, scale 2, adaptive draw distance off, no other load:

| Players | Screens | Draw distance | Speed |
|---|---|---|---|
| 2 | all shown | 2x | 90 to 91% |
| 3 | all shown | 2x | 90% |
| 4 | all shown | 2x | 90% |
| 4 | CPU screens hidden | 2x | 96 to 97% |
| 2 | CPU screens hidden | 8x | 72 to 80% |
| 4 | CPU screens hidden | 8x | 78 to 84% |
| 4 | all shown | 8x | 56 to 59% |

So the number of players matters less than the number of screens shown and the draw distance. With the limit, the last
row runs at 85%.

## How the game paces itself

The main loop (`fn_8000DE88`) keeps a frame budget in `sda-30176`, in 16.16 seconds. Each
frame adds `0x10000/fps` to it (`sda-30236`, from the time step below). Before the frame
ends, the loop (`8000E540`) waits on `VIWaitForRetrace` until the budget is paid. The
game's retrace callback, `fn_8000DE20`, registered at boot (`8000E128`), pays it back: 1092
(`0x10000/60`, a 60 Hz field) every retrace, down to -1092. So a frame at fps 60 lasts
one field and at fps 30 two: on foot runs at 30 that way, steady, at 28% of a field of
work. The same callback counts retraces (`sda-30272`, read by a dozen sites), keeps a 16.16
clock (`sda-30260`, +1092 a retrace) and a once-a-second frame meter (`sda-30168`, 60
retraces).

The frame then ends in `fn_801759C0` (three variants sit beside it, up to `0x80175F90`).
It calls `VISetNextFrameBuffer`, `VIFlush` and `VIWaitForRetrace` once, then waits until a
set number of retraces has passed since the last frame. That number is a `u32` at
`r13-0x6780` (`0x803869A0`), read only by these pacers. In every run for #59 it stayed 0,
which waits for no more than the one retrace. VI functions here are unnamed. By SDK order
and shape: `VIWaitForRetrace` = `0x80140570`, `VIGetRetraceCount` = `0x801417EC`,
`__VIRetraceHandler` = `0x8013FB18`.

- `GCN_CPU_SCALE=2` alone changes nothing: still 60 fps. Play takes about 12% of a field
  per frame, so it was never CPU-bound.
- With the VI at twice the rate (gcn-recomp `GCN_VI_RATE`, added for this), the retrace
  comes twice a field. The callback then pays 1/60 s every 1/120 s, so any scene paced by
  the budget ran at 120 with its time step told 60: twice its speed (#59). At 120 the
  callback's patches (`8000DE20`–`8000DE50`, `recomp/patches.txt`) pay 546 a retrace and
  take its counts on every second retrace, so every retrace stands for half a field.

## The game's time step

The game keeps its frames per second in `sda-30252` (`0x80385AF4`). It is 60 at boot
(`8000E13C`), and 13 other stores set it as scenes change: 30 in the briefing (`m5.rel`),
the boot logos and as mission 2 loads (`m8.rel`, `818897C0`), 60 elsewhere. Five of
those are in `main.dol` through `r13`. The RELs reach it through `0x80380000 + 0x5AF4`,
some through a register that holds that address. Every frame, the main loop (`8000E4D0`)
calls `fn_8003AEB0`, which derives from it:

| Variable | Value | Used as |
|---|---|---|
| `sda-30236` | `0x10000/fps` | 1/fps s in 16.16; `main` adds it to the game clock at `sda-30176` every frame, and a dozen timers add it too |
| `sda-30244` | `0x3C00/fps` | |
| `sda-30240` | `c/fps` (float) | read at 384 sites |
| `sda-30232` | `c'/fps` (float) | a frame multiplier, read at 509 sites |
| `sda-30248` | fps (float) | |

Besides the time step, 84 sites read the variable itself, 40 in `main.dol` and 44 in the
RELs. Each turns a duration or a rate into frames (`t * 60 / fps` for a timer or
a turn rate, `fps * 10` frames for ten seconds, `0x10000 / fps`). A first patch for #12
made only `fn_8003AEB0` read fps divided by the step scale (`8003AEC4`), so at 120 these
readers still saw 60 or 30, and their timers ran twice as fast.

Now every store to the variable goes through `sfassault_fps_store` (`src/frame_rate.cpp`),
which stores the value divided by the step scale and remembers the game's own. A change of
rate rewrites the variable from it. The variable then holds 120 at 120 fps where the game
asks for 60, 60 where it asks for 30, and exactly the game's value at 60, so every reader
follows, in any module. At each frame boundary the variable is checked against what was
last stored: a store the patches miss would show there, and is logged and corrected. The
first run found four that way (stores through a register holding the address), which are
patched now.

## Evidence

Method: replay the `fortuna` route at 60 and at 120 fps, both by virtual time. Dump the
frames each run shows at the same moments, using `SFASSAULT_FRAMELOG` and then gcn-recomp's
`GCN_DUMP_FRAMES`, and compare them side by side. Give each run its own copy of the route:
a replay writes to a scratch copy of the memory card inside the route's folder, and two
replays of one folder at once race on it. One such 60 fps run reached the title 20 s late.

- **Without the patch** (VI rate only, switching at 100 s): everything at double speed.
  The 120 run reaches Fortuna's surface by 230 s, while the 60 run is still in space until
  310 s; then it hits game over.
- **From boot, as shipped** (`SFASSAULT_FPS=120`), every 4–6 s from 20 to 152 s:
  - **Title, menus, briefing and loading screen:** identical frames at the same moments.
    The rate switches where the 60 run links and unlinks those modules (60 at 12 s, 120
    at 41 s, 30 at 46 s, 120 at 95 s).
  - **The flight:** the radio lines on a fixed schedule appear at the same moments at both
    rates (five lines, at 110, 122, 134, 146 and 152 s). The camera, the planet and the
    fleets match. Lines triggered by events in the fight run at most a line apart in between.
  - **The hit counter** climbs more slowly at 120: 11 by 152 s against 98. The same inputs
    don't hit the same enemies, so something in the player's aiming or firing may still
    step per frame, or it may just be the drift of an open-loop replay. Not yet told apart.
  - **After about 170 s** (seen with the switch at 100 s) the 120 run's player dies where
    the 60 run's didn't, and the runs part.
- **Before the patch**, a per-site list of 239 steps from the flight was built (below).
  With it, the script still ran twice as fast and the hit counter showed broken digits.
  On top of the patch it garbles the counter again, so it isn't used.

### Mission 2 on foot (#59)

At 120, mission 2 on foot ran at twice its speed while its sound kept time. On foot runs
at 30 in the original, paced by the frame budget (above). At 120 the retrace callback paid
the budget back twice a field, so on foot ran at 120 frames a second with its time step
told 60. The fps variable's direct readers saw 30 besides.

Method: the user's recording of a session (boot to mission 2 at 120; then, in a pause, a
switch to 60 and on through the mission), replayed by virtual time three ways. At 60, with
its switch to 120 edited to 60 (`GCN_REPLAY_BY_TIME=1`). At 120 on `main`, which had only
the patch at `8003AEC4`. At 120 with these patches. Both 120 runs used `SFASSAULT_FPS=120`
and `SFASSAULT_FPS_AT=114`, where the recording switched. The frames each run showed at the
same moments were compared, with the frame dumps paired by `SFASSAULT_FRAMELOG`.

- **Frames a second on foot:** 30 at 60, 119 on `main` at 120, 59 with the fix.
- **On `main` at 120**, the mission clock on the first pause read 4 s where the 60 run's
  read 1 s.
- **With the fix:**
  - "Mission Start" and the "Frontier Base Battle" card appear at the same moments
    (232–234 s, after the Start press that skips the intro).
  - At 1870 s Peppy's first radio line of the mission is on screen in both runs, with Fox in
    the same place.
  - At the next pause (1890 s) the mission clock reads 22 s in both.
  - The hit counts differ (4 against 2), as an open-loop replay drifts.
  - The user then played 14 minutes more at 60 (2020–2888 s), on foot all along. Replayed
    at 120 by virtual time, it runs at 59 frames a second against 30. It stays in step:
    Fox is at the same place on the map at the same moments (2320, 2710 and 2830 s), with
    the same objective count (TARGET 02).
  - But the 120 run does consistently worse: fewer hits (3 against 7 by 2320 s), lower
    health, and 2 lives left against 4 by 2830 s. Mission 1's flight shows fewer hits too.
- **Loading is quicker at 120:** it is CPU work, and the CPU runs twice as fast. Mission 2's
  intro cutscene therefore starts a few seconds earlier, and the Start press that skips it
  lines the runs up again.

### Mission 1 again, with the #59 patches

The `fortuna` comparison above, repeated (`fortuna5`, the v6 route, by virtual time):

- **Front end:** the title, menus and briefing show identical frames at the same moments up
  to 92 s.
- **Flight:** the scripted radio lines appear at the same moments (checked at
  110 and 146 s).
- **Hit counter:** it still trails at 120, 11 against 82 by 146 s.
- **Boot logos:** they now run at 60. On `main` they ran at 120, since they are paced by the
  budget too.
- **Loading screen (95–105 s):** its text types out behind the 60 run's, while its progress
  bar runs ahead. `main` shows the same, so it predates #59. The flight starts on time.

Frame dumps stay under `build/` and the scratch folders; they are game imagery, not for
the repository.

### On foot at 2× and 4× (#12)

Method: VS mode on Katina, two players on foot (the match runs at 30). A scripted run at
60 reaches the match. Then fixed inputs are added to its log by virtual time: turns, walks
and fire for each player. It is replayed at 60 (`GCN_REPLAY_BY_TIME=1`) and at 120
(`SFASSAULT_FPS=120`, `SFASSAULT_FPS_AT=140`, with `SFASSAULT_FPS_MULT=2` for 2×). Each
pilot's object (`*802A2B60` and `*802A2BA8`, 1 KB each) is logged every frame with
`SFASSAULT_FRAMELOG_PEEK`, and the frames are compared by virtual time.

- **The same at 2×:** a turn with the C-stick (90° a second), the aim, firing (muzzle
  flashes at the same moments), and the walking speed once reached (14 units a second, or
  0.467 a frame at 30 and 0.233 at 60). A movement counter in the pilot (`+0x34C`) counts
  at the same rate per second at both rates.
- **Not the same: speeding up.** From a standstill the pilot reaches full speed in about
  0.15 s at 60, 0.35 s at 2× and 0.7 s at 4×. A 3 s walk ends 1.1 units behind at 2× and
  2.3 behind at 4×, until a wall stops both. P2 walking through a door parts the same way.
- **The cause:** the pilot's movement filters, in `fn_8007CDC4` (on foot, walking): its
  velocity (`+0x160`) eases toward the stick's target, is damped, and its speed (`+0x148`)
  eases toward that. Each step takes a share of the gap per frame. The share is a constant
  times the square of the time step (sda-30240, 1 at 30 fps). So at 2× the share is a
  quarter of the original's (0.8 becomes 0.2) and at 4× a sixteenth. To match the original
  over time it would have to be 1 − (1 − 0.8)^½ = 0.55 at 2×, and 0.33 at 4×.
- **25 sites square that time step**, most of them in the pilot's movement code
  (`0x8007AE94`–`0x8007F89C`) and the rest between `0x800893B4` and `0x8009E3B8`. For a
  velocity kept in units per frame, the square is right for a constant force (gravity, a
  jump). It is wrong for damping and easing, which should follow the time step itself, or
  better the exact share above.
- **A jump with finer steps is also different from the original.** Once a frame, the game
  moves the height by the vertical speed (`+0x14C`). Then it adds gravity and thrust to the
  speed. At 30, this coarse step is part of the jump's height.
  - With finer steps and correctly scaled forces, the jump rose 2.06 units at 2× and 1.77
    at 4×. At 60 it rises 2.66.
  - The take-off's kick occurs once, and it also became smaller with the frame.
  - With the kick scaled back up, the jump rose too high: 3.19 at 2× and 3.47 at 4×.

#### The fix

Every site was read and sorted into one of three kinds (`recomp/patches.txt`, the last two
headings; helpers in `src/frame_rate.cpp`):

- **Easing and damping: corrected.** Each step removes a share c of the gap per original
  frame. At N times the game's rate, the share per frame becomes 1 − (1 − c)^(1/N). After N
  frames, the same share is gone as after one original frame (`sfassault_ease_mul`). At the
  original rate, the helper returns the game's own value.
- **The pilot's vertical forces: stepped as the original steps them** (`sfassault_vstep`).
  - The vertical speed changes only on every Nth frame, counted from the take-off.
  - Each change adds a full original frame of gravity, thrust, lift and drag.
  - The height moves by the speed every frame, so the motion is smooth.
  - Every Nth frame lands on the original's 30 fps trajectory.
  - The take-off gives its full kick and starts the count (`sfassault_kick_mul`).
- **Other constant forces: kept** as the square of the time step.

| Site (function) | What it is | Kind |
|---|---|---|
| `fn_8007AE78` | pilot turning: angle damping and easing; gravity | ease: corrected; gravity: stepped |
| `fn_8007B1D0` | pilot turning: angle damping and easing; gravity | ease: corrected; gravity: stepped |
| `fn_8007B510` | in the air: gravity, thrust from the stick, lift; angle easing; a direction vector | forces: stepped; ease: corrected; vector: kept |
| `fn_8007BBC0` | in the air: gravity, thrust from the stick, lift; angle easing | forces: stepped; ease: corrected |
| `fn_8007C2C8` | falling: gravity and vertical drag; angle easing | stepped (drag by its share N²); ease: corrected |
| `fn_8007C7A4` | the jump: take-off kick, lift and thrust while held, gravity, thrust from the stick | kick: given whole; forces: stepped |
| `fn_8007CDC4` | walking: velocity eases toward the stick, is damped; speed eases toward it | corrected |
| `fn_8007DCC8` | a force on the pilot (`0x8007E504`) | kept |
| `fn_8007F82C` | angle damping (`+0xE2`) at `0x8007FBBC`; two uses at `0x8007FA48` and `0x8007FAB4` | damping: corrected; the two others: unclear, kept |
| `fn_80089388` | a velocity's drag | corrected |
| `fn_80096474` | stores the squared step for gravity elsewhere (`0x80096660`, `0x80096804`) | kept |
| `fn_80098D60` | thrust | kept |
| `fn_8009BC40`, `fn_8009D228`, `fn_8009DD90`, `fn_8009E378` | forces on other objects | kept |

`recomp/steps.txt` has no scaled sites that matter here: at 0.25 the step scale only feeds
the fps variable.

#### Results

The same closed test, replayed at 60, 2× and 4×. Heights are in units. Times are in
seconds of virtual time. A jump's air time starts at the last frame on the ground. It ends
at the first frame back on the ground.

| | 60 (original) | 2× | 4× |
|---|---|---|---|
| Short jump (held 0.1 s): apex, air time | 2.664, 0.634 | 2.665, 0.617 | 2.665, 0.617 |
| Medium jump (0.4 s) | 3.278, 0.701 | 3.278, 0.701 | 3.278, 0.692 |
| Full jump (1.5 s) | 3.277, 0.701 | 3.277, 0.701 | 3.276, 0.692 |
| Walk from a standstill: furthest from 60 | | 0.38 | 0.55 |

- **Jumps** follow the original's trajectory: at the original's frame boundaries the
  height is the same to within 0.024 units, and each jump lands inside the same original
  frame. At 60, a landing shows only at the next 30 fps frame. At 2× and 4×, it shows at the next
  finer frame: up to 17 ms (2×) or 25 ms (4×) sooner. This causes all of the difference in
  air time.
- **Walking** speeds up as at 60: furthest apart at the start of a walk, about one original
  frame of movement (0.47 units), then in step. The turn, the aim and firing were already
  the same.
- **The dash** (L) runs in step to within 0.17 units, until it meets a wall corner. Sliding
  along that corner, the finer steps end up to 0.95 units further along. Collision is
  checked every frame, so it can part by a fraction of the original's step.
- **Hits and damage** were not reached in this test: a door separates the two players.
- The regression check at the original rate reports SAME (`fortuna`, `title-short`).

#### Mission 2 at 4×

Method: the mission 2 recording from #59, replayed by virtual time at 60 and at 120 (as
above, "Mission 2 on foot"). Player 1's position is logged every frame.

- At 120, the mission runs at 4×: 119.9 frames a second of virtual time, from the mission
  start (232 s) to the end of the recording (2889 s). At 60 it runs at 30.
- The runs stay in step until about 2320 s. Movement starts at about 1870 s. Until 2320 s,
  player 1 is within about 5 units of the 60 run at the same moments.
- At about 2340 s, the 120 run's pilot goes back to near the mission start. This looks like
  a lost life. The 60 run's pilot does the same at about 2680 s. After that, the open-loop
  replays part.

#### Frames a second at 120

Method: the missions 6–10 recording (`20261203-214217`, 74 min), replayed at 120 by virtual
time. The replay runs hidden and unpaced (`--fast`), at internal scale 5 and 16:9. The frame
log's host time gives the frames a second the PC reaches. The PC has a Ryzen 7 9800X3D and
an RTX 4090. The table gives frames a second over each second of virtual time.

| Scenes | Draw distance | Median | 5th percentile | Lowest | Seconds below 120 |
|---|---|---|---|---|---|
| 30 fps scenes at 4× (3121 s) | 2× | 178 | 137 | 84 | 21 (0.7%) |
| 30 fps scenes at 4× (3121 s) | 8× | 155 | 102 | 74 | 291 (9%) |
| Flight at 2× (298 s) | 2× | 410 | 301 | 270 | 0 |
| Flight at 2× (298 s) | 8× | 428 | 317 | 295 | 0 |

- At draw distance 2×, 120 holds except for short dips. The dips are at about 934, 1238
  and 2040 s of the recording.
- At 8×, 120 does not hold in many scenes. The lowest values are 74–80, at 120–540 s,
  1260–1320 s and 2820–3120 s.
- This agrees with the user's live play: 120 holds at 2× but not at 8×.
- An unpaced, hidden replay has no wait for the display. Live play can be a little slower.

## The Landmaster (#163)

The user found the Landmaster's aim too fast at 120. Method: a recording of mission 2 at
the 120 setting, cut just after Fox gets into the Landmaster (frame 15330). From there the
replay plays on at 30 (`--set=graphics.frame_rate=60`: the game's own rate, since the scene
runs at 30), at 60 (`SFASSAULT_FPS_MULT=2`, `SFASSAULT_FPS_MULT_FROM`) and at 120, with
scripted C-stick pushes timed in seconds (`GCN_INPUT`). The Landmaster's object is logged
every frame (`SFASSAULT_FRAMELOG_PEEK`). The pushes: full right for 3 s, right at 40 for
3 s, full up and full down for 1.5 s each, right at 25 for 3 s. Rates are degrees a
second.

| | 30 | 60 | 120 |
|---|---|---|---|
| Hull turn, full right | 83 | 78 | 81 |
| Hull turn, right at 40 | 37 | 40 | 40 |
| Hull turn, right at 25 | 20 | 20 | 20 |
| Turret pitch, full down, before the fix | 60 | 118 | 229 |
| Turret pitch, full down, after the fix | 60 | 60 | 59 |

- **The hull's turn already goes by the time step.** The C-stick's X turns the hull, and
  its rate per second is the same at every rate, within the measurement's spread.
- **The turret's pitch did not.** The update (`fn_8002D590`, the Landmaster's update
  function) moves the pitch (`+0x2E4`, from -15 to 45 degrees) by a constant times the
  input block's Y (`+0x1C0`) once a frame, with no time step. The pitch took the same steps
  at every rate, so at 120 (four times the game's 30) it moved four times as fast a second.
  This is what felt too fast.
- **The turret's aim to the side** (`+0x2E8`, 30 degrees each way) has a step of the same
  kind, but in every test the game took its other branch, which sets the aim from the stick
  directly. A follower (`+0x2F0`) turns the turret toward that aim at a rate that goes by the
  time step: the same per second at every rate.
- **The fix:** the two steps (`8002DCEC`, `8002DDC8`) are scaled by the step scale
  (`sfassault_lm_step`, `src/landmaster_aim.cpp`). The game truncates the pitch to a whole
  number each frame. At a quarter of the step that would drop more of a slow push, so the
  helper keeps the dropped fraction for the next frame. At the game's own rate it computes
  what the game computes.
- **Not the same:** the game smooths the C-stick once a frame. At 120 the pitch reaches its
  full rate in about a quarter of the original's 0.15 s. The rate it reaches is the same.
- **The mouse** (#118) turns the hull and the turret by the same angle for each count at 30, 60
  and 120, since it counts time and not frames
  ([onfoot-controls.md](onfoot-controls.md#mouse-aiming-in-the-vehicles-and-gyro-and-invert-y-per-mode-118)).

**Controls > Landmaster > Aiming** adds a horizontal and a vertical aim speed, 0.25 to 2,
1 (the original) by default. The vertical speed scales the pitch's step. The horizontal
speed scales the input block's X that turns the hull (`+0x1B0`, `8002FFDC`). It leaves the
turret's aim to the side (`+0x1BC`) alone: scaling that would shorten the turret's reach,
not slow it. Both are settings the guest reads, so they are logged in the input log and a
replay uses the recording's values. Measured with both at 0.5: the pitch at 30 and 29.5
(30 and 120 fps), the hull at 42, 19 and 10 for full, 40 and 25 at both rates: half the
speed. At 1.5: the pitch at 87, the hull at 1.5 times at 40 and 25, and 1.4 times at a full
push, where the hull's own top turn rate limits it.

## Vehicles in versus (#313)

A player reported three things in versus that differ at higher frame rates. Versus runs at 30 in the
original ("1×"), so the 120 setting is 4×.

**The method.** Hidden matches on Fichina with scripted pads. A local test hook puts a vehicle or a pilot at a
place at a given time. The same script runs at 1×, 2× and 4×. The hook is not in the repository. `SFASSAULT_FRAMELOG_PEEK`
logs the position, speed, state and health of each frame. "Main" is the build before the fix.

### 1. The Landmaster's rolls and hovers

The trick is real at 1×: rolls with a short hover between them gain height in the air. On main at 4× the tank fell.
The height is relative to the start, about 40 units up, with a roll each 0.8 s and a hover after each roll:

| Hover after the roll | Time | 1× | 4×, main | 2×, fixed | 4×, fixed |
|---|---|---|---|---|---|
| 0.10 s | 5 s | +4.8 | -2.0 | +4.2 | +4.1 |
| 0.17 s | 7 s | +2.8 | -5.5 | +1.7 | +1.5 |

With boosts in the pattern (a roll each 1.5 to 1.63 s), main at 4× went the other way: 5 to 8 units higher than 1×
after 7.5 s. With the fix it is within 1 unit.

| On the ground | 1× | 4×, main | 4×, fixed |
|---|---|---|---|
| Boost, distance | 15.9 | 0.5 | 15.9 |
| Drive from rest, sideways distance after 1 s | 8.0 | 15.3 | 7.9 |
| One roll, distance | 5.3 | 3.4 | 5.7 |
| Eight rolls, distance | 30.3 | 23.0 | 30.8 |
| Hover, height | 5.93 | 5.88 | 5.94 |

- **The cause.** The update (`fn_8002D590`) uses the time step for gravity, hover and drag. Other steps have none:
  - the kick of the boost: too weak at 4×
  - the pull of the tracks on the speed (`fn_8002D2D0`) and the wheel springs (`fn_8002C8E4`, `fn_8002C5DC`): too strong
  - the contacts of the hull (`fn_8002CC40`, `fn_8002CF00`): too strong
- **The roll.** It turns the hull by a fixed step until it passes 360 degrees. At 30 fps it goes 11 degrees too far, and
  the next roll moves along that tilt. At 4× it went only 3 degrees too far, so the trick lost its height.
- **The fix** steps the tank as the original does, like the pilot's jump. N updates make one original frame. The first
  one changes the speed by the whole frame's forces. Each one moves the tank by a 1/N share of that frame's move. A
  roll lasts the original's number of frames. The helpers are `sfassault_lm_*` in `src/frame_rate.cpp`.
- **The cost.** A roll, a hover or a boost waits for the start of the next original frame: 25 ms at most at 120.
  The turn and the aim run on every update, without a wait.

### 2. The Arwing in a wall

A landing moves the Arwing along a path of 1.5 s, with no test for walls. If the player lets X go, the
Arwing flies on from there, also from inside a wall. Each frame in a wall takes 70 of its 1,200 health and pushes it back.

- **The cause.** The damage has no time step. At 4× the Arwing took it four times as often, and it was destroyed before
  it was out.
- **The fix.** One contact hits a vehicle once in an original frame (`sfassault_contact_hit`, at the start of
  `fn_8004600C`). This also covers contacts between vehicles. The damage of weapons does not change.

40 flights from random places, with X held for 0.5 to 1.4 s:

| | 1× | 4×, main | 4×, fixed |
|---|---|---|---|
| Flights that start a landing | 24 | 8 | 25 |
| The same wall: time until 1,200 health is gone | 0.73 s | 0.32 s | 0.72 s |

Main has only 8, because its Arwing was destroyed in flight 13, also with 30,000 health. At 4× with the fix, half of the
flights end within 1.0 unit of the 1× flight after 3 s. The player's own place on the bridge was not known, so that
exact trick is not replayed.

### 3. A pilot who is run over

The launch is the original's: it occurs at 1× as often and as far. Nothing changed here. The player confirmed that it
also occurs at 60, only with special setups and not in normal play. A tank drives over a pilot at
random places, for 0.6 s (48 trials) and for 1.5 s (56 trials):

| | 1× | 4×, main | 4×, fixed |
|---|---|---|---|
| Pilots that the tank reaches | 24, 27 | 27, 28 | 23, 27 |
| Of them, faster than 40 units a second | 13, 15 | 14, 15 | 14, 19 |
| Top speed | 62, 65 | 57, 55 | 59, 58 |
| Farthest throw | 18, 44 | 11, 32 | 24, 43 |

### What stays the same

- At 1×, the memory of the pilot, the Landmaster and the Arwing is the same on main and with the fix, in each frame of a
  scripted drive and flight (480 frames each).
- At 4×, the pilot on foot (walk, jump, dash) is the same in each frame (1,500 frames).
- The aim of the Landmaster at 4× is the same: the hull turns at 83 degrees a second, the turret pitches at 63.

## The versus Arwing shot (#211)

The user saw the Arwing's shots in versus (Corneria, 4 players, 120) as a green flash at the
nose that "never went away from the Arwing". The first guess: a 120 fps patch scales the
shot's life but not its speed, or the other way round. The tests reject that guess.

**Method.** A route to a 4-player versus match on the Great Fox stage, where each player
starts in an Arwing (built from the user's recording and `GCN_INPUT` presses). From the
match start the replay plays on at Original (`SFASSAULT_FPS_MULT=1`), at 60 (2) and at 120
(4), with `SFASSAULT_FPS_MULT_FROM`. The stick and A presses come at the same moments in
seconds. `SFASSAULT_FRAMELOG_PEEK` logs the shot object each frame, and frame dumps show each
Original frame's moment at every rate.

**The shot object.** The flown Arwing's shot is an object whose update is `fn_80027E64`. Each
frame it adds its speed (+0x1C4) times the game's frame multiplier (sda-30232, which the fps
variable sets) to a distance counter (+0x1BC, at `80027F08`). When the counter reaches the
range (+0x1C0), the shot moves to its end point (+0x1B0) and the next frame it ends.
Otherwise it moves by its velocity. So the step goes by time, and the shot always ends at
the same end point.

| One shot, fired into open sky | Original (30) | 60 | 120 |
|---|---|---|---|
| Distance counter a frame | 18.52 | 9.26 | 4.63 |
| Speed, units a second | 555.6 | 555.6 | 555.6 |
| Frames until the end point | 6 | 11 | 22 |
| Time until the end point | 0.200 s | 0.183 s | 0.183 s |
| Counter at the end (range about 100) | 111.11 | 101.85 | 101.85 |

- **Speed and range are the same at every rate.** The end point is the same, within how far
  the Arwing moved between the runs.
- **The life differs by less than one Original frame.** Original reaches the end point in
  its 6th frame, with a short last step. At 60 and 120 the shot reaches it in finer steps,
  1/60 s sooner.
- **The frames look the same.** The streak flies from the nose to the reticle and gets
  smaller. With the stick held hard right (a fast turn), it shows at all three rates as a
  flash near the nose and a short streak. A press held for 1.5 s starts the charge after
  about 1 s at both rates.
- **In the original game the versus shot is short.** It flies about 100 units in 0.2 s. In a
  fast turn that looks like a flash at the nose. The user's presses at frames 10405 to 10454
  came with the stick held hard right.
- **Not reproduced.** The user's recording parts from the replay at the match start (frame
  5260, a clock jump at another poll), so the replay does not reach the user's Arwing on
  Corneria. The test used the Great Fox stage. Corneria, an Arwing boarded from on foot, the
  Landmaster's shell and the on-foot blaster at 120 were not measured. A recording on the
  current build that replays to the Arwing on Corneria can show a case these tests miss.

## Not covered yet

- **Menus and briefing at 120.** They run at the original rate instead. At 120 the menus'
  cursor repeat counted frames:
  - From boot, a replay at 120 parted at 36 s on Select Player. The cursor went one entry
    further, to "Guest" instead of "New User", and from there into Name Entry.
  - The 22 frame-driven integer sites over that stretch, scaled as steps, didn't fix it,
    and they broke rendering.
  - At twice their rate, the loading screen and briefing ran 6 s ahead by the briefing's
    first lines. The briefing runs at 30, paced by the frame budget, so that was likely
    the retrace callback fixed for #59. Worth trying again.
- **Other front-end screens** (VS mode, Options, Bonus) are assumed to live in the same
  module; not checked.
- **The pause menu in a mission** runs at 120; its two entries have not been tried there.
- **Cutscenes in missions** run at 120 (four times their 30) with the time step told 120; their
  speed and voice sync are not checked. The flight-to-Fortuna cutscene at 300 s was not
  reached in step.
- **Hits and damage at 120.** In both missions, the 120 run scored fewer hits than the 60
  run. On foot, it also lost more health and lives. Its progress stayed in step with the 60
  run.
  - The closed test (above, "On foot at 2× and 4×") found the cause in movement. At 120, the
    pilot changed speed more slowly, and its jumps were lower. The fix corrects both.
  - That test did not reach hits and damage. A replay of a mission at 60 against 120 can
    show any remaining drift.
- **Not checked at 120:** Fortuna's surface, the boss, missions after 2, the Landmaster in
  missions (its movement in versus is checked, above), and the Arwing in mission 2.
- **The Arwing's speed in a somersault or a U-turn, and while it goes down,** changes by a fixed step a frame
  (`8004CD00`, `8004CDEC`, `8004C830`), with no time step. This was read in the code, not measured (#313).
- **Sound.** It is driven by time and should be unaffected, but no 120 fps run has been
  listened to (all runs were silent).

## Finding what still steps per frame

1. `python -I tools\find_steps.py build\gen` lists the static candidates (7,840): a load,
   an op `translate_step` can scale, and a store back to the same address.
2. On a `-DGCN_WATCH` build, run `GCN_STORE_HIST` over the same stretch of virtual time at
   60 (`GCN_REPLAY_BY_TIME=1`) and at 120 (`SFASSAULT_FPS=120`, `SFASSAULT_FPS_AT`). Take
   the frame windows from each run's `SFASSAULT_FRAMELOG`. A site that runs about twice
   as often at 120 is frame-driven; one that runs as often is driven by time (sound,
   timers) and must not be scaled.
3. Leave out sites in functions that read the time step variables above: the patch
   already covers them.
4. Try a list with `GCN_STEP_ONLY` / `GCN_STEP_SKIP` on a build whose `steps.txt` holds
   it. A broken site shows as a run whose frame log stops. Run a few subsets in parallel
   for about a minute each.

`steps.txt` keeps the sites known not to scale. After adding a table for the first time,
re-run cmake: ninja only learns of new table files at configure time.

## Follow-ups

- Done (#213): a recording made during a replay now has the replayed part's clock jumps,
  poses and settings, and starts the console's clock at the replayed time. A route that you
  play on from replays exactly. A recording made that way by an older build does not.
- `--sample` on the `fortuna` route faulted (host null dereference) at about frame 23000,
  just after `m9.rel` was linked a second time. Plain replays don't fault.

## Future work

Truly unlocked rates (any refresh rate, through frame interpolation) are out of scope.
They would need the game's transforms for two frames and a blend between them. The time
step could also take other multiples (180, 240) with a VI rate to match, but nothing
here has tried that.
