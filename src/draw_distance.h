// Draw distance (draw_distance.cpp): what the other users of the second pass need from it.
#pragma once

namespace draw_distance {

// In the second pass: the game's own pass drew the model the object's callback is drawing now
// at full strength (its share of the range, asked of fn_80068C7C, said so). Only an object
// that wide culling marked draws such a model in the second pass, and then only its joints in
// the strips widescreen adds.
bool game_drew_model();

}  // namespace draw_distance
