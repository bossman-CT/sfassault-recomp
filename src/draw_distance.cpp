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
// Adaptive draw distance (issue #142): Graphics > Rendering > Adaptive draw distance, on by
// default (the user's choice); off draws to the slider's value always. The extra drawing costs host time (the second pass runs the objects' callbacks
// again), and in a heavy scene at 120 a PC can fall short of the frame rate. With the option
// on, the distance the second pass draws to shrinks while presented frames come slower than
// the game's rate, and grows back slowly once they keep up (adapt, below). The slider is the
// upper limit and Original the lower one. Only what the second pass adds changes, never the
// game's own pass or its memory, so the option is not one the guest sees: replays and
// netplay stay exact, but frame dumps of a paced replay can differ from run to run with it
// on.
//
// See docs/dev/draw-distance.md.
#include "draw_distance.h"

#include "cpu_screens.h"
#include "runtime.h"
#include "frame_rate.h"
#include "latency.h"
#include "menu.h"
#include "second_pass.h"
#include "settings.h"
#include "wide_cull.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <time.h>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#ifdef __x86_64__
#include <x86intrin.h>
#endif
#endif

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
// SFASSAULT_DRAW_DISTANCE_FROM=<guest frame> holds it at Original before that frame, so a
// test of a stretch late in a recording reaches it sooner (the extra drawing changes no guest
// state, so the replay stays in step).
uint32_t s_guest_frame;
float forced() {
    static const float v = [] {
        const char* e = getenv("SFASSAULT_DRAW_DISTANCE");
        return e ? (float)atof(e) : 0.0f;
    }();
    static const uint32_t from = [] {
        const char* e = getenv("SFASSAULT_DRAW_DISTANCE_FROM");
        return e ? (uint32_t)strtoul(e, nullptr, 10) : 0u;
    }();
    return v > 0.0f && s_guest_frame < from ? 1.0f : v;
}

// The slider's factor: the most the second pass draws to.
double max_factor() {
    const float v = forced() > 0.0f ? forced() : s_distance.get();
    if (v >= kUnlimitedStep) return kUnlimitedFactor;
    return v < 1.0f ? 1.0 : (double)v;
}

auto& s_adaptive = settings::toggle("graphics.adaptive_draw_distance", "Graphics/Rendering",
                                    "Adaptive draw distance", true)
                       .help("When the PC cannot keep up with the frame rate, draw only as many of the far "
                             "objects as it has time for. The others stay as at Original, and fade in when "
                             "there is time. Never less than Original. Has no effect at Original.");

