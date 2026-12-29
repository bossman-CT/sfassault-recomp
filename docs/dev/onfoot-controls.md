# On-foot controls and the player's mode

Issue #48 (a modern on-foot scheme) and #40 (per-vehicle settings) both need to know how
the game controls a pilot on foot and what each player is doing. This is what the game does,
measured on USA `GF7E01`, and what the port adds on top.

## The game's three controller settings

Each player profile picks one (Options > User Settings > a player > Controller Setting).
**Guest**, which versus and a fresh file use, is Single Stick. Each profile also has
**Invert Y Axis** for the Arwing, the Landmaster and the pilot (all YES by default: up looks
down), and Rumble. The settings are saved with the profile on the memory card.

On foot (the Pilot tab of Controller Details):

| Control | Single Stick | Dual Stick | R Button Run |
|---|---|---|---|
| Control stick | move and turn | move and strafe, relative to the view | aim (turn and pitch) |
| C-stick | switch weapons | aim (turn and pitch) | switch weapons |
| R | aim, with the stick | shoot | run forward |
| A | shoot | switch weapons | shoot |
| L | fix alignment; L + stick rolls | reset alignment; roll | fix alignment; L + stick rolls |
| B / X / Y / Z | barrier / scope on-off / jump / enter a vehicle | same | same |
| D-pad | switch maps | same | same |

The Landmaster aims the same way (R + stick in Single Stick, the C-stick in Dual Stick, the stick in
R Button Run, where R drives forward); the Arwing flies with the stick in all three.

Dual Stick is the twin-stick layout of current shooters. The other two keep move and aim on
one stick.

## How aiming responds

Measured in versus on Katina Outpost, at the game's 60 frames a second, by holding the
C-stick at fixed deflections (`GCN_INPUT`'s `CR20` and so on, in units of the pad's 0 to 100)
and reading the view's yaw matrix and the aim pitch each frame (`GCN_WATCH`):

