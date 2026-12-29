// Button layouts on foot, in the Landmaster and in the Arwing, and a button for each action
// (issues #141 and #294).
//
// Controls > On foot > Buttons and Controls > Landmaster > Buttons each pick a layout for the
// controller's buttons in that mode, with the game's Dual Stick controller setting: Original
// (the game's, through the port's face-button layout and controls.txt, as everywhere else) or
// Modern (the triggers shoot, the bottom face button jumps or hovers, the right one rolls, as
// in current third-person games). Below each, one choice for each action moves that action to
// another button, on top of either layout. Controls > Arwing > Buttons has the game's layout and
// one with bank left and bank right on the two triggers, with every controller setting. The pause
// screen and the menus keep the usual mapping, since the game's mode (game_mode.h) is none of
// these there.
//
// The game's actions with Dual Stick, from its Controller Details screens
// (docs/dev/onfoot-controls.md):
// - On foot: R shoots, A changes weapons, Y jumps, B puts up the barrier, X turns the scope on
//   and off, Z enters a vehicle, L resets the view and, pushed with the stick, rolls.
// - In the Landmaster: R shoots, X, A and B boost, Y hovers, Z gets out, L fixes the alignment
//   and, pushed hard with the stick to a side, rolls.
// - In the Arwing, the same with every controller setting: A shoots, B drops a bomb, Y boosts, R
//   brakes, L banks to the side of the stick and rolls at its click, X lands where the ship can,
//   Z gets out, and the C-stick up and down loops and turns back.
// The D-pad changes maps and Start pauses in all. Modern on foot adds one action of its own,
// Aim: the scope while the button is held, made from X pressed when the button goes down with
// the scope off and when it comes up with the scope on (issue #178). The Arwing's layout adds
// Bank left and Bank right, which arwing_bank.cpp puts on the pad.
//
// How it reaches the game: the mapping is given to the controller's buttons through
// input_ports::set_gamepad_map, and Aim's presses of X are added in a pad filter. Both only
// change the pad on its way to the game, so the input log records the result and replays and
// netplay (which exchanges pads) need nothing more. With Original and no action moved,
// nothing here is in force, and the pad is exactly what it was.
#include "arwing_bank.h"
#include "game_mode.h"
#include "input_ports.h"
#include "menu.h"
#include "netplay.h"
#include "settings.h"
#include "gx/render.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace {

// The controller's controls an action can be on, in the choices' order after "Layout".
enum Control { kNone, kSouth, kEast, kWest, kNorth, kLB, kRB, kLT, kRT, kL3, kR3, kTouchpad, kControls };
#define CONTROL_CHOICES                                                                                          \
    {"Layout", "None", "A / Cross", "B / Circle", "X / Square", "Y / Triangle", "LB / L1", "RB / R1", "LT / L2", \
     "RT / R2", "L3 (left stick)", "R3 (right stick)", "Touchpad"}
// Each control's place in GamepadMap::to (SDL_GameControllerButton's numbers, then the triggers).
const int kMapIndex[kControls] = {-1, 0, 1, 2, 3, 9, 10, input_ports::kMapLT, input_ports::kMapRT, 7, 8, 20};
// SDL's other buttons the mapping keeps: Start, then the D-pad (up, down, left, right).
constexpr int kStart = 6, kDpad = 11;

constexpr int kMaxActions = 9, kMaxOn = 3;
// The controls each action is on in a layout.
struct Layout { Control on[kMaxActions][kMaxOn]; };

// One mode's scheme: its settings, its actions and its layouts.
struct Scheme {
    game_mode::Mode mode;
    settings::Typed<int>& layout;
    int actions;
    uint16_t bit[kMaxActions];  // the pad's button each action presses (0: the action presses its own)
    settings::Typed<int>* action[kMaxActions];
    Layout modern, original, original_modern_face;  // the last with the modern face-button layout
    bool dual_stick = true;             // only with the game's Dual Stick controller setting
    const Layout* modern_modern_face = nullptr;  // `modern` with the modern face-button layout, if it differs
};

