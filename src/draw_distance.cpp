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
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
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
                       .help("When the PC cannot keep up with the frame rate, draw less than the draw "
                             "distance until it can: the extra objects that cost the most go back to Original "
                             "first, and come back slowly. Never less than Original. Has no effect at Original.");

// The adaptive distance. A share of the extra distance is drawn: the factor is
// 1 + (max - 1) x share. It is worked out once a guest frame (adapt), so the game's own pass
// (which marks objects) and the second pass (which draws them) use the same value.
//
// Actors and scenery have a share each (issue #176). The actors are the ships, which are few,
// small and cheap to draw again, but they are what the player looks for: in the mission 3 space
// battle Star Wolf's fighters fight 200 to 400 units out, at 2 to 4 times the game's range. The
// scenery (asteroids, debris, the base's parts, shots) is most of what the second pass draws.
// One level, from 2 down to 0, sets both: scenery is shed first (its share is level - 1), and
// the actors' share falls only once the scenery is back at Original (it is the level up to 1).
// So the frame rate is protected as before, but the ships stay at the slider's distance unless
// drawing no extra scenery at all is still too slow. An object is an actor by its draw callback
// (is_actor), the same in both passes, so the factor an object is marked with is the one it is
// drawn with.
//
// The measure is the presented frame time (latency::last_presented), smoothed over about
// kTau with each frame counted once, so a single slow frame (a shader build, a load) moves it
// by one frame's worth, and a frame counts at most 1.3 times the budget. A paced run on time
// presents at exactly the game's rate (frame_rate::target: 120 in a mission at the 120
// setting), so there is no headroom to see, only lateness.
//
// The budget is 1/rate, or the best frame time this run presents at, if that is slower: a
// display or driver can hold presenting a little under the rate (116 a second for 120, as some
// frame limiters do), and that is not lateness. The best starts at kBestMax times 1/rate and
// follows the smoothed frame time down only, slowly (kBestTau), so a brief burst of fast frames
// after a late one does not lower it.
//
// - Late (smoothed frame time more than kLate over the budget for kLateFor): shed the heaviest
//   scenery objects (heaviest first, below), else cut the scenery by a measured step
//   (kStepMin), or, late for kStuckFor with nothing left to shed, cut it in steps and hold the
//   cut (fallback, below), or once it is cheap, shed the ships, faster the later. A
//   shorter time over holds the level: single late frames come about twice a second
//   in the mission 3 space battle even at Original (issue #176), and each one used to lower the
//   ceiling and restart kHold, so the level stayed low for many seconds after a real cut. The
//   base game's own long frames also come in clusters (a few a second in the mission 9 low
//   flight, issue #195): counted at up to twice the budget and over for 0.15 s, they cut the
//   scenery every few seconds for nothing. A scene the extra drawing makes slow is slow in
//   every frame, and still over within half a second. Lower
//   factors drop the farthest models first, and the game fades a model out over the last fifth
//   of its range, so a model at the edge fades rather than pops.
// - On time for kHold: grow back, quickly to a little below where it was late before
//   (the ceiling), slowly beyond it, so a heavy scene settles a little below its limit
//   instead of swinging across it. kForget on time with no lateness clears the ceiling.
// - Unpaced (--fast) has no budget: the slider's value is used, so such runs stay the same.
//   A gap longer than kGap (a load, a pause, the menu) starts the measure afresh.
constexpr double kTau = 0.12;        // s, smoothing of the frame time
constexpr double kClamp = 1.3;       // the most one frame counts, times 1/rate (issue #195: was 2)
constexpr double kLate = 1.05;       // frame time over budget that sheds
constexpr double kLateFor = 0.5;     // s it must last first: a few late frames are not lateness (#195: was 0.15)
constexpr double kOnTime = 1.02;     // frame time over budget below which it may grow
constexpr double kBestMax = 1.1;     // where the best starts, times 1/rate
constexpr double kBestTau = 2.0;     // s
constexpr double kShed = 0.6;        // level a second the ships are shed when just late; up to 4x that
// The scenery is cut in measured steps instead (issue #195): each takes the share of its extra
// drawing that the lateness needs, (frame time - budget) / its cost, at least kStepMin and at most
// kStepMax of it, kStepMax when the frame time is at kClamp. The next step waits until the
// frames have stayed late for kSettle more, so the cut shows in the measure first. A continuous
// shed went on while the measure lagged: one late burst at 6.4x took the factor to 1.85x.
// Smaller steps (at most 0.3), a cap per lateness, a gate on the share of slow frames and a
// longer wait after a step that took little away all kept more late frames in the Corneria city
// at 4K, and the mission 9 low flight still ended at about 2x from 5-6x: there each step takes
// some of the lateness away too.
constexpr double kStepMin = 0.15;
constexpr double kStepMax = 0.5;
constexpr double kSettle = 0.25;     // s
constexpr double kHold = 1.0;        // s on time before growing
constexpr double kGrowFast = 0.2;    // level a second below the ceiling
constexpr double kGrowSlow = 0.04;   // level a second above it
constexpr double kMargin = 0.1;      // the ceiling, below the level that was late
constexpr double kForget = 20.0;     // s (issue #195: 5 s let a heavy scene climb back into lateness)
constexpr int64_t kGap = 100000000;  // ns
constexpr double kLevels = 2.0;      // the level's top: scenery's share above 1, the actors' below
// The actors are cut only while their own extra drawing costs this much a frame (issue #195):
// host time of their callbacks in the second pass, or the display-list room they take, smoothed
// over kCostTau. Below both, the scenery is already at Original and the ships are all that is
// drawn more, so the lateness comes from elsewhere and cutting them would not help.
constexpr double kActorCheapMs = 0.5;
constexpr double kActorCheapKb = 96.0;
// The scenery is cut only while its own extra drawing (the second pass's host time, less the
// actors' callbacks, smoothed over kCostTau) costs at least kSceneryShare of the frame's budget
// (issue #195). Below that, cutting it could not end the lateness.
constexpr double kSceneryShare = 0.10;
constexpr double kCostTau = 0.5;     // s
// Heaviest first (issue #195). In the Corneria city at 8x the second pass draws about 60 objects
// a frame, and ten of them make three quarters of its cost (one, many buildings in one object,
// 3.3 ms). Cutting every object's distance alike to pay for them took the far skyline down with
// them, and it climbed back and was cut again every few seconds. So the scenery's own objects
// are shed first, one whole object at a time, heaviest first: a shed object is drawn as at
// Original (its share is 1), and the rest keep the full extra distance.
//
// An object that costs kObjMinMs or more a frame is a choice of its own. The cheaper ones are
// shed by type (their draw callback): all the cheap objects of one callback together, for the
// sum of their costs. Objects are ranked by the cost of one object, so a type (its sum over its
// count) goes after every object that costs more alone, and comes back before them: the cheap
// objects, most of the far buildings, are the last to go. In the city the cheap ones are about
// 40 buildings (fn_80072658) and 40 effects (fn_800D6B24: smoke, trails, far shots), each under
// 0.1 ms, about 1-2 ms a frame in all. Only when no object or type costs kObjMinMs, and the
// objects left together cost kStepShare of the budget or more, is the whole scenery cut in
// steps, as before. Steps after the heavy objects were shed took the whole skyline from 6x to
// 2x and back in the city, and its frames were late at times even with the scenery at Original.
//
// Each object's cost is the host time of its callback in the second pass, smoothed over kCostTau
// over the frames it is drawn in (its first frame counts in full: a camera turn can bring many
// heavy objects into view at once), and kept as it was while the object is shed. Only the objects
// drawn in the last kObjPresent count. A late frame sheds the heaviest of them whose costs add up
// to the lateness (smoothed frame time - budget), at least one, then waits kSettle as a step
// does. The lateness gate is the cost of these objects, not of the whole pass: the pass's
// journals and flush, and what only widescreen culling asks for, stay at any factor.
//
// On time again for kHold, the scenery's level grows back first; then the shed objects and types
// come back one at a time, the cheapest first, kObjGap apart, and none before its hold is over.
// One that comes back and is shed again within kObjRetry was what made the frames late, so it
// is held twice as long each time, up to kObjHoldMax: it does not appear and go again every few
// seconds. One shed again within kObjQuick of coming back is clearly too costly for this scene,
// and is held for kObjHoldMax at once (mission 9: a 2 ms object came back for 0.7 s every 40 s).
constexpr double kObjMinMs = 0.1;    // ms a frame an object must cost to be shed alone
constexpr double kStepShare = 0.25;  // of the budget: what the cheaper objects must cost for a step
constexpr double kObjHold = 10.0;    // s an object stays shed at first
constexpr double kObjHoldMax = 160.0;
constexpr double kObjRetry = 20.0;   // s after it came back: shed again this soon, held twice as long
constexpr double kObjQuick = 2.0;    // s after it came back: shed again this soon, held kObjHoldMax
constexpr double kObjGap = 3.0;      // s between two objects coming back
constexpr double kObjForget = 30.0;  // s an object not drawn (and not shed) is forgotten
// Fallback (issue #195): frames late for kStuckFor with nothing left to shed (no object or type
// of kObjMinMs or more, and the rest under the steps' gate) cost what the measure does not see,
// such as GPU time: in a versus match on Corneria the extra scenery cost 0.3-0.8 ms of host time
// a frame, yet the cut to about 2x presented 2-3 frames a second more. Then the whole scenery is
// cut in steps again, sized from its cost (as the steps above), while it costs kObjMinMs or more.
// After a step the level does not grow for the objects' hold: kObjHold at first, twice as long
// when cut again within kObjRetry of growing back, kObjHoldMax at once within kObjQuick.
constexpr double kStuckFor = 2.0;    // s late with nothing to shed before the whole scenery is cut
constexpr int64_t kObjPresent = 500000000;  // ns: drawn this recently, an object counts
constexpr int64_t kObjReset = 1000000000;  // ns: a gap this long (a load) forgets them all
constexpr size_t kShedMax = 64;

