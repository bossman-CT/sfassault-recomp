// Bank left and bank right on two buttons in the Arwing (issue #294). See arwing_bank.cpp.
#pragma once
#include "hw/pad.h"

namespace arwing_bank {

// How far a bank button is pressed: 0 to 1 for a trigger, 0 or 1 for a button. Only a trigger has
// the click at the end of its travel, which rolls.
struct Press {
    float depth = 0.0f;
    bool click = false;
};

// Puts the bank of the two buttons on the port's pad, for the game to read. Call it at every
// update while the player flies the Arwing with a bank button in force, and reset() otherwise.
void apply(int port, PadState& p, const Press& left, const Press& right);
void reset(int port);

}  // namespace arwing_bank
