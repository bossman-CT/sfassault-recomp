// Mouse aiming in every mode (issues #118 and #297), and the gyro for each mode (issue #118).
//
// The mouse's settings are in mouse_aim.cpp, which says whether the mouse aims now, how much a count
// is worth and which way is up. Controls > Arwing, Controls > Landmaster > Aiming and Controls > On foot: Gyro, which is
// "From Controls > Controller" by default (the generic gyro of input_ports, the same in every
// mode), or Off, or On (onto the stick that the mode aims with), and Gyro speed.
//
// The mouse. The Arwing flies with the control stick and the Landmaster aims with the C-stick
// (Dual Stick), as the pilot does on foot. In each, the stick sets a rate: how fast the ship turns,
// climbs or moves on the screen, how fast the hull turns and the turret pitches, and how fast the
// pilot's aim turns. The game steps these rates by its
// time step, so a deflection gives the same rate a second at 30, 60 and 120 frames a second
// (docs/dev/frame-rate.md). Here each count of mouse movement is owed as an amount of "full
// stick for a time". At each input poll, what the deflection
// given at the last poll gave since then (its share of the game's top rate times the real time
// between the polls) is taken off. The new deflection then gives what is still owed over about
// kSpread seconds. So a mouse movement turns the vehicle by an amount that goes by the counts
// alone: the same at every frame rate, and not by the number of polls. The time is the guest's
// clock (now_ticks), which keeps to real time in play, so that a test that runs faster than real
// time sees the same as a player.
//
// No added lag: the counts of a poll go into the pad that the same poll hands to the game.
//
// The gyro, with a mode's Gyro at On: the controller's turn rate (input_ports::Raw, after the
// port's gyro dead zone, smoothing, hold button and inversion) as a share of the stick's full
// rate (all the way at 100 degrees a second, times the mode's Gyro speed), owed for the time
// since the last poll in the same way as the mouse. So a slow turn of the controller that the
// game's dead zone would drop is given as short pushes at the game's slowest rate. At Off or On,
// the port's generic gyro adds to no stick in that mode (input_ports::WantGyro takes it).
//
// Up and down: the gyro tilted up pushes the stick up. Then the game's own Invert Y and the port's
// Flip up/down for that mode (controls.cpp) apply to the stick. The mouse in the Arwing does the
// same. On foot and in the Landmaster the mouse has its own direction (mouse_aim.cpp).
//
// Nothing here writes to the game: it only changes the pad on its way to the game, and the input
// log records that pad. So replays need nothing more, and with every setting at its default the
// pad is as before.
#include "vehicle_aim.h"
#include "gx/render.h"
#include "input_ports.h"
#include "runtime.h"
#include "settings.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace vehicle_aim {
namespace {

using game_mode::Controls;
using game_mode::Mode;

const char* const kArwing = "Controls/Arwing";
const char* const kTank = "Controls/Landmaster/Aiming";
const char* const kFoot = "Controls/On foot";

auto& s_arwing_gyro = settings::choice("controls.arwing.gyro_stick", kArwing, "Gyro",
                                       {"From Controls > Controller", "Off", "On"}, 0)
                          .help("The controller's gyro in the Arwing. From Controls > Controller: the Gyro set there"
                              " (or in controls.txt), the same in every mode. Off: "
                              "no gyro here. On: turning the controller (DualShock 4, DualSense, Switch Pro and the like) "
                              "pushes the control stick, which flies the ship.");
bool arwing_gyro() { return s_arwing_gyro.get() == 2; }
auto& s_arwing_gyro_speed = settings::slider("controls.arwing.gyro_stick_speed", kArwing, "Gyro speed", 1.0f, 0.25f, 4.0f)
                                .format("%.2fx")
                                .help("How far the view turns for a turn of the controller. At 1, a turn of 100 degrees a "
                                      "second gives the stick all the way.")
                                .enabled_if(arwing_gyro, "With Gyro set to On");

auto& s_tank_gyro = settings::choice("controls.landmaster.gyro_stick", kTank, "Gyro",
                                     {"From Controls > Controller", "Off", "On"}, 0)
                        .help("The controller's gyro in the Landmaster. From Controls > Controller: the Gyro set there"
                              " (or in controls.txt), the same in every mode. Off: "
                              "no gyro here. On: turning the controller (DualShock 4, DualSense, Switch Pro and the like) "
                              "pushes the stick that aims: the C-stick in Dual Stick, "
                              "the control stick in R Button Run, the control stick while R is held in Single Stick.");
bool tank_gyro() { return s_tank_gyro.get() == 2; }
auto& s_tank_gyro_speed = settings::slider("controls.landmaster.gyro_stick_speed", kTank, "Gyro speed", 1.0f, 0.25f, 4.0f)
                              .format("%.2fx")
                              .help("How far the view turns for a turn of the controller. At 1, a turn of 100 degrees a "
                                    "second gives the stick all the way.")
                              .enabled_if(tank_gyro, "With Gyro set to On");

auto& s_foot_gyro = settings::choice("controls.onfoot.gyro_stick", kFoot, "Gyro with the game's aiming",
                                     {"From Controls > Controller", "Off", "On"}, 0)
                        .help("The controller's gyro on foot and on an Arwing's wing, where Aiming = Modern's own Gyro aiming "
                              "is not on. From Controls > Controller: the Gyro set there"
                              " (or in controls.txt), the same in every mode. Off: "
                              "no gyro here. On: turning the controller (DualShock 4, DualSense, Switch Pro and the like) "
                              "pushes the stick that aims: the C-stick in Dual Stick, "
                              "the control stick in R Button Run, the control stick while R is held in Single Stick.");
bool foot_gyro() { return s_foot_gyro.get() == 2; }
auto& s_foot_gyro_speed = settings::slider("controls.onfoot.gyro_stick_speed", kFoot, "Gyro speed (game's aiming)", 1.0f,
                                           0.25f, 4.0f)
                              .format("%.2fx")
                              .help("How far the view turns for a turn of the controller. At 1, a turn of 100 degrees a "
                                    "second gives the stick all the way.")
                              .enabled_if(foot_gyro, "With Gyro with the game's aiming set to On");

// The game's response to a stick axis, as measured on foot (docs/dev/onfoot-controls.md) and taken
// to hold for the vehicles too (the pad goes through the same clamp): nothing below kFirst, then
// in proportion to the deflection above kZero, up to the top rate from kFull.
constexpr int kZero = 5, kFirst = 14, kFull = 75;
float share_of(int d) { return d >= kFull ? 1.0f : d < kFirst ? 0.0f : (float)(d - kZero) / (kFull - kZero); }
const float kSlowest = share_of(kFirst);
constexpr float kSpread = 0.06f;      // seconds over which what is owed is given
constexpr float kKeep = 0.5f;         // the most owed, in seconds of full stick: a flick's limit

struct Axis {
    float owed = 0.0f;  // seconds of full stick owed
    float last = 0.0f;  // the share of the top rate the last deflection gives, signed
};

// After `dt` seconds of the last deflection and `add` more owed, the deflection (pad units from
// the centre) for the time to the next poll.
int deflect(Axis& a, float dt, float add) {
    a.owed -= a.last * dt;
    if (a.owed * a.last < 0.0f && std::fabs(a.owed) < kSlowest * dt) a.owed = 0.0f;  // what rounding over-gave
    a.owed = std::clamp(a.owed + add, -kKeep, kKeep);
    const float want = std::min(std::fabs(a.owed) / kSpread, 1.0f);
    int d = 0;
    if (want >= kSlowest * 0.5f) d = std::clamp((int)std::lround(kZero + want * (kFull - kZero)), kFirst, kFull);
    if (a.owed < 0.0f) d = -d;
    a.last = share_of(std::abs(d)) * (d < 0 ? -1.0f : 1.0f);
    return d;
}

uint8_t add_to(uint8_t v, int d) { return (uint8_t)std::clamp((int)v + d, 1, 255); }

// SFASSAULT_AIMLOG=1 prints each poll that has mouse movement or gives a deflection: for tests.
const bool g_log = getenv("SFASSAULT_AIMLOG") != nullptr;

struct State {
    Axis x, y;
    bool active = false;
    uint64_t at = 0;  // guest time of the last poll
    bool wheel = false;       // the weapon switch (A) is held for a notch of the wheel
    uint32_t wheel_from = 0;  // ... since this frame
};
State g_state[4];

// The stick that aims in mode `m` with controller setting `c`: true for the control stick, false
// for the C-stick, as controls.cpp's flip has it. In Single Stick the control stick aims only
// while R is held (`aims` false otherwise).
bool main_stick(Mode m, Controls c, const PadState& p, bool& aims) {
    aims = true;
    if (m == Mode::Arwing) return true;
    switch (c) {
    case Controls::RButtonRun: return true;
    case Controls::SingleStick: aims = (p.buttons & PAD_R) != 0; return true;
    default: return false;  // Dual Stick, and an unreadable setting
    }
}

}  // namespace

