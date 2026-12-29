// Controls > Aiming (issues #40, #48, #78): flip Y on foot (and riding an Arwing's wing, which aims
// the same way), in the Arwing, in the Landmaster.
//
// Invert Y for each vehicle is the game's own setting, kept with each player profile on the
// memory card and reachable only from the title screen's Options. These switches flip the
// aiming stick's up and down on top of it, one for each mode (game_mode.h), so the player can
// change it at any time, mid-mission or paused, and the game's own setting stays as it is.
// All are off by default: the game plays as the original.
//
// The stick that aims on foot depends on the profile's controller setting: the C-stick in Dual
// Stick, the control stick in R Button Run, and the control stick while R is held in Single
// Stick (the stick alone walks there). In the Arwing it is the control stick in all three.
// The Landmaster's controller details show the same sticks aiming as on foot.
//
// The flip is applied to the pad on its way to the game (input_ports::add_filter) and read
// afresh every update, so it takes effect at once. The input log records the flipped pad, so
// a replay plays back what the game saw whatever the switches say now.
//
// On foot with Dual Stick, Controls > On foot > Aiming = Modern (onfoot_modern.cpp) rebuilds the
// C-stick before the flip. The mouse and each mode's own gyro (vehicle_aim.cpp) add to the stick
// that aims before the flip too, so each switch below flips the stick and the gyro together for its
// mode, and in the Arwing the mouse. On foot and in the Landmaster the mouse has its own direction,
// whatever the flip and the game's Invert Y say (mouse_aim.cpp, issue #297).
//
// SFASSAULT_MODELOG=1 prints each player's mode and controller setting, and whether its aiming
// wants the mouse and the gyro, as they change, with the submitted frame.
#include "free_aim.h"
#include "game_mode.h"
#include "gx/render.h"
#include "input_ports.h"
#include "menu.h"
#include "mouse_aim.h"
#include "onfoot_modern.h"
#include "settings.h"
#include "vehicle_aim.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace {

using game_mode::Controls;
using game_mode::Mode;

const char* const kPath = "Controls/Aiming";

auto& s_flip_onfoot =
    settings::toggle("controls.onfoot.flip_y", kPath, "Flip aim up/down on foot", false)
        .help("Flips up and down for aiming on foot, and for the gun on an Arwing's wing, on top of the game's own Invert Y Axis for the pilot. With "
              "the game's default (YES: up looks down), turning this on makes up look up. Flips the C-stick in "
              "Dual Stick, the control stick in R Button Run, and the control stick while R is held in Single "
              "Stick. It flips the gyro on foot too, not the mouse: the mouse has its own switch (Controls > On foot > "
              "Mouse). With Camera = Free the camera's own inverts apply instead (Controls > On foot).");
auto& s_flip_arwing =
    settings::toggle("controls.arwing.flip_y", kPath, "Flip up/down in the Arwing", false)
        .help("Flips the flight stick's up and down, on top of the game's own Invert Y Axis for the Arwing. With "
              "the game's default (YES), turning this on makes up climb. It flips the mouse and the gyro in the "
              "Arwing too (Controls > Arwing).");
auto& s_flip_landmaster =
    settings::toggle("controls.landmaster.flip_y", kPath, "Flip aim up/down in the Landmaster", false)
        .help("Flips up and down for aiming in the Landmaster, on top of the game's own Invert Y Axis for it. "
              "The same sticks aim there as on foot: the C-stick in Dual Stick, the control stick in R Button Run, "
              "the control stick while R is held in Single Stick. It flips the gyro in the Landmaster too, not the "
              "mouse: the mouse has its own switch (Controls > Landmaster > Aiming).");

const bool g_note = (menu::note(kPath,
                                "The game's own Invert Y is one setting per player: Options > User Settings > "
                                "your player > Controller Setting, then A (Invert Y Axis Arwing, LandMaster and "
                                "Pilot, YES unless changed; Guest keeps the defaults). The switches above flip "
                                "it from here, any time."),
                     menu::note(kPath,
                                "The same screen picks how you play on foot: Single Stick (move and turn with the "
                                "control stick, aim with R), Dual Stick (move with the control stick, aim with the "
                                "C-stick) or R Button Run (aim with the control stick, run with R)."),
                     true);

const bool g_modelog = getenv("SFASSAULT_MODELOG") != nullptr;
Mode g_last[4];
Controls g_last_controls[4];

uint8_t flip(uint8_t v) { return (uint8_t)(v ? 256 - v : 255); }  // about the centre, 0x80

