// Mouse aiming: its settings in every mode (issue #118), and what makes it work on foot and in the
// Landmaster with every controller setting (issue #297). vehicle_aim.cpp turns the counts into a push
// of the stick that aims; free_aim.cpp turns the free camera.
//
// The game has a stick that only aims (the C-stick) in one of its three controller settings, Dual
// Stick. A profile and Guest start on Single Stick, where the control stick both walks and turns.
// So a mouse that pushes the aiming stick did nothing there. While Mouse aiming is on for a mode,
// the game plays that mode as Dual Stick, whatever the profile says. The profile, the memory card
// and the game's Options stay as they are.
//
// Where the game keeps the setting (main.dol, docs/dev/onfoot-controls.md, "The mouse"):
//
// - 0x802A2C80 + 7 * player: what the profile says. +0 the setting (0 Single Stick, 1 R Button
//   Run, 2 Dual Stick), +1 and +3 Invert Y for the pilot and the Landmaster (0: YES), +4 the
//   camera's part of the setting (2 with Dual Stick, else 0).
// - The pilot's own copies: +0x136 the setting, +0x137 the camera's part, +0x138 Invert Y. A new
//   pilot takes them from the profile's.
// - The Landmaster's own copies: +0x307 the setting, +0x308 Invert Y. It takes them from the
//   profile's when the pilot gets in.
//
// How the wish gets to the game. The host's side sees that the copy in force is not Dual Stick and
// puts a mark on the pad that no controller can make: D-pad up and down together, with L's analog
// value at kOnValue (play as Dual Stick) or kOffValue (as the profile says). The guest's side, where the
// game reads its pads, takes the mark out and changes the copies. The mark repeats until the copy
// is right, so it also reaches a new pilot, and a pilot that gets into a Landmaster. The input log and
// netplay carry pads, so replays and online play need nothing more, and each player can have a
// setting of their own. A game in which nobody turns the mouse on never sees a mark.
//
// Online (issue #303). Both players are Guest there, and Guest starts on Single Stick on both PCs, whatever
// the host's settings say (modern_default.cpp). A player whose own controls need Dual Stick asks for it with
// the same mark: Aiming = Modern, a button layout other than the game's on foot or in the Landmaster, or Dual
// Stick for Guest (online_wish). Offline only the mouse asks.
//
// Up and down. On foot and in the Landmaster the mouse has its own direction: forward looks up, or
// down with Invert mouse up and down. The profile's Invert Y and the port's flips turn the stick,
// so now() turns the mouse the other way where they would turn it. In the Arwing the mouse goes with
// the stick, as it did.
//
// Where the mouse does nothing, the menu says why under Mouse aiming, and one hint says it in play.
//
// SFASSAULT_TEST_CONTROLS=<setting>,<invert>,<frame>[,<off>,<on>]: for tests, from that submitted frame on player
// 1's profile has that controller setting (0 Single Stick, 1 R Button Run, 2 Dual Stick) and that
// Invert Y (0 YES, 1 NO, on foot and in the Landmaster), as if picked in the game's Options. It writes to one
// PC's game, so an online session and its replay ignore this part. At the
// frames <off> and <on>, Mouse aiming on foot and in the Landmaster goes off and on, as in the menu.
#include "mouse_aim.h"
#include "free_aim.h"
#include "gx/render.h"
#include "menu.h"
#include "mmu.h"
#include "netplay.h"
#include "onfoot_modern.h"
#include "runtime.h"
#include "settings.h"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

bool sfa_buttons_need_dual();  // modern_buttons.cpp
bool sfa_guest_dual_wish();    // modern_default.cpp

