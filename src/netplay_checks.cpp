// Netplay (#36): what both players must share in this game beyond what gcn-recomp checks.
//
// gcn-recomp's handshake compares the build, the disc, the system fonts, the settings the
// guest reads (AffectsGuest) and its own guest-affecting variables. This game's hooks also
// read host state that reaches guest memory without being such a setting:
//
// - The frame-rate overrides SFASSAULT_FPS, SFASSAULT_FPS_AT and SFASSAULT_FPS_MULT
//   (frame_rate.cpp).
// - SFASSAULT_WIDE_CULL, which turns off the wide culling (wide_cull.cpp).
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

struct Checks {
    Checks() {
        netplay::add_check("SFASSAULT_WIDE_CULL", [] { return env("SFASSAULT_WIDE_CULL"); });
        netplay::add_check("SFASSAULT_FPS", [] { return env("SFASSAULT_FPS"); });
        netplay::add_check("SFASSAULT_FPS_AT", [] { return env("SFASSAULT_FPS_AT"); });
        netplay::add_check("SFASSAULT_FPS_MULT", [] { return env("SFASSAULT_FPS_MULT"); });
    }
} s_checks;

}  // namespace
