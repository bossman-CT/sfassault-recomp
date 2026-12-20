// Cheats > Unlocks (issue #203): unlock versus content without earning it in play.
//
// Each button sets one of the game's own unlock flags in its save data in guest memory. The
// game then writes them to the memory card at its next save, with its own checksum, as it
// does after a versus match. Nothing changes while no button is used: the game stays exact.
//
// - The flags: bytes in the save's body, 1 for unlocked (docs/dev/save-data.md). The game keeps
//   the body twice in RAM: the copy it plays with (kLive) and the copy it last saved
//   (kCommitted). It copies one onto the other when it saves or when it reverts, so a button
//   sets the byte in both.
// - When: at the end of a guest frame (settings::on_guest_frame), and only while a save is
//   loaded from a card: the game's card-in-use byte is set and both copies hold the save's
//   version and size. Until then the request waits. The menu pauses the game, so a button
//   used in the menu takes effect when the menu closes.
// - The card: the first button used in a run backs the card up first
//   (<card>.<yyyyMMdd-HHmmss>.backup.raw beside it, as Game > Save data's import does).
//   The button runs on the main thread while the menu holds the game, so the card is not
//   being written then.
// - The run is marked as modified: `cheats.unlocks_used` (Cheat flag) is set and kept in
//   settings.txt, since the card stays changed.
// - Only on the card a normal run plays on: not in netplay (the other player's game would
//   differ) and not in a replay (it plays on a copy, and would differ from its recording).
//
// SFASSAULT_UNLOCK=<frame>:<what>,... (peppy, wolf, stages, rules, all) presses the buttons at
// that submitted frame, without the menu, for tests. SFASSAULT_UNLOCK_LOG=1 prints each step.
#include "menu.h"
#include "netplay.h"
#include "runtime.h"
#include "save_data.h"
#include "settings.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <string>

