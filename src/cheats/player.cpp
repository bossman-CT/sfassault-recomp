// Cheats > Gameplay (issue #227): infinite health, weapon ammo, smart bombs, boost and lives for
// player 1. Each is a toggle, off by default. While one is on, it sets the game's own value to
// its full amount at the end of each guest frame (settings: while_on), after the game took
// away what the frame cost. Nothing else changes: with every toggle off, no guest memory is
// written and the game stays exact.
//
// docs/dev/cheats.md has the addresses. In short:
//
// - The pilot (player table 0x802A2B60, +0) has its health at +0xDE and the full amount at
//   +0xE0. Its vehicle (pilot +0x100) has its own at +0xEA and +0xEC. A value of 0 is left
//   alone: the pilot or the vehicle is already lost, and the game is on its way to a new one.
// - Ammo is an array in the pilot, one s16 for each weapon ID. Below 0 is unlimited, 0 is a
//   weapon the pilot does not have. The most a weapon can hold is in the weapon table.
// - Smart bombs are a byte in the Arwing, 9 at the most.
// - Boost has a place and a full amount for each kind of vehicle. In the Landmaster the gauge is
//   for the hover; its boost is free.
// - Lives are a signed byte of their own, 99 at the most, for the story and the missions.
//
// The player table holds copies of these for the picture on the screen. They are set too, so
// that the screen agrees in the same frame.
//
// The toggles are settings that the guest reads (AffectsGuest): a recording holds them and its
// replay uses the recording's own. Not in netplay: only one player would have them.
//
// A line in the log (saves/last-run.log) says when a cheat goes on or off.
// SFASSAULT_CHEAT_LOG=1 also prints each value that a cheat put back, and each value that
// changed while its cheat was off, for tests.
#include "menu.h"
#include "netplay.h"
#include "runtime.h"
#include "settings.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace {

constexpr uint32_t kTable = 0x802A2B60;  // player 1's entry
constexpr uint32_t kTableBombs = 0x0B, kTableLives = 0x15, kTableHealth = 0x18, kTableRide = 0x1C, kTableBoost = 0x20;
constexpr uint32_t kLives = 0x802A2D20;  // s8
constexpr uint32_t kMode = 0x802A2C9D;   // u8: 1 in versus

constexpr uint32_t kKind = 0x04, kUpdate = 0x20;                 // of every object
constexpr uint32_t kBombs = 0xE7;                                // u8, a pilot's and an Arwing's
constexpr uint32_t kHealth = 0xDE, kHealthFull = 0xE0;           // s16, a pilot's
constexpr uint32_t kRideHealth = 0xEA, kRideHealthFull = 0xEC;   // s16, a vehicle's
constexpr uint32_t kVehicle = 0x100, kAmmo = 0x21A;              // a pilot's; ammo is s16 [kWeapons]
constexpr uint32_t kPilotUpdate = 0x8007871C;

constexpr uint32_t kWeaponTable = 0x8022BB20, kWeaponStride = 36, kWeaponMost = 8;  // s16 at +8
constexpr int kWeapons = 17;

constexpr uint8_t kArwing = 6, kLandmaster = 7;
constexpr uint32_t kRailArwing = 0x800514B8, kOpenArwing = 0x8004AE38;  // the update functions
constexpr uint32_t kRailBoost = 0x380, kOpenBoost = 0x330;              // float, 180 when full
constexpr uint32_t kTankBoost = 0xEE;                                   // s16, 1001 when full: the hover
constexpr uint32_t kArwingFull = 0x43340000;                            // 180.0f
constexpr uint32_t kOne = 0x3F800000;                                   // 1.0f
constexpr int kTankFull = 1001, kBombsFull = 9, kLivesFull = 99;

const bool g_log = getenv("SFASSAULT_CHEAT_LOG") != nullptr;
uint32_t g_frame = 0;

bool is_object(uint32_t a) { return a >= 0x80000000u && a < 0x817FF000u && (a & 3) == 0; }

// Player 1's pilot in play, or 0: in the menus, between missions, and in netplay.
uint32_t pilot() {
    if (netplay::active()) return 0;
    const uint32_t p = mem_r32(kTable);
    return is_object(p) && mem_r32(p + kUpdate) == kPilotUpdate ? p : 0;
}
uint32_t vehicle(uint32_t p) {
    const uint32_t v = p ? mem_r32(p + kVehicle) : 0;
    return is_object(v) ? v : 0;
}
uint8_t kind(uint32_t object) { return mem_r8(object + kKind); }

int s16(uint32_t a) { return (int16_t)mem_r16(a); }

void put_back(const char* what, int was, int full) {
    if (g_log) fprintf(stderr, "[cheats] frame %u: %s %d put back to %d\n", g_frame, what, was, full);
}

// Fills an s16 up to `full` when it is above 0 and below it.
bool fill16(uint32_t a, int full, const char* what) {
    const int v = s16(a);
    if (v <= 0 || full <= v) return false;
    put_back(what, v, full);
    mem_w16(a, (uint16_t)full);
    return true;
}

void health(uint32_t frame) {
    g_frame = frame;
    const uint32_t p = pilot(), v = vehicle(p);
    if (!p) return;
    const int full = s16(p + kHealthFull);
    fill16(p + kHealth, full, "health");
    if (s16(p + kHealth) > 0) fill16(kTable + kTableHealth, full, "health on the screen");
    if (!v) return;
    const int ride = s16(v + kRideHealthFull);
    fill16(v + kRideHealth, ride, "vehicle health");
    if (s16(v + kRideHealth) > 0) {
        fill16(p + kRideHealth, ride, "vehicle health, the pilot's copy");
        fill16(kTable + kTableRide, ride, "vehicle health on the screen");
    }
}

