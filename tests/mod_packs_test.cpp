// What src/mod_packs.cpp makes of mods that change entries of the packed files or the text, and what it
// refuses, on a small disc made up here. Nothing in it is from the game's disc.
//   ninja -C build sfassault_packs_test, then build/sfassault_packs_test
#include "mods_pack.h"
#include "../src/mod_text.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include <random>

using namespace mods;
using Bytes = std::vector<uint8_t>;

static int g_bad;
#define CHECK(x) do { if (!(x)) { printf("line %d: %s\n", __LINE__, #x); g_bad++; } } while (0)

static void put(Bytes& b, uint32_t v) { for (int s = 24; s >= 0; s -= 8) b.push_back((uint8_t)(v >> s)); }
static Bytes data(const char* magic, size_t size, uint8_t seed) {
    Bytes b(size);
    for (size_t i = 0; i < size; i++) b[i] = (uint8_t)(seed + i * 7);
    memcpy(b.data(), magic, std::min(size, strlen(magic)));
    return b;
}
static Bytes textures(size_t size, uint8_t seed, uint16_t count) {
    Bytes b = data("NUTC", size, seed);
    b[6] = (uint8_t)(count >> 8), b[7] = (uint8_t)count;
    return b;
}
static void block(Bytes& b, const Bytes* d, uint32_t number) {
    for (const char c : {'N', 'P', 'A', 'C'}) b.push_back((uint8_t)c);
    const uint32_t size = d ? (uint32_t)d->size() : 0, room = (size + 31) / 32 * 32;
    put(b, d ? 32 + room : 0);
    put(b, size);
    put(b, number);
    b.resize(b.size() + 16);
    if (d) b.insert(b.end(), d->begin(), d->end());
    b.resize(b.size() + room - size);
}
static Bytes pac(const std::vector<Bytes>& in, uint32_t last = 0) {
    Bytes b;
    for (size_t i = 0; i < in.size(); i++) block(b, &in[i], (uint32_t)i);
    block(b, nullptr, last);
    return b;
}
static Bytes fpc(const std::vector<Bytes>& in) {
    Bytes b;
    put(b, (uint32_t)in.size());
    uint32_t at = ((uint32_t)in.size() * 4 + 8 + 31) / 32 * 32;
    const uint32_t first = at;
    for (const Bytes& d : in) {
        put(b, at);
        at += 32 + ((uint32_t)d.size() + 31) / 32 * 32;
    }
    put(b, at);
    b.resize(first);
    const Bytes c = pac(in, 0xFFFFFFFF);
    b.insert(b.end(), c.begin(), c.end());
    return b;
}

struct Disc {
    std::vector<DiscFile> files;
    std::vector<Bytes> bytes;
    void add(const std::string& path, Bytes b) {
        files.push_back({path, (uint32_t)files.size() + 1, 0, (uint32_t)b.size()});
        bytes.push_back(std::move(b));
    }
    const Bytes& operator[](const std::string& path) const {
        for (size_t i = 0; i < files.size(); i++)
            if (files[i].path == path) return bytes[i];
        printf("no file %s\n", path.c_str());
        abort();
    }
};

struct Result {
    std::map<std::string, Bytes> made;
    std::string refused, warned, lost, noted;  // one line each
    std::vector<size_t> also;           // of all files, by the place in the list of the mods' files
    bool has(const std::string& p) const { return made.count(p) != 0; }
};
struct File {
    int mod;
    std::string rel;
    Bytes bytes;
};

static Result run(const Disc& disc, const std::vector<File>& files) {
    const DiscPaths paths(disc.files);
    std::vector<Change> changes;
    std::vector<const Bytes*> from;
    for (const File& f : files) {
        std::string inside;
        const bool own = f.rel.rfind("text/", 0) == 0;
        const long i = own ? 0 : paths.find(f.rel, inside);
        if (i < 0) { printf("no file %s on the disc\n", f.rel.c_str()); g_bad++; continue; }
        changes.push_back({f.mod, own ? kNoFile : (size_t)i, inside, (uint32_t)f.bytes.size(), f.rel});
        from.push_back(&f.bytes);
    }
    bool outside = false;
    const auto read = [&](const Bytes& b, uint32_t at, void* dst, uint32_t n) {
        if ((uint64_t)at + n > b.size()) return outside = true, false;
        memcpy(dst, b.data() + at, n);
        return true;
    };
    Work w{disc.files, changes,
           [&](size_t f, uint32_t at, void* dst, uint32_t n) { return read(disc.bytes[f], at, dst, n); },
           [&](size_t c, uint32_t at, void* dst, uint32_t n) { return read(*from[c], at, dst, n); },
           {}, {}, {}, {}, {}};
    maker()(w);
    CHECK(!outside);
    Result r;
    for (const Made& m : w.made) {
        const uint64_t size = made_size(w, m);
        CHECK(size && !r.has(disc.files[m.file].path));
        if (!size) continue;
        Bytes b;
        for (const Part& p : m.parts) {
            const Bytes& s = p.from == Part::kBytes ? p.bytes : p.from == Part::kDisc ? disc.bytes[p.of] : *from[p.of];
            b.insert(b.end(), s.begin() + p.at, s.begin() + p.at + p.size);
        }
        CHECK(b.size() == size);
        r.made[disc.files[m.file].path] = std::move(b);
        r.also.insert(r.also.end(), m.also.begin(), m.also.end());
    }
    for (const Work::Note& n : w.refused) r.refused += changes[n.change].rel + ": " + n.text + "\n";
    for (const Work::Note& n : w.warned) r.warned += changes[n.change].rel + ": " + n.text + "\n";
    for (const Work::Note& n : w.noted) r.noted += changes[n.change].rel + ": " + n.text + "\n";
    for (const Work::Lost& l : w.lost) r.lost += l.place + " " + std::to_string(l.change) + ">" + std::to_string(l.to) + "\n";
    return r;
}
static bool says(const std::string& s, const char* part) {
    if (s.find(part) != std::string::npos) return true;
    printf("not said: %s\n  it says: %s\n", part, s.c_str());
    return false;
}

