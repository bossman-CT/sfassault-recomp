// Tighter bank turns for the Arwing in open flight (issue #294), an option, off by default.
//
// The game's own flight in open areas (fn_8004DB24) turns 90 degrees a second at full stick. A bank
// to the side of the turn adds 0.4 times the stick's travel past 0.2, up to 32%: 118.8 degrees a second. The
// brake halves the stick (fn_8004AE38), so a braked bank turn is only 55.8 degrees a second.
//
// With the option, the bank adds 1.0 times that travel (162 degrees a second at full stick), and the
// brake does not halve the stick to the side while the ship banks to the side of the turn. The
// stick's up and down, a turn with no bank, a bank to the other side, and the roll stay as they are.
//
// On rails nothing changes: a bank there already turns the ship at 108 degrees a second instead of 72, the
// brake does not slow it, and the game stops the turn at 40 degrees from the path.
//
// The CPU players' pads never bank (bot_vehicle.cpp), so they get nothing from it. The setting is
// one the guest reads: latched at a frame boundary, logged for replays, and the host's online, so
// both players always have the same turn.
#include "runtime.h"
#include "settings.h"

namespace {
auto& s_tight = settings::toggle("controls.arwing.tight_turns", "Controls/Arwing", "Tighter bank turns", false)
                    .flags(settings::AffectsGuest)
                    .help("In open flight, a bank to the side of the turn makes the Arwing turn about a third faster than in "
                          "the original, and the brake no longer slows that turn. On rails nothing changes. For "
                          "every player; online, the host's setting counts for both. Off is the original.");

// The vehicle's fields (docs/dev/onfoot-controls.md): the stick to the side, and the bank (-1, 0, 1).
constexpr uint32_t kStickX = 0x134, kBank = 0x13C;
constexpr uint32_t kGain = 0x803878B8;  // the game's 0.4
}  // namespace

// The patches at 8004DC14 and 8004DC3C: what the bank adds to the turn, into f1.
extern "C" void sfa_arwing_bank_gain(CPU* c) {
    const double v = s_tight.get() ? 1.0 : LDF32(kGain);
    c->f[1].d = v;
    c->ps1[1] = v;
}

// The patch at 8004B058: the store of the stick that the brake halved (f0), for the vehicle in r30.
extern "C" void sfa_arwing_brake_stick(CPU* c) {
    const uint32_t vehicle = c->r[30];
    if (s_tight.get() && LDF32(vehicle + kStickX) * LDF32(vehicle + kBank) > 0.0) return;  // stays whole
    STF32(vehicle + kStickX, c->f[0].d);
}