- **Turning and pitch are rates.** Turn rate against C-stick deflection in Dual Stick:

  | Deflection | 10 | 20 | 30 | 40 | 50 | 60 | 70 | 80 to 100 |
  |---|---|---|---|---|---|---|---|---|
  | Degrees a frame | 0 | 0.72 | 1.19 | 1.70 | 2.17 | 2.65 | 3.17 | 3.36 |

  Linear at about 0.048 degrees a frame per unit of deflection, with nothing below about 10 (for the
  view; the aim turns from 8, [below](#modern-by-time-300)),
  and capped at 3.36 degrees a frame from about 75. A frame here is one of the game's own updates on
  foot, 30 a second, so the cap is about 100 degrees a second (#297; an older text said 200). The pitch
  follows the same curve. Single Stick turns at the same 3.36 at full deflection.
- **No acceleration, little lag.** The rate follows the stick through a smoothing of about
  45% a frame, so it is at full rate within about five frames and stops as quickly.
- **Pitch is clamped at ±67.5 degrees.**
- Below the turning threshold the C-stick moves the camera a little without turning the
  pilot.

What feels clunky, then, is a linear response with a low ceiling: fine aim and fast turns
share one straight line that tops out at 100 degrees a second.

## Where the game keeps it

main.dol addresses (so the same in every scene):

| Address | What |
|---|---|
| `0x802A2B60` + 0x48 × player | +0: the player's pilot object (`PILOT(FOX)` and so on). The same object while the pilot sits in a vehicle. +0x14, its top byte: 1 while the game offers a vehicle to get into (its "Press Z / Ride" prompt), else 0 (#162) |
| `0x802A6620` + 0xA0 × player | +0: the object the player's camera follows (the pilot or vehicle in versus, a camera object of its own in a story mission); +0x10: its yaw as a 3×4 matrix (yaw = atan2(m[0], m[2])) |
| `0x80386B04`, `0x8038593C` | the game is paused: the first set, the second clear |

A game object has its name (a string, or `NULL`) at +0x1C and its update function at +0x20;
the top byte of +4 says what kind of object it is (5 a pilot, 6 an Arwing). A pilot's update
is `0x8007871C`. A pilot's +0x100 is the vehicle it rides (0 on foot), the byte at +0x136 the profile's
controller setting (0 Single Stick, 1 R Button Run, 2 Dual Stick) and its +0x370 the aim pitch, as a sine (positive up).

**The player's mode** (`src/game_mode.h`): on foot when the pilot rides nothing; in a vehicle,
an Arwing for kind 6 (both the all-range and the on-rails Arwing of mission 1) and taken to be
a Landmaster for kind 7, and on a wing for an Arwing that is not flown by a player (below). A parked object of kind 7 sits in versus on Katina Outpost beside one
of kind 6. With player 1 driven into it (#141, the `vs-katina-tank` route), the pilot's vehicle
is that object and the mode reads Landmaster, Dual Stick: kind 7 is the Landmaster. While the game is paused
(`0x80386B04` set, `0x8038593C` clear, the same in story and versus) there is no mode, nor
without a pilot (the title and menus).

**Riding on a wing** (story mission 3, Fox on Falco's Arwing, shooting the plasma cannon): the pilot's
vehicle is an Arwing too (kind 6), so it read as Arwing until #78, but it is not the one the player
flies: its update function is `0x80055A4C`, a flown Arwing's `0x8004AE38`. Measured by replaying the
mission 3 recording to the wing ride and then scripting the sticks (`GCN_INPUT`): the **C-stick** aims
(Dual Stick profile; the control stick barely moves the aim), and C-stick up *lowers* the aim
(`pilot +0x370`), as on foot with the game's default Invert Y. So the mode is `OnWing` ("on a
wing"), and **Flip aim up/down on foot** flips it too, with the same stick per controller setting.
The other two controller settings were not tried on the wing; the pilot's own update drives the aim
there, so they are taken to follow the on-foot rule. Which of the game's two Invert Y settings
(Pilot or Arwing) the wing reads was not told apart: both were the default.

The camera's table, `0x802A6620`, is no guide to the mode: in versus each entry is the
player's pilot or vehicle, but in a story mission on foot the camera follows a camera object
of its own.
`SFASSAULT_MODELOG=1` prints each player's mode as it changes, with the frame.

## What the port adds

**Controls > Aiming** in the menu (F1): **Flip aim up/down on foot** (also riding a wing), **in the Arwing** and
**in the Landmaster**, all off by default. Each flips the stick that aims in that mode on top of
the game's own Invert Y, which is per profile and reachable only from the title screen's
Options; these can change mid-mission (`src/controls.cpp`, through `input_ports::add_filter`,
read every update). On foot the stick follows the profile's controller setting, read from the
pilot (the byte at +0x136: 0 Single Stick, 1 R Button Run, 2 Dual Stick): the C-stick in Dual Stick, the
control stick in R Button Run, the control stick while R is held in Single Stick. The Arwing
flips the control stick. The page also says where the game's own settings are.

The input log records the pad after the flip, so a replay plays back what the game saw,
whatever the switches say now.

**Controls > Controller**: the face-button layout, the gyro and its sensitivity for every port,
the same settings as `controls.txt`'s. Each reads "From controls.txt" until changed in the menu,
and then wins over the file.

The game's modes (`src/game_mode.h`) are there for aiming settings that differ by mode, such as
the Modern on-foot scheme (#48).

**Controls > On foot > Aiming: Modern** (`src/onfoot_modern.cpp`, off by default), with the
game's Dual Stick controller setting, where the C-stick aims. With the others the game's own
aiming stays. It rebuilds the C-stick from:

- **the right stick**, read raw (`input_ports::raw`): a radial dead zone (0.08), then each axis's
  part of the push (5% each, so pushing straight up doesn't drift sideways) through a response
  curve (exponent 2) from a slowest turn (deflection 14, 13 degrees a second) up to a speed for each axis
  (0.75 and 0.6 of the top speed). Holding the stick at the edge for 0.12 s raises that to the top speed over 0.25 s
  (acceleration);
- **the gyro** (on foot only, from the port's own gyro dead zone, smoothing and hold button), by how
  far it moves.

The mouse adds to the C-stick after that, with Original as with Modern
([below](#the-mouse-with-every-controller-setting-297)).

It works in the game's terms, a share of the top speed each game frame, so the same settings hold
in one-player and split-screen play and at any frame rate. The share maps onto the C-stick as
the game's response does: 14 for the stick's slowest turn, 75 for the top speed, and 8 to 13 for a
slow turn of the gyro. What a frame can't give is kept and given later: a quick turn past the top
speed comes a moment later.

Measured on the Dual Stick versus route, defaults, degrees a frame (Original in brackets):
right stick at 30%: 0.51 (1.19); at 60%: 1.04 (2.66); all the way: 2.5, then 3.35 after the
acceleration (3.36).

### Modern by time (#300)

Full stick turns the aim 100.8 degrees a second at 30, 60 and 120, and each deflection gives the same
share of that at each rate. So a share holds at any frame rate. What was wrong was the port's own
numbers:

- **The gyro's scale.** The port took 3.36 degrees for each of 60 frames, 201.6 degrees a second. So the
  aim turned half as far as Gyro speed says, at every frame rate.
- **Slow gyro turns.** The port gave a turn slower than deflection 14 as short pushes. The game's
  smoothing takes about half of those away. So a slow turn moved the aim a quarter of the way.
- **The stick's acceleration** counted frames: 7 frames, then 15. At 30 it took 0.7 s, at 60 0.37 s, and
  at 120 0.18 s.

Now the gyro's movement is added up at each input poll, on the guest's clock. The game's frame rate (its
variable at `0x80385AF4`) turns it into frames of top speed. The acceleration takes 0.37 s at each rate,
as it did at 60.

**Small deflections.** Below 14 the aim (pilot +0x1E2) still turns, at a constant rate. The body (+0x156)
stands still until the aim is about 22 degrees ahead, then follows. Shots go along the aim. The share of
100.8 degrees a second, the same for turn and pitch, and within about 0.006 at each rate:

| Deflection | 8 | 9 | 10 | 11 | 12 | 13 | 14 |
|---|---|---|---|---|---|---|---|
| The stick goes up to it | 0.030 | 0.050 | 0.061 | 0.076 | 0.092 | 0.106 | 0.124 |
| The stick comes down to it | 0.053 | 0.066 | 0.081 | 0.100 | 0.114 | 0.128 | |
| The line `(d - 5) / 70`, which the port uses | 0.043 | 0.057 | 0.071 | 0.086 | 0.100 | 0.114 | 0.129 |

The game's smoothing stops a little early, on the side that it comes from. The line is the middle. Do not
model the two sides: after a short push the game settles low, and a model that counts it as high makes a
slow turn 40% short.

Turn of the aim with Camera = Original at Gyro speed 1 (2026-12-28, versus on Katina, scripted):

| Movement of the controller | Before, 30 / 60 / 120 | Now, 30 / 60 / 120 |
|---|---|---|
| 15 degrees right in 0.5 s | 7.2 / 7.5 / 7.4 | 14.8 / 14.7 / 15.2 |
| 15 degrees left in 0.5 s | 7.9 / 7.7 / 7.5 | 13.3 / 15.1 / 15.5 |
| 5 degrees right in 1 s | 1.4 / 1.1 / 1.1 | 4.9 / 4.6 / 4.0 |
| 5 degrees up in 1 s | 1.7 / 1.2 / 1.4 | 5.1 / 4.8 / 5.3 |
| 10 degrees down in 0.5 s | 4.0 / 3.6 / 2.9 | 9.7 / 9.9 / 10.1 |
| 36 degrees right in 0.4 s | 18.0 / 18.4 / 18.0 | 36.8 / 33.9 / 34.7 |
| 30 degrees left in 0.1 s | 12.7 / 14.8 / 14.9 | 28.9 / 30.8 / 30.3 |

A turn of 3 degrees a second still gives only 0.5 to 0.7 of the angle.

With Camera = Free the camera turned by the right angle before and after. The stick, all the way to the
side, turned 37.6 / 43.6 / 46.9 degrees in its first half second, and now 43.2 / 43.5 / 44.3. Its other
speeds were the same at each rate, within 3%, and are as they were. The slowest one is steadier: it was
11.5 to 14.5 degrees a second from run to run, and is 12.3 to 13.2.

`python tools/test_vehicle_mouse.py --foot versus` checks all of this. An unpaced run has few input polls
for each frame, so at 30 a movement can come out a frame short or long (3.4 degrees at the top speed).
A paced run at 30 gave 0.95 to 1.00 of each angle from 5 degrees a second up.

Not tested: a real controller.

## Buttons on foot (#141)

**Controls > On foot > Buttons** (`src/modern_buttons.cpp`) picks the controller's buttons
while the player is on foot with the game's Dual Stick controller setting. **Controls >
Landmaster > Buttons** does the same in the Landmaster ([below](#buttons-in-the-landmaster-141)).
The Arwing has its own layout ([below](#buttons-in-the-arwing-294)).

### The game's on-foot actions

With Dual Stick, from the game's Controller Details screen (the table above) and checked in
versus on Katina Outpost with scripted presses:

| Action | GameCube button | Default controller button (positional layout) |
|---|---|---|
| Shoot | R | RT / R2 |
| Change weapon | A | A / Cross |
| Jump | Y | Y / Triangle |
| Barrier | B | X / Square (B / Circle with the modern face-button layout) |
| Scope on and off | X | B / Circle (X / Square with the modern face-button layout) |
| Enter a vehicle | Z | RB / R1 |
| Reset view; with the stick, roll | L | LT / L2 |
| Change maps | D-pad | D-pad |
| Pause | Start | Start / Options |

LB / L1 does nothing by default. X with a weapon without a scope (Fox's blaster in versus) does
nothing that shows.

### The Modern layout

| Action | Modern (Xbox / PlayStation) | Why |
|---|---|---|
| Shoot | RT / R2 | The right trigger fires in nearly every current shooter. The same as Original. |
| Aim (scope while held) | LT / L2 | The left trigger aims in current shooters, held, not toggled. |
| Change weapon | Y / Triangle | The user's request; the top face button changes weapons in many shooters. |
| Change weapon | RB / R1 | A second button for it, on a shoulder: the thumb can stay on the right stick, which aims. |
| Jump | A / Cross | The bottom face button jumps in nearly every action game. |
| Roll, reset view | B / Circle | The right face button dodges or rolls in most third-person games. Push the stick with it to roll. |
| Enter a vehicle | X / Square | The left face button is "use" or "interact" in many third-person games. |
| Barrier | LB / L1 | The left shoulder is the ability or gadget button in many shooters, and is free. |
| Scope on and off | none | Aim does it while held. A player who wants the toggle can put it on a button. |

The D-pad (change maps) and Start (pause) stay as they are, and so do the sticks: the left
stick moves, the right stick aims (or turns the camera, with Camera = Free).

### How it works

- `controls.onfoot.buttons`: Original (default) or Modern. One choice for each action,
  `controls.onfoot.button.<action>` (`shoot`, `aim`, `weapon`, `jump`, `roll`, `barrier`,
  `scope`, `vehicle`): Layout (the default: the layout's buttons), None, or one of the
  controller's buttons. A button chosen for an action leaves the action the layout put on it.
  With the Original layout, an action that is moved starts from the game's own buttons, in the
  port's face-button layout.
- The mapping goes to the controller through gcn-recomp's `input_ports::set_gamepad_map`, which
  is asked at every update, before the pad is built. It is in force only while the player is
  on foot (`game_mode::of_player`) with Dual Stick, and only with Modern or an action moved.
  While it is in force, `controls.txt`'s and Controls > Remap's lines that bind a controller
  button or trigger are left out; the keyboard, the sticks and other devices' lines stay.
- The pause screen has no mode (game_mode.h), so it keeps the usual buttons: A confirms there
  with either layout.
- Aim reads the scope's state from the game (`game_mode::scope_of`, below). When its button
  goes down, Aim presses X if the scope is off. When the button comes up, Aim presses X if the
  scope is on, up to three times. A press is two game frames of X, with two frames between
  presses and 12 frames between the tries for one goal.
- When the game closes the scope while Aim is held (the pilot is hit or falls), Aim presses X
  again every 12 frames, up to 20 times, until the scope is on again. So the scope comes back
  once the pilot can aim again. A press of the game's X by the player (the scope action on a
  button, the mouse's right button) or a change of weapon (the game's A) stops this.
- Before #178, Aim went by the button alone. If the game closed the scope while the button
  was held, the press on release opened it again, and it stayed on with no button held.
- Outside the scheme (the pause screen, a cutscene, a vehicle), Aim keeps the button's state.
  A button let go there closes the scope when the pilot is back on foot.
- The mouse's right button gives the game X while it is held (`vehicle_aim.cpp`,
  `free_aim.cpp`): one click is one toggle, as the game's X is. A toggle has no state of its
  own to lose, so it needs no check: after a hit, the next click opens the scope.
- Nothing here writes to the game. The mapping and Aim's presses change only the pad on its
  way to the game, so the input log records them: replays are exact, and netplay, which
  exchanges pads, needs nothing. None of the settings is `AffectsGuest` for that reason. Aim
  reads guest memory only on the side that owns the controller, and the pad it makes is the
  one both sides get.
- With Original and every action at Layout, nothing is in force and the pad is as before.

### The scope's state (#178)

The pilot's word at +0x3A0 holds its view. Its byte at +0x3A2 is 1 while the scope is on and 0
otherwise. Found in a story playthrough with the sniper rifle, with the pilot's first 0x800
bytes logged each frame (`SFASSAULT_FRAMELOG_PEEK=*802A2B60:800`):

| Word at +0x3A0 | When |
|---|---|
| `02020000` | a new pilot (the start of a mission, after a life is lost) |
| `00020100` | the scope is on: one frame after a press of X opened it |
| `02000000` | the scope is off: one frame after a press of X closed it |
| `03000000` | the game closed the scope by itself (the pilot was knocked off a ledge) |

The frame dumps showed the scope's view with `00020100` and the normal view with `02000000`.
The camera's controller changed at the same frames (`SFASSAULT_FREECAM_LOG`): `80041E90` with
the scope, `80041250` without. The pilot's byte at +0x1FA, which the game's first-person view
reads, is not a scope flag: the pilot's set-up writes it, and a level module steps it from 0
to 4.

### Tests

Scripted from the end of the `vs-katina-dual` route (player 1 Dual Stick, on foot), with
`GCN_INPUT`'s `G<control>` holding the controller's buttons (no controller connected):

- Modern: Y gave the game A, A gave Y, RT gave R (trigger full), B with the stick gave L, LB
  gave B, X gave Z, RB gave A. LT held for 80 frames gave X when it went down and again when
  it came up.
- Original (no settings): Y gave Y, A gave A, RT gave R, LT gave L, B gave X, X gave B, RB
  gave Z, and LB nothing: the default mapping.
- Jump moved to RT on top of Modern: RT gave Y and not R, and A gave nothing.
- The Modern run's recording replayed with all 101 dumped frames the same (every tenth frame,
  6100 to 7090) and no parting.
- `tools/regress.ps1` with the default settings: SAME on title-short, fortuna, katina and
  vs-katina-dual.

A scripted press shorter than one frontend update (one or two submitted frames late in the
versus run) can come and go between the pad's reads, so a filter that reads `Raw` may miss
it; a held button does not.

Not tested: a real controller.

#### The scope with Aim (#178)

Cody's story playthrough of 2026-12-18, Modern on foot, has the stuck scope: he aimed with the
sniper rifle, Fox was knocked off a ledge (the game closed the scope), the mission restarted,
and later the press on release of LT opened the scope with no button held. The tests replay
that recording cut at a frame, with `--set=controls.onfoot.buttons=modern`, `GCN_INPUT`'s
`Glt` holding LT, `GCN_EXIT_AT_FRAME` to stop, and the word at pilot +0x3A0 logged each frame
(`SFASSAULT_FRAMELOG_PEEK=*802A2B60:3A4`). The input log of each run shows Aim's presses.

- The stuck case. The recording cut at frame 85445, where Fox has the sniper rifle again; LT
  held from frame 83300 (before the fall) to 85450. Before the fix, letting go pressed X and
  the scope opened and stayed on to the end of the run (frame 85700), with the scope's view
  in the frame dumps. With the fix, letting go pressed nothing and the scope stayed off.
- The fall. The recording cut at 83140, LT held 83160 to 83260: the press opened the scope,
  the fall closed it, and Aim tried again every 12 frames while LT was held. The game took no
  X during the fall. After the restart (with the blaster), LT down pressed X once and letting
  go pressed nothing.
- No hit. The recording cut at 77200, with the sniper rifle: LT held for 40 frames opened the
  scope when it went down and closed it when it came up, and a tap of 4 frames opened and
  closed it. An earlier hold, where the game did not take X, pressed X once and nothing on
  release.

Not tested: a hit that closes the scope and keeps the weapon (Aim then opens it again), and the
mouse's right button (its code is unchanged).

## Buttons in the Landmaster (#141)

### The game's Landmaster actions

From the game's Controller Details screen (Options > User Settings > a player > Controller
Setting, Y, the LandMaster tab), with Dual Stick:

| Action | GameCube button | Default controller button (positional layout) |
|---|---|---|
| Shoot | R | RT / R2 |
| Boost | A, B and X (each) | A / Cross, X / Square, B / Circle |
| Hover | Y | Y / Triangle |
| Get out | Z | RB / R1 |
| Fix alignment; pushed hard with the stick to a side, roll | L | LT / L2 |
| Turn and aim | C-stick | right stick |
| Forward, reverse, roll | control stick | left stick |
| Change maps | D-pad | D-pad |

### The Modern layout

| Action | Modern (Xbox / PlayStation) | Why |
|---|---|---|
| Shoot | RT / R2 | As on foot and as in nearly every shooter. The same as Original. |
| Boost | LT / L2 | The tank's right stick already aims, so the left trigger is free. A trigger held for speed is the accelerator of driving games, and the thumbs stay on both sticks. |
| Hover | A / Cross | The jump button on foot (Modern), so the same button leaves the ground in both modes. |
| Roll, fix alignment | B / Circle | The roll button on foot (Modern). It gives the game's L all the way down, which the roll needs. |
| Get out | X / Square | The button that gets in on foot (Modern), so the same button gets in and out. |

Y / Triangle, LB / L1 and RB / R1 do nothing in Modern: the Landmaster has no weapons to change
and no barrier. A player can put an action on them.

**A separate setting, not one preset for both.** The user may want Modern in one mode and not
the other, and the two modes have different actions (no boost or hover on foot, no weapons or
scope in the tank). One setting per mode also matches Controls > Aiming, which has one switch
per mode. The two Modern layouts put the shared ideas (shoot, jump or hover, roll, the vehicle)
on the same buttons, so they feel like one scheme.

Settings: `controls.landmaster.buttons` (Original or Modern) and
`controls.landmaster.button.<action>` (`shoot`, `boost`, `hover`, `roll`, `exit`), working as
on foot's do. The mapping is in force only while the player's mode is Landmaster with Dual
Stick.

### Tests

The `vs-katina-tank` route (saved under `saves/routes`, not committed) plays `vs-katina-dual`
and then has player 1 walk to the parked Landmaster and get in (frame ~7440); a temporary test
helper, not committed, steered the pilot there. From its end (frame 8500):

- Modern: RT gave R, LT gave A (the tank sped forward), A gave Y (the hover jets lit), B with
  the stick gave L with the trigger all the way (the tank rolled), Y gave nothing, X gave Z
  (Fox got out, and the mode turned to on foot). Then on foot, Y gave A: the on-foot layout took
  over at once.
- Original: RT gave R, LT gave L, A gave A, B gave X, Y gave Y, X gave B: the default mapping.
- Replay: one run from the end of `vs-katina-dual` (the helper walked in, then the Modern
  presses above) replayed with all 51 dumped frames the same and no parting. A recording that
  plays on from `vs-katina-tank`, itself a play-on, parts from its recording at a clock jump:
  that is #52 (the route's clock jumps are not all carried into the new recording), not the
  button mapping.

## Buttons in the Arwing (#294)

**Controls > Arwing > Buttons** (`src/modern_buttons.cpp`, `src/arwing_bank.cpp`). Original is the
default, for new players too. It works with every controller setting, since the Arwing flies the
same with all three.

### The game's Arwing actions

One function, `0x800474F0`, reads the pad for every Arwing, on rails and in open flight. The
bytes and words are offsets in the vehicle (the pilot's +0x100).

| GameCube button | Action | What the game keeps |
|---|---|---|
| A | shoots | flag 0x1 of the half word at +0x132 |
| B | drops a bomb | flag 0x10 |
| Y | boosts | flag 0x20 |
| L, from 0.2 of its travel | banks | +0x13C: -1 left, 1 right (never in between) |
| L, the click at the end | rolls | flag 0x800 left, 0x1000 right |
| R | brakes | +0x140: 0 to 1 |
| C-stick up, down | loop, turn back (on rails only the loop) | flags 0x40, 0x80 |
| X, held | lands, in open flight over ground where the ship can land | flag 0x2000 |
| Z | gets out, in open flight | flag 0x4000 |

So X and the C-stick are not free for the brake. Only LB / L1 is free on a controller.

**The side of a bank.** When L goes down, the game takes the side from the stick: right if the stick
was last to the right of the middle, left if it was last to the left. The side stays until L comes up. So
L alone cannot bank against the stick, and a change of the stick while L is held does not change
the bank.

### The layout Two bank buttons

| Action | Two bank buttons | Original (positional layout) |
|---|---|---|
| Bank left (half), roll left (full, or twice quickly) | LT / L2 | none |
| Bank right (half), roll right (full, or twice quickly) | RT / R2 | none |
| Bank and roll to the side of the stick | none | LT / L2 |
| Brake | LB / L1 | RT / R2 |
| Shoot | A / Cross | A / Cross |
| Bomb | X / Square | X / Square |
| Boost | Y / Triangle | Y / Triangle |
| Land | B / Circle | B / Circle |
| Get out | RB / R1 | RB / R1 |

With the modern face-button layout, Bomb and Land change places in both. Each action can move to
another button, as on foot: `controls.arwing.button.<action>` (`shoot`, `bomb`, `boost`, `brake`,
`bank_left`, `bank_right`, `bank`, `land`, `exit`).

- A trigger banks from 0.25 of its travel, until 0.15. Its click is at 0.9.
- A second press within 0.35 s of the first rolls. This also works on a button that is not a trigger.
- With both held, the last one pressed counts. When it comes up, the other one counts again.
- The keyboard keeps the game's scheme: L banks to the side of the stick, and R brakes.

### How the side gets to the game

The port's filter changes the pad only. It marks the side with a pad that a controller cannot make:
D-pad left and right together, and an L value of 120 (left) or 140 (right). Two patches use the mark:

- `0x8001690C`, where the game reads its four pads: the patch takes the mark out of the buttons, and
  keeps the side for that pad. Nothing else in the game sees the D-pad.
- `0x800479AC`, where the game reads the side of the bank (+0x12F): the patch stores the marked
  side first. So a bank also changes from one side to the other with no gap.

With no mark, both do what the game did. The input log and netplay carry pads. So a replay is exact,
no setting is `AffectsGuest`, and each player online can have their own layout. While a bank button is
held, the player's own D-pad left and right do nothing. The D-pad's up and down still work.

### Tests

`tools/test_arwing_bank.py` plays on from a recording with a scripted controller, on rails and in
open flight, at 60 and at 120. Its header has the commands. Not tested: a real controller.

### Tighter bank turns

**Controls > Arwing > Tighter bank turns** (`controls.arwing.tight_turns`, `src/arwing_turn.cpp`) is off
by default. It changes open flight only. The turn at full stick, the same at 60 and at 120:

| Turn | Original | Tighter bank turns |
|---|---|---|
| no bank | 90 deg/s | 90 deg/s |
| a bank to the side of the turn | 118.8 deg/s | 162 deg/s |
| a bank to the other side | 90 deg/s | 90 deg/s |
| the brake | 45 deg/s | 45 deg/s |
| the brake, and a bank to the side of the turn | 55.8 deg/s | 162 deg/s |

At the speeds of Outer Sargasso, the radius of a bank turn goes from 32.2 to 23.6 units. With the brake it
goes from 42.0 to 14.5 units.

- The game adds 0.4 times the stick's travel past 0.2 when the bank and the stick agree (`0x8004DB24`).
  The patches at `0x8004DC14` and `0x8004DC3C` make it 1.0 times.
- The game halves the stick while the brake is on (`0x8004AE38`). The patch at `0x8004B058` keeps the
  stick to the side whole when the bank agrees with it. Up and down stay halved.
- A roll turns at 90 deg/s, as in the original.

**Rails stay as they are.** A bank there already raises the turn rate from 72 to 108 deg/s, and the brake
does not slow the turn (`0x80054C98`). The game stops the turn at 40 degrees from the path. A bank gets
there after about 0.6 s, so a faster turn gives almost nothing.

The setting is `AffectsGuest`: a replay keeps the value of its recording, and online the host's value
counts for both players. The CPU players' pads never bank in an Arwing, so they get no advantage.

## The vehicle's button (#162)

The game's prompt over a vehicle says "Press Z / Ride", and the game does not say how to get
out. With Modern, X / Square gets in and out, so the prompt names the wrong button. While a
Modern layout or a moved vehicle action is in force (the same test as the mapping's), the
port shows the real button in a hint line at the bottom right (`menu::hint`,
`src/modern_buttons.cpp`):

- On foot, while the game offers a vehicle: "X: get in". The player's entry in the table at
  `0x802A2B60` has 1 in the top byte of its +0x14 word then. Found in a recording of mission
  2 by dumping the guest's memory (`GCN_RAM_DUMP_AT`) before, during and after the prompt:
  it is 0 until Fox walks up to the Landmaster the game sends, 1 from then (the prompt fades
  in a few frames later) until he gets in, and 0 in the Landmaster
  (`game_mode::vehicle_in_reach`).
- In the Landmaster: "X: get out", for 4 seconds after getting in.
- The button is named as on the port's controller ("X" on an Xbox pad, "Square" on a
  PlayStation one, `input_ports::source_label`), or "X / Square" with no controller type
  known. On port 1 the keyboard's key for the game's Z follows, since the keyboard keeps the
  game's buttons: "X / Square, D key: get in". Other players' lines start with "Player 2:"
  and so on.
- With Original and no action moved, nothing shows. The hint only draws: the game and the
  pad are untouched, so replays and netplay are too. `SFASSAULT_HINTLOG=1` prints the hint
  each time it changes.

Tested from a cut of that recording (frame 13800, the game already offering the Landmaster),
with no controller and `GCN_INPUT`'s `Gx` (the controller's X): with both layouts at Modern,
"X / Square, D key: get in" showed from frame 13760, the frame the byte turned 1. X got in,
and "get out" showed. A second X got out. With Original nothing showed, and X did not get
in (it is the barrier there). Not tested: an Arwing in versus (the same byte is expected to
cover it), a real controller's names.

## Modern for new players (#173)

Players did not know that the port has a Modern scheme, so a new player now starts with it
(`src/modern_default.cpp`):

- **Who is new.** A first start: no settings file when the settings are read
  (`settings::on_first_start` in gcn-recomp), and no memory card (`saves\memcard_a.raw`) either.
  A v0.2.0 player who never opened the menu has no `settings.txt` but has a card, and keeps
  the game's controls. A `--replay` run is never a first start.
- **What they get.** Aiming Modern, Camera Free, Aim Free, both button layouts Modern, and
  `controls.onfoot.flip_y` and `controls.landmaster.flip_y` on (up looks up, with the game's
  Invert Y Axis at its default YES). These are the values the user plays with. They go into
  the new `settings.txt`, so the next start reads them from there.
- **The defaults stay Original.** A `settings.txt` without control lines keeps its meaning.
  A replay starts every AffectsGuest setting (Camera, Aim) at its default and takes the
  recording's values, and a recording from before #173 has them all at frame 0. The other
  settings change only the pad, which the input log records. So old recordings replay as
  before. Netplay is as before: the host's AffectsGuest values, and no free camera.
- **The hint.** `controls.modern_hint` (not in the menu) is `pending` after a first start.
  The first time a player is on foot or in the Landmaster, the hint line shows "Controls:
  Modern" and where Original is, for 10 seconds, and the value becomes `shown`. With a
  controller setting other than Dual Stick it says that Modern needs Dual Stick. Since #209
  a new player's profile and Guest are Dual Stick, so that one shows only to a player who
  changed the setting (see below). If the player already chose Original, nothing shows.
- **Controls > Presets.** Modern and Original set all of the values above together, and put
  every moved action back on its layout's button.

`tools\netplay.ps1` now gives each side an empty settings file, not a missing one, so its
runs are no first start.

## Dual Stick for new players (#209)

Every Modern control needs the game's Controller Setting "Dual Stick", but the game starts
a new profile and Guest on Single Stick, so a new player saw the Dual Stick hint first
(`src/modern_default.cpp`, `recomp/patches.txt`):

- **Where the game keeps it.** A profile (0x1B4 bytes; the save's body holds up to 20 from
  offset 0xDC, see save-data.md) has its Controller Setting at **+0x10**, in the menu's
  order: 0 Single Stick, 1 Dual Stick, 2 R Button Run. When a player takes the profile
  (`fn_81821D2C`, in the menu module), the game maps it to its other numbering (0 Single
  Stick, 1 R Button Run, 2 Dual Stick, as at the pilot's +0x136 above) in a 7-byte entry per
  player at 0x802A2C80, and from there it goes to the pilot. Guest is a profile too, in the
  game's memory, made at every boot, and not on the card.
- **Where the game sets the default (0).** Three stores, all patched: a new profile
  (`fn_8001CBE8`, 0x8001CC3C), the menu's working copy of the profile it is making
  (`fn_8001CC8C`, 0x8001CCB4: User Settings fills it in and copies it over the new profile)
  and Guest (`fn_8001CD30`, 0x8001CD88, at boot). Each stores what `sfa_default_controller`
  makes of 0: 1, Dual Stick.
- **The setting.** `controls.dual_stick_default` (Controls > Presets, off by default).
  A first start turns it on (the rule of #173: no `settings.txt`, no memory card), the Modern
  preset turns it on and the Original preset turns it off. It is an AffectsGuest setting, so
  a recording holds it. Off, `sfa_default_controller` returns the game's 0.
- **Who gets it.** A new player: Guest and the first profile start on Dual Stick, and the
  value is in `settings.txt`, so Guest is Dual Stick at each start. A player with a
  `settings.txt` or a memory card has no such line, so nothing changes. A profile that
  exists keeps the byte the card holds, and Options > User Settings changes it as before.
  A player who presses Modern later gets Dual Stick for Guest at the next start and for
  profiles made from then on, not for the profiles they have.
- **Replays.** The setting's default is off, so a recording from before #209 replays as it
  did. `regress.ps1` is no first start.
- **Online (#303).** Each player's own value counts, for that player only. Guest starts on Single Stick on both
  PCs, and the player's pad asks for Dual Stick ([netplay.md](netplay.md#each-players-own-controls-303)).

## Mouse aiming in the vehicles, and gyro and invert Y per mode (#118)

`src/vehicle_aim.cpp`, called from the input filter in `src/controls.cpp`. All of it is off by
default.

| Setting | Menu | Default |
|---|---|---|
| `controls.arwing.mouse`, `controls.arwing.mouse_speed` | Controls > Arwing | off, 1 |
| `controls.landmaster.mouse`, `controls.landmaster.mouse_speed` | Controls > Landmaster > Aiming | off, 1 |
| `controls.arwing.gyro_stick`, `..._speed` | Controls > Arwing | From Controls > Controller, 1 |
| `controls.landmaster.gyro_stick`, `..._speed` | Controls > Landmaster > Aiming | From Controls > Controller, 1 |
| `controls.onfoot.gyro_stick`, `..._speed` | Controls > On foot | From Controls > Controller, 1 |
| `controls.onfoot.flip_y`, `controls.arwing.flip_y`, `controls.landmaster.flip_y` | Controls > Aiming | off (#40) |

**The mouse** (port 1) goes onto the stick that aims: the control stick in the Arwing, with every
controller setting, and the C-stick in the Landmaster ([with every controller
setting](#the-mouse-with-every-controller-setting-297) since #297). Left button
shoots. Right button drops a bomb in the Arwing and boosts in the Landmaster. The window holds
the cursor in the vehicle, and lets it go on the pause screen, in the menu and out of the
vehicle.

- In both vehicles the stick sets a rate, and the game steps that rate by its time step
  ([frame-rate.md](frame-rate.md)). So each count of movement is kept as an amount of "full stick
  for a time": 1.2 ms a count at Mouse speed 1.
- At each input poll, the time since the last poll takes off what the last deflection gave. The
  new deflection gives what is left over about 0.06 s, up to full stick. At most 0.5 s of full
  stick is kept, so a flick past the top rate catches up a moment later.
- The time is the guest's clock. The host polls about every 4 ms, several times a frame, and
  neither the number of polls nor the frame rate changes how far a count turns.
- No lag is added: the counts of a poll go into the pad that this poll gives the game.
- A deflection follows the response measured on foot (above): 14 is the slowest that turns, 75
  the top rate.

**The gyro.** Each mode has its own choice. "From Controls > Controller" is the port's gyro, the
same in every mode, as before. Off turns it off in that mode. On puts it on the stick that aims in
that mode, in the same way as the mouse: a turn of 100 degrees a second is full stick at Gyro
speed 1. It uses the port's gyro dead zone, smoothing, hold button and inversion. On foot, Aiming =
Modern's own Gyro aiming comes first when it is on. With Camera = Free either one turns the camera
([free-aim.md](free-aim.md)); before #118 the free camera dropped the gyro.

**Invert Y.** The gyro tilted up pushes the stick up, and so does the mouse forward in the Arwing. The
switches in Controls > Aiming flip the stick after that, so one switch for each mode flips the stick
and the gyro together, and in the Arwing the mouse too. On foot and in the Landmaster the mouse has its
own direction (#297). The free camera on foot has its own inverts.

Only the pad changes, and the input log records it, so replays and netplay need nothing more.
`SFASSAULT_AIMLOG=1` prints each poll that brings mouse movement or gives a deflection.
`SFASSAULT_GYRO_TEST=<x>,<y>,<frame>,<frames>` stands in for a controller's gyro on port 1, in
degrees a second. Several movements go in one run with `;` between them.

### Tests

`python tools/test_vehicle_mouse.py` cuts a recording at a frame, plays on with scripted mouse
movement (right, then back) and reads the vehicle's object. It checks that the mouse moves the
aim, that 120 gives the same movement for each count as 60, and that nothing happens with the
option off. It also turns a made-up gyro in each mode and presses the mouse buttons. Where the object (pilot +0x100) holds the aim: the pitch and the heading at +0x90 and
+0x94 (65536 is a full turn), the Landmaster's turret pitch at +0x2E4, and, on rails, the ship's
offset from its path at +0x2B4 and +0x2B8. In all-range mode the ship levels its own pitch after a
push, so there the test reads its height at +0x74.

Movement for each count of the mouse, at Mouse speed 1 (2026-12-21):

| Part | 60 fps | 120 fps | 120 against 60 |
|---|---|---|---|
| Mission 1, Arwing on rails, sideways | 0.205 units | 0.201 units | 0.98 |
| Mission 1, Arwing on rails, up and down | 0.132 units | 0.129 units | 0.98 |
| Versus on Great Fox, Arwing in all-range, turn | 0.087 degrees | 0.095 degrees | 1.09 |
| Versus on Great Fox, Arwing in all-range, climb | 0.028 units | 0.030 units | 1.10 |
| Landmaster, hull | 0.086 degrees | 0.090 degrees | 1.05 |
| Landmaster, turret pitch | 0.064 degrees | 0.066 degrees | 1.03 |

- In the Landmaster, an earlier run at 30, 60 and 120 gave 0.097, 0.105 and 0.103 degrees a count
  for the hull, and 0.068, 0.069 and 0.067 for the turret. The number of counts changes the result
  a little, because the game smooths the stick.
- The gyro at 30 degrees a second for half a second moves each vehicle as far as 117 to 141 counts
  do. 125 is the exact equal.
- On foot, a gyro turn of 15 degrees at Gyro speed 1 turns the free camera by 30 degrees, and the aim
  with the game's own camera by 15 (measured for #300; the text here said 22, read from the pilot's body).
  Slow turns lose about half with the game's own camera. Aiming = Modern's Gyro aiming does not
  ([above](#modern-by-time-300)).
- Both mouse buttons press the game's buttons in each vehicle.
- (Before #297.) With the flip switches on, the same mouse movement and gyro turn move the Arwing on rails and the
  turret the other way up and down.
- With the options off, the mouse gives nothing, and `tools\regress.ps1` shows SAME for
  title-short, fortuna and katina.

Not tested: a real mouse or gyro in play, and four real controllers in versus (still open in #118).

## Testing without the story

Every recording so far is mission 1, which is all Arwing. Versus starts on foot: two
scripted routes, made with `GCN_INPUT` from a fresh memory card, reach a two-player match on
Katina Outpost (Fox against Falco). They live under `saves/routes/`, which is not committed;
how they were made is in the pull request that added this page (#48).

## The mouse with every controller setting (#297)

`src/mouse_aim.cpp` (settings, direction, controller setting) and `src/vehicle_aim.cpp` (counts to stick).

| Setting | Menu | Default |
|---|---|---|
| `controls.onfoot.mouse` | Controls > On foot > Mouse | off |
| `controls.onfoot.mouse_sensitivity` | Controls > On foot > Mouse | 0.08 degrees a count |
| `controls.onfoot.mouse_invert_y` | Controls > On foot > Mouse | off |
| `controls.landmaster.mouse`, `..._speed` | Controls > Landmaster > Aiming | off, 1 |
| `controls.landmaster.mouse_invert_y` | Controls > Landmaster > Aiming | off |

### What was wrong

- With Single Stick and R Button Run, no stick only aims. The mouse pushed the C-stick, which does not
  aim there, so the port left the mouse out. Guest and a new profile start on Single Stick.
- With Dual Stick, the mouse forward pushed the C-stick up. With the game's default Invert Y (YES),
  that looks down.
- On foot, the mouse needed Aiming = Modern too. The menu showed the option grey, and the reason only
  in the help line.
- On foot, a count was worth a share of the top speed in a *frame*. So at 120 a count turned half as far
  as at 60. Now a count goes by time, as in the vehicles, and turns the angle that the setting says.

### Where the game keeps the setting

| Address | What |
|---|---|
| `0x802A2C80` + 7 × player | what the profile says: +0 the setting, +1 the pilot's Invert Y, +2 the Arwing's, +3 the Landmaster's, +4 the camera's part of the setting (2 with Dual Stick, else 0), +5 rumble |
| pilot +0x136, +0x137, +0x138 | the pilot's copies: the setting, the camera's part, Invert Y. A new pilot takes them from the profile's |
| Landmaster +0x307, +0x308 | its copies: the setting, Invert Y. It takes them from the profile's when the pilot gets in (`0x80030804`) |

The setting is 0 Single Stick, 1 R Button Run, 2 Dual Stick. An Invert Y byte is 0 for YES (up looks
down). The pilot's setting can hold higher values for a while in some scenes. The port leaves those alone.

### How it works

- While Mouse aiming is on for a mode, the game plays that mode as Dual Stick: the port changes the
  pilot's and the Landmaster's copies. The profile's entry, the memory card and the game's Options stay as
  they are.
- The wish travels in the pad, as the Arwing's bank does ([above](#buttons-in-the-arwing-294)): D-pad up
  and down together with L's analog value at 60 (Dual Stick) or 80 (as the profile says). The patch at
  `0x8001690C`, where the game reads its pads, takes the mark out and changes the copies.
- The mark repeats until the copy is right. So a new pilot, or a Landmaster that the pilot gets into, has
  it again within a frame or two.
- The input log and netplay carry pads. So replays are exact, and each player online has a setting of
  their own.
- Online, the same mark also stands for the player's Modern controls, on each local port (#303). Offline only
  the mouse, on port 1, asks for it.
- When the option goes off, the mark with 80 puts back what the profile says. A game in which nobody
  turned the option on never gets a mark, and nothing is written.
- The buttons are Dual Stick's then, also on the keyboard and the controller: R shoots, A switches
  weapons. The menu says so under the option.
- **Up and down.** The port reads the Invert Y in force and its own flip, and turns the mouse the other
  way where they would turn it. So forward looks up with each of them, until Invert mouse up and down is
  on. The stick and the gyro keep their direction.
- **On foot**, full stick turns the aim 100.8 degrees a second at every frame rate (measured in versus at
  30, 60 and 120, and in the story). While the pilot looks steeply up or down, the game turns it faster to the side.
  A slow turn moves the aim (pilot +0x1E2) first and the pilot's body (+0x156) after it.
- **What the player reads.** A line under Mouse aiming says why the mouse does nothing (the free camera
  with a profile that is not Dual Stick, the free camera online, the option off while another mode has it on). One
  hint in play says it once (`controls.mouse_hint_shown`).

### Tests

`python tools/test_mouse_aim.py --foot versus --tank REC:FRAME --board REC:FRAME` runs each controller
setting at 60 and 120 with both directions, with Invert Y at NO, with the flip on, with the option off, and on
foot with Modern and with the free camera. `SFASSAULT_TEST_CONTROLS` gives player 1's profile a setting and an
Invert Y without the game's Options.

`--board` gets into a parked Landmaster and aims
in it. The test also turns the option off and on in the middle of a match, and replays that match.

Movement for each count at the default speeds (2026-12-28), with Single Stick:

| Place | 60 fps, before | 120 fps, before | 60 fps | 120 fps |
|---|---|---|---|---|
| On foot (versus, Katina), turn | 0 degrees | 0 degrees | 0.077 | 0.076 |
| On foot, mouse forward | 0 | 0 | 0.080 up | 0.079 up |
| Landmaster, turn | 0 | 0 | 0.103 | 0.108 |
| Landmaster, mouse forward | 0 | 0 | 0.073 up | 0.073 up |

The other two settings give the same within 10%, and the hull of the Landmaster within 16%: the ground turns it too.
The replay of the match has the same pilot in 6199 of 6199 frames. Online, two players with different controller
settings and different mouse directions stay in sync, also with 10% of the packets lost.

Not tested: a real mouse, the scope with the mouse, and the mouse on an Arwing's wing.

## The Keyboard and mouse preset (#297)

`src/keyboard_mouse.cpp`: two buttons on Controls > Presets.

- **Keyboard and mouse** binds 15 keys on port 1 with `input_map_menu_set()`, as Controls > Remap does. They go
  into the menu's block of `controls.txt`, so the player can change each one in Remap after that. It turns Mouse
  aiming on for the three modes, and Button prompts to Match my controller.
- **The port's own keys** takes those 15 lines away and turns Mouse aiming off. The button prompts stay.
- A player who presses neither keeps the keys and the files as they were.
- The game has one pad, so a key gives one control in every mode: W, A, S, D the control stick, Space Y, Ctrl L, Q R,
  E A, C B, Shift X, F Z, and the arrow keys the C-stick. Return (Start) and I, J, K, L (the D-pad) stay.
- Roll is not on Shift. A player taps it often, and Windows asks about Sticky Keys after five taps of Shift.
- In the Arwing, the mouse goes with the control stick, so its up and down follow Invert Y and the flip, as before.

`python tools/test_keyboard_mouse.py` presses each key and reads the pad that the game gets, with the preset, after The
port's own keys, with no preset, and with a changed key. Then it goes through the menus to a match with the keys only,
walks, aims and shoots. `SFASSAULT_PRESET=keyboard` and `own_keys` press the buttons at the start.
