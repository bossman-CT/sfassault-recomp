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
#include "mmu.h"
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
#include <unordered_map>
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
                             "models as it has time for, the largest first. The others stay as at Original, and fade in "
                             "when there is time. Never less than Original. Has no effect at Original.");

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
// - What is chosen. The models, one by one (model_key): one object of the city holds most of it and
//   takes 6 ms, so whole objects cannot be chosen well. In an object whose callback draws its models
//   through the scenery's two drawers, each model has its own state, and the second pass decides when
//   the model's share is asked. Any other object is chosen as a whole, in the game's own pass.
// - The cost. The time from a model's share to the next one, or the whole callback, in the second
//   pass, smoothed over kCostTau (kRiseTau while it rises) over the frames it is drawn in and kept
//   while it is not. The pass's own work, the second flush and the walk are added as a share of it
//   (over_share). One not drawn yet is taken to cost what the others of its callback do.
// - The worth. The size on the screen (screen_size), less for a model that costs more than most
//   (worth_of). So the large models are drawn first, and what is left out is the smallest.
// - The bar. The models in view, the one worth the most first, fit in the room down to some worth.
//   One that comes into view is drawn from its first frame if it is worth more than that, else it is
//   held back from its first frame. So a camera turn changes nothing on the screen but what the turn
//   itself brings.
// - Too much for the room (kOver, for kOverFor while the thread works kThreadBusy of a frame or a limit
//   is set; sooner if it is far too much, or if the thread is a whole frame behind, kLagMost): the models worth
//   the least go, kStep of what is drawn at a time, one step each kStepFor, until the rest fits. Never a
//   whole group at once: that showed the most (#195).
//   And a large model goes only once the thread works longer than a frame, or a limit is set: up to
//   there no frame is late, and a building that goes is what the player sees.
// - Back. One held back for kOffFor that is worth clearly more than the bar comes back, kBackShare of
//   the room each kNextFor. If there is no room, those below the bar make place for it, but no large
//   one does: one building for another is only flicker.
// - A model that goes or comes while it is in view fades (kFadeOut, kFadeIn), with the fade the game
//   itself gives a model at the end of its range. One in view for less than kNewFor goes at once:
//   after a camera cut the costs are only known after a frame or two.
// - A new scene (most of the view, by its cost, came at once: a mission's start, a camera cut) is
//   learned afresh. While a load shows black the game needs 1 ms a frame, and 5 ms when Corneria then
//   starts. Smoothed over kBaseTau, the room shrank for half a second, and the city was drawn and then
//   faded while the player looked at it. So the times and costs come from only the new scene's own
//   frames at first, and after kSceneSamples of them (kSceneFor at most) the whole view is chosen
//   once, without a fade, by the middle value of each time (settle_scene). It fills kSceneUse of the
//   room, and the large models may use up to kSceneLarge of it. For kSceneHold after that all but the
//   smallest stay, unless the thread or the frames take longer than kSceneSlow of a frame. Less than
//   that is not lateness until then.
// - A little too much (more than the room, less than kOver): the smallest (kTrimMost) go a few at a time
//   (kTrim) with a slow fade, before frames are late.
// - The models past the slider's own range (longer_range) count for less (kBeyond) and never as large, so
//   they go first. They, and the smallest (kSmall), come only while the rest leaves room (kSmallFill).
// - Large models (kLarge) that cost next to nothing (kCheapMs) always have kCheapMost, also when the
//   game alone fills the frame or frames are late.
//
// A model held back is drawn as at Original: the game's own pass draws what it always does. The
// others keep the slider's whole distance.
//
// Actors (issue #176): the ships, which are few, small and cheap to draw again, but are what the
// player looks for, are never held back for the room. In the mission 3 space battle Star Wolf's
// fighters fight 200 to 400 units out, at 2 to 4 times the game's range. An object is an actor by
// its draw callback (is_actor). Their distance shrinks only when frames are late with no scenery
// left to hold back, and only while their own drawing costs enough (kActorCheapMs). The hatchers of
// mission 9, its targets, are actors too: six creatures under the map, only 0.1 to 0.2 of half the view
// across from the Arwing (issue #195).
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
// Late (more than kLate over the budget) for kLateFor, or kLateElse if the guest thread has time left:
// frames are late for up to about 1.2 s several times a minute in missions 7 and 9, whatever is drawn
// (#195), and a cut then takes the buildings away for nothing. The extra drawing is then limited to
// kLimitCut of what it costs now, if it costs enough to be the cause (kSceneryShare of the frame) or
// the frames are late for kStuckFor (GPU time, which the cost does not show). After kCutSettle the cut
// must have taken kHelped of the lateness away. If it has, another follows while frames are late, up
// to kCutsMost. If not, and the guest thread is not what is late, the limit goes back to what it was, and
// there is no cut for kNoCutFor: something else makes the frames late. A limit holds for kLimitHold,
// twice as long each time it was needed again soon after it grew, and then grows. Single late frames
// come about twice a second in mission 3 even at Original (#176), and in clusters in the mission 9
// low flight (#195): they are not lateness.
//
// Unpaced (--fast) has no budget: everything is drawn, so such runs stay the same. A gap longer
// than kGap (a load, a pause, the menu) starts the frame time afresh.
constexpr double kTau = 0.12;        // s, smoothing of the frame time
constexpr double kClamp = 1.3;       // the most one frame counts, times 1/rate
constexpr double kLate = 1.05;       // frame time over budget that is late
constexpr double kLateFor = 0.5;     // s it must last first, if the guest thread is what is late
constexpr double kLateElse = 1.5;    // and if it is not
constexpr double kOnTime = 1.02;     // frame time over budget below which a limit may grow
constexpr double kBestMax = 1.1;     // where the best starts, times 1/rate
constexpr double kBestTau = 2.0;     // s
constexpr double kSettle = 0.25;     // s
constexpr double kCutSettle = 0.8;   // s until a cut shows in the frame time: its steps, their fade, the smoothing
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
constexpr double kCheapMost = 0.4;   // ms, all of them together: a versus match fills the frame alone
constexpr double kUse = 0.95;        // of a frame, for the game's work and the extra drawing
constexpr double kBaseTau = 0.25;    // s
constexpr double kPassFixedMs = 0.35;  // ms: the pass with nothing in it (its journal, the flush)
constexpr double kOver = 1.20;       // of the room
constexpr double kOverFor = 0.5;     // s
constexpr double kFarOver = 2.0;     // of the room, plus kFarOverMs: too much at once
constexpr double kFarOverMs = 0.5;
constexpr int kOverFrames = 3;       // for that
constexpr double kLagMost = 1.0;      // of a frame: or the thread is so far behind, over the frames before
constexpr double kLagFrame = 0.5;     // of a frame: the most that one frame counts for that
constexpr double kEnterWait = 0.5;   // s: held back when it came into view, it may come this soon
constexpr double kFill = 0.90;       // of the room, for one that comes back
constexpr double kSmallFill = 0.6;   // of the room: with those worth no more than kSmall
constexpr double kSmall = 0.025;     // of half the view across
constexpr double kBeyond = 0.5;      // of its worth: a model past the slider's own range
constexpr double kNextFor = 0.20;    // s
constexpr double kBackShare = 0.10;  // of the room: what may come back each time
constexpr double kBackOver = 1.25;   // over the bar: how much more one is worth that comes back
constexpr double kUnused = 0.75;     // of the room: with less than this drawn, they come back sooner
constexpr double kOffForUnused = 1.0;  // s, then, and worth no more than the bar
constexpr double kBarTau = 0.5;      // s, smoothing of the bar for that
constexpr double kStepFor = 0.10;    // s between two steps down
constexpr double kStep = 0.10;       // of what is drawn: one step down
constexpr double kStepFar = 0.25;    // and one while it is far too much, or the thread is too slow
constexpr double kOffFor = 4.0;      // s
constexpr double kFadeOut = 0.35;    // s
constexpr double kFadeOutSlow = 0.15;  // s, while the thread is too slow: a fading model still costs its time
constexpr double kFadeIn = 1.0;      // s
constexpr double kTrim = 0.03;       // of the room: the smallest that go each kNextFor while it is a little too much
constexpr double kTrimMost = 0.1;    // of half the view across: none worth more than that goes so
constexpr double kNewFor = 0.25;     // s in view: it goes without a fade
constexpr uint32_t kCutFrames = 3;   // after a camera cut the choice is made anew for so many frames
constexpr double kCutShare = 0.3;    // of the room: what comes into view at once in a cut
constexpr double kSceneShare = 0.5;  // of the view's cost, in one frame: a new scene
constexpr int kSceneSamples = 12;    // frames measured before the view is chosen
constexpr double kSceneFor = 0.25;   // s, at most
constexpr double kSceneUse = 0.75;   // of the room: the choice. The game's own work still grows after it
constexpr double kSceneLarge = 2.0;  // of the room: with the large models. Beside other programs the first frames are slow
constexpr double kSceneHold = 5.0;   // s after that choice: the models of it stay
constexpr double kSceneSeen = 0.1;   // of half the view across: those from this size on
constexpr double kSceneSlow = 1.25;  // of a frame: but not if the guest thread, or the frame, takes longer than this
constexpr double kNewMs = 0.05;      // ms: an object of a callback not seen yet
constexpr double kWorthMs = 0.010;   // ms: what most models cost, or less
constexpr double kOwnWorth = 8.0;    // times: an object that is not the scenery's
constexpr double kOwnMs = 0.1;       // ms: and that costs no more than this; less for one that does
constexpr double kWorthMost = 2.0;   // of half the view across: larger is not worth more
constexpr double kLimitCut = 0.7;
constexpr double kLimitHold = 5.0;   // s
constexpr double kLimitHoldMax = 20.0;
constexpr double kLimitGrow = 0.5;   // ms a second
constexpr double kLimitGrowBy = 0.3; // of itself a second, if that is more
constexpr double kHelped = 0.3;      // of the lateness: what a cut must take away
constexpr int kCutsMost = 3;         // in one lateness: to about a third
constexpr double kNoCutFor = 10.0;   // s after a cut that did not help
constexpr double kThreadBusy = 0.95; // of a frame: the guest thread is what is late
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
    uint64_t frame_extra_ns = 0;              // and all the extra drawing's (pass_done)
    double base_ms = 0.0, base_dev = 0.0;     // the guest thread's time a frame without it, smoothed
    double over_share = 0.3;                  // what the extra drawing costs more than its callbacks
    double strips_ms = 0.0;                   // the callbacks that only draw widescreen's strips
    double cheap_ms = 0.0;                    // what the large and cheap objects in view cost
    double limit_ms = kNoLimit;               // after lateness (above)
    double limit_hold = kLimitHold;
    int64_t limit_until = 0, limit_grew = 0;
    int cuts = 0;                             // in the lateness now
    double uncut_ms = kNoLimit;               // the limit before them
    double cut_ema = 0.0;                     // the frame time at the last one
    int64_t no_cut_until = 0;
    double busy_ms = 0.0;                     // the guest thread's time a frame, smoothed
    double room_ms = 0.0;                     // for the scenery's callbacks, this frame
    double planned_ms = 0.0;                  // what the models drawn are taken to cost
    double others_ms = 0.0;                   // what those drawn that are not large are taken to cost
    double owed_ms = 0.0;                     // large models that came with no room for them: others make place
    double spare_bar = 0.0;                   // and for the smallest and those past the slider's range
    double bar = 0.0, slow_bar = 0.0;         // the least worth that the room is enough for (choose_objects)
    double fading_ms = 0.0;                   // what those that go still cost
    int64_t last_step = 0;
    bool stepping = false;                    // too much is drawn, and goes step by step
    int over_frames = 0, far_over_frames = 0;
    double lag = 0.0;                         // frames: how far the guest thread is behind (measure_room)
    int64_t last_back = 0;
    bool scene_new = false;                   // a new scene, whose view is not chosen yet
    uint32_t scene_from = 0;                  // the guest frame it began in
    int samples = 1 << 20;                    // frames measured in this scene
    int64_t scene_hold = 0;                   // until then the models of its choice stay
    struct { double base, over, calls; } scene[kSceneSamples];  // what those frames took
} s_adapt;

