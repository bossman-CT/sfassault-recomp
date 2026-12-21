// A one-line summary of the game's save for Game > Save data's list of backups (issue #225):
// who plays, and how far the card has come. Layout and offsets: docs/dev/save-data.md.
//
// The summary shows what is known to mean something: the players' names, the versus stages and
// rules unlocked, Peppy and Wolf, the versus matches finished and how many times the game has
// saved. Story progress and medals are not in it: where the game keeps them was not found yet.
#include "save_data.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace {

constexpr uint32_t kSlots[] = {0x2000, 0x6000};  // file offsets of the two slots
constexpr uint32_t kSlotSize = 0x4000;
constexpr uint32_t kBodySize = 0x22EC;
constexpr uint32_t kBody = 0x14;       // the body, in a slot
constexpr uint32_t kPlayers = 0x88;    // body: players on the card (up to 20)
constexpr uint32_t kStages = 0xAA;     // body: 16 bytes, 1 for unlocked
constexpr uint32_t kRules = 0xBA;      // body: 8 bytes
constexpr uint32_t kPeppy = 0xC2;
constexpr uint32_t kWolf = 0xC3;
constexpr uint32_t kMatches = 0xD8;    // body: versus matches finished
constexpr uint32_t kPlayer0 = 0xDC;    // body: the players, 0x1B4 bytes each, the name first (16 bytes)
constexpr uint32_t kPlayerSize = 0x1B4;
constexpr uint32_t kMaxPlayers = 20;

uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }

int count_set(const uint8_t* p, int n) {
    int c = 0;
    for (int i = 0; i < n; i++) c += p[i] != 0;
    return c;
}

std::string summary(const card::Save& save) {
    const std::vector<uint8_t>& d = save.data;
    if (save.name() != "starfox.dat") return "";
    // The slot the game would load: the one marked STARFOX with the higher count. The slot's
    // own checksum is not checked here: this is a summary, not a validation.
    const uint8_t* best = nullptr;
    uint32_t best_count = 0;
    for (uint32_t off : kSlots) {
        if (d.size() < off + kSlotSize) continue;
        const uint8_t* s = &d[off];
        if (memcmp(s + 4, "STARFOX", 7) != 0 || be32(s + 0x10) != kBodySize) continue;
        const uint32_t count = be32(s + 0xC);
        if (!best || count > best_count) {
            best = s;
            best_count = count;
        }
    }
    if (!best) return "starfox.dat holds no save yet";
    const uint8_t* body = best + kBody;
    const uint32_t players = std::min<uint32_t>(be32(body + kPlayers), kMaxPlayers);
    std::string out;
    if (players == 0) out = "No player yet";
    for (uint32_t i = 0; i < players && i < 4; i++) {
        std::string name;
        for (int k = 0; k < 16; k++) {
            const uint8_t c = body[kPlayer0 + i * kPlayerSize + k];
            if (!c) break;
            name += (c >= 0x20 && c < 0x7F) ? (char)c : '?';
        }
        out += (i ? ", " : "") + (name.empty() ? std::string("(no name)") : name);
    }
    if (players > 4) out += " and " + std::to_string(players - 4) + " more";
    out += " | " + std::to_string(count_set(body + kStages, 16)) + "/16 stages, " +
           std::to_string(count_set(body + kRules, 8)) + "/8 rules";
    if (body[kPeppy]) out += ", Peppy";
    if (body[kWolf]) out += ", Wolf";
    out += " | " + std::to_string(be32(body + kMatches)) + " versus matches";
    out += " | saved " + std::to_string(best_count) + (best_count == 1 ? " time" : " times");
    return out;
}

const bool g_registered = (save_data::set_summarizer(summary), true);

}  // namespace
