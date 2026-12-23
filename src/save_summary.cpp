// A one-line summary of the game's save for Game > Save data's list of backups (issue #225):
// who plays, and how far the card has come. Layout and offsets: docs/dev/save-data.md.
//
// The summary shows what is known to mean something: the players' names, the versus stages and
// rules unlocked, Peppy and Wolf, the versus matches finished and how many times the game has
// saved. Story progress and medals are not in it: where the game keeps them was not found yet.
#include "save_body.h"
#include "save_data.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace {

using save_body::be32, save_body::kBody, save_body::kStages, save_body::kRules, save_body::kPeppy, save_body::kWolf;
constexpr uint32_t kPlayers = 0x88;    // body: players on the card (up to 20)
constexpr uint32_t kMatches = 0xD8;    // body: versus matches finished
constexpr uint32_t kPlayer0 = 0xDC;    // body: the players, 0x1B4 bytes each, the name first (16 bytes)
constexpr uint32_t kPlayerSize = 0x1B4;
constexpr uint32_t kMaxPlayers = 20;

int count_set(const uint8_t* p, int n) {
    int c = 0;
    for (int i = 0; i < n; i++) c += p[i] != 0;
    return c;
}

std::string summary(const card::Save& save) {
    if (save.name() != "starfox.dat") return "";
    const uint8_t* best = save_body::newest_slot(save);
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
    const uint32_t best_count = be32(best + 0xC);
    out += " | saved " + std::to_string(best_count) + (best_count == 1 ? " time" : " times");
    return out;
}

const bool g_registered = (save_data::set_summarizer(summary), true);

}  // namespace