std::atomic<float> s_shown_scenery{0.0f}, s_shown_actors{0.0f};

struct Adaptive {
    double level = kLevels, ceiling = kLevels;
    double ema_ms = 0.0, best_ms = 0.0;
    uint32_t fps = 0;
    uint32_t frame = 0;
    int64_t at = 0;
    int64_t late_at = 0, grow_from = 0;
    int64_t over_since = 0;  // when the frame time last went over kLate; 0 while under
    bool late = false;
    double factor = 1.0, actor_factor = 1.0;  // this guest frame's, for scenery and for actors
    bool started = false;
    double actor_ms = 0.0, actor_kb = 0.0;    // the actors' extra drawing a frame, smoothed
    double scenery_ms = 0.0;                  // the scenery's extra drawing a frame, smoothed
    uint64_t frame_actor_ns = 0, frame_actor_bytes = 0;  // this guest frame's so far (drawn_in_pass)
    uint64_t frame_pass_ns = 0;                          // and the whole pass's (pass_done)
    int64_t last_back = 0;  // when a shed object last came back
    double cut_hold = kObjHold;              // s, the next fallback cut's hold (fallback, above)
    int64_t cut_until = 0, cut_back_at = 0;  // its end, and when the level last grew back after one
} s_adapt;

// The scenery's objects the second pass draws (heaviest first, above). An entry with object 0
// stands for a type: the objects of its callback that each cost less than kObjMinMs (or are new),
// shed together. Its cost is theirs added up.
struct Obj {
    uint32_t object, callback;
    double ms = 0.0;         // its extra drawing a frame, smoothed; kept while it is shed
    uint64_t frame_ns = 0;   // this guest frame's so far (drawn_in_pass)
    int64_t seen_at = 0;     // when it was last drawn
    bool shed = false;
    int64_t until = 0;       // shed: not back before this
    double hold = kObjHold;  // s, how long its next shed lasts
    int64_t back_at = 0;     // when it last came back
    int count = 0;           // a type: how many objects its cost adds up
    // Which goes first: the cost of one object, so a type of many cheap objects goes after every
    // object that costs more alone, and comes back before them.
    double rank() const { return object || count < 1 ? ms : ms / count; }
};
std::vector<Obj> s_objs;
Obj* find_obj(uint32_t object, uint32_t callback) {
    for (Obj& o : s_objs)
        if (o.object == object && o.callback == callback) return &o;
    return nullptr;
}
// The objects and types shed this guest frame, the same in both passes (factor).
std::vector<uint32_t> s_shed, s_shed_types;
uint32_t s_shed_gen = 1;  // changes every guest frame, for is_shed's cache
bool is_shed(uint32_t object) {
    static uint32_t last_object, last_gen;
    static bool last;
    if (object == last_object && last_gen == s_shed_gen) return last;
    last_object = object;
    last_gen = s_shed_gen;
    last = false;
    if (!object) return last;
    if (std::find(s_shed.begin(), s_shed.end(), object) != s_shed.end()) return last = true;
    if (s_shed_types.empty()) return last;
    const uint32_t callback = mem_r32(object + 44);
    if (std::find(s_shed_types.begin(), s_shed_types.end(), callback) == s_shed_types.end()) return last;
    const Obj* o = find_obj(object, callback);  // a type covers the objects not decided alone
    return last = !o || o->ms < kObjMinMs;
}
void set_shed(std::vector<uint32_t> objects, std::vector<uint32_t> types) {
    s_shed = std::move(objects);
    s_shed_types = std::move(types);
    s_shed_gen++;
}
void forget_objects() {
    s_objs.clear();
    set_shed({}, {});
}
// Each frame: the types' costs, from their cheap objects drawn lately.
void add_up_types(int64_t at) {
    for (Obj& t : s_objs)
        if (!t.object && !t.shed) {
            t.ms = 0.0;
            t.count = 0;
        }
    for (size_t i = 0, n = s_objs.size(); i < n; i++) {
        const Obj o = s_objs[i];
        if (!o.object || o.shed || o.ms >= kObjMinMs || at - o.seen_at >= kObjPresent) continue;
        Obj* t = find_obj(0, o.callback);
        if (!t) {
            s_objs.push_back(Obj{0, o.callback});
            t = &s_objs.back();
        }
        if (t->shed) continue;
        t->ms += o.ms;
        t->count++;
        t->seen_at = at;
    }
}
// Late: shed the heaviest objects and types that cost kObjMinMs or more, until they add up to
// `need_ms`. False if none is left to shed.
bool shed_heaviest(double need_ms, int64_t at) {
    double got = 0.0;
    size_t shed = 0;
    for (const Obj& o : s_objs) shed += o.shed;
    // The one that came back last, if it came back within kObjRetry, goes first: it is the
    // likely cause, and the objects that stayed drawn all along then stay.
    Obj* suspect = nullptr;
    for (Obj& o : s_objs)
        if (!o.shed && o.back_at && at - o.back_at < (int64_t)(kObjRetry * 1e9) && at - o.seen_at < kObjPresent &&
            (!suspect || o.back_at > suspect->back_at))
            suspect = &o;
    while (got < need_ms && shed < kShedMax) {
        Obj* best = suspect;
        suspect = nullptr;
        if (!best)
            for (Obj& o : s_objs)
                if (!o.shed && at - o.seen_at < kObjPresent && o.ms >= kObjMinMs && (!best || o.rank() > best->rank()))
                    best = &o;
        if (!best) break;
        if (best->back_at && at - best->back_at < (int64_t)(kObjQuick * 1e9))
            best->hold = kObjHoldMax;
        else if (best->back_at && at - best->back_at < (int64_t)(kObjRetry * 1e9))
            best->hold = std::min(best->hold * 2.0, kObjHoldMax);
        else if (best->back_at && at - best->back_at > (int64_t)(kObjHoldMax * 1e9))
            best->hold = kObjHold;  // it was drawn for long with no trouble: start again
        best->shed = true;
        best->until = at + (int64_t)(best->hold * 1e9);
        got += best->ms;
        shed++;
    }
    return got > 0.0;
}
// On time: the cheapest shed object whose hold is over comes back. False if none.
bool bring_back(int64_t at) {
    Obj* best = nullptr;
    for (Obj& o : s_objs)
        if (o.shed && at >= o.until && (!best || o.rank() < best->rank())) best = &o;
    if (!best) return false;
    best->shed = false;
    best->back_at = at;
    best->seen_at = at;
    return true;
}
// The extra drawing that shedding could take away: the objects drawn lately and not shed.
double unshed_ms(int64_t at) {
    double ms = 0.0;
    for (const Obj& o : s_objs)
        if (o.object && !o.shed && at - o.seen_at < kObjPresent) ms += o.ms;
    return ms;
}
bool any_shed() {
    for (const Obj& o : s_objs)
        if (o.shed) return true;
    return false;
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
std::vector<uint32_t> s_marked;  // for the log: objects marked for the extra distance this frame

// For testing: SFASSAULT_ADAPTIVE_REPLAY=<a log written by SFASSAULT_ADAPTIVE_LOG> uses the
// factors that log has for each guest frame, whatever the option or the pace. A paced run's
// choices can then be dumped frame by frame in an unpaced run of the same replay, without the
// dumps' cost changing them.
struct Replayed {
    double factor = 0.0, actor_factor = 0.0;  // 0 where the log has none
    std::vector<uint32_t> shed, shed_types;    // the objects and types shed (heaviest first)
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
        s_replayed[frame] = {factor, actor_factor, {}, {}};
        // " shed <count> <object> ... types <count> <callback> ...". A type sheds every object of
        // its callback in such a replay, also the ones the run decided on alone.
        const auto list = [](const char* s, size_t skip, std::vector<uint32_t>* out) {
            if (!s) return;
            char* end;
            unsigned long count = strtoul(s + skip, &end, 10);
            for (s = end; count-- > 0; s = end) {
                const unsigned long v = strtoul(s, &end, 16);
                if (end == s) break;
                out->push_back((uint32_t)v);
            }
        };
        list(strstr(line, " shed "), 6, &s_replayed[frame].shed);
        list(strstr(line, " types "), 7, &s_replayed[frame].shed_types);
    }
    fclose(f);
    fprintf(stderr, "[sfassault] adaptive draw distance: %zu frames from %s\n", s_replayed.size(), path);
}

