// Mouse aiming in the Arwing and the Landmaster, and the gyro for each mode (issue #118): see
// vehicle_aim.cpp.
#pragma once
#include "game_mode.h"
#include "hw/pad.h"

namespace vehicle_aim {

// Port `port`'s pad, in mode `m` with controller setting `c`: adds the mouse (port 1, in the
// Arwing and the Landmaster, where turned on) and the gyro (where a mode's Gyro is not "From
// Controls > Controller") to the stick that mode aims with. `modern_gyro` says that Aiming =
// Modern on foot already reads the gyro, so the on-foot setting leaves it alone. Returns what it
// wants from input_ports (input_ports::Want bits), for the caller to ask for with its own.
unsigned apply(int port, PadState& p, game_mode::Mode m, game_mode::Controls c, bool modern_gyro);

// Degrees the view turns on foot for a degree the controller turns, with Controls > On foot's
// Gyro at On: for the free camera (free_aim.cpp), which has no use for the stick. 0 otherwise.
float foot_gyro_turn();

}  // namespace vehicle_aim
