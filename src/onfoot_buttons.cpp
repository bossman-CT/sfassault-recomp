// On foot: a Modern button layout and a button for each on-foot action (issue #141).
//
// Controls > On foot > Buttons picks a layout for the controller's buttons while the player
// is on foot with the game's Dual Stick controller setting: Original (the game's, through the
// port's face-button layout and controls.txt, as everywhere else) or Modern (the triggers
// shoot and aim, the top face button changes weapons, the bottom one jumps, as in current
// third-person shooters). Below it, one choice for each on-foot action moves that action to
// another button, on top of either layout. The vehicles, the pause screen and the menus keep
// the usual mapping, since the game's mode (game_mode.h) is not on foot there.
//
// The game's on-foot actions with Dual Stick (docs/dev/onfoot-controls.md): R shoots, A
// changes weapons, Y jumps, B puts up the barrier, X turns the scope on and off, Z enters a
// vehicle, L resets the view and, with the stick, rolls; the D-pad changes maps and Start
// pauses. Modern adds one action of its own, Aim: the scope while the button is held, made
// from X pressed when the button goes down and again when it comes up.
//
// How it reaches the game: the mapping is given to the controller's buttons through
// input_ports::set_gamepad_map, and Aim's presses of X are added in a pad filter. Both only
// change the pad on its way to the game, so the input log records the result and replays and
// netplay (which exchanges pads) need nothing more. With Original and no action moved,
// nothing here is in force, and the pad is exactly what it was.
#include "game_mode.h"
#include "input_ports.h"
#include "menu.h"
#include "settings.h"
#include "gx/render.h"

