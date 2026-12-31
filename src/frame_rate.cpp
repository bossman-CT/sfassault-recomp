// 120 fps (issues #12, #59): Graphics > Display > Frame rate, 60 (the original) by default.
// At 120 everything in a mission runs at 120 frames a second: flight (60 in the original)
// at twice its rate, on foot and cutscenes (30 in the original) at four times theirs,
// switching as the game switches (want_mult, below). The front end's menus, loading screen
// and briefing keep the original rate (in_menus, below).
//
// The game paces itself on the retrace. Its main loop keeps a frame budget: a frame adds
// 1/fps of a second, its retrace callback pays 1/60 s back every retrace, and the loop
// waits on retraces until the budget is paid, so it runs at 60 or 30 fps. Run on a VI that
// retraces N times a field (vi_set_rate), with the game told it runs at N times its frames
// per second (the fps variable, below) and each retrace paying 1/N as much (the retrace
// callback, below), it runs N times as fast, at the game's own speed. The step scale
// (step_set_scale) is then 1/N, and any site in recomp/steps.txt is scaled by it. The CPU
// is made N times as fast too (clock_set_cpu_scale), so a frame's work takes the same
// share of its shorter frame.
//
// The game keeps its frames per second in one variable (sda-30252, 0x80385AF4: 60 in
// flight, 30 on foot and in some cutscenes) and converts by it wherever time meets frames:
// its time step (fn_8003AEB0), the frame budget, and some 80 sites in main.dol and the
// RELs that turn a duration or a rate into frames (t * 60 / fps, fps * 10 frames for ten
// seconds). So the variable holds the game's value divided by the step scale: every store
// the game makes to it goes through sfassault_fps_store (recomp/patches.txt), and a change
// of rate rewrites it. Every reader then follows, in whatever module.
//
// The setting is one the guest sees, so it is latched at a frame boundary and logged in
// the input log: a replay switches where its recording did, and stays exact.
//
// For testing: SFASSAULT_FPS=120 forces 120 whatever the setting says, and replays by
// virtual time (input_replay_by_time), so that a route recorded at 60 lands its inputs at
// the same moments at 120. SFASSAULT_FPS_AT=<seconds> holds it off until that much virtual
// time has passed, so a replay gets through the menus first. SFASSAULT_FRAMELOG=<file>
// writes each presented frame's number and virtual time (in time-base ticks), so that
// frames of a 60 and a 120 fps replay can be paired by the moment they show, and
// SFASSAULT_FRAMELOG_PEEK adds guest memory to each line (write_peeks, below).
// SFASSAULT_FPS_MULT=2 or 4 holds that multiple of the game's rate wherever 120 applies,
// instead of following the game's rate: 2 is how 120 ran before the game's 30 fps scenes
// went to 4. 1 holds the game's own rate (Original). SFASSAULT_FPS_MULT_FROM=<frame> holds
// it only from that guest frame on, so a route recorded at 120 replays as recorded and plays
// on at the multiple (a 30 fps scene at 60 or at its own 30, say).
//
// See docs/dev/frame-rate.md for what is covered and what is not.
#include "runtime.h"
#include "frame_rate.h"
#include "hold_speed.h"
#include "input_log.h"
#include "mmu.h"
#include "settings.h"

#include <algorithm>
#include <cstdlib>
#include <cstdio>
#include <cfloat>
#include <chrono>
#include <cmath>


