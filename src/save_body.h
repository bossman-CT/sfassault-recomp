// The game's save data: where its parts are on the card and in RAM (docs/dev/save-data.md).
#pragma once
#include "hw/card_file.h"

#include <cstdint>
#include <cstring>
#include <vector>

namespace save_body {

constexpr uint32_t kSlots[] = {0x2000, 0x6000};  // file offsets of the two slots
constexpr uint32_t kSlotSize = 0x4000;
constexpr uint32_t kBody = 0x14;         // the body, in a slot
constexpr uint32_t kSize = 0x22EC;       // the body's size, at slot +0x10 and at body +4
constexpr uint32_t kVersion = 0x30303031;  // body +0: "0001"

// The body's two copies in RAM.
constexpr uint32_t kLive = 0x8029E460;       // the one the game plays with
constexpr uint32_t kCommitted = 0x802A074C;  // as last saved

// In the body: a byte for each, 1 for unlocked.
constexpr uint32_t kStages = 0xAA, kStageCount = 16;
constexpr uint32_t kRules = 0xBA, kRuleCount = 8;
constexpr uint32_t kPeppy = 0xC2, kWolf = 0xC3, kWolfen = 0xC4;
constexpr uint32_t kItems[] = {0x91, 0x92, 0x93, 0x94, 0x95, 0x97, 0x9F};  // versus weapons and items

inline uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }

// The slot of a card's save that the game would load: the one marked STARFOX with the higher count.
// Null when `save` is not the game's or holds no save yet. The slot's own checksum is not checked.
inline const uint8_t* newest_slot(const card::Save& save) {
    const std::vector<uint8_t>& d = save.data;
    if (save.name() != "starfox.dat") return nullptr;
    const uint8_t* best = nullptr;
    uint32_t best_count = 0;
    for (uint32_t off : kSlots) {
        if (d.size() < off + kSlotSize) continue;
        const uint8_t* s = &d[off];
        if (memcmp(s + 4, "STARFOX", 7) != 0 || be32(s + 0x10) != kSize) continue;
        const uint32_t count = be32(s + 0xC);
        if (!best || count > best_count) {
            best = s;
            best_count = count;
        }
    }
    return best;
}

}  // namespace save_body
