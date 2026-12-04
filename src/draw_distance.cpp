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
#include <vector>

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
uint64_t s_regions;        // models drawn in the second pass (below)
uint64_t s_journal_pages;  // pages its write journals put back
uint64_t s_linked;         // sort-list entries the second flush linked (below)
uint64_t s_redone;         // bytes the walk swapped in for the second pass's nodes (below)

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
                    "[draw distance] frame %u: least free %u of %u bytes (%.0f%%), %llu objects drawn again, "
                    "%llu entries linked again, %llu back-edges uncounted, %llu pages put back, %llu bytes redone\n",
                    frame, g_min_free, g_half, g_half ? 100.0 * g_min_free / g_half : 0.0,
                    (unsigned long long)s_regions, (unsigned long long)s_linked,
                    (unsigned long long)clock_uncounted_edges(),
                    (unsigned long long)s_journal_pages, (unsigned long long)s_redone);
            g_min_free = 0xFFFFFFFFu;
        });
    }
} s_log;

// Free extra drawing. The game's own draw pass runs exactly as on the console: every read of
// the distance gives the game's own value, so it draws and pays for what it always did. Then
// the models only the setting draws are drawn in a second pass, run in an uncounted region
// (gcn-recomp, clock_uncounted_begin): it costs no guest time, so every frame keeps the
// console's timing and a recording replays the same at any setting.
//
// The game draws a list of objects with fn_8003CA20, which calls each one's draw callback
// (its +44, with the object; recomp/patches.txt). The decision is made where the game turns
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
CPU s_copy, s_pass2_cpu;
bool s_shadow, s_pass2;
double s_shadow_scale = 1.0;  // what the shadow's reads are multiplied by
double s_pending = -1.0;      // the shadow's share
bool s_pending_on;
double s_last_factor = 1.0;   // what the second pass's latest read was multiplied by

uint32_t s_trace_frame;  // the guest frame, for the diagnostics
uint32_t s_object;  // the object whose callback fn_8003CA20 is running
int s_depth;        // fn_8003CA20's nesting
struct Far {
    int depth;
    uint32_t object;
};
Far s_far[4096];
int s_far_count;

// The queue nodes the second pass added, per half of the display-list buffer: nodes are
// taken from the top of the half downwards, so each second pass's nodes lie between the top
// before it and the top after. The game walks a half's four queues at the end of the frame
// (fn_801751BC), one back-edge per node; for these nodes the walk's back-edge is not counted
// (recomp/patches.txt), as the console never took it.
struct Span {
    uint32_t low, high;
};
Span s_spans[2][256];
int s_span_count[2];
uint32_t queue_top_address() { return kQueueTable + (mem_r32(kHalfIndex) & 1) * 4 + 40; }

// Most models don't go into the queues while they draw: they add an entry (a sort key and a
// packet of queue nodes) to one of two lists (count at +0, entries at +28; sda-26336 and
// sda-26332 hold how many fit), and fn_80176C74 sorts each list and links its packets into
// the queues at the end of the frame's drawing, one back-edge per entry. The second pass's
// entries are kept aside (its journal puts the lists back), and once the game's own
// fn_80176C74 is done they are linked by running it again on them alone, uncounted, under
// a journal that keeps only the links: the queues' heads and the link word of each queue's
// last packet. Their nodes lie in the spans above, so the walk doesn't count them either.
constexpr uint32_t kSortList[2] = {0x802FBA80u, 0x802FBAC0u};
constexpr int32_t kSortListRoom[2] = {-26336, -26332};  // sda offsets
constexpr uint32_t kFlush = 0x80176C74u;
struct Entry {
    uint32_t key, packet;
};
Entry s_extra[2][4096];
int s_extra_count[2];
uint32_t s_extra_frame = ~0u;  // the guest frame they were drawn in

// What a second pass leaves for its display lists outside the room it drew into: lists kept
// with a model, the vertices and matrices they use. Its journal puts those back, as the game
// may read them (and the memory may be used again) before the lists are run, so the writes
// it undid are kept here, per half, as runs (address, length, bytes). When the walk comes to
// the second pass's nodes, they are swapped in, the nodes run in an uncounted region (no
// interrupt or other thread can see them), and they are swapped out again.
std::vector<uint8_t> s_redo[2];
constexpr size_t kRedoMax = 8u << 20;
struct Saved {
    uint32_t addr, len;
    size_t at;
};
std::vector<Saved> s_saved;
std::vector<uint8_t> s_saved_bytes;
bool s_walk_extra;
uint32_t s_walk_fill;  // what the gather pipe held when the walk came to them