namespace {

auto& s_rate = settings::choice("graphics.frame_rate", "Graphics/Display", "Frame rate", {"60", "120"}, 0)
                   .help("60 is the original: flight at 60 frames a second, on foot and cutscenes at 30. 120 "
                         "runs all of a mission at 120 at the game's own speed: flight, on foot and cutscenes "
                         "alike. The title, menus and briefings keep their original rate either way.")
                   .flags(settings::AffectsGuest);

bool g_forced;         // SFASSAULT_FPS=120
uint64_t g_forced_at;  // SFASSAULT_FPS_AT, in time-base ticks
int g_forced_mult;     // SFASSAULT_FPS_MULT: 2 or 4 whatever the game's rate, 0 to follow it
uint32_t g_forced_mult_from;  // SFASSAULT_FPS_MULT_FROM: the frame it starts at (0: from the start)
uint32_t g_guest_frame;       // the guest frame on_frame last saw
FILE* g_frame_log;
int g_mult = 1;        // how many times the game's own rate it runs at now: 1, 2 or 4

// SFASSAULT_FRAMELOG_PEEK=<hex>[:<bytes>],... adds guest memory to each line of the frame
// log, as hex words: an address with a * in front is a pointer, and the bytes are read
// from where it points (*802A2B60:200 is the first player's pilot object). A +<hex> after a
// pointer adds to it, and a second * reads a pointer there again: **802A2B60+100:300 is the
// vehicle that pilot rides. For telling apart, at two frame rates, what moves by time and what
// by frame.
struct Peek {
    uint32_t addr, bytes, plus;
    int deref;  // how many pointers to follow
};
Peek g_peeks[8];
int g_npeeks;
void parse_peeks(const char* s) {
    while (*s && g_npeeks < 8) {
        Peek& p = g_peeks[g_npeeks];
        for (p.deref = 0; *s == '*'; s++) p.deref++;
        char* end;
        p.addr = (uint32_t)strtoul(s, &end, 16);
        p.bytes = 4;
        p.plus = 0;
        if (*end == '+') p.plus = (uint32_t)strtoul(end + 1, &end, 16);
        if (*end == ':') p.bytes = (uint32_t)strtoul(end + 1, &end, 16);
        if (end == s) break;
        g_npeeks++;
        s = end;
        while (*s == ',') s++;
    }
}
void write_peeks(FILE* f) {
    for (int i = 0; i < g_npeeks; i++) {
        uint32_t a = g_peeks[i].addr, v = 0;
        for (int d = 0; d < g_peeks[i].deref && a; d++) {
            if (d) a += g_peeks[i].plus;
            if (!vm_peek32(a, &a)) a = 0;
        }
        if (g_peeks[i].deref == 1 && a) a += g_peeks[i].plus;
        fputs(" |", f);
        for (uint32_t o = 0; o < g_peeks[i].bytes; o += 4)
            fprintf(f, " %08x", a && vm_peek32(a + o, &v) ? v : 0u);
    }
}

}  // namespace

// The fps variable (see the top). g_fps_game is what the game last stored there, and
// g_fps_shown what the variable holds: that divided by the step scale, so the same at 60.
// Nothing is known until the game's first store, at boot (8000E13C).
namespace {
constexpr uint32_t kFpsVar = 0x80385AF4u;
bool g_fps_known;
uint32_t g_fps_game, g_fps_shown;

uint32_t fps_shown(uint32_t fps) { return (uint32_t)((double)(int32_t)fps / step_scale() + 0.5); }

void fps_rewrite() {
    if (!g_fps_known) return;
    g_fps_shown = fps_shown(g_fps_game);
    mem_w32(kFpsVar, g_fps_shown);
}
}  // namespace

// Called by the game's stores to the fps variable (recomp/patches.txt) with the value it
// stores; returns what to store instead.
extern "C" uint32_t sfassault_fps_store(uint32_t fps) {
    g_fps_known = true;
    g_fps_game = fps;
    return g_fps_shown = fps_shown(fps);
}