// The adaptive distance: a time budget for the extra drawing (issue #195).
//
// What the setting adds is drawn by the second pass on the guest thread, object by object, and in
// the Corneria city at 8x that is up to 18 ms a frame for about 100 objects, where a frame at 120
// has 8.3 ms. So each frame has room for some of the far objects, and the option picks them:
//
// - The room. The guest thread's own CPU time in a frame (thread_cpu_ms: without its waits) less
//   the extra drawing is what the game needs, smoothed (kBaseTau, plus its mean deviation). What is
//   left of kUse of a frame is the room. So the option knows what it can afford before a frame is
//   late, and also how much more it could draw while the frames are on time.
// - The cost. Each object's callback in the second pass, smoothed over kCostTau (kRiseTau while it
//   rises) over the frames it is drawn in and kept while it is not; the pass's own work, the second
//   flush and the walk are added as a share of it (over_share). An object not drawn yet is taken to
//   cost what the others with its callback do.
// - The choice, where it does not show. An object the game's own pass wants drawn further (want) is
//   known also while it is held back. One that comes into view is drawn from its first frame if it
//   fits, and held back from its first frame if it does not. So a camera turn changes nothing on the
//   screen but what the turn itself brings. One that would take more than kEnterShare of the room
//   waits for the cheaper ones: in the city ten objects of a hundred make 76% of the cost.
// - The size. An object that is large on the screen (screen_size) is missed the most, and most of
//   those are cheap: in the city three of thirty take two thirds of the time. So what goes is small
//   or costs a lot for its size. One that is large (kLarge) and costs next to nothing (kCheapMs) is
//   always drawn, up to kCheapMost for all of them, also when the game alone fills the frame or
//   frames are late (below).
// - Too much for the room (kOver, for kOverFor; sooner if it is far too much, or if the thread works
//   longer than a frame): of the objects whose cost covers the excess, the smallest on the screen is
//   held back, so as few as can be. Room again: of those that fit in kFill of the room, the cheapest
//   for its size comes, one each kNextFor, and not within kOffFor of going.
// - An object held back or brought back while it is in view fades (kFadeOut, kFadeIn), with the
//   fade the game itself gives a model at the end of its range. One in view for less than kNewFor
//   goes at once: after a camera cut the costs are only known after a frame or two.
//
// A held back object is drawn as at Original: the game's own pass draws what it always does. The
// others keep the slider's whole distance.
//
// Actors (issue #176): the ships, which are few, small and cheap to draw again, but are what the
// player looks for, are never held back for the room. In the mission 3 space battle Star Wolf's
// fighters fight 200 to 400 units out, at 2 to 4 times the game's range. An object is an actor by
// its draw callback (is_actor). Their distance shrinks only when frames are late with no scenery
// left to hold back, and only while their own drawing costs enough (kActorCheapMs).
//
// Lateness. The guest thread is not all that can be slow: the front end, the renderer and the GPU
// draw the extra models too, on their own time, and other programs take CPU time. The measure for
// that is the presented frame time (latency::last_presented), smoothed over about kTau with each
// frame counted once and at most kClamp times the budget, so a single slow frame (a shader build, a
// load) moves it little. The budget is 1/rate (frame_rate::target: 120 in a mission at the 120
// setting), or the best frame time this run presents at, if that is slower: a display or driver can
// hold presenting a little under the rate (116 a second for 120), and that is not lateness. The best
// starts at kBestMax times 1/rate and follows the smoothed frame time down only, over kBestTau.
//
// Late (more than kLate over the budget) for kLateFor: the extra drawing is limited to kLimitCut of
// what it costs now, again each kSettle, while it costs enough to be the cause (kSceneryShare of the
// frame) or has been late for kStuckFor (GPU time, which the cost does not show). The limit holds
// for kLimitHold, twice as long each time it was needed again soon after it grew, and then grows by
// kLimitGrow. Single late frames come about twice a second in mission 3 even at Original (#176), and
// in clusters in the mission 9 low flight (#195): they are not lateness.
//
// Unpaced (--fast) has no budget: everything is drawn, so such runs stay the same. A gap longer
// than kGap (a load, a pause, the menu) starts the frame time afresh.
constexpr double kTau = 0.12;        // s, smoothing of the frame time
constexpr double kClamp = 1.3;       // the most one frame counts, times 1/rate
constexpr double kLate = 1.05;       // frame time over budget that is late
constexpr double kLateFor = 0.5;     // s it must last first
constexpr double kOnTime = 1.02;     // frame time over budget below which a limit may grow
constexpr double kBestMax = 1.1;     // where the best starts, times 1/rate
constexpr double kBestTau = 2.0;     // s
constexpr double kSettle = 0.25;     // s
constexpr double kHold = 1.0;        // s on time before growing
constexpr double kStuckFor = 2.0;    // s
constexpr double kForget = 20.0;     // s
constexpr int64_t kGap = 100000000;  // ns
constexpr int64_t kReset = 1000000000;  // ns: a gap this long (a load) forgets the objects
constexpr double kSceneryShare = 0.10;
constexpr double kCostTau = 0.5;     // s
constexpr double kRiseTau = 0.1;     // s, while it rises
constexpr double kCostMost = 3.0;
constexpr double kLarge = 0.3;       // of half the view across (screen_size)
constexpr double kCheapMs = 0.12;    // of an object that is large on the screen: worth it always
constexpr double kCheapMost = 1.0;   // ms, all of them together
constexpr double kUse = 0.90;        // of a frame, for the game's work and the extra drawing
constexpr double kBaseTau = 0.25;    // s
constexpr double kPassFixedMs = 0.55;  // ms: the pass with nothing in it (its journals, the flush)
constexpr double kOver = 1.20;       // of the room
constexpr double kOverFor = 0.5;     // s
constexpr double kFarOver = 2.0;     // of the room, plus kFarOverMs: too much at once
constexpr double kFarOverMs = 0.5;
constexpr int kOverFrames = 3;       // for that
constexpr int kSlowFrames = 5;       // or that many frames in a row that take the thread longer than 1/rate
constexpr double kEnterShare = 0.35; // of the room: the most one object may take when it comes into view
constexpr double kEnterWait = 0.5;   // s: held back when it came into view, it may come this soon
constexpr double kFill = 0.90;       // of the room, for one that comes back
constexpr double kRoomFor = 2.0;     // s that there must have been so much room
constexpr double kNextFor = 0.20;    // s
constexpr double kOffFor = 4.0;      // s
constexpr double kFadeOut = 0.35;    // s
constexpr double kFadeOutSlow = 0.1;  // s, while the thread takes longer than 1/rate: a fading object still costs its time
constexpr double kFadeIn = 1.0;      // s
constexpr double kNewFor = 0.25;     // s in view: it goes without a fade
constexpr double kNewMs = 0.05;      // ms: an object of a callback not seen yet
constexpr double kLimitCut = 0.7;
constexpr double kLimitHold = 5.0;   // s
constexpr double kLimitHoldMax = 40.0;
constexpr double kLimitGrow = 0.5;   // ms a second
constexpr double kNoLimit = 1e9;
constexpr uint32_t kSizeEvery = 8;   // guest frames
constexpr double kObjForget = 60.0;  // s not wanted: forgotten
// The actors' distance: its share of the extra distance, cut while they cost this much a frame
// (host time of their callbacks in the second pass, or the display-list room they take).
constexpr double kActorCheapMs = 0.5;
constexpr double kActorCheapKb = 96.0;
constexpr double kShed = 0.6;        // share a second when just late; up to 4x that
constexpr double kGrowFast = 0.2;    // share a second below the ceiling
constexpr double kGrowSlow = 0.04;   // and above it
constexpr double kMargin = 0.1;      // the ceiling, below the share that was late

std::atomic<float> s_shown_scenery{0.0f}, s_shown_actors{0.0f};
std::atomic<int> s_shown_wanted{0}, s_shown_held{0};  // far objects in view, and those held back

struct Adaptive {
    bool on = false;                          // the option is at work: objects are chosen
    double ema_ms = 0.0, best_ms = 0.0;
    uint32_t fps = 0;
    uint32_t frame = 0;
    int64_t at = 0;
    int64_t late_at = 0, grow_from = 0;
    int64_t over_since = 0;                   // when the frame time last went over kLate; 0 while under
    bool late = false;
    double factor = 1.0, actor_factor = 1.0;  // this guest frame's, for scenery and for actors
    bool started = false;
    double actors = 1.0, ceiling = 1.0;       // the actors' share of the extra distance
    double actor_ms = 0.0, actor_kb = 0.0;    // the actors' extra drawing a frame, smoothed
    uint64_t frame_actor_ns = 0, frame_actor_bytes = 0;  // this guest frame's so far (drawn_in_pass)
    uint64_t frame_calls_ns = 0;              // every callback's of the second pass
    uint64_t frame_wait_ns = 0;               // the guest thread's wait for the pass's workers
    uint64_t frame_extra_ns = 0;              // and all the extra drawing's (pass_done)
    double base_ms = 0.0, base_dev = 0.0;     // the guest thread's time a frame without it, smoothed
    double over_share = 0.3;                  // what the extra drawing costs more than its callbacks
    double strips_ms = 0.0;                   // the callbacks that only draw widescreen's strips
    double cheap_ms = 0.0;                    // what the large and cheap objects in view cost
    double limit_ms = kNoLimit;               // after lateness (above)
    double limit_hold = kLimitHold;
    int64_t limit_until = 0, limit_grew = 0;
    double room_ms = 0.0;                     // for the scenery's callbacks, this frame
    double planned_ms = 0.0;                  // what the objects drawn are taken to cost
    int over_frames = 0, far_over_frames = 0, slow_frames = 0;
    int64_t last_back = 0, last_full = 0;
} s_adapt;