settings::Typed<int>& action(const char* key, const char* path, const char* label, const char* help) {
    return settings::choice(key, path, label, CONTROL_CHOICES, 0).help(help);
}

// ---- On foot ----

const char* const kFoot = "Controls/On foot/Buttons";
enum FootAction { kShoot, kAim, kWeapon, kJump, kRoll, kBarrier, kScope, kVehicle, kFootActions };

Scheme g_foot = {
    game_mode::Mode::OnFoot,
    settings::choice("controls.onfoot.buttons", kFoot, "Layout", {"Original", "Modern"}, 0)
        .help("The controller's buttons on foot. Original: the game's own (A changes weapons, Y jumps, R shoots), "
              "through your face-button layout and Controls > Remap. Modern: RT / R2 shoots, LT / L2 aims with the "
              "scope while held, Y / Triangle changes weapons, A / Cross jumps, B / Circle rolls (with the stick), "
              "X / Square enters a vehicle, LB / L1 puts up the barrier, RB / R1 changes weapons too. On foot only, "
              "with the game's Dual Stick controller setting (Options > User Settings > your player > Controller "
              "Setting). The keyboard keeps its keys."),
    kFootActions,
    {PAD_R, 0, PAD_A, PAD_Y, PAD_L, PAD_B, PAD_X, PAD_Z},
    {
        &action("controls.onfoot.button.shoot", kFoot, "Shoot", "The game's R. Layout: RT / R2 in both layouts."),
        &action("controls.onfoot.button.aim", kFoot, "Aim (scope while held)",
                "The scope while the button is held: it turns on when the button goes down and off when it comes "
                "up. Layout: LT / L2 in Modern, none in Original. Needs a weapon with a scope."),
        &action("controls.onfoot.button.weapon", kFoot, "Change weapon",
                "The game's A. Layout: Y / Triangle and RB / R1 in Modern, A / Cross in Original."),
        &action("controls.onfoot.button.jump", kFoot, "Jump",
                "The game's Y. Layout: A / Cross in Modern, Y / Triangle in Original."),
        &action("controls.onfoot.button.roll", kFoot, "Roll and reset view",
                "The game's L: with the stick pushed it rolls, without it turns the view behind the pilot. Layout: "
                "B / Circle in Modern, LT / L2 in Original."),
        &action("controls.onfoot.button.barrier", kFoot, "Barrier",
                "The game's B. Layout: LB / L1 in Modern, X / Square in Original (B / Circle with the modern "
                "face-button layout)."),
        &action("controls.onfoot.button.scope", kFoot, "Scope on and off",
                "The game's X, which turns the scope on and off. Layout: none in Modern (Aim holds it), B / Circle "
                "in Original (X / Square with the modern face-button layout)."),
        &action("controls.onfoot.button.vehicle", kFoot, "Enter a vehicle",
                "The game's Z. Layout: X / Square in Modern, RB / R1 in Original."),
    },
    {{{kRT}, {kLT}, {kNorth, kRB}, {kSouth}, {kEast}, {kLB}, {kNone}, {kWest}}},
    // The game's: as the default mapping has it (input_ports.cpp) with the positional face
    // buttons (bottom A, left B, right X, top Y) or the modern ones (bottom A, right B, left X).
    {{{kRT}, {kNone}, {kSouth}, {kNorth}, {kLT}, {kWest}, {kEast}, {kRB}}},
    {{{kRT}, {kNone}, {kSouth}, {kNorth}, {kLT}, {kEast}, {kWest}, {kRB}}},
};

// ---- The Landmaster ----

const char* const kTank = "Controls/Landmaster/Buttons";

