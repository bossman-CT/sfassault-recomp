// Netplay (#36): what both players must share in this game beyond what gcn-recomp checks.
//
// gcn-recomp's handshake compares the build, the disc, the system fonts, the settings the
// guest reads (AffectsGuest) and its own guest-affecting variables. This game's hooks also
// read host state that reaches guest memory without being such a setting:
//
// - The aspect ratio. The wide culling (wide_cull.cpp) and the second pass that draws what it
//   keeps (second_pass.cpp) run guest code for a wide picture, so a 4:3 player and a 16:9
//   player part (#115). Until #115 is fixed, both players need the same aspect ratio.
// - SFASSAULT_WIDE_CULL, which turns that off, and the frame-rate overrides SFASSAULT_FPS,
//   SFASSAULT_FPS_AT and SFASSAULT_FPS_MULT (frame_rate.cpp).
//
// The checks run in the handshake and again with every state hash, so a change of aspect
// ratio during a match stops it with a message rather than a desync.
#include "netplay.h"
#include "gx/render_gl.h"
#include <cstdio>
#include <cstdlib>
#include <string>

namespace {

std::string env(const char* name) {
    const char* e = getenv(name);
    return e ? e : "";
}

struct Checks {
    Checks() {
        netplay::add_check("aspect ratio", [] {
            char buf[32];
            snprintf(buf, sizeof buf, "%.4f", gx::render_aspect());
            return std::string(buf);
        });
        netplay::add_check("SFASSAULT_WIDE_CULL", [] { return env("SFASSAULT_WIDE_CULL"); });
        netplay::add_check("SFASSAULT_FPS", [] { return env("SFASSAULT_FPS"); });
        netplay::add_check("SFASSAULT_FPS_AT", [] { return env("SFASSAULT_FPS_AT"); });
        netplay::add_check("SFASSAULT_FPS_MULT", [] { return env("SFASSAULT_FPS_MULT"); });
    }
} s_checks;

}  // namespace