// What the option draws or leaves out: a model of an object, or a whole object (key 0) whose callback
// does not ask for its models one by one through the scenery's drawers (model_key).
struct Obj {
    uint32_t object, callback;
    uint32_t key = 0;        // the model in the object (model_key); 0: the whole object
    bool models = false;     // of a whole object: its models are chosen one by one
    bool on = true;          // drawn further; false: held back
    bool slowly = false;     // held back while there is time: it fades over kFadeIn
    bool more = false;       // its last frame took much more than ms
    bool beyond = false;     // past the slider's own range (longer_range)
    bool shown = true;       // for the log: it was drawn at half strength or more
    float ms = -1.0f;        // its extra drawing a frame, smoothed; kept while held back; < 0: not known
    float fade = 1.0f;       // 0: not drawn further, 1: in full
    float size = 0.0f;       // on the screen (screen_size); of a whole object: its largest model
    float worth = 0.0f;      // what is drawn first (worth_of)
    uint32_t frame_ns = 0;   // this guest frame's drawing so far
    uint32_t wanted = 0;     // the guest frame it was last wanted in
    uint32_t came = 0;       // the guest frame it came into view in
    int64_t changed_at = 0;  // when it was last held back or came back
    bool visible() const { return on || fade > 0.0f; }
    // The frames in which a whole object's size is looked for anew, over all its models.
    bool sizing() const {
        return (s_guest_frame + (object >> 5)) % kSizeEvery == 0 || !came || s_guest_frame - came < 1;
    }
};
constexpr size_t kObjMost = 12000;
constexpr uint32_t kIndexSize = 1u << 15;
std::vector<Obj> s_objs;       // room for kObjMost from the start, so a pointer to one stays good in a frame
std::vector<uint16_t> s_index; // by hash of object and key: the place in s_objs plus 1, 0: none
std::vector<uint32_t> s_seen;  // the places in s_objs of those wanted in this guest frame
uint32_t index_at(uint32_t object, uint32_t key) {
    return ((object >> 5) * 0x9E3779B1u ^ key * 0x85EBCA6Bu) >> (32 - 15);
}
Obj* find_obj(uint32_t object, uint32_t key = 0) {
    if (s_index.empty()) return nullptr;
    for (uint32_t i = index_at(object, key);; i = (i + 1) % kIndexSize) {
        if (!s_index[i]) return nullptr;
        Obj& o = s_objs[s_index[i] - 1u];
        if (o.object == object && o.key == key) return &o;
    }
}
void index_obj(size_t place) {
    uint32_t i = index_at(s_objs[place].object, s_objs[place].key);
    while (s_index[i]) i = (i + 1) % kIndexSize;
    s_index[i] = (uint16_t)(place + 1);
}
Obj* add_obj(uint32_t object, uint32_t callback, uint32_t key) {
    if (s_index.empty()) {
        s_index.resize(kIndexSize);
        s_objs.reserve(kObjMost);
    }
    if (s_objs.size() >= kObjMost) return nullptr;
    Obj o{object, callback};
    o.key = key;
    s_objs.push_back(o);
    index_obj(s_objs.size() - 1);
    return &s_objs.back();
}
// What one costs in the second pass: its own, or the usual one of its callback (models apart).
struct Kind {
    uint32_t callback;
    bool model;
    double ms;    // the mean of the first cost of each
    int count = 1;
};
constexpr int kKindMost = 1000;  // the mean follows the last so many
std::vector<Kind> s_kinds;
double cost_of(const Obj& o) {
    if (o.ms >= 0.0f) return o.ms;
    for (const Kind& k : s_kinds)
        if (k.callback == o.callback && k.model == (o.key != 0)) return k.ms;
    return o.key ? kWorthMs : kNewMs;
}
// What is drawn first: the largest on the screen, and of two as large the cheaper one. With the square
// root it would be the area for the time. But a large model that goes is seen more than ten small
// ones that cost as much, so the cost counts for half of that.
//
// The scenery's objects all have one callback (kScenery). The others are what the mission is about:
// enemies, other targets, items. They are small on the screen, and nearly all cost 0.1 ms or less. So
// they go last (issue #195). But one in mission 9 costs 2 ms for a tenth of the view: with the same
// help it took the time of the shells around the hatchers. So the help shrinks with the cost.
constexpr uint32_t kScenery = 0x80072658u;
double worth_of(const Obj& o) {
    const double own = o.callback == kScenery ? 1.0 : std::max(1.0, kOwnWorth * std::min(1.0, kOwnMs / std::max(cost_of(o), 0.001)));
    const double worth = own * std::min((double)o.size, kWorthMost) * std::sqrt(std::sqrt(kWorthMs / std::max(cost_of(o), kWorthMs)));
    return o.beyond ? kBeyond * worth : worth;
}
// One past the slider's own range is never large here: it does not take the place of one within it.
bool is_large(const Obj& o) { return o.size >= kLarge && !o.beyond; }
bool cheap(const Obj& o) { return is_large(o) && cost_of(o) <= kCheapMs; }
void forget_objects() {
    s_objs.clear();
    s_seen.clear();
    std::fill(s_index.begin(), s_index.end(), (uint16_t)0);
    s_adapt.planned_ms = s_adapt.bar = s_adapt.spare_bar = s_adapt.slow_bar = 0.0;
    s_adapt.over_frames = s_adapt.far_over_frames = 0;
    s_adapt.lag = 0.0;
    s_adapt.stepping = false;
}
// Those not wanted for kObjForget go.
void forget_old(uint32_t guest_frame, uint32_t fps) {
    const auto old = [&](const Obj& o) { return guest_frame - o.wanted > (uint32_t)(kObjForget * fps); };
    const auto end = std::remove_if(s_objs.begin(), s_objs.end(), old);
    if (end == s_objs.end()) return;
    s_objs.erase(end, s_objs.end());
    std::fill(s_index.begin(), s_index.end(), (uint16_t)0);
    for (size_t i = 0; i < s_objs.size(); i++) index_obj(i);
}
bool s_replaying;              // SFASSAULT_ADAPTIVE_REPLAY is at work (below)
float replayed_fade(const Obj& o);
// It would be drawn further at the setting's distance. Whether it is to be. One that comes into view
// is decided here, before its first frame.
bool want(Obj* o, double size) {
    Adaptive& d = s_adapt;
    if (o->wanted == s_guest_frame) {
        o->size = std::max(o->size, (float)size);
        return o->visible();
    }
    o->size = o->key || o->sizing() ? (float)size : std::max(o->size, (float)size);
    const bool enters = !o->wanted || s_guest_frame - o->wanted > 2;
    if (enters) o->came = s_guest_frame;
    if (s_replaying) {
        o->fade = replayed_fade(*o);
        o->on = o->fade >= 1.0f;
    } else if (enters) {
        const double ms = cost_of(*o);
        o->worth = (float)worth_of(*o);
        if (cheap(*o) && d.cheap_ms + ms <= kCheapMost) {
            o->on = true;
            d.cheap_ms += ms;
        } else {
            // A large one also comes when the room is full, if the others can make place for it. Before, it was
            // held back for 1 to 3 s and came when it filled the view (#195).
            const double after = d.planned_ms + ms;
            const bool full = after > kOver * d.room_ms;
            o->on = o->worth >= (o->beyond ? std::max(d.bar, d.spare_bar) : d.bar) &&
                    (!full || (is_large(*o) && after - d.others_ms <= kOver * d.room_ms));
            if (o->on && full) d.owed_ms += ms;
        }
        o->fade = o->on ? 1.0f : 0.0f;
        o->changed_at = o->on ? d.at : d.at - (int64_t)((kOffFor - kEnterWait) * 1e9);
        if (o->on) d.planned_ms += ms;
    }
    o->wanted = s_guest_frame;
    s_seen.push_back((uint32_t)(o - s_objs.data()));
    return o->visible();
}

