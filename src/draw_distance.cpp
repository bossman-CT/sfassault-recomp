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
// code; every read goes through sfassault_draw_range (recomp/patches.txt), which gives the
// value times the setting. The game's stores are untouched. A model past the original
// distance is drawn only while the frame's display-list buffer has room to spare, so the extra
// models can never overflow it (the game never checks).
//
// Drawing more is still more work for the guest's CPU, and the game's timing follows its CPU
// time: a heavy scene that no longer fits its frame shifts what happens after it. So the
// setting is one the guest sees, latched at a frame boundary and logged in the input log,
// and a replay draws at the distance it was recorded with. Its default is Original, which
// is what every recording made before it existed was made with.
//
// See docs/dev/draw-distance.md.
#include "runtime.h"
#include "settings.h"

#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

// 1 is the original; each step multiplies the distance; the last step, Unlimited, puts it far
// beyond the farthest thing the game can draw (its far plane is 50,000 units), so no
// distance limit or fade is left.
constexpr float kUnlimitedStep = 9.0f;
constexpr double kUnlimitedFactor = 1000.0;

void relabel(float v);

auto& s_distance = settings::slider("graphics.draw_distance", "Graphics/Rendering", "Draw distance", 1.0f, 1.0f,
                                    kUnlimitedStep)
                       .step(1.0)
                       .format("Original")
                       .flags(settings::AffectsGuest)
                       .help("How far away the game draws ships, enemies and scenery, and where they fade in. "
                             "Original is the game's own distance, where Star Wolf's fighters and distant objects "
                             "appear late. 2x to 8x multiply it. Unlimited draws everything the level has loaded, "
                             "with no fade. Higher values cost more GPU time, and in the heaviest scenes the extra "
                             "work can run past a frame of the console's CPU time, which costs the game a frame "
                             "there.")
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
// replay's log says, to compare a recording's frames at another distance (the replay may then
// part from the recording in heavy scenes; see the top).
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

// The display-list buffer the game builds each frame's draws in (see the top): which half is
// this frame's (sda-26624), the write state whose +8 is where the next list goes (sda-26160),
// and the top of the half's queue nodes, which grow down to meet the lists (+40 in the table
// at 0x802FB050). The free space is what lies between, as fn_801752A4 works it out; a half
// is half the size given at boot (sda-26392).
constexpr uint32_t kHalfIndex = 0x80386920u, kWriteState = 0x80386AF0u, kTotalSize = 0x80386A08u;
constexpr uint32_t kQueueTable = 0x802FB050u;
bool in_ram(uint32_t a) { return a >= 0x80000000u && a < 0x81800000u; }

// A model beyond the original distance is drawn only while a frame's half still has this
// share of its room free. The heaviest frames at the original distance leave far more than
// that (docs/dev/draw-distance.md), so the extra models never take the room the game's own
// models need, and a frame cannot overflow the buffer.
constexpr double kKeepFree = 0.5;

uint32_t g_min_free = 0xFFFFFFFFu, g_half = 0;
uint64_t s_regions;  // uncounted regions opened (below)

bool room_for_more() {
    const uint32_t state = mem_r32(kWriteState);
    const uint32_t half = mem_r32(kTotalSize) / 2;
    if (!in_ram(state) || half == 0) return false;
    const uint32_t cur = mem_r32(state + 8);
    const uint32_t top = mem_r32(kQueueTable + (mem_r32(kHalfIndex) & 1) * 4 + 40);
    if (!in_ram(cur) || !in_ram(top) || top < cur) return false;
    const uint32_t free = top - cur;
    if (free < g_min_free) g_min_free = free;
    g_half = half;
    return free > half * kKeepFree;
}

