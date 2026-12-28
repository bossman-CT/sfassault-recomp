// See game_mode.h. The addresses are main.dol's (USA GF7E01, revision 0), found as
// docs/dev/onfoot-controls.md describes.
//
// The game keeps a table of four, one entry per player, at 0x802A2B60, 0x48 apart: +0 the
// player's pilot, the object that walks about on foot. It stays the same object while the
// pilot sits in a vehicle. A game object has its name (a string, "PILOT(FOX)" and so on, or
// "NULL") at +0x1C and its update function at +0x20; the top byte of +4 says what kind of
// object it is. A pilot's +0x100 is the vehicle it rides, 0 on foot, and the byte at +0x136
// the profile's controller setting: 0 Single Stick, 1 R Button Run, 2 Dual Stick (seen with
// each, and the same in the story as in versus).
//
// Riding on a wing (story mission 3, Fox on Falco's Arwing) also has the pilot's vehicle be an
// Arwing, kind 6, but not the one the player flies: its update function is 0x80055a4c, a flown
// Arwing's 0x8004AE38 (measured with the pilot on the wing and flying the same mission). The
// pilot there aims as on foot, with the controller setting's stick, the C-stick in Dual Stick,
// and the same sign: the C-stick up lowers the aim, as on foot with the game's default Invert Y.
// On foot: the pilot rides nothing. In a vehicle: kind 6 is the Arwing (all-range and on
// rails, seen in mission 1), kind 7 is taken to be the Landmaster (a parked one in versus on
// Katina Outpost has it). While the game is paused (0x80386B04 set, 0x8038593C clear; both
// agree in every scene looked at, story and versus) there is no mode, so the pause screen's
// cursor is never flipped. Without a pilot (the title, menus) there is none either.
#include "game_mode.h"
#include "mmu.h"
#include "netplay.h"

#include <cstdint>