// The actors (above): objects whose draw callback is one of these. The fighters' callback
// (fn_80055918) draws the wingmen's and Star Wolf's fighters. The hatchers' is in a module, so it has an
// address only while that module is linked, and it can be another one each time.
// SFASSAULT_ADAPTIVE_ACTORS=<hex callbacks, comma-separated> replaces the list, for testing.
std::vector<uint32_t> s_actor_callbacks = {0x80055918u};
struct ModuleActor {
    uint32_t module, section, offset;
    uint32_t callback;  // where it is now, 0 while the module is not linked
} s_module_actors[] = {
    {11, 1, 0xC6AC, 0},  // m8.rel, missions 8 and 9: the hatchers
};
bool s_module_actors_on = true;
// Each guest frame, from the SDK's list of linked modules (0x800030C8: id at +0, next at +4, section
// table at +0x10).
void find_module_actors() {
    for (ModuleActor& a : s_module_actors) a.callback = 0;
    if (!s_module_actors_on) return;
    uint32_t m = 0, id = 0, sections = 0, base = 0;
    if (!vm_peek32(0x800030C8u, &m)) return;
    for (int n = 0; m && n < 64; n++) {
        if (!vm_peek32(m, &id)) return;
        for (ModuleActor& a : s_module_actors)
            if (a.module == id && vm_peek32(m + 0x10, &sections) && vm_peek32(sections + a.section * 8, &base) && base)
                a.callback = (base & ~1u) + a.offset;
        if (!vm_peek32(m + 4, &m)) return;
    }
}
struct ActorsFromEnv {
    ActorsFromEnv() {
        const char* e = getenv("SFASSAULT_ADAPTIVE_ACTORS");
        if (!e) return;
        s_actor_callbacks.clear();
        s_module_actors_on = false;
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
    for (const ModuleActor& a : s_module_actors)
        if (a.callback && callback == a.callback) return true;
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
struct Drawn { uint32_t object, ns; };
std::vector<Drawn> s_drawn;      // for the log: each object's callback in the second pass, host ns

// For testing: SFASSAULT_ADAPTIVE_REPLAY=<a log written by SFASSAULT_ADAPTIVE_LOG> uses the
// factors that log has for each guest frame, whatever the option or the pace. A paced run's
// choices can then be dumped frame by frame in an unpaced run of the same replay, without the
// dumps' cost changing them.
struct Fade {
    uint32_t object, key;
    float fade;
};
struct Replayed {
    double factor = 0.0, actor_factor = 0.0;  // 0 where the log has none
    std::vector<Fade> held;     // the whole objects not drawn in full, and their fade
    std::vector<Fade> changed;  // the models whose fade is not the one it was
};
std::vector<Replayed> s_replayed;  // by guest frame
void load_replayed() {
    const char* path = getenv("SFASSAULT_ADAPTIVE_REPLAY");
    FILE* f = path ? fopen(path, "r") : nullptr;
    if (!f) return;
    static char line[1 << 18];  // a line lists the objects marked that frame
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
                if (frame > 0) s_replayed[frame - 1].held.push_back({(uint32_t)object, 0, fade});
            }
        }
        // " models <count> <object>.<key>:<fade> ...": those whose fade is not the one they had before.
        if (const char* s = strstr(line, " models ")) {
            char* end;
            unsigned long count = strtoul(s + 8, &end, 10);
            while (count-- > 0) {
                const unsigned long object = strtoul(end, &end, 16);
                if (*end != '.') break;
                const unsigned long key = strtoul(end + 1, &end, 16);
                if (*end != ':') break;
                const float fade = strtof(end + 1, &end);
                if (frame > 0) s_replayed[frame - 1].changed.push_back({(uint32_t)object, (uint32_t)key, fade});
            }
        }
    }
    fclose(f);
    fprintf(stderr, "[sfassault] adaptive draw distance: %zu frames from %s\n", s_replayed.size(), path);
}
std::unordered_map<uint64_t, float> s_replayed_models;  // as the log's lines so far leave them
std::unordered_map<uint32_t, float> s_replayed_objects;  // this frame's
void replay_fades(const Replayed& p) {
    s_replayed_objects.clear();
    for (const Fade& h : p.held) s_replayed_objects[h.object] = h.fade;
    for (const Fade& h : p.changed) s_replayed_models[(uint64_t)h.object << 32 | h.key] = h.fade;
}
float replayed_fade(const Obj& o) {
    const auto whole = s_replayed_objects.find(o.object);  // a log from before the models has only these
    const float fade = whole != s_replayed_objects.end() ? whole->second : 1.0f;
    if (!o.key) return fade;
    const auto model = s_replayed_models.find((uint64_t)o.object << 32 | o.key);
    return model != s_replayed_models.end() ? std::min(fade, model->second) : fade;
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

// How much the frame just done counts in a smoothed time: k, or more while the scene has few frames. Its
// nth frame then weighs n times its first, as the first ones are the slowest.
double weight(double k) { return std::max(k, 2.0 / (std::max(s_adapt.samples, 1) + 1.0)); }

void set_room(double rate_ms) {
    Adaptive& d = s_adapt;
    const double left = kUse * rate_ms - d.base_ms - 0.5 * d.base_dev - kPassFixedMs;
    const double room = left / (1.0 + d.over_share) - d.actor_ms - d.strips_ms;
    d.room_ms = std::max(std::min(room, d.limit_ms), std::min(d.cheap_ms, kCheapMost));
}

// The room for the scenery's callbacks in the next frame, from what the last one took. The extra
// drawing is timed by the clock, the thread by its cycles: a frame whose extra drawing had to wait (the
// first ones of a scene do) can say that it took more than the whole frame. That one tells nothing.
void measure_room(double busy_ms, double rate_ms, bool measured) {
    Adaptive& d = s_adapt;
    const double frame_s = rate_ms / 1000.0;
    const double extra_ms = d.frame_extra_ns / 1e6, calls_ms = d.frame_calls_ns / 1e6;
    const double k = measured ? weight(1.0 - std::exp(-frame_s / kBaseTau)) : 0.0;
    const double over = calls_ms > 0.5 ? std::clamp((extra_ms - kPassFixedMs) / calls_ms - 1.0, 0.0, 1.5) : d.over_share;
    d.over_share += (over - d.over_share) * k;
    if (measured && busy_ms > 0.0) {
        const double base = std::clamp(busy_ms - extra_ms, 0.0, 4.0 * rate_ms);
        if (d.base_ms <= 0.0 || d.samples == 1) d.base_ms = base;
        d.base_dev += (std::fabs(base - d.base_ms) - d.base_dev) * k;
        d.base_ms += (base - d.base_ms) * k;
        d.busy_ms += (busy_ms - d.busy_ms) * k;
    }
    // What the callbacks take in any case, next to the ships': the walk through an object's models,
    // drawn or not, and the strips widescreen adds.
    double models = 0.0;
    for (const uint32_t i : s_seen)
        if (s_objs[i].visible()) models += s_objs[i].frame_ns / 1e6;
    const double strips = calls_ms - d.frame_actor_ns / 1e6 - models;
    d.strips_ms += (std::max(strips, 0.0) - d.strips_ms) * k;
    if (d.scene_new && measured && busy_ms > 0.0 && d.samples >= 1 && d.samples <= kSceneSamples)
        d.scene[d.samples - 1] = {std::clamp(busy_ms - extra_ms, 0.0, 4.0 * rate_ms), over, models};
    d.lag = std::max(0.0, d.lag + std::min(busy_ms / rate_ms - 1.0, kLagFrame));
    set_room(rate_ms);
}

// The view of a new scene is chosen now, once. With other programs at work some of its frames take twice
// the time of the others, and a mean over so few follows them. So the choice goes by the middle one of
// each time, without the first third of the frames, which are the slowest.
void settle_scene(double rate_ms) {
    Adaptive& d = s_adapt;
    const int n = std::min(d.samples, kSceneSamples), from = n / 3;
    if (n < 3) return;
    const auto middle = [&](auto value) {
        double v[kSceneSamples];
        for (int i = from; i < n; i++) v[i - from] = value(d.scene[i]);
        std::nth_element(v, v + (n - from) / 2, v + (n - from));
        return v[(n - from) / 2];
    };
    const double base = middle([](const auto& f) { return f.base; });
    if (base <= 0.0) return;  // no thread clock
    d.base_ms = base;
    d.base_dev = middle([base](const auto& f) { return std::fabs(f.base - base); });
    d.over_share = middle([](const auto& f) { return f.over; });
    double drawn_ms = 0.0;
    for (const uint32_t i : s_seen)
        if (s_objs[i].on) drawn_ms += cost_of(s_objs[i]);
    const double models = middle([](const auto& f) { return f.calls; });
    if (drawn_ms > models && models > 0.0)
        for (const uint32_t i : s_seen)
            if (Obj& o = s_objs[i]; o.on && o.ms > 0.0f) o.ms *= (float)(models / drawn_ms);
    set_room(rate_ms);
}

// Each guest frame: which of the models in view are held back, and which come back.
//
// All of them in view, the one that is worth the most first (worth_of), fit in the room down to some
// worth: the bar. So the bar follows the view and the room, and below it are the smallest. One that
// comes into view is measured against it (want). When too much is drawn, those that are worth the
// least go, a step at a time; one held back that is worth more than the bar comes back, and if the
// room is full, the ones below the bar make place for it.
constexpr int kBars = 160, kBarsPerOctave = 10, kBarLowest = -13;  // the bar is found to 1/10 of an octave
int bar_of(double worth) {
    const int b = worth > 0.0 ? (int)std::floor((std::log2(worth) - kBarLowest) * kBarsPerOctave) : 0;
    return std::clamp(b, 0, kBars - 1);
}
struct Ranked {
    float worth;
    uint32_t place;
    bool operator<(const Ranked& o) const { return worth < o.worth || (worth == o.worth && place < o.place); }
};
void hold_back(Obj& o, double frame_s) {
    o.on = o.slowly = false;
    // One that has only just come into view, after a camera cut say, goes at once.
    if ((s_guest_frame - o.came) * frame_s < kNewFor) o.fade = 0.0f;
    o.changed_at = s_adapt.at;
}
void choose_objects(double frame_s) {
    Adaptive& d = s_adapt;
    double planned = 0.0, cheap_ms = 0.0, fading = 0.0, new_ms = 0.0, came_ms = 0.0, view_ms = 0.0;
    int held = 0;
    const double fade_out = d.lag >= kLagMost ? kFadeOutSlow : kFadeOut;
    static double cost[kBars], large[kBars];
    std::fill(cost, cost + kBars, 0.0);
    std::fill(large, large + kBars, 0.0);
    // The scene is known well enough: its whole view is chosen now.
    bool settled = d.scene_new && (d.samples >= kSceneSamples || (s_guest_frame - d.scene_from) * frame_s >= kSceneFor);
    if (settled) settle_scene(frame_s * 1000.0);
    for (const uint32_t i : s_seen) {
        Obj& o = s_objs[i];
        const double ms = cost_of(o);
        o.fade = o.on ? std::min(1.0f, o.fade + (float)(frame_s / kFadeIn))
                      : std::max(0.0f, o.fade - (float)(frame_s / (o.slowly && d.lag < kLagMost ? kFadeIn : fade_out)));
        o.worth = (float)worth_of(o);
        cost[bar_of(o.worth)] += ms;
        if (is_large(o)) large[bar_of(o.worth)] += ms;
        held += !o.on;
        if (o.on) planned += ms;
        else if (o.fade > 0.0f) fading += ms;
        if (cheap(o)) cheap_ms += ms;
        if (s_guest_frame - o.came < kCutFrames) new_ms += ms;
        if (s_guest_frame - o.came <= 1) came_ms += ms;
        view_ms += ms;
    }
    if (came_ms > kSceneShare * view_ms && came_ms > kCutShare * d.room_ms) {
        d.scene_new = true;
        d.scene_from = s_guest_frame;
        d.samples = 0;
        d.scene_hold = 0;
        settled = false;
    }
    d.cheap_ms = cheap_ms;
    d.fading_ms = fading;
    s_shown_wanted.store((int)s_seen.size(), std::memory_order_relaxed);
    s_shown_held.store(held, std::memory_order_relaxed);
    // The least worth of what fits in it, and of the large models that fit in `most` with those.
    const auto bar_for = [](double ms, double most = 0.0, double* large_bar = nullptr) {
        const auto worth_at = [](int b) { return b > 0 ? std::exp2(kBarLowest + (double)b / kBarsPerOctave) : 0.0; };
        int b = kBars;
        double sum = 0.0;
        for (; b > 0 && sum + cost[b - 1] <= ms; b--) sum += cost[b - 1];
        if (large_bar) {
            int l = b;
            for (; l > 0 && sum + large[l - 1] <= most; l--) sum += large[l - 1];
            *large_bar = worth_at(l);
        }
        return worth_at(b);
    };
    // The smallest do not fill the room. What is left takes up a slow moment of the PC, so that no large
    // one goes for them.
    d.spare_bar = bar_for(kSmallFill * d.room_ms);
    d.bar = std::max(bar_for(kFill * d.room_ms), std::min(d.spare_bar, kSmall));
    // A camera cut brings a whole new view, and its first frame was chosen by the last view's bar. By
    // this frame the view and most costs are known: the choice is made anew, at once.
    if (new_ms > kCutShare * d.room_ms || settled) {
        double bar = d.bar, bar_large = d.bar;
        if (settled) bar = bar_for(kSceneUse * d.room_ms, kSceneLarge * d.room_ms, &bar_large);
        for (const uint32_t i : s_seen) {
            Obj& o = s_objs[i];
            if ((s_guest_frame - o.came >= kCutFrames && !settled) || (o.on && cheap(o) && !settled) ||
                o.on == (o.worth >= (is_large(o) ? bar_large : bar)))
                continue;
            planned += o.on ? -cost_of(o) : cost_of(o);
            o.on = !o.on;
            o.fade = o.on ? 1.0f : 0.0f;
            o.changed_at = o.on ? d.at : d.at - (int64_t)((kOffFor - kEnterWait) * 1e9);
        }
    }
    if (d.scene_new) {
        d.over_frames = d.far_over_frames = 0;
        d.lag = 0.0;
        d.stepping = false;
        d.ema_ms = d.best_ms;
        d.over_since = 0;
        d.busy_ms = std::min(d.busy_ms, kThreadBusy * frame_s * 1000.0);  // its first frames were slow
        d.scene_new = !settled;
        if (settled) d.scene_hold = d.at + (int64_t)(kSceneHold * 1e9);
    }
    // Smoothed as a logarithm. With room for all it falls to the lowest and is then 0.
    const double lowest = std::exp2((double)kBarLowest);
    const double k = 1.0 - std::exp(-frame_s / kBarTau);
    d.slow_bar = std::max(d.slow_bar, lowest) * std::pow(std::max(d.bar, lowest) / std::max(d.slow_bar, lowest), k);

    const bool keep = d.at < d.scene_hold && d.busy_ms <= kSceneSlow * frame_s * 1000.0;
    const auto may_go = [keep](const Obj& o) { return o.on && !(keep && o.size >= kSceneSeen); };
    static std::vector<Ranked> ranked;
    // For a heap with the least on top.
    const auto least_first = [](const Ranked& a, const Ranked& b) { return b < a; };
    // The models worth the least go, until they give `ms`: none large, and none worth `most` or more.
    const auto make_place = [&](double ms, double most, bool slowly) {
        ranked.clear();
        for (const uint32_t i : s_seen)
            if (s_objs[i].on && !is_large(s_objs[i]) && s_objs[i].worth < most) ranked.push_back({s_objs[i].worth, i});
        std::make_heap(ranked.begin(), ranked.end(), least_first);
        while (ms > 0.0 && !ranked.empty()) {
            Obj& o = s_objs[ranked.front().place];
            std::pop_heap(ranked.begin(), ranked.end(), least_first);
            ranked.pop_back();
            hold_back(o, frame_s);
            o.slowly = slowly;
            ms -= cost_of(o);
            planned -= cost_of(o);
        }
    };
    if (d.owed_ms > 0.0 && !d.scene_new) make_place(std::min(planned - d.room_ms, d.owed_ms), kLarge, false);
    d.owed_ms = 0.0;
    if (planned <= d.room_ms) d.stepping = false;
    if (d.scene_new) {
        // Not chosen yet: nothing goes or comes.
    } else if (planned > kOver * d.room_ms || d.stepping) {
        const bool far_over = planned > kFarOver * d.room_ms + kFarOverMs, slow = d.lag >= kLagMost;
        d.far_over_frames = far_over ? d.far_over_frames + 1 : 0;
        // The room is an estimate: what is drawn is too much only if the thread's own time says so too.
        d.over_frames = d.busy_ms > kThreadBusy * frame_s * 1000.0 || d.limit_ms < planned ? d.over_frames + 1 : 0;
        if (d.over_frames >= (int)(kOverFor / frame_s) || d.far_over_frames >= kOverFrames || slow) d.stepping = true;
        if (d.stepping && d.at - d.last_step >= (int64_t)(kStepFor * 1e9)) {
            d.last_step = d.at;
            double step = std::min(planned - d.room_ms, planned * (far_over || slow ? kStepFar : kStep));
            const bool large_too = far_over || slow || d.busy_ms > frame_s * 1000.0 || d.limit_ms < planned;
            ranked.clear();
            for (const uint32_t i : s_seen)
                if (may_go(s_objs[i]) && (large_too || !is_large(s_objs[i]))) ranked.push_back({s_objs[i].worth, i});
            std::make_heap(ranked.begin(), ranked.end(), least_first);
            while (step > 0.0 && !ranked.empty()) {
                Obj& o = s_objs[ranked.front().place];
                std::pop_heap(ranked.begin(), ranked.end(), least_first);
                ranked.pop_back();
                // The large ones only down to kOver, unless the frames themselves are late (limit_ms): the
                // room is an estimate, and one slow moment does not take a building away (#195).
                if (is_large(o) && planned <= kOver * d.room_ms && d.limit_ms >= planned) continue;
                hold_back(o, frame_s);
                step -= cost_of(o);
                planned -= cost_of(o);
            }
        }
    } else {
        d.over_frames = d.far_over_frames = 0;
        if (planned > d.room_ms && d.at - d.last_back >= (int64_t)(kNextFor * 1e9)) {
            // A little too much, and no frame is late yet. The smallest go a few at a time. Before, all of
            // them went in one step once it was kOver: 134 trees and signs in the overview of a match (#195).
            d.last_back = d.at;
            make_place(std::min(planned - d.room_ms, kTrim * d.room_ms), kTrimMost, true);
        } else if (d.at - d.last_back >= (int64_t)(kNextFor * 1e9)) {
            d.last_back = d.at;
            const bool unused = planned < kUnused * d.room_ms;
            const double least = unused ? d.bar : std::max(d.bar, d.slow_bar <= lowest * 1.01 ? 0.0 : d.slow_bar) * kBackOver;
            const int64_t off_for = (int64_t)((unused ? kOffForUnused : kOffFor) * 1e9);
            static std::vector<Ranked> back;
            back.clear();
            for (const uint32_t i : s_seen) {
                const Obj& o = s_objs[i];
                if (!o.on && o.worth >= (o.beyond ? std::max(least, d.spare_bar * kBackOver) : least) && d.at - o.changed_at >= off_for)
                    back.push_back({o.worth, i});
            }
            if (!back.empty()) {
                std::make_heap(back.begin(), back.end());
                ranked.clear();
                double step = std::max(kBackShare * d.room_ms, 0.0);
                bool first = true;
                while (!back.empty()) {
                    Obj& o = s_objs[back.front().place];
                    std::pop_heap(back.begin(), back.end());
                    back.pop_back();
                    const double ms = cost_of(o);
                    if (ms > step && !first) break;
                    if (planned + ms > kFill * d.room_ms) {  // the ones below the bar make place
                        if (ranked.empty()) {
                            for (const uint32_t i : s_seen)
                                if (may_go(s_objs[i]) && !is_large(s_objs[i]) && s_objs[i].worth < d.bar) ranked.push_back({s_objs[i].worth, i});
                            std::make_heap(ranked.begin(), ranked.end(), least_first);
                        }
                        double place = 0.0;
                        size_t n = 0;
                        while (n < ranked.size() && planned - place + ms > kFill * d.room_ms) {
                            std::pop_heap(ranked.begin(), ranked.end() - n, least_first);
                            n++;
                            place += cost_of(s_objs[ranked[ranked.size() - n].place]);
                        }
                        if (planned - place + ms > kFill * d.room_ms) break;  // not enough of them
                        for (; n > 0; n--) {
                            hold_back(s_objs[ranked.back().place], frame_s);
                            ranked.pop_back();
                        }
                        planned -= place;
                    }
                    o.on = true;
                    o.changed_at = d.at;
                    planned += ms;
                    step -= ms;
                    first = false;
                }
            }
        }
    }
    d.planned_ms = planned;
    d.others_ms = 0.0;
    for (const uint32_t i : s_seen)
        if (s_objs[i].on && !is_large(s_objs[i])) d.others_ms += cost_of(s_objs[i]);
}

// For the log: the models of the frame just done. " bar <bar> <strips ms> <fading ms> view <wanted>
// <shown> <their areas> <large ones wanted> <shown>", then those that went and that came while in
// view (" gone <count> <object>.<key>:<size>:<us>:<frames in view> ...", " back ..."; from kLogged on the
// screen; ":far" after one past the slider's own range), and
// those whose fade is not the one last written (" models <count> <object>.<key>:<fade> ...").
constexpr float kLogged = 0.05f;
void log_models(FILE* f) {
    static std::vector<Fade> changed;
    static std::vector<uint32_t> gone, back;
    static std::unordered_map<uint64_t, float> written;
    changed.clear();
    gone.clear();
    back.clear();
    int shown = 0, large = 0, large_shown = 0;
    double area = 0.0, area_shown = 0.0;
    for (const uint32_t i : s_seen) {
        Obj& o = s_objs[i];
        const bool now = o.fade >= 0.5f;
        const double across = std::min(o.size, 1.0f);
        shown += now;
        area += across * across;
        area_shown += across * across * o.fade;
        large += o.size >= kLarge;
        large_shown += now && o.size >= kLarge;
        if (o.came != s_guest_frame && now != o.shown && o.size >= kLogged) (now ? back : gone).push_back(i);
        o.shown = now;
        if (!o.key) continue;
        const uint64_t id = (uint64_t)o.object << 32 | o.key;
        const auto was = written.find(id);
        if (std::fabs((was == written.end() ? 1.0f : was->second) - o.fade) < 0.0005f) continue;
        written[id] = o.fade;
        changed.push_back({o.object, o.key, o.fade});
    }
    fprintf(f, " bar %.5f %.3f %.3f view %zu %d %.3f %.3f %d %d", s_adapt.bar, s_adapt.strips_ms, s_adapt.fading_ms,
            s_seen.size(), shown, area, area_shown, large, large_shown);
    const auto list = [f](const char* name, const std::vector<uint32_t>& v) {
        fprintf(f, " %s %zu", name, v.size());
        for (const uint32_t i : v)
            fprintf(f, " %X.%X:%.3f:%.0f:%u%s", s_objs[i].object, s_objs[i].key, s_objs[i].size,
                    cost_of(s_objs[i]) * 1000.0, s_guest_frame - s_objs[i].came, s_objs[i].beyond ? ":far" : "");
    };
    list("gone", gone);
    list("back", back);
    fprintf(f, " models %zu", changed.size());
    for (const Fade& c : changed) fprintf(f, " %X.%X:%.3f", c.object, c.key, c.fade);
}

void adapt(uint32_t guest_frame) {
    find_module_actors();
    static double busy_at;
    const double busy_now = thread_cpu_ms();
    const double busy_ms = busy_at > 0.0 && busy_now > busy_at ? busy_now - busy_at : 0.0;  // the frame just done
    busy_at = busy_now;
    Adaptive& d = s_adapt;
    if (FILE* f = adaptive_log()) {  // the frame just done: what was drawn, and what was held back
        fprintf(f, "%u %u %lld %.3f %.3f %.3f %.3f %.3f %zu", guest_frame, d.frame, (long long)d.at, d.ema_ms,
                d.room_ms, d.limit_ms < kNoLimit ? d.limit_ms : -1.0, d.factor, d.actor_factor, s_marked.size());
        for (uint32_t o : s_marked) fprintf(f, " %X:%X", o, mem_r32(o + 44));  // object:its draw callback
        fprintf(f, " busy %.3f drawn %zu", busy_ms, s_drawn.size());
        for (const Drawn& o : s_drawn) fprintf(f, " %X:%u", o.object, o.ns);
        size_t held = 0;
        for (const uint32_t i : s_seen) held += !s_objs[i].key && s_objs[i].fade < 1.0f;
        fprintf(f, " held %zu", held);
        for (const uint32_t i : s_seen)
            if (const Obj& o = s_objs[i]; !o.key && o.fade < 1.0f) fprintf(f, " %X:%.3f", o.object, o.fade);
        fprintf(f, " budget %.3f %.3f %.3f %.3f %.3f", d.base_ms, d.base_dev, d.over_share, d.planned_ms,
                d.frame_extra_ns / 1e6);
        log_models(f);
        fputc('\n', f);
        s_marked.clear();
        s_drawn.clear();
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
        if (s_replaying) s_seen.clear();
        else if (!s_objs.empty()) forget_objects();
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
        const bool measured = busy_ms <= 0.0 || d.frame_extra_ns / 1e6 < busy_ms;  // no thread clock: 0
        if (measured && d.samples < 1 << 20) d.samples++;
        d.actor_ms += (d.frame_actor_ns / 1e6 - d.actor_ms) * k;
        d.actor_kb += (d.frame_actor_bytes / 1024.0 - d.actor_kb) * k;
        for (const uint32_t i : s_seen) {
            Obj& o = s_objs[i];
            if (!o.frame_ns || !o.visible()) continue;
            // A callback the PC interrupted takes much longer once: it counts as kCostMost times the usual.
            const float ms = o.frame_ns / 1e6f;
            // Twice in a row, or in its first frames in view, it is what the model costs now: one last
            // seen far away costs many times more near by.
            const float most = (float)(kCostMost * std::max((double)o.ms, o.key ? kWorthMs : kNewMs));
            const bool more = o.ms >= 0.0f && ms > most, first = o.ms < 0.0f;
            if (o.ms < 0.0f || (!o.key && s_guest_frame - o.came <= 2) || (more && o.more)) o.ms = ms;
            else o.ms += (std::min(ms, most) - o.ms) * (float)(measured ? weight(ms > o.ms ? rise : k) : ms > o.ms ? rise : k);
            o.more = more;
            auto kind = std::find_if(s_kinds.begin(), s_kinds.end(), [&o](const Kind& q) {
                return q.callback == o.callback && q.model == (o.key != 0);
            });
            if (!first) continue;
            if (kind != s_kinds.end()) kind->ms += (o.ms - kind->ms) / (kind->count = std::min(kind->count + 1, kKindMost));
            else if (s_kinds.size() < 256) s_kinds.push_back({o.callback, o.key != 0, o.ms});
        }
        measure_room(busy_ms, rate_ms, measured);
        for (const uint32_t i : s_seen) s_objs[i].frame_ns = 0;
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
            // A new scene's frames are only late if they are far too late.
            if (r > kLate && (!d.over_since || (at < d.scene_hold && r <= kSceneSlow))) d.over_since = at;
            if (r <= kLate) d.over_since = 0;
            const bool behind = d.busy_ms > kThreadBusy * rate_ms;
            const double late_for = behind ? kLateFor : kLateElse;
            if (r > kLate && at - d.over_since < (int64_t)(late_for * 1e9)) {
                // Over, but not for long yet: hold.
            } else if (r > kLate) {
                const double scenery = d.planned_ms * (1.0 + d.over_share);
                const bool actors_cost = d.actor_ms >= kActorCheapMs || d.actor_kb >= kActorCheapKb;
                const bool stuck = at - d.over_since >= (int64_t)(kStuckFor * 1e9);
                if (scenery >= kSceneryShare * rate_ms || (stuck && scenery >= 0.1)) {
                    // Has the cut before this one made the frames shorter? If not, the extra drawing is not
                    // why they are late: what it took comes back, and no cut follows for a while.
                    const bool helped = !d.cuts || d.cut_ema - d.ema_ms >= kHelped * (d.cut_ema - d.best_ms);
                    if (!helped && !behind) {
                        d.limit_ms = d.uncut_ms;
                        d.limit_until = at;
                        d.no_cut_until = at + (int64_t)(kNoCutFor * 1e9);
                        d.cuts = 0;
                    } else if (at >= d.no_cut_until && d.cuts < kCutsMost) {
                        if (!d.cuts) d.uncut_ms = d.limit_ms;
                        d.cuts++;
                        d.cut_ema = d.ema_ms;
                        d.limit_ms = std::min(d.limit_ms, d.planned_ms) * kLimitCut;
                        if (d.limit_grew && at - d.limit_grew < (int64_t)(kForget * 1e9))
                            d.limit_hold = std::min(d.limit_hold * 2.0, kLimitHoldMax);
                        else if (d.limit_grew && at - d.limit_grew > (int64_t)(kLimitHoldMax * 1e9))
                            d.limit_hold = kLimitHold;
                        d.limit_grew = 0;
                        d.limit_until = at + (int64_t)(d.limit_hold * 1e9);
                        d.stepping = true;
                        d.scene_hold = 0;
                    }
                    d.late = true;
                    // Look again when what was just done shows in the frame time.
                    const double again = (stuck ? kStuckFor : late_for) - (d.cuts ? kCutSettle : kSettle);
                    d.over_since = at - (int64_t)(again * 1e9);
                } else if (scenery < kSceneryShare * rate_ms && actors_cost && d.actors > 0.0) {
                    if (!d.late) d.ceiling = std::max(0.0, d.actors - kMargin);
                    d.late = true;
                    d.actors -= kShed * frames_s * std::min(1.0 + (r - kLate) * 10.0, 4.0);
                }
                // Else neither costs enough to be the cause: hold.
                d.late_at = d.grow_from = at;
            } else {
                d.late = false;
                d.cuts = 0;
                if (r < kOnTime && at - d.grow_from > (int64_t)(kHold * 1e9)) {
                    if (at - d.late_at > (int64_t)(kForget * 1e9)) d.ceiling = 1.0;
                    d.actors += (d.actors < d.ceiling ? kGrowFast : kGrowSlow) * (span / 1e9);
                    if (d.limit_ms < kNoLimit && at >= d.limit_until) {
                        if (!d.limit_grew) d.limit_grew = at;
                        d.limit_ms += std::max(kLimitGrow, kLimitGrowBy * d.limit_ms) * (span / 1e9);
                        if (d.limit_ms > rate_ms) d.limit_ms = kNoLimit;
                    }
                }
            }
            d.actors = std::clamp(d.actors, 0.0, 1.0);
            if (d.actor_ms < kActorCheapMs && d.actor_kb < kActorCheapKb) d.actors = 1.0;
        }
        d.at = at;
        choose_objects(rate_ms / 1000.0);
        s_seen.clear();
        if (guest_frame % 256 == 0) forget_old(guest_frame, fps);
    }
    d.frame = frame;
    d.at = at;
    d.frame_actor_ns = d.frame_actor_bytes = d.frame_calls_ns = d.frame_extra_ns = 0;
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
        s_replaying = true;
        replay_fades(p);
        d.room_ms = kNoLimit;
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
        snprintf(text, sizeof text, "far models drawn: %d of %d", wanted - held, wanted);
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
    return o && !o->models && !o->visible() ? 1.0 : s_adapt.factor;
}
// The memory of an object can hold another one later: what was known of it, or of a model of it, is
// then forgotten.
void refresh(Obj& o, uint32_t callback) {
    if (o.callback == callback) return;
    const uint32_t wanted = o.wanted, key = o.key;
    o = Obj{o.object, callback};
    o.key = key;
    o.wanted = wanted == s_guest_frame ? wanted : 0;
}
// In the game's own pass with the option at work: the scenery object whose callback is running.
Obj* chosen_object() {
    if (!s_adapt.on || !s_adapt.started) return nullptr;
    const uint32_t object = second_pass::current_object();
    if (!object || is_actor(object)) return nullptr;
    const uint32_t callback = mem_r32(object + 44);
    Obj* o = find_obj(object);
    if (o) refresh(*o, callback);
    return o ? o : add_obj(object, callback, 0);
}

