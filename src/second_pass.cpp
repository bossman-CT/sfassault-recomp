// The second pass (second_pass.h): the game's own drawing as on the console, then the objects
// the features marked drawn again off the guest's clock. See docs/dev/second-pass.md.
#include "second_pass.h"

#include "cpu_screens.h"
#include "draw_distance.h"
#include "gx/gx.h"

#include "runtime.h"
#include "settings.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>
#include <vector>
#ifdef GCN_THREAD_CONTEXT
#include <algorithm>
#include <array>
#include <condition_variable>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>

#include "platform.h"
#endif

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

// The game's own pass reads the game's half, for the log only: it draws nothing more there.
constexpr double kKeepFree = 0.5;

// The second pass draws into a room of its own (docs/dev/second-pass.md), in gcn-recomp's host
// block past the console's RAM (mem_host_block), so the game's own lists and nodes stay where
// they are on the console and nothing the pass leaves is in the game's memory: a region per half
// of the display-list buffer, kArenaSize each, with a gap after each that a list running past
// its region's end lands in. A region's next list and its lowest node (s_arena_cur, s_arena_top;
// 0 before its first pass) go in the game's write state and queue table while the pass runs, and
// back out after. The two regions and their gaps (6.5 MB) fit in the host block (7 MB).
//
// The room is the pass's own, so it need not be the size of the game's half (1.5 MB). It was,
// and only half of it could be used: at 8x in mission 7 (Corneria) the guard below then held
// back extra drawing in about half the frames, and whole far buildings dropped out on some
// frames and came back on others (issue #190).
constexpr uint32_t kArenaSize = 0x2C0000u, kArenaGap = 0x80000u;
// The host block is one, the same for every caller, so what else needs memory there gets a page
// after the regions (second_pass::host_page).
constexpr uint32_t kRegionsSize = 2 * (kArenaSize + kArenaGap), kHostSize = kRegionsSize + 0x1000u;
// Extra models are drawn only while the region still has this much room free (checked at the
// feature's reads and before each callback).
constexpr uint32_t kKeepFreeBytes = 0xC0000u;
// A model can draw far more than that in one callback (a model that reads the distance once
// and then draws everything within it), so the guard alone can't bound the pass. When a callback
// leaves less than this free, the whole pass is undone and that object is left out of later
// passes. With the gap, a callback so has 1.1 MB past the guard to run into.
constexpr uint32_t kHardFreeBytes = 0x9A000u;
uint32_t s_arena_base, s_arena_size;
bool s_arena_failed;
uint32_t s_arena_cur[2], s_arena_top[2];
bool in_arena(uint32_t a) { return s_arena_base && a >= s_arena_base && a < s_arena_base + 2 * (s_arena_size + kArenaGap); }
bool valid(uint32_t a) { return in_ram(a) || in_arena(a); }
uint32_t arena_region(int half) { return s_arena_base + (uint32_t)half * (s_arena_size + kArenaGap); }
bool arena_ready(int half) {
    if (!s_arena_base && !s_arena_failed) {
        s_arena_size = kArenaSize;
        s_arena_base = mem_host_block(kHostSize);
        if (!s_arena_base) {
            s_arena_failed = true;
            fprintf(stderr, "[second pass] no host memory for its room: the second pass is off\n");
        }
    }
    if (!s_arena_base) return false;
    if (!s_arena_cur[half]) {
        s_arena_cur[half] = arena_region(half);
        s_arena_top[half] = arena_region(half) + s_arena_size;
    }
    return true;
}

SP_LOCAL bool s_pass2;  // the second pass is running (below)

#ifdef GCN_THREAD_CONTEXT
// A worker thread's part of the room while it runs a part of a pass (workers, below): its lists
// go up from lo and its nodes down from hi. In place of the guard, each check of the room notes
// how much of its part is in use, and the guest thread works out afterwards what the guard would
// have said had the pass run on it alone.
struct WorkerRoom {
    uint32_t lo = 0, hi = 0;
    uint32_t most_used = 0;
    bool checked = false, short_of_room = false;
};
thread_local WorkerRoom* t_room;
#endif

uint32_t g_min_free = 0xFFFFFFFFu, g_half = 0;
uint64_t s_regions;        // models drawn in the second pass (below)
uint64_t s_segments, s_splice_misses;  // segments kept and splices that found their link changed (below)
uint64_t s_journal_pages;  // pages its write journals put back
uint64_t s_linked;         // sort-list entries the second flush linked (below)
uint64_t s_full_swaps;     // stretches of the pass's nodes that swapped in all it wrote (below)
uint64_t s_redone;         // bytes of RAM the walk swapped in for the second pass's nodes (below)
uint64_t s_guard_frames;   // frames in which the guard held back extra drawing
uint64_t s_undone_passes;  // passes undone because a callback took too much room

// In the second pass the room is its own (above), else the game's half.
bool room_for_more() {
    const uint32_t state = mem_r32(kWriteState);
#ifdef GCN_THREAD_CONTEXT
    if (t_room) {
        const uint32_t cur = in_ram(state) ? mem_r32(state + 8) : 0u;
        const uint32_t top = mem_r32(kQueueTable + (mem_r32(kHalfIndex) & 1) * 4 + 40);
        if (cur < t_room->lo || top > t_room->hi || top <= cur) {
            t_room->short_of_room = true;
            return false;
        }
        const uint32_t used = (cur - t_room->lo) + (t_room->hi - top);
        if (used > t_room->most_used) t_room->most_used = used;
        t_room->checked = true;
        return true;
    }
#endif
    const uint32_t half = s_pass2 ? s_arena_size : mem_r32(kTotalSize) / 2;
    if (!in_ram(state) || half == 0) return false;
    const uint32_t cur = mem_r32(state + 8);
    const uint32_t top = mem_r32(kQueueTable + (mem_r32(kHalfIndex) & 1) * 4 + 40);
    if (!valid(cur) || !valid(top) || top < cur) return false;
    const uint32_t free = top - cur;
    if (free < g_min_free) g_min_free = free;
    g_half = half;
    return s_pass2 ? free > kKeepFreeBytes : free > half * kKeepFree;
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
            uint64_t diverted, refused;
            gp_divert_counts(&diverted, &refused);
            fprintf(stderr,
                    "[second pass] frame %u: least free %u of %u bytes (%.0f%%), %llu objects drawn again, "
                    "%llu entries linked again, %llu back-edges uncounted, %llu pages put back, %llu bytes redone, %llu full swaps, "
                    "guard held back %llu frames, %llu passes undone, %llu segments, %llu splices missed, "
                    "%llu stretches of the pipe diverted, %llu refused\n",
                    frame, g_min_free, g_half, g_half ? 100.0 * g_min_free / g_half : 0.0,
                    (unsigned long long)s_regions, (unsigned long long)s_linked,
                    (unsigned long long)clock_uncounted_edges(),
                    (unsigned long long)s_journal_pages, (unsigned long long)s_redone, (unsigned long long)s_full_swaps,
                    (unsigned long long)s_guard_frames, (unsigned long long)s_undone_passes,
                    (unsigned long long)s_segments, (unsigned long long)s_splice_misses, (unsigned long long)diverted,
                    (unsigned long long)refused);
            g_min_free = 0xFFFFFFFFu;
        });
    }
} s_log;

// SFASSAULT_PASS_TIMES=1 (second_pass.h): the parts' host time per guest frame.
uint64_t s_time_ns[second_pass::kTimerCount], s_time_count[second_pass::kTimerCount];
struct Times {
    Times() {
        if (!getenv("SFASSAULT_PASS_TIMES")) return;
        settings::on_guest_frame([](uint32_t frame) {
            static uint64_t last_ns, last_frame;
            const uint64_t now = second_pass::now_ns();
            if (!last_ns) { last_ns = now; last_frame = frame; return; }
            if (frame < last_frame + 120) return;
            const double n = double(frame - last_frame);
            static const char* names[] = {"pass", "journal begin", "journal end", "callbacks", "flush2", "walk", "shadow"};
            fprintf(stderr, "[pass times] f%u per frame: interval %.3f ms", frame, (now - last_ns) / 1e6 / n);
            for (int i = 0; i < second_pass::kTimerCount; i++) {
                fprintf(stderr, ", %s %.3f ms (%.1f)", names[i], s_time_ns[i] / 1e6 / n, s_time_count[i] / n);
                s_time_ns[i] = s_time_count[i] = 0;
            }
            fputc('\n', stderr);
            last_ns = now;
            last_frame = frame;
        });
    }
} s_times;

// SFASSAULT_THREAD_STUDY=1 (docs/dev/second-pass-threads.md): what a second pass on worker
// threads would cost and gain. At each pass's start: how many pages of RAM changed since the
// last pass's start, the host time to compare and copy only those into a copy, and the time to
// copy all of RAM. After each pass: the host time to the game's next flush and to the walk of
// the queues, where the workers' results would be needed. Every 120 guest frames it prints the
// means and the largest. It adds host time to the frame, so its runs are not for frame rates.
namespace study {
bool on() {
    static const bool v = getenv("SFASSAULT_THREAD_STUDY") != nullptr;
    return v;
}
constexpr uint32_t kRam = 0x01800000u, kPage = 4096;
std::vector<uint8_t> s_shadow, s_full;
uint64_t s_pass_end;
bool s_to_flush, s_to_walk;
uint64_t s_half_mismatch;  // walks of another half than the last pass's
struct Acc {
    double sum = 0, max = 0;
    uint64_t n = 0;
    void add(double v) {
        sum += v;
        if (v > max) max = v;
        n++;
    }
};
Acc s_pages, s_sync, s_copy, s_flush, s_walk, s_work;
void at_pass_start() {
    uint8_t* ram = mem_ptr(0x80000000u);
    if (s_shadow.empty()) {
        s_shadow.assign(ram, ram + kRam);
        s_full.resize(kRam);
        return;
    }
    const uint64_t t0 = second_pass::now_ns();
    uint32_t n = 0;
    for (uint32_t p = 0; p < kRam; p += kPage)
        if (memcmp(ram + p, &s_shadow[p], kPage)) {
            memcpy(&s_shadow[p], ram + p, kPage);
            n++;
        }
    const uint64_t t1 = second_pass::now_ns();
    memcpy(s_full.data(), ram, kRam);
    const uint64_t t2 = second_pass::now_ns();
    s_pages.add(n);
    s_sync.add((t1 - t0) / 1e6);
    s_copy.add((t2 - t1) / 1e6);
}
void at_pass_end(uint64_t pass_ns) {
    s_work.add(pass_ns / 1e6);
    s_pass_end = second_pass::now_ns();
    s_to_flush = s_to_walk = true;
}
void at_flush() {
    if (!s_to_flush) return;
    s_to_flush = false;
    s_flush.add((second_pass::now_ns() - s_pass_end) / 1e6);
}
void at_walk() {
    if (!s_to_walk) return;
    s_to_walk = false;
    s_walk.add((second_pass::now_ns() - s_pass_end) / 1e6);
}
struct Print {
    Print() {
        if (!on()) return;
        settings::on_guest_frame([](uint32_t frame) {
            static uint32_t last;
            if (!last) last = frame;
            if (frame < last + 120) return;
            const double frames = frame - last;
            auto mean = [](const Acc& a) { return a.n ? a.sum / a.n : 0.0; };
            fprintf(stderr,
                    "[thread study] f%u: %.2f passes a frame, pass %.3f ms (max %.3f); pages changed %.0f (max %.0f, "
                    "%.2f MB); compare and copy them %.3f ms (max %.3f); copy all RAM %.3f ms (max %.3f); pass end "
                    "to next flush %.3f ms (max %.3f, %llu); to walk %.3f ms (max %.3f, %llu); other half walked %llu\n",
                    frame, s_work.n / frames, mean(s_work), s_work.max, mean(s_pages), s_pages.max,
                    mean(s_pages) * kPage / 1048576.0, mean(s_sync), s_sync.max, mean(s_copy), s_copy.max,
                    mean(s_flush), s_flush.max, (unsigned long long)s_flush.n, mean(s_walk), s_walk.max,
                    (unsigned long long)s_walk.n, (unsigned long long)s_half_mismatch);
            s_pages = s_sync = s_copy = s_flush = s_walk = s_work = Acc();
            last = frame;
        });
    }
} s_print;
}  // namespace study