// The entries of the first mission, and of one with little room left.
static const Bytes model = data("NUDC", 1000, 1), model2 = data("NUDC", 64, 2), larger = data("NUDC", 5000, 3),
                   hit = data("hit!", 90, 4), shot = data("shot", 0x620, 5), heap = data("heap", 333, 6), other = data("????", 200, 7),
                   twin = data("same", 77, 8), chd = data("CHDp", 90, 12), cbd = data("\1\2\3\4", 700, 13), tex = textures(3000, 9, 5);
static const std::vector<Bytes> pack31 = {model, Bytes(), model2};

static std::vector<Bytes> mission1() { return {other, tex, pac(pack31), pac({hit, hit}), shot, heap, twin, chd, cbd}; }
static std::vector<Bytes> mission2() {
    return {textures(100, 1, 1), pac({data("NUDC", 0x4CC000 - 20000, 11)}), textures(100, 2, 1), pac(pack31)};
}
static Disc make_disc() {
    Disc d;
    d.add("nud_pack_00.pac", pac({model2, model2}));
    d.add("tex_pack_00.nut", textures(64, 20, 2));
    d.add("nud_pack_31.pac", pac(pack31));
    d.add("nud_pack_40.pac", pac({data("NUDC", 50, 40)}));
    d.add("hit_pack_20.pac", pac({hit, hit}));
    d.add("tex_pack_31.nut", tex);
    d.add("_vs_shot.bin", shot);
    d.add("sh_epdata01.bin", heap);
    d.add("map_data_18.dat", twin);
    d.add("map_data_24.dat", twin);
    d.add("se/a.chd", chd);
    d.add("se/a.cbd", cbd);
    d.add("bgm/a.dsp", data("tune", 500, 30));
    d.add("fpc/s_01_01.fpc", fpc(mission1()));
    d.add("fpc/s_02_01.fpc", fpc(mission2()));
    d.add("fpc/s_03_01.fpc", fpc({}));
    return d;
}

static void test_entries(const Disc& d) {
    CHECK(run(d, {}).made.empty());
    // An entry replaced by itself gives the disc's bytes, in the file and in each copy.
    Result r = run(d, {{0, "nud_pack_31.pac/2.bin", model2}});
    CHECK(r.made.size() == 3 && r.refused.empty() && r.warned.empty() && r.lost.empty());
    for (const auto& [path, b] : r.made) CHECK(b == d[path]);

    const std::vector<Bytes> changed = {larger, Bytes(), model2};
    std::vector<Bytes> m1 = mission1(), m2 = mission2();
    m1[2] = pac(changed), m2[3] = pac(changed);
    r = run(d, {{0, "NUD_pack_31.PAC/00.my model.bin", larger}});
    CHECK(r.made.size() == 3 && r.refused.empty());
    CHECK(r.made["nud_pack_31.pac"] == pac(changed) && r.made["fpc/s_01_01.fpc"] == fpc(m1) && r.made["fpc/s_02_01.fpc"] == fpc(m2));

    // A file as a whole goes to its copies too.
    r = run(d, {{0, "nud_pack_31.pac", pac(changed)}});
    CHECK(r.made.size() == 3 && r.made["nud_pack_31.pac"] == pac(changed) && r.made["fpc/s_01_01.fpc"] == fpc(m1));
    r = run(d, {{0, "bgm/a.dsp", data("tune", 9000, 1)}});
    CHECK(r.made.size() == 1 && r.warned.empty() && r.made["bgm/a.dsp"].size() == 9000);

    // An entry named by its place in an .fpc changes only there, and counts more than a copy.
    m1 = mission1();
    m1[2] = pac({larger, Bytes(), model2});
    r = run(d, {{0, "fpc/s_01_01.fpc/2/0.bin", larger}});
    CHECK(r.made.size() == 1 && r.made["fpc/s_01_01.fpc"] == fpc(m1));
    r = run(d, {{0, "fpc/s_01_01.fpc/2/0.bin", larger}, {0, "nud_pack_31.pac/0.bin", model2}});
    CHECK(r.made.size() == 3 && r.made["fpc/s_01_01.fpc"] == fpc(m1) && r.lost.empty());
    // The whole entry first, then what is in it.
    m1[2] = pac({larger, model2, larger});
    r = run(d, {{0, "fpc/s_01_01.fpc/2/0.bin", larger}, {0, "fpc/s_01_01.fpc/2.pac", pac({model2, model2, larger})}});
    CHECK(r.made["fpc/s_01_01.fpc"] == fpc(m1) && r.refused.empty());
}