void adapt(uint32_t guest_frame) {
    s_guest_frame = guest_frame;
    Adaptive& d = s_adapt;
    {  // the extra drawing's cost in the frame just done, smoothed over about kCostTau
        const uint32_t fps_now = frame_rate::target();
        const double k = 1.0 - std::exp(-1.0 / (kCostTau * (fps_now ? fps_now : 60)));
        const uint64_t scenery_ns = d.frame_pass_ns > d.frame_actor_ns ? d.frame_pass_ns - d.frame_actor_ns : 0;
        d.actor_ms += (d.frame_actor_ns / 1e6 - d.actor_ms) * k;
        d.actor_kb += (d.frame_actor_bytes / 1024.0 - d.actor_kb) * k;
        d.scenery_ms += (scenery_ns / 1e6 - d.scenery_ms) * k;
        d.frame_actor_ns = d.frame_actor_bytes = d.frame_pass_ns = 0;
        for (Obj& o : s_objs) {  // each scenery object's in the frames it is drawn in
            if (o.frame_ns && !o.shed) o.ms = o.ms > 0.0 ? o.ms + (o.frame_ns / 1e6 - o.ms) * k : o.frame_ns / 1e6;
            o.frame_ns = 0;
        }
    }
    const double top = max_factor();
    const uint32_t fps = frame_rate::target();
    uint32_t frame;
    int64_t at;
    latency::last_presented(&frame, &at);
    if (!s_adaptive.get() || top <= 1.0 || clock_scale() <= 0 || !fps) {
        d.level = d.ceiling = kLevels;
        d.cut_hold = kObjHold;
        d.cut_until = d.cut_back_at = 0;
        d.ema_ms = 0.0;
        d.late = false;
        d.fps = 0;
        forget_objects();
    } else if (frame != d.frame) {
        const double rate_ms = 1000.0 / fps;
        const uint32_t n = frame - d.frame;
        const int64_t span = at - d.at;
        if (fps != d.fps || !d.ema_ms || !d.at || span <= 0 || span / n > kGap) {
            if (fps != d.fps || !d.at || span <= 0 || span / n > kObjReset) forget_objects();
            if (fps != d.fps) d.best_ms = kBestMax * rate_ms;
            d.fps = fps;
            d.ema_ms = d.best_ms;  // afresh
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
                // Over, but not for long yet: hold. One late frame (a hitch that comes at
                // Original too) lifts the smoothed time over kLate for a few frames only.
            } else if (r > kLate) {
                // What shedding or a step could take away: the objects drawn for the extra
                // distance. The rest of the pass's cost (its journals and flush, what only
                // widescreen culling asked for) stays at any factor, and in the Corneria city the
                // frames were still late with the scenery at Original: cutting for that is a cycle.
                add_up_types(at);
                const double objects_ms = unshed_ms(at);
                const bool scenery_costs = d.scenery_ms >= kSceneryShare * rate_ms;
                const bool objects_cost = objects_ms >= kSceneryShare * rate_ms;
                const bool actors_cost = d.actor_ms >= kActorCheapMs || d.actor_kb >= kActorCheapKb;
                const bool pinned = d.ema_ms >= 0.95 * kClamp * rate_ms;
                if (d.level > 1.0 && objects_cost &&
                    shed_heaviest(pinned ? std::max(d.ema_ms - d.best_ms, kStepMax * objects_ms) : d.ema_ms - d.best_ms,
                                  at)) {
                    // The heaviest objects first (above); then settle, as after a step.
                    d.late = true;
                    d.over_since = at - (int64_t)((kLateFor - kSettle) * 1e9);
                } else if (d.level > 1.0 && objects_ms >= kStepShare * rate_ms) {
                    // No object costs enough alone, but together they cost much: one step of the
                    // whole scenery, sized from its cost; then settle.
                    const double need = (d.ema_ms - d.best_ms) / objects_ms;
                    const double cut = pinned ? kStepMax : std::clamp(need, kStepMin, kStepMax);
                    d.level = 1.0 + (d.level - 1.0) * (1.0 - cut);
                    d.ceiling = d.level;
                    d.late = true;
                    d.over_since = at - (int64_t)((kLateFor - kSettle) * 1e9);
                } else if (d.level > 1.0 && d.scenery_ms >= kObjMinMs &&
                           at - d.over_since >= (int64_t)(kStuckFor * 1e9)) {
                    // Still late with nothing left to shed (fallback, above): one step of the
                    // whole scenery, held as a shed object is held; then settle.
                    const double need = (d.ema_ms - d.best_ms) / d.scenery_ms;
                    const double cut = pinned ? kStepMax : std::clamp(need, kStepMin, kStepMax);
                    d.level = 1.0 + (d.level - 1.0) * (1.0 - cut);
                    d.ceiling = d.level;
                    if (d.cut_back_at && at - d.cut_back_at < (int64_t)(kObjQuick * 1e9))
                        d.cut_hold = kObjHoldMax;
                    else if (d.cut_back_at && at - d.cut_back_at < (int64_t)(kObjRetry * 1e9))
                        d.cut_hold = std::min(d.cut_hold * 2.0, kObjHoldMax);
                    else if (d.cut_back_at && at - d.cut_back_at > (int64_t)(kObjHoldMax * 1e9))
                        d.cut_hold = kObjHold;
                    d.cut_until = at + (int64_t)(d.cut_hold * 1e9);
                    d.late = true;
                    d.over_since = at - (int64_t)((kStuckFor - kSettle) * 1e9);
                } else if (!scenery_costs && actors_cost && d.level > 0.0) {
                    // The scenery costs little (it goes to Original), the ships enough: shed them.
                    if (!d.late) d.ceiling = std::max(0.0, std::min(d.level, 1.0) - kMargin);
                    d.late = true;
                    d.level = std::min(d.level, 1.0) - kShed * frames_s * std::min(1.0 + (r - kLate) * 10.0, 4.0);
                }
                // Else neither costs enough to be the cause: hold.
                d.late_at = d.grow_from = at;
            } else {
                d.late = false;
                if (r < kOnTime && at - d.grow_from > (int64_t)(kHold * 1e9)) {
                    if (at - d.late_at > (int64_t)(kForget * 1e9)) d.ceiling = kLevels;
                    if (d.level > 1.0 && d.level < kLevels && at < d.cut_until) {
                        // A fallback cut's hold (fallback, above): the scenery stays as cut.
                    } else if (d.level < kLevels || !any_shed()) {
                        if (d.cut_until && d.cut_back_at < d.cut_until && d.level < kLevels) d.cut_back_at = at;
                        d.level += (d.level < d.ceiling ? kGrowFast : kGrowSlow) * (span / 1e9);
                    }
                    else if (at - d.last_back >= (int64_t)(kObjGap * 1e9) && bring_back(at))
                        d.last_back = at;  // the scenery is whole again: the shed objects, one at a time
                }
            }
            d.level = std::clamp(d.level, 0.0, kLevels);
            // The ships' share falls only while they cost enough for the cut to help.
            if (d.level < 1.0 && d.actor_ms < kActorCheapMs && d.actor_kb < kActorCheapKb) d.level = 1.0;
            // Objects not drawn for a while (out of range, gone) are forgotten unless shed.
            s_objs.erase(std::remove_if(s_objs.begin(), s_objs.end(),
                                        [at](const Obj& o) {
                                            return !o.shed && at - o.seen_at > (int64_t)(kObjForget * 1e9);
                                        }),
                         s_objs.end());
        }
    }
    {
        std::vector<uint32_t> objects, types;
        for (const Obj& o : s_objs)
            if (o.shed) (o.object ? objects : types).push_back(o.object ? o.object : o.callback);
        set_shed(std::move(objects), std::move(types));
    }
    d.frame = frame;
    d.at = at;
    // Unlimited (hidden, for tests) shrinks from 8x.
    const auto factor_at = [top](double share) {
        return share >= 1.0 ? top : 1.0 + (std::min(top, (double)kShownMax) - 1.0) * share;
    };
    d.factor = factor_at(std::clamp(d.level - 1.0, 0.0, 1.0));
    d.actor_factor = factor_at(std::clamp(d.level, 0.0, 1.0));
    d.started = true;
    static const bool replaying = (load_replayed(), !s_replayed.empty());
    if (replaying && guest_frame < s_replayed.size() && s_replayed[guest_frame].factor > 0.0) {
        d.factor = s_replayed[guest_frame].factor;
        d.actor_factor = s_replayed[guest_frame].actor_factor;
        set_shed(s_replayed[guest_frame].shed, s_replayed[guest_frame].shed_types);
    }
    s_shown_scenery.store((float)d.factor, std::memory_order_relaxed);
    s_shown_actors.store((float)d.actor_factor, std::memory_order_relaxed);
    if (FILE* f = adaptive_log()) {
        fprintf(f, "%u %u %lld %.3f %.3f %.3f %.3f %.3f %zu", guest_frame, frame, (long long)at, d.ema_ms, d.level,
                d.ceiling, d.factor, d.actor_factor, s_marked.size());
        for (uint32_t o : s_marked) fprintf(f, " %X:%X", o, mem_r32(o + 44));  // object:its draw callback
        fprintf(f, " cost %.3f %.3f", d.scenery_ms, d.actor_ms);
        fprintf(f, " shed %zu", s_shed.size());
        for (uint32_t o : s_shed) fprintf(f, " %X", o);
        fprintf(f, " types %zu", s_shed_types.size());
        for (uint32_t c : s_shed_types) fprintf(f, " %X", c);
        fputc('\n', f);
        s_marked.clear();
    }
}