Scheme g_tank = {
    game_mode::Mode::Landmaster,
    settings::choice("controls.landmaster.buttons", kTank, "Layout", {"Original", "Modern"}, 0)
        .help("The controller's buttons in the Landmaster. Original: the game's own (R shoots, Y hovers, A, B and X "
              "boost), through your face-button layout and Controls > Remap. Modern: RT / R2 shoots, LT / L2 "
              "boosts, A / Cross hovers, B / Circle rolls (with the stick to a side), X / Square gets out: the same "
              "places as on foot's Modern for shooting, jumping, rolling and the vehicle. With the game's Dual "
              "Stick controller setting. The Arwing keeps its buttons, and the keyboard its keys."),
    5,
    {PAD_R, PAD_A, PAD_Y, PAD_L, PAD_Z},
    {
        &action("controls.landmaster.button.shoot", kTank, "Shoot", "The game's R. Layout: RT / R2 in both layouts."),
        &action("controls.landmaster.button.boost", kTank, "Boost",
                "The game's A (its B and X boost too). Layout: LT / L2 in Modern, A / Cross, B / Circle and X / "
                "Square in Original."),
        &action("controls.landmaster.button.hover", kTank, "Hover",
                "The game's Y. Layout: A / Cross in Modern, Y / Triangle in Original."),
        &action("controls.landmaster.button.roll", kTank, "Roll and fix alignment",
                "The game's L, pressed all the way: with the stick pushed to a side it rolls, without it fixes the "
                "alignment. Layout: B / Circle in Modern, LT / L2 in Original."),
        &action("controls.landmaster.button.exit", kTank, "Get out",
                "The game's Z. Layout: X / Square in Modern, RB / R1 in Original."),
    },
    {{{kRT}, {kLT}, {kSouth}, {kEast}, {kWest}}},
    {{{kRT}, {kSouth, kEast, kWest}, {kNorth}, {kLT}, {kRB}}},
    {{{kRT}, {kSouth, kEast, kWest}, {kNorth}, {kLT}, {kRB}}},
};

// ---- The Arwing ----

const char* const kShip = "Controls/Arwing/Buttons";
enum ShipAction { kLaser, kBomb, kBoost, kBrake, kBankLeft, kBankRight, kBank, kLand, kExit, kShipActions };

// The two triggers bank, and LB brakes. The rest stays where the player has it.
const Layout kTwoBanksModernFace = {{{kSouth}, {kEast}, {kNorth}, {kLB}, {kLT}, {kRT}, {kNone}, {kWest}, {kRB}}};

Scheme g_ship = {
    game_mode::Mode::Arwing,
    settings::choice("controls.arwing.buttons", kShip, "Layout", {"Original", "Two bank buttons"}, 0)
        .help("The controller's buttons in the Arwing. Original: the game's own. LT / L2 banks to the side of the "
              "stick, pressed all the way it rolls, and RT / R2 brakes. Two bank buttons: LT / L2 banks left and RT / "
              "R2 banks right, also against the stick. Pressed all the way, or twice quickly, each rolls to its side. "
              "LB / L1 brakes. Shoot, bomb, boost, land and get out stay where they are. For every player, on rails "
              "and in open flight. The keyboard keeps its keys."),
    kShipActions,
    {PAD_A, PAD_B, PAD_Y, PAD_R, 0, 0, PAD_L, PAD_X, PAD_Z},
    {
        &action("controls.arwing.button.shoot", kShip, "Shoot", "The game's A. Layout: A / Cross in both layouts."),
        &action("controls.arwing.button.bomb", kShip, "Bomb",
                "The game's B. Layout: X / Square in both layouts (B / Circle with the modern face-button layout)."),
        &action("controls.arwing.button.boost", kShip, "Boost", "The game's Y. Layout: Y / Triangle in both layouts."),
        &action("controls.arwing.button.brake", kShip, "Brake",
                "The game's R. Layout: LB / L1 in Two bank buttons, RT / R2 in Original."),
        &action("controls.arwing.button.bank_left", kShip, "Bank left",
                "Banks to the left while held, wherever the stick points. A second quick press rolls to the left, and "
                "so does a trigger pressed all the way. Layout: LT / L2 in Two bank buttons, none in Original."),
        &action("controls.arwing.button.bank_right", kShip, "Bank right",
                "Banks to the right while held, wherever the stick points. A second quick press rolls to the right, "
                "and so does a trigger pressed all the way. Layout: RT / R2 in Two bank buttons, none in Original."),
        &action("controls.arwing.button.bank", kShip, "Bank to the stick's side",
                "The game's L: banks to the side of the stick, and rolls when it is pressed all the way (a button "
                "always rolls). Layout: LT / L2 in Original, none in Two bank buttons."),
        &action("controls.arwing.button.land", kShip, "Land",
                "The game's X, in open flight over ground where the ship can land. Layout: B / Circle in both layouts "
                "(X / Square with the modern face-button layout)."),
        &action("controls.arwing.button.exit", kShip, "Get out", "The game's Z. Layout: RB / R1 in both layouts."),
    },
    {{{kSouth}, {kWest}, {kNorth}, {kLB}, {kLT}, {kRT}, {kNone}, {kEast}, {kRB}}},
    {{{kSouth}, {kWest}, {kNorth}, {kRT}, {kNone}, {kNone}, {kLT}, {kEast}, {kRB}}},
    {{{kSouth}, {kEast}, {kNorth}, {kRT}, {kNone}, {kNone}, {kLT}, {kWest}, {kRB}}},
    false,
    &kTwoBanksModernFace,
};