void record_undone(uint32_t addr, const uint8_t* written, uint32_t len, void* user) {
    auto* v = static_cast<std::vector<uint8_t>*>(user);
    if (v->size() + len + 8 > kRedoMax) return;
    const uint8_t head[8] = {uint8_t(addr >> 24), uint8_t(addr >> 16), uint8_t(addr >> 8), uint8_t(addr),
                             uint8_t(len >> 24),  uint8_t(len >> 16),  uint8_t(len >> 8),  uint8_t(len)};
    v->insert(v->end(), head, head + 8);
    v->insert(v->end(), written, written + len);
}

void walk_enter(int half) {
    if (s_walk_extra) return;
    s_walk_extra = true;
    s_walk_fill = g_gp_len;
    clock_uncounted_begin();
    const std::vector<uint8_t>& r = s_redo[half];
    for (size_t i = 0; i + 8 <= r.size();) {
        const uint32_t addr = uint32_t(r[i]) << 24 | r[i + 1] << 16 | r[i + 2] << 8 | r[i + 3];
        const uint32_t len = uint32_t(r[i + 4]) << 24 | r[i + 5] << 16 | r[i + 6] << 8 | r[i + 7];
        uint8_t* host = mem_ptr(addr);
        s_saved.push_back({addr, len, s_saved_bytes.size()});
        s_saved_bytes.insert(s_saved_bytes.end(), host, host + len);
        memcpy(host, &r[i + 8], len);
        s_redone += len;
        i += 8 + len;
    }
}

// The nodes' commands go through the gather pipe, which hands the GPU 32 bytes at a time, and
// a sync command (a token, the end of a frame) takes effect when its line is handed over. So
// that the game's own commands after them are handed over at the same instructions as on the
// console, the pipe is filled with no-ops (zero bytes) to the end of the line, which also hands
// over the nodes' last commands while their memory is swapped in, and then with as many as it
// held when the walk came to them.
void walk_leave() {
    if (!s_walk_extra) return;
    if (g_gp_len)
        for (uint32_t n = 32 - g_gp_len; n > 0; n--) gp_write8(0);
    for (uint32_t n = s_walk_fill; n > 0; n--) gp_write8(0);
    for (size_t i = s_saved.size(); i-- > 0;)
        memcpy(mem_ptr(s_saved[i].addr), &s_saved_bytes[s_saved[i].at], s_saved[i].len);
    s_saved.clear();
    s_saved_bytes.clear();
    clock_uncounted_end();
    s_walk_extra = false;
}
bool s_flush2;

bool drawn(double share) { return share >= 0.0 && share < 1.0; }

// The fade (fn_80070B80): full strength below 0.8 of the range, (1 - share) x 5 from there.
constexpr double kFadeFrom = 0.8;

// SFASSAULT_DRAW_TRACE=<from>:<to>:<file>: for checking that a setting above Original keeps
// the console's timing. Every share call of the game's own pass in those frames, with the
// back-edge count it was made at, and its share. A run at Original and one above it must
// write the same counts; the first that differs follows the model whose drawing cost guest
// time. The run ends after <to>.
struct Trace {
    FILE* f = nullptr;
    uint32_t from = 0, to = 0, frame = 0;
    Trace() {
        settings::on_guest_frame(next_frame);
        const char* e = getenv("SFASSAULT_DRAW_TRACE");
        char path[512];
        if (!e || sscanf(e, "%u:%u:%511s", &from, &to, path) != 3) return;
        f = fopen(path, "w");
    }
    static void next_frame(uint32_t fr);
    bool on() const { return f && frame >= from && frame <= to; }
} s_trace;
void Trace::next_frame(uint32_t fr) {
    s_trace.frame = fr;
    s_trace_frame = fr;
    if (s_trace.on()) fprintf(s_trace.f, "F %u %llu\n", fr, (unsigned long long)g_vcount);
    if (fr == s_trace.to + 1 && s_trace.f) {  // a diagnostic run: done
        fclose(s_trace.f);
        fflush(stderr);
        _Exit(0);
    }
}