namespace mouse_aim {
namespace {

using game_mode::Controls;
using game_mode::Mode;

const char* const kArwing = "Controls/Arwing";
const char* const kTank = "Controls/Landmaster/Aiming";
const char* const kFoot = "Controls/On foot/Mouse";

auto& s_arwing_mouse = settings::toggle("controls.arwing.mouse", kArwing, "Mouse aiming", false)
                           .help("The mouse flies the Arwing (port 1), in all-range and on-rails flight: it pushes "
                                 "the control stick, so moving the mouse turns or moves the ship by the distance it "
                                 "moves. The window holds the cursor while you fly; the menu lets it go. Left button "
                                 "shoots (A), right button drops a bomb (B). Forward is the stick up: Flip up/down in "
                                 "the Arwing (Controls > Aiming) turns it the other way.");
bool arwing_mouse() { return s_arwing_mouse.get(); }
auto& s_arwing_mouse_speed = settings::slider("controls.arwing.mouse_speed", kArwing, "Mouse speed", 1.0f, 0.1f, 5.0f)
                                 .format("%.2fx")
                                 .help("How far the ship turns or moves for each count of mouse movement. The same "
                                       "at 30, 60 and 120 frames a second.")
                                 .enabled_if(arwing_mouse, "With Mouse aiming on");

auto& s_tank_mouse = settings::toggle("controls.landmaster.mouse", kTank, "Mouse aiming", false)
                         .help("The mouse aims the Landmaster (port 1): left and right turn it, forward and back "
                               "raise and lower the turret, by the distance the mouse moves. It works with every "
                               "Controller Setting of the game: while it is on, the Landmaster drives as with Dual "
                               "Stick (the control stick moves, R shoots, A boosts), and your profile stays as it is. The window "
                               "holds the cursor while you drive; the menu lets it go. Left button shoots, right button boosts.");
bool tank_mouse() { return s_tank_mouse.get(); }
auto& s_tank_mouse_speed = settings::slider("controls.landmaster.mouse_speed", kTank, "Mouse speed", 1.0f, 0.1f, 5.0f)
                               .format("%.2fx")
                               .help("How far the Landmaster turns and the turret pitches for each count of mouse "
                                     "movement. At 1, about 0.1 degrees a count to the side. The same at 30, 60 and "
                                     "120 frames a second; Horizontal and Vertical aim speed above change it too.")
                               .enabled_if(tank_mouse, "With Mouse aiming on");
auto& s_tank_mouse_invert = settings::toggle("controls.landmaster.mouse_invert_y", kTank, "Invert mouse up and down", false)
                                .help("Off: the mouse forward raises the turret. On: it lowers it. Flip aim up/down and "
                                      "the game's Invert Y Axis turn only the stick.")
                                .enabled_if(tank_mouse, "With Mouse aiming on");

auto& s_foot_mouse = settings::toggle("controls.onfoot.mouse", kFoot, "Mouse aiming", false)
                         .help("The mouse aims on foot and on an Arwing's wing (port 1), with Aiming and Camera at any value. It "
                               "works with every Controller Setting of the game: while it is on, the game plays on foot as "
                               "with Dual Stick (the control stick moves, R shoots, A switches weapons), and your profile stays as it "
                               "is. The window holds the cursor while you play; the menu lets it go. Left button shoots, right "
                               "button toggles the scope, the wheel switches weapons.");
bool game_camera() { return s_foot_mouse.get() && !(free_aim::camera_set_free() && !netplay::active()); }
const char* const kGameCamera = "With Mouse aiming on and the game's camera. With Camera = Free, the lines below it are in force";
auto& s_foot_mouse_speed = settings::slider("controls.onfoot.mouse_sensitivity", kFoot, "Mouse speed", 0.08f, 0.01f, 0.5f)
                               .format("%.3f deg")
                               .help("Degrees the aim turns for each count of mouse movement, the same at 30, 60 and 120 "
                                     "frames a second. The game's top speed (100 degrees a second) still limits how fast; a flick "
                                     "catches up a moment later.")
                               .enabled_if(game_camera, kGameCamera);
auto& s_foot_mouse_invert = settings::toggle("controls.onfoot.mouse_invert_y", kFoot, "Invert mouse up and down", false)
                                .help("Off: the mouse forward looks up. On: it looks down. Flip aim up/down and the game's "
                                      "Invert Y Axis turn only the stick.")
                                .enabled_if(game_camera, kGameCamera);

constexpr float kPerCount = 0.0012f;  // seconds of full stick for a count, at Mouse speed 1, in a vehicle
constexpr float kFootTop = 100.8f;    // degrees a second that full stick turns the aim on foot

constexpr uint16_t kMark = PAD_UP | PAD_DOWN;
constexpr uint8_t kOnValue = 60, kOffValue = 80;  // L's analog value with the mark
constexpr int kOnRead = 51, kOffRead = 85;        // the same after the console's dead zone and scale

constexpr uint32_t kPlayers = 0x802A2B60, kPlayerStride = 0x48;
constexpr uint32_t kProfiles = 0x802A2C80, kProfileStride = 7;
constexpr uint32_t kPilotUpdate = 0x8007871C, kObjKind = 0x04, kObjUpdate = 0x20;
constexpr uint32_t kPilotVehicle = 0x100, kPilotSetting = 0x136, kPilotCamera = 0x137, kPilotInvert = 0x138;
constexpr uint32_t kTankSetting = 0x307, kTankInvert = 0x308;
constexpr uint8_t kKindLandmaster = 7, kDual = 2;

bool is_object(uint32_t a) { return a >= 0x80000000u && a < 0x81800000u && (a & 3) == 0; }
uint32_t peek(uint32_t a) {
    uint32_t v = 0;
    return vm_peek32(a, &v) ? v : 0;
}
uint8_t peek8(uint32_t a) { return (uint8_t)(peek(a & ~3u) >> (24 - 8 * (a & 3))); }

// Player `player`'s pilot, and the Landmaster it drives; 0 for none.
uint32_t pilot_of(int player) {
    const uint32_t pilot = peek(kPlayers + kPlayerStride * (uint32_t)player);
    return is_object(pilot) && peek(pilot + kObjUpdate) == kPilotUpdate ? pilot : 0;
}
uint32_t tank_of(uint32_t pilot) {
    const uint32_t v = pilot ? peek(pilot + kPilotVehicle) : 0;
    return is_object(v) && peek(v + kObjKind) >> 24 == kKindLandmaster ? v : 0;
}

// SFASSAULT_TEST_CONTROLS (see the top).
struct Test {
    unsigned setting = 0, invert = 0, frame = 0, off = 0, on_again = 0;
    bool on = false;
    Test() {
        if (const char* e = getenv("SFASSAULT_TEST_CONTROLS"))
            on = sscanf(e, "%u,%u,%u,%u,%u", &setting, &invert, &frame, &off, &on_again) >= 3;
    }
};
Test g_test;

// The menu's half of the test: Mouse aiming goes off and on again.
void test_toggle() {
    for (unsigned* at : {&g_test.off, &g_test.on_again}) {
        if (!*at || gx::g_frames_submitted.load() < *at) continue;
        s_foot_mouse.set(at == &g_test.on_again);
        s_tank_mouse.set(at == &g_test.on_again);
        *at = 0;
    }
}

// Whether this side asked for Dual Stick, so that a game in which nobody asks never gets a mark.
bool g_asked[4];

// Online: whether the local player's own controls need Dual Stick, on foot and in the Landmaster alike, as
// one setting of the game's counts for both. The profile's setting is Single Stick unless the player chose
// another in the game's own Options during the session, and that choice stays.
bool online_wish(uint8_t own) {
    return netplay::active() && own == 0 &&
           (sfa_guest_dual_wish() || onfoot_modern::enabled() || sfa_buttons_need_dual());
}

}  // namespace

bool foot_mouse() { return s_foot_mouse.get(); }

bool wanted(Mode m) {
    switch (m) {
    case Mode::OnFoot:
    case Mode::OnWing: return s_foot_mouse.get();
    case Mode::Landmaster: return s_tank_mouse.get();
    default: return false;
    }
}

bool asks(int port, int player, Mode m) {
    if (player < 0 || player > 3 || (m != Mode::OnFoot && m != Mode::OnWing && m != Mode::Landmaster)) return false;
    return (port == 0 && wanted(m)) || online_wish(peek8(kProfiles + kProfileStride * (uint32_t)player));
}

vehicle_aim::Mouse now(int port, int player, Mode m, Controls c, bool flipped) {
    vehicle_aim::Mouse out;
    if (port != 0) return out;
    if (m == Mode::Arwing) {
        out.on = s_arwing_mouse.get();
        out.x = out.y = kPerCount * s_arwing_mouse_speed.get();
        return out;
    }
    if (c != Controls::DualStick) return out;  // ask() is on its way to change that
    if (m == Mode::Landmaster) {
        out.on = s_tank_mouse.get();
        out.x = out.y = kPerCount * s_tank_mouse_speed.get();
        if (s_tank_mouse_invert.get()) out.y = -out.y;
    } else if (m == Mode::OnFoot || m == Mode::OnWing) {
        if (m == Mode::OnFoot && free_aim::turns_camera(port)) return out;
        out.on = m == Mode::OnFoot && free_aim::game_camera_mouse(out.x, out.y);
        if (!out.on && s_foot_mouse.get()) {
            out.on = true;
            out.x = out.y = s_foot_mouse_speed.get();
            if (s_foot_mouse_invert.get()) out.y = -out.y;
        }
        out.x /= kFootTop, out.y /= kFootTop;
    }
    // Up on the stick looks down with one of the profile's Invert Y (YES) and the flip, not with both.
    if (game_mode::up_looks_down(player) != flipped) out.y = -out.y;
    return out;
}

void ask(int port, PadState& p, int player, Mode m) {
    if (g_test.off || g_test.on_again) test_toggle();
    if (port < 0 || port > 3 || !p.connected || player < 0 || player > 3) return;
    if (m != Mode::OnFoot && m != Mode::OnWing && m != Mode::Landmaster) return;
    const uint32_t pilot = pilot_of(player), tank = m == Mode::Landmaster ? tank_of(pilot) : 0;
    if (!pilot || (m == Mode::Landmaster && !tank)) return;
    // The copy in force. Above 2 the game is in a state of its own (it puts the setting back later).
    const uint8_t have = peek8(tank ? tank + kTankSetting : pilot + kPilotSetting);
    const uint8_t own = peek8(kProfiles + kProfileStride * (uint32_t)player);
    if (have > kDual || own > kDual) return;
    const bool want = asks(port, player, m);
    uint8_t value = 0;
    if (want && have != kDual) value = kOnValue, g_asked[port] = true;
    if (!want && g_asked[port] && have == kDual && own != kDual) value = kOffValue;
    if (!value) return;
    p.buttons = (uint16_t)((p.buttons & ~PAD_L) | kMark);
    p.trig_l = value;
}

// ---- Why the mouse does nothing: under the option in the menu, and once in play ----

namespace {

// Player 1's own controller setting, while it has a pilot.
Controls own_setting() {
    const int player = game_mode::player_of_port(0);
    if (player < 0 || player > 3 || !pilot_of(player)) return Controls::Unknown;
    switch (peek8(kProfiles + kProfileStride * (uint32_t)player)) {
    case 0: return Controls::SingleStick;
    case 1: return Controls::RButtonRun;
    case 2: return Controls::DualStick;
    default: return Controls::Unknown;
    }
}

bool other_setting() {
    const Controls c = own_setting();
    return c == Controls::SingleStick || c == Controls::RButtonRun;
}

const char* foot_note() {
    static std::string s;
    if (s_foot_mouse.get()) {
        if (!other_setting()) return nullptr;
        s = std::string("Your profile has ") + game_mode::name(own_setting()) +
            ". While Mouse aiming is on, the game plays on foot as with Dual Stick: the control stick moves, R "
            "shoots, A switches weapons.";
        return s.c_str();
    }
    if (free_aim::camera_set_free() && free_aim::camera_mouse_set()) {
        if (netplay::active()) return "The mouse does nothing now: online, the free camera is off. Turn on Mouse aiming.";
        if (!other_setting()) return nullptr;
        s = std::string("The mouse does nothing now: the free camera needs Dual Stick, and your profile has ") +
            game_mode::name(own_setting()) + ". Turn on Mouse aiming: it works with every setting.";
        return s.c_str();
    }
    if (s_arwing_mouse.get() || s_tank_mouse.get()) return "The mouse does nothing on foot now: Mouse aiming is off here. Each mode has its own.";
    return nullptr;
}

const char* tank_note() {
    static std::string s;
    if (s_tank_mouse.get()) {
        if (!other_setting()) return nullptr;
        s = std::string("Your profile has ") + game_mode::name(own_setting()) +
            ". While Mouse aiming is on, the Landmaster drives as with Dual Stick: the control stick moves, R "
            "shoots, A boosts.";
        return s.c_str();
    }
    if (s_arwing_mouse.get() || s_foot_mouse.get())
        return "The mouse does nothing in the Landmaster now: Mouse aiming is off here. Each mode has its own.";
    return nullptr;
}

const bool g_notes = (menu::layout("Controls/On foot", {"", "Mouse", "Mouse with Camera Free", "Buttons"}),
                      menu::note(kFoot, foot_note), menu::note(kTank, tank_note), true);

bool hidden() { return false; }
auto& s_hint = settings::toggle("controls.mouse_hint_shown", kFoot, "Mouse hint shown", false)
                   .help("Whether the one-time hint that the mouse does nothing on foot or in the Landmaster was shown. "
                         "Not in the menu.")
                   .visible_if(hidden);
constexpr double kHintSeconds = 10.0;

// Once: the player uses the mouse in one mode, or has the free camera for it, and it does nothing here.
const char* hint() {
    static double until = 0;
    static const char* text = nullptr;
    const double t = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    if (until > 0) {
        if (t < until) return text;
        until = 0;
        return nullptr;
    }
    if (s_hint.get()) return nullptr;
    const Mode m = game_mode::of_player(game_mode::player_of_port(0));
    if (m == Mode::Landmaster && !s_tank_mouse.get() && (s_arwing_mouse.get() || s_foot_mouse.get())) {
        text = "The mouse does not aim in the Landmaster yet.\nF1 > Controls > Landmaster > Aiming > Mouse aiming.";
    } else if ((m == Mode::OnFoot || m == Mode::OnWing) && !s_foot_mouse.get()) {
        const bool camera = m == Mode::OnFoot && free_aim::camera_set_free() && free_aim::camera_mouse_set();
        const bool works = camera && !netplay::active() && !other_setting();
        if (works || !(s_arwing_mouse.get() || s_tank_mouse.get())) return nullptr;
        text = "The mouse does not aim on foot yet.\nF1 > Controls > On foot > Mouse > Mouse aiming.";
    } else {
        return nullptr;
    }
    s_hint.set(true);
    fprintf(stderr, "[sfassault] mouse hint at frame %u (%s)\n", (unsigned)gx::g_frames_submitted.load(), game_mode::name(m));
    until = t + kHintSeconds;
    return text;
}

const bool g_hinted = (menu::hint(hint), true);

}  // namespace

}  // namespace mouse_aim

