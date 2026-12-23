// Versus: one player's view on the whole screen, against CPU players (issue #188) and online
// (issue #276). cpu_screens.cpp.
#pragma once

namespace cpu_screens {

// How many times wider than the game's own view the player's scene is shown now: 2 while a
// 2-player match shows only that player's half view across the frame, else 1.
// The widescreen culling (wide_cull.cpp) widens its planes by it too. Any thread.
float widen();

// The game is drawing a view of the split screen that is not shown now: another
// player's view while only one is shown (issue #204). The renderer leaves its draws
// out, so the port's extra drawing for it (the second pass: draw distance, widescreen
// culling) is of no use, and costs as much as for the shown view. Guest thread.
bool view_hidden();

// The player (0 to 3) whose view of the split screen alone is shown now, or -1 while all are.
// Any thread, for the picture.
int shown_player();

}  // namespace cpu_screens
