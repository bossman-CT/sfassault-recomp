# Quality of life (issue #41)

Options in Game > Quality of life, all off by default. Each is a game-specific patch in
`recomp/patches.txt` that asks a function in `src/` what to do, behind a setting the guest
reads (`settings::AffectsGuest`): latched at a frame boundary and logged in the input log,
so a replay does what its recording did, and a recording made with an option off replays
exactly as before.

## Skip the intro

`game.skip_intro` (`src/skip_intro.cpp`): Off, Logos, or Logos and movie.

### How the game boots

The game's top level is a flow object (its pointer at 0x80385B98, `sda-30088`), whose state
at +0x34 the function at 8000ECC8 steps every frame. The states seen from power-on to a
mission, in order (jump table at 8021D0DC):

| State | What it does |
|---|---|
| 35 | Starts the logo task (update 800110F0), goes to 36 |
| 36 | Waits for the logo task to end (the flow's child count at +8), goes to 3 |
| 3 | Pops the logo task's resource level (fn_80016FA8), starts movie 0 (fn_800C2E18), goes to 4 |
| 4 | Waits for the movie to end, starts loading the title, goes to 5 |
| 5 | Waits for the load, starts the title, goes to 6 |
| 6 | The title and its menus (m2.rel); goes to 7 for a mission, or back to 3 for the demo |
| 0 | Back to the title from a game: like 3 without the movie |

The logo task's own state is at +0x34 too. State 0 loads `ns_logos.nut` (on a resource
level of its own) and state 1 waits for it and a short timer; 2 to 5 are the health warning
("Press any button"), 6 to 8 the Nintendo logo, 9 to 11 namco, 12 to 14 Sofdec. State 15
removes the task.

Movie 0 is `loop_demo`, the opening movie, which is also the title's demo when it is left
alone. The movie table at 8025A4A8 (20 bytes an entry, name first) lists it and nine story
movies.

### The patches

- 800111C0, the logo task's step out of state 1: to 15 with the option on. The logo file is
  loaded and freed as before, so the flow's state 3 pops the same resource level.
- 8000F19C, the call in the flow's state 3 that starts the movie: left out the first time
  after boot with "Logos and movie". State 4 then finds no movie and loads the title, as
  state 0 does. A flag set by the first patch says which start is the first after boot, so
  the title's demo still plays.

On the `title-short` route with "Logos and movie" the title shows at about frame 300; the
original reaches it at about 720 when every logo and the movie are skipped with buttons,
and plays the whole movie (over 2600 frames) when nothing is pressed.

## Faster menus

`game.faster_menus` (`src/faster_menus.cpp`): Off or On. Game > Quality of life > Faster menus.
Off by default. This setting is the host's alone: it changes no game state and is not logged,
so a replay is exact with it on or off.

### What the transitions are

The title and the main menu are one task of `m2.rel` (module 6). Its update function is at
+0x11B9C in the module's code (0x81821C9C where gcn-recomp places the module). It keeps the
screen it shows in the byte at +0x50 (the table is in `exit-to-desktop.md`). Measured on a
replay, in frames of the game (60 a second):

| State | What it shows | Frames |
|---|---|---|
| 0x5A | The title coming in | 106 after boot, 38 on a return to it |
| 0x5B | The title waits for Start | until a press |
| 0x5C | The main menu coming in | 29 |
| 0x5D | The main menu waits for input | until a press |
| 0x5E | The main menu going out to the screen behind it | 30 (two parts of 15) |
| 0x5F | The screen behind it (Single Mode and the others) | until it ends |

State 0x5F is not this task's own animation. The task hands the screen to the game's other
code and takes no input while it runs.

### Why the clock, not the time step

The task adds the game's time step (the float at 0x80385B00) to some counters. Scaling the
time step shortened only state 0x5E (30 frames to 15). The ends of 0x5A and 0x5C depend on an
animation object reaching its last frame (the task copies its frame to +0x90), and that
object steps once a frame whatever the time step. A scaled time step also changes the game's
state, which a replay would have to log.

So the option leaves the game alone. While the task is in state 0x5A, 0x5C or 0x5E, the
clock runs at twice real time (`clock_set_scale`), and the same game frames pass in half the
wall time. The guest sees the same virtual time, the same inputs on the same frames and the
same states on the same frames. The states that wait for the player run at the normal speed.

`clock_set_scale` needed a fix for this (gcn-recomp 011a9c4): the pacer compares virtual
time divided by the scale with the host clock, so putting the scale back made the guest wait
for the time it had saved. A change of scale now keeps the pacer's lead or lag.

### Measured

A replay at real time, wall time between states, Off and On:

| State | Off | On |
|---|---|---|
| 0x5A, the title coming in (first time) | 1.75 s | 0.88 s |
| 0x5C, the main menu coming in | 0.48 s | about 0.37 s |
| 0x5E, the main menu going out | 0.62 s | 0.30 s |

The states changed on the same game frames in both runs.

What the option does not change:

- The memory card check before the title (states 0x02 and 0x04).
- The "Searching for targets" loading screen. Its length is the load, not a timer (see the
  note in issue #41).
- The screens behind the main menu.
- The fades between the game's flow states.

Not checked: how the audio sounds while the clock runs fast. The menu's sound effects play
at the original pitch only if the audio path resamples to the clock; listen for it.

### Testing

The `title-short` route with presses added (Start to leave the opening movie, A on the title,
A on the main menu, B in the next screen) shows the states. Put `game.faster_menus = on` in a
settings file and pass it with `--settings=`. In my test `--set=game.faster_menus=on` did not
reach the setting during a replay.