// The model a share function is called for, in its object. The scenery's drawers ask for each model of
// a list, and an object's callback can call them many times: one object holds most of the Corneria
// city. A register or two lead to the same model in every frame, and in every run of a replay:
//
// - fn_8007017C, a run of models: r30 (the run's record) and r27 (the model's place in it).
// - fn_8006F414, the places of one model: r31 (the place's position in its table).
// - fn_8006E2A8, the same with another matrix: r26.
// - fn_8006E57C and fn_8006E888, the same through fn_80070C78, which saves its caller above its frame:
//   r30 and r27.
// - fn_8006EB8C, the sea, a grid of cells around the camera: the cell's position (r3), which is always
//   a whole number of cells.
//
// Returns the key, 0 for a call that is not of these, or kGroup for the test of a group of places
// (fn_80068ABC), which only spares the game the look at each.
constexpr uint32_t kGroup = ~0u;
constexpr uint32_t kSeaShare = 0x8006ED98u;
uint32_t model_key(const CPU* c) {
    uint32_t record = 0, place = 0;
    switch (c->lr) {
    case 0x800702F0u: record = c->r[30], place = 0xFFFFu; break;  // the one that stands for the whole run far away
    case 0x80070508u:
    case 0x80070700u: record = c->r[30], place = c->r[27]; break;
    case 0x8006F7DCu:
    case 0x8006FE60u: record = c->r[31]; break;
    case 0x8006E40Cu: record = c->r[26]; break;
    case kSeaShare: record = mem_r32(c->r[3]), place = mem_r32(c->r[3] + 8); break;
    case 0x80070CACu:
        switch (mem_r32(c->r[1] + 20)) {
        case 0x8006E7B8u: record = c->r[30]; break;
        case 0x8006EA40u:
        case 0x8006EAD0u: record = c->r[27]; break;
        default: return 0u;
        }
        break;
    case 0x80068B34u:
    case 0x80068B50u:  // the caller of fn_80068ABC is saved above its frame
        switch (mem_r32(c->r[1] + 68)) {
        case 0x8006F714u:
        case 0x8006E35Cu:
        case 0x8006E6BCu:
        case 0x8006E990u: return kGroup;
        default: return 0u;
        }
    default: return 0u;
    }
    const uint32_t key = (record ^ place * 0x9E3779B1u) & 0x7FFFFFFFu;
    return key ? key : 1u;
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
double s_pending_size = 0.0;  // the model's size on the screen
Obj* s_pending_obj;           // the object of the shadow's share, with the option at work
bool s_pending_group = false; // second pass: the share is for the test of a group of places
double s_group_reach = 0.0;   // and the group's radius as a share of the game's own range
uint32_t s_pending_key = 0;   // second pass: the model it is for (model_key), with the option at work
Obj* s_timed;                 // second pass: the model that is drawn now, and since when
uint64_t s_timed_at;
uint64_t s_held_from, s_share_from;  // for SFASSAULT_PASS_TIMES
void end_timed() {
    if (s_held_from) second_pass::time_add(second_pass::kTimeHeld, second_pass::now_ns() - s_held_from);
    s_held_from = 0;
    if (!s_timed) return;
    s_timed->frame_ns += (uint32_t)(second_pass::now_ns() - s_timed_at);
    s_timed = nullptr;
}
double s_pending_strip = -1.0;  // the share at Original's distance in the wide view, for one held back
// A share is distance / (range + radius). So by longer_range the share in hand is less than at the
// slider's range, and this is how many times.
double s_longer = 1.0;
double s_last_factor = 1.0;   // what the second pass's latest read was multiplied by

// Widescreen (issue #149): fn_80068C7C also tests the model against the game's 4:3 view
// (wide_cull.h), so a model wholly in a strip widescreen adds is "not in view". In the game's
// own pass the shadow evaluation sees the wide frame's view, and a model only it draws marks
// its object as draw distance does; in the second pass the call itself sees the wide view.
wide_cull::SavedView s_wide_view;  // the camera's own view, while the second pass's call runs
uint32_t s_game_drew = 0;          // second pass: the object whose model the game drew at full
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
constexpr double kSeenSize = 0.02;  // of half the view across: a radius of 19 pixels at 1080p, 38 at 4K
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
    double sq = 0.0, height = 0.0;
    for (uint32_t i = 0; i < 12; i += 4) {
        const double x = rf(pos + i) - rf(cam + kCameraPos + i);
        sq += x * x;
        if (i == 4) height = std::fabs(x);
    }
    const double radius = std::fabs(c->f[1].d), across = rf(cam + kConeSin) / rf(cam + kConeCos);
    double size = radius / (std::sqrt(sq) * across);
    // The sea is flat: seen from low above it, its cells are wide but not high.
    if (c->lr == kSeaShare) size *= std::sqrt(height / std::sqrt(sq));
    return size >= 0.0 && size < kSizeMax ? size : size >= kSizeMax ? kSizeMax : 0.0;
}