// Full stick, given at 100 degrees a second, turns the pilot about 200 degrees a second.
float foot_gyro_turn() { return foot_gyro() ? 2.0f * s_foot_gyro_speed.get() : 0.0f; }

unsigned apply(int port, PadState& p, Mode m, Controls c, bool modern_gyro, const Mouse& mouse_in) {
    if (port < 0 || port > 3) return 0;
    unsigned want = 0;
    State& s = g_state[port];

    // The gyro: which setting is in force in this mode.
    const settings::Typed<int>* gyro = nullptr;
    const settings::Typed<float>* gyro_speed = nullptr;
    switch (m) {
    case Mode::Arwing: gyro = &s_arwing_gyro, gyro_speed = &s_arwing_gyro_speed; break;
    case Mode::Landmaster: gyro = &s_tank_gyro, gyro_speed = &s_tank_gyro_speed; break;
    case Mode::OnFoot:
    case Mode::OnWing:
        if (!modern_gyro) gyro = &s_foot_gyro, gyro_speed = &s_foot_gyro_speed;
        break;
    default: break;
    }
    const int g = gyro ? gyro->get() : 0;
    if (g != 0) want |= input_ports::WantGyro;  // the generic gyro adds to no stick here

    const bool mouse = mouse_in.on && p.connected;
    if (mouse) want |= input_ports::WantMouse;
    if (!p.connected || (g != 2 && !mouse)) {
        s = State();
        return want;
    }

    input_ports::Raw r;
    input_ports::raw(port, r);
    bool aims = true;
    const bool on_main = main_stick(m, c, p, aims);
    uint8_t& sx = on_main ? p.stick_x : p.cstick_x;
    uint8_t& sy = on_main ? p.stick_y : p.cstick_y;

    // The time since the last poll, on the guest's clock.
    const uint64_t now = now_ticks();
    const float dt = s.active ? std::clamp((float)(now - s.at) / (float)TB_FREQ, 0.0f, 0.1f) : 0.0f;
    s.active = true;
    s.at = now;

    // What this poll adds, in seconds of full stick: the mouse's counts, and the gyro's rate (a
    // share of 100 degrees a second, times Gyro speed) over the time since the last poll.
    float add_x = 0.0f, add_y = 0.0f;
    if (mouse && r.mouse) {
        add_x += r.mx * mouse_in.x;
        add_y -= r.my * mouse_in.y;  // counts are down positive
        const bool left = r.mbuttons & 1, right = r.mbuttons & 4;
        switch (m) {
        case Mode::Arwing:
            if (left) p.buttons |= PAD_A;
            if (right) p.buttons |= PAD_B;
            break;
        case Mode::Landmaster:
            if (left) { p.buttons |= PAD_R; p.trig_r = 255; }
            if (right) p.buttons |= PAD_A;
            break;
        default:  // on foot and on a wing
            if (left) { p.buttons |= PAD_R; p.trig_r = 255; }
            if (right) p.buttons |= PAD_X;
            if (r.wheel) s.wheel = true, s.wheel_from = gx::g_frames_submitted.load();
            break;
        }
    }
    if (s.wheel) {
        p.buttons |= PAD_A;
        if (gx::g_frames_submitted.load() - s.wheel_from >= 3) s.wheel = false;
    }
    if (g == 2 && r.gyro) {
        const float k = gyro_speed->get() / 100.0f * dt;
        add_x += r.gx * k;
        add_y += r.gy * k;
    }
    // In Single Stick the control stick aims only while R is held: nothing is owed otherwise.
    if (!aims) {
        s.x = s.y = Axis();
        return want;
    }
    const int dx = deflect(s.x, dt, add_x), dy = deflect(s.y, dt, add_y);
    sx = add_to(sx, dx);
    sy = add_to(sy, dy);
    if (g_log && (r.mx || r.my || r.mbuttons || dx || dy))
        fprintf(stderr, "[aim] frame %u port %d %s: mouse %+g %+g, stick %+d %+d, buttons %04X\n",
                (unsigned)gx::g_frames_submitted.load(), port + 1, game_mode::name(m), r.mouse ? r.mx : 0.0f,
                r.mouse ? r.my : 0.0f, dx, dy, (unsigned)p.buttons);
    return want;
}

}  // namespace vehicle_aim
