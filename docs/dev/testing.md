# Testing without playing through again

Every run of the game records its controller input, and gcn-recomp replays a recording
exactly: the same inputs land on the same frames, so the game does exactly what it did. That
makes three things cheap.

Which checks fit which change: the [verify skill](../../.claude/skills/verify/SKILL.md). Its script runs the
standard ones with one command.

## Routes: come back to a point in the game

Save a run you want to return to as a named route:

```powershell
.\tools\route.ps1 save fortuna-plaza                      # the newest recording
.\tools\route.ps1 save fortuna-plaza -From saves\inputs\20261103-201727
.\tools\route.ps1 list
```

Play on from where a route ends:

```powershell
.\tools\route.ps1 play fortuna-plaza -Fullscreen
.\tools\route.ps1 play fortuna-plaza -Fullscreen -Scale 4   # at 2560x1920 internally
```

The game fast-forwards through the route (`--fast-forward`: unpaced while the replay lasts,
then real time), and the controller is yours when it runs out. Getting there takes a little
over a quarter of the route's length: fast-forward runs at about 3.5x real time, limited by
the game and the rendering, which still run in full so the replay stays exact. Playing on is recorded as a new run, so `route.ps1 save` it under a
new name to make a longer route. Saves made while playing on go to the route's own copy of
the memory card, not your real one. Add `-KeepSave` to make that your real memory card when
you quit, for example to keep a mission you just finished; the old card is backed up first.

## Regression check: did a change break anything?

```powershell
.\tools\regress.ps1               # every route
.\tools\regress.ps1 -Route fortuna-plaza
.\tools\regress.ps1 -Update       # the change was intended: make this the new baseline
```