// The performance overlay's Full view (Interface > Overlays): the factor the second pass draws
// to now, for the scenery and for the ships, as the last guest frame set it. Read on the main
// thread, which is why the two are atomics.
void perf_line(std::vector<std::string>& out) {
    const float scenery = s_shown_scenery.load(std::memory_order_relaxed);
    const float actors = s_shown_actors.load(std::memory_order_relaxed);
    char text[96];
    if (max_factor() <= 1.0 || scenery <= 0.0f) snprintf(text, sizeof text, "draw distance: Original");
    else if (std::fabs(scenery - actors) < 0.05f) snprintf(text, sizeof text, "draw distance: %.2fx", scenery);
    else snprintf(text, sizeof text, "draw distance: %.2fx (ships %.2fx)", scenery, actors);
    out.push_back(text);
}

struct Adapt {
    Adapt() {
        settings::on_guest_frame(adapt);
        menu::perf_lines(perf_line);
    }
} s_adapt_hook;

// What the extra drawing goes to this frame, for the object whose callback is running: the
// slider's factor, or less with the option on.
double factor() {
    if (!s_adapt.started) return max_factor();
    const uint32_t object = second_pass::current_object();
    if (is_actor(object)) return s_adapt.actor_factor;
    return is_shed(object) ? 1.0 : s_adapt.factor;  // a shed object (heaviest first) as at Original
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

// The fade (fn_80070B80): full strength below 0.8 of the range, (1 - share) x 5 from there.
constexpr double kFadeFrom = 0.8;

}  // namespace