// SFASSAULT_DRAW_DIFF=<from>:<to>: in those frames, what each second pass changed in guest
// memory, as ranges, to stderr. Diagnostic: copies all of RAM before each pass.
struct Diff {
    uint32_t from = 0, to = 0;
    uint8_t* before = nullptr;
    Diff() {
        const char* e = getenv("SFASSAULT_DRAW_DIFF");
        if (!e || sscanf(e, "%u:%u", &from, &to) != 2) return;
        before = (uint8_t*)malloc(RAM_SIZE);
    }
    bool on() const { return before && s_trace_frame >= from && s_trace_frame <= to; }
    void take() { memcpy(before, mem_ptr(0x80000000u), RAM_SIZE); }
    void report(const Far* far, int n) {
        const uint8_t* now = mem_ptr(0x80000000u);
        fprintf(stderr, "[draw diff] frame %u, %d objects:", s_trace_frame, n);
        for (int i = 0; i < n && i < 16; i++) fprintf(stderr, " %08X", far[i].object);
        fputc('\n', stderr);
        int shown = 0;
        for (uint32_t a = 0; a < RAM_SIZE && shown < 400;) {
            if (now[a] == before[a]) { a++; continue; }
            uint32_t b = a, gap = 0;
            while (b < RAM_SIZE && gap < 16) { gap = now[b] == before[b] ? gap + 1 : 0; b++; }
            const uint32_t len = b - gap - a;
            fprintf(stderr, "[draw diff]   %08X +%u (%02X -> %02X)", 0x80000000u + a, len, before[a], now[a]);
            if (len <= 16) {
                const uint32_t w = a & ~3u;
                for (uint32_t k = w; k < a + len; k += 4)
                    fprintf(stderr, " %08X:%08X->%08X", 0x80000000u + k,
                            (uint32_t)before[k] << 24 | before[k + 1] << 16 | before[k + 2] << 8 | before[k + 3],
                            mem_r32(0x80000000u + k));
            }
            fputc('\n', stderr);
            if (len >= 128) {  // who points into a large block now
                int found = 0;
                for (uint32_t k = 0; k < RAM_SIZE && found < 6; k += 4) {
                    const uint32_t v = (uint32_t)now[k] << 24 | now[k + 1] << 16 | now[k + 2] << 8 | now[k + 3];
                    if (v >= 0x80000000u + a && v < 0x80000000u + a + len) {
                        fprintf(stderr, "[draw diff]     pointed to from %08X (+%X)%c", 0x80000000u + k,
                                v - 0x80000000u - a, '\n');
                        found++;
                    }
                }
            }
            // Which listed object points near it, and from which offset.
            for (int i = 0; i < n; i++)
                for (uint32_t o = 0; o < 0x400; o += 4) {
                    const uint32_t v = mem_r32(far[i].object + o);
                    if (v >= 0x80000000u && 0x80000000u + a >= v && 0x80000000u + a < v + 0x1000)
                        fprintf(stderr, "[draw diff]     object %08X +%X -> %08X, +%X%c", far[i].object, o, v,
                                0x80000000u + a - v, '\n');
                }
            shown++;
            a = b;
        }
    }
} s_diff;

// What the second pass may change and the game must not see. Drawing a model leaves more
// behind than its display lists: a byte in the object (+0x100), flags in its model's records,
// the GX library's record of the state it set, and other globals. The game's logic reads some
// of them later, and the console's game never saw them change, so the second pass runs under
// a write journal (gcn-recomp, mem_journal_begin) that puts back everything it wrote except
// what its display lists need: the room it drew into (between the half's next list and its
// lowest queue node, as they were before), the write position, and the queues' table and
// heads.
int journal_keep(MemRange* keep) {
    const uint32_t state = mem_r32(kWriteState);
    const uint32_t top = mem_r32(queue_top_address());
    const uint32_t queues = mem_r32(kQueueTable + 32);
    int n = 0;
    if (in_ram(state)) {
        keep[n++] = {state, state + 16};
        const uint32_t cur = mem_r32(state + 8);
        if (in_ram(cur) && in_ram(top) && top > cur) keep[n++] = {cur, top};
    }
    keep[n++] = {kQueueTable, kQueueTable + 0x60};
    if (in_ram(queues)) keep[n++] = {queues, queues + 0x40};
    return n;
}

}  // namespace

// fn_8003CA20's entry, its call of an object's callback, and its exit.
void trace_point(char what) {
    if (!s_pass2 && s_trace.on()) fprintf(s_trace.f, "%c %llu\n", what, (unsigned long long)g_vcount);
}
extern "C" void sfassault_draw_list_enter() {
    trace_point('E');
    if (!s_pass2) s_depth++;
}
extern "C" uint32_t sfassault_draw_callback(uint32_t object) {
    const uint32_t outer = s_object;
    s_object = object;
    return outer;
}
extern "C" void sfassault_draw_callback_done(uint32_t outer) { s_object = outer; }

