// Widescreen culling (issue #94): the joints the game leaves out because they lie outside its
// 4:3 view, drawn when they lie within the wide frame.
//
// The game draws a model's joints only where their bounding spheres lie inside its view:
// fn_80180D0C builds the view's four side planes from the projection, and the model drawing
// tests each sphere against them and against the near and far planes (recomp/patches.txt lists
// the seven tests). Its view is 4:3, so at 16:9 a joint lying only in the strips widescreen adds
// is never drawn: buildings and scenery at the far left and right edges are missing.
//
// Widening the game's own planes draws them, but drawing more costs guest time, and the run
// then parts from the console's timing and from its recordings. So the game's planes and its
// test are left as they are, and the joints are drawn in the second pass (second_pass.h):
//
// - In the game's own pass, a joint the game culls is tested again here against the same
//   planes, with the left and right ones swapped for the wide frame's. If only the 4:3 side
//   planes cull it, the object is marked for the second pass. Nothing the game sees changes.
// - In the second pass, the test says "drawn" for exactly those joints, and "culled" for every
//   joint the game's pass drew, so nothing is drawn twice. An object draw distance marked (one
//   the game didn't draw, or drew faded) is drawn whole, to the wide frame's edges.
//
// The factor is the shown aspect over 4:3. A 2-player solo view (cpu_screens.h, #188) shows
// the half view over the whole frame, so it doubles the factor.
// At 4:3 (widescreen off), with no solo view, nothing is marked and every verdict is the game's.
// SFASSAULT_WIDE_CULL=0 turns it off at widescreen, to compare; SFASSAULT_WIDE_CULL_LOG=1 prints
// counts every 600 frames. See docs/dev/widescreen.md.
#include "wide_cull.h"

#include "cpu_screens.h"
#include "draw_distance.h"
#include "gx/render_gl.h"
#include "runtime.h"
#include "second_pass.h"
#include "settings.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

// The view's side planes as fn_80180D0C leaves them, in view space: plane i's x, y, z and w
// at +4i, +16+4i, +32+4i and +48+4i. Planes 0 and 2 are the left and right ones, 1 and 3 the
// bottom and top. A point lies outside a plane when its distance is at least the radius.
constexpr uint32_t kPlanes = 0x802FA0F0u;
// The view matrix the tests use, the same layout: a point's view-space x, y and z are its dot
// products with columns 0, 1 and 2 (plus +48, +52, +56).
constexpr uint32_t kView = 0x802FA3C0u;
constexpr uint32_t kMode = 0x80385938u;  // sda-30696: 2 when the tests check the whole view
constexpr uint32_t kNear = 0x803868F4u;  // sda-26668: culled when view z - radius >= it
constexpr uint32_t kFar = 0x803868F0u;   // sda-26672: culled when view z + radius <= it
// The camera fn_80068C7C tests a model's sphere against (sda-32656), and the cone's words in it:
// the sine and cosine of its half-angle across, and the ratio that gives its height
// (fn_800182F0 sets all three).
constexpr uint32_t kCamera = 0x80385190u;
constexpr uint32_t kConeSin = 148, kConeCos = 152, kConeRatio = 32;

float rf(uint32_t a) {
    const uint32_t u = mem_r32(a);
    float f;
    memcpy(&f, &u, 4);
    return f;
}
void wf(uint32_t a, float f) {
    uint32_t u;
    memcpy(&u, &f, 4);
    mem_w32(a, u);
}

// The aspect of the picture the game's view is shown in: the frame's, times the factor a
// 2-player match against a CPU widens player 1's half view by (cpu_screens.h).
float view_aspect() { return gx::render_aspect() * cpu_screens::widen(); }

bool enabled() {
    static const bool on = [] {
        const char* e = getenv("SFASSAULT_WIDE_CULL");
        return !(e && e[0] == '0');
    }();
    return on;
}
bool logging() {
    static const bool on = getenv("SFASSAULT_WIDE_CULL_LOG") != nullptr;
    return on;
}

