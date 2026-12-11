// Draw distance (issues #76, #28): Graphics > Rendering > Draw distance.
//
// The game draws a model only within a range of the camera, and fades it out over the last
// fifth of that range: full strength up to 0.8 of it, nothing at it and beyond. The range is
// a per-object factor (1 for the fighters) times a scene-wide distance the game works out
// every frame from the camera's field of view, the number of players and the mission
// (fn_80071054). In the mission 3 space battle that distance runs between about 100 and 300
// units while Star Wolf fights 200 to 400 units out, so their fighters are not drawn at all
// until they come close, and pop in when they do; everything else fades in late the same way.
// That is the original game's behaviour, not a fault of the port.
//
// The scene-wide distance and an offset added to it live in two variables (sda-29516,
// 0x80385DD4, and sda-29512, 0x80385DD8). The game reads them at 23 places, all in model draw
// code; every read goes through sfassault_draw_range (recomp/patches.txt). The game's own pass
// reads the game's value at every setting and draws what it drew on the console, at the same
// cost; the models only the setting adds are drawn in the second pass (second_pass.h), off the
// guest's clock, while the frame's display-list buffer has room to spare. So the game keeps the
// console's timing at any setting, and a recording replays the same.
//
// See docs/dev/draw-distance.md.
#include "runtime.h"
#include "second_pass.h"
#include "settings.h"

#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace {

// 1 is the original; each step multiplies the distance; the last step, Unlimited, puts it far
// beyond the farthest thing the game can draw (its far plane is 50,000 units), so no
// distance limit or fade is left.
constexpr float kUnlimitedStep = 9.0f;
constexpr double kUnlimitedFactor = 1000.0;

void relabel(float v);

// The default is 2x. The second pass keeps the game's timing at any value. At 2x the
// display-list buffer's guard holds back the extra drawing in about 1% of frames (2,415 of a
// missions 6-10 recording, none on Fortuna), where it draws less than asked but never less
// than Original.
constexpr float kDefaultStep = 2.0f;
// Unlimited isn't offered yet: in the final mission a model drew past the buffer even with
// the pass undone (a fault at frame ~81000 of a missions 6-10 recording; issue #76). It is
// still there for testing, with SFASSAULT_DRAW_DISTANCE=9.
constexpr float kShownMax = 8.0f;

auto& s_distance = settings::slider("graphics.draw_distance", "Graphics/Rendering", "Draw distance", kDefaultStep,
                                    1.0f, kShownMax)
                       .step(1.0)
                       .format("Original")
                       .flags(settings::AffectsGuest)
                       .help("How far away the game draws ships, enemies and scenery, and where they fade in. "
                             "Original is the game's own distance, where Star Wolf's fighters and distant objects "
                             "appear late. 2x to 8x multiply it. Higher values cost more GPU time; the game itself "
                             "runs the same at any value.")
                       .on_change(relabel);

const char* format_for(float v) {
    if (v <= 1.0f) return "Original";
    if (v >= kUnlimitedStep) return "Unlimited";
    return "%.0fx";
}
void relabel(float v) { s_distance.format(format_for(v)); }

// The value loaded from settings.txt gets its label before the menu first shows it.
struct Label {
    Label() {
        settings::on_guest_frame([](uint32_t) {
            static bool done;
            if (!done) { done = true; relabel(s_distance.get()); }
        });
    }
} s_label;

// For testing: SFASSAULT_DRAW_DISTANCE=<1 to 9> draws at that step whatever the setting or a
// replay's log says, to compare a recording's frames at another distance.
float forced() {
    static const float v = [] {
        const char* e = getenv("SFASSAULT_DRAW_DISTANCE");
        return e ? (float)atof(e) : 0.0f;
    }();
    return v;
}

double factor() {
    const float v = forced() > 0.0f ? forced() : s_distance.get();
    if (v >= kUnlimitedStep) return kUnlimitedFactor;
    return v < 1.0f ? 1.0 : (double)v;
}

