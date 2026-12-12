// On foot: a free camera and free aim (issue #117, free_aim.cpp, docs/dev/free-aim.md).
#pragma once

namespace free_aim {

// Whether Controls > On foot > Camera is Free this guest frame (the latched value).
bool camera_free();

// Turns port `port`'s free camera by `yaw_deg` (left positive) and `pitch_deg` (up positive),
// in degrees, at the next game update. Host side, any thread: the right stick and the mouse
// come in here, and another source (gyro aiming, #40) can too. The turn reaches the game
// through input_pose(), so replays stay exact. Does nothing while the camera is not free.
void add_turn(int port, float yaw_deg, float pitch_deg);

}  // namespace free_aim
