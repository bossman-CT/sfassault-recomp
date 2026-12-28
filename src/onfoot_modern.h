// The Modern on-foot scheme (issue #48): see onfoot_modern.cpp.
#pragma once
#include "hw/pad.h"

namespace onfoot_modern {

// Whether Controls > On foot > Aiming is Modern.
bool enabled();
// Port `port`'s pad: with Modern on and `active` (its player on foot, with the Dual Stick
// controller setting), the C-stick rebuilt from the controller's right stick and its gyro, up on
// them being up on the C-stick. Otherwise it forgets what was pending. Returns what it wants from
// input_ports (input_ports::Want bits: the gyro), for the caller to ask for together with what
// other schemes want. The mouse is vehicle_aim.cpp's, with either scheme.
unsigned apply(int port, PadState& p, bool active);
// Degrees the view turns for a degree the controller turns, with Aiming = Modern and its Gyro
// aiming on: for the free camera (free_aim.cpp). 0 otherwise.
float gyro_turn();

}  // namespace onfoot_modern