// The far objects of the scenery: those the game's own pass wants drawn further.
struct Obj {
    uint32_t object, callback;
    double ms = -1.0;        // its extra drawing a frame, smoothed; kept while held back; < 0: not known
    bool more = false;       // its last frame took much more than that
    uint64_t frame_ns = 0;   // this guest frame's so far (drawn_in_pass)
    uint32_t wanted = 0;     // the guest frame it was last wanted in
    bool on = true;          // drawn further; false: held back
    double fade = 1.0;       // 0: not drawn further, 1: in full
    int64_t changed_at = 0;  // when it was last held back or came back
    double size = 0.0;       // on the screen (screen_size): its largest model the setting adds
    bool visible() const { return on || fade > 0.0; }
    // The frames in which its size is looked for anew, over all its models.
    bool sizing() const {
        return (s_guest_frame + (object >> 5)) % kSizeEvery == 0 || !came || s_guest_frame - came < 1;
    }
    uint32_t came = 0;  // the guest frame it came into view in
};
std::vector<Obj> s_objs;
Obj* find_obj(uint32_t object) {
    static SP_LOCAL size_t last;  // the share functions ask for the same object many times in a row
    if (last < s_objs.size() && s_objs[last].object == object) return &s_objs[last];
    for (size_t i = 0; i < s_objs.size(); i++)
        if (s_objs[i].object == object) {
            last = i;
            return &s_objs[i];
        }
    return nullptr;
}
// What an object's callback in the second pass costs: its own, or its callback's usual one.
struct Kind {
    uint32_t callback;
    double ms;
};
std::vector<Kind> s_kinds;
double cost_of(const Obj& o) {
    if (o.ms >= 0.0) return o.ms;
    for (const Kind& k : s_kinds)
        if (k.callback == o.callback) return k.ms;
    return kNewMs;
}
// The part of the view it covers, and what it costs for that.
double area(const Obj& o) {
    const double across = std::min(o.size, 1.0);
    return std::max(across * across, 1e-4);
}
double price(const Obj& o) { return cost_of(o) / area(o); }
bool cheap(const Obj& o) { return o.size >= kLarge && cost_of(o) <= kCheapMs; }
void forget_objects() {
    s_objs.clear();
    s_adapt.planned_ms = 0.0;
    s_adapt.over_frames = s_adapt.far_over_frames = s_adapt.slow_frames = 0;
}
// In the game's own pass: `object` would be drawn further at the setting's distance. Whether it is
// to be. One that comes into view is decided here, before its first frame.
bool want(Obj* o, double size) {
    Adaptive& d = s_adapt;
    if (o->wanted == s_guest_frame) {
        o->size = std::max(o->size, size);
    } else {
        o->size = o->sizing() ? size : std::max(o->size, size);
        const bool enters = !o->wanted || s_guest_frame - o->wanted > 2;
        if (enters) {
            o->came = s_guest_frame;
            const double ms = cost_of(*o);
            const bool fits = d.planned_ms + ms <= d.room_ms;
            const bool small_share = o->size >= kLarge || ms <= std::max(kEnterShare * d.room_ms, kNewMs);
            if (cheap(*o) && d.cheap_ms + ms <= kCheapMost) {
                o->on = true;
                d.cheap_ms += ms;
            } else {
                o->on = fits && small_share;
            }
            o->fade = o->on ? 1.0 : 0.0;
            o->changed_at = o->on ? d.at : d.at - (int64_t)((kOffFor - kEnterWait) * 1e9);
            if (o->on) d.planned_ms += ms;
        }
        o->wanted = s_guest_frame;
    }
    return o->visible();
}

// The actors (above): objects whose draw callback is one of these. The fighters' callback
// (fn_80055918) draws the wingmen's and Star Wolf's fighters.
// SFASSAULT_ADAPTIVE_ACTORS=<hex callbacks, comma-separated> replaces the list, for testing.
std::vector<uint32_t> s_actor_callbacks = {0x80055918u};
struct ActorsFromEnv {
    ActorsFromEnv() {
        const char* e = getenv("SFASSAULT_ADAPTIVE_ACTORS");
        if (!e) return;
        s_actor_callbacks.clear();
        for (char* end; *e; e = *end ? end + 1 : end) {
            const unsigned long v = strtoul(e, &end, 16);
            if (end == e) break;
            if (v) s_actor_callbacks.push_back((uint32_t)v);
        }
    }
} s_actors_from_env;
bool is_actor(uint32_t object) {
    if (!object) return false;
    const uint32_t callback = mem_r32(object + 44);  // as fn_8003CA20 reads it
    return std::find(s_actor_callbacks.begin(), s_actor_callbacks.end(), callback) != s_actor_callbacks.end();
}

FILE* adaptive_log() {
    static FILE* f = [] {
        const char* path = getenv("SFASSAULT_ADAPTIVE_LOG");
        return path ? fopen(path, "w") : nullptr;
    }();
    return f;
}
std::vector<uint32_t> s_marked;  // for the log: objects drawn further this frame
std::vector<std::pair<uint32_t, float>> s_sizes;  // and the size on the screen of the largest model
struct Drawn { uint32_t object, ns; };
std::vector<Drawn> s_drawn;      // for the log: each object's callback in the second pass, host ns

