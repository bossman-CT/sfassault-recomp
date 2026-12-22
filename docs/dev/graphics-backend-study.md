# Graphics backend study

Issue #222 asks what three changes would gain over the OpenGL 3.3 renderer: a Vulkan or D3D12
backend, a pipeline cache, and GX command processing on its own thread. This page gives the
measured numbers and a recommendation. No backend was written.

## Answer

- **Vulkan or D3D12 backend: do not write one now.** A renderer that costs nothing gains only 2 %
  in the heaviest scene of mission 7 and 10 % in versus with 4 views. A real backend gains less.
- **GX processing on its own thread: done.** gcn-recomp has it. The last large wait, at the
  draw-sync token, went away with #242. That gave 3.4 ms a frame.
- **Pipeline cache: do the small version**, inside OpenGL. A program that the driver sees for the
  first time takes 12 ms to build. That is longer than a frame at 120.
- **First steps:** keep the hash of each palette in the front end (done in #251), and test a
  present path that does not queue (#253). At 120 frames a second, a frame waited 20 to 30 ms. The
  likely cause is a frame limit of 117 in the driver of the test PC. `Wait` removes most of the wait.

The guest thread sets the frame rate. It runs the game's own code and the extra drawing of the
draw distance, and no graphics API makes that faster.

Dusklight reports "up to 4x improvement on CPU-bottlenecked devices" for its version 1.4.0. That
version changed the whole renderer, and the version before it used the same modern APIs. So the 4x
does not compare OpenGL with a modern API. Dusklight 2.0.0 added GX processing on its own thread,
with no number. This port already has that step.

## How a frame moves through the threads

GX command processing already runs on its own threads (gcn-recomp `docs/graphics.md`,
"Threads"). Five threads share the work of a frame:

| Thread | Work |
| --- | --- |
| Guest | The game's code. It also copies each GX command into a queue (`gx::skim`). |
| `gx-frontend` | Reads the commands, decodes vertices, makes the pixel state, finds textures. |
| `gx-transform` (2) | Transforms and lights the vertices on the CPU. |
| Render (main) | Sends the finished batch to OpenGL and swaps the window. |

Each queue holds one frame at most. This limit keeps the input lag low, and it means that the
slowest thread sets the frame rate.

The guest thread waits for the other threads in three places:

- **Token read** (`pe_read16`). The game sets a draw-sync token at the end of its display lists
  and reads it once a frame, in the token interrupt handler. Before #242 the guest thread waited
  there until `gx-frontend` had read the whole frame. Now it does not wait
  (`src/draw_sync.cpp`), and `GCN_GX_TOKEN_WAIT=1` brings the wait back.
- **Draw done.** The guest thread waits until `gx-frontend` is empty.
- **Frame end.** The guest thread can be one frame ahead at most.

## Test conditions

- PC: Ryzen 7 9800X3D (8 cores, 16 threads), RTX 4090, NVIDIA driver 32.0.16.2147, Windows 11.
- Build: this repository at bafbebe, gcn-recomp at c9a4238 plus the prototypes below. The changes to
  Adaptive draw distance in #244 came later; all runs here use a fixed 8x.
- Settings: 3840x2160, internal resolution = window, 16:9, frame rate 120, draw distance 8x with
  Adaptive off. The window was hidden and the sound driver was `dummy`.
- Scene A: mission 7, Corneria city on foot (recording `20261218-150808`, frames
  14,640-15,000).
- Scene B: versus with 4 players on Corneria (recording `20261220-003536`, frames
  20,400-21,480).
- "Unpaced" runs go as fast as they can (`--fast`), so the slowest thread sets the time of a
  frame. No other game or build ran on the PC, except in the runs of step 2. The tables give the
  number of runs.
- `--headless` drops each batch before OpenGL. It is a renderer with a cost of zero, so it is
  the upper limit for the gain of any backend. Depth reads (`GCN_EFB_PEEK`) were off in all
  unpaced runs, because `--headless` cannot answer them.

`--headless` has two differences that make a comparison wrong if they are not removed. It never
widens the picture, and it always draws all views of a versus match. (With one person and three
bots the port shows one view.) So the runs that compare with and without a renderer in scene B use
4:3 and `game.cpu_screens = show`. For scene A the table gives 16:9 and 4:3.

## 1. Where the time goes

Work of one frame, mean values:

| | Scene A | Scene B |
| --- | --- | --- |
| Draws | 3,540 | 907 |
| Vertices | 133,000 | 65,900 |
| Pixel states | 2,630 | 790 |
| Program changes | 1,060 | 190 |
| Texture binds | 2,710 | 710 |
| New textures | 0.06 | 0.2 |

(One view shown, as the player sees this match. With all 4 views at 16:9, scene B has 2,003 draws
and 130,400 vertices.)

CPU time of each thread for one frame, unpaced, 16:9, in ms:

| Thread | Scene A | Scene B, one view | Scene B, 4 views |
| --- | --- | --- | --- |
| Guest | 13.9 | 7.4 | 13.9 |
| `gx-frontend` | 5.8 | 1.9 | 3.9 |
| `gx-transform` (2 threads) | 2.3 + 2.2 | 1.2 + 1.1 | 2.2 + 2.1 |
| Render + driver thread | 2.3 + 2.8 | 0.9 + 0.9 | 2.0 + 2.1 |
| **Time of a frame** | **15.0** | **7.7** | **14.4** |

Scene A is the mean of 3 runs (15.1, 15.0, 15.0), scene B with one view of 2 runs (7.7, 7.6), and
scene B with 4 views is one run.

- The threads run at the same time, so the guest thread sets the time of a frame in each scene.
- The numbers for the render thread and the driver thread include short waits. The timer of the
  renderer itself gives 1.2 to 1.4 ms a frame in scene A.
- The NVIDIA driver runs most of the OpenGL work on a thread of its own.
- The GPU needs 3.0 to 3.3 ms a frame in scene A at 4K.

The guest thread in scene A, from a profile (samples while it waits are left out):

- 65 % is the second pass, the port's extra drawing at 8x. At the original draw distance a frame
  takes 4.5 ms and not 15.0 ms.
- 13 % (about 1.8 ms) is the hand-over of GX commands (`gp_flush32`, mostly `gx::skim`).
- The rest is the game's own code.

The front end in scene A:

- 38 % is `draw_impl` (vertices and state).
- 32 % is `texture_lookup`, although new textures are almost zero. The reason is below.
- 13 % is `gx::process` (the command reader).

## 2. What a modern API removes

A modern API removes the driver's CPU work: state checks, uniform uploads and draw calls. All of it
is on the render thread and the driver thread. The guest thread, the front end and the transform
threads stay as they are.

Time of a frame with OpenGL and with a renderer that costs nothing, unpaced, in ms:

| Scene | OpenGL | Zero cost | Gain, at most |
| --- | --- | --- | --- |
| A, 16:9 (3 runs each) | 15.0 | 14.7 | 2 % |
| A, 4:3 (2 runs each) | 12.5 | 12.3 | 2 % |
| A, original draw distance (1 run each) | 4.5 | 4.5 | 0 % |
| A, 16:9, only 4 CPU threads (2 runs each) | 17.0 | 16.0 | 6 % |
| B, 4 views, 4:3 (2 runs each) | 13.0 | 11.7 | 10 % |

In scene B the gain is on the guest thread itself: it uses 1.6 ms less CPU time when no renderer
runs. The game state and the draws are the same in both runs (219 of 219 state hashes, 1,733 draws
a frame). I did not find the cause. The threads share one cache, which is a possible cause. In
that case a real backend, which also uses the cache, gains less than 10 %.

**What a modern API does change: the wait before a frame is shown.** `GCN_LATENCYLOG` gives the
time from the end of a guest frame to the return of the swap. Paced runs, frame rate 120, 120 Hz
display, all seconds with 50 frames or more:

| Frames shown in that second | Seconds | End of frame to swap, mean | Swap call, mean |
| --- | --- | --- | --- |
| Less than 116 | 95 | 2.9 ms | 0.8 ms |
| 116 or more | 36 | 21.8 ms | 4.5 ms |

When the game is as fast as the display, 2 to 3 frames wait. The swap interval is already 0. This
does not need a new renderer. #253 found a likely cause and tested three ways round it: see step 4.

These runs used a hidden window. A visible window can behave differently.

## 3. GX processing off the guest thread

It is already off the guest thread, with these rules:

- **Timing and determinism.** The guest thread itself raises each GX signal (token, draw done, end
  of frame) at the same guest instruction as before. The virtual clock counts guest branches and
  not host time. So a replay stays exact when the front end is late. The two faults below were
  exceptions, and both are fixed.
- **Input lag.** The guest thread can be one frame ahead of the front end at most. Each queue after
  it holds one frame. Longer queues add lag, so do not make them longer.

The token read was the last large wait. Time of a frame with the old wait
(`GCN_GX_TOKEN_WAIT=1`) and now, in ms:

| Scene | With the wait | Now | Gain |
| --- | --- | --- | --- |
| A, unpaced (3 runs each) | 18.7 | 15.0 | 20 % |
| A, paced at 120 (1 run each) | 18.7 | 15.2 | 18 % |
| B, one view, unpaced (2 runs each) | 9.1 | 7.7 | 16 % |
| B, 4 views, unpaced (1 run each) | 17.0 | 14.4 | 16 % |

Before #242 I tested the same change with a prototype: 126 state hashes and 200 pictures were the
same with and without the wait.

What stays on the guest thread:

- The copy of the commands (`gx::skim`), about 1.8 ms a frame in scene A. The guest thread must
  read the commands to find the signals, and must copy display lists before the game reuses them.
- A wait of about 1.1 ms a frame in scene A (paced). The second pass writes the game's memory for a
  while, so it waits until the front end has read the last frame. A faster front end removes this
  wait.

**The risk is guest memory that the front end reads late.** #242 found such a fault: the rays of
the versus bots wrote over matrices of the frame before. Normal runs did not show it, and my
prototype test did not show it either. Each change that lets the front end run later needs a test
with a front end that works only while the guest waits for it. #245 found a second fault of this
kind: a renderer that was more than 2 s late changed what the game read.

## 4. Steps, sorted by gain for the effort

| Step | Gain | Cost | Risk | Recommendation |
| --- | --- | --- | --- | --- |
| 1. No wait at the token read | 3.4 ms a frame in scene A | Done in #242 | See section 3 | Done |
| 2. Keep the palette hash | 1.4 ms a frame in scene A, none in versus | Done in #251 | See below | Done |
| 3. Ship the shader keys and store program binaries | No 12 ms stop for each new program | Small: load 4 functions, make a key list | Low | **Do** |
| 4. Present without a queue | 21 to 25 ms less wait at 120, with the frame limit of the test PC | Done in #253, as a developer option | A check with a visible window is open | Use `Wait` if that check is good |
| 5. A faster `draw_impl` and `gx::process` | Part of the 1.1 ms wait, only at a high draw distance | Medium | Low | Do later |
| 6. Merge draws that differ only in the matrix | At most 910 of 3,540 draws, on the render thread | Small | Low, but the headset renderer needs the matrix | Do not: that thread has time left |
| 7. Other buffer upload methods | None measured: there is one upload a frame | Small | Medium | Do not |
| 8. Transform on the GPU | None now: 2 threads at 2.3 ms each | Large | High: pixels change | Do not |
| 9. Vulkan or D3D12 backend | 2 to 10 % at most | Very large | High | **Do not**, look again later |

**Step 2.** For a CI4 or CI8 texture, `texture_lookup` makes the hash of the used palette entries
again at each draw, one entry at a time, up to 256 entries. #251 makes a hash of the palette
memory when the game loads it, and keeps the result with the texture.
The pictures and the state hashes were the same in both scenes (200 pictures, 126 hashes).

Time of a frame, unpaced, on a quiet PC. 4 runs of each build, in turn:

| Scene | Before | With #251 | Gain |
| --- | --- | --- | --- |
| A (frames 14,641 to 15,001) | 17.2 ms (17.1 to 17.4) | 15.8 ms (15.7 to 15.9) | 1.4 ms, 58 to 63 frames a second |
| Versus, 4 views (frames 20,401 to 21,481) | 15.9 ms (15.8 to 16.2) | 16.0 ms (15.8 to 16.5) | None |

The front end needs 5.6 ms of CPU time a frame in scene A, and not 7.1 ms. In versus it needs 4.5 ms,
and not 4.7 ms. These runs use a later build than section 1, and both scenes are slower than there.
The cause is not known, so compare only the two columns of this table.

The test of #251 found an old fault. In a palette of 256 colours, the old hash did not see a change
in most of the entries, so a texture could keep its old colours. The new hash sees each change.

The first measurement, with the prototype, was on a busy PC:

Scene A, runs with and without it in turn. Other programs used 3 to 10 CPU threads during
these runs, so all times are longer than in section 1 and vary more:

| | Without | With |
| --- | --- | --- |
| `gx-frontend` CPU a frame, unpaced (ms) | 7.4, 9.2, 7.8 | 4.9, 6.4, 6.3 |
| The same, divided by the CPU time of the guest thread | 0.43, 0.44, 0.45 | 0.33, 0.36, 0.35 |
| Wait of the guest for the front end, paced (ms) | 1.24, 1.15 | 0.33, 0.27 |

The times of whole frames varied too much there to give a gain.

**Step 3.** The renderer keeps the keys of all programs that it has built, and builds them again at
the next start. So a player meets a new program once. The time to build the 167 programs of a long
play-through:

| | 4 runs |
| --- | --- |
| New to the driver | 2.04, 2.01, 2.01, 2.00 s (12 ms a program) |
| In the driver's own cache | 0.08, 0.07, 0.07, 0.07 s |

With other sessions on the PC, one start with a full driver cache took 21 s, so the build time can
be much longer on a busy PC. gcn-recomp can already embed a list of keys (`SHADER_KEYS`), but it
uses the list only if the driver stores program binaries. The desktop loader stops at OpenGL 3.3
and leaves these functions out. `gl_load.cpp` already loads `glBufferStorage` by hand, and the
binaries can use the same way. A key describes a pixel state and holds no data of the disc. The
owner must agree before a key list goes into the public repository.

**Step 4.** #253 adds Developer > Tools > Frame queue (`graphics.frame_queue`). gcn-recomp's
`docs/diagnostics.md` ("Input latency") describes the options `Driver` (the default), `Wait` and
`Direct` (the flip model). A third option, `Skip`, left out one present after a swap that blocked. It
did not empty the queue, so #253 does not keep it.

The likely cause: the NVIDIA driver of the test PC has a global frame limit of 117 frames a second. The game
makes 120, so the frames wait in each queue on the way. With `Direct`, no frame waits after the swap,
but the wait before it stays. So most of the wait is in the port's own queues, and a flip model does
not remove it. I did not turn the limit off, because it is a setting of the owner. So a run without
the limit is not measured.

Time from the end of a frame until the GPU is through with its swap. Hidden window, 3840x2160, frame
rate 120, draw distance 8x, quiet window, 3 runs of each. Mean of the runs, with the range. The
build is from before the new adaptive rule of #195 (#258), so the numbers with Adaptive on are for
the older rule:

| Scene | Driver | Wait | Skip | Direct |
| --- | --- | --- | --- | --- |
| Mission 7, light part (frames 13,000 to 14,290) | 37.3 ms (36.7 to 38.0) | 13.0 ms (12.8 to 13.1) | 34.6 ms (32.1 to 35.9) | 29.3 ms (28.9 to 29.6) |
| Mission 7, heavy part on foot (14,400 to 15,120) | 12.5 ms (11.6 to 13.0) | 8.9 ms (8.6 to 9.4) | 9.6 ms (8.4 to 10.2) | 8.5 ms (7.1 to 9.8) |
| The same, Adaptive draw distance on | 30.7 ms (28.6 to 31.9) | 9.5 ms (9.4 to 9.7) | | |
| Versus, 4 views (20,400 to 21,600), 2 runs | 8.1 ms (8.0 to 8.1) | 8.1 ms (8.0 to 8.1) | 8.0 ms (7.8 to 8.2) | 6.9 ms (6.3 to 7.6) |

For `Direct`, add the time until the display takes the frame. The log gives 6 to 8 ms more in the
light part and 13 ms more in the others.

What `Wait` does to the frame rate (frames a second; p99 of the frame time; mean frame time of the
slowest 0.25 s):

| Scene | Driver | Wait |
| --- | --- | --- |
| Mission 7, light part | 116.5; 16.0 ms; 11.1 ms | 116.7; 13.4 ms; 9.3 ms |
| Mission 7, heavy part | 71.3 (63.3 to 75.4); 22.1 ms; 18.7 ms | 74.5 (70.3 to 77.1); 20.8 ms; 18.3 ms |
| The same, Adaptive on | 116.3 (115.6 to 116.8); 14.0 ms; 10.5 ms | 114.5 (114.1 to 115.2); 13.4 ms; 10.9 ms |
| Versus, 4 views, 2 runs | 66.9 (65.4 to 68.4); 21.4 ms; 18.6 ms | 68.0 (67.8 to 68.3); 21.4 ms; 18.7 ms |

- `Wait` costs 1.8 frames a second in the heavy part with Adaptive on (the older rule). The ranges do
  not overlap.
- Without Adaptive, no cost shows. But the runs of the heavy part vary by 12 frames a second, so a
  cost of less than about 10 % can stay hidden there.
- `Skip` left out 14 to 18 frames in about 11 s. The limit needs about 3 each second.
- The second versus run of each option is left out: other programs used up to 16 CPU threads.
- The game's own pictures are the same with each option.

**Step 9.** The cost of a second backend:

- `render_gl.cpp` has 6,206 lines and 599 OpenGL calls.
- The overlay, the recorder and the main loop use OpenGL too.
- The shader generator (878 lines) writes GLSL.
- The headsets need OpenGL ES, so the OpenGL renderer stays. Each later change to the renderer must
  then be made and tested twice.
- Each picture must stay the same: internal resolution, depth reads, copies, HUD scale, texture
  packs.

Look at step 9 again if one of these is true:

- Players with an AMD or Intel GPU send a log in which the render thread is the slowest thread.
- The guest thread becomes faster than about 5 ms a frame in scene A. That is the time of the render
  thread and the driver thread together.

The largest part that is left is the second pass on the guest thread (65 %). #195 and #219 work on
it.

## What was not measured

- AMD and Intel drivers. Their OpenGL drivers can cost more CPU time than the NVIDIA driver.
- A real PC with a slow CPU. The 4-thread runs above only limit the number of threads.
- A real Vulkan or D3D12 renderer. `--headless` gives a limit, not a result.
- Input lag from the click to the screen.
- The options of step 4 in a visible window, and without the driver's frame limit.
- The Linux build and the headset builds.
- The 3D (eye) renderer.
- Other scenes.

## The prototypes

The branch `backend-study-222` of the gcn-recomp fork has two switches that exist only for these
measurements. They are off by default, and the submodule pin of this repository does not use them.

- `GCN_SHADER_SALT=<number>`: makes the source of each program new to the driver, so that its disk
  cache cannot answer.
- `GCN_TEX_PALMEMO=1`: step 2, before #251.