// Flips whichever stick aims for `c` on foot (and, it is taken, in the Landmaster).
void flip_aim(PadState& p, Controls c) {
    switch (c) {
    case Controls::RButtonRun: p.stick_y = flip(p.stick_y); break;
    case Controls::SingleStick:
        if (p.buttons & PAD_R) p.stick_y = flip(p.stick_y);
        break;
    default: p.cstick_y = flip(p.cstick_y); break;  // Dual Stick, and an unreadable setting
    }
}

// SFASSAULT_GYRO_TEST=<x>,<y>,<frame>,<frames>[;...]: while a filter wants port 1's gyro, it reads
// that many degrees a second (right and up positive) from the submitted frame on, for tests with
// no controller. Several movements, with ; between them, each have their own frames.
struct GyroTest {
    float x = 0, y = 0;
    unsigned from = 0, frames = 0;
};
const std::vector<GyroTest> g_gyro_tests = [] {
    std::vector<GyroTest> v;
    for (const char* e = getenv("SFASSAULT_GYRO_TEST"); e && *e;) {
        GyroTest t;
        if (sscanf(e, "%f,%f,%u,%u", &t.x, &t.y, &t.from, &t.frames) == 4) v.push_back(t);
        const char* next = strchr(e, ';');
        e = next ? next + 1 : nullptr;
    }
    return v;
}();

void aim(int port, PadState& p) {
    if (!g_gyro_tests.empty() && port == 0 && (input_ports::wanted(0) & input_ports::WantGyro)) {
        const unsigned frame = (unsigned)gx::g_frames_submitted.load();
        for (const GyroTest& t : g_gyro_tests) {
            if (frame - t.from >= t.frames) continue;
            input_ports::Raw r;
            input_ports::raw(0, r);
            r.gyro = true;
            r.gx = t.x;
            r.gy = t.y;
            input_ports::set_raw(0, r);
        }
    }
    const int player = game_mode::player_of_port(port);
    const Mode m = game_mode::of_player(player);
    if (g_modelog) {
        const Controls c = game_mode::controls_of(player);
        if (m != g_last[port] || c != g_last_controls[port])
            fprintf(stderr, "[sfassault] player %d: %s, %s (frame %u)\n", player + 1, game_mode::name(m), game_mode::name(c),
                    (unsigned)gx::g_frames_submitted.load());
        g_last[port] = m;
        g_last_controls[port] = c;
    }
    // Modern (onfoot_modern.cpp) rebuilds the C-stick first, up on the right stick being up on
    // the C-stick, so the flip below means the same with either scheme.
    const Controls c = m == Mode::OnFoot || m == Mode::Landmaster || m == Mode::OnWing ? game_mode::controls_of(player)
                                                                                         : Controls::Unknown;
    unsigned want = onfoot_modern::apply(port, p, m == Mode::OnFoot && c == Controls::DualStick);
    // The mouse and each mode's gyro (vehicle_aim.cpp), onto the stick that aims, before the flip,
    // so that the flip turns the gyro too (mouse_aim.cpp allows for it). Then what both want, asked
    // for once (free_aim::apply adds its mouse afterwards).
    const bool flipped = m == Mode::Landmaster ? s_flip_landmaster : s_flip_onfoot;
    want |= vehicle_aim::apply(port, p, m, c, (want & input_ports::WantGyro) != 0,
                               mouse_aim::now(port, player, m, c, flipped));
    input_ports::want(port, want);
    if (!p.connected) return;
    switch (m) {
    case Mode::OnFoot:
    case Mode::OnWing:  // aims as on foot, so the same switch
        if (s_flip_onfoot) flip_aim(p, c);
        break;
    case Mode::Landmaster:
        if (s_flip_landmaster) flip_aim(p, c);
        break;
    case Mode::Arwing:
        if (s_flip_arwing) p.stick_y = flip(p.stick_y);
        break;
    default: break;
    }
    // Last, since it stands for no stick and no button: the game plays as Dual Stick for the mouse.
    mouse_aim::ask(port, p, player, m);
}

void filter(int port, PadState& p) {
    if (port < 0 || port > 3) return;
    const uint8_t cx = p.cstick_x, cy = p.cstick_y;
    aim(port, p);
    free_aim::apply(port, p, cx, cy);  // last: with Camera = Free it takes the C-stick
    static unsigned s_wanted[4];
    const unsigned w = input_ports::wanted(port);
    if (g_modelog && w != s_wanted[port])
        fprintf(stderr, "[sfassault] player %d wants:%s%s (frame %u)\n", port + 1, w & input_ports::WantMouse ? " mouse" : "",
                w & input_ports::WantGyro ? " gyro" : "", (unsigned)gx::g_frames_submitted.load());
    s_wanted[port] = w;
}

const bool g_added = (input_ports::add_filter(filter), true);

}  // namespace
