// The second pass: drawing more than the game does at no cost to its timing.
//
// A feature that wants objects drawn that the game leaves out (beyond its draw distance,
// outside its 4:3 view) must not make the game's own pass do the extra work: that costs guest
// time, and it leaves memory the game reads later, so the game would run differently from the
// console and replays would part from their recordings. Instead the game's own pass runs as on
// the console, and the feature marks the objects it wants more of. When the game's list of
// objects is done (fn_8003CA20), their draw callbacks run again, off the guest's clock and
// under a write journal, and their draws are linked and run with the game's own. The feature's
// hooks then see running() and draw only what the game's pass didn't.
//
// See docs/dev/second-pass.md, and draw_distance.cpp for a user.
#pragma once
#include <cstdint>
#include <cstdio>

namespace second_pass {

// The features that use the pass, one bit each, so that each can tell in the pass which of them
// asked for the object being drawn.
enum Feature : unsigned { kDrawDistance = 1, kWideCull = 2 };
// In the game's own pass, from code under an object's draw callback: draw that object again in
// the second pass, for `feature`. Marking it twice draws it once, for every feature that marked
// it. Does nothing outside a callback.
void mark(Feature feature);
// In the game's own pass: `feature` marked the object being drawn already, in this list.
bool marked(Feature feature);
// In the second pass, the features that marked the object being drawn; 0 outside the pass.
unsigned marks();
// The object whose draw callback is running, in either pass; 0 outside one.
uint32_t current_object();
// The second pass is drawing: the feature's hooks decide what more is drawn.
bool running();
// 4 KB of host memory past the console's RAM for other code (the versus bots' rays), 0 if there is
// none. gcn-recomp's mem_host_block gives the same block to every caller, and the pass's room is at
// its start: the renderer may still read that room while the game runs its next frame.
uint32_t host_page();
// Whether this frame's display-list buffer still has room for more: extra drawing must stop
// short of what the game's own may need.
bool room_for_more();
// SFASSAULT_SECOND_PASS_LOG=1: the pass prints its counts every 600 frames.
bool logging();
// SFASSAULT_DRAW_TRACE: the trace file while a traced frame runs, else null. A feature may add
// its own lines; the game's own pass must write the same ones at every setting.
FILE* trace();

// SFASSAULT_PASS_TIMES=1: host time spent in the pass's parts, printed per guest frame every 120
// frames, for finding where the extra drawing's cost goes (docs/dev/second-pass.md).
enum Timer : int { kTimePass, kTimeJournalBegin, kTimeJournalEnd, kTimeCallbacks, kTimeFlush2, kTimeWalk, kTimeShadow, kTimeShare, kTimeHeld, kTimeWait, kTimeBots, kTimeHidden, kTimeShown, kTimerCount };
bool timing();
uint64_t now_ns();
void time_add(Timer t, uint64_t ns);
struct Timed {
    Timer t;
    uint64_t t0;
    explicit Timed(Timer which) : t(which), t0(timing() ? now_ns() : 0) {}
    ~Timed() {
        if (t0) time_add(t, now_ns() - t0);
    }
};

}  // namespace second_pass
