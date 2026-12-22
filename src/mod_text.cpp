// The text of mods. See mod_text.h.
#include "mod_text.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <set>

namespace mod_text {

static constexpr uint32_t kHead = 16, kRow = 24, kKey = 16, kLanguages = 2, kEnglish = 1;
static constexpr uint32_t kSpeaker = 0xA000, kLetter = 0xC000, kIcon = 0x6018, kWideIcon = 0x6030;
static constexpr size_t kMaxFile = 4u << 20, kMaxCodes = 4000;

static uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static void set32(Bytes& b, size_t at, uint32_t v) {
    for (int i = 0; i < 4; i++) b[at + i] = (uint8_t)(v >> (24 - 8 * i));
}
static std::string lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return s;
}
static std::string trim(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t"), b = s.find_last_not_of(" \t");
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}
static bool good_key(const std::string& s) {
    return !s.empty() && s.size() <= kKey && std::all_of(s.begin(), s.end(), [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
    });
}

// ---- the characters ----

// The Western font of the console has Windows-1252. These are its 0x80 to 0x9F; 0 is no character.
static constexpr uint16_t kHigh[32] = {0x20AC, 0,      0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160,
                                       0x2039, 0x0152, 0,      0x017D, 0,      0,      0x2018, 0x2019, 0x201C, 0x201D, 0x2022,
                                       0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0,      0x017E, 0x0178};

// The widths of 0x20 to 0xFF in gcn-recomp/fonts/font_western.bin.
static constexpr uint8_t kWidth[224] = {
    5,  5,  8,  13, 11, 17, 14, 5,  6,  6,  11, 11, 5,  6,  5,  7,  11, 11, 11, 11, 11, 11, 11, 11, 11, 11, 5,  5,  11, 11, 11, 9,
    17, 13, 12, 12, 14, 11, 10, 14, 13, 7,  6,  11, 10, 17, 14, 16, 12, 16, 12, 11, 11, 13, 12, 18, 11, 11, 11, 6,  7,  6,  11, 8,
    12, 11, 12, 9,  12, 10, 7,  11, 12, 5,  5,  10, 5,  19, 12, 11, 12, 12, 8,  9,  7,  12, 10, 15, 10, 10, 9,  7,  11, 7,  11, 0,
    11, 0,  4,  11, 8,  15, 10, 10, 12, 23, 11, 6,  18, 0,  11, 0,  0,  4,  4,  8,  8,  8,  10, 20, 12, 15, 9,  6,  18, 0,  9,  11,
    5,  5,  11, 11, 11, 11, 11, 9,  12, 17, 7,  10, 11, 6,  17, 10, 9,  11, 7,  7,  12, 12, 13, 5,  4,  7,  7,  10, 15, 15, 15, 9,
    13, 13, 13, 13, 13, 13, 17, 12, 11, 11, 11, 11, 7,  7,  7,  7,  14, 14, 16, 16, 16, 16, 16, 11, 16, 13, 13, 13, 13, 11, 12, 12,
    11, 11, 11, 11, 11, 11, 17, 9,  10, 10, 10, 10, 5,  5,  5,  5,  11, 12, 11, 11, 11, 11, 11, 11, 11, 12, 12, 12, 12, 10, 12, 10};

// The byte for a character, or 0 if the font does not have it.
static uint8_t western(uint32_t u) {
    if ((u >= 0x20 && u < 0x7F) || (u >= 0xA0 && u <= 0xFF)) return (uint8_t)u;
    if (u)
        for (int i = 0; i < 32; i++)
            if (kHigh[i] == u) return (uint8_t)(0x80 + i);
    return 0;
}

// The next character of UTF-8, or 0xFFFFFFFF if it is damaged.
static uint32_t next(const std::string& s, size_t& at) {
    const uint8_t c = (uint8_t)s[at];
    const int n = c < 0x80 ? 1 : c >= 0xC2 && c < 0xE0 ? 2 : c >= 0xE0 && c < 0xF0 ? 3 : c >= 0xF0 && c < 0xF5 ? 4 : 0;
    if (!n || at + n > s.size()) return 0xFFFFFFFF;
    uint32_t v = n == 1 ? c : c & (0x7F >> n);
    for (int i = 1; i < n; i++) {
        if (((uint8_t)s[at + i] & 0xC0) != 0x80) return 0xFFFFFFFF;
        v = v << 6 | ((uint8_t)s[at + i] & 0x3F);
    }
    at += n;
    return v;
}

