// The second pass (second_pass.h): the game's own drawing as on the console, then the objects
// the features marked drawn again off the guest's clock. See docs/dev/second-pass.md.
#include "second_pass.h"

#include "runtime.h"
#include "settings.h"

#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

uint32_t& pi_fifo_wptr();  // gcn-recomp's write-gather pipe (diagnostics)

namespace {

// The display-list buffer the game builds each frame's draws in : which half is
// this frame's (sda-26624), the write state whose +8 is where the next list goes (sda-26160),
// and the top of the half's queue nodes, which grow down to meet the lists (+40 in the table
// at 0x802FB050). The free space is what lies between, as fn_801752A4 works it out; a half
// is half the size given at boot (sda-26392).
constexpr uint32_t kHalfIndex = 0x80386920u, kWriteState = 0x80386AF0u, kTotalSize = 0x80386A08u;
constexpr uint32_t kQueueTable = 0x802FB050u;
bool in_ram(uint32_t a) { return a >= 0x80000000u && a < 0x81800000u; }

// Extra models are drawn only while a frame's half still has this share of its room free. The
// heaviest frames of the game's own drawing leave far more than that (docs/dev/second-pass.md),
// so the extra models never take the room the game's own models need, and a frame cannot
// overflow the buffer (the game never checks).
constexpr double kKeepFree = 0.5;
// A model can draw far more than a share of the room in one callback (a model that reads the
// distance once and then draws everything within it), so the guard alone can't bound the pass.
// When a callback leaves less than this share free, the whole pass is undone and that object is
// left out of later passes: the game's own heaviest frames use under 40% of a half.
constexpr double kHardFree = 0.4;

uint32_t g_min_free = 0xFFFFFFFFu, g_half = 0;
uint64_t s_regions;        // models drawn in the second pass (below)
uint64_t s_journal_pages;  // pages its write journals put back
uint64_t s_linked;         // sort-list entries the second flush linked (below)
uint64_t s_redone;         // bytes the walk swapped in for the second pass's nodes (below)
uint64_t s_guard_frames;   // frames in which the guard held back extra drawing
uint64_t s_undone_passes;  // passes undone because a callback took too much room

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

// SFASSAULT_SECOND_PASS_LOG=1: the least free room in the buffer over each 600 frames, and
// what the second pass has done so far.
bool getenv_log() {
    static const bool on = getenv("SFASSAULT_SECOND_PASS_LOG") != nullptr;
    return on;
}
struct Log {
    Log() {
        if (!getenv_log()) return;
        settings::on_guest_frame([](uint32_t frame) {
            if (frame % 600 || g_min_free == 0xFFFFFFFFu) return;
            fprintf(stderr,
                    "[second pass] frame %u: least free %u of %u bytes (%.0f%%), %llu objects drawn again, "
                    "%llu entries linked again, %llu back-edges uncounted, %llu pages put back, %llu bytes redone, "
                    "guard held back %llu frames, %llu passes undone\n",
                    frame, g_min_free, g_half, g_half ? 100.0 * g_min_free / g_half : 0.0,
                    (unsigned long long)s_regions, (unsigned long long)s_linked,
                    (unsigned long long)clock_uncounted_edges(),
                    (unsigned long long)s_journal_pages, (unsigned long long)s_redone,
                    (unsigned long long)s_guard_frames, (unsigned long long)s_undone_passes);
            g_min_free = 0xFFFFFFFFu;
        });
    }
} s_log;

// The second pass runs the marked objects' callbacks on a copy of the CPU.
CPU s_pass2_cpu;
bool s_pass2;

uint32_t s_trace_frame;  // the guest frame, for the diagnostics
uint32_t s_object;  // the object whose callback fn_8003CA20 is running
int s_depth;        // fn_8003CA20's nesting
struct Far {
    int depth;
    uint32_t object;
    unsigned features;  // the second_pass::Feature bits that marked it
};
unsigned s_marks;  // in the second pass, the features that marked the object being drawn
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
// How many entries of each list were there before the pass's own: the game's.
uint32_t s_listed[2];
// The pass's entries so far, into s_extra.
void collect_entries() {
    for (int l = 0; l < 2; l++) {
        const uint32_t base = mem_r32(kSortList[l] + 28);
        const uint32_t count = mem_r32(kSortList[l]);
        for (uint32_t i = s_listed[l]; i < count && s_extra_count[l] < 4096; i++)
            s_extra[l][s_extra_count[l]++] = {mem_r32(base + i * 8), mem_r32(base + i * 8 + 4)};
        if (count > s_listed[l]) s_listed[l] = count;
    }
}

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

// The second pass's commands go through the gather pipe, which hands the GPU 32 bytes at a
// time, and a sync command (a token, the end of a frame) takes effect when its line is handed
// over. So that the game's own commands after them are handed over at the same instructions as
// on the console, the pipe is filled with no-ops (zero bytes) to the end of the line, which also
// hands over the pass's last commands, and then with as many as it held when the pass began.
void pipe_restore(uint32_t fill) {
    if (g_gp_len)
        for (uint32_t n = 32 - g_gp_len; n > 0; n--) gp_write8(0);
    for (uint32_t n = fill; n > 0; n--) gp_write8(0);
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

// The nodes' last commands are handed over while their memory is swapped in.
void walk_leave() {
    if (!s_walk_extra) return;
    pipe_restore(s_walk_fill);
    for (size_t i = s_saved.size(); i-- > 0;)
        memcpy(mem_ptr(s_saved[i].addr), &s_saved_bytes[s_saved[i].at], s_saved[i].len);
    s_saved.clear();
    s_saved_bytes.clear();
    clock_uncounted_end();
    s_walk_extra = false;
}
bool s_flush2;

// SFASSAULT_DRAW_TRACE=<from>:<to>:<file>: for checking that extra drawing keeps the console's
// timing. In those frames, the back-edge count at each guest frame (F), at fn_8003CA20's entry
// and exit (E, X) and at the end of the queue walk (W), each object the second pass draws (P),
// and whatever lines the features add (draw distance: each share the game asks for). A run
// without the extra drawing and one with it must write the same lines but P; the first that
// differs follows what cost guest time. The run ends after <to>.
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
    if (s_trace.on()) {
        const uint32_t state = mem_r32(kWriteState);
        fprintf(s_trace.f, "F %u %llu %08X %u half %d state %08X cur %08X top %08X\n", fr, (unsigned long long)g_vcount,
                pi_fifo_wptr(), g_gp_len, mem_r32(kHalfIndex) & 1, state, in_ram(state) ? mem_r32(state + 8) : 0u,
                mem_r32(queue_top_address()));
    }
    static FILE* pipe_log = [] { const char* e = getenv("SFASSAULT_PIPE_LOG"); return e ? fopen(e, "w") : nullptr; }();
    if (pipe_log) fprintf(pipe_log, "%u %llu %u\n", fr, (unsigned long long)g_vcount, g_gp_len);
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
// lowest queue node, as they were before), the write position, the queues' table and heads,
// and the link word of each queue's last node (a node is {list, next, size}; a packet's +4 is
// one): a node added to a queue is linked from there, and the game's own nodes added after it
// hang from it.
constexpr int kKeepMax = 8;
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
    if (in_ram(queues)) {
        keep[n++] = {queues, queues + 0x40};
        for (int q = 0; q < 4; q++) {
            const uint32_t tail = mem_r32(queues + q * 8 + 4);
            if (in_ram(tail)) keep[n++] = {tail + 4, tail + 8};
        }
    }
    return n;
}

}  // namespace