// At the slider's end a model of the scenery also stays while it can be seen (issue #195). The range is the
// scene's distance times a factor of the model, and small models have a small one: the trees of Corneria
// went at 8x while they were still 0.03 of half the view across, as the camera of a match's start flew
// up. So there the range is at least the distance at which the model is only kSeenSize on the screen.
// Returns how much longer than `f2` the range is, at least 1. Only for the scenery's drawers, a group's
// test too (its sphere is larger, so its places are never refused before their own test). Not for the
// sea, whose grid ends by the distance itself, and not for a model that the game draws only from some
// share of its range on: it stands in for near ones, and its share says when.
double s_seen_size = [] {
    const char* e = getenv("SFASSAULT_SEEN_SIZE");  // for testing; 0: off
    return e ? atof(e) : kSeenSize;
}();
double longer_range(const CPU* c, double f2) {
    if (s_seen_size <= 0.0 || f2 <= 0.0 || max_factor() < kShownMax || c->lr == kSeaShare || !model_key(c)) return 1.0;
    const auto rf = [](uint32_t a) {
        const uint32_t u = mem_r32(a);
        float f;
        memcpy(&f, &u, 4);
        return (double)f;
    };
    switch (c->lr) {
    case 0x8006F7DCu:
    case 0x8006FE60u:
        if (rf(c->r[24] + 44) > 0.0) return 1.0;
        break;
    case 0x800702F0u:
    case 0x80070508u:
    case 0x80070700u:
        if (rf(c->r[30] + 16) > 0.0) return 1.0;
        break;
    }
    const uint32_t cam = mem_r32(kCamera);
    if (cam < 0x80000000u || cam >= 0x81800000u - 256) return 1.0;
    const double across = rf(cam + kConeSin) / rf(cam + kConeCos);
    const double range = std::fabs(c->f[1].d) / (across * s_seen_size) - std::fabs(c->f[1].d);
    return range > f2 && range < 1e6 ? range / f2 : 1.0;
}