namespace {

namespace fs = std::filesystem;

constexpr uint32_t kLive = 0x8029E460;       // the save's body the game plays with (0x22EC bytes)
constexpr uint32_t kCommitted = 0x802A074C;  // the body as last saved
constexpr uint32_t kCardInUse = 0x802995E2;  // byte: 1 while the game saves to a card
constexpr uint32_t kVersion = 0x30303031;    // body +0: "0001"
constexpr uint32_t kBodySize = 0x22EC;       // body +4

struct Unlock {
    const char* name;   // for SFASSAULT_UNLOCK and the log
    uint32_t first;     // body offset of the first flag
    uint32_t count;     // flags from there
};
// The masks below index this table.
constexpr Unlock kUnlocks[] = {
    {"peppy", 0xC2, 1},   // earned after 15 versus matches
    {"wolf", 0xC3, 1},    // fan guides: earned with a badge on all 10 story missions
    {"stages", 0xAA, 16}, // every versus stage
    {"rules", 0xBA, 8},   // every versus rule
};
constexpr uint32_t kAll = (1u << (sizeof(kUnlocks) / sizeof(kUnlocks[0]))) - 1;

auto& s_used = settings::toggle("cheats.unlocks_used", "Cheats/Unlocks", "Unlocks used")
                   .help("Set when a button on Cheats > Unlocks changed a memory card: runs since are modified.")
                   .flags(settings::Cheat)
                   .visible_if([] { return false; });

std::atomic<uint32_t> g_pending{0};  // unlocks asked for, not yet set
std::atomic<uint32_t> g_frame{0};    // the last guest frame: the count GCN_INPUT keys on
bool g_backed_up = false;            // main thread
const bool g_log = getenv("SFASSAULT_UNLOCK_LOG") != nullptr;

bool save_loaded() {
    return mem_r8(kCardInUse) != 0 && mem_r32(kLive) == kVersion && mem_r32(kLive + 4) == kBodySize &&
           mem_r32(kCommitted) == kVersion && mem_r32(kCommitted + 4) == kBodySize;
}

// Paths are UTF-8 strings here; fs::path takes and gives them through char8_t in C++20.
fs::path u8path(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }
std::string utf8(const fs::path& p) {
    const auto u = p.u8string();
    return std::string(u.begin(), u.end());
}

// <stem>.<yyyyMMdd-HHmmss>.backup<ext> beside the card, as save_data.cpp names its backups.
bool back_up_card() {
    const fs::path p = u8path(save_data::card_path());
    std::error_code ec;
    if (!fs::exists(p, ec)) return true;  // no card yet: nothing to lose
    char stamp[32];
    const time_t now = time(nullptr);
    strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", localtime(&now));
    for (int n = 1;; n++) {
        const std::string name = utf8(p.stem()) + "." + stamp + (n > 1 ? "-" + std::to_string(n) : "") + ".backup" +
                                 utf8(p.extension());
        const fs::path to = p.parent_path() / u8path(name);
        if (fs::exists(to, ec)) continue;
        if (!fs::copy_file(p, to, ec) || ec) {
            fprintf(stderr, "[unlock] cannot back the card up to %s: %s\n", utf8(to).c_str(), ec.message().c_str());
            return false;
        }
        fprintf(stderr, "[unlock] card backed up to %s\n", utf8(to).c_str());
        return true;
    }
}

// The main thread: a button, or the test switch.
void ask(uint32_t mask) {
    if (netplay::wanted() || !save_data::playing_on_card()) {
        fprintf(stderr, "[unlock] only on the memory card a normal run plays on: not in netplay or a replay\n");
        return;
    }
    if (!g_backed_up) {
        if (!back_up_card()) return;  // no backup, no change
        g_backed_up = true;
    }
    g_pending.fetch_or(mask);
    if (!s_used.get()) s_used.set(true);
    if (g_log) fprintf(stderr, "[unlock] asked for %X\n", mask);
}

// The guest thread, at the end of each guest frame.
void frame(uint32_t frame) {
    g_frame.store(frame, std::memory_order_relaxed);
    const uint32_t pending = g_pending.load(std::memory_order_relaxed);
    if (!pending || !save_loaded()) return;
    for (size_t i = 0; i < sizeof(kUnlocks) / sizeof(kUnlocks[0]); i++) {
        if (!(pending >> i & 1)) continue;
        for (uint32_t k = 0; k < kUnlocks[i].count; k++) {
            mem_w8(kLive + kUnlocks[i].first + k, 1);
            mem_w8(kCommitted + kUnlocks[i].first + k, 1);
        }
        if (g_log) fprintf(stderr, "[unlock] frame %u: %s set\n", frame, kUnlocks[i].name);
    }
    g_pending.fetch_and(~pending);
}

const bool g_hooked = (settings::on_guest_frame(frame), true);

// The test switch, checked where the menu's hint is (the main thread, each frame drawn).
uint32_t parse(const char* list) {
    uint32_t mask = 0;
    std::string s = list;
    size_t at = 0;
    while (at <= s.size()) {
        const size_t end = s.find(',', at) == std::string::npos ? s.size() : s.find(',', at);
        const std::string w = s.substr(at, end - at);
        if (w == "all") mask |= kAll;
        for (size_t i = 0; i < sizeof(kUnlocks) / sizeof(kUnlocks[0]); i++)
            if (w == kUnlocks[i].name) mask |= 1u << i;
        at = end + 1;
    }
    return mask;
}

const char* hint() {
    static uint32_t at = 0, mask = 0;
    static bool parsed = false;
    if (!parsed) {
        parsed = true;
        if (const char* e = getenv("SFASSAULT_UNLOCK")) {
            at = (uint32_t)atol(e);
            if (const char* c = strchr(e, ':')) mask = parse(c + 1);
        }
    }
    if (mask && g_frame.load() >= at) {
        fprintf(stderr, "[unlock] SFASSAULT_UNLOCK pressed at frame %u\n", g_frame.load());
        ask(mask);
        mask = 0;
    }
    if (g_pending.load()) return "Unlocks: waiting for the game to load its save from the memory card.";
    return nullptr;
}

const bool g_hint = (menu::hint(hint), true);

constexpr const char* kPath = "Cheats/Unlocks";
constexpr const char* kConfirm =
    "This change is permanent on this memory card: the game cannot lock it again. The port backs the card up "
    "first, beside it in saves\\. The game writes the change to the card at its next save. Unlock?";

const bool g_page =
    (menu::note(kPath,
                "Unlocks versus content on the memory card you play on, as if you had earned it. The change is "
                "permanent on that card. Before the first change, the card is backed up beside it in saves\\ "
                "(memcard_a.<date>.backup.raw). The game writes the change at its next save, for example after a "
                "versus match. Using a button marks the run as modified."),
     menu::button(kPath, "Peppy", [] { ask(1u << 0); }, "Peppy on Select Player. Earned after 15 versus matches.",
                  kConfirm),
     menu::button(kPath, "Wolf", [] { ask(1u << 1); },
                  "Wolf on Select Player. Earned with a badge on all 10 story missions.", kConfirm),
     menu::button(kPath, "Every stage", [] { ask(1u << 2); },
                  "Every versus stage on Select Stage, including those earned by versus matches.", kConfirm),
     menu::button(kPath, "Every rule", [] { ask(1u << 3); },
                  "Every versus rule (the Rules list on Select Stage), including those earned by versus matches.",
                  kConfirm),
     true);

}  // namespace