static void test_order(const Disc& d) {
    // Different entries of one pack: both.
    Result r = run(d, {{0, "nud_pack_31.pac/0.bin", larger}, {1, "nud_pack_31.pac/2.bin", model}});
    CHECK(r.lost.empty() && r.made["nud_pack_31.pac"] == pac({larger, Bytes(), model}));
    // The same one: the later mod's, and one line for the file before those for its copies.
    r = run(d, {{0, "nud_pack_31.pac/0.bin", larger}, {1, "nud_pack_31.pac/0.x", model2}});
    CHECK(r.lost.rfind("nud_pack_31.pac/0 0>1\n", 0) == 0 && r.made["nud_pack_31.pac"] == pac({model2, Bytes(), model2}));
    // A later mod's change of a file counts more than an earlier one's of its copy.
    r = run(d, {{0, "fpc/s_01_01.fpc/2/0.bin", larger}, {1, "nud_pack_31.pac/0.bin", model2}});
    std::vector<Bytes> m1 = mission1();
    m1[2] = pac({model2, Bytes(), model2});
    CHECK(says(r.lost, "fpc/s_01_01.fpc/2/0 0>1") && r.made["fpc/s_01_01.fpc"] == fpc(m1));
    // A whole pack is the base for later mods, and takes the place of earlier ones' entries.
    const Bytes whole = pac({model2, model2, model2});
    r = run(d, {{0, "nud_pack_31.pac", whole}, {1, "nud_pack_31.pac/0.bin", larger}});
    CHECK(r.lost.empty() && r.made["nud_pack_31.pac"] == pac({larger, model2, model2}));
    r = run(d, {{0, "nud_pack_31.pac/0.bin", larger}, {1, "nud_pack_31.pac", whole}});
    CHECK(says(r.lost, "nud_pack_31.pac 0>1") && r.made["nud_pack_31.pac"] == whole);
    m1 = mission1();
    m1[0] = Bytes(100);
    r = run(d, {{0, "fpc/s_01_01.fpc", fpc(m1)}, {1, "nud_pack_31.pac/0.bin", larger}});
    m1[2] = pac({larger, Bytes(), model2});
    CHECK(r.made["fpc/s_01_01.fpc"] == fpc(m1));
}

static void test_refused(const Disc& d) {
    const auto no = [&](const char* rel, Bytes b, const char* why) {
        const Result r = run(d, {{0, rel, std::move(b)}});
        return says(r.refused, why) && r.made.empty();
    };
    CHECK(no("nud_pack_31.pac/3.bin", model, "no entry 3: it has 3, from 0 to 2"));
    CHECK(run(d, {{0, "nud_pack_31.pac/3.bin", model}}).refused == "nud_pack_31.pac/3.bin: the pack has no entry 3: it has 3, from 0 to 2\n");
    CHECK(no("nud_pack_31.pac/99999.bin", model, "no entry 99999"));
    CHECK(no("nud_pack_31.pac/1.bin", model, "empty on the disc"));
    CHECK(no("nud_pack_31.pac/0/1.bin", model, "entry 0 is not a pack"));
    for (const char* rel : {"nud_pack_31.pac/a.bin", "nud_pack_31.pac/.bin", "nud_pack_31.pac/-1.bin", "nud_pack_31.pac/123456.bin",
                            "fpc/s_01_01.fpc/2x/0.bin", "fpc/s_01_01.fpc/2.pac/0.bin"})
        CHECK(no(rel, model, "not the number of an entry"));
    CHECK(no("tex_pack_31.nut/0.bin", model, "not a file with entries"));
    CHECK(no("fpc/s_03_01.fpc/0.bin", model, "it has 0"));
    CHECK(no("nud_pack_31.pac/0.bin", data("PNG", 100, 1), "not a model"));
    CHECK(no("fpc/s_01_01.fpc/1.nut", model, "not a texture file"));
    CHECK(no("nud_pack_31.pac", model, "it is not a pack"));
    CHECK(no("nud_pack_31.pac", pac({model, model}), "it has 2 entries, and the disc's has 3"));
    CHECK(no("_vs_shot.bin", Bytes(0x621), "must have the size"));
    CHECK(no("_vs_shot.bin", Bytes(0x61F), "must have the size"));
    CHECK(no("fpc/s_01_01.fpc/0.bin", Bytes(201), "is not known"));
    std::vector<Bytes> m1 = mission1();
    m1.pop_back();
    CHECK(no("fpc/s_01_01.fpc", fpc(m1), "it has 8 entries"));
    m1 = mission1();
    m1[4].push_back(0);
    CHECK(no("fpc/s_01_01.fpc", fpc(m1), "entry 4: it must have the size"));
    CHECK(no("fpc/s_01_01.fpc", data("????", 5000, 1), "it is not a pack"));
    CHECK(no("nud_pack_00.pac/0.bin", data("NUDC", 60000, 1), "in fpc/s_02_01.fpc"));

    Result r = run(d, {{0, "_vs_shot.bin", Bytes(0x620)}, {0, "nud_pack_31.pac/0.bin", larger}, {0, "nud_pack_31.pac/00.bin", larger}});
    CHECK(says(r.refused, "has this entry twice") && r.has("_vs_shot.bin") && r.has("fpc/s_01_01.fpc"));
    // Two files of the disc that are the same: the copy could be of either.
    r = run(d, {{0, "map_data_18.dat", Bytes(77)}});
    CHECK(says(r.refused, "or of map_data_24.dat") && r.made.size() == 1);
    CHECK(run(d, {{0, "fpc/s_01_01.fpc/6.dat", Bytes(77)}}).made.size() == 1);
}

