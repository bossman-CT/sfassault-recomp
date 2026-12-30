// Modern controls on foot and in the Landmaster for new players, a one-time hint, and the
// Controls > Presets page (issue #173).
//
// Players who did not know the port has a Modern scheme played with the game's own on-foot
// controls. A new player now starts with Modern; a player who has played keeps what they have.
//
// - Who is new: a first start (settings::on_first_start: no settings.txt) with no memory card
//   in saves\ either. A v0.2.0 player who never opened the menu has no settings.txt, but has a
//   memory card, and keeps the game's controls. The settings' own defaults stay Original, so a
//   settings.txt that leaves a control line out keeps its meaning, and a replay (which starts
//   every AffectsGuest setting at its default, then takes the recording's values) is unchanged.
//   A replay is never a first start (the frontend says so before it reads the settings).
// - What a new player gets (kModern): Aiming Modern, Camera and Aim Free, both Modern button
//   layouts, and up looks up when aiming on foot and in the Landmaster (the flips over the
//   game's Invert Y Axis, YES by default). The values are written to the new settings.txt, so
//   the next start reads them from there. controls.dual_stick_default (below) comes with them.
// - Dual Stick (issue #209): every Modern control needs the game's Controller Setting "Dual
//   Stick", and the game starts a new profile and Guest on Single Stick. The setting
//   controls.dual_stick_default makes them start on Dual Stick: a first start turns it on, the
//   Modern preset turns it on and the Original preset turns it off. It is the value that three
//   stores in the game's code take (recomp/patches.txt: a new profile, the menu's working copy
//   of it, and Guest at boot), so nothing changes for a profile that exists: its Controller
//   Setting stays what the card holds, and the game's Options menu changes it as before. The
//   default is off, so a settings.txt without the line, and a replay, keep the game's value.
// - Online (issue #303) the setting is each player's own wish. The host's value counts for no
//   one: Guest and a new profile start on the game's Single Stick on both PCs, and mouse_aim.cpp
//   asks for Dual Stick in the pad of the player who wants it. Each PC reads its own value there.
// - The hint: the first time a player is on foot or in the Landmaster, the hint line says the
//   controls are Modern and where Original is, for kHintSeconds. If the controller setting is
//   not Dual Stick, which every Modern control needs, it says that instead (not while the mouse
//   aims: the game plays as Dual Stick then, mouse_aim.cpp). The
//   setting controls.modern_hint records it: pending after a first start, shown once shown.
//   The hint only draws: the game and the pad are as they were.
// - Controls > Presets: Modern and Original set all of the above together, and put each
//   moved on-foot and Landmaster action back on its layout's button.
//   SFASSAULT_PRESET=modern or original presses one of them at the start, for tests.
//   Keyboard and mouse is on the same page (keyboard_mouse.cpp).
//
// This file is in SOURCES before modern_buttons.cpp, so its hint comes before the vehicle
// hint there (the frontend shows the first hint that has text).
#include "game_mode.h"
#include "keyboard_mouse.h"
#include "menu.h"
#include "mouse_aim.h"
#include "runtime.h"
#include "settings.h"
#include "gx/render.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace {

struct Value { const char* key; double modern; };
// The Modern profile. Original is 0 for each (the settings' defaults).
const Value kModern[] = {
    {"controls.onfoot.scheme", 1},     {"controls.onfoot.camera", 1},     {"controls.onfoot.aim", 1},
    {"controls.onfoot.buttons", 1},    {"controls.landmaster.buttons", 1}, {"controls.onfoot.flip_y", 1},
    {"controls.landmaster.flip_y", 1},   {"controls.dual_stick_default", 1},
};
// The moved actions, which Modern and Original put back on the layout's buttons (0).
const char* const kActions[] = {
    "controls.onfoot.button.shoot",      "controls.onfoot.button.aim",      "controls.onfoot.button.weapon",
    "controls.onfoot.button.jump",       "controls.onfoot.button.roll",     "controls.onfoot.button.barrier",
    "controls.onfoot.button.scope",      "controls.onfoot.button.vehicle",  "controls.landmaster.button.shoot",
    "controls.landmaster.button.boost",  "controls.landmaster.button.hover", "controls.landmaster.button.roll",
    "controls.landmaster.button.exit",
};

