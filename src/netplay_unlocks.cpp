// Netplay: what versus offers in a session (issue #276).
//
// A session plays on an empty memory card that each PC makes itself (gcn-recomp's netplay.h), so
// no card goes to the other player, and neither player's own card is written. But the save decides
// what versus offers: stages, characters, rules and weapons. The host's own list is what both
// players get, as it is with one console and its one card. The joiner's card is not read at all.
//
// - The host, before anybody can join (host_setup), reads its card and takes 34 yes-or-no values
//   from the save: below. Nothing else of the card leaves the function: no names, no story.
// - They go into two settings that the guest reads (AffectsGuest, RunOnly). So they reach the
//   joiner with the host's other settings, and the input logs of both sides, and a replay has them.
// - Both games then set the same bytes in the save data in RAM, at the end of each guest frame
//   (settings::on_guest_frame), as soon as the game made that data. Every check of the game reads
//   it there, except the Wolfen's (wolfen, below). A byte is only ever set, never cleared: what a
//   new save has, both have.
//
// SFASSAULT_UNLOCK_LOG=1 prints when they are set.
#include "netplay.h"
#include "runtime.h"
#include "save_body.h"
#include "settings.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

using namespace save_body;

constexpr int kItemCount = sizeof(kItems) / sizeof(kItems[0]);
constexpr uint32_t kOthers[] = {kPeppy, kWolf, kWolfen};
constexpr int kOtherCount = 3;

// Bits 0 to 15 are the stages, 16 to 23 the rules.
auto& s_places = settings::slider("netplay.versus_places", "Online/Session", "Versus stages and rules", 0, 0,
                                  (1 << (kStageCount + kRuleCount)) - 1)
                     .help("What the host's card has unlocked. A session sets it.")
                     .flags(settings::AffectsGuest | settings::RunOnly)
                     .visible_if([] { return false; });
// Bits 0 to 2 are Peppy, Wolf and the Wolfen, 3 to 9 the weapons and items.
auto& s_extras = settings::slider("netplay.versus_extras", "Online/Session", "Versus characters and weapons", 0, 0,
                                  (1 << (kOtherCount + kItemCount)) - 1)
                     .help("What the host's card has unlocked. A session sets it.")
                     .flags(settings::AffectsGuest | settings::RunOnly)
                     .visible_if([] { return false; });
const bool g_log = getenv("SFASSAULT_UNLOCK_LOG") != nullptr;

// Calls fn(place in the body, whether its bit is set) for each value.
template <typename F>
void each(int places, int extras, F fn) {
    for (uint32_t i = 0; i < kStageCount; i++) fn(kStages + i, places >> i & 1);
    for (uint32_t i = 0; i < kRuleCount; i++) fn(kRules + i, places >> (kStageCount + i) & 1);
    for (int i = 0; i < kOtherCount; i++) fn(kOthers[i], extras >> i & 1);
    for (int i = 0; i < kItemCount; i++) fn(kItems[i], extras >> (kOtherCount + i) & 1);
}

// The host: its own card, only read.
void host_setup(const std::string& path) {
    int places = 0, extras = 0;
    std::vector<card::Save> saves;
    std::string err;
    if (card::read_saves(path, saves, err)) {
        for (const card::Save& save : saves) {
            const uint8_t* slot = save.game() == "GF7E" ? newest_slot(save) : nullptr;
            if (!slot) continue;
            const uint8_t* body = slot + kBody;
            for (uint32_t i = 0; i < kStageCount; i++) places |= (body[kStages + i] != 0) << i;
            for (uint32_t i = 0; i < kRuleCount; i++) places |= (body[kRules + i] != 0) << (kStageCount + i);
            for (int i = 0; i < kOtherCount; i++) extras |= (body[kOthers[i]] != 0) << i;
            for (int i = 0; i < kItemCount; i++) extras |= (body[kItems[i]] != 0) << (kOtherCount + i);
        }
    }
    s_places.set(places);
    s_extras.set(extras);
    int n = 0;
    each(places, extras, [&](uint32_t, int on) { n += on; });
    fprintf(stderr, "[netplay] this PC's memory card has %d of the %d versus unlocks; player 2 gets the same for the match\n", n,
            (int)(kStageCount + kRuleCount) + kOtherCount + kItemCount);
}

void frame(uint32_t frame) {
    const int places = s_places.get(), extras = s_extras.get();
    if (!places && !extras) return;
    for (uint32_t copy : {kLive, kCommitted}) {
        if (mem_r32(copy) != kVersion || mem_r32(copy + 4) != kSize) continue;
        int set = 0;
        each(places, extras, [&](uint32_t at, int on) {
            if (!on || mem_r8(copy + at)) return;
            mem_w8(copy + at, 1);
            set++;
        });
        if (set && g_log) fprintf(stderr, "[unlock] frame %u: %d of the host's versus unlocks set at %08X\n", frame, set, copy);
    }
}

const bool g_hooked = (netplay::set_host_setup(host_setup), settings::on_guest_frame(frame), true);

// What this game says in the online screens (issue #302). src/online.cpp has the invite and the notice.
const bool g_texts = (netplay::set_update_help("Close the game, start Play.bat and install the update."),
                      netplay::set_page_notes("In online play the camera on foot is the original one. Camera and Aim set to Free do nothing there.",
                                              "Another match: select Retry or Select Stage in the game. You need a new code only after you leave."),
                      true);

}  // namespace