// The wide frame's left and right planes (x, y, z, w), worked out with the game's.
bool s_valid;
float s_wide[2][4];

// Counts for the log.
uint64_t s_tested, s_marked, s_drawn, s_mismatch, s_widened;

float plane_distance(const float p[4], const float v[3]) { return p[0] * v[0] + p[1] * v[1] + p[2] * v[2] + p[3]; }
float game_plane_distance(int i, const float v[3]) {
    const float p[4] = {rf(kPlanes + 4 * i), rf(kPlanes + 16 + 4 * i), rf(kPlanes + 32 + 4 * i), rf(kPlanes + 48 + 4 * i)};
    return plane_distance(p, v);
}

struct Verdict {
    bool game;  // the game's planes leave it in view (this test's own reckoning of it)
    bool wide;  // the wide frame's planes leave it in view
};

Verdict test(uint32_t sphere) {
    const float c[3] = {rf(sphere), rf(sphere + 4), rf(sphere + 8)};
    const float r = rf(sphere + 12);
    float v[3];
    for (int k = 0; k < 3; k++)
        v[k] = rf(kView + 4 * k) * c[0] + rf(kView + 16 + 4 * k) * c[1] + rf(kView + 32 + 4 * k) * c[2] + rf(kView + 48 + 4 * k);
    const bool depth = v[2] - r < rf(kNear) && v[2] + r > rf(kFar);
    const bool vertical = game_plane_distance(1, v) < r && game_plane_distance(3, v) < r;
    const bool sides = game_plane_distance(0, v) < r && game_plane_distance(2, v) < r;
    const bool wide_sides = plane_distance(s_wide[0], v) < r && plane_distance(s_wide[1], v) < r;
    return {depth && vertical && sides, depth && vertical && wide_sides};
}

bool active() {
    return enabled() && s_valid && view_aspect() > 4.0f / 3.0f + 1e-3f && mem_r32(kMode) == 2;
}

struct Log {
    Log() {
        if (!logging()) return;
        settings::on_guest_frame([](uint32_t frame) {
            if (frame % 600) return;
            fprintf(stderr, "[wide cull] frame %u: %llu culled joints tested, %llu objects marked, %llu joints drawn in the second pass, %llu verdicts unlike the game's, %llu view tests widened\n",
                    frame, (unsigned long long)s_tested, (unsigned long long)s_marked, (unsigned long long)s_drawn,
                    (unsigned long long)s_mismatch, (unsigned long long)s_widened);
        });
    }
} s_log;

}  // namespace

namespace wide_cull {

bool share_view_wide() { return active(); }

bool widen_view(SavedView* saved) {
    const uint32_t cam = mem_r32(kCamera);
    if (cam < 0x80000000u || cam >= 0x81800000u) return false;
    const float sn = rf(cam + kConeSin), cs = rf(cam + kConeCos), ratio = rf(cam + kConeRatio);
    if (!(cs > 1e-4f) || !(sn > 0.0f) || !std::isfinite(ratio)) return false;
    // The camera's cone is the same for thousands of calls a frame.
    static struct {
        float sn = 0.0f, cs = 0.0f, ratio = 0.0f, aspect = 0.0f;
        float wide_sn, wide_cs, wide_ratio;
    } last;
    const float aspect = view_aspect();
    if (sn != last.sn || cs != last.cs || ratio != last.ratio || aspect != last.aspect) {
        // The wide half-angle: its tangent times the factor the frame is wider by (4/3 at 16:9).
        const double k = aspect / (4.0 / 3.0);
        const double t = (double)sn / cs, tw = t * k;
        const double a = std::atan(tw);
        // The height test multiplies the ratio by the sine over the cosine: keep that product.
        last = {sn, cs, ratio, aspect, (float)std::sin(a), (float)std::cos(a), (float)(ratio * t / tw)};
    }
    saved->camera = cam;
    saved->words[0] = mem_r32(cam + kConeSin);
    saved->words[1] = mem_r32(cam + kConeCos);
    saved->words[2] = mem_r32(cam + kConeRatio);
    wf(cam + kConeSin, last.wide_sn);
    wf(cam + kConeCos, last.wide_cs);
    wf(cam + kConeRatio, last.wide_ratio);
    if (logging()) s_widened++;
    return true;
}

void restore_view(const SavedView& saved) {
    if (!saved.camera) return;
    mem_w32(saved.camera + kConeSin, saved.words[0]);
    mem_w32(saved.camera + kConeCos, saved.words[1]);
    mem_w32(saved.camera + kConeRatio, saved.words[2]);
}

}  // namespace wide_cull

