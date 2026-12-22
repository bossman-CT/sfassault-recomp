// Mods that change what is inside this game's packed files (.pac, .fpc): gcn-recomp's mod loader
// (runtime/mods_pack.h) asks here which files of the disc differ, and how. docs/dev/mods.md has
// the formats, the memory areas and how they were found.
//
//     files/nud_pack_31.pac/12.bin       entry 12 of the pack
//     files/fpc/s_01_01.fpc/41/3.bin     entry 3 of entry 41, which is a pack too
//
// A story mission reads copies of the disc's other files from its .fpc, and a versus match reads
// the files themselves. So a change of a file, or of an entry in it, is made in each copy too.
// What a mod says about an .fpc itself comes after that, so it counts more within one mod.
// Between mods, the later one wins.
//
// The game takes the meaning of an entry from its place, and most of its memory areas have a fixed
// size and no useful check. So an entry can be replaced, not added, and what does not fit is
// refused here, before the game starts.
//
// The files in a mod's `text` folder have new texts by key (mod_text.h). They go into the text
// tables, which are entries too, after the mod's own files. A table keeps its size.
#include "mods_pack.h"
#include "mod_text.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>

namespace {

using namespace mods;
constexpr uint32_t kHead = 32;         // of a block
constexpr uint32_t kMaxInFpc = 64;     // the length of the lists in the game's loader
constexpr uint32_t kMaxBlocks = 65536;

// The memory areas (docs/dev/mods.md, "Where the entries go").
constexpr uint32_t kModelRoom = 0x4CC000, kCollisionRoom = 0x140000, kTextureRoom = 0x500000, kTextureCount = 0x400;
constexpr uint32_t kSoundTableRoom = 0x28000, kSampleRoom = 0xB00000;  // the second in audio memory
constexpr uint32_t kMotionRoom = 0x7D000;  // some levels have 0xCD000; no mission of the disc needs more than this

uint32_t pad(uint32_t n) { return (n + 31) & ~31u; }
uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
void put32(std::vector<uint8_t>& v, uint32_t x) {
    for (int s = 24; s >= 0; s -= 8) v.push_back((uint8_t)(x >> s));
}
bool starts(const std::string& s, const char* with) { return s.rfind(with, 0) == 0; }
bool ends(const std::string& s, const char* with) {
    const size_t n = strlen(with);
    return s.size() >= n && s.compare(s.size() - n, n, with) == 0;
}
std::string kb(uint64_t bytes) { return bytes < 1024 ? std::to_string(bytes) + " bytes" : std::to_string((bytes + 1023) / 1024) + " KB"; }

enum class Kind {
    kOther,      // where it goes is not known: it must not grow
    kModels, kCollision, kTextures, kMotions, kSoundTables, kSamples,
    kHeap,       // a new buffer of its size
    kFixed,      // a buffer of a fixed size, not checked: it must keep its size
};
Kind kind_of(const std::string& name) {
    if (starts(name, "nud_pack_")) return Kind::kModels;
    if (starts(name, "hit_pack_")) return Kind::kCollision;
    if (starts(name, "tex_pack_")) return Kind::kTextures;
    if (starts(name, "mot_pack_")) return Kind::kMotions;
    if (starts(name, "se/") && ends(name, ".chd")) return Kind::kSoundTables;
    if (starts(name, "se/") && ends(name, ".cbd")) return Kind::kSamples;
    if (starts(name, "_rd") || (starts(name, "_") && ends(name, "_shot.bin"))) return Kind::kFixed;
    for (const char* s : {"sh_tpdata", "sh_bpdata", "sh_epdata", "sh_hpdata", "sht", "zako/nk_enedm", "attract/comm"})
        if (starts(name, s)) return Kind::kHeap;
    return Kind::kOther;
}
uint32_t room_of(Kind k) {
    switch (k) {
    case Kind::kModels: return kModelRoom;
    case Kind::kCollision: return kCollisionRoom;
    case Kind::kTextures: return kTextureRoom;
    case Kind::kMotions: return kMotionRoom;
    case Kind::kSoundTables: return kSoundTableRoom;
    case Kind::kSamples: return kSampleRoom;
    default: return 0;  // not known
    }
}
const char* name_of(Kind k) {
    switch (k) {
    case Kind::kModels: return "models";
    case Kind::kCollision: return "collision";
    case Kind::kTextures: return "textures";
    case Kind::kMotions: return "motions";
    case Kind::kSoundTables: return "sound tables";
    case Kind::kSamples: return "sounds";
    default: return "data";
    }
}

// Some data: a range of a file of the disc or of a mod. When it was opened as a pack, `in` has its
// entries, each with its own range, and any of them can be another one than the pack has. With
// kBytes, it is a text table made here, and `of` is its place in Packs::made_.
struct Node {
    Part::From from = Part::kDisc;
    size_t of = 0;
    uint32_t at = 0, size = 0;
    long by = -1;             // the change that put it here
    bool opened = false, fpc = false;
    bool hole = false;        // a block with no data and 0xFFFFFFFF in its header: an entry that is not there
    uint32_t last = 0;        // the number in the chain's last block
    std::vector<Node> in;
    uint32_t block_at = 0;    // as an entry: where its block, with the header, is in the same file
};

struct Fpc {
    size_t file;
    Node disc;                // as on the disc
    std::vector<Kind> kinds;  // of its entries, once needed
};

class Packs {
public:
    explicit Packs(Work& w) : w_(w) {}
    void run();

private:
    struct Place {  // where a change goes
        size_t file;
        std::vector<uint32_t> at;
        bool copy;  // the loader's own idea, not in the mod's path
    };

