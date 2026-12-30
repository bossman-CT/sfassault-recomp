// Mouse aiming in every mode, and with every controller setting on foot and in the Landmaster
// (issues #118 and #297). See mouse_aim.cpp.
#pragma once
#include "game_mode.h"
#include "hw/pad.h"
#include "vehicle_aim.h"

namespace mouse_aim {

// Whether Controls > On foot > Mouse > Mouse aiming is on.
bool foot_mouse();
// Whether the mouse is set to aim in mode `m`, with every controller setting.
bool wanted(game_mode::Mode m);

// Whether port `port` asks the game to play as Dual Stick for `player` in mode `m`: for the mouse, and
// online also for the player's own Modern controls (issue #303).
bool asks(int port, int player, game_mode::Mode m);

// What the mouse does on port `port` now, in mode `m` with controller setting `c`: `flipped` says
// that the port turns the stick that aims upside down after this.
vehicle_aim::Mouse now(int port, int player, game_mode::Mode m, game_mode::Controls c, bool flipped);

// Port `port`'s pad: asks the game to play as Dual Stick for `player`, in mode `m`, while asks() says
// so, and to go back to the profile's own setting when it does not. Call it at each update.
void ask(int port, PadState& p, int player, game_mode::Mode m);

}  // namespace mouse_aim