Scheme* const kSchemes[] = {&g_foot, &g_tank, &g_ship};

const bool g_notes = (menu::note(kFoot,
                                 "Layout: the layout's button for each action. Choosing a button that another action "
                                 "has in the layout takes it from that action. With Modern or a moved action, Controls "
                                 "> Remap's controller buttons do not apply on foot; the keyboard keeps its own keys."),
                      menu::note(kTank,
                                 "Layout: the layout's button for each action. Choosing a button that another action "
                                 "has in the layout takes it from that action. With Modern or a moved action, Controls "
                                 "> Remap's controller buttons do not apply in the Landmaster; the keyboard keeps its "
                                 "own keys."),
                      menu::note(kShip,
                                 "Layout: the layout's button for each action. Choosing a button that another action "
                                 "has in the layout takes it from that action. With Two bank buttons or a moved "
                                 "action, Controls > Remap's controller buttons do not apply in the Arwing; the "
                                 "keyboard keeps its own keys."),
                      true);

bool any_moved(const Scheme& s) {
    for (int a = 0; a < s.actions; a++)
        if (s.action[a]->get() != 0) return true;
    return false;
}

// The scheme in force for the player now: its mode, Dual Stick if it needs that, and its other
// layout or an action moved.
const Scheme* in_force(int port) {
    const int player = game_mode::player_of_port(port);
    const game_mode::Mode m = game_mode::of_player(player);
    for (const Scheme* s : kSchemes) {
        if (s->mode != m) continue;
        if (s->layout.get() == 0 && !any_moved(*s)) return nullptr;
        return !s->dual_stick || game_mode::controls_of(player) == game_mode::Controls::DualStick ? s : nullptr;
    }
    return nullptr;
}

}  // namespace

// Whether the player's buttons on foot or in the Landmaster are not the game's, so that they need the
// game's Dual Stick controller setting (mouse_aim.cpp asks for it online).
bool sfa_buttons_need_dual() {
    for (const Scheme* s : kSchemes)
        if (s->dual_stick && (s->layout.get() != 0 || any_moved(*s))) return true;
    return false;
}