namespace {

const char* const kPath = "Controls/On foot/Buttons";

auto& s_layout = settings::choice("controls.onfoot.buttons", kPath, "Layout", {"Original", "Modern"}, 0)
                     .help("The controller's buttons on foot. Original: the game's own (A changes weapons, Y "
                           "jumps, R shoots), through your face-button layout and Controls > Remap. Modern: RT / "
                           "R2 shoots, LT / L2 aims with the scope while held, Y / Triangle changes weapons, A / "
                           "Cross jumps, B / Circle rolls (with the stick), X / Square enters a vehicle, LB / L1 "
                           "puts up the barrier, RB / R1 changes weapons too. On foot only, with the game's Dual "
                           "Stick controller setting (Options > User Settings > your player > Controller "
                           "Setting); vehicles and menus keep their buttons. The keyboard keeps its keys.");

// The controller's controls an action can be on, in the choices' order after "Layout".
enum Control { kNone, kSouth, kEast, kWest, kNorth, kLB, kRB, kLT, kRT, kL3, kR3, kTouchpad, kControls };
#define CONTROL_CHOICES                                                                                          \
    {"Layout", "None", "A / Cross", "B / Circle", "X / Square", "Y / Triangle", "LB / L1", "RB / R1", "LT / L2", \
     "RT / R2", "L3 (left stick)", "R3 (right stick)", "Touchpad"}
// Each control's place in GamepadMap::to (SDL_GameControllerButton's numbers, then the triggers).
const int kMapIndex[kControls] = {-1, 0, 1, 2, 3, 9, 10, input_ports::kMapLT, input_ports::kMapRT, 7, 8, 20};
// SDL's other buttons the mapping keeps: Start, then the D-pad (up, down, left, right).
constexpr int kStart = 6, kDpad = 11;

// The on-foot actions, and the pad's button each presses (0 for Aim, which presses X itself).
enum Action { kShoot, kAim, kWeapon, kJump, kRoll, kBarrier, kScope, kVehicle, kActions };
const uint16_t kActionBit[kActions] = {PAD_R, 0, PAD_A, PAD_Y, PAD_L, PAD_B, PAD_X, PAD_Z};

settings::Typed<int>& action(const char* key, const char* label, const char* help) {
    return settings::choice(key, kPath, label, CONTROL_CHOICES, 0).help(help);
}
settings::Typed<int>* const s_action[kActions] = {
    &action("controls.onfoot.button.shoot", "Shoot", "The game's R. Layout: RT / R2 in both layouts."),
    &action("controls.onfoot.button.aim", "Aim (scope while held)",
            "The scope while the button is held: it turns on when the button goes down and off when it comes "
            "up. Layout: LT / L2 in Modern, none in Original. Needs a weapon with a scope."),
    &action("controls.onfoot.button.weapon", "Change weapon",
            "The game's A. Layout: Y / Triangle and RB / R1 in Modern, A / Cross in Original."),
    &action("controls.onfoot.button.jump", "Jump", "The game's Y. Layout: A / Cross in Modern, Y / Triangle in Original."),
    &action("controls.onfoot.button.roll", "Roll and reset view",
            "The game's L: with the stick pushed it rolls, without it turns the view behind the pilot. Layout: B / "
            "Circle in Modern, LT / L2 in Original."),
    &action("controls.onfoot.button.barrier", "Barrier",
            "The game's B. Layout: LB / L1 in Modern, X / Square in Original (B / Circle with the modern face-button "
            "layout)."),
    &action("controls.onfoot.button.scope", "Scope on and off",
            "The game's X, which turns the scope on and off. Layout: none in Modern (Aim holds it), B / Circle in "
            "Original (X / Square with the modern face-button layout)."),
    &action("controls.onfoot.button.vehicle", "Enter a vehicle",
            "The game's Z. Layout: X / Square in Modern, RB / R1 in Original."),
};

const bool g_note = (menu::note(kPath,
                                "Layout above: the layout's button for each action. Choosing a button that another "
                                "action has in the layout takes it from that action. With Modern or a moved action, "
                                "Controls > Remap's controller buttons do not apply on foot; the keyboard keeps its "
                                "own keys."),
                     true);

// The layouts: the controls each action is on (up to two).
struct Layout { Control on[kActions][2]; };
const Layout kModern = {{{kRT, kNone}, {kLT, kNone}, {kNorth, kRB}, {kSouth, kNone}, {kEast, kNone},
                          {kLB, kNone}, {kNone, kNone}, {kWest, kNone}}};
// The game's: as the default mapping has it (input_ports.cpp) with the positional face buttons
// (bottom A, left B, right X, top Y) or the modern ones (bottom A, right B, left X, top Y).
const Layout kOriginal = {{{kRT, kNone}, {kNone, kNone}, {kSouth, kNone}, {kNorth, kNone}, {kLT, kNone},
                            {kWest, kNone}, {kEast, kNone}, {kRB, kNone}}};
const Layout kOriginalModernFace = {{{kRT, kNone}, {kNone, kNone}, {kSouth, kNone}, {kNorth, kNone}, {kLT, kNone},
                                      {kEast, kNone}, {kWest, kNone}, {kRB, kNone}}};

bool any_moved() {
    for (auto* s : s_action)
        if (s->get() != 0) return true;
    return false;
}

// Whether the player's buttons follow this file now: on foot, Dual Stick, and Modern or an
// action moved.
bool in_force(int port) {
    if (s_layout.get() == 0 && !any_moved()) return false;
    return game_mode::of_player(port) == game_mode::Mode::OnFoot &&
           game_mode::controls_of(port) == game_mode::Controls::DualStick;
}

// The control each action is on for the port, the layout's with the moved actions on top.
struct Resolved { Control on[kActions][2]; };
Resolved resolve(int port) {
    input_ports::Raw r;
    input_ports::raw(port, r);
    Resolved out;
    const Layout& base = s_layout.get() == 1 ? kModern : r.modern_layout ? kOriginalModernFace : kOriginal;
    bool taken[kControls] = {};
    for (int a = 0; a < kActions; a++) {
        const int choice = s_action[a]->get();  // 0 the layout's, 1 none, then the controls
        if (choice == 0) continue;
        out.on[a][0] = (Control)(choice - 1);
        out.on[a][1] = kNone;
        taken[choice - 1] = true;
    }
    for (int a = 0; a < kActions; a++) {
        if (s_action[a]->get() != 0) continue;
        for (int i = 0; i < 2; i++) {
            const Control c = base.on[a][i];
            out.on[a][i] = taken[c] ? kNone : c;
        }
    }
    return out;
}

input_ports::GamepadMap g_map[4];

const input_ports::GamepadMap* map_for(int port) {
    if (!in_force(port)) return nullptr;
    const Resolved res = resolve(port);
    input_ports::GamepadMap& m = g_map[port];
    m = input_ports::GamepadMap();
    m.to[kStart] = PAD_START;
    m.to[kDpad + 0] = PAD_UP;
    m.to[kDpad + 1] = PAD_DOWN;
    m.to[kDpad + 2] = PAD_LEFT;
    m.to[kDpad + 3] = PAD_RIGHT;
    for (int a = 0; a < kActions; a++)
        for (Control c : res.on[a])
            if (c != kNone) m.to[kMapIndex[c]] |= kActionBit[a];
    return &m;
}

const bool g_mapped = (input_ports::set_gamepad_map(map_for), true);

// ---- Aim: the scope while held ----
//
// The game's X turns the scope on and off. Aim presses X when its button goes down and again
// when it comes up, so the scope is on while the button is held. With a weapon without a
// scope, X does nothing (seen in versus with the blaster). The pilot's byte at +0x1FA, which
// the game's first-person view reads, was looked at as a scope flag and is not one (it is set
// when the pilot is made and stepped 0 to 4 by a level module), so the presses go by the
// button alone.

constexpr int kPulse = 2;   // game frames X is held for one press
constexpr int kSettle = 2;  // game frames it is let go before another

bool held(const input_ports::Raw& r, Control c) {
    if (c == kNone) return false;
    const int i = kMapIndex[c];
    if (i == input_ports::kMapLT) return r.lt > 0.5f;
    if (i == input_ports::kMapRT) return r.rt > 0.5f;
    return r.buttons >> i & 1;
}

struct Aim {
    bool was = false;    // the button was held
    int pulse = 0;       // game frames left of a press of X
    int settle = 0;      // game frames left before another
    bool queued = false; // the button came up (or went down) during a press: one more
    uint32_t frame = 0;  // the game frame last worked out
};
Aim g_aim[4];

void filter(int port, PadState& p) {
    if (port < 0 || port > 3) return;
    Aim& s = g_aim[port];
    const Resolved res = in_force(port) ? resolve(port) : Resolved();
    if (res.on[kAim][0] == kNone || !p.connected) {
        s = Aim();
        return;
    }
    input_ports::Raw r;
    input_ports::raw(port, r);
    const bool now = held(r, res.on[kAim][0]) || held(r, res.on[kAim][1]);
    // Once a game frame, since the game reads the pad once a frame.
    const uint32_t frame = gx::g_frames_submitted.load();
    if (frame != s.frame) {
        s.frame = frame;
        if (s.pulse > 0) {
            if (--s.pulse == 0) s.settle = kSettle;
        } else if (s.settle > 0) {
            s.settle--;
        }
        if (now != s.was) {
            s.was = now;
            s.queued = !s.queued;  // down and up again within one press cancel out
        }
        if (s.queued && s.pulse == 0 && s.settle == 0) {
            s.queued = false;
            s.pulse = kPulse;
        }
    }
    if (s.pulse > 0) p.buttons |= PAD_X;
}

const bool g_filtered = (input_ports::add_filter(filter), true);

}  // namespace