    bool read(const Node& n, uint32_t at, void* dst, uint32_t len) const {
        if (at > n.size || len > n.size - at) return false;
        if (n.from == Part::kBytes) return memcpy(dst, made_[n.of].bytes.data() + n.at + at, len), true;
        return n.from == Part::kMod ? w_.read_mod(n.of, n.at + at, dst, len) : w_.read_disc(n.of, n.at + at, dst, len);
    }
    Node of_disc(size_t file) const {
        Node n;
        n.of = file;
        n.size = w_.disc[file].size;
        return n;
    }
    Node of_mod(size_t change) const {
        Node n;
        n.from = Part::kMod;
        n.of = change;
        n.size = w_.changes[change].size;
        n.by = (long)change;
        return n;
    }
    const std::string& path(size_t file) const { return w_.disc[file].path; }
    std::string place(size_t file, const std::vector<uint32_t>& at) const {
        std::string s = path(file);
        for (const uint32_t i : at) s += "/" + std::to_string(i);
        return s;
    }

    bool open(Node& n, bool fpc) const;
    bool open_entry(Node& n) const { return n.opened || open(n, false) || open(n, true); }
    bool open_fpc(Node& n) const;
    bool open_chain(Node& n, uint32_t first) const;
    bool same_data(const Node& a, const Node& b) const;
    std::string magic(const Node& n) const;
    uint32_t texture_count(const Node& n) const;
    uint32_t size_of(const Node& n) const;
    static bool changed(const Node& n);
    void changes_in(const Node& n, std::set<size_t>& out) const;
    void texts_in(const Node& n, std::set<size_t>& out) const;
    void emit(const Node& n, std::vector<Part>& out) const;
    static void add(std::vector<Part>& out, Part p);
    static void add_bytes(std::vector<Part>& out, std::vector<uint8_t> b) {
        const uint32_t n = (uint32_t)b.size();
        if (n) add(out, {Part::kBytes, 0, 0, n, std::move(b)});
    }

    bool numbers(const std::string& inside, std::vector<uint32_t>& out) const;
    void read_fpcs();
    Fpc* fpc_of(size_t file);
    const std::vector<Kind>& kinds(Fpc& f);
    struct Copies {
        std::vector<std::pair<size_t, uint32_t>> places;  // the .fpc and the entry
        long twin = -1;  // another file with the same data
    };
    const Copies& copies_of(size_t file);
    Node& now(size_t file);
    void apply(size_t change, const Place& p);
    std::string shape(Node& was, Node& is, bool fpc) const;
    std::string entry_fits(Kind k, const Node& was, const Node& is) const;
    std::string file_fits(size_t file, const Node& was, Node& is);
    std::string areas(Fpc& f, const Node& root, uint32_t models, uint32_t textures, uint32_t count, uint32_t* over);
    void check_areas();
    void warn_larger();

    // A text table of the disc. The place says how much of a text the game shows.
    struct Shown { const char* where; int rows, width; };  // rows 0: only what the game's own text has
    struct Table {
        size_t file;
        std::vector<uint32_t> at;
        uint32_t size;
        std::vector<mod_text::Row> rows;
        Shown shown;
    };
    struct Text {
        size_t change;
        mod_text::Text text;
        bool found = false, told = false;
    };
    static Shown shown(const std::string& path, bool in_fpc);
    const std::vector<Table>& tables();
    void find_tables(size_t file, Node& n, std::vector<uint32_t>& at, bool in_fpc);
    void read_texts();
    void apply_texts(int mod);
    void put_texts(const Table& t, const std::map<size_t, Text*>& in);
    uint32_t start_size(const char* name, uint32_t* count);