// Where fn_80180D0C loads the projection's x scale (recomp/patches.txt): the projection's x
// scale m0, its off-centre term m32 and its z term m44, and the three constants the game builds
// the planes with (-15696, -15692 and -15688 off r2). The left and right planes are worked out
// as the game does, with the x row narrowed by the factor gcn-recomp narrows a wide frame's x
// by (3/4 at 16:9), which makes them the wide frame's planes.
extern "C" void sfa_cull_planes(double m0, double m32, double m44, double k2, double k1, double k0) {
    const float aspect = view_aspect();
    s_valid = aspect > 4.0f / 3.0f + 1e-3f;
    if (!s_valid) return;
    const float s = (4.0f / 3.0f) / aspect;
    const float m0w = (float)m0 * s, m32w = (float)m32 * s;
    const float left_z = ((float)(m32w - (float)m44)) / m0w;
    const float right_z = -(((float)(m32w - (float)((float)k2 * (float)m44))) / m0w);
    const float planes[2][4] = {{(float)k1, (float)k0, left_z, (float)k0}, {(float)k2, (float)k0, right_z, (float)k0}};
    for (int i = 0; i < 2; i++) {
        const float* p = planes[i];
        const float len = std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
        for (int k = 0; k < 3; k++) s_wide[i][k] = len > 0.0f ? p[k] / len : p[k];
        s_wide[i][3] = p[3];
    }
}

// fn_80180F0C builds an orthographic view's planes instead: no wide planes for it.
extern "C" void sfa_cull_planes_ortho() { s_valid = false; }

// A sphere test's verdict where its paths meet (recomp/patches.txt): culled (1) or drawn (0),
// with the sphere's address. Returns the verdict the drawing goes on with.
extern "C" uint32_t sfa_cull_joint(uint32_t culled, uint32_t sphere) {
    const unsigned marks = second_pass::marks();
    if (!active()) {
        // Without wide planes (an orthographic view) the second pass draws only for draw distance.
        if (second_pass::running() && !(marks & second_pass::kDrawDistance)) return 1;
        return culled;
    }
    if (!second_pass::running()) {
        if (!culled || cpu_screens::view_hidden()) return culled;
        const Verdict v = test(sphere);
        s_tested++;
        if (v.game) s_mismatch++;  // the game culled what this reckons in view: a rounding edge
        if (!v.game && v.wide) {
            if (logging()) s_marked++;
            second_pass::mark(second_pass::kWideCull);
        }
        return culled;
    }
    const Verdict v = test(sphere);
    // Drawn whole: an object the game didn't draw, or drew faded (draw distance), or left out
    // because it lies wholly outside its 4:3 view (the view test of fn_80068C7C, widened). A
    // model of it the game's pass drew at full strength gets only its joints in the strips.
    if ((marks & second_pass::kDrawDistance) && !draw_distance::game_drew_model()) return v.wide || !culled ? 0u : 1u;
    // Marked for the wide frame alone: only what the game's pass culled and the wide frame shows.
    if (culled && !v.game && v.wide) {
        s_drawn++;
        return 0;
    }
    return 1;
}