// ---- a mod's file ----

// "{icon 4}" and "{wide icon 2}". Only the numbers that the game's own texts use.
static uint32_t mark(const std::string& s) {
    static constexpr struct { const char* name; uint32_t kind, used; } kinds[] = {
        {"icon ", kIcon, 0x6CE70},  // 4, 5, 6, 9, 10, 11, 14, 15, 17, 18
        {"wide icon ", kWideIcon, 0x1085}};  // 0, 2, 7, 12
    for (const auto& k : kinds) {
        const size_t n = strlen(k.name);
        if (s.compare(0, n, k.name) || s.size() < n + 1 || s.size() > n + 2) continue;
        uint32_t v = 0;
        for (size_t i = n; i < s.size(); i++) {
            if (s[i] < '0' || s[i] > '9') return 0;
            v = v * 10 + (uint32_t)(s[i] - '0');
        }
        return v < 32 && k.used >> v & 1 ? k.kind << 16 | v : 0;
    }
    return 0;
}

// One row as codes. False, and why, if the game cannot show it.
static bool row(const std::string& s, std::vector<uint32_t>& out, std::string& why) {
    for (size_t at = 0; at < s.size();) {
        if (s[at] == '{') {
            const size_t end = s.find('}', at);
            const uint32_t code = end == std::string::npos ? 0 : mark(s.substr(at + 1, end - at - 1));
            if (!code) {
                why = "after { it needs an icon that the game has, for example {icon 4}. For the character itself, write \\{";
                return false;
            }
            out.push_back(code);
            at = end + 1;
            continue;
        }
        if (s[at] == '\\' && ++at == s.size()) break;  // alone at the end: nothing
        const uint32_t u = next(s, at);
        const uint8_t b = western(u);
        if (!b) {
            char hex[16];
            snprintf(hex, sizeof hex, "U+%04X", (unsigned)u);
            why = u == '\t' ? std::string("it has a tab") : "the game's font does not have the character " + std::string(hex);
            return false;
        }
        out.push_back(kLetter << 16 | (uint32_t)b << 8);
    }
    return true;
}

static bool is_utf8(const std::string& s) {
    for (size_t at = 0; at < s.size();)
        if (next(s, at) == 0xFFFFFFFF) return false;
    return true;
}

bool parse(const std::string& file, std::vector<Text>& out, std::vector<Problem>& problems) {
    if (file.size() > kMaxFile) return problems.push_back({0, "it is larger than 4 MB"}), false;
    if (file.find('\0') != std::string::npos || !is_utf8(file)) return problems.push_back({0, "it is not a UTF-8 text file"}), false;
    Text now;
    bool open = false, bad = false, orphan = false;
    int empty = 0;   // rows without a character since the last one with some
    bool any = false;
    const auto close = [&] {
        if (open && any && !bad) out.push_back(std::move(now));
        now = {};
        open = bad = any = false;
        empty = 0;
    };
    const auto problem = [&](int line, const std::string& why) {
        if (!bad) problems.push_back({line, why});  // the first of each text
        bad = true;
    };
    int n = 0;
    for (size_t at = file.compare(0, 3, "\xEF\xBB\xBF") == 0 ? 3 : 0; at < file.size();) {
        const size_t end = std::min(file.find('\n', at), file.size());
        std::string line = file.substr(at, end - at);
        at = end + 1;
        n++;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty() && line[0] == '#') continue;
        if (!line.empty() && line[0] == '[') {
            close();
            open = true;
            now.line = n;
            const std::string s = trim(line);
            const size_t colon = s.find(':');
            if (s.back() == ']') {
                now.key = trim(colon == std::string::npos ? s.substr(1, s.size() - 2) : s.substr(colon + 1, s.size() - colon - 2));
                if (colon != std::string::npos) now.file = lower(trim(s.substr(1, colon - 1)));
            }
            if (!good_key(now.key) || (colon != std::string::npos && now.file.empty()))
                problem(n, "this is not a heading, for example [0000_0000001]. For a row that starts with [, write \\[");
            continue;
        }
        if (trim(line).empty()) {
            empty++;
            continue;
        }
        if (!open) {
            if (!orphan) problems.push_back({n, "the text before the first heading has no key"});
            orphan = true;
            continue;
        }
        if (bad) continue;
        if (any) empty++;  // the end of the row before
        else empty = 0;    // empty lines after the heading do not count
        now.codes.insert(now.codes.end(), (size_t)empty, kNewRow);
        empty = 0;
        any = true;
        std::string why;
        if (!row(line, now.codes, why)) problem(n, why);
        else if (now.codes.size() > kMaxCodes) problem(n, "the text is too long");
    }
    close();
    // A key twice: the first one counts.
    std::map<std::pair<std::string, std::string>, int> first;
    std::vector<Text> once;
    for (Text& t : out) {
        const auto [it, fresh] = first.try_emplace({t.file, t.key}, t.line);
        if (fresh) once.push_back(std::move(t));
        else problems.push_back({t.line, "the file has " + t.key + " in line " + std::to_string(it->second) + " too"});
    }
    out = std::move(once);
    std::stable_sort(problems.begin(), problems.end(), [](const Problem& a, const Problem& b) { return a.line < b.line; });
    return true;
}

