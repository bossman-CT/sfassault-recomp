// Where a versus bot can walk (issue #155). See bot_nav.h and docs/dev/versus-bots.md.
//
// The map is a grid of columns, kCell units square in x and z. A column holds the floors that a
// downward ray finds in it, top to bottom (a roof and the ground under it are two floors). A
// step from a floor to a floor in one of the 8 neighbour columns is:
// - a walk when it climbs or falls at most kStep,
// - a jump when it climbs at most kJump (a full jump rises 3.28, docs/dev/frame-rate.md),
// - a drop when it falls more than kStep,
// and is open when a level ray between the two cell centres hits nothing.
//
// The rays are the game's own (fn_80061F84, the function the gun's lock-on uses). It is called
// from the patch at 80078734, at the start of the first bot's pilot's update in a frame
// (fn_8007871C), on the guest thread, for all bots (update_all). The calls run on a copy of the
// CPU, in an uncounted region (no virtual time passes) and under a write journal that puts back
// every byte of RAM they wrote, so the game sees nothing of them. The ray's origin, direction and
// result live in a block of host memory past the end of RAM (second_pass::host_page), which the
// journal does not cover.
//
// fn_80061F84: r3 the origin (3 floats), r4 the direction (3 floats, unit), r5 a result block or
// 0, r6 an object to leave out or 0, r7 a mask of what to hit (the gun uses 0x10), f1 a radius
// (0 here), f2 the length. It returns in f1 the length left beyond the hit, or -1 for no hit. The
// result block holds the hit's normal at +8 and the hit point at +0x14.
//
// Nothing is known at the start of a match: the map fills as the bots need it. A* plans over
// what is known and treats an unscanned column as a floor at the same height with open steps
// (it costs a little more, so that known ways win). Then the bot checks the first steps of the
// path with rays, within a budget of rays per plan, and plans again when a check fails. A
// step that the bot then fails to make (it gets no closer for a while) is closed after two
// tries. Spare rays scan the columns around the bot.
#include "bot_nav.h"

#include "frame_rate.h"
#include "gx/render.h"
#include "mmu.h"
#include "runtime.h"
#include "second_pass.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <mutex>
#include <queue>
#include <vector>