// For testing: SFASSAULT_ADAPTIVE_REPLAY=<a log written by SFASSAULT_ADAPTIVE_LOG> uses the
// factors that log has for each guest frame, whatever the option or the pace. A paced run's
// choices can then be dumped frame by frame in an unpaced run of the same replay, without the
// dumps' cost changing them.
struct Replayed {
    double factor = 0.0, actor_factor = 0.0;  // 0 where the log has none
    std::vector<std::pair<uint32_t, float>> held;  // the objects not drawn in full, and their fade
};
std::vector<Replayed> s_replayed;  // by guest frame
void load_replayed() {
    const char* path = getenv("SFASSAULT_ADAPTIVE_REPLAY");
    FILE* f = path ? fopen(path, "r") : nullptr;
    if (!f) return;
    static char line[1 << 16];  // a line lists the objects marked that frame
    while (fgets(line, sizeof line, f)) {
        unsigned frame, pf;
        long long at;
        double ema, level, ceiling, factor, actor_factor;
        if (sscanf(line, "%u %u %lld %lf %lf %lf %lf %lf", &frame, &pf, &at, &ema, &level, &ceiling, &factor,
                   &actor_factor) != 8)
            continue;
        if (frame >= s_replayed.size()) s_replayed.resize(frame + 1);
        s_replayed[frame].factor = factor;
        s_replayed[frame].actor_factor = actor_factor;
        // " held <count> <object>:<fade> ...": as drawn in the frame before the line's.
        if (const char* s = strstr(line, " held ")) {
            char* end;
            unsigned long count = strtoul(s + 6, &end, 10);
            while (count-- > 0) {
                const unsigned long object = strtoul(end, &end, 16);
                if (*end != ':') break;
                const float fade = strtof(end + 1, &end);
                if (frame > 0) s_replayed[frame - 1].held.push_back({(uint32_t)object, fade});
            }
        }
    }
    fclose(f);
    fprintf(stderr, "[sfassault] adaptive draw distance: %zu frames from %s\n", s_replayed.size(), path);
}

// The CPU time the calling thread has used, in ms, without the time it waits or is preempted. On
// Windows GetThreadTimes only counts whole scheduler ticks (15.6 ms), so it is the thread's cycle
// count, in time-stamp-counter cycles, whose rate is measured against the host clock. 0 if the
// platform has none.
double thread_cpu_ms() {
#if defined(_WIN32) && defined(__x86_64__)
    static const uint64_t tsc0 = __rdtsc();
    static const auto t0 = std::chrono::steady_clock::now();
    static double per_ms = 0.0;
    ULONG64 cycles = 0;
    if (!QueryThreadCycleTime(GetCurrentThread(), &cycles)) return 0.0;
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    if (per_ms <= 0.0 && ms > 200.0) per_ms = (double)(__rdtsc() - tsc0) / ms;
    return per_ms > 0.0 ? (double)cycles / per_ms : 0.0;
#elif defined(CLOCK_THREAD_CPUTIME_ID) && !defined(_WIN32)
    timespec t;
    return clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t) == 0 ? t.tv_sec * 1e3 + t.tv_nsec / 1e6 : 0.0;
#else
    return 0.0;
#endif
}

// The room for the scenery's callbacks in the next frame, from what the last one took.
void measure_room(double busy_ms, double rate_ms) {
    Adaptive& d = s_adapt;
    const double frame_s = rate_ms / 1000.0;
    const double extra_ms = d.frame_extra_ns / 1e6, calls_ms = d.frame_calls_ns / 1e6;
    const double k = 1.0 - std::exp(-frame_s / kBaseTau);
    if (calls_ms > 0.5) {
        // Below 0 when worker threads run a part of the callbacks (SFASSAULT_PASS_WORKERS): the pass
        // then takes the guest thread less than their sum.
        const double over = std::clamp((extra_ms - kPassFixedMs) / calls_ms - 1.0, second_pass::worker_count() > 1 ? -0.8 : 0.0, 1.5);
        d.over_share += (over - d.over_share) * k;
    }
    if (busy_ms > 0.0) {
        const double base = std::clamp(busy_ms - extra_ms, 0.0, 4.0 * rate_ms);
        if (d.base_ms <= 0.0) d.base_ms = base;
        d.base_dev += (std::fabs(base - d.base_ms) - d.base_dev) * k;
        d.base_ms += (base - d.base_ms) * k;
    }
    // The callbacks that run in any case, next to the ships': those that only draw the strips
    // widescreen adds.
    double strips = calls_ms - d.frame_actor_ns / 1e6;
    for (const Obj& o : s_objs)
        if (o.visible()) strips -= o.frame_ns / 1e6;
    d.strips_ms += (std::max(strips, 0.0) - d.strips_ms) * k;
    const double left = kUse * rate_ms - d.base_ms - 0.5 * d.base_dev - kPassFixedMs;
    const double room = left / (1.0 + d.over_share) - d.actor_ms - d.strips_ms;
    d.slow_frames = busy_ms > rate_ms ? d.slow_frames + 1 : 0;
    d.room_ms = std::max(std::min(room, d.limit_ms), std::min(d.cheap_ms, kCheapMost));
}

// Each guest frame: which of the objects in view are held back, and which come back.
void choose_objects(double frame_s) {
    Adaptive& d = s_adapt;
    const uint32_t last = s_guest_frame - 1;
    double planned = 0.0, cheap_ms = 0.0;
    int wanted = 0, held = 0;
    const double fade_out = d.slow_frames >= kSlowFrames ? kFadeOutSlow : kFadeOut;
    for (Obj& o : s_objs) {
        const bool here = o.wanted == last;
        o.fade = o.on ? std::min(1.0, o.fade + frame_s / kFadeIn) : std::max(0.0, o.fade - frame_s / fade_out);
        if (!here) continue;
        wanted++;
        held += !o.on;
        if (o.on) planned += cost_of(o);
        if (cheap(o)) cheap_ms += cost_of(o);
    }
    d.cheap_ms = cheap_ms;
    s_shown_wanted.store(wanted, std::memory_order_relaxed);
    s_shown_held.store(held, std::memory_order_relaxed);
    if (planned > kOver * d.room_ms) {
        d.last_full = d.at;
        d.far_over_frames = planned > kFarOver * d.room_ms + kFarOverMs ? d.far_over_frames + 1 : 0;
        if (++d.over_frames >= (int)(kOverFor / frame_s) || d.far_over_frames >= kOverFrames ||
            d.slow_frames >= kSlowFrames)
            while (planned > d.room_ms) {
                const double need = planned - d.room_ms;
                // The smallest on the screen that covers it, else the one that costs the most for its
                // size. The large and cheap ones go last.
                Obj* best = nullptr;
                for (Obj& o : s_objs) {
                    if (!o.on || o.wanted != last) continue;
                    if (!best) {
                        best = &o;
                        continue;
                    }
                    if (cheap(o) != cheap(*best)) {
                        if (cheap(*best)) best = &o;
                        continue;
                    }
                    const bool a = cost_of(o) >= need, b = cost_of(*best) >= need;
                    if (a != b ? a : a ? area(o) < area(*best) : price(o) > price(*best)) best = &o;
                }
                if (!best) break;
                best->on = false;
                // One that has only just come into view, after a camera cut say, goes at once.
                if ((s_guest_frame - best->came) * frame_s < kNewFor) best->fade = 0.0;
                best->changed_at = d.at;
                planned -= cost_of(*best);
            }
    } else {
        d.over_frames = d.far_over_frames = 0;
        if (planned > kFill * d.room_ms) d.last_full = d.at;
        if (d.at - d.last_full >= (int64_t)(kRoomFor * 1e9) && d.at - d.last_back >= (int64_t)(kNextFor * 1e9)) {
            Obj* best = nullptr;
            for (Obj& o : s_objs)
                if (!o.on && o.wanted == last && d.at - o.changed_at >= (int64_t)(kOffFor * 1e9) &&
                    planned + cost_of(o) <= kFill * d.room_ms && (!best || price(o) < price(*best)))
                    best = &o;
            if (best) {
                best->on = true;
                best->changed_at = d.last_back = d.at;
                planned += cost_of(*best);
            }
        }
    }
    d.planned_ms = planned;
}