// The game's retrace callback (fn_8000DE20, recomp/patches.txt) counts in 60 Hz retraces:
// each one adds 1 to a retrace counter, 1/60 s (1092 in 16.16) to a clock, pays 1/60 s of
// the frame budget back (the main loop adds 1/fps a frame and waits on retraces until it
// is paid), and counts towards its once-a-second frame meter. On a VI that retraces N times
// a field, each retrace stands for 1/N of a field: the times are divided by N and the
// counts taken on every Nth retrace. Without that a 120 Hz retrace paid for a 1/60 s frame,
// and what runs at 30 in the original (on foot, the boot logos) ran at 120 on a 60 time
// step: twice its speed (issue #59).
namespace {
uint32_t g_retraces;  // callback runs
bool g_retrace_whole;  // this one ends a console field
}  // namespace
extern "C" void sfassault_retrace(void) {
    const uint32_t n = (uint32_t)(vi_rate() + 0.5);
    g_retrace_whole = n <= 1 || ++g_retraces % n == 0;
}
extern "C" uint32_t sfassault_retrace_whole(void) { return g_retrace_whole ? 1u : 0u; }
extern "C" uint32_t sfassault_retrace_ticks(void) { return (uint32_t)(1092.0 / vi_rate() + 0.5); }

// The squared time step (recomp/patches.txt, "Easing by the squared time step"). The game
// keeps velocities in units per frame and steps them by the square of its time step
// (sda-30240, 1 at 30 fps): right for a constant force, which it is in most places. But
// some of its easing and damping take a share K*dt^2 of a gap each frame too, and at m
// times the rate that share falls to 1/m^2 of the game's, where the same pull per second
// needs 1 - (1 - share)^(1/m). These sites multiply by K with dt^2 in hand: this returns
// what to multiply by instead, so that the share comes out right. At the game's own rate it
// is K itself, so the game's arithmetic is unchanged to the bit.
//
// m is 2 or 4 here, so the power is one or two square roots. pow() of the C library may round
// differently on another PC, and an online match needs the same bits on both (issue #303). IEEE gives
// each step below one correct result: *, -, / and sqrt.
extern "C" double sfassault_ease_k(double k, double dt2) {
    if (g_mult == 1 || !(dt2 > 0.0)) return k;
    const double m = g_mult;
    const double share = k * dt2 * m * m;  // the game's own share at its own rate
    if (!(share > 0.0)) return k;
    if (share >= 1.0) return 1.0 / dt2;
    const double kept = sqrt(1.0 - share);
    return (1.0 - (g_mult == 2 ? kept : sqrt(kept))) / dt2;
}

// A kick the game gives once, in one frame, as if it were a force: the jump's take-off adds
// K*dt^2 on top of its launch speed. As a force it would act for the frame, which at m
// times the rate is 1/m as long, and the jump came out lower. A kick should give the same
// speed whatever the frame's length: dt^2 times m. The game's own dt^2 at its own rate.
extern "C" double sfassault_kick_dt2(double dt2) { return g_mult == 1 ? dt2 : dt2 * g_mult; }

