// Cheats > Unlocks (issues #203 and #227): unlock missions, medals, versus content and the bonus
// extras without earning them in play, and move the point where Story mode continues.
//
// Each button sets the game's own values for it in its save data in guest memory. The
// game then writes them to the memory card at its next save, with its own checksum, as it
// does after a versus match. Nothing changes while no button is used: the game stays exact.
//
// - The flags: bytes in the save's body, 1 for unlocked (docs/dev/save-data.md). The game keeps
//   the body twice in RAM: the copy it plays with (kLive) and the copy it last saved
//   (kCommitted). It copies one onto the other when it saves or when it reverts, so a button
//   sets the byte in both.
// - When: at the end of a guest frame (settings::on_guest_frame), and only while a save is
//   loaded from a card: the game's card-in-use byte is set and both copies hold the save's
//   version and size. Until then the request waits. Missions, medals and the story are kept
//   for each player on the card, so they also wait for the first player. The menu pauses the
//   game, so a button used in the menu takes effect when the menu closes.
// - The card: the first button used in a run backs the card up first, as an "unlock" backup in
//   saves\backups (save_data::back_up, the same as Game > Save data's Backups). The button runs
//   on the main thread while the menu holds the game, so the card is not being written then.
// - The run is marked as modified: `cheats.unlocks_used` (Cheat flag) is set and kept in
//   settings.txt, since the card stays changed.
// - Only on the card a normal run plays on: not in netplay (the other player's game would
//   differ) and not in a replay (it plays on a copy, and would differ from its recording).
// - The input log holds each request (cheats.unlock_request, below), so a replay sets the same
//   flags at the same frame.
//
// SFASSAULT_UNLOCK=<frame>:<what>,... (the names in kUnlocks, or all) presses the buttons at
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
#include <string>