Each route is replayed hidden and silent, as fast as the PC allows, and every 120th frame is compared
with the route's baseline. The first run of a route records the baseline. The result for
each route is `SAME`, `CHANGED` (with side-by-sides of the changed frames in
`build\regress\<route>-changes`), or `STOPPED` (the replay ended early, which is usually a
crash, and the game's error line is shown). The frame comparison needs Pillow
(`pip install pillow`).

A visual fix should show up as `CHANGED` in the places it was meant to, and nowhere else.

Frames are numbered by the frames presented. The game waits for a renderer that is late (a shader
build in the first run of a new build, a busy PC), and prints `[gx] the renderer took no frame for
2 s: waiting for it` when that takes long. An older build dropped a frame after 2 s: every frame
after it was numbered one too low. A baseline made that way shows `CHANGED` from there on (the
same pictures, a frame or two apart). Record it again. Before #213, a run without frame dumps
could also part from its recording there, because the game then read a depth of 0.

## Playthrough review: mark it now, look later

While playing, press **F9** (or click the right stick on a controller) whenever something
looks wrong. "Marked" flashes at the top of the window and the moment goes into the run's
recording. Markers don't change a replay: a recording with them replays exactly as it would
without them. Afterwards:

```powershell
.\tools\review.ps1 saves\inputs\20261115-100834            # or just the stamp
.\tools\review.ps1 20261115-100834 -IndexOnly              # list the markers, replay nothing
.\tools\review.ps1 20261115-100834 -Every 60 -Stride 0.1 -Scale 2
```

It replays the recording hidden, silent and as fast as the PC allows, and saves, under
`build\review\<stamp>\`, a `marker_NN\` folder per marker (from 5 s before it to 2 s after,
every 0.25 s, named by the offset: `+0.00s` is the marker), an `overview\` frame every 30 s
across the whole run, and `index.txt`, which lists the markers with their times. Times are
the game's own clock since boot, which stands still while the menu is open. The frames are
drawn with your `settings.txt` (a copy, so nothing writes back to it) at `-Scale` (1 by
default). A long playthrough takes a while: a replay runs a few times faster than real time.

## Comparing two builds at one moment

For a closer look than the regression check, replay one stretch with frame dumps on each
build and compare them:

```powershell
$env:GCN_DUMP_RANGE = '32800-34400'
.\build\sfassault.exe --replay=saves\routes\fortuna --hidden --fast --no-input-log --scale=1 --dump-dir=out\a --dump-every=30
```

Then do the same with the other build or setting into `out\b`, and run
`python tools\frame_diff.py out\a out\b out\changes`. Settings that only change rendering,
such as `GCN_TEXCOORD_SCALE=texture`, can be compared on the same build.

## Determinism check: do two runs stay identical?

```powershell
.\tools\determinism.ps1 -Route fortuna -A '--scale=1' -B '--scale=4'
```

This replays a route in two instances at once, with their own arguments, and compares hashes
of their guest memory every 60 frames (`GCN_STATE_HASH`). It reports `SAME`, or the first frame
where they part and which megabytes of memory differ. Online play depends on this
([netplay.md](netplay.md)).

## The launcher's update, without GitHub

`Play.bat` checks GitHub for a newer release and installs it ([README](../../README.md),
"Quick start"). Do not make a real release to test it. `tools/update_test_server.py` packages
a commit as four test releases (v0.1.3, v0.1.4, a v0.1.5 that does not build, and a v0.1.6
with a changed `Play.bat`), writes the matching releases lists and serves them on
127.0.0.1:

```powershell
git commit ...                          # the script packages commits, not your working folder
python tools\update_test_server.py      # keep it running; Ctrl+C stops it
```

In another window, extract `dist\update-test\srv\sfassault-recomp-v0.1.3.zip` to a new
folder outside the repository, build it once (`Play.bat -NoUpdateCheck -NoLaunch`), then
update it with the stand-in:

```powershell
$env:SFASSAULT_UPDATE_API = 'http://127.0.0.1:8765/releases-new'   # also: -bad -play -same -digest -nodigest -missing -test -test-new -test-only -wrong
.\Play.bat
```

`SFASSAULT_UPDATE_API` makes the launcher read that list and accept a download from any
address. `SFASSAULT_PLAY_ARGS='--hidden'` with `SDL_AUDIODRIVER=dummy` starts the game
hidden and silent. The launcher never reads these in a normal run.

The lists with `test` in the name also hold online test versions
([netplay.md](netplay.md), "The online test version"). A normal version must pass over them. For the
other side, extract `sfassault-recomp-online-test-1.zip`.

## A release ZIP, as a player uses it

`tools/test_release.ps1` installs a ZIP in a new folder, starts the game and starts `Play.bat` again
(`-Part new`). With `-Part update` it builds an older release first and updates it, and checks that
the saves and settings stay. It publishes nothing.

```powershell
python tools\make_release_zip.py --version v1.2.3 --out build\release\pre
.\tools\test_release.ps1 -Part new -Version v1.2.3
.\tools\test_release.ps1 -Part update -Version v1.2.3 -From v1.2.2
```

It also checks that online play is on or off as the ZIP says ("The switch" in [netplay.md](netplay.md)). When
it is on, the script runs the network safety tests, the menu test and one match with the built game. The
full set of matches for such a release is `python tools\netplay_matrix.py`.

## Versus without four controllers

`GCN_INPUT` presses buttons on any port: `2/900:A:10` presses A on port 2 at frame 900, and a
port the script presses on counts as plugged in for the whole run. So a script alone can pick
2, 3 or 4 players and play a versus match (#116). Boot timing differs a little from run to
run, so a long script drifts away from the menus. Build it in steps instead:

1. Run a short script hidden, with frame dumps, and look where it got to.
2. Replay that run's recording (`--replay=saves\inputs\<stamp>`) with the next presses in
   `GCN_INPUT`, at frames after the recording's end. The script takes over where the replay
   stops, and the replay is exact, so the next presses land on the screen you saw.
3. Repeat. The last run's recording is the route to keep (`route.ps1 save`).

The menus run Single Mode / VS Mode / Options / Bonus Game, then Number of Players (2, 3 or
4), VS Setup (free-for-all or teams), Select Stage (Y: Rules), Select Vehicle and Select
Player (A three times per port: profile, character, handicap), then Start. Ports 2-4 need
no `controls.txt` for this.

## Paced runs: frame times and stderr

A paced run (no `--fast`) measures frame times. Each line the game prints to stderr can
cost time on the thread that prints it, and the guest thread prints many of them.

- PowerShell's `Start-Process -RedirectStandardError` opens its file with write-through.
  The C runtime writes stderr in many small pieces, and each piece then waits for the
  disk. A line of a few hundred characters took 40-250 ms (issue #220).
- gcn-recomp now opens such a file again without write-through when the game starts. The
  same line then takes about 0.7 ms.
- A build from before this change shows a stop at each print. Examples: the
  `[aspect]` lines at a screen change, and the threads study's line every 120 frames.
- Other sessions' runs change the load a lot. Compare two builds only in runs made one
  after the other, and say so with the numbers.

## What stays on your machine

Recordings, routes, baselines and frame dumps hold your inputs, memory card data and images
of the game. They live under `saves\` and `build\`, which git ignores, and must never be
committed or attached to issues. Describe what a frame shows, or attach a cropped
screenshot instead.

## Limits

- **No save states.** gcn-recomp runs the game's threads as host threads, so their state
  can't be saved and restored. Fast-forwarding a route is the substitute (#189 has the
  parked design for real save states).
- **A replay goes as fast as the game's own code runs.** With `--fast`, the guest threads
  keep one core busy, and drawing, the scale and the GPU cost little. Turning drawing off
  saves only about 15%. In the long playthrough `20261218-210948`, frame 460000 (mission 9)
  takes about 27 minutes. Frame dumps cost nothing before the stretch you look at if you
  limit them with `GCN_DUMP_RANGE`. The quantised paired-single loads and stores were
  30-50% of the guest time in some stretches; the runtime now does them inline (#192).
- **Replays follow the inputs, not the outcome.** A change to the game's own code (a patch
  in `recomp/patches.txt`) can make a replay go somewhere else. The runtime prints
  `the replay has parted from its recording` when it notices. Rendering changes don't
  affect replays. Audio changes usually don't, though the game does read some audio state
  (the talking portraits follow a bus's level).
- **An unlock in an old recording.** A build from before #213 did not record the buttons on
  Cheats > Unlocks. The replay then keeps the content locked, so the same presses choose another
  character or stage. The replay parts when the match loads. To repair a copy of such a
  recording, add this line after the `setting 0` lines: `setting <frame> cheats.unlock_request
  <value>`. The value is 4096 plus 1 for Peppy, 2 for Wolf, 4 for every stage, 8 for every rule
  and 127 for Everything. Use what the player unlocked, at the time of the press: a row of
  pilots or stages with more places moves the cursor to another one. The presses in
  `inputs.txt` show the time, as a pause between them on Select Player or Select Stage. The
  card that the session saved at its end shows what was unlocked. A wrong value or frame parts
  at the match load. In the run's log (`last-run.log`), `[unlock] card backed up` shows that a
  button was used, but only when no equal backup existed.
- **A picture shape that is not the recording's.** The game reads the depth of the picture (light
  flares). The aspect ratio moves the points that it reads, so the state hashes of a replay at
  4:3 and a recording at 16:9 can differ. For a strict comparison, replay with the aspect ratio
  of the recording.
- **Adaptive draw distance in a late live run.** The extra scenery is in the depth that the game
  reads. A late live run draws less of it, and a fast replay draws all of it. Some state hashes
  then differ, while the clock and the polls stay equal, and the run joins again. For a strict
  comparison, record with `graphics.adaptive_draw_distance` off. Or write the run's choices with
  `SFASSAULT_ADAPTIVE_LOG=<file>` and replay with `SFASSAULT_ADAPTIVE_REPLAY=<file>`.
- **A recording made during a replay by an old build.** Before #213, such a recording (a route
  that you played on from) lacked the replayed part's clock jumps, poses and settings, and
  started the console's clock at another time. It does not replay exactly. Record it again.