void adapt(uint32_t guest_frame) {
    static double busy_at;
    const double busy_now = thread_cpu_ms();
    Adaptive& d = s_adapt;
    // The frame just done, with its wait for the pass's workers.
    const double busy_ms = busy_at > 0.0 && busy_now > busy_at ? busy_now - busy_at + d.frame_wait_ns / 1e6 : 0.0;
    busy_at = busy_now;
    if (FILE* f = adaptive_log()) {  // the frame just done: what was drawn, and what was held back
        fprintf(f, "%u %u %lld %.3f %.3f %.3f %.3f %.3f %zu", guest_frame, d.frame, (long long)d.at, d.ema_ms,
                d.room_ms, d.limit_ms < kNoLimit ? d.limit_ms : -1.0, d.factor, d.actor_factor, s_marked.size());
        for (uint32_t o : s_marked) fprintf(f, " %X:%X", o, mem_r32(o + 44));  // object:its draw callback
        fprintf(f, " busy %.3f drawn %zu", busy_ms, s_drawn.size());
        for (const Drawn& o : s_drawn) fprintf(f, " %X:%u", o.object, o.ns);
        size_t held = 0;
        for (const Obj& o : s_objs) held += o.wanted == s_guest_frame && o.fade < 1.0;
        fprintf(f, " held %zu", held);
        for (const Obj& o : s_objs)
            if (o.wanted == s_guest_frame && o.fade < 1.0) fprintf(f, " %X:%.3f", o.object, o.fade);
        fprintf(f, " sizes %zu", s_sizes.size());
        for (const auto& o : s_sizes) fprintf(f, " %X:%.4f", o.first, o.second);
        fprintf(f, " budget %.3f %.3f %.3f %.3f %.3f\n", d.base_ms, d.base_dev, d.over_share, d.planned_ms,
                d.frame_extra_ns / 1e6);
        s_marked.clear();
        s_drawn.clear();
        s_sizes.clear();
    }
    s_guest_frame = guest_frame;
    const double top = max_factor();
    const uint32_t fps = frame_rate::target();
    uint32_t frame;
    int64_t at;
    latency::last_presented(&frame, &at);
    if (!s_adaptive.get() || top <= 1.0 || clock_scale() <= 0 || !fps) {
        d.on = false;
        d.actors = d.ceiling = 1.0;
        d.limit_ms = kNoLimit;
        d.limit_hold = kLimitHold;
        d.limit_until = d.limit_grew = 0;
        d.ema_ms = d.base_ms = d.base_dev = 0.0;
        d.late = false;
        d.over_since = 0;
        d.fps = 0;
        forget_objects();
        s_shown_held.store(0, std::memory_order_relaxed);
    } else {
        const double rate_ms = 1000.0 / fps;
        if (!d.on || fps != d.fps) {
            d.on = true;
            d.base_ms = d.base_dev = 0.0;
            forget_objects();
        }
        // What the frame just done took, object by object, smoothed over about kCostTau.
        const double k = 1.0 - std::exp(-1.0 / (kCostTau * fps)), rise = 1.0 - std::exp(-1.0 / (kRiseTau * fps));
        d.actor_ms += (d.frame_actor_ns / 1e6 - d.actor_ms) * k;
        d.actor_kb += (d.frame_actor_bytes / 1024.0 - d.actor_kb) * k;
        for (Obj& o : s_objs) {
            if (!o.frame_ns || !o.visible()) continue;
            // A callback the PC interrupted takes much longer once: it counts as kCostMost times the usual.
            double ms = o.frame_ns / 1e6;
            // Twice in a row, or in its first frames in view, it is what the object costs now: one last
            // seen far away costs many times more near by.
            const double most = kCostMost * std::max(o.ms, kNewMs);
            const bool more = o.ms >= 0.0 && ms > most;
            if (o.ms < 0.0 || s_guest_frame - o.came <= 2 || (more && o.more)) o.ms = ms;
            else o.ms += (std::min(ms, most) - o.ms) * (ms > o.ms ? rise : k);
            o.more = more;
            auto kind = std::find_if(s_kinds.begin(), s_kinds.end(), [&o](const Kind& q) { return q.callback == o.callback; });
            if (kind != s_kinds.end()) kind->ms += (o.ms - kind->ms) * 0.01;
            else if (s_kinds.size() < 256) s_kinds.push_back({o.callback, o.ms});
        }
        measure_room(busy_ms, rate_ms);
        for (Obj& o : s_objs) o.frame_ns = 0;
        const uint32_t n = frame - d.frame;
        const int64_t span = at - d.at;
        if (!n) {
            // No new frame on the screen since the last guest frame: nothing to measure.
        } else if (fps != d.fps || !d.ema_ms || !d.at || span <= 0 || span / n > kGap) {
            if (span <= 0 || span / n > kReset) forget_objects();
            if (fps != d.fps) d.best_ms = kBestMax * rate_ms;
            d.fps = fps;
            d.ema_ms = d.best_ms;  // afresh
            d.over_since = 0;
            d.grow_from = at;
        } else {
            const double frames_s = n * rate_ms / 1000.0;  // the frames' time had they been on time
            const double ms = std::min(span / 1e6 / n, kClamp * rate_ms);
            d.ema_ms += (ms - d.ema_ms) * (1.0 - std::exp(-frames_s / kTau));
            if (d.ema_ms < d.best_ms)
                d.best_ms = std::max(rate_ms, d.best_ms + (d.ema_ms - d.best_ms) * (1.0 - std::exp(-frames_s / kBestTau)));
            const double r = d.ema_ms / d.best_ms;
            if (r > kLate && !d.over_since) d.over_since = at;
            if (r <= kLate) d.over_since = 0;
            if (r > kLate && at - d.over_since < (int64_t)(kLateFor * 1e9)) {
                // Over, but not for long yet: hold.
            } else if (r > kLate) {
                const double scenery = d.planned_ms * (1.0 + d.over_share);
                const bool actors_cost = d.actor_ms >= kActorCheapMs || d.actor_kb >= kActorCheapKb;
                const bool stuck = at - d.over_since >= (int64_t)(kStuckFor * 1e9);
                if (scenery >= kSceneryShare * rate_ms || (stuck && scenery >= 0.1)) {
                    d.limit_ms = std::min(d.limit_ms, d.planned_ms) * kLimitCut;
                    if (d.limit_grew && at - d.limit_grew < (int64_t)(kForget * 1e9))
                        d.limit_hold = std::min(d.limit_hold * 2.0, kLimitHoldMax);
                    else if (d.limit_grew && at - d.limit_grew > (int64_t)(kLimitHoldMax * 1e9))
                        d.limit_hold = kLimitHold;
                    d.limit_grew = 0;
                    d.limit_until = at + (int64_t)(d.limit_hold * 1e9);
                    d.late = true;
                    d.over_since = at - (int64_t)(((stuck ? kStuckFor : kLateFor) - kSettle) * 1e9);
                } else if (scenery < kSceneryShare * rate_ms && actors_cost && d.actors > 0.0) {
                    if (!d.late) d.ceiling = std::max(0.0, d.actors - kMargin);
                    d.late = true;
                    d.actors -= kShed * frames_s * std::min(1.0 + (r - kLate) * 10.0, 4.0);
                }
                // Else neither costs enough to be the cause: hold.
                d.late_at = d.grow_from = at;
            } else {
                d.late = false;
                if (r < kOnTime && at - d.grow_from > (int64_t)(kHold * 1e9)) {
                    if (at - d.late_at > (int64_t)(kForget * 1e9)) d.ceiling = 1.0;
                    d.actors += (d.actors < d.ceiling ? kGrowFast : kGrowSlow) * (span / 1e9);
                    if (d.limit_ms < kNoLimit && at >= d.limit_until) {
                        if (!d.limit_grew) d.limit_grew = at;
                        d.limit_ms += kLimitGrow * (span / 1e9);
                        if (d.limit_ms > rate_ms) d.limit_ms = kNoLimit;
                    }
                }
            }
            d.actors = std::clamp(d.actors, 0.0, 1.0);
            if (d.actor_ms < kActorCheapMs && d.actor_kb < kActorCheapKb) d.actors = 1.0;
        }
        d.at = at;
        choose_objects(rate_ms / 1000.0);
        s_objs.erase(std::remove_if(s_objs.begin(), s_objs.end(),
                                    [guest_frame, fps](const Obj& o) {
                                        return guest_frame - o.wanted > (uint32_t)(kObjForget * fps);
                                    }),
                     s_objs.end());
    }
    d.frame = frame;
    d.at = at;
    d.frame_actor_ns = d.frame_actor_bytes = d.frame_calls_ns = d.frame_extra_ns = d.frame_wait_ns = 0;
    d.factor = top;
    // Unlimited (hidden, for tests) shrinks from 8x.
    d.actor_factor = d.actors >= 1.0 ? top : 1.0 + (std::min(top, (double)kShownMax) - 1.0) * d.actors;
    d.started = true;
    static const bool replaying = (load_replayed(), !s_replayed.empty());
    if (replaying && guest_frame < s_replayed.size() && s_replayed[guest_frame].factor > 0.0) {
        const Replayed& p = s_replayed[guest_frame];
        d.on = true;
        d.factor = p.factor;
        d.actor_factor = p.actor_factor;
        s_objs.clear();
        for (const auto& h : p.held) {
            Obj o{h.first, 0};
            o.on = false;
            o.fade = h.second;
            o.wanted = guest_frame;  // decided: want() leaves it as it is
            s_objs.push_back(o);
        }
        d.room_ms = kNoLimit;  // every other object is drawn
        d.planned_ms = 0.0;
    }
    s_shown_scenery.store((float)d.factor, std::memory_order_relaxed);
    s_shown_actors.store((float)d.actor_factor, std::memory_order_relaxed);
}