    Work& w_;
    std::map<size_t, Node> now_;  // the files that a mod changes, by the disc's file
    std::vector<Fpc> fpcs_;
    bool fpcs_read_ = false;
    std::map<size_t, Copies> copies_;
    std::map<size_t, Node> disc_;  // files that are not an .fpc, as on the disc, opened as far as needed
    std::vector<Work::Lost> lost_in_copies_;
    struct No {
        size_t change;
        std::string at, why;  // at: the copy, or "" for what the mod names itself
        int more;             // copies
    };
    std::vector<No> no_;
    struct MadeTable {
        std::vector<uint8_t> bytes;
        std::set<size_t> from;                // the changes in it
        std::map<std::string, size_t> texts;  // by key: the change that has it
    };
    std::vector<MadeTable> made_;
    std::map<int, std::vector<Text>> texts_;  // by mod
    std::vector<Table> tables_;
    bool tables_read_ = false;
};

// ---- the formats ----

// A chain of blocks from `first` to the end of `n`: each has a header of 32 bytes with a name, the
// distance to the next one, the size of its data and its number. The last one is empty. Where an
// entry is not there, a header has 0xFFFFFFFF in all three, and the next block follows it.
bool Packs::open_chain(Node& n, uint32_t first) const {
    n.in.clear();
    for (uint32_t at = first;;) {
        uint8_t h[kHead];
        if (at > n.size || !read(n, at, h, kHead) || memcmp(h, "NPAC", 4)) return false;
        const uint32_t step = be32(h + 4), size = be32(h + 8), number = be32(h + 12);
        if (std::any_of(h + 16, h + kHead, [](uint8_t b) { return b != 0; })) return false;
        if (!step) {
            n.last = number;
            return !size && at + kHead == n.size;
        }
        if (step == 0xFFFFFFFF && size == step && number == step && n.in.size() < kMaxBlocks) {
            Node e;
            e.from = n.from;
            e.of = n.of;
            e.at = n.at + at + kHead;
            e.by = n.by;
            e.block_at = n.at + at;
            e.hole = true;
            n.in.push_back(std::move(e));
            at += kHead;
            continue;
        }
        // The first of these keeps the sums below 32 bits.
        if (size > n.size || step != kHead + pad(size) || step > n.size - at || number != n.in.size() || n.in.size() >= kMaxBlocks)
            return false;
        Node e;
        e.from = n.from;
        e.of = n.of;
        e.at = n.at + at + kHead;
        e.size = size;
        e.by = n.by;
        e.block_at = n.at + at;
        n.in.push_back(std::move(e));
        at += step;
    }
}

// An .fpc is the count of its entries, their offsets and that of the last block, and a chain.
bool Packs::open(Node& n, bool fpc) const {
    if (n.opened) return n.fpc == fpc;
    n.opened = fpc ? open_fpc(n) : open_chain(n, 0);
    if (!n.opened) n.in.clear();
    n.fpc = n.opened && fpc;
    return n.opened;
}

bool Packs::open_fpc(Node& n) const {
    uint8_t head[4 * (kMaxInFpc + 2)];
    if (!read(n, 0, head, 4)) return false;
    const uint32_t count = be32(head), first = pad(4 * (count + 2));
    if (count > kMaxInFpc || !read(n, 0, head, 4 * (count + 2)) || !open_chain(n, first)) return false;
    if (n.in.size() != count || n.last != 0xFFFFFFFF) return false;
    for (uint32_t i = 0; i <= count; i++)
        if ((i < count && n.in[i].hole) || be32(head + 4 + 4 * i) != (i < count ? n.in[i].block_at - n.at : n.size - kHead)) return false;
    return true;
}

bool Packs::changed(const Node& n) {
    return std::any_of(n.in.begin(), n.in.end(), [&](const Node& e) { return e.by != n.by || changed(e); });
}

void Packs::changes_in(const Node& n, std::set<size_t>& out) const {
    if (n.from == Part::kBytes) out.insert(made_[n.of].from.begin(), made_[n.of].from.end());
    else if (n.by >= 0) out.insert((size_t)n.by);
    for (const Node& e : n.in) changes_in(e, out);
}

// Only those that are in a table made here.
void Packs::texts_in(const Node& n, std::set<size_t>& out) const {
    if (n.from == Part::kBytes) out.insert(made_[n.of].from.begin(), made_[n.of].from.end());
    for (const Node& e : n.in) texts_in(e, out);
}

uint32_t Packs::size_of(const Node& n) const {
    if (!changed(n)) return n.size;
    uint32_t size = kHead + (n.fpc ? pad(4 * ((uint32_t)n.in.size() + 2)) : 0);
    for (const Node& e : n.in) size += kHead + pad(size_of(e));
    return size;
}

void Packs::add(std::vector<Part>& out, Part p) {
    if (!p.size) return;
    if (!out.empty() && out.back().from == p.from) {
        Part& b = out.back();
        if (p.from == Part::kBytes) {
            b.bytes.insert(b.bytes.end(), p.bytes.begin(), p.bytes.end());
            b.size += p.size;
            return;
        }
        if (b.of == p.of && b.at + b.size == p.at) {
            b.size += p.size;
            return;
        }
    }
    out.push_back(std::move(p));
}

void Packs::emit(const Node& n, std::vector<Part>& out) const {
    if (n.from == Part::kBytes) return add_bytes(out, made_[n.of].bytes);
    if (!changed(n)) return add(out, {n.from, n.of, n.at, n.size, {}});
    if (n.fpc) {
        std::vector<uint8_t> t;
        const uint32_t count = (uint32_t)n.in.size();
        uint32_t at = pad(4 * (count + 2));
        t.reserve(at);
        put32(t, count);
        for (const Node& e : n.in) {
            put32(t, at);
            at += kHead + pad(size_of(e));
        }
        put32(t, at);
        t.resize(pad((uint32_t)t.size()));
        add_bytes(out, std::move(t));
    }
    const auto header = [&](uint32_t step, uint32_t size, uint32_t number) {
        std::vector<uint8_t> h{'N', 'P', 'A', 'C'};
        put32(h, step);
        put32(h, size);
        put32(h, number);
        h.resize(kHead);
        add_bytes(out, std::move(h));
    };
    for (size_t i = 0; i < n.in.size(); i++) {
        const Node& e = n.in[i];
        if (e.by == n.by && !changed(e)) {  // as the pack has it, header and all
            add(out, {n.from, n.of, e.block_at, kHead + pad(e.size), {}});
            continue;
        }
        const uint32_t size = size_of(e);
        header(kHead + pad(size), size, (uint32_t)i);
        emit(e, out);
        add_bytes(out, std::vector<uint8_t>(pad(size) - size));
    }
    header(0, 0, n.last);
}

std::string Packs::magic(const Node& n) const {
    char m[5] = {};
    return n.size >= 4 && read(n, 0, m, 4) ? m : "";
}

uint32_t Packs::texture_count(const Node& n) const {
    uint8_t h[8];
    return n.size >= kHead && read(n, 0, h, 8) && !memcmp(h, "NUTC", 4) ? (uint32_t)h[6] << 8 | h[7] : 0;
}

bool Packs::same_data(const Node& a, const Node& b) const {
    if (a.size != b.size) return false;
    std::vector<uint8_t> x(std::min(a.size, 65536u)), y(x.size());
    for (uint32_t at = 0; at < a.size;) {
        const uint32_t n = std::min<uint32_t>(a.size - at, at ? (uint32_t)x.size() : 4096);  // most differ at once
        if (!read(a, at, x.data(), std::min<uint32_t>(n, (uint32_t)x.size())) ||
            !read(b, at, y.data(), std::min<uint32_t>(n, (uint32_t)y.size())) ||
            memcmp(x.data(), y.data(), std::min<size_t>(n, x.size())))
            return false;
        at += n;
    }
    return true;
}

// ---- the disc ----

void Packs::read_fpcs() {
    if (fpcs_read_) return;
    fpcs_read_ = true;
    for (size_t i = 0; i < w_.disc.size(); i++) {
        if (!ends(lower(path(i)), ".fpc")) continue;
        Fpc f{i, of_disc(i), {}};
        if (open(f.disc, true)) fpcs_.push_back(std::move(f));
    }
}

Fpc* Packs::fpc_of(size_t file) {
    read_fpcs();
    for (Fpc& f : fpcs_)
        if (f.file == file) return &f;
    return nullptr;
}

// What the entries of an .fpc are: by the data, or by the name of the disc's file with that data.
const std::vector<Kind>& Packs::kinds(Fpc& f) {
    if (f.kinds.size() == f.disc.in.size()) return f.kinds;
    f.kinds.clear();
    for (const Node& e : f.disc.in) {
        Kind k = Kind::kOther;
        Node pack = e;
        const std::string m = magic(e);
        if (m == "NUTC") k = Kind::kTextures;
        if (m == "NPAC" && open(pack, false)) {
            const auto first = std::find_if(pack.in.begin(), pack.in.end(), [](const Node& x) { return x.size; });
            if (first != pack.in.end() && magic(*first) == "NUDC") k = Kind::kModels;
        }
        for (size_t i = 0; e.size && i < w_.disc.size() && k == Kind::kOther; i++) {
            const Kind by_name = kind_of(lower(path(i)));
            if (w_.disc[i].size == e.size && by_name != Kind::kOther && same_data(e, of_disc(i))) k = by_name;
        }
        f.kinds.push_back(k);
    }
    return f.kinds;
}

// The places in the .fpc files that are copies of a file. Some files of the disc are the same as
// another one, and then nothing says which of them a copy is of.
const Packs::Copies& Packs::copies_of(size_t file) {
    const auto [it, fresh] = copies_.try_emplace(file);
    Copies& c = it->second;
    const std::string name = lower(path(file));
    const Node whole = of_disc(file);
    if (!fresh || !whole.size || starts(name, "bgm/") || starts(name, "movie/") || ends(name, ".fpc")) return c;
    read_fpcs();
    for (const Fpc& f : fpcs_)
        for (uint32_t i = 0; i < f.disc.in.size(); i++)
            if (same_data(f.disc.in[i], whole)) c.places.push_back({f.file, i});
    for (size_t i = 0; i < w_.disc.size() && !c.places.empty() && c.twin < 0; i++)
        if (i != file && same_data(whole, of_disc(i))) c.twin = (long)i;
    return c;
}

// ---- the changes ----

// "41/3.bin" as {41, 3}. The ending of the file's name does not count.
bool Packs::numbers(const std::string& inside, std::vector<uint32_t>& out) const {
    out.clear();
    for (size_t a = 0; a <= inside.size();) {
        const size_t b = std::min(inside.find('/', a), inside.size());
        std::string s = inside.substr(a, b - a);
        if (b == inside.size()) s = s.substr(0, s.find('.'));
        if (s.empty() || s.size() > 5 || s.find_first_not_of("0123456789") != std::string::npos) return false;
        out.push_back((uint32_t)std::stoul(s));
        a = b + 1;
    }
    return true;
}

Node& Packs::now(size_t file) { return now_.try_emplace(file, of_disc(file)).first->second; }

// Whether new data is of the kind that the game expects in its place. "" if so.
std::string Packs::shape(Node& was, Node& is, bool fpc) const {
    if (fpc ? open(was, true) : open_entry(was)) {
        fpc = was.fpc;
        if (!open(is, fpc)) return "it is not a pack, or it is damaged";
        if (fpc ? is.in.size() != was.in.size() : is.in.size() < was.in.size())
            return "it has " + std::to_string(is.in.size()) + " entries, and the disc's has " + std::to_string(was.in.size());
        for (size_t i = 0; i < is.in.size(); i++)
            if (is.in[i].hole && (i >= was.in.size() || !was.in[i].hole)) return "its entry " + std::to_string(i) + " is not there";
        return "";
    }
    const std::string m = magic(was);
    if ((m == "NUTC" || m == "NUDC" || m == "CHDp") && magic(is) != m)
        return std::string("it is not a ") + (m == "NUTC" ? "texture file" : m == "NUDC" ? "model" : "sound table") + " of this game";
    return "";
}

// Whether an entry of an .fpc can have its new size. The areas come later, for all entries together.
std::string Packs::entry_fits(Kind k, const Node& was, const Node& is) const {
    const uint32_t a = was.size, b = size_of(is);
    if (k == Kind::kFixed && a != b)
        return "it must have the size of the disc's, " + std::to_string(a) + " bytes, and it has " + std::to_string(b);
    if (k == Kind::kOther && b > a) return "it is " + kb(b - a) + " larger than the disc's, and the game's room for it is not known";
    return "";
}

// The same for a file that the game reads by itself. A versus match puts some of these together,
// which ones is not known here: so this refuses only what never fits, and warn_larger tells the rest.
std::string Packs::file_fits(size_t file, const Node& was, Node& is) {
    const std::string name = lower(path(file));
    if (kind_of(name) == Kind::kFixed) return entry_fits(Kind::kFixed, was, is);
    const bool models = name == "nud_pack_00.pac", textures = name == "tex_pack_00.nut";
    const Kind k = kind_of(name);
    const uint32_t size = size_of(is);
    if (size <= was.size) return "";
    uint64_t room = room_of(k);
    if (k == Kind::kTextures) room = std::min<uint64_t>(room, kModelRoom);  // they pass through that area
    if (room && pad(size) > room) return "it is " + kb(pad(size) - room) + " too large for the game's memory";
    if (!models && !textures) return "";
    // These two stay in the areas all the time, so every mission has to have room for them.
    read_fpcs();
    uint32_t count = 0, most = 0;
    const uint32_t m = models ? size_of(is) : start_size("nud_pack_00.pac", nullptr);
    uint32_t t = start_size("tex_pack_00.nut", &count);
    if (textures) t = pad(size_of(is)), count = texture_count(is);
    std::string where, why;
    for (Fpc& f : fpcs_) {
        uint32_t left = 0;
        const std::string s = areas(f, f.disc, m, t, count, &left);
        if (s.empty() || (!why.empty() && left <= most)) continue;
        why = s;
        where = path(f.file);
        most = left;
    }
    return why.empty() ? "" : "with it, " + why + " in " + where;
}

void Packs::apply(size_t change, const Place& p) {
    Node& root = now(p.file);
    const std::string at = place(p.file, p.at);
    const auto refuse = [&](const std::string& why) {
        // The same reason for each copy, and for the file itself, is one line: the file's, if it has it.
        for (No& n : no_) {
            if (n.change != change || n.why != why) continue;
            if (p.copy) n.more++;
            else n.at.clear();
            return;
        }
        no_.push_back({change, p.copy ? at : "", why, 0});
    };
    const bool fpc = ends(lower(path(p.file)), ".fpc");
    Fpc* const pack = fpc ? fpc_of(p.file) : nullptr;
    // The part of the tree that this can change, to go back to: the entry of an .fpc, or a file.
    Node* const top = pack && !p.at.empty() && open(root, true) && p.at[0] < root.in.size() ? &root.in[p.at[0]] : &root;
    const Node saved = *top;

    Node* was = pack ? &pack->disc : &disc_.try_emplace(p.file, of_disc(p.file)).first->second;  // the same place on the disc
    Node* is = &root;
    long base = -1;  // the change that has the pack around it: its entry is not one that loses
    for (size_t i = 0; i < p.at.size(); i++) {
        if (!(fpc && i == 0 ? open(*was, true) : open_entry(*was)) || !open(*is, was->fpc)) {
            *top = saved;
            return refuse(i ? "entry " + std::to_string(p.at[i - 1]) + " is not a pack" : "the file is not a pack that can be opened");
        }
        const uint32_t n = p.at[i];
        if (n >= was->in.size() || n >= is->in.size()) {
            const size_t has = was->in.size();
            *top = saved;
            return refuse("the pack has no entry " + std::to_string(n) + ": it has " + std::to_string(has) +
                          (has ? ", from 0 to " + std::to_string(has - 1) : ""));
        }
        base = is->by;
        was = &was->in[n];
        is = &is->in[n];
    }
    if (!p.at.empty() && !was->size) {
        *top = saved;
        return refuse("the entry is empty on the disc, so the game has no use for it");
    }

    std::set<size_t> gone;
    changes_in(*is, gone);
    if (base >= 0) gone.erase((size_t)base);
    const uint32_t block_at = is->block_at;
    *is = of_mod(change);
    is->block_at = block_at;
    std::string why = shape(*was, *is, fpc && p.at.empty());
    if (why.empty()) {
        if (!pack) {
            if (!fpc) why = file_fits(p.file, of_disc(p.file), root);
        } else {
            const std::vector<Kind>& k = kinds(*pack);
            for (uint32_t i = 0; i < k.size() && why.empty(); i++) {
                if (!p.at.empty() && i != p.at[0]) continue;
                why = entry_fits(k[i], pack->disc.in[i], root.in[i]);
                if (why.empty()) why = p.at.empty() ? shape(pack->disc.in[i], root.in[i], false) : "";
                if (!why.empty() && p.at.empty()) why = "entry " + std::to_string(i) + ": " + why;
            }
        }
    }
    if (!why.empty()) {
        *top = saved;
        return refuse(why);
    }
    for (const size_t g : gone)
        if (w_.changes[g].mod != w_.changes[change].mod) (p.copy ? lost_in_copies_ : w_.lost).push_back({g, change, at});
}

// ---- what fits ----

// The size of a file that the game keeps in memory from its start, as it is with the mods.
uint32_t Packs::start_size(const char* name, uint32_t* count) {
    for (size_t i = 0; i < w_.disc.size(); i++) {
        if (path(i) != name) continue;
        const auto it = now_.find(i);
        const Node n = it == now_.end() ? of_disc(i) : it->second;
        if (count) *count = texture_count(n);
        return pad(size_of(n));
    }
    return 0;
}

// Whether the entries of one .fpc fit in the game's memory areas together. The models go one after
// the other. A texture file goes to the free part behind them before its textures move to their own
// area, so it must fit there too. "" if all fit; `over` gets the largest number of bytes too many.
std::string Packs::areas(Fpc& f, const Node& root, uint32_t models, uint32_t textures, uint32_t count, uint32_t* over) {
    const std::vector<Kind>& k = kinds(f);
    uint64_t sum[(int)Kind::kFixed + 1] = {}, behind = 0;
    sum[(int)Kind::kModels] = models;
    sum[(int)Kind::kTextures] = textures;
    for (size_t i = 0; i < k.size(); i++) {
        const uint32_t size = pad(size_of(root.in[i]));
        if (k[i] == Kind::kTextures) {
            behind = std::max(behind, sum[(int)Kind::kModels] + size);
            count += texture_count(root.in[i]);
        }
        sum[(int)k[i]] += size;
    }
    std::string why;
    uint64_t most = 0;
    const auto check = [&](uint64_t has, uint64_t room, const std::string& what) {
        if (has <= room + most) return;
        most = has - room;
        why = "the " + what + " are " + kb(most) + " too large for the game's memory";
    };
    check(sum[(int)Kind::kModels], kModelRoom, "models");
    check(behind, kModelRoom, "models and textures");
    check(sum[(int)Kind::kTextures], kTextureRoom, "textures");
    check(sum[(int)Kind::kMotions], kMotionRoom, "motions");
    check(sum[(int)Kind::kSoundTables], kSoundTableRoom, "sound tables");
    check(sum[(int)Kind::kSamples], kSampleRoom, "sounds");
    if (sum[(int)Kind::kCollision] > kCollisionRoom + most) {
        most = sum[(int)Kind::kCollision] - kCollisionRoom;
        why = "the collision data is " + kb(most) + " too large for the game's memory";
    }
    if (why.empty() && count > kTextureCount)
        why = "there are " + std::to_string(count) + " textures, and the game has room for " + std::to_string(kTextureCount), most = 1;
    if (over) *over = (uint32_t)std::min<uint64_t>(most, 0xFFFFFFFF);
    return why;
}

// A mission whose entries do not fit together keeps the disc's data, all of it: a model without its
// textures would be wrong too.
void Packs::check_areas() {
    uint32_t count = 0;
    const uint32_t models = start_size("nud_pack_00.pac", nullptr), textures = start_size("tex_pack_00.nut", &count);
    for (auto it = now_.begin(); it != now_.end();) {
        Fpc* const f = ends(lower(path(it->first)), ".fpc") ? fpc_of(it->first) : nullptr;
        std::set<size_t> in;
        changes_in(it->second, in);
        std::set<size_t> texts;
        texts_in(it->second, texts);  // they change no size
        const std::string why = f && in != texts ? areas(*f, it->second, models, textures, count, nullptr) : "";
        if (why.empty()) {
            ++it;
            continue;
        }
        for (const size_t c : in)
            w_.refused.push_back({c, path(it->first) + " keeps the disc's data: with the mods, " + why});
        it = now_.erase(it);
    }
}

// What is larger than on the disc, where nothing here can tell if the game has room.
void Packs::warn_larger() {
    struct Seen { std::string text; int more = 0; };
    std::map<size_t, Seen> seen;
    const auto warn = [&](const Node& n, const std::string& text) {
        std::set<size_t> in;
        changes_in(n, in);
        for (const size_t c : in) {
            Seen& s = seen[c];
            if (s.text.empty()) s.text = text;
            else s.more++;
        }
    };
    for (const auto& [file, root] : now_) {
        const std::string name = lower(path(file));
        const uint32_t was = w_.disc[file].size;
        if (!ends(name, ".fpc")) {
            if (starts(name, "bgm/") || starts(name, "movie/") || size_of(root) <= was) continue;  // those are read in pieces
            warn(root, "it is " + kb(size_of(root) - was) + " larger than the disc's, and the loader cannot check if " +
                           (room_of(kind_of(name)) ? "a versus match has room for it" : "the game has room for it"));
            continue;
        }
        Fpc* const f = fpc_of(file);
        if (!f || !root.opened) continue;  // not opened: everything for it was refused
        std::set<size_t> in, texts;
        changes_in(root, in);
        texts_in(root, texts);
        if (in == texts) continue;  // they change no size
        const std::vector<Kind>& k = kinds(*f);
        for (uint32_t i = 0; i < k.size(); i++) {
            const uint32_t a = f->disc.in[i].size, b = size_of(root.in[i]);
            if (b <= a || (k[i] != Kind::kHeap && k[i] != Kind::kTextures && k[i] != Kind::kSamples)) continue;
            warn(root.in[i], "in " + place(file, {i}) + ", the " + name_of(k[i]) + (k[i] == Kind::kHeap ? " is " : " are ") + kb(b - a) + " larger than the disc's, and the loader cannot " +
                                 (k[i] == Kind::kHeap ? "check if the game has room for it" : "count everything that shares the game's memory with them"));
        }
    }
    for (const auto& [change, s] : seen)
        w_.warned.push_back({change, s.text + (s.more ? " (" + std::to_string(s.more) + " more like this)" : "")});
}

// ---- the text ----

// What the game shows of a text, from its code and from the longest of its own texts there
// (docs/dev/text.md, "Limits"). The widths are mod_text::Shape's.
Packs::Shown Packs::shown(const std::string& path, bool in_fpc) {
    if (starts(path, "fpc/s_")) return in_fpc ? Shown{"a cutscene", 3, 376} : Shown{"the talk box", 3, 214};
    if (starts(path, "fpc/b")) return {"a briefing", 4, 346};
    if (starts(path, "movie/")) return {"a film", 2, 447};
    if (starts(path, "fpc/res")) return {"the results", 0, 399};
    return {"the menus", 0, 466};
}

// The text tables in the .fpc files of the disc: entries of entries, some of them in an entry that
// is made like an .fpc.
const std::vector<Packs::Table>& Packs::tables() {
    if (tables_read_) return tables_;
    tables_read_ = true;
    read_fpcs();
    for (Fpc& f : fpcs_)
        for (uint32_t i = 0; i < f.disc.in.size(); i++) {
            std::vector<uint32_t> at{i};
            find_tables(f.file, f.disc.in[i], at, false);
        }
    return tables_;
}

void Packs::find_tables(size_t file, Node& n, std::vector<uint32_t>& at, bool in_fpc) {
    uint8_t h[4];
    if (n.size < kHead || at.size() > 4 || !read(n, 0, h, 4)) return;
    if (!memcmp(h, "SELT", 4)) {
        Table t{file, at, n.size, {}, shown(lower(path(file)), in_fpc)};
        std::vector<uint8_t> b(n.size);
        if (read(n, 0, b.data(), n.size) && mod_text::read(b, t.rows)) tables_.push_back(std::move(t));
        return;
    }
    if ((memcmp(h, "NPAC", 4) && be32(h) > kMaxInFpc) || !open_entry(n)) return;
    for (uint32_t i = 0; i < n.in.size(); i++) {
        at.push_back(i);
        find_tables(file, n.in[i], at, in_fpc || n.fpc);
        at.pop_back();
        if (magic(n.in[i]) == "NUDC") return;  // models, up to hundreds of them
    }
}

void Packs::read_texts() {
    for (size_t i = 0; i < w_.changes.size(); i++) {
        const Change& c = w_.changes[i];
        if (c.file != kNoFile) continue;
        if (!ends(lower(c.rel), ".txt")) {
            w_.refused.push_back({i, "it is not a .txt file"});
            continue;
        }
        std::string s(c.size, '\0');
        std::vector<mod_text::Text> texts;
        std::vector<mod_text::Problem> problems;
        if (c.size > (4u << 20)) problems.push_back({0, "it is larger than 4 MB"});
        else if (!w_.read_mod(i, 0, s.data(), c.size)) problems.push_back({0, "it cannot be read"});
        else mod_text::parse(s, texts, problems);
        for (const mod_text::Problem& p : problems) w_.refused.push_back({i, (p.line ? "line " + std::to_string(p.line) + ": " : "") + p.why});
        std::vector<Text>& mine = texts_[c.mod];
        for (mod_text::Text& t : texts) {
            const auto twin = std::find_if(mine.begin(), mine.end(), [&](const Text& x) { return x.change != i && x.text.key == t.key && x.text.file == t.file; });
            if (twin != mine.end())
                w_.refused.push_back({i, "line " + std::to_string(t.line) + ": " + w_.changes[twin->change].rel + " has " + t.key + " too"});
            else mine.push_back({i, std::move(t)});
        }
    }
}

// The texts of one mod, over what the mods before it and its own files have made of the tables.
void Packs::apply_texts(int mod) {
    const auto mine = texts_.find(mod);
    if (mine == texts_.end()) return;
    std::map<std::pair<std::string, std::string>, Text*> by_key;
    for (Text& t : mine->second) by_key[{t.text.file, t.text.key}] = &t;
    for (const Table& t : tables()) {
        const std::string file = lower(path(t.file));
        std::map<size_t, Text*> in;
        for (size_t i = 0; i < t.rows.size(); i++) {
            const mod_text::Row& r = t.rows[i];
            if (r.key.empty() || r.own.empty()) continue;
            for (const std::string& scope : {std::string(), file}) {  // the second counts more
                const auto it = by_key.find({scope, r.key});
                if (it == by_key.end()) continue;
                it->second->found = true;
                in[i] = it->second;
            }
        }
        if (!in.empty()) put_texts(t, in);
    }
    for (const Text& t : mine->second)
        if (!t.found)
            w_.refused.push_back({t.change, "line " + std::to_string(t.text.line) + ": " + (t.text.file.empty() ? "the game" : t.text.file) +
                                                " has no text with the key " + t.text.key});
}

void Packs::put_texts(const Table& t, const std::map<size_t, Text*>& in) {
    Node* n = &now(t.file);
    const Node saved = *n;
    std::vector<uint8_t> b;
    std::vector<mod_text::Row> rows;
    long base = -1;  // the change that has the table now
    const auto refuse = [&](const std::string& why) {
        now(t.file) = saved;
        std::set<size_t> told;  // once for each file with a text for this table
        for (const auto& [i, x] : in)
            if (told.insert(x->change).second) w_.refused.push_back({x->change, "its texts for " + place(t.file, t.at) + ": " + why});
    };
    bool ok = open(*n, true);
    for (size_t i = 0; ok && i < t.at.size(); i++) {
        ok = t.at[i] < n->in.size();
        if (!ok) break;
        n = &n->in[t.at[i]];
        if (i + 1 < t.at.size()) ok = open_entry(*n);
    }
    if (ok) {
        b.resize(n->size);
        base = n->by;
        // An earlier mod's table can have other rows. The keys are what the game looks for.
        ok = read(*n, 0, b.data(), n->size) && mod_text::read(b, rows) && rows.size() == t.rows.size();
        for (size_t i = 0; ok && i < rows.size(); i++) ok = rows[i].key == t.rows[i].key;
    }
    if (!ok) return refuse("the table that a mod has put there is not like the disc's");

    std::map<size_t, const mod_text::Text*> change;
    for (const auto& [i, x] : in) change[i] = &x->text;
    uint32_t needs = 0;
    MadeTable made;
    made.bytes = mod_text::build(b, rows, change, t.size, needs);
    if (made.bytes.empty()) return refuse("they are " + kb(needs - t.size) + " too large together");
    if (n->from == Part::kBytes) {
        made.texts = made_[n->of].texts;
        made.from = made_[n->of].from;
    } else if (base >= 0) {
        made.from.insert((size_t)base);
    }
    for (const auto& [i, x] : in) {
        const auto [it, fresh] = made.texts.try_emplace(x->text.key, x->change);
        if (!fresh && w_.changes[it->second].mod != w_.changes[x->change].mod)
            w_.lost.push_back({it->second, x->change, "the text " + x->text.key});
        it->second = x->change;
    }
    // A change is in the table as long as one of its texts is.
    std::set<size_t> texts;
    for (const auto& [key, c] : made.texts) texts.insert(c);
    for (auto it = made.from.begin(); it != made.from.end();)
        it = w_.changes[*it].file == kNoFile && !texts.count(*it) ? made.from.erase(it) : std::next(it);
    made.from.insert(texts.begin(), texts.end());

    for (const auto& [i, x] : in) {
        if (x->told) continue;
        const mod_text::Shape is = mod_text::shape(x->text.codes), was = mod_text::shape(t.rows[i].own);
        const int rows_shown = std::max(t.shown.rows, was.rows);
        std::string note;
        if (is.rows > rows_shown)
            note = "it has " + std::to_string(is.rows) + " rows, and " + (t.shown.rows ? std::string(t.shown.where) + " shows " : "the game's own text in " + std::string(t.shown.where) + " has ") + std::to_string(rows_shown);
        else if (is.width > t.shown.width)
            note = "a row is " + std::to_string((is.width * 100 + t.shown.width - 1) / t.shown.width - 100) + "% longer than the longest of the game in " +
                   t.shown.where + ", so it can go over the edge";
        if (note.empty()) continue;
        x->told = true;
        w_.noted.push_back({x->change, "line " + std::to_string(x->text.line) + ": " + note});
    }

    Node table;
    table.from = Part::kBytes;
    table.of = made_.size();
    table.size = t.size;
    table.by = (long)in.begin()->second->change;
    table.block_at = n->block_at;
    made_.push_back(std::move(made));
    *n = std::move(table);
}

void Packs::run() {
    struct Step {
        size_t change;
        int order;  // within one mod: copies, then what it names itself, from the whole to the parts
        Place place;
    };
    std::vector<Step> steps;
    std::set<std::pair<int, std::string>> named;
    for (size_t i = 0; i < w_.changes.size(); i++) {
        const Change& c = w_.changes[i];
        if (c.file == kNoFile) continue;  // read_texts
        std::vector<uint32_t> at;
        if (!c.inside.empty()) {
            const std::string name = lower(path(c.file));
            if (!ends(name, ".pac") && !ends(name, ".fpc")) {
                w_.refused.push_back({i, path(c.file) + " is not a file with entries"});
                continue;
            }
            if (!numbers(c.inside, at)) {
                w_.refused.push_back({i, "its name is not the number of an entry"});
                continue;
            }
            if (!named.insert({c.mod, place(c.file, at)}).second) {
                w_.refused.push_back({i, "the mod has this entry twice"});
                continue;
            }
        }
        steps.push_back({i, 1 + (int)at.size(), {c.file, at, false}});
        const Copies& copies = copies_of(c.file);
        if (copies.twin >= 0) {
            w_.refused.push_back({i, "in " + place(copies.places[0].first, {copies.places[0].second}) +
                                         ": it can be a copy of this file or of " + path((size_t)copies.twin) +
                                         ", which is the same. To change it, name that entry"});
            continue;
        }
        for (const auto& [fpc, entry] : copies.places) {
            Place p{fpc, {entry}, true};
            p.at.insert(p.at.end(), at.begin(), at.end());
            steps.push_back({i, 0, std::move(p)});
        }
    }
    std::stable_sort(steps.begin(), steps.end(), [&](const Step& a, const Step& b) {
        const int x = w_.changes[a.change].mod, y = w_.changes[b.change].mod;
        if (x != y) return x < y;
        if (a.order != b.order) return a.order < b.order;
        return a.order == 0 && a.place.at.size() < b.place.at.size();
    });
    read_texts();
    size_t step = 0;
    const int mods = w_.changes.empty() ? 0 : w_.changes.back().mod + 1;
    for (int mod = 0; mod < mods; mod++) {
        for (; step < steps.size() && w_.changes[steps[step].change].mod == mod; step++) apply(steps[step].change, steps[step].place);
        apply_texts(mod);
    }
    for (const No& n : no_) {
        const std::string more = !n.at.empty() && n.more ? " and " + std::to_string(n.more) + " more" : "";
        w_.refused.push_back({n.change, (n.at.empty() ? "" : "in " + n.at + more + ": ") + n.why});
    }
    w_.lost.insert(w_.lost.end(), lost_in_copies_.begin(), lost_in_copies_.end());  // the loader tells the first for each two
    check_areas();
    warn_larger();
    for (const auto& [file, root] : now_) {
        std::set<size_t> in;
        changes_in(root, in);
        if (in.empty()) continue;
        Made m{file, {}, {}};
        emit(root, m.parts);
        std::set<size_t> texts;
        texts_in(root, texts);
        m.also.assign(texts.begin(), texts.end());
        w_.made.push_back(std::move(m));
    }
}

const bool s_set = [] {
    set_maker([](Work& w) { Packs(w).run(); }, "text");
    return true;
}();

}  // namespace