void ammo(uint32_t frame) {
    g_frame = frame;
    const uint32_t p = pilot();
    if (!p) return;
    for (int i = 0; i < kWeapons; i++) {
        char what[24];
        snprintf(what, sizeof what, "ammo of weapon %d", i);
        fill16(p + kAmmo + 2 * i, s16(kWeaponTable + kWeaponStride * i + kWeaponMost), what);
    }
}

void bombs(uint32_t frame) {
    g_frame = frame;
    const uint32_t p = pilot(), v = vehicle(p);
    if (!v || kind(v) != kArwing || s16(v + kRideHealth) <= 0) return;
    const int had = mem_r8(v + kBombs);
    if (had >= kBombsFull) return;
    put_back("bombs", had, kBombsFull);
    mem_w8(v + kBombs, kBombsFull);
    mem_w8(p + kBombs, kBombsFull);
    mem_w8(kTable + kTableBombs, kBombsFull);
}

void boost(uint32_t frame) {
    g_frame = frame;
    const uint32_t v = vehicle(pilot());
    if (!v) return;
    if (kind(v) == kArwing) {
        const uint32_t update = mem_r32(v + kUpdate);
        const uint32_t at = update == kRailArwing ? kRailBoost : update == kOpenArwing ? kOpenBoost : 0;
        if (!at || mem_r32(v + at) == kArwingFull) return;
        if (g_log) fprintf(stderr, "[cheats] frame %u: Arwing boost %08X put back to 180\n", frame, mem_r32(v + at));
        mem_w32(v + at, kArwingFull);
    } else if (kind(v) == kLandmaster) {
        const int had = s16(v + kTankBoost);
        if (had >= kTankFull) return;
        put_back("Landmaster hover", had, kTankFull);
        mem_w16(v + kTankBoost, kTankFull);
    } else {
        return;
    }
    mem_w32(kTable + kTableBoost, kOne);
}

void lives(uint32_t frame) {
    g_frame = frame;
    if (!pilot() || mem_r8(kMode) == 1) return;  // versus has none
    const int had = (int8_t)mem_r8(kLives);
    if (had >= kLivesFull) return;
    put_back("lives", had, kLivesFull);
    mem_w8(kLives, kLivesFull);
    mem_w8(kTable + kTableLives, kLivesFull);
}

constexpr const char* kPath = "Cheats/Gameplay";

settings::Typed<bool>& cheat(const char* key, const char* label, const char* help, void (*fn)(uint32_t)) {
    return settings::toggle(key, kPath, label)
        .help(help)
        .flags(settings::Cheat)
        .enabled_if([] { return !netplay::wanted(); }, "Not in online play.")
        .while_on(fn);
}

settings::Typed<bool>* const g_cheats[] = {
    &cheat("cheats.infinite_health", "Infinite health (changes play)",
           "Your health goes back to full after each hit, on foot and in the Arwing and the Landmaster. A fall "
           "can still cost a life.",
           health),
    &cheat("cheats.infinite_ammo", "Infinite weapon ammo (changes play)",
           "On foot, each weapon that you pick up keeps the most ammo it can hold.", ammo),
    &cheat("cheats.infinite_bombs", "Infinite smart bombs (changes play)",
           "The Arwing always has 9 smart bombs, the most the game allows.", bombs),
    &cheat("cheats.infinite_boost", "Infinite boost (changes play)",
           "The gauge for the Arwing's boost and the Landmaster's hover stays full. The Landmaster hovers until you "
           "press Hover again.", boost),
    &cheat("cheats.infinite_lives", "Infinite lives (changes play)",
           "You always have 99 lives, the most the game allows, in Story and Mission modes. When you turn it off, "
           "you keep the 99 lives, and the story saves them on the memory card.",
           lives),
};
constexpr size_t kCheats = sizeof(g_cheats) / sizeof(g_cheats[0]);

const bool g_note =
    (menu::note(kPath,
                "Every cheat here is for player 1 and changes play: a run with one on is a modified run, and the log "
                "(saves\\last-run.log) says so. Not in online play."),
     true);

// The log: each toggle as it goes on or off, as the guest sees it.
void say(uint32_t frame) {
    static bool was[kCheats];
    for (size_t i = 0; i < kCheats; i++) {
        const bool on = g_cheats[i]->get() && !netplay::active();
        if (on == was[i]) continue;
        was[i] = on;
        fprintf(stderr, "[cheats] %s is %s from frame %u%s\n", g_cheats[i]->key(), on ? "on" : "off", frame,
                on ? ": a modified run" : "");
    }
    // For tests: the values that fall while no cheat holds them.
    if (!g_log) return;
    const uint32_t p = pilot(), v = vehicle(p);
    static int last[5];
    const int now[5] = {p ? s16(p + kHealth) : 0, v ? s16(v + kRideHealth) : 0, v ? mem_r8(v + kBombs) : 0,
                        (int8_t)mem_r8(kLives), mem_r8(kMode)};
    static const char* const names[5] = {"health", "vehicle health", "bombs", "lives", "mode"};
    for (int i = 0; i < 5; i++)
        if (now[i] != last[i]) {
            fprintf(stderr, "[cheats] frame %u: %s is %d\n", frame, names[i], now[i]);
            last[i] = now[i];
        }
}

const bool g_hooked = (settings::on_guest_frame(say), true);

}  // namespace
