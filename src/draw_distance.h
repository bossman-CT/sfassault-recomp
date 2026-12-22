// Draw distance (draw_distance.cpp): what the other users of the second pass need from it.
#pragma once
#include <cstdint>

namespace draw_distance {

// In the second pass: the game's own pass drew the model the object's callback is drawing now
// at full strength (its share of the range, asked of fn_80068C7C, said so). Only an object
// that wide culling marked draws such a model in the second pass, and then only its joints in
// the strips widescreen adds.
bool game_drew_model();

// After each callback of the second pass: the object, the display-list room its drawing took
// and its host time. Adaptive draw distance sums them for the actors (the ships) to tell whether
// cutting the ships could help a late frame.
void drawn_in_pass(uint32_t object, uint32_t bytes, uint64_t ns);

// A part of the extra drawing is done (the pass, the second flush, a stretch of the walk): its host
// time. With the callbacks' it tells adaptive draw distance what drawing an object more costs.
void pass_done(uint64_t ns);
// Of that, what the guest thread waited for the pass's worker threads: it has no CPU time there.
void pass_waited(uint64_t ns);

}  // namespace draw_distance