static void test_room(const Disc& d) {
    // Too large for one mission: that one keeps the disc's data, and the other has the change.
    Result r = run(d, {{0, "nud_pack_31.pac/0.bin", data("NUDC", 40000, 1)}, {1, "nud_pack_31.pac/2.bin", model}});
    CHECK(says(r.refused, "nud_pack_31.pac/0.bin: fpc/s_02_01.fpc keeps the disc's data: with the mods, the models"));
    CHECK(says(r.refused, "nud_pack_31.pac/2.bin: fpc/s_02_01.fpc keeps"));
    CHECK(!r.has("fpc/s_02_01.fpc") && r.has("fpc/s_01_01.fpc") && r.has("nud_pack_31.pac"));
    // Exactly full, and one block more.
    const uint32_t used = (uint32_t)(d["nud_pack_00.pac"].size() + pac({data("NUDC", 0x4CC000 - 20000, 11)}).size() + pac(pack31).size());
    const uint32_t most = 0x4CC000 - (used + 31) / 32 * 32 + 1024;  // the entry has a block of 1024 now
    CHECK(run(d, {{0, "fpc/s_02_01.fpc/3/0.bin", data("NUDC", most, 1)}}).has("fpc/s_02_01.fpc"));
    CHECK(!run(d, {{0, "fpc/s_02_01.fpc/3/0.bin", data("NUDC", most + 1, 1)}}).has("fpc/s_02_01.fpc"));
    // Textures pass through the free part of the models' area.
    r = run(d, {{0, "fpc/s_02_01.fpc/2.nut", textures(30000, 1, 1)}});
    CHECK(says(r.refused, "models and textures are") && r.made.empty());
    r = run(d, {{0, "fpc/s_01_01.fpc/1.nut", textures(3000, 1, 0x3FF)}});
    CHECK(says(r.refused, "1025 textures") && r.made.empty());
    r = run(d, {{0, "fpc/s_01_01.fpc/3/0.bin", Bytes(0x140000)}});
    CHECK(says(r.refused, "collision data is") && r.made.empty());
    // Where the room is not known, a warning.
    r = run(d, {{0, "sh_epdata01.bin", Bytes(334)}});
    CHECK(r.made.size() == 2 && says(r.warned, "cannot check if the game has room"));
    r = run(d, {{0, "fpc/s_01_01.fpc/1.nut", textures(4000, 1, 1)}});
    CHECK(r.made.size() == 1 && says(r.warned, "the textures are 1000 bytes larger"));
    r = run(d, {{0, "se/a.chd", data("CHDp", 0x20000, 1)}, {0, "se/a.cbd", Bytes(0x800000)}});
    CHECK(r.made.size() == 3 && r.refused.empty() && says(r.warned, "(1 more like this)"));
    CHECK(says(run(d, {{0, "fpc/s_01_01.fpc/8.cbd", Bytes(0x800000)}}).warned, "the sounds are"));
    CHECK(says(run(d, {{0, "se/a.chd", data("CHDp", 0x28001, 1)}}).refused, "the sound tables are"));
    CHECK(says(run(d, {{0, "fpc/s_01_01.fpc/8.cbd", Bytes(0xB00001)}}).refused, "the sounds are"));
    CHECK(says(run(d, {{0, "se/a.chd", Bytes(90)}}).refused, "not a sound table"));
    r = run(d, {{0, "nud_pack_40.pac/0.bin", larger}});
    CHECK(r.made.size() == 1 && says(r.warned, "larger than the disc's"));
    // A mission's own data is checked, so only the file itself, which a versus match reads, gets one.
    r = run(d, {{0, "nud_pack_31.pac/0.bin", larger}});
    CHECK(says(r.warned, "if a versus match has room") && r.warned.find("fpc") == std::string::npos);
    CHECK(run(d, {{0, "fpc/s_01_01.fpc/2/0.bin", larger}}).warned.empty());
    CHECK(run(d, {{0, "nud_pack_31.pac/0.bin", model2}}).warned.empty());
    r = run(d, {{0, "nud_pack_40.pac/0.bin", data("NUDC", 0x4CC000, 1)}});
    CHECK(r.made.empty() && says(r.refused, "too large for the game's memory"));
}