// The Arwing's layout and moved actions (issue #294). Modern leaves them as they are: a new player
// starts with the game's own. Original puts them back.
const char* const kArwing[] = {
    "controls.arwing.buttons",           "controls.arwing.button.shoot",     "controls.arwing.button.bomb",
    "controls.arwing.button.boost",      "controls.arwing.button.brake",     "controls.arwing.button.bank_left",
    "controls.arwing.button.bank_right", "controls.arwing.button.bank",      "controls.arwing.button.land",
    "controls.arwing.button.exit",
};

const char* const kPath = "Controls/Presets";

enum Hint { kNone, kPending, kShown };
bool hidden() { return false; }
auto& s_hint = settings::choice("controls.modern_hint", kPath, "Modern controls hint", {"None", "Pending", "Shown"}, 0)
                   .help("Whether the one-time hint about the Modern controls is still to show (after a first "
                         "start) or was shown. Not in the menu.")
                   .visible_if(hidden);

// A profile's Controller Setting is in the menu's order: 0 Single Stick, 1 Dual Stick, 2 R Button
// Run. (The game maps it to the pilot's own numbering when a player takes the profile.)
constexpr uint32_t kProfileDualStick = 1;

// The game's Controller Setting for a new profile and for Guest (the patches at 8001CC3C,
// 8001CCB4 and 8001CD88 ask sfa_default_controller below). The guest thread reads it, so it
// is latched at a frame boundary and logged for replays. Off, the game keeps its own value.
auto& s_dual = settings::toggle("controls.dual_stick_default", kPath, "Dual Stick for Guest and new players")
                   .help("Guest and each new player profile start on the game's Dual Stick controller setting, "
                         "which the Modern controls need, instead of Single Stick. Guest takes it when the game "
                         "starts (Game > Reset); a profile takes it when you make it. A profile that exists keeps "
                         "its setting (Options > User Settings). Online, each player's own choice here counts for that "
                         "player, at once. New players start with this on.")
                   .flags(settings::AffectsGuest | settings::PerPlayer);

void set(const char* key, double v) {
    if (settings::Setting* s = settings::find(key)) s->set_value(v);
    else fprintf(stderr, "[sfassault] modern_default: no setting %s\n", key);
}

void apply(bool modern) {
    for (const Value& v : kModern) set(v.key, modern ? v.modern : 0);
    for (const char* key : kActions) set(key, 0);
    if (!modern)
        for (const char* key : kArwing) set(key, 0);
}

bool file_exists(const std::string& path) {
    if (FILE* f = fopen(path.c_str(), "rb")) {
        fclose(f);
        return true;
    }
    return false;
}

void first_start() {
    const std::string card = std::string(g_save_dir ? g_save_dir : "saves") + "/memcard_a.raw";
    if (file_exists(card)) {
        fprintf(stderr, "[sfassault] no settings.txt, but a memory card: the controls stay as they were\n");
        return;
    }
    apply(true);
    s_hint.set(kPending);
    set("controls.button_prompts", 1);  // button_prompts.cpp: the player's own buttons in the game's pictures
    fprintf(stderr, "[sfassault] first start: Modern controls on foot and in the Landmaster\n");
}

const bool g_first = (settings::on_first_start(first_start), true);

// ---- The hint ----

constexpr double kHintSeconds = 10.0;

// Whether any of the Modern schemes is still chosen (the flips are no scheme of their own).
bool modern_now() {
    for (const Value& v : kModern) {
        const settings::Setting* s = settings::find(v.key);
        if (s && s->type() == settings::Type::Choice && s->value() != 0) return true;
    }
    return false;
}