namespace bot_nav {
namespace {

constexpr uint32_t kRay = 0x80061F84;
constexpr uint32_t kRayMask = 0x10;  // as the gun's ray in fn_8003488C
constexpr uint32_t kPilotPos = 0x70;
constexpr float kCell = 2.0f;
constexpr float kFeet = 0.9f;    // pilot +0x74 is this far above the floor it stands on
constexpr float kStep = 1.0f;    // the most a walk climbs from cell to cell
constexpr float kJump = 2.2f;    // the most a jump climbs (with room to spare)
constexpr float kHead = 2.2f;    // the least room above a floor to stand on it
constexpr float kScanUp = 40.0f, kScanLen = 140.0f;
constexpr float kFlat = 0.8f;    // the least normal y of a floor to stand on (about 37 degrees)
constexpr float kUnknownCost = 1.15f;
constexpr float kKeepCost = 0.8f;   // a step on the last path: keeps it when another is as good
constexpr float kPartialCost = 0.25f;  // of the path length, in the choice of a partial path's end
constexpr float kFailCost = 15.0f;  // added to a column for each failed step into it
constexpr int kFloors = 4;
constexpr int kRaysPerSecond = 1440;  // about 35 us a ray: 5 % of a core for one bot
constexpr int kExpandMax = 4000;
constexpr int kCheckSteps = 14;   // path steps checked ahead
constexpr int kExplore = 4;       // rings of cells around the bot that spare rays scan first
constexpr int kSpiral = 160;      // then rings about the first bot's start: 320 units each way
constexpr float kWarmUp = 20.0f;  // s at the start of a match (the countdown) with more rays
constexpr int kWarmUpRays = 5;    // times as many
// Host time for the spare rays (the scan around a bot and the spiral), shared by all the bots
// (issue #204): ms for each 1/60 s, in the warm-up and after it.
constexpr double kSpareWarmMs = 0.5, kSpareMs = 0.25;
// At 120 the bots look (the line of sight) in every second update and plan their way in every fourth
// (issue #195), at 60 in every one.
constexpr int kLooksPerSecond = 60, kPlansPerSecond = 30;

const int kDx[8] = {1, 1, 0, -1, -1, -1, 0, 1};
const int kDz[8] = {0, 1, 1, 1, 0, -1, -1, -1};

enum Kind : uint8_t { Unknown, Walk, Jump, Drop, None };

struct Floor {
    float y = 0.0f;
    bool stand = true;  // flat enough, with room above
    uint8_t kind[8] = {};
    int8_t to[8] = {};
    uint8_t fails[8] = {};
};
struct Column {
    int n = 0;
    float penalty = 0.0f;  // failed steps into it
    Floor f[kFloors];      // top to bottom
};

// The cell `idx` (0 to 8 ring - 1) of the square ring `ring` cells out from a centre.
void ring_cell(int ring, int idx, int* dx, int* dz) {
    const int side = idx / (2 * ring), off = idx % (2 * ring);
    switch (side) {
    case 0: *dx = -ring + off, *dz = -ring; break;
    case 1: *dx = ring, *dz = -ring + off; break;
    case 2: *dx = ring - off, *dz = ring; break;
    default: *dx = -ring, *dz = ring - off; break;
    }
}

uint64_t key(int ix, int iz) { return ((uint64_t)(uint32_t)ix << 32) | (uint32_t)iz; }
int cell(float v) { return (int)std::floor(v / kCell); }
float centre(int i) { return ((float)i + 0.5f) * kCell; }

// A hash table from a key to a number, 0 for none, with open addressing: the paths look up a few
// columns and nodes for each step they try, up to 100,000 times a plan (issue #195).
class Index {
public:
    uint32_t* find(uint64_t k) {
        if (slots_.empty()) return nullptr;
        for (size_t i = at(k);; i = (i + 1) & (slots_.size() - 1)) {
            Slot& s = slots_[i];
            if (s.stamp != stamp_) return nullptr;
            if (s.key == k) return &s.value;
        }
    }
    void add(uint64_t k, uint32_t value) {  // a key that is not there yet
        if ((count_ + 1) * 2 > slots_.size()) grow();
        put(k, value);
        count_++;
    }
    void clear() {
        count_ = 0;
        if (!++stamp_) std::fill(slots_.begin(), slots_.end(), Slot()), stamp_ = 1;
    }

private:
    struct Slot {
        uint64_t key = 0;
        uint32_t value = 0, stamp = 0;  // in use when the stamp is the table's
    };
    size_t at(uint64_t k) const { return (size_t)((k * 0x9E3779B97F4A7C15ull) >> 40) & (slots_.size() - 1); }
    void put(uint64_t k, uint32_t value) {
        size_t i = at(k);
        while (slots_[i].stamp == stamp_) i = (i + 1) & (slots_.size() - 1);
        slots_[i] = {k, value, stamp_};
    }
    void grow() {
        std::vector<Slot> old(slots_.empty() ? 1024 : slots_.size() * 2);
        old.swap(slots_);
        for (const Slot& s : old)
            if (s.stamp == stamp_) put(s.key, s.value);
    }
    std::vector<Slot> slots_;
    size_t count_ = 0;
    uint32_t stamp_ = 1;
};

// The columns scanned so far. A column stays where it is. Guest thread only.
class Map {
public:
    Column* find(uint64_t k) {
        const uint32_t* at = index_.find(k);
        return at ? &columns_[*at] : nullptr;
    }
    Column& operator[](uint64_t k) {
        if (Column* c = find(k)) return *c;
        index_.add(k, (uint32_t)columns_.size());
        columns_.emplace_back();
        return columns_.back();
    }
    size_t size() const { return columns_.size(); }
    void clear() { index_.clear(), columns_.clear(); }

private:
    Index index_;
    std::deque<Column> columns_;
} g_map;

// Between the threads.
std::mutex g_lock;
Request g_req[4];
Route g_route[4];
bool g_failed[4];
std::atomic<bool> g_any{false}, g_reset{false};

// Per bot, guest thread only.
struct Last {
    bool valid = false;
    int ix = 0, iz = 0, fi = 0, dir = 0;  // the first step of the last path
    int explore = 0;
    uint32_t serial = 0;
    std::vector<uint64_t> path;  // the columns of the last path, sorted
    std::vector<uint64_t> ahead;  // its next columns, in order
    Route route;                  // the last answer
};
Last g_last[4];
struct Spiral {
    bool set = false;
    int cx = 0, cz = 0, ring = 1, idx = 0;
    float ref = 0.0f;
};
Spiral g_spiral;

uint32_t peek(uint32_t a) {
    uint32_t v = 0;
    return vm_peek32(a, &v) ? v : 0;
}
float peekf(uint32_t a) {
    const uint32_t v = peek(a);
    float f;
    memcpy(&f, &v, 4);
    return std::isfinite(f) ? f : 0.0f;
}

// The rays of the bots' updates in one frame, under one journal.
constexpr int kJournalUser = 1;  // mem_journal_begin's; the second pass has others
class Caster {
public:
    explicit Caster(CPU* c) : c_(c) {}
    ~Caster() {
        if (open_) {
            mem_journal_end();
            clock_uncounted_end();
        }
    }
    void budget(int rays) { left_ = rays, used_ = 0; }  // for the next bot
    bool can(int n = 1) const { return left_ >= n; }
    int used() const { return used_; }
    // The distance to the first hit along `d` (a unit vector) within `len`, or -1.
    float ray(Vec3 o, Vec3 d, float len, float* normal_y = nullptr, uint32_t leave_out = 0) {
        if (left_ <= 0) return -1.0f;
        left_--, used_++;
        if (!open_) {
            if (!block_) block_ = second_pass::host_page();
            if (!block_) return -1.0f;
            clock_uncounted_begin();
            mem_journal_begin(nullptr, 0, kJournalUser);
            open_ = true;
            cpu_ = *c_;
        }
        const float in[6] = {o.x, o.y, o.z, d.x, d.y, d.z};
        for (int i = 0; i < 6; i++) put(block_ + (i < 3 ? 4 * i : 16 + 4 * (i - 3)), in[i]);
        for (uint32_t a = 32; a < 96; a += 4) mem_w32(block_ + a, 0);
        // The registers are all that a ray can leave different.
        memcpy((void*)&cpu_, c_, offsetof(CPU, spr));
        cpu_.r[1] = (c_->r[1] - 0x400) & ~15u;  // below the update's frame: journaled
        cpu_.r[3] = block_;
        cpu_.r[4] = block_ + 16;
        cpu_.r[5] = block_ + 32;
        cpu_.r[6] = leave_out;
        cpu_.r[7] = kRayMask;
        cpu_.f[1].d = 0.0, cpu_.ps1[1] = 0.0;
        cpu_.f[2].d = len, cpu_.ps1[2] = len;
        cpu_.lr = 0x80078738u;
        call_indirect(&cpu_, kRay);
        const float rest = (float)cpu_.f[1].d;
        if (!(rest >= 0.0f)) return -1.0f;
        if (normal_y) *normal_y = get(block_ + 32 + 0xC);
        return std::max(0.0f, len - rest);
    }

private:
    static void put(uint32_t a, float f) {
        uint32_t v;
        memcpy(&v, &f, 4);
        mem_w32(a, v);
    }
    static float get(uint32_t a) {
        const uint32_t v = mem_r32(a);
        float f;
        memcpy(&f, &v, 4);
        return f;
    }
    CPU* c_;
    CPU cpu_;
    int left_ = 0, used_ = 0;
    bool open_ = false;
    static uint32_t block_;
};
uint32_t Caster::block_ = 0;

// The spare rays' allowance (kSpareMs): the rays run on the guest thread, and in a 4-player
// match the guest already takes longer than a frame at 120 (issue #204). With the allowance
// counted in rays alone, three bots in the warm-up took a third of the guest thread's time on
// Corneria. The map and the spiral are shared, so a shared allowance fills them as fast with one
// bot as with three. Guest thread only.
uint32_t g_spare_frame = ~0u;
double g_spare_ms = 0.0;
class Spare {
public:
    explicit Spare(bool warm) {
        const uint32_t frame = gx::g_frames_submitted.load(std::memory_order_relaxed);
        const double fps = frame_rate::target() ? (double)frame_rate::target() : 60.0;
        if (frame == g_spare_frame) return;
        const uint32_t frames = std::min(frame - g_spare_frame, 4u);  // one bot at 120 plans in every fourth
        g_spare_frame = frame;
        g_spare_ms = (warm ? kSpareWarmMs : kSpareMs) * 60.0 / fps * frames;
    }
    bool left() const { return g_spare_ms > 0.0; }
    // Scans a column out of the allowance.
    template <class F> void spend(F&& f) {
        const auto t0 = std::chrono::steady_clock::now();
        f();
        g_spare_ms -= std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    }
};

// Scans a column for floors, from kScanUp above `ref` down. False: not enough rays left.
bool scan(Caster& k, int ix, int iz, float ref) {
    if (!k.can(4)) return false;
    Column col;
    const float cx = centre(ix), cz = centre(iz);
    float top = ref + kScanUp, left = kScanLen;
    for (int i = 0; i < 6 && col.n < kFloors && left > 0.5f && k.can(); i++) {
        float ny = 1.0f;
        const float d = k.ray({cx, top, cz}, {0.0f, -1.0f, 0.0f}, left, &ny);
        if (d < 0.0f) break;
        const float y = top - d;
        if (ny > 0.1f) {  // facing up: a floor (or a slope too steep to stand on)
            Floor& f = col.f[col.n++];
            f = Floor();
            f.y = y;
            f.stand = ny >= kFlat;
        }
        top = y - 0.25f;
        left -= d + 0.25f;
    }
    for (int i = 1; i < col.n; i++)
        if (col.f[i - 1].y - col.f[i].y < kHead) col.f[i].stand = false;
    g_map[key(ix, iz)] = col;
    return true;
}

const Column* find(int ix, int iz) { return g_map.find(key(ix, iz)); }

// The floor that a pilot whose feet are at `y` stands on (or is above): the highest one at most
// a little above the feet. With `any`, also one too steep to stand on (where the bot slides).
int floor_at(const Column& c, float y, bool any = false) {
    for (int i = 0; i < c.n; i++)
        if (c.f[i].y <= y + 0.6f) return c.f[i].stand || any ? i : -1;
    return -1;
}

// The floor of column `b` that a step from height `y` would reach, and how; -1 if none. The
// guess before a ray checks it.
int reach(const Column& b, float y, Kind* how) {
    int best = -1;
    Kind kind = None;
    float best_d = 1e9f;
    for (int i = 0; i < b.n; i++) {
        if (!b.f[i].stand) continue;
        const float dy = b.f[i].y - y;
        Kind k;
        float rank;
        if (std::fabs(dy) <= kStep) k = Walk, rank = std::fabs(dy);
        else if (dy > 0.0f && dy <= kJump) k = Jump, rank = 10.0f + dy;
        else if (dy < 0.0f) k = Drop, rank = 20.0f - dy;
        else continue;
        if (rank < best_d) best_d = rank, best = i, kind = k;
    }
    *how = kind;
    return best;
}

// Checks the step from floor `fi` of column (ix, iz) in direction `dir` with a ray. The
// neighbour column must be scanned. Returns the step's kind (None: closed).
Kind check(Caster& k, int ix, int iz, int fi, int dir) {
    Column& a = g_map[key(ix, iz)];
    Floor& f = a.f[fi];
    if (f.kind[dir] != Unknown) return (Kind)f.kind[dir];
    const Column* b = find(ix + kDx[dir], iz + kDz[dir]);
    if (!b || !k.can()) return Unknown;
    Kind how = None;
    const int to = reach(*b, f.y, &how);
    if (to < 0) {
        f.kind[dir] = None;
        return None;
    }
    const float ty = b->f[to].y;
    const float h = how == Jump ? ty + 0.6f : how == Drop ? f.y + 1.0f : std::max(f.y, ty) + 1.0f;
    const float dx = (float)kDx[dir], dz = (float)kDz[dir], len = std::hypot(dx, dz);
    const float ax = centre(ix), az = centre(iz);
    bool open = k.ray({ax, h, az}, {dx / len, 0.0f, dz / len}, len * kCell) < 0.0f;
    // A jump or a drop also needs the slanted line from the take-off to the landing clear. A
    // downward ray passes through a solid (rays meet only front faces) and finds the ground
    // under it; this line meets the solid's face.
    if (open && how != Walk && k.can()) {
        const Vec3 o{ax, f.y + 1.0f, az};
        const Vec3 e{ax + dx * kCell, ty + (how == Jump ? 1.0f : 0.6f), az + dz * kCell};
        const float ex = e.x - o.x, ey = e.y - o.y, ez = e.z - o.z, el = std::sqrt(ex * ex + ey * ey + ez * ez);
        const float hit = k.ray(o, {ex / el, ey / el, ez / el}, el);
        open = hit < 0.0f || hit > el - 0.3f;
    }
    f.kind[dir] = open ? how : None;
    f.to[dir] = (int8_t)to;
    return (Kind)f.kind[dir];
}

// A* ---------------------------------------------------------------------------------------

constexpr int kAssumed = 7;  // the floor index of a node in a column not scanned yet

struct Node {
    int ix, iz, fi;
    float y;
};
uint64_t id(const Node& n) { return key(n.ix, n.iz) * 8 + (uint64_t)n.fi; }

struct Step {
    Node n;
    Kind how;  // how the step into this node goes (Walk for the first)
    int dir;   // and its direction
};

struct Visit {
    float g;
    uint64_t from;
    Node n;
    Kind how;
    int dir;
    bool closed;
};
std::vector<Visit> g_visits;  // of one plan

// How many of the 8 columns around `n` a wide body cannot stand over. A column not scanned yet counts as open.
constexpr float kNarrowCost = 3.0f;
int narrow(const Node& n) {
    int bad = 0;
    for (int d = 0; d < 8; d++) {
        const Column* b = find(n.ix + kDx[d], n.iz + kDz[d]);
        if (!b) continue;
        Kind how = None;
        if (reach(*b, n.y, &how) < 0 || how != Walk) bad++;
    }
    return bad;
}
Index g_visit;                // by id: the place in g_visits

// Plans from `start` to the goal column (gx, gz), floor `gf` (or any floor if -1), at height gy.
// Returns the path from the start (the start included); `found` says whether it ends at the
// goal. With no way to the goal, the path ends where the goal is closest in 3D, less a part of
// the way there: not on a floor under the goal that is a long way round.
std::vector<Step> plan(const Node& start, int gx, int gz, int gf, float gy, const std::vector<uint64_t>& keep, bool wide, bool* found) {
    g_visit.clear();
    g_visits.clear();
    const auto visited = [](uint64_t node) -> Visit& { return g_visits[*g_visit.find(node)]; };
    struct Open {
        float f;
        uint64_t id;
        bool operator<(const Open& o) const { return f > o.f; }
    };
    std::priority_queue<Open> open;
    auto h = [&](int ix, int iz) { return std::hypot((float)(ix - gx), (float)(iz - gz)) * kCell; };
    g_visit.add(id(start), 0);
    g_visits.push_back({0.0f, id(start), start, Walk, 0, false});
    open.push({h(start.ix, start.iz), id(start)});
    auto score = [&](const Node& n, float g) { return std::hypot(h(n.ix, n.iz), n.y - gy) + kPartialCost * g; };
    uint64_t best = id(start), end = 0;
    float best_h = score(start, 0.0f);
    *found = false;
    for (int expanded = 0; !open.empty() && expanded < kExpandMax;) {
        const Open o = open.top();
        open.pop();
        Visit& v = visited(o.id);
        if (v.closed) continue;
        v.closed = true;
        expanded++;
        const Node n = v.n;
        const float g = v.g;
        if (n.ix == gx && n.iz == gz && (gf < 0 || n.fi == gf || n.fi == kAssumed)) {
            *found = true;
            end = o.id;
            break;
        }
        // A partial path ends on a known floor: an assumed one is a guess that the next scans
        // can take away, and the bot would then turn to another end again and again.
        const float hn = score(n, g);
        if (hn < best_h && n.fi != kAssumed) best_h = hn, best = o.id;
        const Column* a = n.fi == kAssumed ? nullptr : find(n.ix, n.iz);
        for (int d = 0; d < 8; d++) {
            Node m{n.ix + kDx[d], n.iz + kDz[d], kAssumed, n.y};
            Kind how = Walk;
            bool known = false;
            const Floor* fa = a ? &a->f[n.fi] : nullptr;
            if (fa && fa->kind[d] == None) continue;
            if (fa && fa->kind[d] != Unknown) {
                how = (Kind)fa->kind[d];
                m.fi = fa->to[d];
                known = true;
            }
            const Column* b = find(m.ix, m.iz);
            if (!known && b) {
                m.fi = reach(*b, n.y, &how);
                if (m.fi < 0) continue;
            }
            if (m.fi != kAssumed) m.y = b->f[m.fi].y;
            float cost = (d & 1 ? 1.41421f : 1.0f) * kCell;
            if (!known) cost *= kUnknownCost;
            if (std::binary_search(keep.begin(), keep.end(), key(m.ix, m.iz))) cost *= kKeepCost;
            if (m.fi != kAssumed) cost += b->penalty;
            if (wide) {
                // A tank does not jump. It is wider than a cell: a cell with a wall, a hole or a high step next to it
                // costs more, so that it keeps away from them where it can.
                if (how == Jump) continue;
                cost += kNarrowCost * (float)narrow(m);
            }
            if (how == Jump) cost += 1.5f * kCell;
            if (how == Drop) cost += 0.5f * kCell;
            const uint64_t mid = id(m);
            const Visit visit{g + cost, o.id, m, how, d, false};
            if (const uint32_t* at = g_visit.find(mid)) {
                if (g_visits[*at].closed || g_visits[*at].g <= g + cost) continue;
                g_visits[*at] = visit;
            } else {
                g_visit.add(mid, (uint32_t)g_visits.size());
                g_visits.push_back(visit);
            }
            open.push({g + cost + h(m.ix, m.iz), mid});
        }
    }
    std::vector<Step> path;
    for (uint64_t at = *found ? end : best;;) {
        const Visit& v = visited(at);
        path.push_back({v.n, v.how, v.dir});
        if (v.from == at) break;
        at = v.from;
    }
    std::reverse(path.begin(), path.end());
    return path;
}

// One look of a bot, and its plan if `plans` (or if it has none yet). There are `looks` of them a second.
void update(int port, Caster& k, const Request& req, int looks, int every, bool plans) {
    Last& last = g_last[port];
    const bool warm = last.serial < (uint32_t)(kWarmUp * (float)looks);
    plans |= !last.serial;
    k.budget(std::max(8, kRaysPerSecond / looks) * every * (warm ? kWarmUpRays : 1));
    Route r;
    if (!plans) r = last.route;
    r.serial = ++last.serial;

    // In a vehicle the pilot's own position stays where the pilot got in.
    const uint32_t body = req.vehicle ? req.vehicle : req.pilot;
    const Vec3 pos{peekf(body + kPilotPos), peekf(body + kPilotPos + 4), peekf(body + kPilotPos + 8)};
    const float feet = pos.y - (req.vehicle ? req.height : kFeet);

    if (req.has_look) {
        const float dx = req.look.x - pos.x, dy = req.look.y - (pos.y + 1.6f), dz = req.look.z - pos.z;
        const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (len > 0.5f) {
            const float hit = k.ray({pos.x, pos.y + 1.6f, pos.z}, {dx / len, dy / len, dz / len}, len, nullptr, req.vehicle);
            r.sight = hit < 0.0f || hit > len - 1.0f;
        } else {
            r.sight = true;
        }
    } else {
        r.sight = false;
    }
    for (int i = 0; i < req.feelers && i < kFeelers; i++) {
        const float hit = k.ray(pos, req.feel[i], req.feel_len[i], nullptr, req.vehicle);
        r.feel[i] = hit < 0.0f ? req.feel_len[i] : hit;
    }
    if (!plans) {
        // The way of the last plan. Next to the goal it goes to where the goal is now.
        if (r.near && req.has_goal) r.next = req.goal;
        r.rays = k.used();
        std::lock_guard<std::mutex> l(g_lock);
        g_route[port] = last.route = r;
        return;
    }
    Spare spare(warm);

    // A step the bot failed to make: closed after the second time.
    bool failed;
    {
        std::lock_guard<std::mutex> l(g_lock);
        failed = g_failed[port];
        g_failed[port] = false;
    }
    if (failed && last.valid) {
        Column* from = g_map.find(key(last.ix, last.iz));
        if (from && last.fi < from->n) {
            Floor& f = from->f[last.fi];
            if (++f.fails[last.dir] >= 2) f.kind[last.dir] = None;
        }
        for (uint64_t a : last.ahead)
            if (Column* to = g_map.find(a)) to->penalty += kFailCost;
        last.path.clear();
    }

    int sx = cell(pos.x), sz = cell(pos.z);
    if (!find(sx, sz)) scan(k, sx, sz, feet);
    const Column* sc = find(sx, sz);
    int sf = sc ? floor_at(*sc, feet, true) : -1;
    // No floor found under it (on an edge, or on something the rays miss): the nearest
    // neighbour's.
    for (int d = 0; d < 8 && sf < 0; d++) {
        const Column* nc = find(sx + kDx[d], sz + kDz[d]);
        if (!nc) continue;
        const int f = floor_at(*nc, feet, true);
        if (f >= 0 && std::fabs(nc->f[f].y - feet) < 1.5f) sx += kDx[d], sz += kDz[d], sc = nc, sf = f;
    }
    last.valid = false;

    if (req.has_goal && sf >= 0) {
        const int gx = cell(req.goal.x), gz = cell(req.goal.z);
        const float gfeet = req.goal.y - kFeet;
        if (!find(gx, gz)) scan(k, gx, gz, std::max(gfeet, feet));
        const Column* gc = find(gx, gz);
        const int gf = gc ? floor_at(*gc, gfeet + 0.3f) : -1;
        const Node start{sx, sz, sf, sc->f[sf].y};
        std::vector<Step> path;
        bool found = false;
        int checked = 0;
        for (int tries = 0; tries < 3; tries++) {
            path = plan(start, gx, gz, gf, gfeet, last.path, req.wide, &found);
            // Check the first steps: scan the columns, then ray the steps.
            bool ok = true;
            checked = 0;
            for (size_t i = 0; i + 1 < path.size() && checked < kCheckSteps; i++) {
                const Step& from = path[i];
                Step& to = path[i + 1];
                if (from.n.fi == kAssumed) break;
                if (!find(to.n.ix, to.n.iz) && !scan(k, to.n.ix, to.n.iz, from.n.y)) break;
                const Kind how = check(k, from.n.ix, from.n.iz, from.n.fi, to.dir);
                if (how == Unknown) break;
                const Floor& ff = find(from.n.ix, from.n.iz)->f[from.n.fi];
                if (how == None || ff.to[to.dir] != to.n.fi) {
                    ok = false;
                    break;
                }
                to.how = how;
                checked++;
            }
            if (ok || !k.can(6)) break;
        }
        r.found = found;
        r.cells = (int)g_map.size();
        float left = 0.0f;
        for (size_t i = 1; i < path.size(); i++) left += (path[i].dir & 1 ? 1.41421f : 1.0f) * kCell;
        r.left = left;
        if (path.size() <= 2 && found) {
            r.near = true;
            r.walk = true;
            r.next = req.goal;
        } else if (path.size() >= 2) {
            const Step& s1 = path[1];
            size_t at = 1;
            if (s1.how == Walk)
                while (at + 1 < path.size() && at < 3 && (int)at < checked && path[at + 1].how == Walk) at++;
            const Step& s = path[at];
            r.walk = true;
            r.next = {centre(s.n.ix), s.n.y + kFeet, centre(s.n.iz)};
            r.jump = s1.how == Jump;
            r.drop = s1.how == Drop;
            last.valid = true;
            last.ix = sx, last.iz = sz, last.fi = sf, last.dir = s1.dir;
        }
        last.path.clear();
        last.ahead.clear();
        for (const Step& st : path) last.path.push_back(key(st.n.ix, st.n.iz));
        for (size_t i = 1; i < path.size() && i <= 6; i++) last.ahead.push_back(last.path[i]);
        std::sort(last.path.begin(), last.path.end());
    }

    // Spare rays: scan the columns near the bot, then the stage in a spiral from where the
    // first bot stood.
    if (sf >= 0) {
        for (int ring = 1, idx = 0, tries = 0; ring <= kExplore && k.can(6) && spare.left() && tries < 400; tries++) {
            int dx, dz;
            ring_cell(ring, idx, &dx, &dz);
            if (++idx >= 8 * ring) idx = 0, ring++;
            if (!find(sx + dx, sz + dz)) spare.spend([&] { scan(k, sx + dx, sz + dz, feet); });
        }
        if (!g_spiral.set) g_spiral = {true, sx, sz, 1, 0, feet};
        for (int tries = 0; g_spiral.ring <= kSpiral && k.can(6) && spare.left() && tries < 4000; tries++) {
            int dx, dz;
            ring_cell(g_spiral.ring, g_spiral.idx, &dx, &dz);
            if (++g_spiral.idx >= 8 * g_spiral.ring) g_spiral.idx = 0, g_spiral.ring++;
            if (!find(g_spiral.cx + dx, g_spiral.cz + dz))
                spare.spend([&] { scan(k, g_spiral.cx + dx, g_spiral.cz + dz, g_spiral.ref); });
        }
    }
    r.cells = (int)g_map.size();
    r.rays = k.used();
    std::lock_guard<std::mutex> l(g_lock);
    g_route[port] = last.route = r;
}

// The first bot's pilot to be updated in a frame updates all bots, so that they share one journal
// (issue #195): one takes about 0.3 ms, and with three bots that was a tenth of a frame at 120. No
// pilot has moved by then, so each bot sees what it would see in its own update. A bot whose pilot
// was not updated in the last frame (it may be gone) is left out.
struct Turn {
    uint32_t frame = 0;  // of its pilot's last update
    bool done = false;   // this one was made with another bot's
};
Turn g_turn[4];
void update_all(int port, CPU* c) {
    const uint32_t frame = gx::g_frames_submitted.load(std::memory_order_relaxed);
    g_turn[port].frame = frame;
    if (g_turn[port].done) {
        g_turn[port].done = false;
        return;
    }
    static uint32_t count;
    count++;
    const int fps = frame_rate::target() ? (int)frame_rate::target() : 60;
    const int skip = std::max(1, fps / kLooksPerSecond), looks = std::max(1, fps / skip);
    const int every = std::max(1, looks / kPlansPerSecond);
    const bool look = fps <= kLooksPerSecond || count % (uint32_t)skip == 0;
    Request req[4];
    {
        std::lock_guard<std::mutex> l(g_lock);
        for (int i = 0; i < 4; i++) req[i] = g_req[i];
    }
    Caster k(c);
    for (int i = 0; i < 4; i++) {
        if (!req[i].pilot || (i != port && frame - g_turn[i].frame > 1)) continue;
        // At 60 every update plans, as it always did.
        const bool plans = skip == 1 || (count / (uint32_t)skip + (uint32_t)i) % (uint32_t)every == 0;
        if (look) update(i, k, req[i], looks, skip == 1 ? 1 : every, plans);
        g_turn[i].done = i != port;
    }
}

}  // namespace

void request(int port, const Request& r) {
    if (port < 0 || port > 3) return;
    std::lock_guard<std::mutex> l(g_lock);
    g_req[port] = r;
    bool any = false;
    for (const Request& q : g_req) any |= q.pilot != 0;
    g_any.store(any, std::memory_order_relaxed);
}

Route route(int port) {
    if (port < 0 || port > 3) return {};
    std::lock_guard<std::mutex> l(g_lock);
    return g_route[port];
}

void failed(int port) {
    if (port < 0 || port > 3) return;
    std::lock_guard<std::mutex> l(g_lock);
    g_failed[port] = true;
}

void reset() {
    std::lock_guard<std::mutex> l(g_lock);
    for (int i = 0; i < 4; i++) g_req[i] = Request(), g_route[i] = Route(), g_failed[i] = false;
    g_any.store(false, std::memory_order_relaxed);
    g_reset.store(true, std::memory_order_relaxed);
}

}  // namespace bot_nav

// The patch at 80078734, in fn_8007871C (the pilot's update), r3 the pilot.
extern "C" void sfa_bots_pilot(CPU* c) {
    using namespace bot_nav;
    if (g_reset.exchange(false, std::memory_order_relaxed)) {
        g_map.clear();
        for (Last& l : g_last) l = Last();
        g_spiral = Spiral();
        for (Turn& t : g_turn) t = Turn();
    }
    if (!g_any.load(std::memory_order_relaxed)) return;
    const uint32_t pilot = c->r[3];
    int port = -1;
    {
        std::lock_guard<std::mutex> l(g_lock);
        for (int i = 0; i < 4; i++)
            if (g_req[i].pilot == pilot) port = i;
    }
    if (port < 0) return;
    second_pass::Timed timed(second_pass::kTimeBots);
    update_all(port, c);
}