// The patched instructions are single-precision multiplies, f[d] = f[a] * f[b]; these do
// them with the factor above, rounding as the recompiler does (RND_S), so the patch lines
// name only register numbers. ease: f[d] = ease_k(f[k], f[t]) * f[o]. kick: f[d] = f[a] *
// kick_dt2(f[t]).
namespace {
void set_single(CPU* c, int d, double x) {
    float f = (float)x;
    if (fabsf(f) < FLT_MIN && (c->fpscr & 0x4u)) f = copysignf(0.0f, f);  // FPSCR[NI]
    c->f[d].d = f;
    c->ps1[d] = f;
    c->fprf_v = f;
    c->fprf_pending = 2;
}
}  // namespace
extern "C" void sfassault_ease_mul(CPU* c, int d, int k, int t, int o) {
    set_single(c, d, sfassault_ease_k(c->f[k].d, c->f[t].d) * c->f[o].d);
}
// The pilot's height, stepped as the original steps it. The game integrates a jump or a fall
// once a frame: forces change the vertical speed (+0x14C) by K*dt^2, then the height takes
// the new speed. Stepped N times as often, the same forces give a smoother curve than the
// original's coarse 30 fps one, and it rose higher: 3.19 units at 2x against 2.66. So at N
// times the rate the vertical speed changes only on every Nth frame from the take-off, by
// what the original's whole frame gives it (forces N times their dt^2 share, the vertical
// drag its share at the game's own rate), and the height moves by a 1/N share of that speed
// every frame. Each Nth frame then lands on the original's own values, and the frames in
// between lie on the straight line the original moves along. g_frame counts game frames;
// each pilot's count restarts at its take-off (sfassault_kick_mul), or when it comes back to
// these sites after a frame away from them (a fall). At the game's own rate every frame is
// one of the original's, and the sites compute what the game computes.
namespace {
uint32_t g_frame;  // game frames, counted at the frame boundary
struct Phase {
    uint32_t obj, origin, last;
};
Phase g_phase[8];
Phase& phase_of(uint32_t obj) {
    Phase* free = nullptr;
    for (Phase& p : g_phase) {
        if (p.obj == obj) return p;
        if (!free && (!p.obj || g_frame - p.last > 600)) free = &p;
    }
    if (!free) free = &g_phase[obj / 16 % 8];
    *free = {obj, g_frame, g_frame};
    return *free;
}
bool on_boundary(uint32_t obj) {
    if (g_mult == 1) return true;
    Phase& p = phase_of(obj);
    if (g_frame - p.last > 1) p.origin = g_frame;  // airborne again after time away
    p.last = g_frame;
    return (g_frame - p.origin) % (uint32_t)g_mult == 0;
}
}  // namespace

extern "C" void sfassault_kick_mul(CPU* c, int d, int a, int t, int obj) {
    Phase& p = phase_of(c->r[obj]);
    p.origin = p.last = g_frame;
    set_single(c, d, c->f[a].d * sfassault_kick_dt2(c->f[t].d));
}

// f[d] = f[v] + sign * f[a] * f[b] * N^power on the original's frames, f[v] unchanged on the
// others. One of f[a] and f[b] is dt^2. A force is power 1: the original frame's change of
// speed, in 1/N-size units. The vertical drag (the speed times its share) is power 2: the
// share at the game's own rate. N^power is 1 at the game's own rate, the game's own fma.
extern "C" void sfassault_vstep(CPU* c, int d, int a, int b, int v, int sign, int power, int obj) {
    if (!on_boundary(c->r[obj])) {
        set_single(c, d, c->f[v].d);
        return;
    }
    const double n = power == 2 ? (double)g_mult * g_mult : (double)g_mult;
    set_single(c, d, fma(sign * c->f[a].d, c->f[b].d * n, c->f[v].d));
}

// The Landmaster (issue #313; its update is fn_8002D590), stepped as the original steps it, like
// the pilot's jump above. Rolls with short hovers gain height only through the original's coarse
// steps, in their order: gravity, the move, then the tracks' pull, hover, drag and the wheel
// springs. Finer steps lost it, and a landing rang on the springs. So N updates make one of the
// original's frames. The first one changes the speed by what the original's whole frame gives
// it. Each one moves the tank by a 1/N share of the frame's own move. A roll, a hover or a boost
// waits for the next frame (at most N - 1 updates, 25 ms at 120 fps). The turn, the aim, the
// contacts and the throttle go by the time step and run on every update. At the game's own rate
// each helper computes what the game computes.
namespace {
struct LmFrame {
    uint32_t obj, last;
    uint32_t start;  // the update that started the current frame
    uint32_t held;   // presses that wait for the next frame
    bool boost;      // a boost started this frame
    bool slowed;     // a contact slowed the roll in this frame
    bool rubbed;     // a wall took its share of the speed in this frame
    uint32_t bumped; // the sides of the hull that a contact pushed in this frame, a bit each
    float move[3];   // the speed this frame moves with
};
LmFrame g_lm[16];
LmFrame& lm_frame(uint32_t obj) {
    LmFrame* f = nullptr;
    for (LmFrame& k : g_lm) {
        if (k.obj == obj) {
            f = &k;
            break;
        }
        if (!f && (!k.obj || g_frame - k.last > 600)) f = &k;
    }
    if (!f) f = &g_lm[obj / 16 % 16];
    if (f->obj != obj || g_frame - f->last > 1) *f = {obj, g_frame, g_frame, 0, false, false, false, 0, {}};
    f->last = g_frame;
    if (g_frame - f->start >= (uint32_t)g_mult) f->start = g_frame, f->boost = f->slowed = f->rubbed = false, f->bumped = 0;
    return *f;
}
// Whether this update starts one of the original's frames.
bool lm_starts(CPU* c, int obj) { return g_mult == 1 || lm_frame(c->r[obj]).start == g_frame; }
void load_single(CPU* c, int d, double v) {
    c->f[d].d = v;
    c->ps1[d] = v;
}
}  // namespace

