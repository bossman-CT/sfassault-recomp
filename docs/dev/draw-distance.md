# Draw distance

Graphics > Rendering > Draw distance (`graphics.draw_distance`, issues #76 and #28). A slider
from Original (1x) through 2x to 8x; the default is 2x (`tools/regress.ps1` holds it at
Original, so its baselines stay the console's picture). An Unlimited step (x1000) is in the code
but not offered yet: in the final mission it still faults (see the end). `SFASSAULT_DRAW_DISTANCE=9`
selects it for testing.

## What the game does

The game draws a model only within a range of the camera, and fades it out as it nears the
edge of that range:

- each model's draw callback (in the draw pass, under `fn_8003CA20`) asks `fn_80068C7C` how far
  the model is, as a share of its range: the distance from the camera divided by the range, or
  -1 when it lies outside the range or the view;
- `fn_80070B80` turns that share into a strength: full up to 0.8, falling to nothing at 1, and
  nothing beyond or off-screen;
- the callback draws the model only if the strength is above 0, with the strength as its alpha.
  For the fighters that is `fn_80055918`.

A model's range is its own factor (1 for the fighters) times a scene-wide distance in
`0x80385DD4` (sda-29516), plus an offset in `0x80385DD8` (sda-29512) for factors above 1.
`fn_80071054` works the distance out every frame for each view, from the camera's base distance,
its field of view and the number of players, and `fn_80072930` sets it for the view being drawn.
`fn_80071874` and `fn_80071E58` set it up.

In the mission 3 space battle the distance runs between about 100 and 300 units (median 130 over
the Star Wolf fight in the recorded playthrough), while Star Wolf fights 200 to 400 units out.
At frame 27587 of that playthrough the distance is 103: Leon's and Falco's fighters, 230 and
390 units away, get a share past 1. They aren't drawn at all, though their name labels are, and
they pop in only when they come within about 80 units. Panther's fighter is drawn earlier in the
same mission because it is close. This is the original game's design, not a fault of the port:
the renderer receives every draw the game makes, and the distance comes from the game's own state
alone (no hardware readback feeds it).

The same fade applies to every model the game draws this way (enemies, scenery, asteroids), in
every mission. That is the late fade-in on Fortuna (#28).

## What the setting does

The game reads the two variables at 23 places, all in model draw code: `fn_80068ABC`,
`fn_80068C7C`, `fn_8006A510`, `fn_8006BA14`, `fn_8006E2A8`, `fn_8006EB8C`, `fn_8006F414`,
`fn_8007017C`, `fn_80070BD0`, `fn_80070C78` and `fn_80088B00`. Each of those either runs under the
draw-callback list (`fn_8003CA20`) in a sampled frame of the space battle, or calls only model and
GX helpers. Every read goes through `sfassault_draw_range` (`recomp/patches.txt`,
`src/draw_distance.cpp`). In the game's own pass every read returns the game's value, at every
setting; the second pass (below) reads it times the setting, or the value itself when the
frame's display-list buffer is running low. The game's stores are untouched, so the variables
always hold its own value. At Original nothing more runs. Unlimited multiplies by 1000, which
puts every range past the far plane (50,000 units), so nothing is cut or faded by distance.

## The display-list buffer

The game builds each frame's draws in a display-list buffer: 3 MB, split into two halves of
about 1.5 MB that alternate frames, set up once at boot (`fn_8000DE88` calls `fn_80174078` with
0x300000, which calls `fn_801750C4`). Each half holds the frame's display lists from the bottom
and the nodes of its four draw queues from the top (`fn_801753A0`, `fn_80175404`), and
`fn_801751BC` walks the queues at the end of the frame. Nothing stops the two from meeting. At 4x,
with the multiplier on the stores and no guard, the `fortuna` route ran them into each other and
stopped at frame 16680 with an MMU fault in `fn_801751BC` (a queue node read as garbage).

The guard: a read returns the multiplied range only while the frame's half still has half its
room free (`fn_801752A4` works out the free room the same way). At Original the heaviest frames
of the `fortuna` route leave at least 82% free (`SFASSAULT_SECOND_PASS_LOG=1` prints the least
free room every 600 frames). So the extra models only ever use room the game's own models don't
need, and models within the original distance always draw. At Unlimited the route's least free
room was 51%, and the route runs to its end.

## Timing: the extra models are drawn in a second pass

Drawing more is more work for the guest's CPU, and the game's timing follows its CPU time on the
virtual clock (every backward branch is counted, and interrupts are polled from the count). With
the multiplier in the game's own pass, a heavy scene ran past its retrace and the game ran
differently from there: the recorded playthrough at 4x moved on by about one 120 Hz retrace in
the snow mission, and the `fortuna` route at Unlimited parted from its recording at frame 16725.

So the game's own pass draws exactly what it did on the console, and the models only the setting
draws are drawn after it, in the second pass (`docs/dev/second-pass.md`): off the guest's clock,
under a write journal, their draws linked and run with the game's own. That is what makes every
setting replay the same.

The decision is made where the game turns a model's distance into its share of the range
(`fn_80068C7C`, and `fn_80070BD0` for one caller). Both are pure (they read the camera and the
model, write only below their stack frame, and take no back-edge), so on entry each is first run
on a copy of the CPU at the other distance:

- In the game's own pass, at the setting's distance: when that would draw a model the game's
  distance leaves out, or draws faded, its object is marked for the second pass.
- In the second pass, at the game's distance: when that draws the model at full strength, the
  game's pass drew it, and the second pass is told it is out of range.

A model the game draws faded (0.8 to 1 of its range) is drawn faded by the game's own pass, as on
the console, and again at full strength by the second pass; the faded copy blends over the full
one.

`fn_80088B00` lays its models out on a grid of cells around the camera, as many each way as the
distance read at 80088F78 allows: the cells grow as its cube and nothing ends the grid sooner, so
at x1000 it never finished (the route stalled at frame 16725). That read is held to 3 times the
game's distance.

The setting is still marked `AffectsGuest`, so it is latched at a frame boundary and logged in
the input log, though a replay now stays in sync at any value.

## Testing

- `tools/regress.ps1` (held at Original with `SFASSAULT_DRAW_DISTANCE=1` unless you set it) matches the baselines recorded before the setting
  existed (`fortuna`, `title-short`), and at Original frame 27587 of the playthrough is byte for
  byte the frame from before.
- To see a value in a replay, record with it: a replay takes the value from its log, not from
  `--set`. `SFASSAULT_DRAW_DISTANCE=<1 to 9>` forces a value for a test; the replay stays in step
  with its recording (`GCN_STATE_HASH`, `docs/dev/second-pass.md`).

## Results

Replays with `GCN_STATE_HASH` every 600 frames, compared with the same replay at Original on
pad polls and virtual time:

- `fortuna` route (to frame 50,400): the same at 2x, 4x and Unlimited at all 84 lines. At
  Unlimited the guard held back extra drawing in about 8,000 frames (the base), least free 50%.
- Missions 6-10 recording (to frame 255,600): the same at 2x, 4x and 8x at all 426 lines, no
  fault; the mark frames show the extra distance. At 8x the guard held back 39,471 frames and 4
  passes were undone; at 4x 23,616 and 1.
- Unlimited on that recording: in step to frame 81,000, then a guest memory fault (an access at
  0x0508E2F0) in the final mission, after a pass undone there. Not yet found; the step is hidden.
- At 2x the guard held back extra drawing in 2,415 frames of the missions 6-10 recording (least
  free 43%) and none of `fortuna` (least free 57%); no pass was undone. So no value above
  Original draws all it is asked everywhere, but 2x falls short in only about 1% of frames,
  and there it still draws at least what Original does, so 2x is the default.
- `tools/regress.ps1` (at Original): SAME on `fortuna` and `title-short`.