extern "C" void sfassault_draw_list_done(CPU* c) {
    trace_point('X');
    if (s_pass2) return;
    int first = s_far_count;
    while (first > 0 && s_far[first - 1].depth == s_depth) first--;
    s_depth--;
    if (first == s_far_count) return;
    // The second pass, on a copy of the CPU as fn_8003CA20 leaves it, its frame still there.
    s_pass2_cpu = *c;
    CPU* p = &s_pass2_cpu;
    const int half = mem_r32(kHalfIndex) & 1;
    const uint32_t top_before = mem_r32(queue_top_address());
    const bool diff = s_diff.on();
    if (diff) s_diff.take();
    MemRange keep[4];
    const int nkeep = journal_keep(keep);
    uint32_t listed[2];
    for (int l = 0; l < 2; l++) listed[l] = mem_r32(kSortList[l]);
    mem_journal_begin(keep, nkeep);
    clock_uncounted_begin();
    s_pass2 = true;
    for (int i = first; i < s_far_count; i++) {
        const uint32_t object = s_far[i].object;
        const uint32_t callback = mem_r32(object + 44);
        if (!callback || !(mem_r16(object + 6) & 1)) continue;  // as fn_8003CA20 checks
        p->r[3] = object;
        p->ctr = callback;
        p->lr = 0x8003CA68u;
        const uint32_t outer = sfassault_draw_callback(object);
        if (s_trace.on()) {
            fprintf(s_trace.f, "P %08X %08X%c", object, callback, '\n');
            fflush(s_trace.f);
        }
        call_indirect(p, callback);
        sfassault_draw_callback_done(outer);
        s_regions++;
    }
    s_pass2 = false;
    // The entries the pass added to the sort lists, for the second flush.
    if (s_extra_frame != s_trace_frame) s_extra_count[0] = s_extra_count[1] = 0;
    s_extra_frame = s_trace_frame;
    for (int l = 0; l < 2; l++) {
        const uint32_t base = mem_r32(kSortList[l] + 28);
        for (uint32_t i = listed[l]; i < mem_r32(kSortList[l]) && s_extra_count[l] < 4096; i++)
            s_extra[l][s_extra_count[l]++] = {mem_r32(base + i * 8), mem_r32(base + i * 8 + 4)};
    }
    clock_uncounted_end();
    s_journal_pages += mem_journal_pages();
    if (diff) {  // everything the pass wrote, before the journal puts most of it back
        for (int k = 0; k < nkeep; k++)
            fprintf(stderr, "[draw diff] keep %08X-%08X%c", keep[k].low, keep[k].high, '\n');
        fprintf(stderr, "[draw diff] top %08X -> %08X%c", top_before, mem_r32(queue_top_address()), '\n');
        s_diff.report(s_far + first, s_far_count - first);
    }
    mem_journal_end_undone(record_undone, &s_redo[half]);
    s_far_count = first;
    const uint32_t top_after = mem_r32(queue_top_address());
    if (top_after < top_before && s_span_count[half] < 256) s_spans[half][s_span_count[half]++] = {top_after, top_before};
}

