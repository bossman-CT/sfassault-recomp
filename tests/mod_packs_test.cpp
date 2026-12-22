// What src/mod_packs.cpp makes of mods that change entries of the packed files, and what it
// refuses, on a small disc made up here. Nothing in it is from the game's disc.
//   ninja -C build sfassault_packs_test, then build/sfassault_packs_test
#include "mods_pack.h"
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
    std::string refused, warned, lost;  // one line each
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
        const long i = paths.find(f.rel, inside);
        if (i < 0) { printf("no file %s on the disc\n", f.rel.c_str()); g_bad++; continue; }
        changes.push_back({f.mod, (size_t)i, inside, (uint32_t)f.bytes.size(), f.rel});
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
           {}, {}, {}, {}};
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
    }
    for (const Work::Note& n : w.refused) r.refused += changes[n.change].rel + ": " + n.text + "\n";
    for (const Work::Note& n : w.warned) r.warned += changes[n.change].rel + ": " + n.text + "\n";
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

int main() {
    const Disc d = make_disc();
    CHECK(maker() != make_whole_files);
    test_entries(d);
    test_order(d);
    test_refused(d);
    test_room(d);
    test_damage();
    printf(g_bad ? "%d FAILED\n" : "all passed\n", g_bad);
    return g_bad != 0;
}
