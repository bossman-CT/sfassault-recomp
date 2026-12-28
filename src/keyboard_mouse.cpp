// Controls > Presets > Keyboard and mouse (issue #297): the keys that a player of PC games expects,
// and the mouse aims in every mode.
//
// The port's own keys follow the GameCube pad (X is A, Z is B, the arrow keys are the control stick),
// so the keys that walk and the keys that act lie apart, and the mouse was off. They stay as they
// are for a player who does not press the button. The button:
//
// - binds kKeys on port 1, as Controls > Remap does (input_map_menu_set: controls.txt's menu block),
//   so the player can change each key there after that;
// - turns Mouse aiming on for on foot, the Landmaster and the Arwing (mouse_aim.cpp). On foot and
//   in the Landmaster the game plays as Dual Stick then, with every controller setting;
// - turns the button prompts on, so that the game's pictures show the keys.
//
// A player taps roll often, so it is not on Shift: Windows asks about Sticky Keys after five taps of
// Shift. Left Ctrl goes with each of W, A, S and D.
//
// One key gives one of the pad's controls in every mode, since the game has one pad. What each does
// is in kKeys, and the mouse's buttons are in vehicle_aim.cpp. Return (Start) and I, J, K, L (the
// D-pad) stay as they are.
//
// "The port's own keys" takes the lines away again and turns Mouse aiming off.
//
// SFASSAULT_PRESET=keyboard or own_keys presses one of the buttons at the start, for tests
// (modern_default.cpp).
#include "keyboard_mouse.h"
#include "input_map.h"
#include "menu.h"
#include "settings.h"

#include <cstdio>
#include <string>

namespace keyboard_mouse {
namespace {

const char* const kPath = "Controls/Presets";

struct Key { const char *target, *source; };
const Key kKeys[] = {
    {"stick_up", "key W"},              // walk, drive, dive
    {"stick_left", "key A"},
    {"stick_down", "key S"},
    {"stick_right", "key D"},
    {"Y", "key Space"},                 // jump, hover, boost
    {"L", "key \"Left Ctrl\""},         // roll
    {"R", "key Q"},                     // brake; shoot, as the mouse's left button does
    {"A", "key E"},                     // switch weapons, boost, shoot; confirm in the menus
    {"B", "key C"},                     // barrier, boost, bomb; back in the menus
    {"X", "key \"Left Shift\""},        // scope, boost, land
    {"Z", "key F"},                     // get in and out
    {"cstick_up", "key Up"},            // loop
    {"cstick_down", "key Down"},        // turn back
    {"cstick_left", "key Left"},
    {"cstick_right", "key Right"},
};
const char* const kMouse[] = {"controls.onfoot.mouse", "controls.landmaster.mouse", "controls.arwing.mouse"};

std::string g_message;

void set(const char* key, double v) {
    if (settings::Setting* s = settings::find(key)) s->set_value(v);
    else fprintf(stderr, "[sfassault] keyboard_mouse: no setting %s\n", key);
}

void bind(bool on) {
    g_message.clear();
    for (const Key& k : kKeys) {
        std::string err;
        if (!input_map_menu_set(0, k.target, on ? k.source : "", true, &err) && g_message.empty())
            g_message = std::string("Controls: ") + err + ".";
    }
    if (!g_message.empty()) fprintf(stderr, "[sfassault] keyboard_mouse: %s\n", g_message.c_str());
}

const char* message() { return g_message.empty() ? nullptr : g_message.c_str(); }

}  // namespace

void press() {
    bind(true);
    for (const char* key : kMouse) set(key, 1);
    set("controls.button_prompts", 1);
}

void own_keys() {
    bind(false);
    for (const char* key : kMouse) set(key, 0);
}

void add_to_menu() {
    menu::note(kPath, "Player 1 on the keyboard:");
    menu::button(kPath, "Keyboard and mouse", press,
                 "W, A, S and D move. The mouse aims on foot, in the Landmaster and in the Arwing, and its left button "
                 "shoots. Space: jump, hover, boost in the Arwing. Ctrl: roll. Q: brake. E: switch weapons, and confirm in the "
                 "menus. C: barrier, bomb, and back in the menus. Shift: boost in the Landmaster, scope, land. F: get in and out. "
                 "Up and Down: loop and turn back. Enter: pause. Change each key in Controls > Remap. Works with every "
                 "Controller Setting.");
    menu::button(kPath, "The port's own keys", own_keys,
                 "Player 1 gets the port's own keys for these controls (arrow keys, X, Z, C, S, D, Q, W), and "
                 "Mouse aiming goes off on foot, in the Landmaster and in the Arwing. The other keys and the controller stay.");
    menu::note(kPath, message);
}

}  // namespace keyboard_mouse
