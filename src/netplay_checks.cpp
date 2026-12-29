// Netplay (#36): what both players must share in this game beyond what gcn-recomp checks.
//
// gcn-recomp's handshake compares the build, the disc, the system fonts, the settings the
// guest reads (AffectsGuest) and its own guest-affecting variables. This game's hooks also
// read host state that reaches guest memory without being such a setting:
//
// - The frame-rate overrides SFASSAULT_FPS, SFASSAULT_FPS_AT, SFASSAULT_FPS_MULT and
//   SFASSAULT_FPS_MULT_FROM (frame_rate.cpp).
// - SFASSAULT_WIDE_CULL, which turns off the wide culling (wide_cull.cpp).
// - SFASSAULT_DRAW_DISTANCE and SFASSAULT_DRAW_DISTANCE_FROM, which win over the draw distance that the
//   host sends, and SFASSAULT_SEEN_SIZE, which changes the ranges (draw_distance.cpp).
// - Of gcn-recomp's own, GCN_GX_TOKEN_LAG, which changes the draw-sync token that the game reads, and
//   GCN_RESET_AFTER, which resets the console.
//
// A new variable that changes the game belongs here, or a session must ignore it. These do nothing in a
// session: the controller setting of SFASSAULT_TEST_CONTROLS (mouse_aim.cpp), SFASSAULT_UNLOCK,
// SFASSAULT_STORY_CHARACTER, the bots' variables and SFASSAULT_FREECAM_CTRL. What changes only this PC's
// pad (SFASSAULT_GYRO_TEST, SFASSAULT_HALF_TRIGGERS, SFASSAULT_PRESET) reaches both games with the pad.
//
// The aspect ratio is not here. The wide culling and the second pass that draws what it keeps
// (second_pass.cpp) run guest code for a wide picture, but the second pass takes back all that
// it wrote (#115), and a session has no depth reads (neutral_host): a 4:3 player and a 16:9
// player stay in sync (docs/dev/netplay.md has the runs).
#include "netplay.h"
#include <cstdlib>
#include <string>

namespace {

std::string env(const char* name) {
    const char* e = getenv(name);
    return e ? e : "";
}

#define CHECK_VARIABLE(name) netplay::add_check(name, [] { return env(name); })

struct Checks {
    Checks() {
        CHECK_VARIABLE("SFASSAULT_WIDE_CULL");
        CHECK_VARIABLE("SFASSAULT_FPS");
        CHECK_VARIABLE("SFASSAULT_FPS_AT");
        CHECK_VARIABLE("SFASSAULT_FPS_MULT");
        CHECK_VARIABLE("SFASSAULT_FPS_MULT_FROM");
        CHECK_VARIABLE("SFASSAULT_DRAW_DISTANCE");
        CHECK_VARIABLE("SFASSAULT_DRAW_DISTANCE_FROM");
        CHECK_VARIABLE("SFASSAULT_SEEN_SIZE");
        CHECK_VARIABLE("GCN_GX_TOKEN_LAG");
        CHECK_VARIABLE("GCN_RESET_AFTER");
    }
} s_checks;

}  // namespace
