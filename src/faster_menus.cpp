// Faster menus (issue #41): Game > Quality of life > Faster menus, off by default.
//
// The front end's menu task (m2.rel, module 6; update at +0x11B9C in the module's code)
// keeps the screen it shows in the byte at +0x50 (docs/dev/exit-to-desktop.md). Three of its
// states are transitions the player only waits for:
//
// - 0x5A: the title coming in, about 106 frames after boot and 38 on a return to it
// - 0x5C: the main menu coming in, about 29 frames
// - 0x5E: the main menu going out to the screen behind it, about 30 frames
//
// Their length is not a timer the game reads: the first two end when an animation object
// reaches its last frame, and that object steps once a frame whatever the time step. So
// this does not touch the game. While the menu task is in one of these states the clock
// runs twice as fast (clock_set_scale), and the same game frames pass in half the time.
// The guest sees the same virtual time, the same inputs on the same frames and the same
// state at the end of each frame, so a replay is exact and nothing is logged: the setting
// is the host's alone.
//
// The states that wait for the player (0x5B the title, 0x5D the main menu, and the screens
// behind them) run at the normal speed, so the cursor, a held direction's repeat and the
// attract timer are as before.
#include "mmu.h"
#include "runtime.h"
#include "settings.h"

#include <cstdint>

namespace {

auto& s_faster = settings::toggle("game.faster_menus", "Game/Quality of life", "Faster menus")
                     .help("The title and the main menu slide in and out twice as fast. The game waits "
                           "for you the same as before: only the moving parts are quicker, and nothing "
                           "the game does is changed.");

constexpr double kSpeed = 2.0;

bool is_object(uint32_t a) { return a >= 0x80000000u && a < 0x81800000u && (a & 3) == 0; }

uint32_t peek(uint32_t a) {
    uint32_t v = 0;
    return vm_peek32(a, &v) ? v : 0;
}

// The menu task's state byte, or -1 when there is no menu task (outside the front end).
int menu_state() {
    constexpr uint32_t kModules = 0x800030C8, kTasks = 0x802B2900;
    constexpr uint32_t kMenusModule = 6, kMenuUpdate = 0x11B9C, kObjUpdate = 0x20;
    uint32_t m = peek(kModules), code = 0;
    for (int n = 0; m && n < 64 && !code; n++, m = peek(m + 4))
        if (peek(m) == kMenusModule) code = peek(peek(m + 0x10) + 8) & ~1u;  // section 1
    if (!code) return -1;
    uint32_t t = peek(kTasks);
    for (int n = 0; is_object(t) && n < 512; n++, t = peek(t + 0x18))
        if (peek(t + kObjUpdate) == code + kMenuUpdate) return (int)(peek(t + 0x50) >> 24);
    return -1;
}

bool transition() {
    switch (menu_state()) {
    case 0x5A:
    case 0x5C:
    case 0x5E: return true;
    default: return false;
    }
}

bool g_boosted;       // the clock is at kSpeed because of this file
double g_base_scale;  // what it was before

// At each guest frame boundary: speed the clock up for a transition, put it back after.
void on_frame(uint32_t) {
    const bool want = s_faster.get() && clock_is_virtual() && transition();
    if (want && !g_boosted) {
        const double now = clock_scale();
        if (now <= 0.0) return;  // already unpaced (a fast replay): nothing to add
        g_base_scale = now;
        g_boosted = true;
        clock_set_scale(now * kSpeed);
    } else if (!want && g_boosted) {
        g_boosted = false;
        clock_set_scale(g_base_scale);
    }
}

struct Init {
    Init() { settings::on_guest_frame(on_frame); }
} s_init;

}  // namespace