namespace {

// The controls each action is on for the port, the layout's with the moved actions on top.
struct Resolved { Control on[kMaxActions][kMaxOn]; };
Resolved resolve(const Scheme& s, int port) {
    input_ports::Raw r;
    input_ports::raw(port, r);
    Resolved out{};
    const Layout& modern = r.modern_layout && s.modern_modern_face ? *s.modern_modern_face : s.modern;
    const Layout& base = s.layout.get() == 1 ? modern : r.modern_layout ? s.original_modern_face : s.original;
    bool taken[kControls] = {};
    for (int a = 0; a < s.actions; a++) {
        const int choice = s.action[a]->get();  // 0 the layout's, 1 none, then the controls
        if (choice == 0) continue;
        out.on[a][0] = (Control)(choice - 1);
        taken[choice - 1] = true;
    }
    for (int a = 0; a < s.actions; a++) {
        if (s.action[a]->get() != 0) continue;
        for (int i = 0; i < kMaxOn; i++) {
            const Control c = base.on[a][i];
            out.on[a][i] = taken[c] ? kNone : c;
        }
    }
    return out;
}

input_ports::GamepadMap g_map[4];

const input_ports::GamepadMap* map_for(int port) {
    const Scheme* s = in_force(port);
    if (!s) return nullptr;
    const Resolved res = resolve(*s, port);
    input_ports::GamepadMap& m = g_map[port];
    m = input_ports::GamepadMap();
    m.to[kStart] = PAD_START;
    m.to[kDpad + 0] = PAD_UP;
    m.to[kDpad + 1] = PAD_DOWN;
    m.to[kDpad + 2] = PAD_LEFT;
    m.to[kDpad + 3] = PAD_RIGHT;
    for (int a = 0; a < s->actions; a++)
        for (Control c : res.on[a])
            if (c != kNone) m.to[kMapIndex[c]] |= s->bit[a];
    return &m;
}

const bool g_mapped = (input_ports::set_gamepad_map(map_for), true);

// ---- Aim, on foot: the scope while held ----
//
// The game's X turns the scope on and off. Aim makes it a hold: when its button goes down, Aim
// presses X if the scope is off, and when it comes up, Aim presses X if the scope is on. It reads
// the scope's state from the game (game_mode::scope_of: the pilot's byte at +0x3A2), so a press
// never turns the scope the wrong way (issue #178). The game can close the scope by itself
// while the button is held, for example when the pilot is hit. Aim then presses X again, every
// kRetry frames, until the scope is on again (once the pilot can aim again) or kReaimTries
// presses did nothing. A press of X by the player (the scope action on another button, the
// mouse's right button) or a change of weapon (the game's A) ends that: the player chose.
// With a weapon without a scope, X does nothing (seen in versus with the blaster), so a press
// that does not turn the scope on is not tried again.

constexpr int kPulse = 2;        // game frames X is held for one press
constexpr int kSettle = 2;       // game frames it is let go before another
constexpr int kRetry = 12;       // game frames from one press to the next for one goal
constexpr int kReleaseTries = 3; // presses to close the scope when the button comes up
constexpr int kReaimTries = 20;  // presses to open it again after the game closed it

bool held(const input_ports::Raw& r, Control c) {
    if (c == kNone) return false;
    const int i = kMapIndex[c];
    if (i == input_ports::kMapLT) return r.lt > 0.5f;
    if (i == input_ports::kMapRT) return r.rt > 0.5f;
    return r.buttons >> i & 1;
}

enum class Goal { None, On, Off };

struct Aim {
    bool was = false;        // the button was held
    bool owned = false;      // Aim's button holds the scope on now
    Goal goal = Goal::None;  // what Aim's presses are to do
    int tries = 0;           // presses left for the goal
    int pulse = 0;           // game frames left of a press of X
    int settle = 0;          // game frames left before another
    int wait = 0;            // game frames left before the next press for the goal
    uint32_t frame = 0;      // the game frame last worked out
};
Aim g_aim[4];

void filter(int port, PadState& p) {
    if (port < 0 || port > 3) return;
    Aim& s = g_aim[port];
    if (!p.connected || resolve(g_foot, port).on[kAim][0] == kNone) {
        s = Aim();
        return;
    }
    const Scheme* scheme = in_force(port);
    if (scheme != &g_foot) {
        // Not on foot now (the pause screen, a cutscene, a vehicle). The button's state and
        // whether it holds the scope are kept, so a button let go meanwhile closes the scope
        // when the pilot is back.
        s.goal = Goal::None;
        s.pulse = s.settle = s.wait = 0;
        return;
    }
    input_ports::Raw r;
    input_ports::raw(port, r);
    bool now = false;
    for (Control c : resolve(g_foot, port).on[kAim]) now = now || held(r, c);
    const bool own_x = (p.buttons & PAD_X) || (r.mouse && (r.mbuttons & 4));
    // Once a game frame, since the game reads the pad once a frame.
    const uint32_t frame = gx::g_frames_submitted.load();
    if (frame != s.frame) {
        s.frame = frame;
        if (s.pulse > 0) {
            if (--s.pulse == 0) s.settle = kSettle;
        } else if (s.settle > 0) {
            s.settle--;
        }
        if (s.wait > 0) s.wait--;
        const game_mode::Scope scope = game_mode::scope_of(game_mode::player_of_port(port));
        if (own_x || (p.buttons & PAD_A)) {  // the player's own toggle or a change of weapon
            s.owned = false;
            s.goal = Goal::None;
        }
        if (now != s.was) {
            s.was = now;
            s.goal = now ? Goal::On : Goal::Off;
            s.tries = now ? 1 : kReleaseTries;
            s.wait = 0;
            if (!now) s.owned = false;
        }
        if (s.pulse == 0 && s.settle == 0 && scope != game_mode::Scope::Unknown) {
            if (s.goal == Goal::On && scope == game_mode::Scope::On) {
                s.goal = Goal::None;
                s.owned = true;
            } else if (s.goal == Goal::Off && scope == game_mode::Scope::Off) {
                s.goal = Goal::None;
            } else if (s.goal == Goal::None && s.owned && now && scope == game_mode::Scope::Off) {
                s.goal = Goal::On;  // the game closed it while the button is held
                s.tries = kReaimTries;
                s.wait = 0;
                s.owned = false;
            }
            if (s.goal != Goal::None && s.wait == 0) {
                if (s.tries > 0) {
                    s.tries--;
                    s.pulse = kPulse;
                    s.wait = kRetry;
                } else {
                    s.goal = Goal::None;
                }
            }
        }
    }
    if (s.pulse > 0) p.buttons |= PAD_X;
}

// SFASSAULT_HALF_TRIGGERS=FRAME, for tests with no controller: from that submitted frame, a scripted
// L, R, LT or RT (GCN_INPUT) is a trigger pressed to its middle, without the click at its end.
const char* const g_half_from = getenv("SFASSAULT_HALF_TRIGGERS");
void half_triggers(int port, PadState& p) {
    if (!g_half_from || gx::g_frames_submitted.load() < (uint32_t)atoi(g_half_from)) return;
    input_ports::Raw r;
    input_ports::raw(port, r);
    r.lt = std::min(r.lt, 0.5f);
    r.rt = std::min(r.rt, 0.5f);
    input_ports::set_raw(port, r);
    p.trig_l = std::min<uint8_t>(p.trig_l, 128);
    p.trig_r = std::min<uint8_t>(p.trig_r, 128);
    p.buttons &= (uint16_t)~(PAD_L | PAD_R);
}

// ---- Bank left and right, in the Arwing (arwing_bank.cpp) ----

void bank_filter(int port, PadState& p) {
    if (port < 0 || port > 3) return;
    if (!p.connected || in_force(port) != &g_ship) {
        arwing_bank::reset(port);
        return;
    }
    input_ports::Raw r;
    input_ports::raw(port, r);
    const Resolved res = resolve(g_ship, port);
    auto press = [&](int action) {
        arwing_bank::Press out;
        for (Control c : res.on[action]) {
            if (c == kLT || c == kRT) out = {c == kLT ? r.lt : r.rt, true};
            else if (held(r, c)) out = {1.0f, false};
        }
        return out;
    };
    arwing_bank::apply(port, p, press(kBankLeft), press(kBankRight));
}

const bool g_filtered = (input_ports::add_filter(half_triggers), input_ports::add_filter(filter),
                         input_ports::add_filter(bank_filter), true);

// ---- The vehicle's button, shown (issue #162) ----
//
// The game's prompt over a vehicle says "Press Z" and the game says nothing about getting out,
// so with Modern (or the vehicle action moved) the player can't tell which button does it. While
// a scheme is in force, the port says it in a hint line over the game: "X: get in" while the game
// offers a vehicle on foot (game_mode::vehicle_in_reach, the game's own "Press Z" state), and
// "X: get out" for a few seconds after getting into the Landmaster. The names are those printed
// on the port's controller (Xbox or PlayStation), or both families' with none known; on port 1
// the keyboard's key for the game's Z is added. It only draws: the game and the pad are as
// they were, so replays and netplay are untouched. With Original and no action moved, nothing
// is in force and nothing shows. SFASSAULT_HINTLOG=1 prints the hint each time it changes.

// The names controls.txt gives each control, for input_ports::source_label.
const char* const kSourceName[kControls] = {nullptr, "south", "east",  "west", "north",
                                            "lb",    "rb",    "lt",    "rt",   "l3",
                                            "r3",    "touchpad"};
const char* const kChoiceName[] = CONTROL_CHOICES;  // [c + 1]: the name for both families

// The controls an action is on, as the player's controller names them ("X", "Square", "X / Square").
std::string buttons_for(int port, const Resolved& res, int action) {
    std::string out;
    for (Control c : res.on[action]) {
        if (c == kNone) continue;
        if (!out.empty()) out += " or ";
        out += input_ports::controller_type(port) >= 0
                   ? input_ports::source_label(port, std::string("gamepad ") + kSourceName[c])
                   : kChoiceName[c + 1];
    }
    if (out.empty()) return out;
    if (port == 0)  // the keyboard drives port 1 and keeps the game's buttons: its key for Z
        for (const std::string& s : input_ports::sources(0, "Z", true)) {
            out += ", " + input_ports::source_label(0, s);
            break;
        }
    return out;
}

}  // namespace