// The performance overlay's Full view (Interface > Overlays): the factor the second pass draws
// to now, for the scenery and for the ships, as the last guest frame set it. Read on the main
// thread, which is why the two are atomics.
void perf_line(std::vector<std::string>& out) {
    const float scenery = s_shown_scenery.load(std::memory_order_relaxed);
    const float actors = s_shown_actors.load(std::memory_order_relaxed);
    const int wanted = s_shown_wanted.load(std::memory_order_relaxed), held = s_shown_held.load(std::memory_order_relaxed);
    char text[128];
    if (max_factor() <= 1.0 || scenery <= 0.0f) snprintf(text, sizeof text, "draw distance: Original");
    else if (std::fabs(scenery - actors) < 0.05f) snprintf(text, sizeof text, "draw distance: %.2fx", scenery);
    else snprintf(text, sizeof text, "draw distance: %.2fx (ships %.2fx)", scenery, actors);
    out.push_back(text);
    if (held > 0) {
        snprintf(text, sizeof text, "far objects drawn: %d of %d", wanted - held, wanted);
        out.push_back(text);
    }
}

struct Adapt {
    Adapt() {
        settings::on_guest_frame(adapt);
        menu::perf_lines(perf_line);
    }
} s_adapt_hook;

// What the extra drawing goes to this frame, for the object whose callback is running: the
// slider's factor, or 1 for an object held back (it is drawn as at Original).
double factor() {
    if (!s_adapt.started) return max_factor();
    const uint32_t object = second_pass::current_object();
    if (is_actor(object)) return s_adapt.actor_factor;
    if (!s_adapt.on || !object) return s_adapt.factor;
    const Obj* o = find_obj(object);
    return o && !o->visible() ? 1.0 : s_adapt.factor;
}
// The fade of the object the second pass draws now (above).
double fade_now() {
    if (!s_adapt.on) return 1.0;
    const Obj* o = find_obj(second_pass::current_object());
    return o ? o->fade : 1.0;
}
// In the game's own pass with the option at work: the scenery object whose callback is running.
Obj* chosen_object() {
    if (!s_adapt.on || !s_adapt.started) return nullptr;
    const uint32_t object = second_pass::current_object();
    if (!object || is_actor(object)) return nullptr;
    const uint32_t callback = mem_r32(object + 44);
    Obj* o = find_obj(object);
    if (o && o->callback != callback) {  // its memory holds another object now
        if (o->callback) *o = Obj{object, callback};
        else o->callback = callback;  // from a replayed log, which does not tell it
    }
    if (!o && s_objs.size() < 1024) {
        s_objs.push_back(Obj{object, callback});
        o = &s_objs.back();
    }
    return o;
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
// SP_LOCAL (second_pass.h): each worker thread of the second pass has its own.
SP_LOCAL CPU s_copy;
SP_LOCAL bool s_shadow;
SP_LOCAL double s_shadow_scale = 1.0;  // what the shadow's reads are multiplied by
SP_LOCAL double s_pending = -1.0;      // the shadow's share
SP_LOCAL bool s_pending_on;
SP_LOCAL double s_pending_size = 0.0;  // the model's size on the screen
SP_LOCAL Obj* s_pending_obj;           // the object of the shadow's share, with the option at work
SP_LOCAL double s_pending_strip = -1.0;  // the share at Original's distance in the wide view, for one held back
SP_LOCAL double s_last_factor = 1.0;   // what the second pass's latest read was multiplied by

// Widescreen (issue #149): fn_80068C7C also tests the model against the game's 4:3 view
// (wide_cull.h), so a model wholly in a strip widescreen adds is "not in view". In the game's
// own pass the shadow evaluation sees the wide frame's view, and a model only it draws marks
// its object as draw distance does; in the second pass the call itself sees the wide view.
SP_LOCAL wide_cull::SavedView s_wide_view;  // the camera's own view, while the second pass's call runs
SP_LOCAL uint32_t s_game_drew = 0;          // second pass: the object whose model the game drew at full
void end_wide_view() {
    wide_cull::restore_view(s_wide_view);
    s_wide_view = wide_cull::SavedView();
}

bool drawn(double share) { return share >= 0.0 && share < 1.0; }

// How large the model the share functions are called for is on the screen: its sphere's radius (f1)
// over its distance (r3: its position), as a share of half the game's view across. 1 fills the view.
constexpr uint32_t kCamera = 0x80385190u;  // the camera both read (sda-32656)
constexpr uint32_t kCameraPos = 80, kConeSin = 148, kConeCos = 152;
constexpr double kSizeMax = 10.0;
double screen_size(const CPU* c) {
    const auto rf = [](uint32_t a) {
        const uint32_t u = mem_r32(a);
        float f;
        memcpy(&f, &u, 4);
        return (double)f;
    };
    const uint32_t cam = mem_r32(kCamera), pos = c->r[3];
    const auto in_ram = [](uint32_t a) { return a >= 0x80000000u && a < 0x81800000u - 256; };
    if (!in_ram(cam) || !in_ram(pos)) return 0.0;
    double sq = 0.0;
    for (uint32_t i = 0; i < 12; i += 4) {
        const double x = rf(pos + i) - rf(cam + kCameraPos + i);
        sq += x * x;
    }
    const double radius = std::fabs(c->f[1].d), across = rf(cam + kConeSin) / rf(cam + kConeCos);
    const double size = radius / (std::sqrt(sq) * across);
    return size >= 0.0 && size < kSizeMax ? size : size >= kSizeMax ? kSizeMax : 0.0;
}

// The fade (fn_80070B80): full strength below 0.8 of the range, (1 - share) x 5 from there.
constexpr double kFadeFrom = 0.8;

}  // namespace