// SFASSAULT_FLUSH2_AT_WALK=1 (docs/dev/second-pass-threads.md): the second flush runs at the
// start of the walk of the queues, not at the game's next flush after the pass. Worker threads
// could then draw the pass's objects until the walk.
bool flush2_at_walk() {
    static const bool v = getenv("SFASSAULT_FLUSH2_AT_WALK") != nullptr;
    return v;
}
int s_extra_half;  // the half the pass's entries were drawn for

// The second pass runs the marked objects' callbacks on a copy of the CPU.
CPU s_pass2_cpu;

uint32_t s_trace_frame;  // the guest frame, for the diagnostics
SP_LOCAL uint32_t s_object;  // the object whose callback fn_8003CA20 is running
int s_depth;        // fn_8003CA20's nesting
struct Far {
    int depth;
    uint32_t object;
    unsigned features;  // the second_pass::Feature bits that marked it
};
SP_LOCAL unsigned s_marks;  // in the second pass, the features that marked the object being drawn
Far s_far[4096];
int s_far_count;

uint32_t queue_top_address() { return kQueueTable + (mem_r32(kHalfIndex) & 1) * 4 + 40; }

// The queue nodes the second pass added lie in its room, so the walk of a half's four queues
// at the end of the frame (fn_801751BC, one back-edge per node) knows them by their address,
// and doesn't count their back-edges (recomp/patches.txt), as the console never took them.
//
// They are not left in the game's queues, though: that would put a link to them in the
// game's memory, and the game's later nodes would hang from them. After each object's
// callback in a pass (and after the second flush, below), the nodes it added to each queue are
// kept as a segment: a run from first to last, hanging from a node of the game's (its anchor)
// or from the queue's head. The anchor is where the game would have put the run (issue #175,
// FlushRecord below). The journal then puts the queues back. When the walk begins, each
// segment is spliced in at its anchor, before whatever the game has hung from the anchor
// since; when the walk is done, the links are put back. Between the two the guest runs only
// the walk, on its own thread.
struct Segment {
    uint32_t queues;  // the queues' address (the queue table's +32)
    uint32_t anchor;  // the node it hangs from; 0 for the queue's head
    uint32_t first, last;
    int q;
};
std::vector<Segment> s_segs[2];
struct Spliced {
    uint32_t at, old, now;
};
std::vector<Spliced> s_spliced;

// The four queues ({head, tail} each), before a pass.
struct Queues {
    uint32_t at = 0, head[4] = {}, tail[4] = {};
    void take() {
        at = mem_r32(kQueueTable + 32);
        if (!in_ram(at)) return;
        for (int q = 0; q < 4; q++) {
            head[q] = mem_r32(at + q * 8);
            tail[q] = mem_r32(at + q * 8 + 4);
        }
    }
};

// A segment kept for `half`. One that hangs from the same anchor as a segment kept before
// goes after it, as one run: so runs added at one place keep the order they were added in.
void add_segment(const Segment& s, int half) {
    for (Segment& prev : s_segs[half])
        if (prev.q == s.q && prev.queues == s.queues && prev.anchor == s.anchor) {
            mem_w32(prev.last + 4, s.first);
            prev.last = s.last;
            s_segments++;
            return;
        }
    s_segs[half].push_back(s);
    s_segments++;
}

// After an object's callback in a pass, before the journal puts the queues back: the runs of
// nodes it added to each queue, into `out`. False if a queue's new nodes are not a run in the
// pass's room hanging from where the queue ended. Each run hangs from `hang_at`: where the
// queue ended when the game's own pass had run the same callback (issue #175), so the walk
// comes to the object's nodes where it would to the game's.
bool take_segments(const Queues& before, const Queues& hang_at, std::vector<Segment>* out) {
    if (!in_ram(before.at)) return true;
    if (mem_r32(kQueueTable + 32) != before.at) return false;
    for (int q = 0; q < 4; q++) {
        const uint32_t head = mem_r32(before.at + q * 8), tail = mem_r32(before.at + q * 8 + 4);
        if (head == before.head[q] && tail == before.tail[q]) continue;
        Segment s{before.at, before.head[q] ? before.tail[q] : 0u, 0u, tail, q};
        if (s.anchor && !valid(s.anchor)) return false;
        s.first = s.anchor ? mem_r32(s.anchor + 4) : head;
        uint32_t node = s.first;
        for (int steps = 0;; node = mem_r32(node + 4)) {
            if (!in_arena(node) || ++steps > 1 << 20) return false;
            if (node == s.last) break;
        }
        if (hang_at.at == before.at) s.anchor = hang_at.head[q] ? hang_at.tail[q] : 0u;
        if (s.anchor && !in_ram(s.anchor)) return false;
        out->push_back(s);
    }
    return true;
}

// Most models don't go into the queues while they draw: they add an entry (a sort key and a
// packet of queue nodes) to one of two lists (count at +0, entries at +28; sda-26336 and
// sda-26332 hold how many fit), and fn_80176C74 sorts each list and links its packets into
// the queues at the end of the frame's drawing, one back-edge per entry. The second pass's
// entries are kept aside (its journal puts the lists back), and once the game's own
// fn_80176C74 is done they are linked by running it again on them alone, uncounted, under
// a journal. Their packets hang where the game would have sorted them (FlushRecord, below),
// as segments. Their nodes lie in the spans above, so the walk doesn't count them either.
constexpr uint32_t kSortList[2] = {0x802FBA80u, 0x802FBAC0u};
constexpr int32_t kSortListRoom[2] = {-26336, -26332};  // sda offsets
constexpr uint32_t kFlush = 0x80176C74u;
struct Entry {
    uint32_t key, packet;
    int flush;  // the game's flush the entry belongs to (FlushRecord), -1 if not known
};
Entry s_extra[2][4096];
SP_LOCAL int s_entry_flush = -1;  // the flush the entries of the callback running in the pass belong to
int s_extra_count[2];
uint32_t s_extra_frame = ~0u;  // the guest frame they were drawn in
// How many entries of each list were there before the pass's own: the game's.
SP_LOCAL uint32_t s_listed[2];
// Where a thread collects them: s_extra, or a worker thread's own (workers, below).
#ifdef GCN_THREAD_CONTEXT
struct Entries {
    Entry (*e)[4096];
    int* count;
};
thread_local Entries t_entries = {s_extra, s_extra_count};
#define SP_EXTRA t_entries.e
#define SP_EXTRA_COUNT t_entries.count
#else
#define SP_EXTRA s_extra
#define SP_EXTRA_COUNT s_extra_count
#endif
// The pass's entries so far, into s_extra.
void collect_entries() {
    for (int l = 0; l < 2; l++) {
        const uint32_t base = mem_r32(kSortList[l] + 28);
        const uint32_t count = mem_r32(kSortList[l]);
        for (uint32_t i = s_listed[l]; i < count && SP_EXTRA_COUNT[l] < 4096; i++)
            SP_EXTRA[l][SP_EXTRA_COUNT[l]++] = {mem_r32(base + i * 8), mem_r32(base + i * 8 + 4), s_entry_flush};
        if (count > s_listed[l]) s_listed[l] = count;
    }
}

// Where the game puts what the second pass draws (issue #175). The game walks queue 1 in the
// order the sort lists were flushed: each flush links list 0 (sorted by key, smallest first)
// and then list 1 (largest first) after whatever the queue held. In mission 4 one flush links
// the far scenery and, after it, hundreds of haze billboards near the camera (blended, writing
// no depth), so the scenery is hazed. The pass's packets used to go after all of that, at the
// next flush, and were drawn over the haze: dark and clear where the game shows grey haze. So
// each flush of the game's own is recorded (where queue 1 ended before it and after it, and
// its lists as sorted), each marked object notes where the queues ended after its callback in
// the game's own pass and which flush came next, and the pass's nodes and packets hang there:
// its own nodes where the game's would have gone, its packets among the flush's packets by
// key, as the game would have sorted them.
struct FlushRecord {
    uint32_t queues;  // the queues' address (the queue table's +32)
    uint32_t start;   // queue 1's tail before the flush (0: it was empty)
    uint32_t end;     // and after it
    uint32_t before_list1 = ~0u;  // the node list 1's packets hang from, once found
    std::vector<Entry> list[2];   // the game's entries as sorted and linked
};
std::vector<FlushRecord> s_flushes;  // the first s_flush_count are this frame's
size_t s_flush_count;
uint32_t s_flushes_frame = ~0u;
uint32_t s_flush_start;
constexpr int kSortedQueue = 1;  // fn_80176C74 links every packet into queue 1
uint32_t queue1_tail(uint32_t queues) { return in_ram(queues) ? mem_r32(queues + kSortedQueue * 8 + 4) : 0u; }

// Where an object marked in the game's own pass would have had its nodes and packets.
struct Placed {
    bool set;
    Queues at;   // where the queues ended after its callback
    int flush;   // the game's flush that came next (an index into s_flushes)
};
Placed s_placed[4096];  // by the index of its object in s_far

// The node a packet of list `l` with this key hangs from, as the game would have sorted it into
// flush `f`: after the last of the game's packets it does not come before (equal keys after
// the game's), or, coming before them all, where the list's packets begin. ~0u if not known.
uint32_t sorted_anchor(int f, int l, uint32_t key_bits) {
    FlushRecord& r = s_flushes[f];
    float key;
    memcpy(&key, &key_bits, 4);
    const std::vector<Entry>& g = r.list[l];
    size_t j = 0;
    for (; j < g.size(); j++) {
        float gk;
        memcpy(&gk, &g[j].key, 4);
        if (l == 0 ? key < gk : key > gk) break;
    }
    if (j > 0) return g[j - 1].packet + 4;  // the packet's own node, last of its run
    if (l == 0) return r.start;
    if (g.empty()) return r.end;
    if (r.before_list1 == ~0u) {  // the node before list 1's first packet: walk from the flush's start
        const uint32_t first = mem_r32(g[0].packet);
        uint32_t prev = r.start, node = r.start ? mem_r32(r.start + 4) : mem_r32(r.queues + kSortedQueue * 8);
        for (int steps = 0; node != first; steps++) {
            if (!in_ram(node) || steps > 1 << 16) return ~0u;
            prev = node;
            node = mem_r32(node + 4);
        }
        r.before_list1 = prev;
    }
    return r.before_list1;
}

