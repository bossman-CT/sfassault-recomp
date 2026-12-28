# On foot: free camera and free aim

Issue #117. The port adds two options for the on-foot parts, in Controls > On foot:

- **Camera = Free**: the right stick or the mouse turns the camera around the pilot, apart
  from where the pilot faces. The left stick (or the keys bound to it, such as WASD through
  Controls > Remap) walks relative to the camera. The pilot turns to the camera's way while it
  walks or shoots. With the mouse, left button shoots, right button toggles the scope and the
  wheel switches weapons, as with Aiming = Modern.
- **Aim = Free** (needs Camera = Free): the pilot always aims at the point at the centre of
  the screen, so shots go where the camera points.

Both are Original by default. With Original, nothing here writes to the game, and
`tools\regress.ps1` stays SAME. This page says how the game places its camera, turns the pilot
and picks a shot direction, measured on USA `GF7E01`, and how the options work.

## The settings

| Key | Values | Default | What |
|---|---|---|---|
| `controls.onfoot.camera` | Original, Free | Original | Free: the right stick orbits the camera |
| `controls.onfoot.aim` | Original, Free | Original | Free: the pilot aims at the screen centre (with Camera = Free) |
| `controls.onfoot.camera_speed_x` | 0.2 to 3.0 | 1.0 | 1.0: 180 degrees a second with the stick fully over |
| `controls.onfoot.camera_speed_y` | 0.2 to 3.0 | 1.0 | 1.0: 120 degrees a second |
| `controls.onfoot.camera_invert_x` | on, off | off | Stick right turns the camera left |
| `controls.onfoot.camera_invert_y` | on, off | off | Stick up tilts the camera down |
| `controls.onfoot.camera_mouse` | on, off | on | The mouse turns the camera (player 1), and its buttons shoot and scope. `controls.onfoot.mouse` does this too, with every controller setting (#297) |
| `controls.onfoot.camera_mouse_speed` | 0.01 to 0.5 | 0.08 | Degrees for each count of mouse movement |
| `controls.onfoot.camera_mouse_invert_x` | on, off | off | Mouse right turns the camera left |
| `controls.onfoot.camera_mouse_invert_y` | on, off | off | Mouse forward tilts the camera down |

Camera and Aim are `AffectsGuest` settings: they are latched per guest frame, logged in the
input log and applied by replays. The speeds and inverts only change what the host's filter
hands the guest, and the guest gets that through the input log (see
[Replays](#replays-and-exactness)).

The options need the game's **Dual Stick** controller setting (Options > User Settings > a
player > Controller Setting). With Single Stick or R Button Run, the left stick turns the
pilot, so there is no free stick for the camera; the options then do nothing.

## How the game places its camera

### The camera task

Each player's view comes from a camera task. In versus on Katina Outpost, player 1's task
was at `0x80D58780`. Its function table (at +0x20 to +0x2C) holds `fn_8003F224` (the update),
`fn_8003F1D4`, `fn_8003ED20` and `fn_8003ED3C` (builds the view).

| Offset | Type | What |
|---|---|---|
| +0x40 | 3 floats | The eye (x, y, z) |
| +0x50 | s32 | Pitch. Negative looks down; -1280 (about -7 degrees) at rest on foot |
| +0x54 | s32 | Yaw. The view looks along (-sin yaw, -cos yaw) in x and z |
| +0x58 | s32 | Roll |
| +0x5C | float | Field of view, 60.0 |
| +0x6C to +0x7C | floats | Near, far, shake |
| +0x90 | matrix | The view matrix, built from the eye and the angles later in the frame |
| +0x100, +0x210 | 3 floats | Copies of the eye |
| +0x114 | s32 | The player whose view this is (0 to 3) |
| +0x170 | s32 | How many controllers the task has |
| +0x1B0 | s32 | The controller in charge |
| +0x1D4 | pointers | The controllers |
| +0x1F4 to +0x1FC | | The blend list and its weights (12 bytes each) |
| +0x210 to +0x230 | | The blended result: eye, then angles at +0x220 to +0x228 |
| +0x248 | | The shake angle |

Angles use the game's units: a full turn is 65536.

### Controllers

The task does not place the camera itself. It asks its **controllers**, blends their results
and copies the blend into the task:

- `fn_8003F224` calls each active controller's update through its function pointer at
  controller +0x20 (call sites `0x8003F2BC` and `0x8003F320`).
- A controller holds its own result: eye at +0x40, angles at +0x50, field of view at +0x5C.
- `fn_8003B898`, `fn_8003B5A8` and `fn_8003C180` blend the results.
- `0x8003F824` to `0x8003F864` copy the blend into the task: the eye (store at `0x8003F82C`),
  then pitch, yaw (store at `0x8003F84C`) and roll.

On foot, in versus and in the story (mission 2 was checked), the controller in charge is
`fn_80041250` (0x914 bytes). It keeps the eye about 4 units behind the pilot and about 1.1
above its feet, and turns with the pilot's aim: the camera's yaw is the pilot's aim yaw plus
0x8000. Any wall collision for the camera is inside the controller. It was not found.

### The view

`fn_8003ED3C` builds each player's view from the task. At `0x8003F144` it calls
`fn_800182F0` with r3 = task + 0x40 and r4 = the player. `fn_800182F0` fills one entry of
the view array:

| Address | What |
|---|---|
| `0x8029B2F0` + 0xBC × view | +0x00 eye; +0x0C, +0x0E, +0x10 s16 pitch, yaw, roll; +0x14 s16 field of view (0x2AAA = 60 degrees); then the viewport (318, 446, aspect 1.403, 160, 224), +0x34 a basis matrix, +0x50 an eye copy, +0x80 the view's translation, +0x8C far (554.3) |
| SDA -32656 (r13 = `0x8038D020`) | The current view |
| `0x802D2AA8` | A list of each view's eye |

`fn_80011F78` also writes the view array (from `0x8001200C`). `fn_8007FE88`, called from the
pilot's update at `0x8007875C`, sets a first-person view from the pilot while a flag is set
(probably the scope).

`0x802A6620` is a pool of 300 entries of 0xA0 bytes that `fn_80032DF8` sets up; some entries
point at the object a camera follows. It is not a camera table of its own.

`0x802FA3C0` changes every frame but holds a per-joint model-view matrix (written by
`fn_8015D0D0` for each model), not the camera.

## How the game turns the pilot and picks a shot direction

The players' objects are listed at `0x802A2B60` + 0x48 × player. On foot the entry is the
pilot (`0x80D843A0` for player 1 in versus):

| Offset | Type | What |
|---|---|---|
| +0x40 | matrix | The yaw as a matrix |
| +0x70 | 3 floats | Position (x, y, z); the feet. +0x80 holds a copy |
| +0x134 | bytes | +0x136: the controller setting (2 = Dual Stick) |
| +0x154, +0x156, +0x158 | s16 | Pitch, yaw, roll. The pilot faces (sin yaw, cos yaw) in x and z; yaw -16384 faces -x |
| +0x15A, +0x15C, +0x15E | s16 | Changes added to those each frame (`fn_8007CF88`, about `0x8007D5E4` to `0x8007D610`) |
| +0x1E0 | s16 | Aim pitch. Positive aims down; clamped at 12288 (67.5 degrees) |
| +0x1E2 | s16 | Aim yaw: the yaw plus the offset at +0x1E8 |
| +0x1E6 | s16 | The aim pitch it moves toward |
| +0x1E8 | s16 | Aim yaw offset (the C-stick moves it a little below the turning threshold) |
| +0x25C, +0x264 | | Change when the pilot shoots |
| +0x36C, +0x370, +0x374 | 3 floats | The aim direction, a unit vector (+0x370 is the sine of the pitch, positive up) |

- In Dual Stick, the C-stick turns the pilot: C-stick right makes the yaw rate (+0x15C)
  negative, about -470 a frame at 60% deflection. Turning right lowers the yaw.
- The left stick walks relative to the pilot's own yaw, not the camera's. A test that turned
  the camera 90 degrees and pushed the stick up still walked the pilot along its own facing.
- Shots go along the aim direction at +0x36C, which the game builds from the aim yaw and
  aim pitch. The green reticle is drawn where that direction points, so it moves with the aim.
- `fn_8007CF88` and `fn_8007D630` (pilot code) read the view array.

## Lock-on

`fn_80077AF4` (the pilot's update) calls `fn_800335CC` at `80077CCC` with r3 the pilot, r4
the aim block (pilot +0x368), r5 the gun (a point near the pilot's hand), r6 a direction from
the aim angles, and r7 the level. For the blaster the level is the charge: 0 to 3 at the
thresholds 0x3200, 0x6400 and 0x9600 of the u16 at pilot +0x24E. Other weapons take it from
their table, byte +10 of a 0x24-byte entry at `0x8022BB20`.

The aim block, pilot +0x368:

| Offset | Size | What |
|---|---|---|
| +0x04 | 3 floats | The aim direction (pilot +0x36C) |
| +0x10 | 3 floats | The pilot's velocity, which the lead check subtracts |
| +0x1C, +0x1E | s16 | The reticle on a 640 × 448 screen, x and y |
| +0x20 | s16 | 1: the reticle point is in front of the camera |

`fn_800335CC`:

1. Puts the reticle point at the gun plus the direction times the reticle distance (byte +3
   of the weapon's level entry: 30 for the blaster), projects it, and stores the reticle.
2. Calls `fn_8003488C`, the search, with the level's block at `0x802A3050 + level × 40` (s16
   +0 the shot's speed × 3.6, s16 +2 the search range) and the box (byte +1 of the weapon's
   level entry, `*(0x80225CF8 + weapon × 4) + level × 4`; the weapon is byte +0x143 of the
   player's 0x48 bytes at `0x802A2B60`).
3. Keeps the result in the lock table, `0x802B2530 + 0x20 × player` (+0 the target's ID or
   -1). The reticle drawing (`fn_800372E0`) reads it too.

The shot speeds below take the time unit as a second, as the target velocities in the pool
seem to.

| Level | Shot speed (units a second) | Range | Box (half, pixels) |
|---|---|---|---|
| 0 (blaster) | 167 | 80 | 45 |
| 1 to 3 (blaster, charged) | 167 | 160 | 55 |
| 4 | 97 | 350 | |
| 5 | 1111 | 500 | |

`fn_8003488C` goes through the target pool (a pointer at `0x802A65A0`, the count in the high
half of `0x802A65A8`, 0xA0 bytes an entry: +0 the object, +0x40 its position, +0x90 its
velocity). It keeps a target when all of these hold:

- Its flags (u16 at object +200) have a bit of 0x7F0 and 0x4000, and no bit of the team mask
  (0xF in a story mission). It is not the pilot.
- It is within the range + 1 of the gun, and farther from the camera than the gun.
- On the screen, it is within the box of the reticle, in x and in y.

The nearest such target to the gun wins. Then:

- A ray from the gun (`fn_80061F84`) must reach it.
- The aim direction becomes the direction from the gun to it (auto-aim), whether or not it
  locks.
- The lead check (`fn_80030E34`) must find a lead direction, and that direction must be
  within 7 degrees of the direction to the target (cosine 0.99255, the float at
  `0x802A2D14`). It compares the lead with the direction to the target, not with the aim,
  so parallax does not change it. Then the aim direction becomes the lead direction, and the
  target locks.

The game does not turn the pilot toward a lock. In a locked stretch of the evidence
recording, only `fn_8003488C` read the pilot's aim direction.

### What the evidence recording showed

`katina-wide2` (16:9, 120 fps, Free from frame 13947), frames 29500 to 38400, every 4th frame:

- The ships high in the sky were 150 to 400 units away, beyond the charged range of 160.
- A ship 105 to 160 units away, within 4 degrees of the centre, never locked while charged
  (frames 32244 to 32492). The search found it, and the lead check rejected it: it crossed
  the view at about 62 units a second, which needs about 22 degrees of lead at 167.
- Low ships 20 to 30 units away (frames 35892 to 35990) and ground targets 30 to 45 units
  away (frames 36328 to 36440) were in the box, and the ray from the gun did not reach them.
- These rules are the same with the Original camera. What Free aim changed was the box,
  1.8 degrees below the centre of the screen. This change moves it to the centre.

## How the options work

Four patches in `recomp/patches.txt` call `src/free_aim.cpp`:

| Patch | Where | What |
|---|---|---|
| `8003F868` | `fn_8003F224`, after the blend is copied into the task (r30) | `sfa_freecam_orbit`: turns the camera and the pilot |
| `8003F144` | `fn_8003ED3C`, before `fn_800182F0` | `sfa_freecam_view`: notes each player's task, for the developer's probe only |
| `80077CCC` | `fn_80077AF4` (the pilot), the call to `fn_800335CC` | `sfa_freeaim_lock`: the aim direction from the gun to the line of sight |
| `800337F0` | `fn_800335CC`, before it projects the reticle point | `sfa_freeaim_reticle`: the reticle point on the line of sight |

### On the host: the pad filter

The input filter in `controls.cpp` calls `free_aim::apply()` last. It is not a filter of its own,
because filters run in the order of the static initializers: with MinGW, the last linked runs
first. Until #118 it ran before `controls.cpp`, which then dropped its request for the mouse
(step 3) and put Aiming = Modern's C-stick back (step 5).

While Camera = Free and the port's player is on foot with Dual Stick:

1. It reads the right stick raw (`input_ports::raw`), so it does not depend on what other
   filters did to the C-stick. Keys bound to the C-stick come in as they were before Modern,
   the gyro and the flips. A radial dead zone of 0.12 and a square curve shape it.
2. It turns the stick into degrees for this host frame (speed × time since the last frame)
   and applies the stick's inverts.
3. On port 1, with the mouse on, it asks `input_ports` for the mouse (`want(WantMouse)`,
   added to what other filters want). The window then holds the
   cursor in relative mode; the menu lets it go. It adds the mouse's movement (mouse speed ×
   counts, with the mouse's inverts). Left button gives R and the full trigger, right button
   X, a wheel notch A for three updates.
4. It hands the turn to `free_aim::add_turn()`, which saves it up for the next game update.
   The gyro's turn (#118) is added to it, timed by the guest's clock.
5. It centres the C-stick, so the game does not turn the pilot itself.
6. It turns the left stick by the angle between the camera's heading and the pilot's yaw,
   so the pilot walks relative to the camera. Keys bound to the stick reach the filter as the
   stick, so they walk relative to the camera too; a diagonal is kept within the stick's
   reach. The input log records the turned stick.
7. It marks "align" while the left stick is pushed or R is held.

While the game's own camera is in charge (the scope, a cutscene), the filter leaves the
C-stick to the game, and the mouse aims with the C-stick instead, at the camera's mouse speed and with
its inverts ([onfoot-controls.md](onfoot-controls.md#the-mouse-with-every-controller-setting-297)).

### On the guest: the camera task's update

At `8003F868`, while Camera = Free, the pilot is on foot with Dual Stick and the controller in
charge is `fn_80041250` (a cutscene's or the scope's camera is left alone):

1. It takes the saved-up turn and align flag through `input_pose("freecamN")`.
2. On the first frame, the camera's heading starts at the game's own heading.
3. It adds the turn to the heading and tilt; the tilt is clamped to -67.5 to 56 degrees.
4. It **orbits** the game's result: the eye turns about the point of the line of sight that
   is level with the pilot, by the difference between the free heading and the game's yaw. A
   tilt below the game's raises the eye over the pilot; a tilt above it only turns the view,
   so the eye does not drop behind the pilot's head.
5. While the pilot walks or shoots (or always, with Aim = Free), it turns the pilot to aim at
   the point 100 units along the line of sight from the eye. It writes the yaw, the aim yaw and
   the aim pitch and their target, and zeroes the yaw rate and the aim yaw offset.

### On the guest: the aim and the lock-on

At `80077CCC`, while the pilot aims along the line of sight (step 5), just before the pilot's
update calls `fn_800335CC` ("Lock-on", below):

1. It sets the direction (r6) to the unit vector from the gun (r5) to the point 100 units
   along the line of sight from the eye. The game copies it into the aim direction (+0x36C),
   and shots go along it.
2. At `800337F0`, it puts the reticle point at that same point of the line of sight, in place
   of the gun plus the direction times 30. The reticle, and the lock search's box around it,
   then sit at the centre of the screen.

The gun is about 1 unit from the line of sight (median of 11,300 frames of the evidence
recording, `katina-wide2`), and about 5 units in front of the eye. So a shot with no target
passes within about 1 unit of the line of sight at any distance up to about 200. The game's
own auto-aim ("Lock-on") still turns the shot to a target in the box.

Before this change, the aim met the line of sight at 30 units, from the pilot's position
plus 1 up, not from the gun. The reticle point then sat about 13 pixels (about 1.8 degrees)
below the centre of a 640 × 448 screen, and the box with it. A shot with no target crossed
the line of sight at 30 units and went farther from it after that.

Because the game's controller follows the pilot's aim, and the pilot faces the camera's way
while it moves, the game's own result stays close to the free heading. The orbit is then
small, and the game's framing stays.

### Replays and exactness

- The guest changes guest memory only from logged input: the turned pads and the
  `pose freecamN` lines. A replay applies them at the same reads, so it is exact. A recording
  made with Camera = Free (scripted turns, walking and shooting in versus) replayed with the
  same guest state at every frame.
- With Camera = Original, the filter returns before it changes the pad, and the guest hooks
  return before they read or write guest memory. The patches at `8003F868`, `80077CCC` and
  `800337F0` then run only the instructions they replace.
- In netplay, free aim is off (`camera_free()`), so the hooks change nothing there either.

## Limits

- **Camera collision**: the orbit is applied after the game's controller, so a turned camera
  can go into a wall. The game's own collision, wherever it is, applies only to its own result.
- **The game's lock rules stay**: a target must be within 80 units (160 when charged), in the
  box, in clear view of the gun, and need less than 7 degrees of lead ("Lock-on"). A ship that
  crosses the view fast cannot be locked, with either camera. A lock assist would change
  the game's rules, so it would be a separate option.
- **Homing launcher**: not tested. The evidence recording has only the blaster. The launcher
  goes through the same `fn_800335CC`, so the reticle and the box move the same way.
- **Dual Stick only**, as above. With Mouse aiming on, the game plays as Dual Stick whatever the profile
  says (#297), so the free camera works then with each setting. The game's Invert Y and Controls > Aiming flips apply to the
  C-stick, which Free takes away; the camera has its own inverts.
- **Gyro** turns the camera since #118, through `add_turn()`: with Aiming = Modern's Gyro aiming
  at its Gyro speed, else with Controls > On foot's Gyro at On. Tested with a scripted gyro only
  (`SFASSAULT_GYRO_TEST`), not with a real controller.
- **The scope with the mouse** was not tested: the versus route's pilot has no scope weapon.
- The mouse is player 1's only, as `input_ports` gives it.
- The turn's size follows host time, so it does not change with the frame rate (60 or 120).

## Tests

- Versus, Katina Outpost (route `vs-katina-dual`, played on with `GCN_INPUT` after its end):
  turn, tilt, walk forward and sideways, shoot, at 60 and 120 frames a second; Aim = Free;
  the recording of that run replays exactly.
- Story mission 2 on foot (a cut of a recording): the same controller, turn, walk and shoot.
- Mouse and keyboard, in versus with `GCN_INPUT` and a `--controls=` file that binds WASD to
  the stick: `MX10` turns the camera right (about 0.8 degrees an update), `MY-10` tilts it up,
  `KW` walks along the camera's heading, `KD` strafes right of it, `MBL` shoots (the pilot
  turns to the camera and its shot state changes). The recording of that run, with Aim = Free,
  replays with the same guest state at every sampled frame. `MBL`, `MBR` and `K<key>` are
  scripted presses added to gcn-recomp for this (its `docs/diagnostics.md`).
- 16:9: the options change the camera, not the projection. Versus is split screen, and its
  frame dumps stayed 4:3, so this showed nothing new there.
- `tools\regress.ps1` with both options Original: SAME on all six routes, against baselines
  made from the same tree without the two patches and without the gcn-recomp change.

### The developer's probe

`free_aim.cpp` keeps a probe for this page's measurements:

- `SFASSAULT_FREEAIM_LOG=<item>,...`: each guest frame with player 1 on foot, prints the
  frame, the pilot, the camera task and each item. An item is a hex address, `p+<hex>` (from
  player 1's pilot), `c+<hex>` (from player 1's camera task) or `*<hex>+<hex>` (through the
  word at an address); `<item>#<hex bytes>` prints a range.
- `SFASSAULT_FREEAIM_SKIP`, `_EVERY` and `_FRAMES` pick the frames; after `_FRAMES` the run
  ends. `SFASSAULT_FREEAIM_FROM=<frame>` starts the probe at that submitted frame, and
  `SFASSAULT_FREEAIM_UNTIL=<frame>` ends the run there.
- `SFASSAULT_FREEAIM_TARGETS=1` adds, for each logged frame, the targets in the pool within
  400 units and 30 degrees of the line of sight: ID, flags, distance, height, angles off the
  line of sight, velocity, and `LOCK` on player 1's lock.
- `SFASSAULT_FREECAM_LOG=1` prints each change of the camera controller in charge.
  `SFASSAULT_FREECAM_CTRL=<hex>` lets the free camera follow one more controller, to try one.

For example, with the route played on with scripted input:

```powershell
$env:SFASSAULT_FREEAIM_LOG = 'p+70#C,p+154#C,p+1E0#C,c+40#C,c+50#8'
$env:SFASSAULT_FREEAIM_UNTIL = '6420'
$env:GCN_INPUT = '6150:CR60:60,6230:SU:50,6330:R:20'
.\build\sfassault.exe --replay=saves\routes\vs-katina-dual --hidden --fast --no-input-log --scale=1 --set=controls.onfoot.camera=free
```
