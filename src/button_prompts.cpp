// The game's button pictures with the buttons of the player's own controller (issue #210).
// Controls > Button prompts: Original (the default) or Match my controller, which a first
// start turns on (modern_default.cpp).
//
// Every button the game names on the screen is painted into a picture: "PRESS Z RIDE", the
// "B BACK  A OK" of a menu's footer, the icon in a line of dialogue. button_table.h lists those
// pictures by content hash, with the place and the GameCube control of each button. The
// renderer asks pick() for a number at each draw of one (gx::render_set_texture_swap) and
// make() for the picture that number stands for: the game's own, with the port's badges
// (button_art.cpp) drawn over its buttons.
//
// - What a badge says: input_ports::prompt, so the key or button bound to the control now, on
//   the device the player used last, with the remapping and the Modern layouts in force. A
//   control that nothing presses keeps the game's button.
// - The scope's X on foot with Modern: no button is X there, and Aim holds the scope, so the
//   badge is Aim's button (sfa_aim_button). In the same way, L in the Arwing with Two bank
//   buttons is the button that banks left (sfa_bank_button).
// - Whose controller: in a match with a split screen, the player whose view the picture lies
//   in (view_of); else player 1. Online, the controller on this PC in every view.
//
// Only what the GPU samples changes: the game's memory, its textures there and the pad are as
// they were, so replays and netplay need nothing, and with Original each draw takes the
// game's own texture. The headset's views and the benchmark keep the game's pictures.
// SFASSAULT_PROMPTLOG=1 prints each picture as it appears on the screen, with its place and
// what the badges say. See docs/dev/button-prompts.md.
#include "button_art.h"
#include "button_table.h"
#include "cpu_screens.h"
#include "input_ports.h"
#include "mmu.h"
#include "netplay.h"
#include "settings.h"
#include "gx/render_gl.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

std::string sfa_aim_button(int port);   // modern_buttons.cpp
std::string sfa_bank_button(int port);  // modern_buttons.cpp