// Free extra drawing. The game's own draw pass runs exactly as on the console: every read of
// the distance gives the game's own value, so it draws and pays for what it always did. The
// models only the setting draws are drawn in the second pass (second_pass.h), which costs no
// guest time, so every frame keeps the console's timing and a recording replays the same at
// any setting.
//
// The decision is made where the game turns
// a model's distance into its share of the range (fn_80068C7C, and fn_80070BD0 for one
// caller). Both are pure: they read the camera and the model's position, write only below
// their own stack frame, and take no back-edge. So on entry each is first run on a copy of
// the CPU (s_shadow), which costs nothing, at the other distance:
//
// - In the game's own pass, at the setting's distance. When that would draw a model the
//   game's distance leaves out, its object goes on a list for the second pass.
// - In the second pass, which calls the listed objects' callbacks again when fn_8003CA20 is
//   done, at the game's own distance. When that draws the model, the first pass drew it, and
//   the second pass is told it is out of range. Only the models the setting adds are drawn.
//
// fn_80068C7C mostly gets its range from its caller, worked out from the reads: a multiple of
// the distance plus a multiple of the offset, so the range at another distance is the one
// passed times the ratio of the two.
//
// A model the game draws faded (0.8 to 1 of its range) costs the game another amount than one
// at full strength (almost faded out, it is skipped), so the game's own pass draws it faded,
// as on the console, and the second pass draws it again at full strength. The faded copy
// blends over the full one, which looks the same.
CPU s_copy;
bool s_shadow;
double s_shadow_scale = 1.0;  // what the shadow's reads are multiplied by
double s_pending = -1.0;      // the shadow's share
bool s_pending_on;
double s_last_factor = 1.0;   // what the second pass's latest read was multiplied by

bool drawn(double share) { return share >= 0.0 && share < 1.0; }

// The fade (fn_80070B80): full strength below 0.8 of the range, (1 - share) x 5 from there.
constexpr double kFadeFrom = 0.8;

}  // namespace

// range_arg: the function takes its range in f2 when that is above 0 (fn_80068C7C).
extern "C" void sfassault_share_enter(CPU* c, void (*fn)(CPU*), int range_arg) {
    s_pending_on = false;
    if (s_shadow) return;
    if (FILE* t = second_pass::trace()) fprintf(t, "S %08X %llu\n", c->lr, (unsigned long long)g_vcount);
    const double f = factor();
    if (f == 1.0 || !clock_is_virtual()) return;
    // In the game's own pass, a share asked outside a callback of fn_8003CA20 draws nothing more.
    if (!second_pass::running() && !second_pass::current_object()) return;
    // The share at the other distance. The registers are all the function reads or writes.
    memcpy(&s_copy, c, offsetof(CPU, spr));
    s_copy.host = c->host;
    s_shadow_scale = second_pass::running() ? 1.0 : f;
    const double ratio = second_pass::running() ? 1.0 / s_last_factor : f;
    if (range_arg && s_copy.f[2].d > 0.0 && ratio != 1.0) {
        const double r = s_copy.f[2].d * ratio;
        s_copy.f[2].d = r;
        s_copy.ps1[2] = r;
    }
    s_shadow = true;
    const uint64_t count = g_vcount;
    fn(&s_copy);
    g_vcount = count;
    s_shadow = false;
    s_pending = s_copy.f[1].d;
    s_pending_on = true;
}

extern "C" void sfassault_share_done(CPU* c) {
    if (s_shadow) return;
    if (FILE* t = second_pass::trace()) fprintf(t, "D %.4f\n", c->f[1].d);
    if (!s_pending_on) return;
    s_pending_on = false;
    if (second_pass::running()) {
        // The game's own pass drew this one at full strength.
        if (drawn(s_pending) && s_pending < kFadeFrom) {
            c->f[1].d = -1.0;
            c->ps1[1] = -1.0;
        }
        return;
    }
    const double own = c->f[1].d;
    if (drawn(own) && own < kFadeFrom) return;   // full strength either way
    if (!drawn(s_pending) || s_pending >= (drawn(own) ? kFadeFrom : 1.0)) return;  // nothing more to draw
    second_pass::mark(second_pass::kDrawDistance);
}

// The game's reads of the draw distance and its offset (recomp/patches.txt), all in model
// draw code: returns what the code is to use instead. The game's own pass gets the value
// itself; the second pass gets it times the setting, while the display-list buffer has room.
extern "C" double sfassault_draw_range(double v) {
    if (s_shadow) return v * s_shadow_scale;
    if (!second_pass::running()) {
        if (second_pass::logging()) second_pass::room_for_more();  // for its log of the free room
        return v;
    }
    s_last_factor = second_pass::room_for_more() ? factor() : 1.0;
    return v * s_last_factor;
}

// fn_80088B00 lays its models out on a grid of cells around the camera, as many each way as
// the distance (read at 0x80088F78) allows: the cells grow as its cube, and there is no end of
// the grid to reach, so Unlimited (x1000) would be a billion times the cells and never finish.
// That read is held to kGridMax times the game's distance.
constexpr double kGridMax = 3.0;
extern "C" double sfassault_draw_range_grid(double v) {
    if (s_shadow) return v * (s_shadow_scale < kGridMax ? s_shadow_scale : kGridMax);
    if (!second_pass::running()) return sfassault_draw_range(v);
    const double f = second_pass::room_for_more() ? factor() : 1.0;
    s_last_factor = f < kGridMax ? f : kGridMax;
    return v * s_last_factor;
}