// Damaged packs from a mod, and a damaged disc: no crash, no read outside a file, and what comes
// out is a pack that can be read.
static void test_damage() {
    Disc d;
    std::vector<Bytes> m1 = mission1();
    d.add("nud_pack_00.pac", pac({model2}));
    d.add("nud_pack_31.pac", pac(pack31));
    d.add("fpc/s_01_01.fpc", fpc(m1));
    std::mt19937 rng(1);
    const auto damage = [&](Bytes b) {
        for (int k = 1 + rng() % 3; k > 0; k--) {
            size_t at = rng() % b.size();
            if (rng() % 2) at = at / 32 * 32 % b.size() + rng() % 16;  // a header more often
            if (at < b.size()) b[at] = rng() % 3 ? (uint8_t)rng() : 0xFF;
        }
        if (rng() % 8 == 0) b.resize(1 + rng() % b.size());
        return b;
    };
    int used = 0, checked = 0;
    for (int i = 0; i < 30000; i++) {
        Disc x = d;
        const size_t f = rng() % 3;
        if (i % 3 == 0) {
            x.bytes[f] = damage(x.bytes[f]);
            x.files[f].size = (uint32_t)x.bytes[f].size();
        }
        const Result r = run(x, {{0, "fpc/s_01_01.fpc", damage(fpc(m1))},
                                 {1, "nud_pack_31.pac", damage(pac(pack31))},
                                 {2, "nud_pack_31.pac/0.bin", larger},
                                 {2, "fpc/s_01_01.fpc/3/1.bin", hit}});
        used += !r.made.empty();
        if ((i % 3 == 0 && f == 2) || i % 2 || !r.has("fpc/s_01_01.fpc")) continue;
        // Its own output is a pack to it: an entry replaced by the same data gives the same bytes.
        Disc y = d;
        y.bytes[2] = r.made.at("fpc/s_01_01.fpc");
        y.files[2].size = (uint32_t)y.bytes[2].size();
        const Result again = run(y, {{0, "fpc/s_01_01.fpc/3/1.bin", hit}});
        CHECK(again.has("fpc/s_01_01.fpc") && again.made.at("fpc/s_01_01.fpc") == y.bytes[2]);
        checked++;
    }
    printf("30000 damaged sets of packs, %d still used in part, %d read back\n", used, checked);
}

// ---- text: all of it is made up ----

using Codes = std::vector<uint32_t>;
struct Line { const char* key; Codes other, own; };
constexpr uint32_t kRow = 0xFFFFFFFF;
static Codes letters(const char* s, Codes c = {}) {
    for (; *s; s++) c.push_back(*s == '\n' ? kRow : 0xC0000000 | (uint32_t)(uint8_t)*s << 8);
    return c;
}
static Codes said(uint32_t who, const char* s) { return letters(s, {0xA0000000 | who, kRow}); }
static Bytes table(const std::vector<Line>& lines, bool shared = false, size_t size = 0) {
    Bytes b;
    for (const char c : {'S', 'E', 'L', 'T'}) b.push_back((uint8_t)c);
    put(b, (uint32_t)lines.size());
    put(b, 2);
    put(b, 0);
    Bytes texts;
    const uint32_t first = 16 + 24 * (uint32_t)lines.size();
    const auto add = [&](const Codes& c) {
        if (c.empty()) return 0u;
        const uint32_t at = first + (uint32_t)texts.size();
        for (const uint32_t v : c) put(texts, v);
        put(texts, 0);
        return at;
    };
    for (const Line& l : lines) {
        const size_t at = b.size();
        for (const char* s = l.key; *s; s++) b.push_back((uint8_t)*s);
        b.resize(at + 16);
        const uint32_t x = shared ? 0 : add(l.other), y = add(l.own);
        put(b, shared ? y : x);
        put(b, y);
    }
    b.insert(b.end(), texts.begin(), texts.end());
    if (size) b.resize(size);
    return b;
}
static const Codes kana = Codes(40, 0xC0008140);
static const std::vector<Line> talk = {{"0000_0000001", kana, said(1, "one\ntwo")}, {"0000_0000002", kana, said(2, "three")}, {"0101_0010001", kana, said(1, "four")}},
    scene = {{"0101_0020003", kana, said(3, "five")}, {"0000_0000001", kana, said(1, "one\ntwo")}},
    brief = {{"0201_0010001", kana, letters("six\nseven")}, {"0201_0020001", kana, letters("eight")}},
    menu = {{"m_a", kana, letters("nine")}, {"m_none", kana, {}}, {"bad key", kana, letters("ten")}, {"m_b", kana, letters("eleven\n12\n13\n14")}, {"0000_0000002", kana, said(2, "other")}};

