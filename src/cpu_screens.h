// Versus: the CPU players' screens (issue #188, cpu_screens.cpp).
#pragma once

namespace cpu_screens {

// How many times wider than the game's own view player 1's scene is shown now: 2 while a
// 2-player match against a CPU shows only player 1's half view across the frame, else 1.
// The widescreen culling (wide_cull.cpp) widens its planes by it too. Any thread.
float widen();

// The game is drawing a view of the split screen that is not shown now: one of the CPU
// players' views while only player 1's is shown (issue #204). The renderer leaves its draws
// out, so the port's extra drawing for it (the second pass: draw distance, widescreen
// culling) is of no use, and costs as much as for the shown view. Guest thread.
bool view_hidden();

// Only player 1's view of the split screen is shown now. The render thread, for the picture.
bool solo();

}  // namespace cpu_screens
