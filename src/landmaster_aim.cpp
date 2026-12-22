// The Landmaster's aim (issue #163): its aim at the same speed at every frame rate, and a speed
// setting for each axis (Controls > Landmaster > Aiming).
//
// The Landmaster's update (fn_8002D590, its object's update function) builds an input block at
// +0x1B0 from the processed C-stick each frame (fn_8002FDD0): +0x1B0 and +0x1BC from its X,
// +0x1C0 from its Y (sign by the profile's Invert Y), each the stick times a constant. +0x1B0
// turns the hull, at a rate that already goes by the time step. The turret's pitch (+0x2E4,
// clamped to -15 and 45 degrees) moves by a constant times +0x1C0 once a frame, with no time
// step: at 120 fps (four times the game's 30 in a mission on the ground) it moved four times as
// fast a second (docs/dev/frame-rate.md, "The Landmaster"). The turret's aim to the side
// (+0x2E8, 30 degrees each way, which a follower at +0x2F0 turns toward at its own, timed rate)
// has a step of the same kind, but in every test the game took its other branch there, which
// sets the aim from +0x1BC directly.
//
// recomp/patches.txt sends the two steps through sfassault_lm_step, which scales the step by
// the step scale (1/N at N times the game's rate) and keeps the fraction the game's truncation to
// a whole number would drop, so that a slow push still moves at a quarter of the step; the
// vertical speed setting scales the pitch's step too. The store of +0x1B0 goes through
// sfassault_lm_input_mul, which scales it by the horizontal speed setting; +0x1BC is left alone,
// since scaling it would shorten the turret's reach to the side rather than slow it. At the
// game's own rate and the speeds at 1 (the default), each helper does the game's own arithmetic,
// to the bit.
//
// The speeds are settings the guest reads, latched at a frame boundary and logged in the input
// log, so a replay plays with the speeds its recording had.
#include "runtime.h"
#include "second_pass.h"
#include "settings.h"

#include <cfloat>
#include <cmath>
#include <cstdint>

namespace {

const char* const kPath = "Controls/Landmaster/Aiming";

auto& s_speed_x = settings::slider("controls.landmaster.aim_speed_x", kPath, "Horizontal aim speed", 1.0f, 0.25f,
                                   2.0f)
                      .format("%.2fx")
                      .flags(settings::AffectsGuest)
                      .help("How fast the C-stick (the right stick) turns the Landmaster, as a share of the game's "
                            "speed. 1 is the original.");
auto& s_speed_y = settings::slider("controls.landmaster.aim_speed_y", kPath, "Vertical aim speed", 1.0f, 0.25f, 2.0f)
                      .format("%.2fx")
                      .flags(settings::AffectsGuest)
                      .help("How fast the C-stick (the right stick) raises and lowers the turret, as a share of "
                            "the game's speed. 1 is the original.");

// As the recompiler rounds a single-precision result (RND_S).
void set_single(CPU* c, int d, double x) {
    float f = (float)x;
    if (fabsf(f) < FLT_MIN && (c->fpscr & 0x4u)) f = copysignf(0.0f, f);  // FPSCR[NI]
    c->f[d].d = f;
    c->ps1[d] = f;
    c->fprf_v = f;
    c->fprf_pending = 2;
}

// What the truncation of a step dropped, by object and axis, and the whole number it left: kept
// only while the value is still that number (a clamp or another writer starts afresh).
struct Carry {
    uint32_t obj;
    int axis;
    double frac;
    int32_t left;
};
Carry g_carry[8];
Carry& carry_of(uint32_t obj, int axis) {
    for (Carry& k : g_carry)
        if (k.obj == obj && k.axis == axis) return k;
    Carry& k = g_carry[(obj / 16 + (uint32_t)axis) % 8];
    k = {obj, axis, 0.0, 0};
    return k;
}

}  // namespace

// f[d] = f[o] + f[k] * f[v], the game's step of the turret's pitch (axis 1) or of its aim to the
// side (axis 0), which the game then truncates to a whole number and stores. Here the step is
// scaled by the step scale and, for the pitch, the vertical speed; the fraction the truncation
// drops is added back next time.
extern "C" void sfassault_lm_step(CPU* c, int d, int k, int v, int o, int obj, int axis) {
    SECOND_PASS_REFUSE_ON_WORKER();
    const double speed = axis == 1 ? (double)s_speed_y.get() : 1.0;
    const double scale = step_scale() * speed;
    if (scale == 1.0) {
        set_single(c, d, fma(c->f[k].d, c->f[v].d, c->f[o].d));
        return;
    }
    Carry& carry = carry_of(c->r[obj], axis);
    const double was = c->f[o].d;
    if ((int32_t)was != carry.left) carry.frac = 0.0;
    const double x = was + c->f[k].d * c->f[v].d * scale + carry.frac;
    const double whole = std::trunc(x);
    carry.frac = x - whole;
    carry.left = (int32_t)whole;
    set_single(c, d, x);
}

// The store of the X input that turns the hull (fn_8002FDD0, +0x1B0): f[d] = f[a] * f[b], the
// stick's X times the game's constant, scaled by the horizontal speed.
extern "C" void sfassault_lm_input_mul(CPU* c, int d, int a, int b) {
    SECOND_PASS_REFUSE_ON_WORKER();
    const double speed = s_speed_x.get();
    set_single(c, d, speed == 1.0 ? c->f[a].d * c->f[b].d : c->f[a].d * c->f[b].d * speed);
}