// r[d] = the input block's buttons (+0x1C8), with the presses that start a roll (0x20, 0x40), a
// hover (0x400) or a boost (0x8) held back until a frame starts.
extern "C" void sfassault_lm_buttons(CPU* c, int d, int obj) {
    const uint32_t at = c->r[obj] + 0x1C8, kPresses = 0x468;
    uint32_t w = LD32(at);
    if (g_mult > 1) {
        const bool starts = lm_starts(c, obj);
        LmFrame& f = lm_frame(c->r[obj]);
        if (starts) {
            w |= f.held;
            f.held = 0;
        } else {
            f.held |= w & kPresses;
            w &= ~kPresses;
        }
        ST32(at, w);
    }
    c->r[d] = w;
}
// f[d] = the time step (sda-30232) for a force: N times it as a frame starts, else 0.
extern "C" void sfassault_lm_dt(CPU* c, int d, int obj) {
    const double dt = LDF32(c->r[13] + (uint32_t)-30232);
    load_single(c, d, lm_starts(c, obj) ? dt * g_mult : 0.0);
}
// f[d] = the float at r[base] + off, the most the tracks may change the speed in a frame: next to
// nothing after the frame's start (the game divides by the change, so not 0).
extern "C" void sfassault_lm_limit(CPU* c, int d, int base, int off, int obj) {
    load_single(c, d, lm_starts(c, obj) ? LDF32(c->r[base] + (uint32_t)off) : 1e-20);
}
// f[d] = f[a] * f[b] * N: an amount for the one frame it acts, written as a force (the boost).
extern "C" void sfassault_lm_kick(CPU* c, int d, int a, int b) {
    set_single(c, d, c->f[a].d * c->f[b].d * g_mult);
}
// f[d] = f[a] * f[b] + f[v] as a frame starts, else f[v]: a wheel's push, an amount a frame.
extern "C" void sfassault_lm_push(CPU* c, int d, int a, int b, int v, int obj) {
    set_single(c, d, lm_starts(c, obj) ? fma(c->f[a].d, c->f[b].d, c->f[v].d) : c->f[v].d);
}
// The move: the vector at r[3] = f[1] (the time step) * the speed at r[4], for all of a frame the
// speed as gravity left it at the frame's start.
extern "C" void fn_8015E8DC(CPU*);
extern "C" void sfassault_lm_move(CPU* c, int obj) {
    if (g_mult == 1) {
        fn_8015E8DC(c);
        return;
    }
    const bool starts = lm_starts(c, obj);
    LmFrame& f = lm_frame(c->r[obj]);
    for (uint32_t i = 0; i < 3; i++) {
        if (starts) f.move[i] = (float)LDF32(c->r[4] + 4 * i);
        STF32(c->r[3] + 4 * i, (float)(f.move[i] * c->f[1].d));
    }
}
// f[d] = f[a] - f[b], a wheel's height over the ground. The game tests it after the frame's whole
// move, and the springs act on it. As a frame starts here only a share of the move is made, so
// this adds the rest.
extern "C" void sfassault_lm_wheel(CPU* c, int d, int a, int b, int obj) {
    double h = c->f[a].d;
    if (g_mult > 1 && lm_starts(c, obj))
        h += lm_frame(c->r[obj]).move[1] * LDF32(c->r[13] + (uint32_t)-30232) * (g_mult - 1);
    set_single(c, d, h - c->f[b].d);
}
// f[d] = the time step, for the move the wheels' push at r[1] + 0x1D0 makes in its own frame. The
// frame's other updates make their share of it.
extern "C" void sfassault_lm_push_move(CPU* c, int d, int obj) {
    if (g_mult > 1) {
        LmFrame& f = lm_frame(c->r[obj]);
        for (uint32_t i = 0; i < 3; i++) f.move[i] = (float)(f.move[i] + LDF32(c->r[1] + 0x1D0 + 4 * i));
    }
    load_single(c, d, LDF32(c->r[13] + (uint32_t)-30232));
}
// f[1] = f[1], the roll's direction in x or z, eased toward 0 by the game's fn_800317AC, which goes
// by the time step. The game does it in a frame with a contact. A contact here lasts for less
// than a frame, so the first one slows the roll by the whole frame's share.
extern "C" void fn_800317AC(CPU*);
extern "C" void sfassault_lm_slow(CPU* c, int obj, int last) {
    if (g_mult == 1) {
        fn_800317AC(c);
        return;
    }
    LmFrame& f = lm_frame(c->r[obj]);
    if (f.slowed) return;
    const uint32_t rate = c->r[3];
    const double to = c->f[2].d, least = c->f[3].d;
    for (int i = 0; i < g_mult; i++) {
        c->r[3] = rate;
        c->f[2].d = to, c->f[3].d = least;
        fn_800317AC(c);
    }
    if (last) f.slowed = true;
}
// f[d] = f[a] * f[b], what a contact on one side of a rolling hull adds to the speed (fn_8002CC40;
// the word at r[side] is the side's number). The game adds it once a frame.
extern "C" void sfassault_lm_bump(CPU* c, int d, int a, int b, int side, int obj) {
    double v = c->f[a].d * c->f[b].d;
    if (g_mult > 1) {
        LmFrame& f = lm_frame(c->r[obj]);
        const uint32_t bit = 1u << (LD32(c->r[side]) & 31);
        if (f.bumped & bit) v = 0.0;
        f.bumped |= bit;
    }
    set_single(c, d, v);
}
// f[d] = the share of the speed that a wall leaves (fn_8002CF00), the float at r[base] + off: once
// a frame, else all of it.
extern "C" void sfassault_lm_rub(CPU* c, int d, int base, int off, int obj) {
    double v = LDF32(c->r[base] + (uint32_t)off);
    if (g_mult > 1) {
        LmFrame& f = lm_frame(c->r[obj]);
        if (f.rubbed) v = 1.0;
        f.rubbed = true;
    }
    load_single(c, d, v);
}
// A boost also puts the throttle's input (+0x1B8) at 1 for the one frame of the press. lm_boost:
// the store, which starts it. lm_throttle: f[d] = f[a] * f[b], f[b] the input, 1 while it lasts.
extern "C" void sfassault_lm_boost(CPU* c, int v, int obj) {
    STF32(c->r[obj] + 0x1B8, c->f[v].d);
    if (g_mult > 1) lm_frame(c->r[obj]).boost = true;
}
extern "C" void sfassault_lm_throttle(CPU* c, int d, int a, int b, int obj) {
    const bool full = g_mult > 1 && lm_frame(c->r[obj]).boost;
    set_single(c, d, c->f[a].d * (full ? 1.0 : c->f[b].d));
}
// The start of a roll: the angle left (+0x2FC), one turn to the side of the sign of r[v]. The game
// turns the hull by a step a frame until less than none is left, so the hull goes past the full
// turn by what is left of the last step, 11 degrees at 30 fps. The next roll moves along that
// tilt, which is part of how rolls gain height. The angle here ends the roll with the original's
// last frame, not inside it.
extern "C" void sfassault_lm_roll(CPU* c, int v, int obj) {
    int32_t left = (int32_t)c->r[v];
    if (g_mult > 1) {
        const int32_t turn = 0x10000, rate = 0x16800;  // the rate over the fps variable: a step
        const int32_t frames = turn / (rate / (int32_t)g_fps_game) + 1;
        const int32_t whole = rate / (int32_t)g_fps_shown * g_mult * frames - 1;
        left = left < 0 ? -whole : whole;
    }
    ST32(c->r[obj] + 0x2FC, (uint32_t)left);
}