// The button that Aim is on now, as the player's controller names it, for the game's pictures
// that name the scope's X (button_prompts.cpp): with Modern no button is X, and Aim holds the
// scope. "" when Aim is on nothing or no scheme is in force on foot.
std::string sfa_aim_button(int port) {
    if (in_force(port) != &g_foot) return "";
    const Control c = resolve(g_foot, port).on[kAim][0];
    return c == kNone ? "" : input_ports::source_label(port, std::string("gamepad ") + kSourceName[c]);
}

// The button that banks left, for the game's pictures that name L: with Two bank buttons no button
// is L. "" when Bank left is on nothing or no scheme is in force in the Arwing.
std::string sfa_bank_button(int port) {
    if (in_force(port) != &g_ship) return "";
    const Control c = resolve(g_ship, port).on[kBankLeft][0];
    return c == kNone ? "" : input_ports::source_label(port, std::string("gamepad ") + kSourceName[c]);
}

namespace {

constexpr double kExitHintSeconds = 4.0;

const char* vehicle_hint() {
    static std::string text;
    static game_mode::Mode last[4];
    static double entered[4];
    const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    text.clear();
    for (int port = 0; port < 4; port++) {
        const int player = game_mode::player_of_port(port);
        const game_mode::Mode m = game_mode::of_player(player);
        if (m == game_mode::Mode::Landmaster && last[port] != m) entered[port] = now;
        if (m != game_mode::Mode::None) last[port] = m;  // the pause screen keeps the time
        const Scheme* s = in_force(port);
        std::string line;
        if (s == &g_foot && game_mode::vehicle_in_reach(player)) {
            const std::string b = buttons_for(port, resolve(g_foot, port), kVehicle);
            if (!b.empty()) line = b + ": get in";
        } else if (s == &g_tank && now - entered[port] < kExitHintSeconds) {
            const std::string b = buttons_for(port, resolve(g_tank, port), 4);  // Get out
            if (!b.empty()) line = b + ": get out";
        }
        if (line.empty()) continue;
        if (!text.empty()) text += "\n";
        if (player > 0 && !netplay::wanted()) text += "Player " + std::to_string(player + 1) + ": ";
        text += line;
    }
    static const bool log = getenv("SFASSAULT_HINTLOG") != nullptr;  // for tests: each change
    static std::string logged;
    if (log && text != logged) {
        logged = text;
        fprintf(stderr, "[sfassault] hint at frame %u: %s\n", gx::g_frames_submitted.load(),
                text.empty() ? "(none)" : text.c_str());
    }
    return text.empty() ? nullptr : text.c_str();
}

const bool g_hint = (menu::hint(vehicle_hint), true);

}  // namespace