namespace {

constexpr uint32_t kLive = 0x8029E460;       // the save's body the game plays with (0x22EC bytes)
constexpr uint32_t kCommitted = 0x802A074C;  // the body as last saved
constexpr uint32_t kCardInUse = 0x802995E2;  // byte: 1 while the game saves to a card
constexpr uint32_t kVersion = 0x30303031;    // body +0: "0001"
constexpr uint32_t kBodySize = 0x22EC;       // body +4

constexpr uint32_t kPlayerCount = 0x88;      // body: the players on the card, u32
constexpr uint32_t kPlayers = 0xDC, kPlayerSize = 0x1B4, kMostPlayers = 20;
constexpr int kMissions = 10;

using Set = void (*)(uint32_t body);

template <uint32_t First, uint32_t Count>
void flags(uint32_t body) {
    for (uint32_t k = 0; k < Count; k++) mem_w8(body + First + k, 1);
}

// Every player on the card.
template <void (*Fn)(uint32_t player)>
void players(uint32_t body) {
    const uint32_t n = mem_r32(body + kPlayerCount);
    for (uint32_t i = 0; i < n && i < kMostPlayers; i++) Fn(body + kPlayers + i * kPlayerSize);
}

// Missions open in Mission mode, as many as the story has reached. All 10 also open Survival.
void missions(uint32_t player) { mem_w8(player + 0x14, kMissions); }

// Story mode has no list of missions, only Continue: the mission it starts, counted from 0,
// with the lives it starts with. A player with no story yet has 0 lives, so give the 4 that a
// new story starts with.
auto& s_story = settings::slider("cheats.story_mission", "Cheats/Unlocks/Story", "Story mission", 10, 2, 10)
                    .help("The mission for the button below.");
int g_story = 10;  // guest thread: the mission of the request being done
void story(uint32_t player) {
    mem_w8(player + 0x13, (uint8_t)(g_story - 1));
    if ((int8_t)mem_r8(player + 0x12) <= 0) mem_w8(player + 0x12, 4);
}

// The teammates' medals, then the gold, silver and bronze badges: a bit for each mission. The
// flags found: a byte for each mission, 5 at the most.
void medals(uint32_t player) {
    for (uint32_t at = 0x1A; at <= 0x20; at += 2) mem_w16(player + at, mem_r16(player + at) | 0x3FF);
    for (uint32_t m = 0; m < kMissions; m++)
        if ((int8_t)mem_r8(player + 0x22 + m) < 5) mem_w8(player + 0x22 + m, 5);
}

// The versus weapons and items (0x91 to 0x9F), the Wolfen in versus (0xC4) and Xevious (0xC6).
// 0xC5 and 0xC7 stay as they are: this version's Bonus Game menu has only Xevious.
void extras(uint32_t body) {
    for (uint32_t at : {0x91, 0x92, 0x93, 0x94, 0x95, 0x97, 0x9F, 0xC4, 0xC6}) mem_w8(body + at, 1);
}

struct Unlock {
    const char* name;     // for SFASSAULT_UNLOCK and the log
    Set set;              // sets it in one copy of the body
    bool needs_player;    // kept in the players' own records: waits for the card's first player
};
// The masks below index this table.
constexpr Unlock kUnlocks[] = {
    {"peppy", flags<0xC2, 1>, false},   // earned after 15 versus matches
    {"wolf", flags<0xC3, 1>, false},    // earned with the teammates' medal on all 10 missions
    {"stages", flags<0xAA, 16>, false}, // every versus stage
    {"rules", flags<0xBA, 8>, false},   // every versus rule
    {"missions", players<missions>, true},
    {"medals", players<medals>, true},
    {"extras", extras, false},
    {"story", players<story>, true},    // changes the Continue point, so not in "all"
};
constexpr uint32_t kAll = (1u << (sizeof(kUnlocks) / sizeof(kUnlocks[0]) - 1)) - 1;
constexpr uint32_t kAny = (1u << (sizeof(kUnlocks) / sizeof(kUnlocks[0]))) - 1;
constexpr uint32_t bit(const char* name) {
    for (size_t i = 0; i < sizeof(kUnlocks) / sizeof(kUnlocks[0]); i++) {
        const char *a = kUnlocks[i].name, *b = name;
        while (*a && *a == *b) a++, b++;
        if (*a == *b) return 1u << i;
    }
    return 0;
}

auto& s_used = settings::toggle("cheats.unlocks_used", "Cheats/Unlocks", "Unlocks used")
                   .help("Set when a button on Cheats > Unlocks changed a memory card: runs since are modified.")
                   .flags(settings::Cheat)
                   .visible_if([] { return false; });

// What the buttons ask of the guest: a setting that the guest reads, so the input log holds each
// request with the frame it was taken at, and a replay sets the same bytes at the same frame.
// Without it a replay went on with the content locked: on Select Stage the same presses then
// chose another stage (issue #213). The value: the unlocks (bits 0 to 7, the order of kUnlocks),
// the story's mission (bits 8 to 11) and a count of the requests, so that each one is a change.
constexpr int kStoryShift = 8, kCountShift = 12, kCountMax = 0x3FFFF;
static_assert(sizeof(kUnlocks) / sizeof(kUnlocks[0]) <= kStoryShift);
auto& s_request = settings::slider("cheats.unlock_request", "Cheats/Unlocks", "Unlock request", 0, 0,
                                   (kCountMax << kCountShift) | 0xFFF)
                      .help("What the buttons on Cheats > Unlocks ask of the game. For recordings only.")
                      .flags(settings::Cheat | settings::AffectsGuest | settings::RunOnly)
                      .visible_if([] { return false; });
std::atomic<int> g_taken{0};         // the last request the guest took
std::atomic<uint32_t> g_pending{0};  // unlocks asked for, not yet set
std::atomic<uint32_t> g_frame{0};    // the last guest frame: the count GCN_INPUT keys on
bool g_backed_up = false;            // main thread
const bool g_log = getenv("SFASSAULT_UNLOCK_LOG") != nullptr;

bool save_loaded() {
    return mem_r8(kCardInUse) != 0 && mem_r32(kLive) == kVersion && mem_r32(kLive + 4) == kBodySize &&
           mem_r32(kCommitted) == kVersion && mem_r32(kCommitted + 4) == kBodySize;
}

// The main thread: a button, or the test switch.
void ask(uint32_t mask) {
    if (netplay::wanted() || !save_data::playing_on_card()) {
        fprintf(stderr, "[unlock] only on the memory card a normal run plays on: not in netplay or a replay\n");
        return;
    }
    if (!g_backed_up) {
        const save_data::BackupResult b = save_data::back_up(save_data::card_path(), "unlock", true);
        if (!b.ok) {  // no backup, no change
            fprintf(stderr, "[unlock] cannot back the card up: %s\n", b.err.c_str());
            return;
        }
        if (b.made) fprintf(stderr, "[unlock] card backed up to %s\n", b.path.c_str());
        g_backed_up = true;
    }
    // The menu holds the game, so several buttons can be used before the guest takes a request:
    // each new one then holds the others too.
    const int last = (int)s_request.value(), now = last != g_taken.load() ? last : 0;
    const int mission = mask & bit("story") ? s_story.get() : now >> kStoryShift & 0xF;
    const int count = (last >> kCountShift) % kCountMax + 1;
    s_request.set(count << kCountShift | mission << kStoryShift | (now & 0xFF) | (int)mask);
    if (!s_used.get()) s_used.set(true);
    if (g_log) fprintf(stderr, "[unlock] asked for %X\n", mask);
}

// The guest thread, at the end of each guest frame.
void frame(uint32_t frame) {
    g_frame.store(frame, std::memory_order_relaxed);
    const int request = s_request.get();
    if (request != g_taken.load(std::memory_order_relaxed)) {
        if (const int mission = request >> kStoryShift & 0xF) g_story = mission;
        g_pending.fetch_or((uint32_t)request & kAny);
        g_taken.store(request);
    }
    const uint32_t pending = g_pending.load(std::memory_order_relaxed);
    if (!pending || !save_loaded()) return;
    const bool has_player = mem_r32(kLive + kPlayerCount) != 0;
    uint32_t done = 0;
    for (size_t i = 0; i < sizeof(kUnlocks) / sizeof(kUnlocks[0]); i++) {
        if (!(pending >> i & 1) || (kUnlocks[i].needs_player && !has_player)) continue;
        kUnlocks[i].set(kLive);
        kUnlocks[i].set(kCommitted);
        done |= 1u << i;
        if (g_log) fprintf(stderr, "[unlock] frame %u: %s set\n", frame, kUnlocks[i].name);
    }
    if (done) g_pending.fetch_and(~done);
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
    if (g_pending.load()) return "Unlocks: waiting for the game to load a save with a player from the memory card.";
    return nullptr;
}

const bool g_hint = (menu::hint(hint), true);

constexpr const char* kPath = "Cheats/Unlocks";
// The page puts the buttons of one section on one line: short sections, so that none is cut off.
constexpr const char* kSingle = "Cheats/Unlocks/Missions and extras";
constexpr const char* kVersus = "Cheats/Unlocks/Versus";
constexpr const char* kConfirm =
    "This change is permanent on this memory card: the game cannot lock it again. The port backs the card up "
    "first, in saves\\backups\\. The game writes the change to the card at its next save. Unlock?";

const bool g_page =
    (menu::note(kPath,
                "Unlocks content on the memory card you play on, as if you had earned it. The change is "
                "permanent on that card. Before the first change, the card is backed up in saves\\backups\\ "
                "(see Game > Save data, where you can restore it). The game writes the change at its next save, for "
                "example after a mission or a versus match. Using a button marks the run as modified. "
                "Every button except Story only adds content; it does not change play."),
     menu::button(kPath, "Everything", [] { ask(kAll); }, "All of the buttons below, except Story.", kConfirm),
     menu::button(kSingle, "Every mission", [] { ask(bit("missions")); },
                  "All 10 missions in Mission mode, and Survival mode, for every player on the card. Earned by "
                  "playing the story.",
                  kConfirm),
     menu::button(kSingle, "Every medal", [] { ask(bit("medals")); },
                  "The bronze, silver and gold badges, the teammates' medal and the 5 flags of each mission, for "
                  "every player on the card. The scores do not change.",
                  kConfirm),
     menu::button(kSingle, "Bonus extras", [] { ask(bit("extras")); },
                  "Xevious in Bonus Game (earned with every silver badge), and for versus mode the Wolfen and the "
                  "weapons that versus matches and the flags earn. The Wolfen appears after the game loads the save "
                  "again.",
                  kConfirm),
     menu::button(kVersus, "Peppy", [] { ask(bit("peppy")); },
                  "Peppy on Select Player. Earned after 15 versus matches.", kConfirm),
     menu::button(kVersus, "Wolf", [] { ask(bit("wolf")); },
                  "Wolf on Select Player. Earned with the teammates' medal on all 10 missions.", kConfirm),
     menu::button(kVersus, "Every stage", [] { ask(bit("stages")); },
                  "Every versus stage on Select Stage, including those earned by versus matches.", kConfirm),
     menu::button(kVersus, "Every rule", [] { ask(bit("rules")); },
                  "Every versus rule (the Rules list on Select Stage), including those earned by versus matches.",
                  kConfirm),
     menu::button("Cheats/Unlocks/Story", "Continue from this mission (changes play)", [] { ask(bit("story")); },
                  "Story mode's Continue starts at the mission chosen above, for every player on the card.",
                  "This replaces the point where Story mode continues, for every player on this memory card. The port "
                  "backs the card up first, in saves\\backups\\. The game writes the change to the card at its next "
                  "save. Change it?"),
     true);

}  // namespace