// The share `fn` gives at another distance: every read of the distance times `scale`, and the range
// the caller passed (range_arg, below) times `ratio`. In the wide frame's view with `widen`.
static double shadow_share(CPU* c, void (*fn)(CPU*), int range_arg, double scale, double ratio, bool widen) {
    // The registers are all the function reads or writes.
    memcpy(&s_copy, c, offsetof(CPU, spr));
    s_copy.host = c->host;
    s_shadow_scale = scale;
    if (range_arg && s_copy.f[2].d > 0.0 && ratio != 1.0) {
        const double r = s_copy.f[2].d * ratio;
        s_copy.f[2].d = r;
        s_copy.ps1[2] = r;
    }
    wide_cull::SavedView view;
    const bool widened = widen && wide_cull::widen_view(&view);
    second_pass::Timed timed(second_pass::kTimeShadow);
    s_shadow = true;
#ifdef GCN_THREAD_CONTEXT
    volatile uint64_t& clock = *t_gcn.vcount;  // the thread's own clock (a worker's, in the pass)
#else
    volatile uint64_t& clock = g_vcount;
#endif
    const uint64_t count = clock;
    fn(&s_copy);
    clock = count;
    s_shadow = false;
    if (widened) wide_cull::restore_view(view);
    return s_copy.f[1].d;
}