// What a second pass leaves for its display lists outside the room it drew into: lists kept
// with a model, the vertices and matrices they use. Its journal puts those back, as the game
// may read them (and the memory may be used again) before the lists are run, so the writes
// it undid are kept here, per half, as runs (address, length, bytes). When the walk comes to
// the second pass's nodes, they are swapped in, the nodes run in an uncounted region (no
// interrupt or other thread can see them), and they are swapped out again.
std::vector<uint8_t> s_redo[2];
constexpr size_t kRedoMax = 8u << 20;
// The walk switches between the game's nodes and the pass's about 80 to 100 times a frame in the
// Corneria city at 8x, and all of them are about 110 KB there, in short runs: swapped in full each
// time, that was up to 4.5 ms a frame (issue #195). A node only calls a display list (fn_8015BBF0,
// GXCallDisplayList), which reads the GX library's record of its state and hands the list to the
// front end, which copies it. So a stretch of the pass's nodes swaps in that record, and each node
// the part of its own list that lies outside the room. If the record says that state is still to be
// written, the library's code for that runs too, and all of the runs are swapped in.
// The runs are laid out once a frame as whole host cache lines, with a mask of the bytes the pass
// wrote, and a swap is a masked copy of those lines.
struct alignas(64) SwapLine {
    uint64_t written[8];  // the pass's bytes, 0 where it wrote none
    uint64_t mask[8];     // 0xFF for each byte it wrote
    uint64_t saved[8];    // the game's line while the pass's bytes are swapped in
    uint64_t* host;
    bool in;              // they are swapped in
};
struct SwapLines {
    std::vector<SwapLine> lines;
    std::vector<uint32_t> index;  // by 64 bytes of RAM: the line's place in `lines` plus 1; 0: none
    size_t built = 0;             // the size of s_redo they were laid out from; 0: not laid out
    void clear() {
        for (const SwapLine& l : lines) index[place(l)] = 0;
        lines.clear();
        built = 0;
    }
    static size_t place(const SwapLine& l) { return (reinterpret_cast<uint8_t*>(l.host) - mem_ptr(0x80000000u)) / 64; }
};
SwapLines s_lines[2];
std::vector<uint32_t> s_swapped;  // the lines swapped in now
void lay_out_lines(int half) {
    const std::vector<uint8_t>& r = s_redo[half];
    SwapLines& w = s_lines[half];
    if (w.built == r.size()) return;
    w.clear();
    w.built = r.size();
    if (w.index.empty()) w.index.resize((RAM_SIZE + 63) / 64);
    for (size_t i = 0; i + 8 <= r.size();) {
        const uint32_t addr = uint32_t(r[i]) << 24 | r[i + 1] << 16 | r[i + 2] << 8 | r[i + 3];
        const uint32_t len = uint32_t(r[i + 4]) << 24 | r[i + 5] << 16 | r[i + 6] << 8 | r[i + 7];
        for (uint32_t done = 0; done < len;) {
            const uint32_t at = addr + done, in_line = at & 63;
            const uint32_t n = std::min(64 - in_line, len - done);
            uint32_t& slot = w.index[(at & 0x3FFFFFFF) / 64];
            if (!slot) {
                w.lines.emplace_back();
                w.lines.back() = SwapLine{};
                w.lines.back().host = reinterpret_cast<uint64_t*>(mem_ptr(at - in_line));
                slot = (uint32_t)w.lines.size();
            }
            SwapLine& l = w.lines[slot - 1];  // a later run of the same bytes wins, as when redone in order
            memcpy(reinterpret_cast<uint8_t*>(l.written) + in_line, &r[i + 8 + done], n);
            memset(reinterpret_cast<uint8_t*>(l.mask) + in_line, 0xFF, n);
            done += n;
        }
        i += 8 + len;
    }
}
void swap_line_in(int half, uint32_t slot) {
    SwapLine& l = s_lines[half].lines[slot];
    if (l.in) return;
    l.in = true;
    for (int i = 0; i < 8; i++) {
        const uint64_t game = l.host[i];
        l.saved[i] = game;
        l.host[i] = (game & ~l.mask[i]) | l.written[i];
    }
    s_swapped.push_back(slot);
    s_redone += 64;
}
void swap_range_in(int half, uint32_t addr, uint32_t size) {
    if (!size || !in_ram(addr) || size > 0x81800000u - addr) return;
    const std::vector<uint32_t>& index = s_lines[half].index;
    if (index.empty()) return;
    for (uint32_t at = (addr & 0x3FFFFFFF) / 64, end = ((addr & 0x3FFFFFFF) + size - 1) / 64; at <= end; at++)
        if (index[at]) swap_line_in(half, index[at] - 1);
}
// The GX library's record of its state: its address, its size (rounded up), and in it the word that
// must not be 0 and the state still to be written, as fn_8015BBF0 reads them.
constexpr uint32_t kGxRecord = 0x8038AA48u, kGxRecordSize = 0x600, kGxReady = 0, kGxDirty = 1452;
void swap_in(int half) {  // for a stretch of the pass's nodes
    lay_out_lines(half);
    const uint32_t record = mem_r32(kGxRecord);
    if (in_ram(record)) {
        swap_range_in(half, record, kGxRecordSize);
        if (mem_r32(record + kGxReady) && !mem_r32(record + kGxDirty)) return;
    }
    s_full_swaps++;
    for (uint32_t i = 0; i < s_lines[half].lines.size(); i++) swap_line_in(half, i);
}
void swap_in_list(int half, uint32_t node) { swap_range_in(half, mem_r32(node), mem_r32(node + 8)); }
void swap_out(int half) {
    for (const uint32_t slot : s_swapped) {
        SwapLine& l = s_lines[half].lines[slot];
        l.in = false;
        for (int i = 0; i < 8; i++) l.host[i] = (l.host[i] & ~l.mask[i]) | (l.saved[i] & l.mask[i]);
    }
    s_swapped.clear();
}
int s_walk_half;
bool s_walk_extra;
uint32_t s_walk_fill;  // what the gather pipe held when the walk came to them

void record_run(std::vector<uint8_t>* v, uint32_t addr, const uint8_t* written, uint32_t len) {
    if (!len || v->size() + len + 8 > kRedoMax) return;
    const uint8_t head[8] = {uint8_t(addr >> 24), uint8_t(addr >> 16), uint8_t(addr >> 8), uint8_t(addr),
                             uint8_t(len >> 24),  uint8_t(len >> 16),  uint8_t(len >> 8),  uint8_t(len)};
    v->insert(v->end(), head, head + 8);
    v->insert(v->end(), written, written + len);
}
// What the pass wrote to the game's bookkeeping of the buffer -- the write state, the queue
// table, the queues and the links of their last nodes -- is put back and not redone: the walk
// gets the pass's nodes by splicing (above), and the game's own lists and nodes go where they
// would have without the pass.
struct RedoTo {
    std::vector<uint8_t>* out;
    MemRange skip[12];
    int nskip = 0;
};
void record_undone(uint32_t addr, const uint8_t* written, uint32_t len, void* user) {
    auto* r = static_cast<RedoTo*>(user);
    uint32_t a = addr, end = addr + len;
    while (a < end) {
        // The next skipped range at or after a, and the bytes before it.
        uint32_t cut = end, resume = end;
        for (int i = 0; i < r->nskip; i++) {
            const MemRange& s = r->skip[i];
            if (s.high <= a || s.low >= end) continue;
            const uint32_t lo = s.low > a ? s.low : a;
            if (lo < cut || (lo == cut && s.high > resume)) {
                cut = lo;
                resume = s.high < end ? s.high : end;
            }
        }
        record_run(r->out, a, written + (a - addr), cut - a);
        a = resume > cut ? resume : end;
    }
}

// The second pass's commands go through the gather pipe, which hands the GPU 32 bytes at a
// time, and a sync command (a token, the end of a frame) takes effect when its line is handed
// over. They are diverted (gcn-recomp's gp_divert_begin): they go to the GPU without passing
// through the FIFO in the game's memory, which, its write pointer and the pipe's partial line
// stay as the game left them, so the game's own commands after them land where, and are
// handed over when, they would on the console. If the GPU hasn't read the FIFO up to the
// game's commands, the divert is refused and the commands go into the FIFO, and then, so that
// the game's own commands after them are still handed over at the same instructions, the pipe
// is filled with no-ops (zero bytes) to the end of the line, which also hands over the pass's
// last commands, and then with as many as it held when the pass began.
void pipe_restore(uint32_t fill) {
    if (g_gp_len)
        for (uint32_t n = 32 - g_gp_len; n > 0; n--) gp_write8(0);
    for (uint32_t n = fill; n > 0; n--) gp_write8(0);
}

bool s_walk_diverted;
uint64_t s_walk_t0;
void walk_enter(int half) {
    if (s_walk_extra) return;
    s_walk_extra = true;
    s_walk_t0 = second_pass::now_ns();
    s_walk_fill = g_gp_len;
    clock_uncounted_begin();
    s_walk_diverted = gp_divert_begin();  // before the swap: the game's partial line is handed over first
    s_walk_half = half;
    swap_in(half);
}