// r[d] = r[v], the damage of a hit on a vehicle (the start of fn_8004600C, whose arguments are still
// in r3 on). A contact (r7 = -1: with a wall, or another vehicle) hits on every frame it lasts,
// 70 of an Arwing's 1200 health each time, while the knock-back moves the Arwing out. So a caller
// (lr) hits a vehicle once in N updates, else for nothing. At 120 an Arwing that came to be in a
// wall, as at the end of a landing, was destroyed before it was out (issue #313).
extern "C" void sfassault_contact_hit(CPU* c, int d, int v) {
    struct Hit {
        uint32_t obj, from, at;
    };
    static Hit hits[64];
    uint32_t damage = c->r[v];
    if (g_mult > 1 && c->r[7] == 0xFFFFFFFFu) {
        const uint32_t obj = c->r[3], from = c->lr;
        Hit *hit = nullptr, *old = &hits[0];
        for (Hit& h : hits) {
            if (h.obj == obj && h.from == from) hit = &h;
            if (g_frame - h.at > g_frame - old->at) old = &h;
        }
        if (hit && g_frame - hit->at < (uint32_t)g_mult) {
            damage = 0;
        } else {
            *(hit ? hit : old) = {obj, from, g_frame};
        }
    }
    c->r[d] = damage;
}

