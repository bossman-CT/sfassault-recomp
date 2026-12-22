# Performance overlay and speedrun timer

Issue #228. Both tools are options in the F1 menu, under **Interface > Overlays**. Both are
off by default. With both off, the game draws and plays exactly as before.

## Performance overlay

Setting: `interface.performance_overlay`. Choices: Off, FPS, Full.
Setting: `interface.performance_corner`. Choices: Top left, Top right, Bottom left, Bottom right.

| Mode | What it shows |
|---|---|
| FPS | Frames a second and the frame time in milliseconds, over the last second. A graph of the last 6 seconds. |
| Full | The FPS view, plus the slowest 1% of frames, the worst frame, the GPU time, the internal scale and the game's own lines (the draw distance factor). |

How the numbers work:

- The overlay measures the time between two presented frames. It uses the real clock, not
  the game's virtual clock.
- The FPS and the mean frame time cover the last second.
- The slowest 1% is the mean of the slowest 1% of the frames in the last 6 seconds. It uses
  at least one frame.
- The graph has one column for each frame. Its top level changes in steps: 20, 33.4, 50, 100,
  200 and 500 ms. A line marks 16.7 ms. A column is green when the frame is near the
  median, yellow up to twice the median and red above that.
- The GPU time comes from an OpenGL timer query (`GL_TIME_ELAPSED`). The runtime starts the
  query only in Full mode. The line shows "waiting" until the first result arrives. On
  OpenGL ES the runtime has no timer query, so the line stays "waiting".
- The draw distance line shows `Original` or the current factor. With Adaptive draw distance,
  it shows the factor for scenery and the factor for ships.

### Cost

The overlay draws after the frame is presented. Frame dumps and `tools\regress.ps1` capture
the frame before this step, so the overlay never changes them.

Set `GCN_PERF_LOG=1` to print the overlay's own cost every 600 frames. The line shows the
mean and the worst time for one overlay frame. The target is less than 0.2 ms a frame.
The measured numbers are in the pull request for #228.

### Where the code is

| Part | File |
|---|---|
| The overlay, the settings and the GPU query | `gcn-recomp/runtime/perf_overlay.cpp`, `gx/render_gl.cpp` |
| A hook for the game's lines | `menu::perf_lines` in `gcn-recomp/runtime/menu.h` |
| The draw distance line | `src/draw_distance.cpp` |

## Speedrun timer

Setting: `interface.speedrun_timer` (Off by default). Setting: `interface.timer_corner`
(Top left, Top right, Bottom left, Bottom right, Top centre; Top centre by default).

The timer shows the game time of the run on the picture. Under it, it shows the
time of the last finished mission. It draws with the menu's text boxes (`menu::labels`), so it
stays in the same place on the picture at any window size, and it hides while the menu is open.

Where it sits: the default is the top centre. The game's hit counter takes the top right of the
picture in the Arwing, the Landmaster and on foot. The status panel takes the bottom left, and the
radar and the target counter take the bottom right. The top centre is free in all three, at 4:3 and at
16:9 (checked with `GCN_DUMP_WINDOW=1`, which writes the window with the overlays as `window_<n>.png`).
The performance overlay sits at the top left by default, so the two do not meet. A corner choice is
pinned to the edge of the whole shown picture (`menu::Label::pin`): at 16:9 it is at the edge of
the wide picture, not at the edge of the game's 4:3 area. The picture is 640 x 448 guest pixels.
At the end of each mission, it writes the splits to `saves/splits/<date>-<time>.txt`.

Turn the timer on before the briefing of the first mission. A mission that starts with no briefing
is timed only when it follows a mission that the run finished. This keeps the timer out of versus matches.

### Timing rule

The timer measures game time. Game time is the virtual clock of the game, which stands still
while the menu is open. A replay of a recording gives the same time each run.

| What | Counts? |
|---|---|
| A frame in a mission: a mission module is loaded, the game is not paused, and the game's running flag is on | yes |
| Cutscenes and talk boxes inside a mission | yes |
| A load: no mission module is loaded (the start of a mission, a change of part inside a mission, a retry) | no |
| The pause screen | no |
| The fade before the pause screen (about 1.5 seconds, the running flag is off) | no |
| The F1 menu | no |
| The briefing, the results screen, the menus | no |

Events:

- **Start of a run.** The first frame of the first mission after a briefing opens the run.
- **Start of a mission.** A mission module is loaded after a briefing, or after the results of a mission of the
  run (the last mission has no briefing). The mission time goes back to 0. The run time keeps its value.
- **End of a mission.** The results screen loads (module 7). The timer adds a split with the mission time and the run time.
  The last mission of the game is the last split. Its ending cutscenes are inside the mission module, so they count.
  The timer has no separate "last hit" signal: no flag for it was found in the game's memory. The last split is
  the end of the run.
- **A retry or a new part.** The mission module is unloaded and loaded again, with no briefing.
  The mission continues, and the load time is not counted.
- **End of a run.** The menus load (a quit to the title or to the main menu). The unfinished mission has no split.
- **Turning the timer off** forgets the run in progress.

The mission number in a split is the place of the mission in the run: 1 for the first mission finished,
2 for the next, and so on. The game's own number is not read.

### Where the timer reads the game

These are guest addresses and module ids. The first two are the pause flags of `src/game_mode.cpp`.

| What | Where |
|---|---|
| Game paused | word at `0x80386B04` |
| Game running | word at `0x8038593C` (0 for about 90 frames before the pause screen) |
| Loaded modules | list at `0x800030C8` (id at +0, next at +4) |
| Module id 6, 7, 8, 9 | menus, results, loaded in all of them, briefing. Any other id is a mission (or a versus stage) |

### Modified runs

Each split file says `Modified run: no`, or lists the settings with the Cheat flag that are not at their default
when a mission starts or ends. Other options, such as the frame rate, the draw distance and the controls,
do not change the rules of the game and do not mark a run.

### Test aids

- `SFASSAULT_SPEEDRUN_LOG=<file>` writes a line each time the loaded modules or the pause flags change.
- `SFASSAULT_SPEEDRUN_DUMP=<folder>` also copies the game's memory at each change of the module list.
  The copies hold game data: keep them under `build/`.
