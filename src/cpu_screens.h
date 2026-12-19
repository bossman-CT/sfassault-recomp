// Versus: the CPU players' screens (issue #188, cpu_screens.cpp).
#pragma once

namespace cpu_screens {

// How many times wider than the game's own view player 1's scene is shown now: 2 while a
// 2-player match against a CPU shows only player 1's half view across the frame, else 1.
// The widescreen culling (wide_cull.cpp) widens its planes by it too. Any thread.
float widen();

}  // namespace cpu_screens