namespace {

using button_table::Picture;
using button_table::Whose;

auto& s_prompts =
    settings::choice("controls.button_prompts", "Controls", "Button prompts", {"Original", "Match my controller"}, 0)
        .help("The buttons in the game's own pictures (\"Press Z\", \"B Back\", \"A OK\"). Original: the "
              "GameCube's. Match my controller: the buttons or keys you play with, Xbox, PlayStation or keyboard "
              "names, as they are mapped now. The pictures follow the device you used last. The game's Controller "
              "Setting screens keep the GameCube controller.");

const bool g_log = getenv("SFASSAULT_PROMPTLOG") != nullptr;

// ---- What a badge says ----

struct Name {
    std::string text;  // as input_ports::prompt gives it; "" keeps the game's button
    bool key = false;
    bool operator==(const Name& o) const { return text == o.text && key == o.key; }
};

// A whole stick or the D-pad ("stick", "cstick", "dpad") by what its four directions are on: a
// stick of the controller, the arrow keys or four letters. "" for any other mix, and for the
// D-pad, which looks the same on every controller.
Name stick_name(int port, const std::string& control) {
    std::string all, one[4];
    static const char* const kWays[4] = {"_up", "_left", "_down", "_right"};
    for (int i = 0; i < 4; i++) {
        bool key = false;
        one[i] = input_ports::prompt(port, (control + kWays[i]).c_str(), &key);
        if (!key) {
            for (const char* stick : {"Left stick", "Right stick"})
                if (one[i].compare(0, strlen(stick), stick) == 0) return {stick, false};
            return {};
        }
        all += one[i];
    }
    if (all == "UpLeftDownRight") return {"Arrows", true};
    return all.size() == 4 ? Name{all, true} : Name{};
}

Name name_of(int port, const char* control) {
    if (strstr(control, "stick") || !strcmp(control, "dpad")) return stick_name(port, control);
    Name n;
    n.text = input_ports::prompt(port, control, &n.key);
    const bool x = !strcmp(control, "X");
    if (x || !strcmp(control, "L")) {
        // Start is on both devices whatever the mapping, so it says which one the player uses.
        bool keys = false;
        input_ports::prompt(port, "start", &keys);
        if (!keys && input_ports::controller_type(port) >= 0 && (n.text.empty() || n.key)) {
            const std::string other = x ? sfa_aim_button(port) : sfa_bank_button(port);
            if (!other.empty()) n.text = other, n.key = false;
        }
    }
    if (n.text.empty()) n.key = false;
    return n;
}

// The names once a frame: a picture is often drawn in several pieces, and by several views.
const Name& name_now(int port, const char* control) {
    static std::map<std::string, Name> names[4];
    static uint32_t frame = UINT32_MAX;
    const uint32_t now = gx::present_count();
    if (now != frame) {
        frame = now;
        for (auto& n : names) n.clear();
    }
    auto it = names[port].find(control);
    if (it == names[port].end()) it = names[port].emplace(control, name_of(port, control)).first;
    return it->second;
}

// ---- Whose view a picture lies in ----

constexpr uint32_t kViews = 0x802A2CB3;      // byte: the views of the split screen (cpu_screens.cpp)
constexpr uint32_t kViewArray = 0x8029B2F0;  // + 0xBC * view: its size (+0x18, +0x1C) and centre (+0x24, +0x28)
constexpr uint32_t kViewSize = 0xBC;

float peekf(uint32_t a) {
    uint32_t v = 0;
    vm_peek32(a, &v);
    float f;
    memcpy(&f, &v, 4);
    return f;
}

int view_of(float x, float y) {
    if (const int own = cpu_screens::shown_player(); own >= 0) return own;
    uint32_t word = 0;
    vm_peek32(kViews & ~3u, &word);
    const int views = (int)(word >> (24 - 8 * (kViews & 3)) & 0xFF);
    if (views < 2 || views > 4) return 0;
    for (int v = 0; v < views; v++) {
        const uint32_t e = kViewArray + kViewSize * v;
        const float w = peekf(e + 0x18), h = peekf(e + 0x1C), cx = peekf(e + 0x24), cy = peekf(e + 0x28);
        if (std::fabs(x - cx) <= 0.5f * w && std::fabs(y - cy) <= 0.5f * h) return v;
    }
    return 0;
}

// ---- The renderer's questions ----

const Picture* find(uint64_t hash) {
    for (const Picture& p : button_table::kPictures)
        if (p.hash == hash) return &p;
    return nullptr;
}

// The pictures' names so far: number n is g_names[n - 1], one name for each button in the
// picture. The same names always give the same number.
using Names = std::vector<Name>;
std::vector<Names> g_names;

uint32_t number_of(const Names& n) {
    for (size_t i = 0; i < g_names.size(); i++) {
        if (g_names[i] == n) return (uint32_t)i + 1;
    }
    g_names.push_back(n);
    return (uint32_t)g_names.size();
}

void log(const gx::TextureSwapDraw& d, const char* name, int port, const Names& n) {
    struct Seen { uint32_t frame = 0; std::string said; };
    static std::map<uint64_t, Seen> seen;
    const uint32_t frame = gx::present_count();
    Seen& s = seen[d.hash ^ (uint64_t)port];
    std::string say;
    for (const Name& one : n)
        say += (say.empty() ? "" : " | ") + (one.text.empty() ? "-" : one.text) + (one.key ? " (key)" : "");
    if (s.frame == 0 || frame > s.frame + 60 || say != s.said)
        fprintf(stderr, "[prompts] frame %u: %s at %.0f,%.0f to %.0f,%.0f, player %d: %s\n", frame, name, d.x0, d.y0,
                d.x1, d.y1, port + 1, say.empty() ? "as the game has it" : say.c_str());
    s.frame = frame;
    s.said = say;
}

uint32_t pick(const gx::TextureSwapDraw& d) {
    const bool on = s_prompts.get() == 1;
    if (!on && !g_log) return 0;
    const Picture* p = find(d.hash);
    Names n;
    int port = 0;
    if (p) {
        const float x = 0.5f * (d.x0 + d.x1), y = 0.5f * (d.y0 + d.y1);
        port = netplay::port_of_channel(p->whose == Whose::View ? view_of(x, y) : 0);
        if (on)
            for (int s = 0; s < p->count; s++) n.push_back(name_now(port, p->spots[s].control));
    }
    if (g_log) {
        const char* name = p ? p->name : "";
        for (const auto& w : button_table::kWatched)
            if (w.hash == d.hash) name = w.name;
        log(d, name, port, n);
    }
    for (const Name& one : n)
        if (!one.text.empty()) return number_of(n);
    return 0;
}

bool make(uint32_t number, uint64_t hash, uint32_t w, uint32_t h, const uint32_t* texels, uint32_t scale,
          std::vector<uint32_t>& out) {
    const Picture* p = find(hash);
    if (!p || p->w != w || p->h != h || number == 0 || number > g_names.size()) return false;
    const Names& n = g_names[number - 1];
    button_art::Canvas c = button_art::enlarge(texels, w, h, scale);
    for (int s = 0; s < p->count && s < (int)n.size(); s++) {
        if (n[s].text.empty()) continue;
        const button_table::Spot& spot = p->spots[s];
        button_art::Rect r = spot.at;
        if (spot.background == button_table::kCell) r = {r.x - 1.5f, r.y, r.w + 3, r.h};
        if (spot.background != button_table::kNone) button_art::erase(c, scale, r, spot.background);
        button_art::draw(c, scale, spot.at, button_art::badge_for(n[s].text, n[s].key));
    }
    out = std::move(c.px);
    return true;
}

const bool g_installed = [] {
    static std::vector<uint64_t> hashes;  // the renderer keeps the pointer
    for (const Picture& p : button_table::kPictures) hashes.push_back(p.hash);
    if (g_log)
        for (const auto& w : button_table::kWatched) hashes.push_back(w.hash);
    gx::TextureSwap swap;
    swap.hashes = hashes.data();
    swap.count = (unsigned)hashes.size();
    swap.pick = pick;
    swap.make = make;
    gx::render_set_texture_swap(swap);
    return true;
}();

}  // namespace