// A chain with an entry that is not there: a header of 0xFFFFFFFF.
static Bytes with_hole(const std::vector<Bytes>& in, size_t hole) {
    Bytes b;
    for (size_t i = 0; i < in.size(); i++) {
        if (i != hole) { block(b, &in[i], (uint32_t)i); continue; }
        for (const char c : {'N', 'P', 'A', 'C'}) b.push_back((uint8_t)c);
        for (int k = 0; k < 3; k++) put(b, 0xFFFFFFFF);
        b.resize(b.size() + 16);
    }
    block(b, nullptr, 0xFFFFFFFF);
    return b;
}
static Bytes m5(const Bytes& t, const Bytes& s) { return fpc({other, pac({model, hit}), fpc({tex, pac({Bytes(), s}), hit}), pac({Bytes(), t})}); }
static Bytes b2(const Bytes& t) { return fpc({other, with_hole({pac({Bytes(), t, table({{"title", kana, letters("t")}})}), hit, Bytes(), hit}, 2)}); }
static Bytes sel(const Bytes& t) { return fpc({tex, pac({pac({hit, t})})}); }
static Disc make_text_disc() {
    Disc d;
    d.add("nud_pack_00.pac", pac({model2}));
    d.add("tex_pack_00.nut", textures(64, 20, 2));
    d.add("fpc/s_05_01.fpc", m5(table(talk), table(scene)));
    d.add("fpc/b0201.fpc", b2(table(brief)));
    d.add("fpc/select.fpc", sel(table(menu)));
    return d;
}
static Bytes utf8(const std::string& s) { return Bytes(s.begin(), s.end()); }
static size_t size(const std::vector<Line>& t) { return table(t).size(); }

static void test_text(const Disc& d) {
    const auto text = [&](const std::string& s) { return run(d, {{0, "text/a.txt", utf8(s)}}); };
    // One key, in the talk box and in a cutscene. The speaker stays, both languages get the text, and
    // no size changes.
    Result r = text("\xEF\xBB\xBF# a comment\r\n[0000_0000001]\r\nNew \xC3\xA9\xE2\x82\xAC\r\n# in between\r\nrow {icon 4}{wide icon 2}\r\n\r\n");
    std::vector<Line> t = talk, s = scene;
    Codes now = said(1, "New \xE9\x80\nrow ");
    now.push_back(0x60180004);
    now.push_back(0x60300002);
    t[0].own = s[1].own = now;
    CHECK(r.made.size() == 1 && r.refused.empty() && r.noted.empty() && r.warned.empty() && r.also == std::vector<size_t>{0});
    CHECK(r.made["fpc/s_05_01.fpc"] == m5(table(t, true, size(talk)), table(s, true, size(scene))));
    CHECK(r.made["fpc/s_05_01.fpc"].size() == d["fpc/s_05_01.fpc"].size());
    // The game's own text again: only the other language differs.
    r = text("[0000_0000001]\none\ntwo\n");
    CHECK(r.made["fpc/s_05_01.fpc"] == m5(table(talk, true, size(talk)), table(scene, true, size(scene))));
    // Behind an entry that is not there, and in the menus.
    std::vector<Line> b = brief, m = menu;
    b[0].own = letters("N\n\n  2 #[\\{");
    m[0].own = letters("M");
    m[4].own = said(2, "only here");
    r = text("[0201_0010001]\n\nN\n\n  2 #[\\\\\\{\n[m_a]\nM\n[ FPC/Select.fpc : 0000_0000002 ]\nonly here\n[m_b]\n\n[m_none]\n");
    CHECK(r.made.size() == 2 && r.refused.empty());
    CHECK(r.made["fpc/b0201.fpc"] == b2(table(b, true, size(brief))) && r.made["fpc/select.fpc"] == sel(table(m, true, size(menu))));
    // One file's text counts more than the one for all files, in any order.
    t = talk;
    t[1].own = said(2, "all");
    for (const char* both : {"[0000_0000002]\nall\n[fpc/select.fpc:0000_0000002]\nonly here", "[fpc/select.fpc:0000_0000002]\nonly here\n[0000_0000002]\nall"}) {
        r = text(both);
        m = menu;
        m[4].own = said(2, "only here");
        CHECK(r.made["fpc/select.fpc"] == sel(table(m, true, size(menu))) && r.made["fpc/s_05_01.fpc"] == m5(table(t, true, size(talk)), table(scene)));
    }
    // A row that starts with a sign, and empty rows at the end.
    r = text("[m_a]\n\\[x]\n\\# y\n\\\n");
    m = menu;
    m[0].own = letters("[x]\n# y\n");
    CHECK(r.made["fpc/select.fpc"] == sel(table(m, true, size(menu))));
}

