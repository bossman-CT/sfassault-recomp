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

At 8x a model of the scenery also stays while the player can see it (issue #195, "Three marks in
versus", below). Its range is then at least the distance at which its radius is 0.02 of half the view
across (`kSeenSize`, 19 pixels at 1080p). The rule does not apply to the sea, whose grid of cells ends
by the distance itself. It also does not apply to a model that the game draws only from some distance on.

The share that the game computes is distance / (range + radius). This holds to 0.1% for all the scenery's
drawers but the sea's (measured on 123,000 shares). So a share changes less than the range does when the
radius is large next to it: a tower of radius 126 has a range of 17 at the game's distance in a match.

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

The extra models now go in a room of the second pass's own, outside the game's memory
(`docs/dev/second-pass.md`), and the guard reads that room. Since issue #190 the room is 2.75 MB
and the guard stops at 0.75 MB free; the older numbers in this file were measured with a room of
1.5 MB and a stop at half of it.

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
  game's pass drew it, and the second pass is told it is out of range. An object that wide
  culling marked still draws it, but only its joints in the strips widescreen adds.

`fn_80068C7C` also tests the model against the game's 4:3 view. At widescreen the shadow
evaluation in the game's own pass sees the wide frame's view, and the call in the second pass
does too, so a model that lies wholly in a strip widescreen adds is drawn (issue #149,
`docs/dev/widescreen.md`). This happens at Original too, where no other share is evaluated.

A model the game draws faded (0.8 to 1 of its range) is drawn faded by the game's own pass, as on
the console, and again at full strength by the second pass; the faded copy blends over the full
one.

`fn_80088B00` lays its models out on a grid of cells around the camera, as many each way as the
distance read at 80088F78 allows: the cells grow as its cube and nothing ends the grid sooner, so
at x1000 it never finished (the route stalled at frame 16725). That read is held to 3 times the
game's distance.

The setting is still marked `AffectsGuest`, so it is latched at a frame boundary and logged in
the input log, though a replay now stays in sync at any value.

## Adaptive draw distance

Graphics > Rendering > Adaptive draw distance (`graphics.adaptive_draw_distance`, issue #142), on
by default. Off draws to the slider's value at all times. It is a separate on/off option, not a
step of the slider: the slider still sets how far the extra drawing goes, and with the option on
that becomes the upper limit. Original and 2x to 8x stay exactly as they are when the option is
off, and at Original it has no effect.

The extra drawing is not free on the host. The second pass runs each extra object's draw callback
again, on the guest thread. In the Corneria city at 8x that is up to 18 ms a frame, where a frame at
120 has 8.3 ms. With the option on, each frame draws only as many of the far models as it has time
for, the largest first (issue #195). A model held back is drawn as at Original; the others keep the
slider's whole distance. Widescreen culling, the other user of the second pass, is not touched.

- **Models, not objects.** An object of the city is a whole block, or most of the city: one of them
  draws hundreds of models and takes 6 ms. So the option chooses each model. The scenery's drawers
  ask for the share of each model of a list: `fn_8007017C`, `fn_8006F414`, `fn_8006E2A8`,
  `fn_8006E57C` and `fn_8006E888`. Registers at those calls lead to the model's record or place, and
  that is its key (`model_key`). It is the same in every frame. The sea (`fn_8006EB8C`) is a grid of
  cells around the camera, and the key of a cell is its position. The second pass decides when the
  callback asks for the model's share: a model held back gets "out of range". An object whose
  callback asks in another way is chosen as a whole, in the game's own pass.
- **The room.** The guest thread's own CPU time in a frame, without its waits, is measured
  (`thread_cpu_ms`: the thread's cycle count on Windows, its CPU clock elsewhere). Less the extra
  drawing (the pass, the second flush and the walk), it is what the game needs. That is smoothed
  over 0.25 s, plus half its mean deviation. What is left of 95% of a frame is the room. The walk
  through the models that are held back, and the strips that widescreen adds, are taken off it.
- **The cost.** The time from a model's share to the next one, smoothed over 0.5 s (0.1 s while it
  rises) over the frames it is drawn in, and kept while it is not. The rest of the extra drawing is
  added as a share of it. A model not drawn yet is taken to cost what the others with its callback
  did when they were first drawn. One frame counts at most 3 times the usual cost, so a model that
  the PC interrupted does not look heavy. A second frame like it in a row is taken as the cost.
- **The size.** The share functions get a model's position and the radius of its sphere. The radius
  over the distance from the camera, as a share of half the view across, is its size on the screen
  (`screen_size`). For a group of models it is the radius of the group, so the size of an object
  was much too large before. The cells of the sea are flat, so their size is less, by the square
  root of the camera's height over the distance.
- **The worth.** The size, at most 2, times the fourth root of 0.01 ms over the cost, if the model
  costs more than 0.01 ms. So the large models are drawn first, and of two as large the cheaper one.
- **What the mission is about goes last.** All objects of the scenery have one callback
  (`fn_80072658`). The others are enemies, other targets, and items. They are small on the screen but
  matter to the player, and nearly all of them cost 0.1 ms or less. Their worth counts 8 times. Above
  0.1 ms that help shrinks with the cost: one object in mission 9 costs 2 ms for a tenth of the view,
  and with the full help it took the time of the shells around the hatchers.
- **The bar.** The models in view, the one worth the most first, fit in 90% of the room down to some
  worth. That is the bar. A model that comes into view above it is drawn from its first frame; one
  below it is held back from its first frame. So a camera turn changes nothing on the screen but what
  the turn itself brings. If the room is full, a large model still comes in if the models that are
  not large can make place for it, and the next frame they do. After a camera cut the bar of the last view says nothing about the new one.
  So for 3 frames after much came into view at once the choice is made anew, without a fade.
- **A new scene.** Most of the view, by its cost, came in one frame: a mission starts, or the camera
  cuts. The room and the costs are then measured afresh, from the frames of this scene only. After 12
  measured frames, or 0.25 s at most, the whole view is chosen once, without a fade.
  - The choice goes by the middle value of each time, without the first third of the frames, which are
    the slowest. A mean over so few frames follows a single slow one.
  - It fills 75% of the room, as the game's own work still grows after it. The large models (0.3 or more
    on the screen) may use up to twice the room: beside other programs the first frames are slow, and
    half a second later the room is about double.
  - For 5 s after the choice the models from 0.1 on stay. Until then late frames are not lateness. This
    ends if the guest thread or the frames take more than 1.25 times the frame.
- **Past the slider's range.** A model that is there only because the player can still see it
  (`longer_range`) counts for half its worth, and never as large. So it goes before the models within
  the slider's range.
- **The last to come.** The models past the slider's range, and those worth 0.025 or less, come only
  while all that is worth more fits in 60% of the room. The rest of the room takes up a slow moment.
- **A little too much.** More than the room, but less than the 20% of the next rule: the models worth
  the least go a few at a time. That is 3% of the room each 0.2 s, only models worth less than 0.1, and
  each fades over 1 s. Before, they all went in one step.
- **Large and behind.** When the thread is behind, a step takes large models only down to 1.2 times the
  room. The room is an estimate, and one slow moment does not take a building away. If the frames stay
  late, the limit (below) still takes them.
- **Large and cheap.** A model of 0.3 or more on the screen that costs 0.12 ms or less is always
  drawn when it comes into view, up to 0.4 ms for all of them. In a versus match the game alone
  fills the frame, and 1 ms made it slower.
- **Too much for the room.** The models worth the least go, step by step. One step is 10% of what is
  drawn, or 25% in the last two cases below. The steps are 0.1 s apart and stop when the rest fits.
  It is too much in one of these cases:
  - 20% more than the room for 0.5 s, while the guest thread works 95% of the frame or a limit
    (Lateness, below) is less than what is drawn.
  - More than twice the room plus 0.5 ms, for 3 frames.
  - The guest thread is a whole frame behind. Each frame that works longer than 1/rate adds the
    difference, at most half a frame, and each shorter one takes it off. The screen has 2 to 3 frames in
    reserve, so a few frames that are a little too long do no harm. (Before, 5 frames in a row over 1/rate
    were enough, also when they were only 3 ms late in all.)

  A large model (0.3 or more) goes only in the last two cases, or while a limit is set, or while the
  thread's smoothed time is longer than a frame. Before that no frame is late.
- **Back.** A model held back for 4 s comes back when it is worth 25% more than the bar, now and
  smoothed over 0.5 s. At most 10% of the room comes back each 0.2 s. If the room is full, models
  below the bar make place, but no large one does. While less than 75% of the room is used, 1 s and the
  bar are enough.
- **Fades.** A model that goes or comes while it is in view fades, over 0.35 s and 1 s. While the
  guest thread works longer than 1/rate it goes in 0.15 s, as a fading model still costs its time. One
  in view for less than 0.25 s goes at once: after a camera cut the costs are known only after a
  frame or two. The fade is the one the game gives a model at the end of its range: the second pass
  changes the share it gets (0.8 is full strength, 1 is nothing). A model within the game's own
  distance, which the pass draws for a strip that widescreen adds, does not fade.
- **Lateness.** The guest thread is not all that can be slow: the front end, the renderer, the GPU
  and other programs take time too. The measure for that is the presented frame time (when each
  swap returned, gcn-recomp's `latency::last_presented`), smoothed over about 0.12 s with each
  frame counted once and at most 1.3 times the budget. The budget is 1/rate for the game's rate now
  (`frame_rate::target()`), or the best frame time the run presents at, if that is slower: a
  display or driver may hold presenting a little under the rate (this PC presents at most about 117
  a second at 120), and that is not lateness. More than 5% over the budget for 0.5 s is late, or
  for 1.5 s if the guest thread has time left (it works less than 95% of the frame): short late
  stretches come several times a minute in missions 7 and 9, whatever is drawn, and end alone. Then
  the extra drawing is limited to 70% of what it costs now, if it costs 10% of the frame or the
  frames have been late for 2 s (GPU time does not show in the cost).
- **A cut must help.** After 0.8 s the cut must have taken 30% of the lateness away. If it has,
  another one follows while the frames are late, up to 3 in one lateness. If it has not, and the
  guest thread is not what is late (less than 95% of the frame), the limit goes back to what it was
  and no cut follows for 10 s. A limit holds for 5 s, twice as long each time it is needed again
  within 20 s of growing, up to 20 s. Then it grows by 0.5 ms or 30% a second, the larger of the two.
- **Ships** (issue #176). The objects whose draw callback is `fn_80055918`, the wingmen's and Star
  Wolf's fighters, are never held back for the room. Their distance shrinks only while frames are
  late, the scenery's extra drawing costs less than 10% of the frame, and theirs costs at least 0.5
  ms or 96 KB of display lists.
- **Hatchers** (issue #195). The targets of mission 9 have the same protection. Their draw callback is
  in `m8.rel` (module 11, section 1, offset `0xC6AC`). The game can link a module at another address
  each time, and another module can have other code at the same one. So the address is taken from the
  game's list of linked modules each guest frame, and there is none while `m8.rel` is not linked.
- **Not measured.** Unpaced runs (`--fast`) have no budget and draw to the slider's value. A gap of
  more than 100 ms between presented frames (a load, a pause, the menu) starts the frame time
  afresh, and one of more than 1 s forgets the models. The extra drawing is timed by the clock and the
  guest thread by its cycles. A frame whose extra drawing had to wait can thus seem to take more than
  the whole frame. That one is not used for the room.

The performance overlay's Full view shows how many of the far models in view are drawn.

Before (PRs #142 to #218) the option cut the distance itself, then the heaviest objects first and
whole types of cheap ones, by lateness alone. PR #244 gave it the room, but still chose whole
objects ("The budget", below). The measurements further down that speak of steps, a level, a scenery
factor and shed types are of the versions before #244.

The option changes only what the second pass adds, never the game's own pass or its memory, so it
is not `AffectsGuest`: replays and netplay stay exact, and each player of a netplay session adapts
on their own PC. **Frame dumps of a paced replay can differ with it on**, from run to run and from
PC to PC, since what is drawn follows the PC's speed. `tools/regress.ps1` holds the draw distance
at Original, where the option does nothing.

For testing:

- `SFASSAULT_ADAPTIVE_LOG=<file>` writes a line each guest frame, about the frame just done: the
  guest frame, the latest presented frame and its swap time (ns), the smoothed frame time (ms), the
  room (ms), the limit (ms, -1 for none), the scenery's factor, the ships' factor, the objects drawn
  further (count, then `object:callback` pairs). Then by name: `busy` the guest thread's CPU time
  (ms), `drawn` each callback of the second pass (count, then `object:ns`), `held` the objects
  not drawn in full (count, then `object:fade`), and `budget` the game's own time, its deviation,
  the share the extra drawing costs over its callbacks, what the models drawn are taken to cost
  and the extra drawing's time. Then `bar` the bar, the time of the walk and of the models that fade
  (ms); `view` the models in view, those drawn, the area of both, and the large ones in view and
  drawn; `gone` and `back` those that went and came while in view (count, then
  `object.key:size:us:frames in view`, with `:far` after a model past the slider's range); and `models` those whose fade changed (count, then `object.key:fade`).
- `SFASSAULT_ADAPTIVE_REPLAY=<such a log>` uses the log's factors and the fades of its objects and
  models for each guest frame, whatever the option or the pace. An unpaced run of the same replay
  then dumps a paced run's frames, without the dumps' cost changing what was chosen.
- `SFASSAULT_SHARE_LOG=<from>:<to>:<every>:<file>` writes a line for each share that the second pass
  asks for, in every so many guest frames of that range. It shows why a model is not drawn, and what two
  rules draw. The fields: the record's factor, its share for a simpler model, its least share and its
  flags; the frame, the object, the key (FFFFFFFF for a group) and the caller; x, y, z, the radius, the
  distance and the size on the screen; the range at the game's distance; the game's own share, the
  share at the setting, and the share used (-1: not drawn).
- `SFASSAULT_SEEN_SIZE=<size>` replaces the 0.02 at which a model may go at 8x. 0 turns the rule off,
  and 0.001 draws nearly everything, as a reference.
- `SFASSAULT_ADAPTIVE_ACTORS=<hex callbacks, comma-separated>` replaces the list of actor
  callbacks, to see what a callback draws.
- gcn-recomp's `GCN_FAST_UNTIL=<seconds>` runs unpaced up to that virtual time and paced
  after it, to test a stretch late in a recording at the real pace.
- A replay makes its recording's catch-up jumps and sleeps whenever the build is faster than
  the recording, so its frame rate is the recording's. To see what a PC can do, replay by time
  (`GCN_REPLAY_BY_TIME=1`): it makes no jumps, and a late frame then slows the game instead.
  A long recording can part from itself that way; gcn-recomp's `GCN_REPLAY_FREE_JUMPS=1`
  keeps the replay by poll (exact) and moves the pacer with each jump, so the jump is not
  slept out.
- `SFASSAULT_DRAW_DISTANCE_FROM=<guest frame>`, with `SFASSAULT_DRAW_DISTANCE`, holds the
  distance at Original before that frame. A test of a stretch late in a recording then gets
  there sooner; the replay stays in step, since the extra drawing changes no guest state.

### The budget (issue #195)

What the user saw on Corneria at 8x, 120, internal scale 4 with the option on was pop-in: whole
buildings missing, or there and then gone. The old rule was the cause. It held back objects by
their draw callback, and all buildings of the city have the same one (`80072658`). So all of them
went at once and stayed away for minutes, though they cost 0.6 to 0.9 ms a frame together. At the
start of a versus match ten large ones went, one of them larger than the view. Of the area not
drawn, 80% was whole types and 20% the heaviest objects (63% and 37% in a second run). None was
due to the distance itself, the far plane or an object that was not marked.

Paced replays at 3840 x 2160 on the PC described below, before (5184c7c) and after (the second
pass's changes of the same issue and this rule, on 108e13c). "With #221" is the rule on bafbebe,
with that issue's faster recompiled code. "Area" is the share of the far objects
that is drawn, weighed by their area on the screen. "Large" objects have a size of 0.3 or more.
"Slow" counts the stretches of 20 guest frames under 105 frames a second.

| Stretch | Build | Runs | Frames/s | p99 (ms) | Area | Large gone a minute |
|---|---|---|---|---|---|---|
| Versus match, flight before it | before | 3 | 111.9-114.5 | 12.7-16.1 | 25-92% | 20-64 |
| | after | 1 | 116.9 | 10.3 | 95% | 4 |
| | with #221 | 1 | 116.7 | 11.6 | 98% | 4 |
| Versus match | before | 3 | 115.5-117.0 | 9.1-12.6 | 8-87% | 0-51 |
| | after | 1 | 117.0 | 9.4 | 88% | 0 |
| | with #221 | 1 | 117.0 | 9.2 | 100% | 0 |
| Mission 7, start in the city | before | 3 | 116.4-116.7 | 10.2-11.6 | 36-47% | 0-73 |
| | after | 2 | 116.8 | 9.8-10.1 | 89% | 15-21 |
| | with #221 | 1 | 116.9 | 10.3 | 93% | 12 |
| Mission 7, the city on foot | before | 3 | 116.1-117.0 | 9.4-12.6 | 2-23% | 0-42 |
| | after | 2 | 116.7-116.8 | 9.7-10.3 | 83-84% | 23-25 |
| | with #221 | 1 | 116.6 | 10.7 | 91% | 10 |

Slow stretches: 13 to 15 before and none after in the versus recording; 3 to 6 before and 3 after
in mission 7, the slowest at 85-95 before and 96-99 after. With #221 it is 1 and 4, the slowest at 104 and 86. Before, the runs differ much from each
other; where none went, most were never drawn. In mission 7 all of the far objects took 16 ms a
frame, so some must still be held back: where the camera turns to buildings that cost up to 2.8 ms
each, some large ones still go.

### One model at a time (issue #195)

With the budget, buildings of the city still went and came. Recording `20261222-034215`, mission 7,
guest frames 15,000-45,500 (marks 1-9), shows three causes:

- **Whole objects.** One object holds a block, or most of the city, and takes up to 6 ms. When the
  room was short for 5 frames, all of it went in one step.
- **The limit.** Frames are late for up to about 1.2 s, several times a minute, whatever is drawn.
  Each time the limit was cut by 0.7, until almost nothing was left, and it grew by only 0.5 ms a
  second.
- **The game's sort lists.** They hold 2,048 entries each. At 8x the city gives up to 1,933 and
  3,741 in a frame, and what comes last found no place: most smoke columns. The second pass now has
  lists of its own (`second-pass.md`).

One paced run of each build at 3840 x 2160, 120, 8x, each beside one other game process on the PC.
"Before" is main 3b87ce7. "Area" and "large" (0.3 or more of half the view) count models by their
own size, for both builds, so they do not compare with the table above. The old choices are the old
log's, looked at for each model.

| | Before | After |
|---|---|---|
| Frames/s | 115.4 | 116.3 |
| p99 (ms) | 15.7 | 10.8 |
| Frames over 12 ms | 747 | 124 |
| Slowest 0.25 s, 0.5 s, 1 s (frames/s) | 68, 90, 101 | 88, 92, 98 |
| Frames with a limit | 30% | 11% |
| Area drawn | 72% | 94% |
| Large models in view that are drawn | 64% | 97% |
| Large models gone a minute | 122 | 6 |

Pictures: the choices of both runs replayed unpaced (`SFASSAULT_ADAPTIVE_REPLAY`), nine frames
around each mark, against a run that draws everything. The share of the pixels that differ by more
than 24 of 255:

| Mark | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | All |
|---|---|---|---|---|---|---|---|---|---|---|
| Before (%) | 1.4 | 22.1 | 7.0 | 10.1 | 1.6 | 4.9 | 11.8 | 13.4 | 16.9 | 9.9 |
| After (%) | 0.0 | 7.0 | 1.2 | 5.5 | 0.0 | 3.9 | 3.0 | 3.4 | 9.3 | 3.7 |

At every mark the large buildings and the smoke columns are there. What still differs is the far
edge of the sea, trees and small signs.

The same stretch with the final rule on main f13dd58 (which has a faster palette lookup), on a quiet
PC: 116.5 frames/s, p99 10.6 ms, 97% of the area drawn and 2 large models gone a minute.

A run that draws everything (`--fast`) still finds the pass's display-list room short in 298 of the
30,500 frames, around marks 3 and 4 (446 before the room grew). With Adaptive no frame does.

More load on the PC makes the game's own work slower, and then fewer models fit. With test programs
of other projects on up to 11 cores, the same build had 54 large models gone a minute.

Versus on Corneria (recording `20261220-003536`, guest frames 20,400-22,300, on a quiet PC):

| | Before (2 runs) | After |
|---|---|---|
| Frames/s | 116.8, 116.9 | 116.8 |
| p99 (ms) | 9.5, 9.3 | 9.7 |
| Area drawn | 74%, 80% | 92% |
| Large models gone a minute | 121, 114 | 129 |

There the game alone needs 5.6 ms of the 8.3 ms, and 7 ms or more beside other programs. So large
models still go when its work grows.

Mission 9, the low flight (recording `20261218-210948`, guest frames 383,500-397,600, one run each):
117.0 frames/s against 116.9 before, p99 9.4 against 9.7 ms, 96% of the area drawn, and no large
model goes.

Mission 9, the hatchers (recording `20261222-034215`, paced, guest frames 676,000-700,600): none is
held back. In the player's run three of the six were, for 442 frames. In the pictures at mark 21
(690,438-690,671) the creatures, their glow and their shells are there, as with everything drawn. The
lit patches of the honeycomb floor are not: that is the object that costs 2 ms (`fn_800979D8`).

### The start of a scene (issue #195)

At the start of mission 7 the whole city was drawn, and then most of it faded while the player looked
at it (recording `20261222-145608`, guest frame 45,419, mark 1). There were two causes:

- **The room was old.** While the load shows black, the game needs 0.5 to 1 ms a frame. When the city
  starts it needs 3 to 5 ms. That time is smoothed over 0.25 s, so the room shrank for half a second.
  The models went in steps, each with a fade.
- **The first frames are late.** They cut the limit to 0.5 ms. It then held the city back for 10 s.

On a quiet PC the city nearly fits, and only models of 0.1 to 0.3 of half the view go there. A second
game on the PC makes the fault visible, and more load makes it strong. "Hard" is a second game and 10
busy threads on the 16 of the PC. The tests cover the opening shot, 4 s from the camera cut (recording
`20261222-034215`, guest frame 3,329, and `20261222-145608`, 45,418; 63 large models). They count the
models that go after the choice, with a fade, while they are in view. The choice falls 17 frames after
the cut, while the picture still fades in from black.

| Load | Build | Runs | Models from 0.1 that go | Large ones of them | First one after the cut | Large drawn | Frames/s |
|---|---|---|---|---|---|---|---|
| None | before | 3 | 0-36 | 0-1 | 0.4 s | 98-100% | 117 |
| | after | 2 | 0 | 0 | | 100% | 117 |
| Second game | before | 3 | 37-50 | 1-8 | 0.5 s | 88-99% | 116-117 |
| | after | 5 | 0-1 | 0 | 2.1 s | 90-97% | 106-117 |
| Hard | before | 5 | 44-73 | 10-42 | 0.3-0.4 s | 40-79% | 42-100 |
| | after | 2 | 32-36 | 32-36 | 2.8 s | 79-82% | 57-66 |

With the hard load the frames are far too late, and the choice is given up after about 2.8 s.

The rest of mission 7 (guest frames 46,600-62,900, on a quiet PC): 116.9 frames/s, p99 9.7-9.9 ms, 98%
of the area drawn, and no large model goes (2 runs, other programs on 1.4 cores). Before, it was
116.5-116.8, p99 10.1-10.3 ms, 97%, and 2 to 4 large models a minute (3 runs, other programs on 3 to 4
cores).

Mission 9 with the hatchers (recording `20261222-034215`, guest frames 690,200-700,650): 116.9 frames/s,
p99 10.2 ms, 99% of the area drawn, and no large model goes. It was 114.5-114.9, p99 10.1-13.8 ms and
98-99% before.

Versus on Corneria (recording `20261220-003536`, guest frames 20,400-22,300, 4 runs of each build in
turn): 48-72% of the area drawn against 64-68% before, and 57-261 large models gone a minute against
208-292, both at 115-117 frames/s. In the run with 48% the game's own work took 6.6 ms, and 6.1 to 6.3 ms
in the others.

Pictures of the opening shot (the choices of a run replayed, as above): the share of the pixels that
differ from everything drawn is 2.7% at mark 1, and 8.1% in a run of the old build beside other games.

### Versus on Corneria (issue #195)

In versus on Corneria buildings still went and came back within 2 to 5 s. The game alone seemed to need
5.6 ms of the 8.3 ms at 120, so the room was too small. But more than 1 ms of that was not the game's
work. It was ours (`SFASSAULT_PASS_TIMES`, host time for each guest frame):

| Part | Before | After |
|---|---|---|
| The bots' map and paths (`src/bot_nav.cpp`), three bots | 1.6 ms, up to 4.0 | 0.3-0.75 ms |
| The second flush | 0.26-0.36 ms | 0.02-0.05 ms |

Changes:

- **One journal for all bots.** Each bot opened a write journal in each frame. The bots now look 60 times
  and plan 30 times a second at 120, and their search uses a faster table (`versus-bots.md`, "When").
- **No journal for the second flush** (`second-pass.md`, "The sort lists").
- **A record of pages for each user of the journal.** With five journals a frame, the pass's pages fell out
  of the shared record, and each one cost a write fault (gcn-recomp, `mem_journal_begin`).
- **The rule.** A large model goes only when frames are late or nearly so, and never to make place for
  another ("Too much for the room" and "Back", above). The fixed cost of a pass is 0.35 ms now, not 0.55.

Recording `20261220-003536`, guest frames 20,400-22,300, paced, 3840 x 2160, 120, 8x. "Before" is main
cc76789. The runs without load were made in turn, those with load were not. "Away" is the shortest and the longest time that a
large model was gone before it came back. The others did not come back in the 16 s.

| Load on the PC | Build | Run | Frames/s | p99 (ms) | Area | Large gone (a minute) | Away (s) | Not back |
|---|---|---|---|---|---|---|---|---|
| None | before | 1 | 116.5 | 9.7 | 90% | 31 (117) | 2.3-4.1 | 24 |
| | before | 2 | 116.9 | 9.7 | 89% | 50 (189) | 1.5-4.4 | 31 |
| | after | 1 | 116.8 | 10.3 | 100% | 0 | - | 0 |
| | after | 2 | 116.8 | 10.0 | 100% | 0 | - | 0 |
| 8 busy threads | before | 1 | 116.4 | 10.6 | 56% | 44 (167) | 1.4-2.6 | 36 |
| | before | 2 | 116.6 | 10.0 | 56% | 30 (114) | 1.3-3.2 | 25 |
| | after | 1 | 116.7 | 9.9 | 95% | 7 (27) | 3.3-4.9 | 2 |
| | after | 2 | 116.7 | 9.9 | 95% | 10 (38) | 4.4-4.7 | 6 |
| | after | 3 | 116.3 | 10.7 | 92% | 33 (125) | 2.2-4.5 | 12 |

Pictures: the choices of each run replayed unpaced (`SFASSAULT_ADAPTIVE_REPLAY`), 32 frames from 20,430 to
22,290, against a run that draws everything. The share of the pixels that differ by more than 24 of 255:

| Load on the PC | Before | After |
|---|---|---|
| None (run 1 of each) | 0.9%, at most 3.0% | 0.3%, at most 1.9% |
| 8 busy threads (runs 1 and 2 before, 1 and 3 after) | 4.6% and 4.3%, at most 11.2% | 0.4% and 0.6%, at most 2.9% |

Before, the towers behind the roofs are missing in many of the frames. After, they are there.

So other programs can still make large models go. In the third run with load the guest thread fell 3 frames
behind near guest frame 21,400.

Mission 7 (recording `20261222-145608`, guest frames 46,600-62,900, two runs of each build in turn): 116.6
and 116.5 frames/s before, 116.6 and 116.5 after. p99 is 10.4 and 10.4 ms before, 10.6 and 10.6 after. No
large model goes in any run, nor in the opening shot (45,438-45,890).

Mission 9, the low flight (recording `20261218-210948`, guest frames 383,500-397,600, one run of each
build on a quiet PC): 116.9 frames/s against 116.8 before, p99 9.6 against 9.7 ms. All of the area is drawn
and no large model goes, in both.

The picture does not change when the choice does not matter: with everything drawn, 42 frames of the
versus recording and 58 of mission 7 (`20261222-034215`) are the same before and after, and so are all
state hashes. Unpaced, the versus replay takes 48 s, not 59.

### Three marks in versus (issue #195)

The player marked pop-in three times in a match on Corneria (recording `20261223-083646`): in the overview
before the start (guest frame 8,373), and twice in the Arwing (13,172 and 15,256). Settings: 120, 8x,
Adaptive on, internal scale 4, 16:9. Causes, with `SFASSAULT_SHARE_LOG` and `SFASSAULT_ADAPTIVE_LOG`:

| Cause | Marks | What the player sees |
|---|---|---|
| **Groups.** The game first tests a group of places with one sphere (`fn_80068ABC`), and then each place. When the camera came near the sphere, the second pass took the whole group as drawn by the game. The game draws only its near places. | 1, 2, 3 | 18 of the 26 trees of an object go in one frame (8,248). Models of 1.27, 0.74 and 0.59 of half the view go and come. |
| **The end of the 8x range.** The range is the scene's distance times a factor of the model, and in a match with four views the distance is short. | 1, 2, 3 | Models of up to 0.63 come at its end. |
| **The budget, all at once.** Adaptive did nothing until 20% too much was drawn, and then took all of it away. | 1 | 103 to 135 small models go within 1/8 s, 1 to 4 s before the mark. |
| **The budget, too late.** A model that came into view while the room was full was held back for 1 to 3 s, however large it was. | 2, 3 | A building comes at 1.05 to 1.22 of half the view. |

No model on Corneria changes to a simpler one, or is drawn only from some distance on: those fields of the
records are 0 there. The game draws the overview as one view, so its range is longer than in the match.

Fixes: a near group no longer counts as drawn by the game, so each place is asked for by itself. At 8x a model
stays while it can be seen ("What the setting does"). And Adaptive has the rules "Past the slider's range",
"The last to come", "A little too much", "Large and behind" and the one for large models in "The bar".

At a fixed 8x (Adaptive off), against a run that draws nearly everything (`SFASSAULT_SEEN_SIZE=0.001`),
models of 0.02 or more:

| Window (guest frames) | Missing a frame, before | after | Area missing, before | after | Go or come, before | after |
|---|---|---|---|---|---|---|
| 1: 8,000-8,400 | 35 | 0 | 2.1% | 0% | 18 | 0 |
| 2: 12,600-13,260 | 53 | 14 | 7.0% | 0.03% | 50 | 11 |
| 3: 14,650-15,300 | 63 | 11 | 4.2% | 0.02% | 15 | 16 |

What is left after the fix are cells of the sea, and trees at the size of 0.02 itself.

**Adaptive, at the same speed of the PC.** The PC's speed changes from run to run: the game's own time a frame
in a match is 4.2 to 5.9 ms. So two paced runs do not compare the rules. For this table a test build took
the game's own time of each guest frame from the log of a paced run, and a fixed cost for each model. Then
only the rule differs. Models of 0.012 or more that the range or Adaptive leaves out:

| | Area missing, before | after | Models of 0.2+ that go or come, before | after |
|---|---|---|---|---|
| Fast PC (4.3 ms), mark 1 | 1.0% | 0.6% | 2 | 0 |
| mark 2 | 3.8% | 0.9% | 14 | 1 |
| mark 3 | 4.8% | 1.7% | 10 | 5 |
| Slow PC (4.9 ms), mark 1 | 2.1% | 1.0% | 3 | 1 |
| mark 2 | 7.1% | 2.5% | 28 | 10 |
| mark 3 | 10.2% | 7.2% | 40 | 43 |

At mark 1 the most models that go within 1/8 s are 96 and 98 before, 13 and 10 after. In the slow run at mark
3 the models of 0.5+ that go or come are 7 before and 0 after. On the versus recording `20261220-003536` in
a slow run, 12 large models go before (up to 0.53, back at up to 1.88), and 6 after (up to 0.35).

**Paced runs**, 120, internal scale 4, 16:9, before and after in turn:

| | Before | After |
|---|---|---|
| Versus `20261220-003536`, 20,400-22,300 (5 runs each) | 115.8-116.5 fps, p99 10.2-12.3 ms | 116.2-116.7 fps, p99 9.7-11.0 ms |
| Large models within the slider's range that go there, a minute | 114, 0, 19, 212, 129 | 0, 0, 4, 38, 0 |
| Mission 7 `20261222-210136`, 30,600-39,600 (1 run, 2 runs) | 116.1 fps, p99 11.5 ms, 2 a minute | 116.2 and 116.4 fps, p99 11.4 and 11.0 ms, 0 a minute |
| Mark 1 (4 runs each) | 112.1-116.9 fps, 95 to 122 models in 1/8 s | 112.8-116.7 fps, 20, 21, 60 and 103 in 1/8 s |

The mission 7 runs, three of the versus runs and two of the runs at mark 1 are from the build with `kSmall`
at 0.05. It is 0.025 now, because at 0.05 the top of a tower stayed away.

Limits: the time for all of this is what the game leaves of the frame. At mark 1 the trees need about 1.8 ms more
than there is at 120, so the smallest still go, but a few at a time and with a fade. If the PC has a
slow moment (5.9 ms and more for the game alone), large models still go, before and after alike: 21% of the area
was missing at mark 2 in such a run.

The game's state is the same: `GCN_STATE_HASH` at 8x and at Original (51 lines, to frame 15,300), and the
regression routes at Original (607 frames).

### Measured

Mission 2 on foot (the `katina-slow` recording, issue #142), 16:9, 120, paced, replayed by time
from virtual 266 s (`GCN_FAST_UNTIL`) to 355 s, on a Ryzen 7 9800X3D with an RTX 4090. This PC
presents at most about 116 frames a second in these runs (intervals of 8.5-8.6 ms even in
a calm stretch), so 116 is its full rate. Presented frames per wall-clock second over virtual
270-355 s:

| Draw distance | Option | Average | Slowest second | 10th percentile | Factor (mean, min) |
|---|---|---|---|---|---|
| 2x | off | 116.1 | 89 | 114 | 2.00 |
| 2x | on | 116.6 | 106 | 115 | 1.78, 1.15 |
| 4x | off | 112.0 | 82 | 98 | 4.00 |
| 4x | on | 114.0 | 71 * | 112 | 2.83, 1.00 |

\* One stall of 785 ms at virtual 284.0 s, where the factor was already falling; the same
second runs at 116 with the option off, so it did not come from the extra drawing. Over virtual
311-351 s at 4x, the heaviest stretch, the option takes the average from 111.4 to 116.3 and the
10th percentile from 98 to 113.

Flicker, at 4x over virtual 322-325 s, where the factor ran from 4 down to 1.85: the paced run's
factors replayed in an unpaced run (`SFASSAULT_ADAPTIVE_REPLAY`) and every second frame dumped,
against the same frames at a fixed 4x. The two differ in 0 to 5,178 pixels of 382,144 (853 x
448), growing as the factor falls: the farthest trees, smoke and fighters fade. 1.35% of the
differing pixels go on, off and on again over three dumps. The objects marked for the extra
distance came back within 30 frames of leaving 1.8 times a second with the option on, against
2.6 at a fixed 4x (camera movement at the edge of the range).

### Mission 3

Mission 3, the space battle (issue #165), from the user's recording (submitted frames
124,800-143,511), 16:9, 120, internal scale 4, on the same PC. The flight is guest frames
130,500-133,600 and the pause menu 133,600-136,000. Runs replay by poll with
`GCN_REPLAY_FREE_JUMPS=1` and `SFASSAULT_DRAW_DISTANCE_FROM=124800`.

Cause. At 8x the render thread spent about 8 ms of each flight frame, and the guest waited
for it. The second pass was not the cause: it costs 0.5-0.9 ms a frame here
(`docs/dev/second-pass.md`). About 7-7.7 ms of the 8 ms was one call: the `glReadPixels` of
the EFB depth snapshot that the game's depth peeks need, about once a frame. On NVIDIA's
threaded driver that call waits until the driver's thread has done every call before it, and
more drawing makes the wait longer. The Windows profiler put 77% of the render thread in it.

Fix (gcn-recomp, `docs/graphics.md`, "Depth peeks"). A transform-feedback pass writes the
snapshot straight into the pixel buffer, with no `glReadPixels`. The pixel buffers stay
mapped (persistent, coherent), so no `glMapBufferRange` waits either. The snapshots are the
same values: `GCN_PEEK_VERIFY=1` compared 3,600 snapshots of the flight with the old path and
found 0 that differ.

Results, paced 8x with Adaptive off and `GCN_STALLS`:

- the read went from 7.1-7.7 ms a frame to 0 ms;
- the render thread went from about 8 ms a frame to about 0.5 ms;
- the profiler's render thread CPU time over 25 s went from 9.9-11.2 s to 2.6 s.

Presented frames, paced (by-poll replays present at most about 102 frames a second in the
flight on this PC even at Original, because the replay has its own hitches; the display takes
at most about 116):

| Run | Before | After |
|---|---|---|
| 8x, option off, flight: average, slowest second, 10th percentile | 100.4, 69, 74 | 100.3, 79, 88 |
| 8x, option on, flight: average; share of frames below the top factor | 115.3; 22.1% | 115.6; 16.0% |
| 8x, option on, whole mission: share below the top factor | 14.7% | 8.7% |
| 4x, option on, flight: average, slowest second; share below the top factor | 113.7, 89; 88.4% | 113.5, 101; 50.4% |
| 4x, option on, whole mission: share below the top factor | 54.8% | 35.4% |

The option-on runs are without `GCN_STALLS`, which writes a log line each frame. Original
(1x), option off, after: 101.9, 91, 99 in the flight.

Unpaced throughput (guest frames a second, flight / pause, option off, 2 runs where shown):

| Distance | Before | After |
|---|---|---|
| 8x | 214.0 / 247.9, 209.9 / 245.3 | 210.0 / 244.6, 203.5 / 239.6 |
| 4x | 183.9 / 232.3 * | 224.1 / 275.2 |
| 1x | 260.0 / 311.6 *, 264.3 / 324.1 | 219.8 / 263.7 *, 250.5 / 270.1 |

\* While other tests ran on the PC. The same build varies by 2-3% between quiet runs. Wall
time also grew from run to run in a series (586 s to 664 s over three 1x runs), so a series
drifts. Unpaced, the GPU is not held back by the display, the read does not wait long, and
the fix shows no gain at 8x. At 1x the after build was slower, also with the old read path
(`GCN_PEEK_READPIXELS=1`: 225.1 / 275.2), while `main` gave 268.2 / 324.0. In that mode the
after build makes the same GL calls as before, so the cause is not known. Paced at 120 the
after build still gets 101.9 at 1x, the replay's ceiling.

### Mission 3: Star Wolf's fighters (issue #176)

The user saw Star Wolf's fighters "appear late" at 8x with the option on. Leon is about 390
units out at frame 82090 of the user's recording `20261215-152547`, and the game's range there
is about 100-130 units, so he needs about 4x. Runs: paced replay by poll with
`GCN_REPLAY_FREE_JUMPS=1`, `GCN_FAST_UNTIL=640`, guest frames 76,000-96,000 (172 s), 16:9, 120,
internal scale 4, 8x from the log. Another session's unpaced replay ran on the PC during each
of these runs.

Cause, in two parts:

- **A real cut that takes the ships too.** At frames 81,186-81,290 the extra drawing makes
  frames of 10.5-12 ms for about half a second (at Original that stretch is on time). Adaptive
  then cut the one share for everything, and the fighters, the farthest objects that matter,
  went first. What the second pass adds there is mostly scenery and effects: per frame at 8x,
  14.5 objects with the generic model callback (`fn_80072658`), 10.7 exhaust trails and far
  laser beams (`fn_800D6B24`), 3.7 mission-module objects, and 0.9 fighters (`fn_80055918`).
- **No recovery.** Single late frames of 15 ms or more come about twice a second, even at
  Original (319 frames over 12 ms in 171 s). One such frame lifted the smoothed frame time over
  the 5% limit, which lowered the ceiling to just below the level of that moment and restarted
  the second of waiting before growth. After a real cut the factor so stayed near Original for
  10 s and more: at frame 82090 it was 1.37.

Where the frame time goes (`GCN_STALLS`, `SFASSAULT_PASS_TIMES`; before the change, paced 8x,
option on, frames 80,400-82,500): the second pass costs 0.13-0.97 ms a guest frame (its
callbacks 0.01-0.66 ms, the shadow evaluations about 0.04 ms). In most 60-frame windows the
guest waits 1.7-4.9 ms a frame at draw-done, and the transform stage waits 5.3-7.7 ms on the
render queue; in the heavy stretch the guest also waits up to 1.4 ms at the token read. So the
cost is on the render side, from drawing the extra models, not the second pass itself.

Change: the ships have their own share, which adaptive cuts only once the scenery is back at
Original (Ships last, above), and lateness must last 0.15 s before adaptive sheds (Shedding,
above).

| Run | Scenery factor: 8x, below 4x | Ships' factor: 8x, min | Frame 82090 | Presented: average, slowest second, 10th percentile |
|---|---|---|---|---|
| Original (1x) | - | - | 1.00 | 115.5, 104, 114 |
| 8x, option on, before | 24.4%, 26.1% | same as scenery | 1.37 | 114.4, 96, 110 |
| 8x, option on, after | 71.9%, 9.2% | 98.3%, 7.57 | 1.82 / ships 8.00 | 114.1, 97, 110 |

This PC presents at most about 117 frames a second in these runs. The frame rate is the same
before and after: the cost was the scenery, and the scenery is still cut. In the heavy stretch
(frames 81,200-81,290) the scenery factor still falls from 8 to 1 while the smoothed frame
time is 9.6-10.7 ms, and the ships' factor dips only to 7.7 at its end.

### Corneria at 4K (issue #195)

The user plays at 4K fullscreen with Match window (the game drawn at 3840x2160), 16:9, 120, 8x,
option on. Runs: paced replay by poll with `GCN_REPLAY_FREE_JUMPS=1` and `GCN_FAST_UNTIL`, a
hidden 3840x2160 window with `--scale=window`. Two other sessions' unpaced replays ran on the PC
during every run, also the ones at Original.

Cost. In the city on foot (mission 7, recording `20261218-150808`) the second pass draws about 57
objects a frame with the generic model callback (`fn_80072658`), at about 180 us of host time and
21 KB of display lists each: 10-15 ms a frame, and the GPU takes up to 29 ms (`[render]`,
against 10 ms at Original). At a fixed 8x the run presents 53.2 frames a second. So the option
must cut there, and it did; but it also cut the ships, which cost almost nothing, and climbed
back to the top every few seconds. Change: the ships' share falls only while they cost enough,
and the ceiling lasts 20 s (Ships last and Recovery, above).

| Run | Presented/s | p99 frame | Scenery at Original | Scenery factor, mean | Ships at 8x |
|---|---|---|---|---|---|
| Mission 7 on foot (guest frames 14,400-21,000), Original | 114.2 | 12.7 ms | - | 1.00 | - |
| same, 8x, option on, before | 111.7 | 16.1 ms | 75.2% | 1.74 | 25.1% |
| same, 8x, option on, after | 115.0 | 13.1 ms | 12.5% | 1.98 | 100% |
| Mission 8 (recording `20261218-210948`, 36,300-49,000), Original | 113.9 | 18.1 ms | - | 1.00 | - |
| same, 8x, option on, before | 110.0 | 32.7 ms | 88.9% | 1.13 | 11.1% |
| same, 8x, option on, after | 115.5 | 12.1 ms | 6.4% | 2.26 | 100% |

One after run of mission 8 stalled for about 23 s at guest frames 36,497-36,510, while another
session started a game; a second run had no stall, and the table gives that one. The scenery
still reaches 8x in no frame of these stretches: the city's extra drawing costs too much.

Where the cost goes (`SFASSAULT_DRAW_TRACE` G and Q lines, guest frames 14,750-14,753, fixed 8x):

- It is CPU time, not GPU time. At fixed 8x, option off, paced, the run presents 58.9 frames a
  second at a 960x540 window and 58.8 at 3840x2160, and the GPU takes 2.2 and 2.4 ms a frame on
  average (`GCN_STALLS`). The 29 ms above is the worst 120-frame average, not the usual cost.
- The second pass is not slower per draw than the game. The same callback costs 7-10 us of host
  time per KB of display list in both passes. It just draws much more: in the game's own pass
  most of the city's objects are out of range and draw nothing, and the pass adds 1.25 MB a
  frame at 8x and 0.78 MB at 4x (12.3 and 7.5 ms).
- A few objects make most of it: 61 objects, of which one (0x80D42640, many parts) adds 325 KB
  and 3.3 ms a frame alone, and the ten heaviest make 76% of the time.
- It is not hidden: the share sets only the fade of each part, with no choice of a simpler
  model, and the 8x frame shows far buildings that 4x does not (4% of the pixels differ at
  guest frame 14,750). The write journal costs little (1.4 page saves a callback).
- The renderer joins two draws only when their state and matrix are the same, so the GL draw
  count follows the parts: 3,564 draws a frame at 8x against 1,009 at Original, 135,000
  vertices against 54,000 (`GCN_GXSTATS`).

So no small change makes this cheaper. Ways to more distance in the city: let adaptive drop the
heaviest objects first instead of cutting every object's distance alike (done: "Heaviest
first", below), or make the recompiled model code faster (gcn-recomp).

### Mission 9 low flight (issue #195)

Recording `20261218-210948`, guest frames 383,500-397,600 (marks 26-28), paced as above at the
user's settings. Before: the measure of PR #196's first commits. After: frames counted at most
1.3 times the budget, 0.5 s over before shedding, and the scenery cut only while it costs 10% of
the budget.

| Run | Presented/s | p99 frame | Frames > 12 ms | Scenery mean, max | Times up across 1.5x | At Original |
|---|---|---|---|---|---|---|
| Corneria on foot, before | 115.0 | 13.1 ms | 83 | 1.98, 5.04 | 7 | 12.5% |
| Corneria on foot, after | 113.8 | 15.3 ms | 141 | 2.14, 4.99 | 6 | 12.0% |
| Mission 9, before | 110.6 | 31.6 ms | 401 | 1.92, 4.03 | 10 | 0.0% |
| Mission 9, after | 114.4 | 11.8 ms | 118 | 2.97, 6.39 | 5 | 2.6% |

- Before, late frames were as frequent at every scenery factor (15-21% of each 4 s, factor 1.2
  to 3.8): the cuts gained nothing. The two mission 9 runs also differ in the PC's load (other
  sessions' replays), so their long-frame counts are not a measure of the change alone.
- After, the swing is half as frequent but not gone. At 6x the scenery costs 3.7 ms a frame
  and the frame interval rises from 8.55 to 9.0 ms, so that cut is real; but one cut then drops
  the factor from 6.4x to 1.9x, and cuts at 2-3x still reach Original about every 10 s.
  At 8x a step of 0.1 in the level moves the factor by 0.7x, so each overshoot shows. The
  steps (below) remove the trips to Original.
- Corneria reacts a little later (the 0.5 s wait) and keeps a little more distance.

### Steps (issue #195)

The same two stretches, paced as above. Before: a continuous cut (the "after" rows above,
run again). After: the steps (Steps, above). "Big drops" are the cuts of one lateness that
start above 4x; the table gives the factor each one starts and ends at.

| Run | Presented/s | p99 frame | Frames > 12 ms | Scenery mean, min | Up across 1.5x | Reached Original | Big drops |
|---|---|---|---|---|---|---|---|
| Corneria on foot, Original | 114.2 | 12.7 ms | 101 | 1.00 | - | - | - |
| Corneria on foot, before | 113.8 | 15.3 ms | 141 | 2.14, 1.00 | 6 | 6 times | 5.0 to 1.0 |
| Corneria on foot, after | 113.1 | 14.9 ms | 143 | 2.33, 1.16 | 3 | never | 5.2 to 1.4 |
| Mission 9, before | 114.4 | 11.8 ms | 118 | 2.97, 1.00 | 5 | 3 times | 6.4 to 1.9, 4.3 to 1.0 |
| Mission 9, after | 114.3 | 11.8 ms | 126 | 3.27, 1.60 | 0 | never | 6.4 to 2.5, 4.8 to 2.0, 4.6 to 1.9 |

- The scenery no longer reaches Original in either stretch, and no longer climbs back across
  1.5x in mission 9 to be cut again. Its lowest factor there is 1.6x, and its mean rises from
  2.97x to 3.27x.
- A big drop still ends at about 2x in mission 9: a lateness there lasts about a second, and
  each step of it takes some of the lateness away (the median frame from 10.6 to 10.0 to 9.6
  ms). So the steps go on, 0.25 s apart.
- Rules tried to stop those drops earlier, each on top of steps of at most 0.3 (Corneria, then
  mission 9):

  | Rule | Corneria p99, frames > 12 ms | Mission 9 frames > 12 ms, big drops |
  |---|---|---|
  | Steps of at most 0.3, 0.5 s apart | 16.6 ms, 237 | not run |
  | Stop while the frame time falls | 15.6 ms, 172 | 156; 6.6 to 2.2, 5.0 to 2.1, 4.7 to 1.9 |
  | At most 40% of the share per lateness | 16.2 ms, 207 | stopped |
  | Only while half the frames are slow | 15.7 ms, 177 | 168; 6.4 to 2.3, 4.9 to 2.0 |
  | Also wait 1 s after a step that took little away | 15.0 ms, 170 | 235; 6.4 to 2.3, 4.7 to 2.3, 4.5 to 1.9 |
  | Also half steps only on a need of 1 or more | 15.2 ms, 173 | 233; 6.4 to 2.3, 4.7 to 2.3, 4.6 to 1.9 |

  None ends the mission 9 drops much higher, and each keeps more late frames: in the Corneria
  city a lateness lasts for seconds and the frames are late until the cut is deep enough. Run
  to run, p99 moves by about 1.5 ms with the PC's load.

### Heaviest first (issue #195)

The same two stretches and a versus match on Corneria (recording `20261220-003536`, guest frames
20,400-22,300), paced as above at the user's settings: 4K, 16:9, 120, 8x, option on. Before: main
at `49fb0b0` (the steps). After: Heaviest first and Holding them, above. Other sessions' replays
ran on the PC during every run; each before and after pair ran one after the other, under about
the same load.

| Run | Presented/s | p99 frame | Frames > 12 ms | Scenery mean, min | Factor changes | Shortest time back |
|---|---|---|---|---|---|---|
| Mission 7 on foot, before | 113.8 | 14.2 ms | 141 | 2.67, 1.27 | 15 | - |
| Mission 7 on foot, after | 116.4 | 10.2 ms | 18 | 8.00, 8.00 | 0 | 0.6 s (once) |
| Mission 9, before | 114.8 | 11.7 ms | 119 | 3.93, 1.93 | 22 | - |
| Mission 9, after | 116.5 | 10.1 ms | 50 | 8.00, 8.00 | 0 | 0.9 s (once) |
| Versus, before (3 runs) | 108.3-109.9 | 13.8-14.5 ms | 49-80 | 2.05-2.30, 1.35-1.94 | 1-3 | - |
| Versus, after (3 runs) | 110.2-111.6 | 12.8-13.4 ms | 32-40 | 5.21-5.70, 1.03-1.22 | 5-8 | 0.6 s |

"Factor changes" counts the changes of the whole scenery's factor; the steps of one cut count
one each. "Shortest time back" is the shortest time a shed object was drawn again before it was
shed again. The mission 9 before run is from an earlier pair (same load as its first after
run, which gave 116.6, 9.8 ms, 25).

- Mission 7 and 9: the scenery's factor stays at 8x in every frame, and the fallback never
  acts. In the city 9-24 objects are shed at a time, most of them the heavy generic models
  (`fn_80072658`) of 0.1 ms or more; about 80 cheap ones stay at 8x.
- Shed objects come back about every 3 s, and a camera turn that makes the frames late sheds
  3-6 of them at once: in mission 9 four times in 121 s, most after 5-53 s back. The one that
  came back last can go again within a second at such a turn; it is then held 160 s. So a few
  far objects still change state, but at a camera turn, not on a cycle of a few seconds.
- A first version held an object only twice as long when it was shed again soon. In mission 9
  one 2 ms object (`0x80DD87A0`) then came back for 0.7 s every 40 s. Now one shed again within
  2 s is held 160 s.
- Versus: the extra scenery costs only 0.3-0.8 ms of host time a frame, under the 10% gate,
  but the before runs, which cut to about 2x, presented 2-3 frames a second more than heaviest
  first alone (95.8-105.9, p99 14.5-17.6 ms): GPU or render time, which the measure does not
  see. With the fallback the scenery stays at 8x to guest frame 21,500, then is cut in steps to
  about 1.1x and held there to the end of the stretch.


Mission 4 (issue #175), from the user's recording, 4:3. At 2x and 8x the far cliffs, towers
and base showed dark, with hard edges, where Original shows grey haze. The haze is not GX fog:
it is hundreds of grey billboards near the camera, drawn late in the game's sorted list. The
second pass linked its models after them, so the models covered the haze. Now each added model
goes where the game would put it (`docs/dev/second-pass.md`, "Why the place matters").

Results, frame dumps against Original (`SFASSAULT_DRAW_DISTANCE_FROM=100000`):

- Frame 127603 at 8x: pixels that differ by more than 24 levels went from 34.81% to 0.17%. The
  mean difference went from 31.16 to 0.32 levels. Dark pixels (below 60) went from 340,671 to
  2,982 (Original: 2,985).
- Frames 127601-127611 at 8x: 0.16-0.28% differ by more than 24 levels after the fix.
- Frames 115561 and 116129: the haze now covers the far cliffs as in Original. 8x adds far snow
  particles and more of the far tower, inside the haze.
- Draw distance 1: frames 127601-127603 are byte for byte the frames from before the fix.
- State hash every 600 frames to frame 193,200: the same at 1x, 2x and 8x at all 322 lines.
- Pass cost over the mission, unpaced: the queue walk 0.06 ms a frame at 2x and 0.34 ms at 8x.
  The whole pass is 0.81 ms and 2.37 ms. No pass was undone, no splice missed, none refused.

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