// fn_801751BC's walk of the queues: whether a node is one the second pass added, and the end
// of the walk.
bool extra_node(uint32_t node) {
    const int half = mem_r32(kHalfIndex) & 1;
    for (int i = 0; i < s_span_count[half]; i++)
        if (node >= s_spans[half][i].low && node < s_spans[half][i].high) return true;
    return false;
}
// The walk's loop: a node about to run, the back-edge to the next (whether to leave it
// uncounted), and the end of a queue.
extern "C" void sfassault_walk_node(uint32_t node) {
    if (extra_node(node)) walk_enter(mem_r32(kHalfIndex) & 1);
    else walk_leave();
}
extern "C" int sfassault_walk_next(uint32_t node) {
    if (extra_node(node)) return 1;
    walk_leave();
    return 0;
}
extern "C" void sfassault_walk_leave() { walk_leave(); }
// fn_80176C74's exit: link the second pass's entries.
extern "C" void sfassault_flush_done(CPU* c) {
    if (s_flush2 || s_extra_frame != s_trace_frame || (s_extra_count[0] == 0 && s_extra_count[1] == 0)) return;
    // What linking writes: the queues' heads (journal_keep), the link word (+8) of each queue's
    // last packet and of each packet linked, and nothing else.
    static MemRange keep[12 + 2 * 4096];
    int n = journal_keep(keep);
    for (int l = 0; l < 2; l++)
        for (int i = 0; i < s_extra_count[l]; i++) {
            const uint32_t packet = s_extra[l][i].packet;
            if (in_ram(packet)) keep[n++] = {packet + 8, packet + 12};
        }
    const uint32_t queues = mem_r32(kQueueTable + 32);
    if (in_ram(queues))
        for (int q = 0; q < 4; q++) {
            const uint32_t tail = mem_r32(queues + q * 8 + 4);
            if (in_ram(tail)) keep[n++] = {tail + 4, tail + 8};  // the tail is a packet's +4
        }
    s_pass2_cpu = *c;
    CPU* p = &s_pass2_cpu;
    mem_journal_begin(keep, n);
    clock_uncounted_begin();
    for (int l = 0; l < 2; l++) {
        const uint32_t base = mem_r32(kSortList[l] + 28);
        const uint32_t room = mem_r32(c->r[13] + (uint32_t)kSortListRoom[l]);
        uint32_t count = 0;
        if (in_ram(base))
            for (; count < (uint32_t)s_extra_count[l] && count < room; count++) {
                mem_w32(base + count * 8, s_extra[l][count].key);
                mem_w32(base + count * 8 + 4, s_extra[l][count].packet);
            }
        mem_w32(kSortList[l], count);
        s_linked += count;
    }
    s_flush2 = true;
    p->lr = 0x80177614u;
    call_indirect(p, kFlush);
    s_flush2 = false;
    clock_uncounted_end();
    s_journal_pages += mem_journal_pages();
    mem_journal_end();
    s_extra_count[0] = s_extra_count[1] = 0;
}

extern "C" void sfassault_queue_walk_done() {
    walk_leave();
    s_redo[mem_r32(kHalfIndex) & 1].clear();
    trace_point('W');
    s_span_count[mem_r32(kHalfIndex) & 1] = 0;
}

// range_arg: the function takes its range in f2 when that is above 0 (fn_80068C7C).
extern "C" void sfassault_share_enter(CPU* c, void (*fn)(CPU*), int range_arg) {
    s_pending_on = false;
    if (s_shadow) return;
    if (!s_pass2 && s_trace.on()) fprintf(s_trace.f, "S %08X %llu\n", c->lr, (unsigned long long)g_vcount);
    const double f = factor();
    if (f == 1.0 || !clock_is_virtual()) return;
    // In the game's own pass, a share asked outside a callback of fn_8003CA20 draws nothing more.
    if (!s_pass2 && !s_object) return;
    // The share at the other distance. The registers are all the function reads or writes.
    memcpy(&s_copy, c, offsetof(CPU, spr));
    s_copy.host = c->host;
    s_shadow_scale = s_pass2 ? 1.0 : f;
    const double ratio = s_pass2 ? 1.0 / s_last_factor : f;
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
    if (!s_pass2 && s_trace.on()) fprintf(s_trace.f, "D %.4f\n", c->f[1].d);
    if (!s_pending_on) return;
    s_pending_on = false;
    if (s_pass2) {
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
    if (s_far_count && s_far[s_far_count - 1].object == s_object && s_far[s_far_count - 1].depth == s_depth) return;
    if (s_far_count < (int)(sizeof s_far / sizeof s_far[0])) s_far[s_far_count++] = {s_depth, s_object};
}

// The game's reads of the draw distance and its offset (recomp/patches.txt), all in model
// draw code: returns what the code is to use instead. The game's own pass gets the value
// itself; the second pass gets it times the setting, while the display-list buffer has room.
extern "C" double sfassault_draw_range(double v) {
    if (s_shadow) return v * s_shadow_scale;
    if (!s_pass2) {
        if (getenv_log()) room_for_more();
        return v;
    }
    s_last_factor = room_for_more() ? factor() : 1.0;
    return v * s_last_factor;
}

// fn_80088B00 lays its models out on a grid of cells around the camera, as many each way as
// the distance (read at 0x80088F78) allows: the cells grow as its cube, and there is no end of
// the grid to reach, so Unlimited (x1000) would be a billion times the cells and never finish.
// That read is held to kGridMax times the game's distance.
constexpr double kGridMax = 3.0;
extern "C" double sfassault_draw_range_grid(double v) {
    if (s_shadow) return v * (s_shadow_scale < kGridMax ? s_shadow_scale : kGridMax);
    if (!s_pass2) return sfassault_draw_range(v);
    const double f = room_for_more() ? factor() : 1.0;
    s_last_factor = f < kGridMax ? f : kGridMax;
    return v * s_last_factor;
}