// range_arg: the function takes its range in f2 when that is above 0 (fn_80068C7C).
extern "C" void sfassault_share_enter(CPU* c, void (*fn)(CPU*), int range_arg) {
    s_pending_on = false;
    if (s_shadow) return;
    end_wide_view();
    const bool pass2 = second_pass::running();
    if (pass2) s_game_drew = 0;
    if (FILE* t = second_pass::trace()) fprintf(t, "S %08X %llu radius %.2f size %.4f at %llu ns\n", c->lr, (unsigned long long)g_vcount,
                                            c->f[1].d, screen_size(c), (unsigned long long)second_pass::now_ns());
    // Only fn_80068C7C (range_arg) tests the view.
    const bool wide = range_arg && wide_cull::share_view_wide();
    if (!clock_is_virtual()) return;
    if (pass2) {
        // The game's own share: its distance, its view. The call itself sees the wide view.
        if (factor() == 1.0 && !wide) return;
        s_pending = shadow_share(c, fn, range_arg, 1.0, 1.0 / s_last_factor, false);
        s_pending_on = true;
        if (wide) wide_cull::widen_view(&s_wide_view);
        return;
    }
    // In the game's own pass, a share asked outside a callback of fn_8003CA20 draws nothing more.
    if (!second_pass::current_object()) return;
    // Nor in a view that the screen does not show (cpu_screens.h, issue #204).
    if (cpu_screens::view_hidden()) return;
    // The share at the setting's distance, in the wide frame's view. For an object held back also
    // whether the wide view alone, at the game's distance, draws the model: it is marked for that.
    s_pending_obj = chosen_object();
    s_pending_size = s_pending_obj || adaptive_log() ? screen_size(c) : 0.0;
    // One model is enough to mark the object, and one to know that it is wanted. Its largest model
    // is looked for when it comes into view and each kSizeEvery frames.
    if (!adaptive_log() && !(s_pending_obj && s_pending_obj->sizing()) && second_pass::marked(second_pass::kDrawDistance) &&
        (!s_pending_obj || s_pending_obj->wanted == s_guest_frame))
        return;
    const double f = s_pending_obj ? s_adapt.factor : factor();
    if (f == 1.0 && !wide) return;
    s_pending_strip = -1.0;
    if (s_pending_obj && !s_pending_obj->visible()) {
        if (wide) s_pending_strip = shadow_share(c, fn, range_arg, 1.0, 1.0, true);
        // Known to be wanted this frame: its other models tell nothing more.
        if (s_pending_obj->wanted == s_guest_frame && !s_pending_obj->sizing() && !adaptive_log()) {
            s_pending = -1.0;
            s_pending_on = true;
            return;
        }
    }
    s_pending = shadow_share(c, fn, range_arg, f, f, wide);
    s_pending_on = true;
}

extern "C" void sfassault_share_done(CPU* c) {
    if (s_shadow) return;
    end_wide_view();
    if (FILE* t = second_pass::trace()) fprintf(t, "D %.4f\n", c->f[1].d);
    if (!s_pending_on) return;
    s_pending_on = false;
    if (second_pass::running()) {
        // The game's own pass drew this one at full strength. An object wide culling marked
        // still draws it, for its joints in the strips widescreen adds (wide_cull.cpp).
        if (drawn(s_pending) && s_pending < kFadeFrom) {
            s_game_drew = second_pass::current_object();
            if (!(second_pass::marks() & second_pass::kWideCull)) {
                c->f[1].d = -1.0;
                c->ps1[1] = -1.0;
            }
        } else if (const double fade = fade_now();
                   fade < 1.0 && drawn(c->f[1].d) && c->f[1].d * s_last_factor >= kFadeFrom) {
            // Coming or going (adaptive): the game's own fade, from full strength at 0.8 to nothing
            // at 1. Not a model within the game's own distance, which is here for a strip.
            const double share = c->f[1].d, strength = share < kFadeFrom ? 1.0 : (1.0 - share) * 5.0;
            c->f[1].d = c->ps1[1] = 1.0 - strength * fade / 5.0;
        }
        return;
    }
    const double own = c->f[1].d;
    if (drawn(own) && own < kFadeFrom) return;   // full strength either way
    const double below = drawn(own) ? kFadeFrom : 1.0;
    const auto more = [below](double share) { return drawn(share) && share < below; };
    if (adaptive_log() && more(s_pending)) {
        const uint32_t object = second_pass::current_object();
        if (s_sizes.empty() || s_sizes.back().first != object) s_sizes.push_back({object, 0.0f});
        s_sizes.back().second = std::max(s_sizes.back().second, (float)s_pending_size);
    }
    if (more(s_pending) && (!s_pending_obj || want(s_pending_obj, s_pending_size))) {
        if (adaptive_log() && factor() > 1.0 && !second_pass::marked(second_pass::kDrawDistance))
            s_marked.push_back(second_pass::current_object());
        second_pass::mark(second_pass::kDrawDistance);
    } else if (s_pending_obj && more(s_pending_strip)) {
        second_pass::mark(second_pass::kDrawDistance);  // held back: only the strips widescreen adds
    }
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

namespace draw_distance {

void pass_done(uint64_t ns) { s_adapt.frame_extra_ns += ns; }
void pass_waited(uint64_t ns) { s_adapt.frame_wait_ns += ns; }

void drawn_in_pass(uint32_t object, uint32_t bytes, uint64_t ns) {
    if (adaptive_log()) s_drawn.push_back({object, (uint32_t)std::min<uint64_t>(ns, ~0u)});
    s_adapt.frame_calls_ns += ns;
    if (is_actor(object)) {
        s_adapt.frame_actor_ns += ns;
        s_adapt.frame_actor_bytes += bytes;
    } else if (s_adapt.on) {
        if (Obj* o = find_obj(object)) o->frame_ns += ns;
    }
}

bool game_drew_model() { return s_game_drew && s_game_drew == second_pass::current_object(); }

}  // namespace draw_distance