// The fade (fn_80070B80): full strength below 0.8 of the range, (1 - share) x 5 from there.
constexpr double kFadeFrom = 0.8;

}  // namespace

// With the option at work the second pass asks for the game's own share only where it matters: most
// models are out of view, or farther than the game draws. So the registers as the call found them are
// kept, for sfassault_share_done.
static CPU s_entry;
static bool s_entry_on;
static void (*s_entry_fn)(CPU*);
static int s_entry_range_arg;
constexpr double kNotTheGames = kFadeFrom + 0.01;  // of the game's range: it does not draw one at full strength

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
    const uint64_t count = g_vcount;
    fn(&s_copy);
    g_vcount = count;
    s_shadow = false;
    if (widened) wide_cull::restore_view(view);
    return s_copy.f[1].d;
}

// range_arg: the function takes its range in f2 when that is above 0 (fn_80068C7C).
static void log_share_enter(const CPU* c);
extern "C" void sfassault_share_enter(CPU* c, void (*fn)(CPU*), int range_arg) {
    s_pending_on = false;
    if (s_shadow) return;
    log_share_enter(c);
    end_wide_view();
    const bool pass2 = second_pass::running();
    if (pass2) s_game_drew = 0;
    if (FILE* t = second_pass::trace()) fprintf(t, "S %08X %llu radius %.2f size %.4f at %llu ns\n", c->lr, (unsigned long long)g_vcount,
                                            c->f[1].d, screen_size(c), (unsigned long long)second_pass::now_ns());
    // Only fn_80068C7C (range_arg) tests the view.
    const bool wide = range_arg && wide_cull::share_view_wide();
    if (!clock_is_virtual()) return;
    if (pass2) {
        end_timed();
        if (second_pass::timing()) s_share_from = second_pass::now_ns();
        s_pending_key = kGroup;
        s_entry_on = s_adapt.on && !is_actor(second_pass::current_object());
        const double longer = range_arg && s_last_factor > 1.0 ? longer_range(c, c->f[2].d) : 1.0;
        const double radius = std::fabs(c->f[1].d);
        s_longer = longer > 1.0 ? (c->f[2].d * longer + radius) / (c->f[2].d + radius) : 1.0;
        const auto lengthen = [c, longer] {
            if (longer > 1.0) c->f[2].d = c->ps1[2] = c->f[2].d * longer;
        };
        if (s_entry_on) {
            memcpy(&s_entry, c, offsetof(CPU, spr));
            s_entry.host = c->host;
            lengthen();
            s_entry_fn = fn;
            s_entry_range_arg = range_arg;
            s_pending = -1.0;
            s_pending_on = true;
            if (wide) wide_cull::widen_view(&s_wide_view);
            return;
        }
        // The game's own share: its distance, its view. The call itself sees the wide view.
        if (factor() == 1.0 && !wide) return;
        s_pending = shadow_share(c, fn, range_arg, 1.0, 1.0 / s_last_factor, false);
        s_pending_on = true;
        s_pending_group = model_key(c) == kGroup;
        s_group_reach = std::fabs(c->f[1].d) / std::max(c->f[2].d / s_last_factor, 1e-6);
        lengthen();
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
    // An object whose models are chosen one by one, in the second pass, is marked as with the option
    // off.
    if (s_pending_obj && model_key(c)) {
        s_pending_obj->models = true;
        s_pending_obj = nullptr;
        if (second_pass::marked(second_pass::kDrawDistance)) return;
    }
    s_pending_size = s_pending_obj ? screen_size(c) : 0.0;
    // One model is enough to mark the object, and one to know that it is wanted. Its largest model
    // is looked for when it comes into view and each kSizeEvery frames.
    if (!(s_pending_obj && s_pending_obj->sizing()) && second_pass::marked(second_pass::kDrawDistance) &&
        (!s_pending_obj || s_pending_obj->wanted == s_guest_frame))
        return;
    const double f = s_pending_obj ? s_adapt.factor : factor();
    if (f == 1.0 && !wide) return;
    s_pending_strip = -1.0;
    if (s_pending_obj && !s_pending_obj->visible()) {
        if (wide) s_pending_strip = shadow_share(c, fn, range_arg, 1.0, 1.0, true);
        // Known to be wanted this frame: its other models tell nothing more.
        if (s_pending_obj->wanted == s_guest_frame && !s_pending_obj->sizing()) {
            s_pending = -1.0;
            s_pending_on = true;
            return;
        }
    }
    const double longer = range_arg && f > 1.0 ? longer_range(c, c->f[2].d * f) : 1.0;
    s_pending = shadow_share(c, fn, range_arg, f, f * longer, wide);
    s_pending_on = true;
}

// SFASSAULT_SHARE_LOG=<from>:<to>:<every>:<file>: each share that the second pass asks for in those
// guest frames, to compare what two rules draw. A line: the record's factor, its share for a simpler
// model, its least share and its flags; the frame, the object, the key (FFFFFFFF: a group), the caller;
// the position, the radius, the distance from the camera and the size on the screen; the range that the
// caller passed at the game's distance (0: none), the game's own share, the share at the setting, and
// the one used (-1: not drawn).
namespace {
struct ShareLog {
    FILE* f = nullptr;
    uint32_t from = 0, to = 0, every = 1;
    CPU at;  // the registers at the call
    bool on = false;
    ShareLog() {
        const char* e = getenv("SFASSAULT_SHARE_LOG");
        char path[512];
        if (e && sscanf(e, "%u:%u:%u:%511[^\n]", &from, &to, &every, path) == 4 && every) f = fopen(path, "w");
    }
    void enter(const CPU* c) {
        on = f && second_pass::running() && s_guest_frame >= from && s_guest_frame <= to && s_guest_frame % every == 0;
        if (!on) return;
        memcpy(&at, c, offsetof(CPU, spr));
        at.host = c->host;
    }
    void done(double asked, double used) {
        if (!on) return;
        on = false;
        const auto rf = [](uint32_t a) {
            const uint32_t u = mem_r32(a);
            float v;
            memcpy(&v, &u, 4);
            return (double)v;
        };
        const uint32_t p = at.r[3], cam = mem_r32(kCamera);
        double sq = 0.0;
        for (uint32_t i = 0; i < 12; i += 4) {
            const double d = rf(p + i) - rf(cam + kCameraPos + i);
            sq += d * d;
        }
        // The model's record: its factor of the distance, the share from which it changes to a simpler
        // model, the one from which it is drawn at all, and its flags.
        double factor = 0.0, simpler = 0.0, from_share = 0.0;
        uint32_t flags = 0;
        const uint32_t places = at.r[24], run = at.r[30];
        if (at.lr == 0x8006F7DCu || at.lr == 0x8006FE60u) {
            factor = rf(places + 36);
            simpler = rf(places + 40);
            from_share = rf(places + 44);
            flags = mem_r32(places + 8) >> 16;
        } else if (at.lr == 0x800702F0u || at.lr == 0x80070508u || at.lr == 0x80070700u) {
            factor = rf(run + 8);
            simpler = rf(run + 12);
            from_share = rf(run + 16);
            flags = mem_r32(run + 4) & 0xFFFFu;
        }
        fprintf(f, "%.3f %.3f %.3f %X %u %X %X %X ", factor, simpler, from_share, flags, s_guest_frame,
                second_pass::current_object(), model_key(&at), at.lr);
        fprintf(f, "%.2f %.2f %.2f %.3f %.2f %.4f %.2f %.4f %.4f %.4f\n", rf(p), rf(p + 4), rf(p + 8), at.f[1].d,
                std::sqrt(sq), screen_size(&at), at.f[2].d / s_last_factor, s_pending, asked, used);
    }
} s_share_log;
}  // namespace
static void log_share_enter(const CPU* c) { s_share_log.enter(c); }

static void share_done(CPU* c);
extern "C" void sfassault_share_done(CPU* c) {
    if (s_shadow) return;
    const double asked = c->f[1].d;
    share_done(c);
    s_share_log.done(asked, c->f[1].d);
    if (s_share_from) {
        const uint64_t now = second_pass::now_ns();
        second_pass::time_add(second_pass::kTimeShare, now - s_share_from);
        s_share_from = 0;
        if (c->f[1].d < 0.0) s_held_from = now;
    }
}
static void share_done(CPU* c) {
    end_wide_view();
    if (FILE* t = second_pass::trace()) fprintf(t, "D %.4f\n", c->f[1].d);
    if (!s_pending_on) return;
    s_pending_on = false;
    if (second_pass::running()) {
        if (s_entry_on) {
            s_entry_on = false;
            if (!drawn(c->f[1].d)) return;
            s_pending_key = model_key(&s_entry);
            s_pending_group = s_pending_key == kGroup;
            s_group_reach = std::fabs(s_entry.f[1].d) / std::max(s_entry.f[2].d / s_last_factor, 1e-6);
            if (s_pending_key != kGroup) s_pending_size = screen_size(&s_entry);
            if (c->f[1].d * s_last_factor * s_longer < kNotTheGames)
                s_pending = shadow_share(&s_entry, s_entry_fn, s_entry_range_arg, 1.0, 1.0 / s_last_factor, false);
        }
        // A group of places near enough for the game can still have places that are too far for it. So each
        // place is asked for by itself, unless even the far side of the group is the game's (issue #195).
        // Before, the whole group was out of range here: all trees of Corneria went in one frame when the
        // camera came near their group.
        if (s_pending_group && drawn(s_pending) && s_pending * (1.0 + s_group_reach) + s_group_reach >= kFadeFrom) return;
        // The game's own pass drew this one at full strength. An object wide culling marked
        // still draws it, for its joints in the strips widescreen adds (wide_cull.cpp).
        if (drawn(s_pending) && s_pending < kFadeFrom) {
            s_game_drew = second_pass::current_object();
            if (!(second_pass::marks() & second_pass::kWideCull)) {
                c->f[1].d = -1.0;
                c->ps1[1] = -1.0;
            }
        } else if (s_pending_key != kGroup && drawn(c->f[1].d) && c->f[1].d * s_last_factor * s_longer >= kFadeFrom) {
            // Adaptive: whether this model is drawn. Not one within the game's own distance, which is
            // here for a strip. A whole object was chosen in the game's own pass.
            const uint32_t object = second_pass::current_object();
            Obj* whole = find_obj(object);
            Obj* o = whole;
            if (s_pending_key) {
                const uint32_t callback = mem_r32(object + 44);
                o = find_obj(object, s_pending_key);
                if (o) refresh(*o, callback);
                else o = add_obj(object, callback, s_pending_key);
                if (o) {
                    const bool beyond = c->f[1].d * s_longer >= 1.0;
                    // Held back out there, and now within the slider's range: it may come at once, as one
                    // that is new there.
                    if (o->beyond && !beyond && !o->on) o->changed_at = s_adapt.at - (int64_t)(kOffFor * 1e9);
                    o->beyond = beyond;
                    want(o, s_pending_size);
                }
            }
            if (!o) return;
            if (!o->visible()) {
                c->f[1].d = c->ps1[1] = -1.0;
                return;
            }
            if (o->fade < 1.0f) {
                // Coming or going: the game's own fade, from full strength at 0.8 to nothing at 1.
                const double share = c->f[1].d, strength = share < kFadeFrom ? 1.0 : (1.0 - share) * 5.0;
                c->f[1].d = c->ps1[1] = 1.0 - strength * o->fade / 5.0;
            }
            if (s_pending_key || (whole && whole->models)) {
                s_timed = o;
                s_timed_at = second_pass::now_ns();
            }
        }
        return;
    }
    const double own = c->f[1].d;
    if (drawn(own) && own < kFadeFrom) return;   // full strength either way
    const double below = drawn(own) ? kFadeFrom : 1.0;
    const auto more = [below](double share) { return drawn(share) && share < below; };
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

void drawn_in_pass(uint32_t object, uint32_t bytes, uint64_t ns) {
    end_timed();
    if (adaptive_log()) s_drawn.push_back({object, (uint32_t)std::min<uint64_t>(ns, ~0u)});
    s_adapt.frame_calls_ns += ns;
    if (is_actor(object)) {
        s_adapt.frame_actor_ns += ns;
        s_adapt.frame_actor_bytes += bytes;
    } else if (s_adapt.on) {
        if (Obj* o = find_obj(object); o && !o->models && o->wanted == s_guest_frame) o->frame_ns += (uint32_t)ns;
    }
}

bool game_drew_model() { return s_game_drew && s_game_drew == second_pass::current_object(); }

}  // namespace draw_distance