static void test_text_refused(const Disc& d) {
    const auto no = [&](const std::string& s, const char* why) {
        const Result r = run(d, {{0, "text/a.txt", utf8(s)}});
        return says(r.refused, why) && r.made.empty();
    };
    CHECK(no("[m_x]\na", "line 1: the game has no text with the key m_x"));
    CHECK(no("[m_none]\na", "no text with the key m_none"));
    CHECK(no("[fpc/b0201.fpc : m_a]\na", "fpc/b0201.fpc has no text with the key m_a"));
    CHECK(no("[m_a]\nok\n\xC4\x99", "line 3: the game's font does not have the character U+0119"));
    CHECK(no("[m_a]\na\tb", "line 2: it has a tab"));
    CHECK(no("[m_a]\n\xC2\x81", "U+0081"));
    CHECK(no("[m_a]\n\xE9", "it is not a UTF-8 text file"));
    CHECK(no(std::string("[m_a]\na\0b", 9), "it is not a UTF-8 text file"));
    for (const char* s : {"{", "{icon 4", "{icon 3}", "{icon 99}", "{icon}", "{icon }", "{icon 4x}", "{wide icon 4}", "{Icon 4}", "{}"})
        CHECK(no(std::string("[m_a]\n") + s, "it needs an icon"));
    for (const char* s : {"[m_a", "[]", "[bad key]", "[:m_a]", "[a:b:c]", "[abcdefghijklmnopq]"}) CHECK(no(std::string(s) + "\nx", "line 1: this is not a heading"));
    CHECK(no("a\nb\n", "line 1: the text before the first heading has no key"));
    CHECK(no("[m_a]\n" + std::string(5000, 'a'), "too long"));
    CHECK(says(run(d, {{0, "text/a.doc", utf8("[m_a]\nx")}}).refused, "not a .txt file"));
    // The rest of a file with a problem is used.
    Result r = run(d, {{0, "text/a.txt", utf8("[m_x]\na\n[m_a]\nb\n[m_a]\nc\n[m_b]\n\t\t\tx")}, {0, "text/b/B.TXT", utf8("[m_a]\nd\n[0201_0020001]\ne")}});
    std::vector<Line> m = menu;
    m[0].own = letters("b");
    CHECK(r.made.size() == 2 && r.made["fpc/select.fpc"] == sel(table(m, true, size(menu))));
    CHECK(says(r.refused, "a.txt: line 5: the file has m_a in line 3 too") && says(r.refused, "b/B.TXT: line 1: text/a.txt has m_a too"));
    // Exactly full, and one letter more. The texts of another table are used.
    const size_t rest = (size(brief) - table(brief, true).size()) / 4 + 5;  // in place of "eight"
    for (const size_t extra : {0, 1}) {
        r = run(d, {{0, "text/a.txt", utf8("[0201_0020001]\n" + std::string(rest + extra, 'x') + "\n[m_a]\nb")}});
        CHECK(r.made.size() == (extra ? 1u : 2u) && r.has("fpc/select.fpc"));
        CHECK(extra ? says(r.refused, "its texts for fpc/b0201.fpc/1/0/1: they are 4 bytes too large together") : r.refused.empty());
    }
    // What the game cannot show is used, with a note.
    const auto noted = [&](const std::string& s, const char* what) {
        const Result x = run(d, {{0, "text/a.txt", utf8(s)}});
        return says(x.noted, what) && !x.made.empty() && x.refused.empty();
    };
    CHECK(noted("[0101_0010001]\n1\n2\n3\n4", "line 1: it has 4 rows, and the talk box shows 3"));
    CHECK(noted("[0101_0010001]\n1\nWWWWWWWWWWWWWWWW", "than the longest of the game in the talk box"));
    CHECK(noted("[m_a]\n1\n2", "it has 2 rows, and the game's own text in the menus has 1"));
    CHECK(run(d, {{0, "text/a.txt", utf8("[m_b]\n1\n2\n3\n4\n[0101_0010001]\n1\n2\n3")}}).noted.empty());
}

