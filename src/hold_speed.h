// Down from 120 when the PC cannot hold it (issue #312; hold_speed.cpp, docs/dev/frame-rate.md).
#pragma once

namespace hold_speed {

// The most frames a second that the 120 setting may run the game at now: 120, 60 while the match or
// mission is held at 60, or 0 for the game's own rate. Latched at the frame boundary and in the input
// log, so a replay has the same. Guest thread.
int top_fps();

}  // namespace hold_speed