namespace {

void set_mult(int m) {
    g_mult = m;
    vi_set_rate(m);
    clock_set_cpu_scale(m);
    step_set_scale(1.0 / m);
    fps_rewrite();
    if (m == 1) fprintf(stderr, "[sfassault] frame rate: the game's own\n");
    else fprintf(stderr, "[sfassault] frame rate: %d times the game's %u\n", m, g_fps_game);
}

// How many times the game's own rate to run at: 1 at the 60 setting and in the front end,
// else whatever brings the game's rate to 120. The game runs at 60 in flight and at 30 on
// foot, in cutscenes and wherever its scene is heavy, and it switches by storing its fps
// variable (sfassault_fps_store), so this follows it within a level: flight at 2, on foot
// at 4. Taken at the frame boundary from the game's own state and the setting, which the
// input log holds, so a replay switches at the same frames.
bool in_menus();
int want_mult(bool on) {
    if (!on || in_menus()) return 1;
    if (g_forced_mult && g_guest_frame >= g_forced_mult_from) return g_forced_mult;
    const int top = hold_speed::top_fps();  // 120, or less while the PC cannot hold it (issue #312)
    return std::max(1, top / (g_fps_known && g_fps_game <= 30 ? 30 : 60));
}

// Says when the game's frames per second or its retraces per frame (r13-0x6780, read by
// the pacers) change, with what the fps variable shows: which scene runs at which rate.
void log_rates() {
    static uint32_t last_fps = ~0u, last_shown = ~0u, last_retraces = ~0u;
    const uint32_t retraces = mem_r32(0x803869A0u);
    if (!g_fps_known || (g_fps_game == last_fps && g_fps_shown == last_shown && retraces == last_retraces)) return;
    last_fps = g_fps_game, last_shown = g_fps_shown, last_retraces = retraces;
    fprintf(stderr, "[sfassault] game fps %u (shown %u), %u retrace%s a frame\n", g_fps_game, g_fps_shown, retraces,
            retraces == 1 ? "" : "s");
}

// A store to the fps variable that patches.txt doesn't route through sfassault_fps_store
// (through a pointer, say) would leave the game's own value there, and that much of the
// game would run at double speed at 120. Caught at the next frame boundary: taken as the
// game's value, and said once.
void fps_check() {
    if (!g_fps_known) return;
    const uint32_t v = mem_r32(kFpsVar);
    if (v == g_fps_shown) return;
    static bool said;
    if (!said) fprintf(stderr, "[sfassault] the fps variable was set to %u by a store patches.txt misses\n", v);
    said = true;
    g_fps_game = v;
    fps_rewrite();
}

// The front end runs at the original rate:
// - m2.rel, module 6: the menus (title, Select Player, Story, Level Select), linked from
//   the title until a mission is chosen. Their cursors repeat on frame counts.
// - m5.rel, module 9: the loading screen and briefing before a mission (30 fps in the
//   original). At twice that they ran 6 s ahead by the briefing's first lines.
// Read from the guest's own module list (the SDK's, at 0x800030C8: id at +0, next at +4),
// so a replay sees the same.
bool in_menus() {
    uint32_t p = 0;
    if (!vm_peek32(0x800030C8u, &p)) return false;
    for (int n = 0; p && n < 64; n++) {
        uint32_t id = 0, next = 0;
        if (!vm_peek32(p, &id) || !vm_peek32(p + 4, &next)) return false;
        if (id == 6 || id == 9) return true;
        p = next;
    }
    return false;
}

void on_frame(uint32_t frame) {
    static bool first = true;
    if (g_forced && first) {
        // A route recorded at 60 lands its inputs at the right moments at 120 only when
        // replayed by time. A recording made with the setting has its switches in its log,
        // and replays exactly by poll.
        input_replay_by_time(true);
    }
    first = false;
    g_guest_frame = frame;
    fps_check();
    const bool on = g_forced ? now_ticks() >= g_forced_at : s_rate.get() == 1;
    const int want = want_mult(on);
    if (want != g_mult) set_mult(want);
    log_rates();
    step_frame();
    g_frame++;
    if (g_frame_log) {
        // Frame, virtual time, the multiple, and host time in microseconds: the host time
        // gives the frames a second the PC reached.
        const long long host_us = std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        fprintf(g_frame_log, "%u %llu %d %lld", frame, (unsigned long long)now_ticks(), g_mult, host_us);
        write_peeks(g_frame_log);
        fputc('\n', g_frame_log);
        fflush(g_frame_log);  // a replay is usually ended by killing it
    }
}

struct FrameRate {
    FrameRate() {
        const char* e = getenv("SFASSAULT_FPS");
        g_forced = e && atoi(e) == 120;
        if (const char* at = getenv("SFASSAULT_FPS_AT")) g_forced_at = (uint64_t)(atof(at) * TB_FREQ);
        if (const char* m = getenv("SFASSAULT_FPS_MULT")) {
            const int v = atoi(m);
            g_forced_mult = v == 1 || v == 2 || v == 4 ? v : 0;
        }
        if (const char* f = getenv("SFASSAULT_FPS_MULT_FROM")) g_forced_mult_from = (uint32_t)strtoul(f, nullptr, 10);
        if (const char* path = getenv("SFASSAULT_FRAMELOG")) g_frame_log = fopen(path, "w");
        if (const char* p = getenv("SFASSAULT_FRAMELOG_PEEK")) parse_peeks(p);
        settings::on_guest_frame(on_frame);
    }
} s_frame_rate;

}  // namespace

uint32_t frame_rate::target() { return g_fps_known ? g_fps_game * (uint32_t)g_mult : 0; }
float frame_rate::shown() {
    uint32_t v = 0;
    return vm_peek32(kFpsVar, &v) && v >= 10 && v <= 240 ? (float)v : 60.0f;
}
