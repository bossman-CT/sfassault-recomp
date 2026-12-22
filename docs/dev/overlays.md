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