// The nodes' last commands are handed over while their memory is swapped in.
void walk_leave() {
    if (!s_walk_extra) return;
    if (s_walk_diverted) gp_divert_end();
    else pipe_restore(s_walk_fill);
    swap_out(s_walk_half);
    clock_uncounted_end();
    s_walk_extra = false;
    const uint64_t ns = second_pass::now_ns() - s_walk_t0;
    draw_distance::pass_done(ns);
    if (second_pass::timing()) second_pass::time_add(second_pass::kTimeWalk, ns);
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
// a write journal (gcn-recomp, mem_journal_begin) that puts back everything it wrote to the
// game's memory. Its display lists and queue nodes are in its own room (above), which the
// journal doesn't cover; the links that hang its nodes in the queues are kept as segments
// (above) and spliced in for the walk; and what else its lists need (vertices, matrices kept
// with a model) is kept as runs to redo (s_redo) while the walk runs them. The game's
// bookkeeping of the buffer is not redone (RedoTo): these ranges of it.
int bookkeeping(MemRange* r, const Queues& q) {
    int n = 0;
    const uint32_t state = mem_r32(kWriteState);
    if (in_ram(state)) r[n++] = {state, state + 16};
    r[n++] = {kQueueTable, kQueueTable + 0x60};
    if (in_ram(q.at)) {
        r[n++] = {q.at, q.at + 0x40};
        for (int i = 0; i < 4; i++)
            if (q.head[i] && in_ram(q.tail[i])) r[n++] = {q.tail[i] + 4, q.tail[i] + 8};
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
// SFASSAULT_DRAW_TRACE: each callback's host time and display-list bytes in the game's own pass
// (G lines), to compare with the second pass's (Q lines). Callbacks can nest.
namespace {
struct GameCall {
    uint64_t t0;  // 0: not traced
    uint32_t cur0;
};
GameCall s_game_call[16];
int s_game_depth;
}  // namespace
extern "C" uint32_t sfassault_draw_callback(uint32_t object) {
    const uint32_t outer = s_object;
    s_object = object;
    if (!s_pass2) {
        if (s_game_depth < 16) {
            GameCall& g = s_game_call[s_game_depth];
            g.t0 = s_trace.on() ? second_pass::now_ns() : 0;
            g.cur0 = g.t0 ? mem_r32(mem_r32(kWriteState) + 8) : 0;
        }
        s_game_depth++;
    }
    return outer;
}
extern "C" void sfassault_draw_callback_done(uint32_t outer) {
    if (!s_pass2 && s_game_depth > 0 && --s_game_depth < 16 && s_game_call[s_game_depth].t0 && s_trace.on()) {
        const GameCall& g = s_game_call[s_game_depth];
        fprintf(s_trace.f, "G %08X %08X %llu ns %u bytes%c", s_object, mem_r32(s_object + 44),
                (unsigned long long)(second_pass::now_ns() - g.t0), mem_r32(mem_r32(kWriteState) + 8) - g.cur0, '\n');
    }
    if (!s_pass2)  // a marked object: where the queues end after its callback, and the next flush
        for (int i = s_far_count; i-- > 0 && s_far[i].depth >= s_depth;)
            if (s_far[i].depth == s_depth && s_far[i].object == s_object) {
                if (!s_placed[i].set) {
                    s_placed[i].set = true;
                    s_placed[i].at.take();
                    s_placed[i].flush = s_flushes_frame == s_trace_frame ? (int)s_flush_count : 0;
                }
                break;
            }
    s_object = outer;
}

namespace {
// The room left between the next display list and the lowest queue node (the pass's own, while
// it runs); -1 if the write state doesn't lie in that room (the lists ran into the nodes).
int64_t free_room() {
    const uint32_t state = mem_r32(kWriteState);
    if (!in_ram(state)) return -1;
    const uint32_t cur = mem_r32(state + 8), top = mem_r32(queue_top_address());
    if (!valid(cur) || !valid(top) || top < cur) return -1;
    return (int64_t)(top - cur);
}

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
uint64_t s_bad_segments;  // passes undone because their nodes didn't make segments

// A part of the extra drawing, by its host time, for adaptive draw distance.
struct PassCost {
    uint64_t t0 = second_pass::now_ns();
    ~PassCost() { draw_distance::pass_done(second_pass::now_ns() - t0); }
};
}  // namespace

#ifdef GCN_THREAD_CONTEXT
// Worker threads (second_pass.h, docs/dev/second-pass-threads.md). SFASSAULT_PASS_WORKERS=<n>
// splits a pass's objects, in their order, into n parts of about the same cost (each object's
// host time the last time a pass drew it), and the room into n parts after their room then.
// The guest thread runs the first part and n - 1 threads the others, each as a guest worker
// (gcn-recomp): on its own copy of RAM, which it brings up to date at the start, so the game's
// memory stays as it is while they run and needs no journal. When all are done, the guest thread
// takes their results in order, as the pass would have made them: the room's lists and nodes,
// the segments, the sort-list entries, the writes to redo at the walk, and what each part sent
// down the pipe. A part that cannot be run so, or whose results the pass alone would not have
// made the same (its guard, a hook that refuses a worker, a hardware access), throws all the
// parts away, and the pass runs again on the guest thread alone, from the same memory.
//
// What may still differ from the pass on the guest thread alone: a part's first callback finds
// the GX library's record of the state it set (and other memory the callbacks leave) as the
// game's own pass left it, not as the part before left it; a byte that two parts wrote, the
// second the same as the game's, is redone with the first's; and the room a later pass in the
// frame has is the last part's, with the others' left over unused.
namespace workers {

int wanted() {
    static const int n = [] {
        const char* e = getenv("SFASSAULT_PASS_WORKERS");
        const int v = e ? atoi(e) : 0;
        return v < 0 ? 0 : v > 8 ? 8 : v;
    }();
    return n;
}

thread_local bool t_on;              // this thread runs a part of a pass
thread_local const char* t_refused;  // the first hook that refused to run on it

// What an object cost the last time a pass drew it.
struct Cost {
    uint64_t ns;
    uint32_t bytes;
};
std::unordered_map<uint32_t, Cost> s_costs;
void note(uint32_t object, uint32_t bytes, uint64_t ns) {
    if (s_costs.size() > 8192) s_costs.clear();
    s_costs[object] = {ns, bytes};
}

struct Drawn {
    int index;  // into s_far
    uint32_t bytes;
    uint64_t ns;
    uint32_t cur, top;  // where its lists and its nodes began (for the check below)
};

// Bytes of guest memory.
struct Run {
    uint32_t at;
    std::vector<uint8_t> bytes;
};
using Runs = std::vector<Run>;

// The draw state that outlives an object: what the game last set (it skips setting it again) and
// the GX library's record of the registers (which it changes a field at a time). An object that
// leaves some of it alone draws with what the object before it left, so a part of a split pass
// must start with it. The words after the GX library's record are the game's own, whether there
// is fog (802FA094) among them. SFASSAULT_PASS_CHECK finds what is missing here.
constexpr MemRange kDrawState[] = {{0x802952B8u, 0x80295490u}, {0x802F9AE0u, 0x802FA0A0u}};
constexpr uint32_t kStateWords = (0x80295490u - 0x802952B8u + 0x802FA0A0u - 0x802F9AE0u) / 4;
struct State {
    uint32_t w[kStateWords];  // as in memory, not swapped
};
void take_state(State& s) {  // as this thread sees it
    uint32_t* to = s.w;
    for (const MemRange& r : kDrawState) {
        memcpy(to, mem_ptr(r.low), r.high - r.low);
        to += (r.high - r.low) / 4;
    }
}
void put_state(const State& s) {
    const uint32_t* from = s.w;
    for (const MemRange& r : kDrawState) {
        memcpy(mem_ptr(r.low), from, r.high - r.low);
        from += (r.high - r.low) / 4;
    }
}
uint32_t state_address(uint32_t word) {
    for (const MemRange& r : kDrawState) {
        if (word < (r.high - r.low) / 4) return r.low + word * 4;
        word -= (r.high - r.low) / 4;
    }
    return 0;
}

// What each object left of it the last time a pass drew it, and which words the pass had
// changed by then: a part's start is made of these and, for the others, of what the game's own
// pass leaves this frame.
struct Left {
    State after;
    bool changed[kStateWords];
};
std::unordered_map<uint32_t, Left> s_left_by;
void note_left(uint32_t object, const State& after, const State& start) {
    if (s_left_by.size() > 2048) s_left_by.clear();
    Left& l = s_left_by[object];
    l.after = after;
    for (uint32_t i = 0; i < kStateWords; i++) l.changed[i] = after.w[i] != start.w[i];
}
bool predict(uint32_t object, State& s) {  // s: as the pass starts; becomes as the object leaves it
    const auto it = s_left_by.find(object);
    if (it == s_left_by.end()) return false;
    for (uint32_t i = 0; i < kStateWords; i++)
        if (it->second.changed[i]) s.w[i] = it->second.after.w[i];
    return true;
}

struct Job {
    GuestWorker* w = nullptr;
    int from = 0, to = 0;  // its objects: s_far[from, to)
    WorkerRoom room;
    CPU cpu;
    Queues before;  // the queues before the pass
    MemRange skip[12];
    int nskip = 0;
    Runs seed;  // written to its memory before it starts (the check below)
    bool clear = false;   // its room is cleared first (the check below)
    bool seeded = false;  // it starts with this draw state
    State start;
    // Its results.
    const char* why = nullptr;  // why they can't be used; null if they can
    uint32_t hardware = 0;      // the first hardware access it could not do
    uint32_t cur = 0, top = 0;  // where its lists and its nodes ended
    std::vector<Segment> segs;
    Entry extra[2][4096];
    int extra_count[2] = {};
    std::vector<uint8_t> redo;
    std::vector<Drawn> drawn;
    std::vector<State> left;  // the draw state after each object drawn
};

// A part of the pass, as the loop in sfassault_draw_list_done runs it, on this thread's worker.
void run(Job& j) {
    j.why = nullptr;
    j.hardware = 0;
    j.segs.clear();
    j.redo.clear();
    j.drawn.clear();
    j.left.clear();
    j.extra_count[0] = j.extra_count[1] = 0;
    j.room.most_used = 0;
    j.room.checked = j.room.short_of_room = false;
    guest_worker_enter(j.w);
    t_on = true;
    t_refused = nullptr;
    t_room = &j.room;
    t_entries = {j.extra, j.extra_count};
    if (j.clear) memset(mem_ptr(j.room.lo), 0, j.room.hi - j.room.lo);
    if (j.seeded) put_state(j.start);
    for (const Run& r : j.seed)
        for (uint32_t i = 0; i < r.bytes.size(); i++) mem_w8(r.at + i, r.bytes[i]);
    const uint32_t state = mem_r32(kWriteState);
    const uint32_t top_at = queue_top_address();
    mem_w32(state + 8, j.room.lo);
    mem_w32(top_at, j.room.hi);
    for (int l = 0; l < 2; l++) s_listed[l] = mem_r32(kSortList[l]);
    CPU* p = &j.cpu;
    s_pass2 = true;
    for (int i = j.from; i < j.to && !j.why; i++) {
        const uint32_t object = s_far[i].object;
        const uint32_t callback = mem_r32(object + 44);
        if (!callback || !(mem_r16(object + 6) & 1)) continue;  // as fn_8003CA20 checks
        if (too_big(object)) continue;
        if (!second_pass::room_for_more()) {
            j.why = "its part of the room";
            break;
        }
        // An object with nowhere noted to hang its nodes: the pass alone may undo itself there.
        if (!s_placed[i].set || s_placed[i].at.at != j.before.at) {
            j.why = "an object not placed";
            break;
        }
        s_marks = s_far[i].features;
        p->r[3] = object;
        p->ctr = callback;
        p->lr = 0x8003CA68u;
        Queues before_callback;
        before_callback.take();
        s_entry_flush = s_placed[i].flush;
        const uint32_t outer = sfassault_draw_callback(object);
        const uint32_t cur0 = mem_r32(state + 8), top0 = mem_r32(top_at);
        const uint64_t q0 = second_pass::now_ns();
        call_indirect(p, callback);
        const uint64_t ns = second_pass::now_ns() - q0;
        const uint32_t cur1 = mem_r32(state + 8), top1 = mem_r32(top_at);
        j.drawn.push_back({i, (cur1 >= cur0 ? cur1 - cur0 : 0) + (top0 >= top1 ? top0 - top1 : 0), ns, cur0, top0});
        sfassault_draw_callback_done(outer);
        collect_entries();
        j.left.emplace_back();
        take_state(j.left.back());
        if (!take_segments(before_callback, s_placed[i].at, &j.segs)) j.why = "its nodes not a run";
        else if (free_room() < 0) j.why = "its lists ran into its nodes";
        else if (t_refused) j.why = t_refused;
    }
    s_pass2 = false;
    s_entry_flush = -1;
    collect_entries();
    j.cur = mem_r32(state + 8);
    j.top = mem_r32(top_at);
    if (!j.why && (j.cur < j.room.lo || j.top > j.room.hi || j.cur > j.top)) j.why = "its lists ran into its nodes";
    if (!j.why && j.room.short_of_room) j.why = "its part of the room";
    if (!j.why && t_refused) j.why = t_refused;
    t_room = nullptr;
    t_entries = {s_extra, s_extra_count};
    t_on = false;
    guest_worker_leave(j.w);
    if (!j.why && guest_worker_unsupported(j.w, &j.hardware)) j.why = "a hardware access";
    if (j.why) return;
    RedoTo r{&j.redo};
    memcpy(r.skip, j.skip, sizeof r.skip);
    r.nskip = j.nskip;
    guest_worker_diff(j.w, record_undone, &r);
}

std::vector<Job*> s_jobs;

// What the first k jobs wrote, for the walk: as one pass would have left it. A job knows its
// writes only by what differs from RAM, so a later job's that put a byte back to what it was
// are missing, and an earlier job's value would stay there. So where a later job changed any of
// a run an earlier one wrote, the whole run is taken from the later one's memory. (The draw
// state, all of which each job starts with, is the last job's alone: pass() leaves it out of the
// others'.)
struct Span {
    uint32_t at, len;
};
std::vector<Span> spans(const std::vector<uint8_t>& redo) {
    std::vector<Span> v;
    for (size_t i = 0; i + 8 <= redo.size();) {
        const uint8_t* p = &redo[i];
        const Span s{uint32_t(p[0]) << 24 | p[1] << 16 | p[2] << 8 | p[3], uint32_t(p[4]) << 24 | p[5] << 16 | p[6] << 8 | p[7]};
        v.push_back(s);
        i += 8 + s.len;
    }
    return v;
}
void merge(int k, std::vector<uint8_t>* out) {
    std::vector<Span> earlier;
    std::vector<uint8_t> bytes;
    for (int g = 0; g < k; g++) {
        const Job& j = *s_jobs[g];
        if (out->size() + j.redo.size() > kRedoMax) return;
        out->insert(out->end(), j.redo.begin(), j.redo.end());
        std::vector<Span> own = spans(j.redo);
        std::sort(own.begin(), own.end(), [](const Span& a, const Span& b) { return a.at < b.at; });
        for (const Span& e : earlier) {
            const uint32_t lo = e.at & ~3u, hi = (e.at + e.len + 3) & ~3u;
            const auto it = std::lower_bound(own.begin(), own.end(), lo, [](const Span& s, uint32_t a) { return s.at + s.len <= a; });
            if (it == own.end() || it->at >= hi) continue;
            bytes.resize(e.len);
            guest_worker_read(j.w, e.at, bytes.data(), e.len);
            record_run(out, e.at, bytes.data(), e.len);
        }
        earlier.insert(earlier.end(), own.begin(), own.end());
    }
}

// The threads: each waits for its job of the next pass.
struct Pool {
    std::mutex m;
    std::condition_variable go, done;
    uint64_t generation = 0;
    int busy = 0;
    std::vector<Job*> jobs;  // jobs[0] is the guest thread's; null: no part this pass
};
Pool* s_pool;
bool s_broken;  // no memory for a worker: the pass stays on the guest thread

struct ThreadArg {
    int index;
};
void* thread_main(void* arg) {
    const int index = static_cast<ThreadArg*>(arg)->index;
    delete static_cast<ThreadArg*>(arg);
    uint64_t seen = 0;
    for (;;) {
        Job* j;
        {
            std::unique_lock<std::mutex> lk(s_pool->m);
            s_pool->go.wait(lk, [&] { return s_pool->generation != seen; });
            seen = s_pool->generation;
            j = s_pool->jobs[index];
        }
        if (j) run(*j);
        std::lock_guard<std::mutex> lk(s_pool->m);
        if (--s_pool->busy == 0) s_pool->done.notify_one();
    }
    return nullptr;
}

// The threads and the workers, on first use (never freed: the threads wait until the end).
bool ready(int n) {
    if (s_broken) return false;
    if ((int)s_jobs.size() >= n) return true;
    if (!s_pool) s_pool = new Pool;
    while ((int)s_jobs.size() < n) {
        Job* j = new Job;
        j->w = guest_worker_create();
        if (!j->w) {
            delete j;
            s_broken = true;
            fprintf(stderr, "[second pass] no memory for a worker thread's RAM: the pass stays on the guest thread\n");
            return false;
        }
        const int index = (int)s_jobs.size();
        s_jobs.push_back(j);
        {
            std::lock_guard<std::mutex> lk(s_pool->m);
            s_pool->jobs.push_back(nullptr);
        }
        if (index > 0 && !plat_thread_start(thread_main, new ThreadArg{index}, 64u << 20)) {
            s_broken = true;
            fprintf(stderr, "[second pass] could not start a worker thread: the pass stays on the guest thread\n");
            return false;
        }
    }
    return true;
}

// For the log (SFASSAULT_SECOND_PASS_LOG).
uint64_t s_split, s_rerun;
uint64_t s_starts, s_starts_wrong;           // parts' starts, and those the part before left otherwise
std::map<uint32_t, uint64_t> s_wrong_words;  // the words in which they were
const char* s_last_why;
struct Log {
    Log() {
        if (!getenv_log() || !wanted()) return;
        settings::on_guest_frame([](uint32_t frame) {
            if (frame % 600) return;
            fprintf(stderr, "[pass workers] frame %u: %llu passes split over %d threads, %llu run again on the guest thread (last: %s)\n",
                    frame, (unsigned long long)s_split, wanted(), (unsigned long long)s_rerun, s_last_why ? s_last_why : "-");
            std::vector<std::pair<uint64_t, uint32_t>> words;
            for (const auto& [at, n] : s_wrong_words) words.push_back({n, at});
            std::sort(words.rbegin(), words.rend());
            std::string text;
            char one[40];
            for (size_t i = 0; i < words.size() && i < 24; i++) {
                snprintf(one, sizeof one, " %08X x%llu", words[i].second, (unsigned long long)words[i].first);
                text += one;
            }
            fprintf(stderr, "[pass workers] frame %u: %llu of %llu parts started with a draw state not quite as the part before left it, in %zu words:%s\n",
                    frame, (unsigned long long)s_starts_wrong, (unsigned long long)s_starts, words.size(), text.c_str());
        });
    }
} s_log;

// A job's ranges not to redo; but for the last, the draw state too (merge).
void set_skip(Job& j, const RedoTo& bookkeeping_ranges, bool last) {
    memcpy(j.skip, bookkeeping_ranges.skip, sizeof j.skip);
    j.nskip = bookkeeping_ranges.nskip;
    if (last) return;
    for (const MemRange& r : kDrawState)
        if (j.nskip < 12) j.skip[j.nskip++] = r;
}

uint32_t align32(uint32_t v) { return (v + 31u) & ~31u; }

// Runs the first k jobs at once: the guest thread the first, the threads the others.
void run_jobs(int k) {
    {
        std::lock_guard<std::mutex> lk(s_pool->m);
        for (int g = 0; g < (int)s_pool->jobs.size(); g++) s_pool->jobs[g] = g < k ? s_jobs[g] : nullptr;
        s_pool->busy = (int)s_pool->jobs.size() - 1;
        s_pool->generation++;
    }
    s_pool->go.notify_all();
    run(*s_jobs[0]);
    const uint64_t t0 = second_pass::now_ns();
    std::unique_lock<std::mutex> lk(s_pool->m);
    s_pool->done.wait(lk, [] { return s_pool->busy == 0; });
    draw_distance::pass_waited(second_pass::now_ns() - t0);
}

// SFASSAULT_PASS_CHECK=<n>: every n frames, finds what a split changes. The pass runs whole on
// one worker, then in two parts at every place it can be split, each part at the addresses the
// whole pass used, so that all they write must be the same. What is not is printed, with the
// object whose lists it is in, or the address it was left at. Nothing of it is drawn. Needs
// SFASSAULT_PASS_WORKERS=2 or more; slow (every checked pass runs once for each of its objects).
// Each split is tried five times: as the pass is split; with all the first part left in RAM given
// to the second (nothing may differ then); with what it left in the game's static data; and with
// the draw state it left (kDrawState); and with that as predicted, which is what the pass does. The first of these that differs in nothing says what the
// second part needs.
namespace check {
int env(const char* name) {
    const char* e = getenv(name);
    return e ? atoi(e) : 0;
}
int every() {
    static const int n = env("SFASSAULT_PASS_CHECK");
    return n;
}
struct Tally {
    uint64_t count = 0;
    uint32_t whole = 0, split = 0, before = 0, frame = 0;
};
void add_run(uint32_t addr, const uint8_t* now, uint32_t len, void* user) {
    static_cast<Runs*>(user)->push_back({addr, std::vector<uint8_t>(now, now + len)});
}
uint32_t phys(uint32_t a) { return a & 0x01FFFFFF; }
void overlay(std::vector<uint8_t>& image, const Runs& runs) {
    for (const Run& r : runs) memcpy(&image[phys(r.at)], r.bytes.data(), r.bytes.size());
}
void revert(std::vector<uint8_t>& image, const Runs& runs) {
    for (const Run& r : runs) memcpy(&image[phys(r.at)], g_mem + phys(r.at), r.bytes.size());
}
uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
bool draw_state(uint32_t a) {
    for (const MemRange& r : kDrawState)
        if (a >= r.low && a < r.high) return true;
    return false;
}

enum Seed { kNone, kAll, kStatic, kDraw, kPredicted, kSeeds };
constexpr const char* kSeedName[kSeeds] = {"as split", "seeded with all", "seeded with static data", "seeded with the draw state",
                                         "seeded as predicted"};
uint64_t s_splits, s_differ[kSeeds], s_differ_lists[kSeeds];
constexpr uint32_t kStaticEnd = 0x8038C000u;
using Key = std::array<uint32_t, 4>;  // object, the whole pass's word, the split's, the word before it
std::map<uint32_t, Tally> s_left[kSeeds];  // by address: words left differing in RAM
std::map<Key, Tally> s_in[kSeeds];         // words differing in an object's lists

bool in_sort_list(uint32_t a) {  // their entries are collected part by part (collect_entries)
    for (uint32_t l : kSortList) {
        const uint32_t at = mem_r32(l + 28);
        if (a >= at && a < at + 0x8000u) return true;
        if (a >= l && a < l + 0x40u) return true;
    }
    return false;
}

// jobs[0] is set up for the whole pass.
void pass(uint32_t frame) {
    const auto whole_job = std::make_unique<Job>(*s_jobs[0]);
    const uint32_t lo = whole_job->room.lo, hi = whole_job->room.hi;
    Job &a = *s_jobs[0], &b = *s_jobs[1];
    guest_workers_prepare();
    a.clear = true;
    a.seeded = false;
    run(a);
    if (a.why) {
        fprintf(stderr, "[pass check] frame %u: the whole pass failed: %s\n", frame, a.why);
        return;
    }
    const std::vector<Drawn> drawn = a.drawn;
    const uint32_t end_cur = a.cur, end_top = a.top;
    const std::vector<uint8_t> pipe = guest_worker_pipe(a.w);
    Runs whole;
    guest_worker_diff(a.w, add_run, &whole);
    std::vector<Entry> whole_entries[2];
    for (int l = 0; l < 2; l++) whole_entries[l].assign(a.extra[l], a.extra[l] + a.extra_count[l]);
    const std::vector<Segment> whole_segs = a.segs;
    // The pass's room is above RAM, free from lo to hi, and the parts' results go there anyway.
    guest_worker_copy_out(a.w, lo, end_cur - lo);
    guest_worker_copy_out(a.w, end_top, hi - end_top);
    const std::vector<uint8_t> room(g_mem + phys(lo), g_mem + phys(hi));
    static std::vector<uint8_t> iw, is;
    iw.assign(g_mem, g_mem + 0x01800000);
    is = iw;
    overlay(iw, whole);
    int needs_shown = 0, entries_shown = 0;
    for (int seed = 0; seed < kSeeds; seed++)
    for (size_t d = 1; d < drawn.size(); d++) {
        const Drawn& at = drawn[d];
        a.from = whole_job->from;
        a.to = at.index;
        a.room = whole_job->room;
        b.from = at.index;
        b.to = whole_job->to;
        b.room = whole_job->room;
        b.room.lo = at.cur;
        b.room.hi = at.top;
        a.cpu = b.cpu = whole_job->cpu;
        b.before = whole_job->before;
        b.clear = true;
        b.seeded = seed == kPredicted;
        if (b.seeded) {
            take_state(b.start);
            predict(s_far[drawn[d - 1].index].object, b.start);
        }
        memcpy(a.skip, whole_job->skip, sizeof a.skip);
        memcpy(b.skip, whole_job->skip, sizeof b.skip);
        a.nskip = b.nskip = whole_job->nskip;
        if (seed != kNone)  // as pass() has it
            for (const MemRange& r : kDrawState)
                if (a.nskip < 12) a.skip[a.nskip++] = r;
        Runs ra, rb;
        guest_workers_prepare();
        if (seed && seed != kPredicted) {
            run(a);
            guest_worker_diff(a.w, add_run, &ra);
            for (const Run& r : ra)
                for (uint32_t i = 0; i < r.bytes.size(); i++)
                    if (seed == kAll || (seed == kStatic && r.at + i < kStaticEnd) || (seed == kDraw && draw_state(r.at + i))) b.seed.push_back({r.at + i, {r.bytes[i]}});
            run(b);
            b.seed.clear();
        } else {
            run_jobs(2);
            guest_worker_diff(a.w, add_run, &ra);
        }
        guest_worker_diff(b.w, add_run, &rb);
        if (seed == kNone) s_splits++;
        if (a.why || b.why) {
            fprintf(stderr, "[pass check] frame %u, split at %d of %d (%08X): failed: %s\n", frame, (int)d,
                    (int)drawn.size(), s_far[at.index].object, a.why ? a.why : b.why);
            continue;
        }
        std::vector<uint8_t> redo;
        merge(2, &redo);
        for (size_t i = 0; i + 8 <= redo.size();) {
            const uint32_t at = be32(&redo[i]), len = be32(&redo[i + 4]);
            memcpy(&is[phys(at)], &redo[i + 8], len);
            i += 8 + len;
        }
        bool any = false, lists = false;
        for (const Runs* rs : {&whole, &ra, &rb})
            for (const Run& r : *rs)
                for (uint32_t w = r.at & ~3u; w < r.at + r.bytes.size(); w += 4) {
                    const uint32_t p = phys(w);
                    if (!memcmp(&iw[p], &is[p], 4)) continue;
                    // Nor the stack below the pass's frame, which nothing reads again.
                    const uint32_t sp = whole_job->cpu.r[1];
                    bool skip = (w < sp && w >= sp - 0x8000u) || in_sort_list(w);
                    for (int n = 0; n < b.nskip; n++) skip |= w >= b.skip[n].low && w < b.skip[n].high;
                    if (!skip) {
                        Tally& t = s_left[seed][w];
                        if (!t.count++) t = {1, be32(&iw[p]), be32(&is[p]), be32(g_mem + p), frame};
                        any |= w >= kStaticEnd;
                    }
                    memcpy(&is[p], &iw[p], 4);  // counted once a split
                }
        for (const Runs* rs : {&whole, &ra, &rb}) revert(is, *rs);
        // The lists and the nodes. The first part's are the whole pass's own up to the split.
        guest_worker_copy_out(b.w, at.cur, b.cur - at.cur);
        guest_worker_copy_out(b.w, b.top, at.top - b.top);
        if (b.cur != end_cur || b.top != end_top) {
            s_in[seed][Key{0, end_cur - at.cur, b.cur - at.cur, 0}].count++;
            lists = true;
        }
        const uint8_t* now = g_mem + phys(lo);
        size_t in = d;
        for (uint32_t o = at.cur - lo; o + 4 <= end_cur - lo; o += 4) {
            while (in + 1 < drawn.size() && drawn[in + 1].cur <= lo + o) in++;
            if (!memcmp(&room[o], now + o, 4)) continue;
            s_in[seed][Key{s_far[drawn[in].index].object, be32(&room[o]), be32(now + o), o >= 4 ? be32(&room[o - 4]) : 0}].count++;
            lists = true;
        }
        if (memcmp(&room[end_top - lo], now + (end_top - lo), at.top - end_top)) {
            s_in[seed][Key{1, 0, 0, 0}].count++;
            lists = true;
        }
        // Back to the whole pass's, for the next split.
        memcpy(g_mem + phys(lo), room.data(), end_cur - lo);
        memcpy(g_mem + phys(end_top), &room[end_top - lo], hi - end_top);
        // The sort lists' entries and the runs of queue nodes.
        for (int l = 0; l < 2; l++) {
            std::vector<Entry> e(a.extra[l], a.extra[l] + a.extra_count[l]);
            e.insert(e.end(), b.extra[l], b.extra[l] + b.extra_count[l]);
            size_t n = 0;
            while (n < e.size() && n < whole_entries[l].size() && !memcmp(&e[n], &whole_entries[l][n], sizeof(Entry))) n++;
            if (n == e.size() && n == whole_entries[l].size()) continue;
            lists = true;
            s_in[seed][Key{3u + l, (uint32_t)whole_entries[l].size(), (uint32_t)e.size(), (uint32_t)n}].count++;
            if (n < e.size() && n < whole_entries[l].size() && entries_shown++ < 12)
                fprintf(stderr, "[pass check] %u %s split %d list %d entry %zu of %zu/%zu: whole %08X %08X %d, split %08X %08X %d\n",
                        frame, kSeedName[seed], (int)d, l, n, whole_entries[l].size(), e.size(), whole_entries[l][n].key,
                        whole_entries[l][n].packet, whole_entries[l][n].flush, e[n].key, e[n].packet, e[n].flush);
        }
        std::vector<Segment> segs = a.segs;
        segs.insert(segs.end(), b.segs.begin(), b.segs.end());
        size_t n = 0;
        while (n < segs.size() && n < whole_segs.size() && !memcmp(&segs[n], &whole_segs[n], sizeof(Segment))) n++;
        if (n < segs.size() || n < whole_segs.size()) {
            lists = true;
            s_in[seed][Key{5u, (uint32_t)whole_segs.size(), (uint32_t)segs.size(), (uint32_t)n}].count++;
            if (n < segs.size() && n < whole_segs.size() && entries_shown++ < 12) {
                const uint32_t* x = reinterpret_cast<const uint32_t*>(&whole_segs[n]);
                const uint32_t* y = reinterpret_cast<const uint32_t*>(&segs[n]);
                fprintf(stderr, "[pass check] %u %s split %d segment %zu: whole %08X %08X %08X %08X %u, split %08X %08X %08X %08X %u\n",
                        frame, kSeedName[seed], (int)d, n, x[0], x[1], x[2], x[3], x[4], y[0], y[1], y[2], y[3], y[4]);
            }
        }
        std::vector<uint8_t> both = guest_worker_pipe(a.w);
        both.insert(both.end(), guest_worker_pipe(b.w).begin(), guest_worker_pipe(b.w).end());
        if (both != pipe) {
            s_in[seed][Key{2, (uint32_t)pipe.size(), (uint32_t)both.size(), 0}].count++;
            lists = true;
        }
        // Which words of static data it is that this split needs, if the draw state is not enough:
        // they are given to the second part, and group after group left out while it stays right.
        if (seed == kDraw && lists && needs_shown < 3) {
            needs_shown++;
            Runs give;
            for (const Run& r : ra)
                for (uint32_t w = r.at & ~3u; w < r.at + r.bytes.size() && w < kStaticEnd; w += 4) {
                    if (!give.empty() && give.back().at == w) continue;
                    give.push_back({w, std::vector<uint8_t>(4)});
                    guest_worker_read(a.w, w, give.back().bytes.data(), 4);
                }
            const auto right = [&](const Runs& with) {
                b.seed = with;
                run(b);
                b.seed.clear();
                if (b.why || b.cur != end_cur || b.top != end_top) return false;
                std::vector<uint8_t> list(end_cur - at.cur);
                guest_worker_read(b.w, at.cur, list.data(), (uint32_t)list.size());
                return !memcmp(list.data(), &room[at.cur - lo], list.size());
            };
            std::string needs = right(give) ? "" : " (not enough)";
            for (size_t group = needs.empty() ? give.size() / 2 : 0; group; group /= 2)
                for (size_t from = 0; from < give.size();) {
                    Runs less(give.begin(), give.begin() + from);
                    less.insert(less.end(), give.begin() + std::min(from + group, give.size()), give.end());
                    if (right(less)) give = std::move(less);
                    else from += group;
                }
            for (size_t i = 0; i < give.size() && i < 12; i++) {
                char one[32];
                snprintf(one, sizeof one, " %08X=%08X", give[i].at, be32(give[i].bytes.data()));
                needs += one;
            }
            fprintf(stderr, "[pass check] frame %u, split at %d: needs %zu words of static data:%s\n", frame, (int)d, give.size(), needs.c_str());
        }
        s_differ[seed] += any;
        s_differ_lists[seed] += lists;
    }
    fprintf(stderr, "[pass check] frame %u: %d objects; %llu splits so far, GXData %08X\n", frame, (int)drawn.size(),
            (unsigned long long)s_splits, mem_r32(0x8038AA48u));
    std::string text;  // stderr is slow a line at a time
    char line[200];
    for (int seed = 0; seed < kSeeds; seed++) {
        snprintf(line, sizeof line, "[pass check] %u %s: splits so far that differ in the heap %llu, in the lists %llu\n", frame,
                 kSeedName[seed], (unsigned long long)s_differ[seed], (unsigned long long)s_differ_lists[seed]);
        text += line;
        int n = 0;
        for (const auto& [at, t] : s_left[seed]) {
            if (n++ >= 400) break;
            snprintf(line, sizeof line, "[pass check left] %u %d %08X x%llu whole %08X split %08X before %08X\n", frame, seed, at,
                     (unsigned long long)t.count, t.whole, t.split, t.before);
            text += line;
        }
        n = 0;
        for (const auto& [k, t] : s_in[seed]) {
            if (n++ >= 200) break;
            snprintf(line, sizeof line, "[pass check list] %u %d %08X x%llu whole %08X split %08X after %08X\n", frame, seed, k[0],
                     (unsigned long long)t.count, k[1], k[2], k[3]);
            text += line;
        }
        s_left[seed].clear();
        s_in[seed].clear();
    }
    fwrite(text.data(), 1, text.size(), stderr);
}
}  // namespace check

// The pass (from sfassault_draw_list_done, with its objects s_far[first, s_far_count), the queues
// before it and the ranges of the game's bookkeeping), split over the threads. False if it was
// not, or its results can't be used: the pass then runs on the guest thread alone.
bool pass(CPU* c, int first, int half, const Queues& before, const RedoTo& bookkeeping_ranges) {
    const int want = wanted();
    if (!want || s_trace.on() || s_diff.on() || study::on()) return false;
    const int n = s_far_count - first;
    const int k = std::min(want, n);
    if (k < 1 || !ready(k)) return false;
    // Each object's cost, as last drawn; one not drawn lately costs the mean.
    std::vector<uint64_t> ns(n);
    std::vector<uint32_t> bytes(n);
    uint64_t known_ns = 0, known_bytes = 0;
    int known = 0;
    for (int i = 0; i < n; i++) {
        const auto it = s_costs.find(s_far[first + i].object);
        if (it == s_costs.end()) continue;
        ns[i] = it->second.ns + 1;
        bytes[i] = it->second.bytes;
        known_ns += ns[i];
        known_bytes += bytes[i];
        known++;
    }
    const uint64_t mean_ns = known ? known_ns / known : 100000;
    const uint32_t mean_bytes = known ? (uint32_t)(known_bytes / known) : 0x8000u;
    uint64_t total = 0;
    for (int i = 0; i < n; i++) {
        if (!ns[i]) {
            ns[i] = mean_ns;
            bytes[i] = mean_bytes;
        }
        total += ns[i];
    }
    State start;
    take_state(start);
    // The parts, in order, each about a k-th of the cost; then their parts of the room. Each but
    // the last gets what its objects took last time and a margin; the last gets the rest.
    const uint32_t lo = s_arena_cur[half], hi = s_arena_top[half];
    const uint32_t room = hi - lo;
    int from = first;
    uint64_t acc = 0;
    uint32_t at = lo;
    for (int g = 0; g < k; g++) {
        Job& j = *s_jobs[g];
        j.from = from;
        uint64_t part_bytes = 0;
        const int left_parts = k - g - 1;
        while (from < s_far_count - left_parts) {
            acc += ns[from - first];
            part_bytes += bytes[from - first];
            from++;
            if (g < k - 1 && acc * k >= total * (uint64_t)(g + 1)) break;
        }
        if (g == k - 1) from = s_far_count;
        j.to = from;
        j.room.lo = at;
        if (g == k - 1) {
            j.room.hi = hi;
        } else {
            const uint64_t want_bytes = part_bytes + part_bytes / 4 + 0x10000u;
            if (want_bytes + (at - lo) + kKeepFreeBytes > room) return false;  // little room: the pass alone
            at = align32(at + (uint32_t)want_bytes);
            j.room.hi = at;
        }
        j.cpu = *c;
        j.before = before;
        set_skip(j, bookkeeping_ranges, g == k - 1);
        // The draw state it starts with: as the object before it is expected to leave it.
        j.seeded = g > 0;
        j.start = start;
        if (g > 0) predict(s_far[j.from - 1].object, j.start);
    }
    if (s_jobs[k - 1]->room.hi <= s_jobs[k - 1]->room.lo + kKeepFreeBytes) return false;
    // Run them.
    clock_uncounted_begin();  // time stands still for every part, as for the pass alone
    if (check::every() > 0 && want > 1 && s_trace_frame % check::every() == 0 && ready(2)) {
        std::vector<Job> set;
        for (Job* job : s_jobs) set.push_back(*job);
        Job& j = *s_jobs[0];
        j.from = first;
        j.to = s_far_count;
        j.room.lo = lo;
        j.room.hi = hi;
        set_skip(j, bookkeeping_ranges, true);
        check::pass(s_trace_frame);
        for (size_t g = 0; g < set.size(); g++) *s_jobs[g] = set[g];
    }
    guest_workers_prepare();
    run_jobs(k);
    // Usable only if the pass alone would have made the same: no part failed, its guard would
    // have let every check through, and it would not have undone itself for want of room.
    const char* why = nullptr;
    int64_t prefix = 0;
    for (int g = 0; g < k && !why; g++) {
        const Job& j = *s_jobs[g];
        if (j.why) {
            why = j.why;
            break;
        }
        if (j.room.checked && (int64_t)room - prefix - (int64_t)j.room.most_used <= (int64_t)kKeepFreeBytes) why = "the guard";
        prefix += (int64_t)(j.cur - j.room.lo) + (int64_t)(j.room.hi - j.top);
        if ((int64_t)room - prefix < (int64_t)kHardFreeBytes) why = "a callback that took too much room";
    }
    if (why) {
        clock_uncounted_end();
        s_rerun++;
        s_last_why = why;
        return false;
    }
    for (int g = 1; g < k; g++) {
        if (s_jobs[g - 1]->left.empty()) continue;
        const State &is = s_jobs[g]->start, &was = s_jobs[g - 1]->left.back();
        s_starts++;
        bool wrong = false;
        for (uint32_t i = 0; i < kStateWords; i++)
            if (is.w[i] != was.w[i]) {
                wrong = true;
                if (second_pass::logging()) s_wrong_words[state_address(i)]++;
            }
        s_starts_wrong += wrong;
    }
    // Their results, in order.
    for (int g = 0; g < k; g++) {
        const Job& j = *s_jobs[g];
        guest_worker_copy_out(j.w, j.room.lo, j.cur - j.room.lo);
        guest_worker_copy_out(j.w, j.top, j.room.hi - j.top);
    }
    for (int g = 0; g < k; g++)
        for (const Segment& sg : s_jobs[g]->segs) add_segment(sg, half);
    for (int g = 0; g < k; g++)
        for (int l = 0; l < 2; l++)
            for (int e = 0; e < s_jobs[g]->extra_count[l] && s_extra_count[l] < 4096; e++)
                s_extra[l][s_extra_count[l]++] = s_jobs[g]->extra[l][e];
    std::vector<uint8_t>& redo = s_redo[half];
    merge(k, &redo);
    // What the parts sent down the pipe, as the pass alone sends it: under a journal, for what
    // the GPU or the FIFO writes to the game's memory meanwhile.
    {
        RedoTo pipe_redo{&redo};
        memcpy(pipe_redo.skip, bookkeeping_ranges.skip, sizeof pipe_redo.skip);
        pipe_redo.nskip = bookkeeping_ranges.nskip;
        const uint32_t fill = g_gp_len;
        mem_journal_begin(nullptr, 0);
        const bool diverted = gp_divert_begin();
        for (int g = 0; g < k; g++)
            for (uint8_t b : guest_worker_pipe(s_jobs[g]->w)) gp_write8(b);
        if (diverted) gp_divert_end();
        else pipe_restore(fill);
        s_journal_pages += mem_journal_pages();
        mem_journal_end_undone(record_undone, &pipe_redo);
    }
    const Job& last = *s_jobs[k - 1];
    s_arena_cur[half] = last.cur;
    s_arena_top[half] = last.top;
    clock_uncounted_end();
    // Each object's cost, for adaptive draw distance and the next split.
    s_pass2 = true;
    for (int g = 0; g < k; g++)
        for (size_t n = 0; n < s_jobs[g]->drawn.size(); n++) {
            const Drawn& d = s_jobs[g]->drawn[n];
            note_left(s_far[d.index].object, s_jobs[g]->left[n], start);
            s_marks = s_far[d.index].features;
            draw_distance::drawn_in_pass(s_far[d.index].object, d.bytes, d.ns);
            note(s_far[d.index].object, d.bytes, d.ns);
            s_regions++;
        }
    s_pass2 = false;
    s_marks = 0;
    s_split++;
    return true;
}

}  // namespace workers
#endif

extern "C" void sfassault_draw_list_done(CPU* c) {
    trace_point('X');
    if (s_pass2) return;
    int first = s_far_count;
    while (first > 0 && s_far[first - 1].depth == s_depth) first--;
    s_depth--;
    if (first == s_far_count) return;
    const int half = mem_r32(kHalfIndex) & 1;
    const uint32_t state = mem_r32(kWriteState);
    const uint32_t top_at = queue_top_address();
    if (!in_ram(state) || !arena_ready(half)) {
        s_far_count = first;
        return;
    }
    if (study::on()) study::at_pass_start();
    struct StudyEnd {  // after the pass, for the study (above)
        uint64_t t0 = study::on() ? second_pass::now_ns() : 0;
        ~StudyEnd() {
            if (t0) study::at_pass_end(second_pass::now_ns() - t0);
        }
    } study_end;
    s_extra_half = half;
    second_pass::Timed timed_pass(second_pass::kTimePass);
    PassCost pass_cost;
    // The second pass, on a copy of the CPU as fn_8003CA20 leaves it, its frame still there.
    s_pass2_cpu = *c;
    CPU* p = &s_pass2_cpu;
    const bool diff = s_diff.on();
    if (diff) s_diff.take();
    Queues before;
    before.take();
    RedoTo redo{&s_redo[half]};
    redo.nskip = bookkeeping(redo.skip, before);
    if (s_extra_frame != s_trace_frame) s_extra_count[0] = s_extra_count[1] = 0;
    s_extra_frame = s_trace_frame;
#ifdef GCN_THREAD_CONTEXT
    gx::wait_draw_sync();  // as below
    if (workers::pass(c, first, half, before, redo)) {  // split over worker threads (below)
        s_far_count = first;
        return;
    }
#endif
    for (int l = 0; l < 2; l++) s_listed[l] = mem_r32(kSortList[l]);
    const int extra_before[2] = {s_extra_count[0], s_extra_count[1]};
    bool undo = false, too_much = false, bad_run = false;
    std::vector<Segment> segs;  // the pass's runs of nodes, kept if it is not undone
    const uint32_t fill = g_gp_len;
    const uint32_t wptr_before = pi_fifo_wptr();
    // The pass writes the game's memory for a while. The front end has read the last frame's by
    // now, nearly always (src/draw_sync.cpp).
    gx::wait_draw_sync();
    {
        second_pass::Timed t(second_pass::kTimeJournalBegin);
        mem_journal_begin(nullptr, 0);
    }
    clock_uncounted_begin();
    const bool diverted = gp_divert_begin();
    // The pass's own room in place of the game's.
    mem_w32(state + 8, s_arena_cur[half]);
    mem_w32(top_at, s_arena_top[half]);
    s_pass2 = true;
    const uint64_t callbacks_t0 = second_pass::timing() ? second_pass::now_ns() : 0;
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
        Queues before_callback;
        before_callback.take();
        const bool placed = s_placed[i].set && s_placed[i].at.at == before.at;
        s_entry_flush = placed ? s_placed[i].flush : -1;
        const uint32_t outer = sfassault_draw_callback(object);
        if (s_trace.on()) {
            fprintf(s_trace.f, "P %08X %08X cur %08X top %08X%c", object, callback, mem_r32(state + 8),
                    mem_r32(top_at), '\n');
            fflush(s_trace.f);
        }
        const uint32_t cur0 = mem_r32(state + 8), top0 = mem_r32(top_at);
        const uint64_t q0 = second_pass::now_ns();
        call_indirect(p, callback);
        {  // the callback's host time and the room it took, for adaptive draw distance
            const uint64_t ns = second_pass::now_ns() - q0;
            const uint32_t cur1 = mem_r32(state + 8), top1 = mem_r32(top_at);
            const uint32_t bytes = (cur1 >= cur0 ? cur1 - cur0 : 0) + (top0 >= top1 ? top0 - top1 : 0);
            draw_distance::drawn_in_pass(object, bytes, ns);
#ifdef GCN_THREAD_CONTEXT
            if (workers::wanted()) workers::note(object, bytes, ns);
#endif
            if (s_trace.on())
                fprintf(s_trace.f, "Q %08X %08X %llu ns %u bytes%c", object, callback, (unsigned long long)ns, bytes,
                        '\n');
        }
        sfassault_draw_callback_done(outer);
        s_regions++;
        collect_entries();
        if (!take_segments(before_callback, placed ? s_placed[i].at : before, &segs)) {
            undo = bad_run = true;
            break;
        }
        const int64_t left = free_room();
        if (left < 0 || left < (int64_t)kHardFreeBytes) {
            undo = too_much = true;
            add_too_big(object);
            break;
        }
    }
    s_pass2 = false;
    s_entry_flush = -1;
    if (callbacks_t0) second_pass::time_add(second_pass::kTimeCallbacks, second_pass::now_ns() - callbacks_t0);
    if (s_trace.on()) fprintf(s_trace.f, "G %u %u %08X %08X %d%c", fill, g_gp_len, wptr_before, pi_fifo_wptr(), diverted ? 1 : 0, '\n');
    if (diverted) gp_divert_end();
    else pipe_restore(fill);
    collect_entries();  // the rest of the pass's entries, for the second flush
    const uint32_t cur_after = mem_r32(state + 8), top_after = mem_r32(top_at);
    if (!undo && (!in_arena(cur_after) || !in_arena(top_after) || cur_after > top_after)) undo = true;
    if (bad_run) {
        if (s_bad_segments++ < 4)
            fprintf(stderr, "[second pass] frame %u: a pass's queue nodes are not a run in its room; it is undone\n", s_trace_frame);
    }
    if (undo) {
        // Drop the pass's entries, and keep nothing of its writes for the walk: the frame draws
        // no more than the game's own. Its room is left as it was before it.
        s_extra_count[0] = extra_before[0];
        s_extra_count[1] = extra_before[1];
        clock_uncounted_end();
        s_journal_pages += mem_journal_pages();
        {
            second_pass::Timed t(second_pass::kTimeJournalEnd);
            mem_journal_end();
        }
        s_far_count = first;
        s_undone_passes++;
        if (s_trace.on()) fprintf(s_trace.f, "U %d%c", too_much ? 1 : 0, '\n');
        return;
    }
    for (const Segment& sg : segs) add_segment(sg, half);
    s_arena_cur[half] = cur_after;
    s_arena_top[half] = top_after;
    clock_uncounted_end();
    s_journal_pages += mem_journal_pages();
    if (diff) {  // everything the pass wrote, before the journal puts it back
        fprintf(stderr, "[draw diff] room %08X-%08X%c", cur_after, top_after, '\n');
        s_diff.report(s_far + first, s_far_count - first);
    }
    {
        second_pass::Timed t(second_pass::kTimeJournalEnd);
        mem_journal_end_undone(record_undone, &redo);
    }
    s_far_count = first;
    if (s_trace.on())
        fprintf(s_trace.f, "T %d room %08X %08X state %08X cur %08X top %08X%c", half, cur_after, top_after, state,
                mem_r32(state + 8), mem_r32(top_at), '\n');
}

// fn_801751BC's walk of the queues: whether a node is one the second pass added (it lies in its
// room), the walk's start and the end of the walk.
bool extra_node(uint32_t node) { return in_arena(node); }

static void second_flush(CPU* c, int half);

// At the walk's start (8017522C): the half's segments spliced into the queues. With
// SFASSAULT_FLUSH2_AT_WALK, the second flush runs first.
extern "C" void sfassault_walk_begin(CPU* c) {
    const int half = mem_r32(kHalfIndex) & 1;
    if (study::on()) {
        if (study::s_to_walk && half != s_extra_half) study::s_half_mismatch++;
        study::at_walk();
    }
    if (flush2_at_walk() && (s_extra_count[0] || s_extra_count[1])) second_flush(c, s_extra_half);
    s_spliced.clear();
    const uint32_t queues = mem_r32(kQueueTable + 32);
    for (const Segment& s : s_segs[half]) {
        if (s.queues != queues) {
            s_splice_misses++;
            continue;
        }
        const uint32_t at = s.anchor ? s.anchor + 4 : s.queues + s.q * 8;
        const uint32_t old = mem_r32(at);
        mem_w32(s.last + 4, old);
        mem_w32(at, s.first);
        s_spliced.push_back({at, old, s.first});
    }
}
// The links put back, in the reverse order.
void unsplice() {
    for (size_t i = s_spliced.size(); i-- > 0;) {
        const Spliced& s = s_spliced[i];
        if (mem_r32(s.at) == s.now) mem_w32(s.at, s.old);
        else s_splice_misses++;
    }
    s_spliced.clear();
}

// The walk's loop: a node about to run, the back-edge to the next (whether to leave it
// uncounted), and the end of a queue.
extern "C" void sfassault_walk_node(uint32_t node) {
    if (s_trace.on())
        fprintf(s_trace.f, "N %08X %d %d %llu %u%c", node, mem_r32(kHalfIndex) & 1, extra_node(node) ? 1 : 0,
                (unsigned long long)g_vcount, g_gp_len, '\n');
    if (extra_node(node)) {
        walk_enter(mem_r32(kHalfIndex) & 1);
        swap_in_list(s_walk_half, node);
    } else {
        walk_leave();
    }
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
// what the flush links in the pass would be put back by its journal. So in the pass the flush
// links nothing; its entries are kept aside like the rest, for the second flush. A reset in the
// pass keeps its entries first.
extern "C" int sfassault_flush_enter() {
    if (!s_pass2) {
        if (!s_flush2) s_flush_start = queue1_tail(mem_r32(kQueueTable + 32));
        return 0;
    }
    collect_entries();
    return 1;
}
extern "C" void sfassault_lists_reset() {
    if (!s_pass2) return;
    collect_entries();
    s_listed[0] = s_listed[1] = 0;
}

// fn_80176C74's exit: link the second pass's entries. Their packets lie in the pass's room; what
// the flush links them into the queues with is kept as segments (above) and put back, like
// everything else it writes to the game's memory.
extern "C" void sfassault_flush_done(CPU* c) {
    if (s_trace.on())
        fprintf(s_trace.f, "C %d %d %d %u %u\n", s_pass2 ? 1 : 0, s_flush2 ? 1 : 0, s_extra_count[0] + s_extra_count[1],
                mem_r32(kSortList[0]), mem_r32(kSortList[1]));
    if (s_flush2) return;
    {  // the game's own flush, for placing the pass's packets among its own
        if (s_flushes_frame != s_trace_frame) {
            s_flushes_frame = s_trace_frame;
            s_flush_count = 0;
        }
        if (s_flush_count == s_flushes.size()) s_flushes.emplace_back();
        FlushRecord& r = s_flushes[s_flush_count++];
        r.queues = mem_r32(kQueueTable + 32);
        r.start = s_flush_start;
        r.end = queue1_tail(r.queues);
        r.before_list1 = ~0u;
        for (int l = 0; l < 2; l++) {
            r.list[l].clear();
            const uint32_t base = mem_r32(kSortList[l] + 28), count = mem_r32(kSortList[l]);
            if (in_ram(base) && count < 0x10000)
                for (uint32_t i = 0; i < count; i++) r.list[l].push_back({mem_r32(base + i * 8), mem_r32(base + i * 8 + 4), 0});
        }
    }
    if (study::on()) study::at_flush();
    if (s_extra_frame != s_trace_frame || (s_extra_count[0] == 0 && s_extra_count[1] == 0)) return;
    if (flush2_at_walk()) return;  // at the walk's start instead (sfassault_walk_begin)
    second_flush(c, mem_r32(kHalfIndex) & 1);
}

// The second flush: the pass's entries linked by the game's flush, run again on them alone,
// uncounted, under a journal; the links become segments of `half`.
static void second_flush(CPU* c, int half) {
    second_pass::Timed timed_flush(second_pass::kTimeFlush2);
    PassCost pass_cost;
    Queues before;
    before.take();
    s_pass2_cpu = *c;
    CPU* p = &s_pass2_cpu;
    const uint32_t fill = g_gp_len;
    mem_journal_begin(nullptr, 0);
    clock_uncounted_begin();
    const bool diverted = gp_divert_begin();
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
    if (diverted) gp_divert_end();
    else if (g_gp_len != fill) pipe_restore(fill);
    // The packets, as sorted and linked: each run that sorts to the same place among the game's
    // packets is a segment hung there (FlushRecord, above).
    std::vector<Segment> segs;
    bool ok = in_ram(before.at) && mem_r32(kQueueTable + 32) == before.at;
    const uint32_t fallback = before.head[kSortedQueue] ? before.tail[kSortedQueue] : 0u;  // where the flush linked them
    for (int l = 0; l < 2 && ok; l++) {
        const uint32_t base = mem_r32(kSortList[l] + 28), count = mem_r32(kSortList[l]);
        // The entries by packet, the first of equal ones first: the Corneria city at 8x has about
        // 2,300 a frame, and a search through them all for each took 1 ms (issue #195).
        static std::vector<std::pair<uint32_t, int>> by_packet;  // the packet, its index in s_extra
        by_packet.clear();
        for (int k = 0; k < s_extra_count[l]; k++) by_packet.push_back({s_extra[l][k].packet, k});
        std::sort(by_packet.begin(), by_packet.end());
        for (uint32_t j = 0; j < count && ok; j++) {
            const uint32_t key = mem_r32(base + j * 8), packet = mem_r32(base + j * 8 + 4);
            int f = -1;
            const auto found = std::lower_bound(by_packet.begin(), by_packet.end(), std::make_pair(packet, 0));
            if (found != by_packet.end() && found->first == packet) f = s_extra[l][found->second].flush;
            uint32_t anchor = ~0u;
            if (f >= 0 && (size_t)f < s_flush_count && s_flushes[f].queues == before.at) anchor = sorted_anchor(f, l, key);
            if (anchor == ~0u) anchor = fallback;
            const uint32_t first = mem_r32(packet);
            if (!in_arena(packet) || !in_arena(first) || (anchor && !in_ram(anchor))) {
                ok = false;
                break;
            }
            if (!segs.empty() && segs.back().anchor == anchor) {
                mem_w32(segs.back().last + 4, first);
                segs.back().last = packet + 4;
            } else {
                segs.push_back({before.at, anchor, first, packet + 4, kSortedQueue});
            }
        }
    }
    if (ok)
        for (const Segment& sg : segs) add_segment(sg, half);
    else if (s_bad_segments++ < 4)
        fprintf(stderr, "[second pass] frame %u: the second flush's packets are not a run in the room; left out\n", s_trace_frame);
    clock_uncounted_end();
    s_journal_pages += mem_journal_pages();
    mem_journal_end();
    s_extra_count[0] = s_extra_count[1] = 0;
}

namespace {
// A half's segments, room and kept writes, dropped.
void forget_half(int half) {
    s_segs[half].clear();
    s_redo[half].clear();
    s_lines[half].clear();
    s_arena_cur[half] = s_arena_top[half] = 0;
}
}  // namespace

// fn_801752CC: a half of the display-list buffer starts afresh (entry: its top's address in the
// queue table). Its nodes from earlier frames are gone: a run of frames that draws nothing
// leaves a half unwalked, its segments kept until here.
extern "C" void sfassault_half_reset(uint32_t top_address) {
    const int half = (int)((top_address - (kQueueTable + 40)) / 4) & 1;
    if (s_trace.on()) fprintf(s_trace.f, "R %d %08X %llu%c", half, mem_r32(top_address), (unsigned long long)g_vcount, '\n');
    forget_half(half);
}

extern "C" void sfassault_queue_walk_done() {
    walk_leave();
    unsplice();
    trace_point('W');
    if (s_trace.on()) {
        const uint32_t state = mem_r32(kWriteState);
        fprintf(s_trace.f, "w %d cur %08X top %08X%c", mem_r32(kHalfIndex) & 1,
                in_ram(state) ? mem_r32(state + 8) : 0u, mem_r32(queue_top_address()), '\n');
    }
    forget_half(mem_r32(kHalfIndex) & 1);
}


// ---- second_pass.h ----

void second_pass::mark(Feature feature) {
    // A view that the screen does not show (cpu_screens.h): its draws are left out anyway.
    if (s_pass2 || !s_object || cpu_screens::view_hidden()) return;
    if (s_far_count && s_far[s_far_count - 1].object == s_object && s_far[s_far_count - 1].depth == s_depth) {
        s_far[s_far_count - 1].features |= feature;
        return;
    }
    if (s_far_count < (int)(sizeof s_far / sizeof s_far[0])) {
        s_placed[s_far_count].set = false;
        s_far[s_far_count++] = {s_depth, s_object, (unsigned)feature};
    }
}
bool second_pass::marked(Feature feature) {
    return !s_pass2 && s_far_count && s_far[s_far_count - 1].object == s_object &&
           s_far[s_far_count - 1].depth == s_depth && (s_far[s_far_count - 1].features & feature);
}
unsigned second_pass::marks() { return s_pass2 ? s_marks : 0u; }
uint32_t second_pass::current_object() { return s_object; }
bool second_pass::running() { return s_pass2; }
int second_pass::worker_count() {
#ifdef GCN_THREAD_CONTEXT
    return workers::wanted();
#else
    return 0;
#endif
}
uint32_t second_pass::host_page() {
    const uint32_t block = mem_host_block(kHostSize);
    return block ? block + kRegionsSize : 0u;
}
bool second_pass::room_for_more() {
    const bool room = ::room_for_more();
#ifdef GCN_THREAD_CONTEXT
    if (t_room) return room;
#endif
    static uint32_t held_frame = ~0u;
    if (!room && s_pass2 && held_frame != s_trace_frame) {
        held_frame = s_trace_frame;
        s_guard_frames++;
    }
    return room;
}
bool second_pass::logging() { return getenv_log(); }
bool second_pass::timing() {
    static const bool on = getenv("SFASSAULT_PASS_TIMES") != nullptr;
    return on;
}
uint64_t second_pass::now_ns() {
    return (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
void second_pass::time_add(Timer t, uint64_t ns) {
#ifdef GCN_THREAD_CONTEXT
    if (on_worker()) return;  // the guest thread times the pass as a whole
#endif
    s_time_ns[t] += ns;
    s_time_count[t]++;
}
FILE* second_pass::trace() { return !s_pass2 && s_trace.on() ? s_trace.f : nullptr; }
#ifdef GCN_THREAD_CONTEXT
bool second_pass::on_worker() { return workers::t_on; }
void second_pass::worker_refused(const char* hook) {
    if (!workers::t_refused) workers::t_refused = hook;
}
#endif