// range_arg: the function takes its range in f2 when that is above 0 (fn_80068C7C).
extern "C" void sfassault_share_enter(CPU* c, void (*fn)(CPU*), int range_arg) {
    s_pending_on = false;
    if (s_shadow) return;
    end_wide_view();
    const bool pass2 = second_pass::running();
    if (pass2) s_game_drew = 0;
    if (FILE* t = second_pass::trace()) fprintf(t, "S %08X %llu\n", c->lr, (unsigned long long)g_vcount);
    const double f = factor();
    // Only fn_80068C7C (range_arg) tests the view.
    const bool wide = range_arg && wide_cull::share_view_wide();
    if ((f == 1.0 && !wide) || !clock_is_virtual()) return;
    // In the game's own pass, a share asked outside a callback of fn_8003CA20 draws nothing more.
    if (!pass2 && !second_pass::current_object()) return;
    // Nor in a view that the screen does not show (cpu_screens.h, issue #204).
    if (!pass2 && cpu_screens::view_hidden()) return;
    // The share at the other distance. The registers are all the function reads or writes.
    memcpy(&s_copy, c, offsetof(CPU, spr));
    s_copy.host = c->host;
    s_shadow_scale = pass2 ? 1.0 : f;
    const double ratio = pass2 ? 1.0 / s_last_factor : f;
    if (range_arg && s_copy.f[2].d > 0.0 && ratio != 1.0) {
        const double r = s_copy.f[2].d * ratio;
        s_copy.f[2].d = r;
        s_copy.ps1[2] = r;
    }
    // In the game's own pass the shadow sees the wide view; in the second pass it is the game's
    // own share (its distance, its view), and the call itself sees the wide view.
    wide_cull::SavedView view;
    const bool widened = wide && !pass2 && wide_cull::widen_view(&view);
    second_pass::Timed timed(second_pass::kTimeShadow);
    s_shadow = true;
    const uint64_t count = g_vcount;
    fn(&s_copy);
    g_vcount = count;
    s_shadow = false;
    if (widened) wide_cull::restore_view(view);
    s_pending = s_copy.f[1].d;
    s_pending_on = true;
    if (wide && pass2) wide_cull::widen_view(&s_wide_view);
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
        }
        return;
    }
    const double own = c->f[1].d;
    if (drawn(own) && own < kFadeFrom) return;   // full strength either way
    if (!drawn(s_pending) || s_pending >= (drawn(own) ? kFadeFrom : 1.0)) return;  // nothing more to draw
    second_pass::mark(second_pass::kDrawDistance);
    if (adaptive_log()) {
        const uint32_t o = second_pass::current_object();
        if (std::find(s_marked.begin(), s_marked.end(), o) == s_marked.end()) s_marked.push_back(o);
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

void pass_done(uint64_t ns) { s_adapt.frame_pass_ns += ns; }

void drawn_in_pass(uint32_t object, uint32_t bytes, uint64_t ns) {
    if (!is_actor(object)) {
        // A scenery object drawn for the extra distance: its cost, for heaviest first. Only with
        // the option at work (adapt clears the list otherwise), and not for an object only wide
        // culling asked for, which shedding would not take out of the pass.
        if (!s_adapt.fps || !object || !(second_pass::marks() & second_pass::kDrawDistance)) return;
        const uint32_t callback = mem_r32(object + 44);
        Obj* o = find_obj(object, callback);
        if (!o && s_objs.size() < 512) {
            s_objs.push_back(Obj{object, callback});
            o = &s_objs.back();
        }
        if (o) {
            o->frame_ns += ns;
            o->seen_at = s_adapt.at;
        }
        return;
    }
    s_adapt.frame_actor_ns += ns;
    s_adapt.frame_actor_bytes += bytes;
}

bool game_drew_model() { return s_game_drew && s_game_drew == second_pass::current_object(); }

}  // namespace draw_distance