// SFASSAULT_DRAW_DISTANCE_LOG=1: the least free room in the buffer over each 600 frames.
bool getenv_log() {
    static const bool on = getenv("SFASSAULT_DRAW_DISTANCE_LOG") != nullptr;
    return on;
}
struct Log {
    Log() {
        if (!getenv_log()) return;
        settings::on_guest_frame([](uint32_t frame) {
            if (frame % 600 || g_min_free == 0xFFFFFFFFu) return;
            fprintf(stderr,
                    "[draw distance] frame %u: least free %u of %u bytes (%.0f%%), %llu models drawn uncounted, "
                    "%llu back-edges\n",
                    frame, g_min_free, g_half, g_half ? 100.0 * g_min_free / g_half : 0.0,
                    (unsigned long long)s_regions, (unsigned long long)clock_uncounted_edges());
            g_min_free = 0xFFFFFFFFu;
        });
    }
} s_log;

// Free extra drawing. A model the game would not draw at its own distance, drawn only
// because of the setting, is drawn in an uncounted region (gcn-recomp,
// clock_uncounted_until_return): its drawing costs no guest time, so every frame keeps the
// console's timing and a recording replays the same at any setting.
//
// The decision is made where the game turns a model's distance into its share of the range
// (fn_80068C7C, and fn_80070BD0 for one caller; recomp/patches.txt). Both are pure: they read
// the camera and the model's position, write only below their own stack frame, and take no
// back-edge, so they cost no guest time either way. On entry the function is run a first
// time on a copy of the CPU at the original distance (s_shadow). fn_80068C7C mostly gets
// its range from its caller, which worked it out from the reads below: a multiple of the
// distance plus a multiple of the offset, both scaled by the same factor, so the original
// range is the one passed divided by that factor. On the way out, if the real share draws
// the model (0 to 1) and the original one would not have, the region opens for the rest of
// that model's drawing: to the return of the function that asked. When that is one of the
// two helpers that only pass a share on (fn_80070C78, the range for a draw callback, and
// fn_80068ABC, a visible-or-not), it is the helper's caller instead. A model the original
// distance draws, faded or not, is counted as it always was.
CPU s_copy;
bool s_shadow;
struct Pending {
    bool on;
    double original;
    uint32_t sp, lr;
} s_pending;
double s_last_factor = 1.0;  // what the latest read was multiplied by

// Where fn_80070C78's and fn_80068ABC's calls of fn_80068C7C return.
bool passes_share_on(uint32_t lr) { return lr == 0x80070CACu || lr == 0x80068B34u || lr == 0x80068B50u; }

bool drawn(double share) { return share >= 0.0 && share < 1.0; }

}  // namespace

// range_arg: the function takes its range in f2 when that is above 0 (fn_80068C7C).
extern "C" void sfassault_share_enter(CPU* c, void (*fn)(CPU*), int range_arg) {
    s_pending.on = false;
    if (s_shadow || factor() == 1.0 || !clock_is_virtual()) return;
    // The registers are all the function reads or writes; spr[] and the rest are left as
    // the last copy had them.
    memcpy(&s_copy, c, offsetof(CPU, spr));
    s_copy.host = c->host;
    if (range_arg && s_copy.f[2].d > 0.0 && s_last_factor != 1.0) {
        const double r = s_copy.f[2].d / s_last_factor;
        s_copy.f[2].d = r;
        s_copy.ps1[2] = r;
    }
    s_shadow = true;
    const uint64_t count = g_vcount;
    fn(&s_copy);
    g_vcount = count;
    s_shadow = false;
    s_pending = {true, s_copy.f[1].d, c->r[1], c->lr};
}

extern "C" void sfassault_share_done(CPU* c) {
    if (s_shadow || !s_pending.on) return;
    s_pending.on = false;
    if (!drawn(c->f[1].d) || drawn(s_pending.original)) return;
    const uint32_t frame = passes_share_on(s_pending.lr) ? mem_r32(s_pending.sp) : s_pending.sp;
    clock_uncounted_until_return(c, frame);
    s_regions++;
}

// The game's reads of the draw distance and its offset (recomp/patches.txt), all in model
// draw code: returns what the code is to use instead. At Original that is the value itself,
// and the buffer is not looked at.
extern "C" double sfassault_draw_range(double v) {
    if (s_shadow) return v;
    const double f = factor();
    if (f == 1.0) {
        if (getenv_log()) room_for_more();
        return v;
    }
    s_last_factor = room_for_more() ? f : 1.0;
    return v * s_last_factor;
}