const char* hint() {
    static double until = 0;
    static std::string text;
    const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    if (until > 0) {
        if (now < until) return text.c_str();
        until = 0;
        return nullptr;
    }
    if (s_hint.get() != kPending) return nullptr;
    for (int port = 0; port < 4; port++) {
        const int player = game_mode::player_of_port(port);
        const game_mode::Mode m = game_mode::of_player(player);
        if (m != game_mode::Mode::OnFoot && m != game_mode::Mode::Landmaster) continue;
        s_hint.set(kShown);  // once, whatever comes of it: saved two seconds later
        if (!modern_now()) return nullptr;  // the player chose Original already
        if (game_mode::controls_of(player) == game_mode::Controls::DualStick || mouse_aim::asks(port, player, m))
            text = "Controls: Modern.\nFor the GameCube controls: F1 > Controls > Presets > Original.";
        else
            text = "Modern controls need the game's Dual Stick setting:\nOptions > User Settings > your player > "
                   "Controller Setting.\nFor the GameCube controls: F1 > Controls > Presets > Original.";
        fprintf(stderr, "[sfassault] modern controls hint at frame %u (%s)\n", gx::g_frames_submitted.load(),
                game_mode::name(game_mode::controls_of(player)));
        until = now + kHintSeconds;
        return text.c_str();
    }
    return nullptr;
}

// ---- Controls > Presets ----

void modern() {
    apply(true);
    if (s_hint.get() == kPending) s_hint.set(kShown);
}
void original() {
    apply(false);
    if (s_hint.get() == kPending) s_hint.set(kShown);
}

// For tests: SFASSAULT_PRESET=modern or original presses that button once, at the first frame
// drawn with the menu closed (the main thread, as the menu's buttons are).
const char* hint_or_press() {
    static bool pressed = false;
    if (!pressed) {
        pressed = true;
        if (const char* e = getenv("SFASSAULT_PRESET")) {
            const std::string which = e;
            if (which == "modern") modern();
            else if (which == "original") original();
            else if (which == "keyboard") keyboard_mouse::press();
            else if (which == "own_keys") keyboard_mouse::own_keys();
            fprintf(stderr, "[sfassault] SFASSAULT_PRESET=%s pressed\n", e);
        }
    }
    return hint();
}

const bool g_hint = (menu::hint(hint_or_press), true);

const bool g_page =
    (menu::note(kPath,
                "Sets the controls on foot and in the Landmaster together. Modern leaves the Arwing's buttons as they "
                "are. Each setting stays on its own page "
                "(Aiming, On foot, Landmaster), where you can change it after."),
     menu::button(kPath, "Modern", modern,
                  "On foot: Aiming Modern, Camera and Aim Free, the Modern button layout. In the Landmaster: the "
                  "Modern button layout. Up looks up when aiming on foot and in the Landmaster. Each moved action "
                  "goes back to its layout's button. Needs the game's Dual Stick controller setting (Options > User "
                  "Settings > your player > Controller Setting); this also makes Guest and new profiles start on it. New players start with these."),
     menu::button(kPath, "Original", original,
                  "The game's own controls on foot and in the Landmaster, as on the GameCube: Aiming, Camera, Aim "
                  "and the button layouts Original, also in the Arwing, no flip of up and down, and no moved actions. Guest and new profiles start on the game's own Single Stick."),
     keyboard_mouse::add_to_menu(), true);

}  // namespace

// Whether this PC's player wants Dual Stick for Guest: the player's own value, not the one that the guest
// reads, which online is the host's (mouse_aim.cpp).
bool sfa_guest_dual_wish() { return s_dual.value() != 0; }

// Called by the patches at 8001CC3C, 8001CCB4 and 8001CD88, where the game stores a new
// profile's or Guest's Controller Setting: `def` is its 0 (Single Stick). Guest thread. An online
// session and a replay of one (neutral_host) keep the game's 0 on both PCs.
extern "C" uint32_t sfa_default_controller(uint32_t def) {
    if (neutral_host() || !s_dual.get()) return def;
    static int logged = 0;
    if (logged++ < 4) fprintf(stderr, "[sfassault] a new profile or Guest starts on Dual Stick (Controller Setting)\n");
    return kProfileDualStick;
}
