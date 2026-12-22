// The token at the end of each frame (issue #195).
//
// The game sends one draw-sync token a frame, at the end of the queue walk (fn_801751BC). Its token
// callback (fn_80175920) reads the clock for the time the GPU took, and runs the depth reads of the
// lens flares, which have a wait of their own (gcn-recomp, GXPeekZ). Nothing is reused because of
// the token: before the next frame's walk the game waits for a draw-done (fn_80157F44, called from
// fn_801759C0), and in between it works on the next frame while the GPU draws. So the read of the
// token need not wait for the front end to decode the whole frame, which took 1.7 to 2.7 ms of each
// frame on Corneria at draw distance 8x.
#include "gx/gx.h"

namespace {
struct DrawSync {
    DrawSync() { gx::set_draw_sync_wait(false); }
} s_draw_sync;
}  // namespace