static void test_text_mods(const Disc& d) {
    const Bytes a = utf8("[m_a]\nA\n[m_b]\nB"), b = utf8("[m_b]\nC"), both = utf8("[m_a]\nx\n[m_b]\ny");
    std::vector<Line> m = menu;
    m[0].own = letters("A"), m[3].own = letters("C");
    Result r = run(d, {{0, "text/a.txt", a}, {1, "text/a.txt", b}});
    CHECK(r.made["fpc/select.fpc"] == sel(table(m, true, size(menu))) && says(r.lost, "the text m_b 0>1") && r.also == (std::vector<size_t>{0, 1}));
    // Nothing is left of the first one: it is not in use.
    r = run(d, {{0, "text/a.txt", a}, {1, "text/a.txt", both}});
    CHECK(r.also == std::vector<size_t>{1});
    // A mod's own table, then a text for it from the same mod and from a later one.
    std::vector<Line> own = menu;
    own[0].own = letters("own");
    m = own;
    m[3].own = letters("C");
    for (const int later : {0, 1}) {
        r = run(d, {{0, "fpc/select.fpc/1/0/1.bin", table(own)}, {later, "text/a.txt", b}});
        CHECK(r.refused.empty() && r.lost.empty() && r.made["fpc/select.fpc"] == sel(table(m, true, size(menu))) && r.also == (std::vector<size_t>{0, 1}));
    }
    // A later mod's table takes the place of an earlier mod's texts.
    r = run(d, {{0, "text/a.txt", a}, {1, "fpc/select.fpc/1/0/1.bin", table(own)}});
    CHECK(r.made["fpc/select.fpc"] == sel(table(own)) && says(r.lost, "fpc/select.fpc/1/0/1 0>1") && r.also.empty());
    r = run(d, {{0, "text/a.txt", a}, {1, "fpc/select.fpc", sel(table(own))}});
    CHECK(r.made["fpc/select.fpc"] == sel(table(own)) && says(r.lost, "0>1"));
    // A table with other keys, or a damaged one.
    r = run(d, {{0, "fpc/select.fpc/1/0/1.bin", table(talk)}, {1, "text/a.txt", a}});
    CHECK(says(r.refused, "text/a.txt: its texts for fpc/select.fpc/1/0/1: the table that a mod has put there") && r.made["fpc/select.fpc"] == sel(table(talk)));
    r = run(d, {{0, "fpc/select.fpc/1/0/1.bin", hit}, {1, "text/a.txt", a}});
    CHECK(says(r.refused, "the table that a mod") && r.made["fpc/select.fpc"] == sel(hit));
    // Entries in an entry that is made like an .fpc, and beside an entry that is not there.
    r = run(d, {{0, "fpc/s_05_01.fpc/2/2.bin", Bytes(90)}, {0, "fpc/b0201.fpc/1/3.bin", Bytes(90)}});
    CHECK(r.made.size() == 2 && r.refused.empty());
    CHECK(r.made["fpc/s_05_01.fpc"] == fpc({other, pac({model, hit}), fpc({tex, pac({Bytes(), table(scene)}), Bytes(90)}), pac({Bytes(), table(talk)})}));
    CHECK(r.made["fpc/b0201.fpc"].size() == d["fpc/b0201.fpc"].size());
    CHECK(says(run(d, {{0, "fpc/b0201.fpc/1/2.bin", hit}}).refused, "the entry is empty on the disc"));
    CHECK(says(run(d, {{0, "nud_pack_00.pac", with_hole({model2, model2}, 0)}}).refused, "its entry 0 is not there"));
    // A mission that keeps the disc's data keeps its text too.
    r = run(d, {{0, "fpc/s_05_01.fpc/1/0.bin", data("NUDC", 0x4CC000, 1)}, {0, "text/a.txt", utf8("[0101_0010001]\nx")}});
    CHECK(r.made.empty() && says(r.refused, "text/a.txt: fpc/s_05_01.fpc keeps the disc's data"));
}

// Damaged tables on the disc and from a mod, and damaged text files: no read outside, and a table
// that is made can be read.
static void test_text_damage(const Disc& d) {
    std::mt19937 rng(2);
    const std::string good = "[m_a]\nA {icon 4}\nx\n\n[m_b]\n\\{B\n[fpc/select.fpc : 0000_0000002]\nC\xC3\xA9\n# c\n";
    int used = 0;
    for (int i = 0; i < 30000; i++) {
        Bytes t = table(menu), f = utf8(good);
        for (int k = rng() % 4; k > 0; k--) t[rng() % (rng() % 2 ? 16 + 24 * menu.size() : t.size())] = rng() % 2 ? (uint8_t)rng() : 0;
        for (int k = rng() % 4; k > 0; k--) f[rng() % f.size()] = rng() % 2 ? (uint8_t)rng() : (uint8_t)"[]{}:\\\n#"[rng() % 8];
        Disc x = d;
        if (i % 2) x.bytes[4] = sel(t);
        std::vector<File> files = {{1, "text/a.txt", f}};
        if (!(i % 2)) files.insert(files.begin(), {0, "fpc/select.fpc/1/0/1.bin", t});
        const Result r = run(x, files);
        if (r.also.empty()) continue;
        used++;
        const Bytes& made = r.made.at("fpc/select.fpc");
        CHECK(made.size() == d["fpc/select.fpc"].size());
        std::vector<mod_text::Row> rows;
        const Bytes head = {'S', 'E', 'L', 'T'};
        const auto at = std::search(made.begin(), made.end(), head.begin(), head.end());
        CHECK(at != made.end() && mod_text::read(Bytes(at, at + (long)size(menu)), rows));
        CHECK(rows.size() == menu.size() || (i % 2 && rows.size() < menu.size()));  // a damaged disc can have fewer
    }
    printf("30000 damaged tables and text files, %d used\n", used);
}

int main() {
    const Disc d = make_disc(), t = make_text_disc();
    CHECK(maker() != make_whole_files && maker_folder() && !strcmp(maker_folder(), "text"));
    test_text(t);
    test_text_refused(t);
    test_text_mods(t);
    test_text_damage(t);
    test_entries(d);
    test_order(d);
    test_refused(d);
    test_room(d);
    test_damage();
    printf(g_bad ? "%d FAILED\n" : "all passed\n", g_bad);
    return g_bad != 0;
}