// fn_8003CA20's entry, its call of an object's callback, and its exit.
static void trace_point(char what) {
    if (!s_pass2 && s_trace.on()) fprintf(s_trace.f, "%c %llu %u\n", what, (unsigned long long)g_vcount, g_gp_len);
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

namespace {
// The room left between the half's next display list and its lowest queue node; -1 if the
// write state doesn't lie in that room (the lists ran into the nodes).
int64_t free_room() {
    const uint32_t state = mem_r32(kWriteState);
    if (!in_ram(state)) return -1;
    const uint32_t cur = mem_r32(state + 8), top = mem_r32(queue_top_address());
    if (!in_ram(cur) || !in_ram(top) || top < cur) return -1;
    return (int64_t)(top - cur);
}

// What a pass's journal keeps besides the free room, as it was before the pass, so an undone
// pass can put it back: the write state, the queue table, the queues and their last links.
struct Linkage {
    uint32_t state = 0, queues = 0;
    uint32_t state_words[4], table[0x60 / 4], queue_words[0x40 / 4];
    uint32_t tail_at[4], tail_word[4];
    int tails = 0;
    void take() {
        state = mem_r32(kWriteState);
        if (in_ram(state))
            for (int i = 0; i < 4; i++) state_words[i] = mem_r32(state + i * 4);
        for (int i = 0; i < 0x60 / 4; i++) table[i] = mem_r32(kQueueTable + i * 4);
        queues = mem_r32(kQueueTable + 32);
        tails = 0;
        if (in_ram(queues)) {
            for (int i = 0; i < 0x40 / 4; i++) queue_words[i] = mem_r32(queues + i * 4);
            for (int q = 0; q < 4; q++) {
                const uint32_t tail = mem_r32(queues + q * 8 + 4);
                if (in_ram(tail)) {
                    tail_at[tails] = tail + 4;
                    tail_word[tails++] = mem_r32(tail + 4);
                }
            }
        }
    }
    void put_back() const {
        if (in_ram(state))
            for (int i = 0; i < 4; i++) mem_w32(state + i * 4, state_words[i]);
        for (int i = 0; i < 0x60 / 4; i++) mem_w32(kQueueTable + i * 4, table[i]);
        if (in_ram(queues))
            for (int i = 0; i < 0x40 / 4; i++) mem_w32(queues + i * 4, queue_words[i]);
        for (int t = 0; t < tails; t++) mem_w32(tail_at[t], tail_word[t]);
    }
};

// Objects whose callback took too much room in a pass: left out of the passes after it.
uint32_t s_too_big[64];
int s_too_big_count, s_too_big_next;
bool too_big(uint32_t object) {
    for (int i = 0; i < s_too_big_count; i++)
        if (s_too_big[i] == object) return true;
    return false;
}
void add_too_big(uint32_t object) {
    s_too_big[s_too_big_next] = object;
    s_too_big_next = (s_too_big_next + 1) % 64;
    if (s_too_big_count < 64) s_too_big_count++;
}
}  // namespace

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
    MemRange keep[kKeepMax];
    const int nkeep = journal_keep(keep);
    if (s_extra_frame != s_trace_frame) s_extra_count[0] = s_extra_count[1] = 0;
    s_extra_frame = s_trace_frame;
    for (int l = 0; l < 2; l++) s_listed[l] = mem_r32(kSortList[l]);
    const int extra_before[2] = {s_extra_count[0], s_extra_count[1]};
    Linkage linkage;
    linkage.take();
    const double half_size = (double)(mem_r32(kTotalSize) / 2);
    bool undo = false;
    const uint32_t fill = g_gp_len;
    const uint32_t wptr_before = pi_fifo_wptr();
    mem_journal_begin(keep, nkeep);
    clock_uncounted_begin();
    s_pass2 = true;
    for (int i = first; i < s_far_count; i++) {
        const uint32_t object = s_far[i].object;
        const uint32_t callback = mem_r32(object + 44);
        if (!callback || !(mem_r16(object + 6) & 1)) continue;  // as fn_8003CA20 checks
        if (too_big(object)) continue;
        if (!second_pass::room_for_more()) break;
        s_marks = s_far[i].features;
        p->r[3] = object;
        p->ctr = callback;
        p->lr = 0x8003CA68u;
        const uint32_t outer = sfassault_draw_callback(object);
        if (s_trace.on()) {
            const uint32_t state = mem_r32(kWriteState);
            fprintf(s_trace.f, "P %08X %08X cur %08X top %08X%c", object, callback,
                    in_ram(state) ? mem_r32(state + 8) : 0u, mem_r32(queue_top_address()), '\n');
            fflush(s_trace.f);
        }
        call_indirect(p, callback);
        sfassault_draw_callback_done(outer);
        s_regions++;
        const int64_t left = free_room();
        if (left < 0 || (double)left < half_size * kHardFree) {
            undo = true;
            add_too_big(object);
            break;
        }
    }
    s_pass2 = false;
    if (s_trace.on()) fprintf(s_trace.f, "G %u %u %08X %08X%c", fill, g_gp_len, wptr_before, pi_fifo_wptr(), '\n');
    pipe_restore(fill);
    collect_entries();  // the rest of the pass's entries, for the second flush
    if (undo) {
        // Put back what the journal would keep, drop the pass's entries, and keep nothing of its
        // writes for the walk: the frame draws no more than the game's own.
        linkage.put_back();
        s_extra_count[0] = extra_before[0];
        s_extra_count[1] = extra_before[1];
        clock_uncounted_end();
        s_journal_pages += mem_journal_pages();
        mem_journal_end();
        s_far_count = first;
        s_undone_passes++;
        if (s_trace.on()) fprintf(s_trace.f, "U %08X%c", linkage.state, '\n');
        return;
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
    if (s_trace.on()) {
        const uint32_t state = mem_r32(kWriteState);
        fprintf(s_trace.f, "T %d %08X %08X state %08X cur %08X%c", half, top_before, top_after, state,
                in_ram(state) ? mem_r32(state + 8) : 0u, '\n');
    }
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
    if (s_trace.on())
        fprintf(s_trace.f, "N %08X %d %d %llu %u%c", node, mem_r32(kHalfIndex) & 1, extra_node(node) ? 1 : 0,
                (unsigned long long)g_vcount, g_gp_len, '\n');
    if (extra_node(node)) walk_enter(mem_r32(kHalfIndex) & 1);
    else walk_leave();
}
extern "C" int sfassault_walk_next(uint32_t node) {
    if (extra_node(node)) return 1;
    walk_leave();
    return 0;
}
extern "C" void sfassault_walk_leave() {
    walk_leave();
    if (s_trace.on()) fprintf(s_trace.f, "Q %llu %u\n", (unsigned long long)g_vcount, g_gp_len);
}
// The game's own flush (fn_80176C74) and the lists' reset (fn_80176690), on entry. The
// callbacks the pass runs may flush the lists, as the game's pass does between its layers, but
// what the flush links in the pass would be put back by its journal, all but the queues' heads:
// a queue's tail would be left on a packet already in its chain, and the game's next packet
// would cut the rest of the chain off. So in the pass the flush links nothing; its entries are
// kept aside like the rest, for the second flush. A reset in the pass keeps its entries first.
extern "C" int sfassault_flush_enter() {
    if (!s_pass2) return 0;
    collect_entries();
    return 1;
}
extern "C" void sfassault_lists_reset() {
    if (!s_pass2) return;
    collect_entries();
    s_listed[0] = s_listed[1] = 0;
}

// fn_80176C74's exit: link the second pass's entries.
extern "C" void sfassault_flush_done(CPU* c) {
    if (s_trace.on())
        fprintf(s_trace.f, "C %d %d %d %u %u\n", s_pass2 ? 1 : 0, s_flush2 ? 1 : 0, s_extra_count[0] + s_extra_count[1],
                mem_r32(kSortList[0]), mem_r32(kSortList[1]));
    if (s_flush2 || s_extra_frame != s_trace_frame || (s_extra_count[0] == 0 && s_extra_count[1] == 0)) return;
    // What linking writes: the queues' heads and the link word of each queue's last packet
    // (journal_keep), the link word (+8) of each packet linked, and nothing else.
    static MemRange keep[kKeepMax + 2 * 4096];
    int n = journal_keep(keep);
    for (int l = 0; l < 2; l++)
        for (int i = 0; i < s_extra_count[l]; i++) {
            const uint32_t packet = s_extra[l][i].packet;
            if (in_ram(packet)) keep[n++] = {packet + 8, packet + 12};
        }
    s_pass2_cpu = *c;
    CPU* p = &s_pass2_cpu;
    const uint32_t fill = g_gp_len;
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
    if (s_trace.on()) fprintf(s_trace.f, "L %u %u%c", fill, g_gp_len, '\n');
    pipe_restore(fill);
    clock_uncounted_end();
    s_journal_pages += mem_journal_pages();
    mem_journal_end();
    s_extra_count[0] = s_extra_count[1] = 0;
}

// fn_801752CC: a half of the display-list buffer starts afresh (entry: its top's address in the
// queue table). Its nodes from earlier frames are gone, and the game's own may now lie where
// they were: a run of frames that draws nothing leaves a half unwalked, its spans kept.
extern "C" void sfassault_half_reset(uint32_t top_address) {
    const int half = (int)((top_address - (kQueueTable + 40)) / 4) & 1;
    if (s_trace.on()) fprintf(s_trace.f, "R %d %08X %llu%c", half, mem_r32(top_address), (unsigned long long)g_vcount, '\n');
    s_span_count[half] = 0;
    s_redo[half].clear();
}

extern "C" void sfassault_queue_walk_done() {
    walk_leave();
    s_redo[mem_r32(kHalfIndex) & 1].clear();
    trace_point('W');
    if (s_trace.on()) {
        const uint32_t state = mem_r32(kWriteState);
        fprintf(s_trace.f, "w %d cur %08X top %08X%c", mem_r32(kHalfIndex) & 1,
                in_ram(state) ? mem_r32(state + 8) : 0u, mem_r32(queue_top_address()), '\n');
    }
    s_span_count[mem_r32(kHalfIndex) & 1] = 0;
}


// ---- second_pass.h ----

void second_pass::mark(Feature feature) {
    if (s_pass2 || !s_object) return;
    if (s_far_count && s_far[s_far_count - 1].object == s_object && s_far[s_far_count - 1].depth == s_depth) {
        s_far[s_far_count - 1].features |= feature;
        return;
    }
    if (s_far_count < (int)(sizeof s_far / sizeof s_far[0])) s_far[s_far_count++] = {s_depth, s_object, (unsigned)feature};
}
unsigned second_pass::marks() { return s_pass2 ? s_marks : 0u; }
uint32_t second_pass::current_object() { return s_object; }
bool second_pass::running() { return s_pass2; }
bool second_pass::room_for_more() {
    const bool room = ::room_for_more();
    static uint32_t held_frame = ~0u;
    if (!room && s_pass2 && held_frame != s_trace_frame) {
        held_frame = s_trace_frame;
        s_guard_frames++;
    }
    return room;
}
bool second_pass::logging() { return getenv_log(); }
FILE* second_pass::trace() { return !s_pass2 && s_trace.on() ? s_trace.f : nullptr; }
