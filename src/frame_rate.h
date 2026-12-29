// The frame rate (issues #12, #59; frame_rate.cpp, docs/dev/frame-rate.md).
#pragma once
#include <cstdint>

namespace frame_rate {

// The frames a second the game is meant to run at now: its own rate (60 in flight, 30 on
// foot) times the multiple the setting runs it at, so 120 in a mission at the 120 setting.
// 0 until the game first sets its rate, at boot. Guest thread.
uint32_t target();
// The frames a second in the game's own variable, which its time step follows: 30, 60 or 120. 60
// where it holds nothing usable. Any thread (input filters run on the host's).
float shown();

}  // namespace frame_rate