// ---- the tables ----

bool read(const Bytes& b, std::vector<Row>& out) {
    out.clear();
    if (b.size() < kHead || memcmp(b.data(), "SELT", 4) || be32(b.data() + 8) != kLanguages) return false;
    const uint32_t count = be32(b.data() + 4);
    if (!count || count > (b.size() - kHead) / kRow) return false;
    const size_t texts = kHead + (size_t)count * kRow;
    size_t total = 0;
    const auto text = [&](uint32_t at, std::vector<uint32_t>& to) {
        if (!at) return true;
        if (at < texts || at % 4) return false;
        for (;; at += 4) {
            if (at > b.size() - 4 || to.size() > b.size()) return false;
            const uint32_t v = be32(b.data() + at);
            if (!v) return true;
            to.push_back(v);
            if (++total > b.size()) return false;  // rows that share their texts, in a damaged table
        }
    };
    for (uint32_t i = 0; i < count; i++) {
        const uint8_t* const p = b.data() + kHead + (size_t)i * kRow;
        Row r;
        const char* const key = (const char*)p;
        r.key.assign(key, strnlen(key, kKey));
        if (!good_key(r.key)) r.key.clear();
        if (!text(be32(p + kKey + 4 * kEnglish), r.own)) return false;
        out.push_back(std::move(r));
    }
    return true;
}

// The speaker, and the new row that follows it.
static size_t before_text(const std::vector<uint32_t>& own) {
    if (own.empty() || own[0] >> 16 != kSpeaker) return 0;
    return own.size() > 1 && own[1] == kNewRow ? 2 : 1;
}

Bytes build(const Bytes& table, const std::vector<Row>& rows, const std::map<size_t, const Text*>& change, uint32_t size, uint32_t& needs) {
    Bytes b(table.begin(), table.begin() + (long)(kHead + rows.size() * kRow));
    const auto put = [&](uint32_t v) {
        b.resize(b.size() + 4);
        set32(b, b.size() - 4, v);
    };
    for (size_t i = 0; i < rows.size(); i++) {
        const std::vector<uint32_t>& own = rows[i].own;
        const auto it = change.find(i);
        uint32_t at = 0;
        if (!own.empty()) {
            at = (uint32_t)b.size();
            if (it == change.end()) {
                for (const uint32_t v : own) put(v);
            } else {
                for (size_t k = 0; k < before_text(own); k++) put(own[k]);
                for (const uint32_t v : it->second->codes) put(v);
            }
            put(0);
        }
        for (uint32_t k = 0; k < kLanguages; k++) set32(b, kHead + i * kRow + kKey + 4 * k, at);
    }
    needs = (uint32_t)b.size();
    if (needs > size) return {};
    b.resize(size);
    return b;
}

Shape shape(const std::vector<uint32_t>& codes) {
    Shape s{1, 0};
    int w = 0;
    for (size_t i = before_text(codes); i < codes.size(); i++) {
        const uint32_t v = codes[i];
        if (v == kNewRow) {
            s.rows++;
            w = 0;
            continue;
        }
        const uint8_t letter = (uint8_t)(v >> 8);
        w += v >> 16 != kLetter ? (int)(v >> 16 & 0xFF) : v & 0xFF ? 24 : letter >= 0x20 ? kWidth[letter - 0x20] : 0;
        s.width = std::max(s.width, w);
    }
    return s;
}

}  // namespace mod_text