// ---- The game's half: the guest thread ----

namespace {

using namespace mouse_aim;

// Gives player `player`'s pilot, and the Landmaster it drives, the setting `dual` asks for.
void play_as(int player, bool dual) {
    const uint32_t pilot = pilot_of(player), profile = kProfiles + kProfileStride * (uint32_t)player;
    if (!pilot) return;
    const uint8_t own = peek8(profile);
    if (own > kDual) return;
    const uint8_t to = dual ? kDual : own;
    const uint8_t was = peek8(pilot + kPilotSetting);
    if (was <= kDual && was != to) {
        mem_w8(pilot + kPilotSetting, to);
        mem_w8(pilot + kPilotCamera, dual ? kDual : peek8(profile + 4));
        fprintf(stderr, "[sfassault] player %d plays as %s (frame %u)\n", player + 1,
                dual ? "Dual Stick, for that player's controls" : "the profile says, no longer as Dual Stick", (unsigned)gx::g_frames_submitted.load());
    }
    if (const uint32_t tank = tank_of(pilot))
        if (peek8(tank + kTankSetting) <= kDual) mem_w8(tank + kTankSetting, to);
}

void test_profile() {
    if (gx::g_frames_submitted.load() < g_test.frame) return;
    const uint32_t pilot = pilot_of(0);
    if (!pilot) return;
    g_test.on = false;
    const uint8_t s = (uint8_t)g_test.setting, inv = (uint8_t)g_test.invert, cam = s == kDual ? kDual : 0;
    mem_w8(kProfiles, s);
    mem_w8(kProfiles + 1, inv);
    mem_w8(kProfiles + 3, inv);
    mem_w8(kProfiles + 4, cam);
    mem_w8(pilot + kPilotSetting, s);
    mem_w8(pilot + kPilotCamera, cam);
    mem_w8(pilot + kPilotInvert, inv);
    if (const uint32_t tank = tank_of(pilot)) {
        mem_w8(tank + kTankSetting, s);
        mem_w8(tank + kTankInvert, inv);
    }
    fprintf(stderr, "[sfassault] SFASSAULT_TEST_CONTROLS: setting %u, invert %u (frame %u)\n", s, inv,
            (unsigned)gx::g_frames_submitted.load());
}

}  // namespace

// The patch at 8001690C, first: `pad` is what the game read on `chan` (the buttons held at +16, L's
// analog value at +48). Takes the mark out of both, and does what it says.
extern "C" void sfa_mouse_mark(uint32_t chan, uint32_t pad) {
    if (g_test.on && chan == 0 && !neutral_host()) test_profile();
    if (chan > 3) return;
    const uint32_t held = peek(pad + 16);
    if ((held & kMark) != kMark) return;
    const int l = (int16_t)(peek(pad + 48) >> 16);
    if (l != kOnRead && l != kOffRead) return;  // a keyboard's own D-pad up and down
    mem_w32(pad + 16, held & ~(uint32_t)kMark);
    mem_w16(pad + 48, 0);
    play_as((int)chan, l == kOnRead);
}