namespace game_mode {
namespace {

constexpr uint32_t kPlayers = 0x802A2B60, kPlayerStride = 0x48, kPlayerRide = 0x14;
constexpr uint32_t kPaused = 0x80386B04, kRunning = 0x8038593C;
constexpr uint32_t kPilotUpdate = 0x8007871C, kWingArwingUpdate = 0x80055A4C;
constexpr uint32_t kObjKind = 0x04, kObjUpdate = 0x20, kPilotVehicle = 0x100, kPilotControls = 0x134;
constexpr uint32_t kPilotView = 0x3A0, kPilotInvert = 0x138;
constexpr uint32_t kTankControls = 0x304, kTankInvert = 0x308;
constexpr uint8_t kKindArwing = 6, kKindLandmaster = 7;

bool is_object(uint32_t a) { return a >= 0x80000000u && a < 0x81800000u && (a & 3) == 0; }

uint32_t peek(uint32_t a) {
    uint32_t v = 0;
    return vm_peek32(a, &v) ? v : 0;
}

// The Landmaster that the pilot drives, or 0.
uint32_t tank_of(uint32_t pilot) {
    const uint32_t v = peek(pilot + kPilotVehicle);
    return is_object(v) && peek(v + kObjKind) >> 24 == kKindLandmaster ? v : 0;
}

}  // namespace

bool hud_shown() {
    if (peek(kPaused) != 0 || peek(kRunning) == 0) return false;
    for (int p = 0; p < 4; p++) {
        const uint32_t pilot = peek(kPlayers + kPlayerStride * p);
        if (is_object(pilot) && peek(pilot + kObjUpdate) == kPilotUpdate) return true;
    }
    return false;
}

int player_of_port(int port) { return netplay::channel_of_port(port); }

Mode of_player(int player) {
    if (player < 0 || player > 3) return Mode::None;
    const uint32_t pilot = peek(kPlayers + kPlayerStride * player);
    if (!is_object(pilot) || peek(pilot + kObjUpdate) != kPilotUpdate) return Mode::None;
    if (peek(kPaused) != 0 || peek(kRunning) == 0) return Mode::None;
    const uint32_t vehicle = peek(pilot + kPilotVehicle);
    if (!vehicle) return Mode::OnFoot;
    if (!is_object(vehicle)) return Mode::None;
    switch (peek(vehicle + kObjKind) >> 24) {
    case kKindArwing: return peek(vehicle + kObjUpdate) == kWingArwingUpdate ? Mode::OnWing : Mode::Arwing;
    case kKindLandmaster: return Mode::Landmaster;
    default: return Mode::None;
    }
}

// The Landmaster has its own copy of the setting (the byte at +0x307) and of its Invert Y (the
// byte at +0x308), taken from the profile when the pilot gets in (issue #297).
Controls controls_of(int player) {
    if (player < 0 || player > 3) return Controls::Unknown;
    const uint32_t pilot = peek(kPlayers + kPlayerStride * player);
    if (!is_object(pilot) || peek(pilot + kObjUpdate) != kPilotUpdate) return Controls::Unknown;
    const uint32_t tank = tank_of(pilot);
    // The pilot's byte at +0x136, or the Landmaster's at +0x307.
    switch (tank ? peek(tank + kTankControls) & 0xFF : (peek(pilot + kPilotControls) >> 8) & 0xFF) {
    case 0: return Controls::SingleStick;
    case 1: return Controls::RButtonRun;
    case 2: return Controls::DualStick;
    default: return Controls::Unknown;
    }
}

// 0 is YES in both copies: seen with the profile's setting at each value (docs/dev/onfoot-controls.md).
bool up_looks_down(int player) {
    if (player < 0 || player > 3) return false;
    const uint32_t pilot = peek(kPlayers + kPlayerStride * player);
    if (!is_object(pilot) || peek(pilot + kObjUpdate) != kPilotUpdate) return false;
    const uint32_t tank = tank_of(pilot);
    return (tank ? peek(tank + kTankInvert) : peek(pilot + kPilotInvert)) >> 24 == 0;
}

// The player's entry in the table at 0x802A2B60 has, in the top byte of its +0x14 word, 1 while
// the game offers a vehicle (its "Press Z / Ride" prompt over the vehicle) and 0 otherwise.
// Found in mission 2's recording (issue #162): 0 until the pilot walked up to the Landmaster the
// game sends, 1 from then (the prompt faded in a few frames later) until the pilot got in, and
// 0 in the Landmaster. Only read on foot: elsewhere it is no offer of the player's.
bool vehicle_in_reach(int player) {
    if (of_player(player) != Mode::OnFoot) return false;
    return (peek(kPlayers + kPlayerStride * player + kPlayerRide) >> 24) != 0;
}

// The pilot's word at +0x3A0 holds its view: the byte at +0x3A2 is 1 while the scope is on and 0
// otherwise. Found in Cody's playthrough of 2026-12-18 (issue #178), with the sniper rifle on
// foot: each press of X changed the word one frame later, to 00020100 with the scope's view on
// the screen and to 02000000 with the normal view, and the camera's controller changed with it
// (80041E90 with the scope, 80041250 without). When the game closed the scope by itself, with
// no press, the word went to 03000000. A new pilot starts at 02020000.
Scope scope_of(int player) {
    if (of_player(player) != Mode::OnFoot) return Scope::Unknown;
    const uint32_t pilot = peek(kPlayers + kPlayerStride * player);
    return (peek(pilot + kPilotView) >> 8 & 0xFF) == 1 ? Scope::On : Scope::Off;
}

const char* name(Controls c) {
    switch (c) {
    case Controls::SingleStick: return "Single Stick";
    case Controls::DualStick: return "Dual Stick";
    case Controls::RButtonRun: return "R Button Run";
    default: return "unknown";
    }
}

// The title and its menus are m2.rel (module 6), whose menu task (update at 0x11B9C into the
// module's code) keeps the screen it shows in the byte at +0x50 -- 0x5B the title waiting
// for Start, 0x5D the main menu, 0x5A and 0x5C, 0x5E and 0x5F coming and going -- and a 1 at
// +0x88 while that screen takes input. Found by logging the task through the title, the
// main menu, player select and back (see docs/dev/exit-to-desktop.md). The task is found
// through the task tree (0x802B2900: first task at +0, next at +0x18, update at +0x20) and
// the SDK's module list (0x800030C8: id at +0, next at +4, section table at +0x10).
FrontEnd front_end() {
    constexpr uint32_t kModules = 0x800030C8, kTasks = 0x802B2900;
    constexpr uint32_t kMenusModule = 6, kMenuUpdate = 0x11B9C;
    uint32_t m = peek(kModules), code = 0;
    for (int n = 0; m && n < 64 && !code; n++, m = peek(m + 4))
        if (peek(m) == kMenusModule) code = peek(peek(m + 0x10) + 8) & ~1u;  // section 1
    if (!code) return FrontEnd::Other;
    uint32_t t = peek(kTasks);
    for (int n = 0; is_object(t) && n < 512; n++, t = peek(t + 0x18)) {
        if (peek(t + kObjUpdate) != code + kMenuUpdate) continue;
        if (peek(t + 0x88) != 1) return FrontEnd::Other;
        switch (peek(t + 0x50) >> 24) {
        case 0x5B: return FrontEnd::Title;
        case 0x5D: return FrontEnd::MainMenu;
        default: return FrontEnd::Other;
        }
    }
    return FrontEnd::Other;
}

const char* name(Mode m) {
    switch (m) {
    case Mode::OnFoot: return "on foot";
    case Mode::OnWing: return "on a wing";
    case Mode::Arwing: return "Arwing";
    case Mode::Landmaster: return "Landmaster";
    default: return "none";
    }
}

}  // namespace game_mode
