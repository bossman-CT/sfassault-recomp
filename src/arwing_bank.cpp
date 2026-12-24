// Bank left and bank right on two buttons in the Arwing (issue #294).
//
// The game has one button for both sides, L: pressed a part of the way it banks, and its click
// rolls. fn_800474F0 reads the pad for the Arwing, on rails and in open flight. When L goes down
// (0.2 of its travel) it takes the side from the stick (right of -0.1 to 0.1 or left of it; in
// between, the side that the stick had last), and it keeps that side until L comes up.
// So one button cannot bank against the stick, and the pad alone cannot say the side: the game
// smooths the stick (each frame goes half of the way), so a short push to the other side would
// disturb the flight for about six frames.
//
// So the side goes to the game inside the pad, in a form that a real controller cannot make:
//
// - The filter's half (apply): while a bank button is held, the pad has D-pad left and right
//   together, and L's analog value says the side: 120 for left, 140 for right. L's click is the
//   roll, as in the game. A keyboard can press both D-pad keys, but its L is 0 or 255.
// - The game's half: where the game reads its four pads, a patch (8001690C) takes the mark out of
//   the buttons and keeps the side for that pad's channel, so nothing else in the game sees the
//   D-pad. Where the game keeps L's side, a patch (800479AC) stores the marked side in its place.
//   Without a mark both do what the game did.
//
// The input log and netplay carry pads, so replays and online play need nothing more, and each
// player can have a layout of their own.
//
// A button holds the bank while it is held. A second press of the same button within kAgain
// seconds rolls, and so does a trigger's click. With both held, the last one pressed counts.
#include "arwing_bank.h"
#include "gx/render.h"
#include "runtime.h"

#include <cstdint>

namespace arwing_bank {
namespace {

constexpr float kOn = 0.25f, kOff = 0.15f;             // a trigger banks from, and until
constexpr float kClickOn = 0.9f, kClickOff = 0.8f;     // ... and clicks from, and until
constexpr float kAgain = 0.35f;                        // seconds from one press to the next for a roll
constexpr int kPulse = 2, kSettle = 2;                 // game frames that L's click is held, and let go
constexpr uint16_t kMark = PAD_LEFT | PAD_RIGHT;
constexpr uint8_t kLeftValue = 120, kRightValue = 140;  // L's analog value with the mark

struct State {
    bool active = false;
    bool held[2] = {}, clicked[2] = {};
    uint64_t pressed[2] = {};  // guest time of the last press that can still become a double one; 0 for none
    int side = -1;             // the bank's side: 0 left, 1 right, -1 none
    bool roll = false;         // a roll is asked for and not given yet
    int roll_side = 0;
    int pulse = 0, settle = 0;
    uint32_t frame = 0;
};
State g_state[4];

}  // namespace

void reset(int port) { g_state[port] = State(); }

void apply(int port, PadState& p, const Press& left, const Press& right) {
    State& s = g_state[port];
    const Press* const in[2] = {&left, &right};
    const uint64_t now = now_ticks();
    const uint32_t frame = gx::g_frames_submitted.load();
    // What is held as the scheme comes into force (a mission starts, the pause ends) banks, but
    // does not roll.
    const bool first = !s.active;
    s.active = true;
    for (int i = 0; i < 2; i++) {
        const bool was = s.held[i], clicked = s.clicked[i];
        s.held[i] = in[i]->depth > (was ? kOff : kOn);
        s.clicked[i] = in[i]->click && in[i]->depth > (clicked ? kClickOff : kClickOn);
        bool roll = false;
        if (s.held[i] && !was) {
            s.side = i;
            roll = !first && s.pressed[i] && (float)(now - s.pressed[i]) < kAgain * (float)TB_FREQ;
            s.pressed[i] = roll || first ? 0 : now;
        }
        if (s.clicked[i] && !clicked && !first) {
            roll = true;
            s.pressed[i] = 0;
        }
        if (roll) s.roll = true, s.roll_side = i, s.side = i;
    }
    if (s.side >= 0 && !s.held[s.side]) s.side = s.held[1 - s.side] ? 1 - s.side : -1;

    // L's click, for a whole number of game frames, since the game reads the pad once a frame.
    if (frame != s.frame) {
        s.frame = frame;
        if (s.pulse > 0) {
            if (--s.pulse == 0) s.settle = kSettle;
        } else if (s.settle > 0) {
            s.settle--;
        }
    }
    if (s.roll && s.pulse == 0 && s.settle == 0) {
        s.roll = false;
        s.pulse = kPulse;
    }
    const int side = s.pulse > 0 || s.roll ? s.roll_side : s.side;
    if (side < 0) return;
    p.buttons |= kMark;
    p.trig_l = side ? kRightValue : kLeftValue;
    if (s.pulse > 0) p.buttons |= PAD_L;
}

}  // namespace arwing_bank

// ---- The game's half: the guest thread ----

namespace {
uint8_t g_side[4];  // each channel's marked side this frame, as the game counts it: 0 none, 1 left, 2 right
}

// The patch at 8001690C: the buttons held on `chan`, as the game is about to use them, and L's
// analog value there, after the console's dead zone and scale: kLeftValue reads 153 and kRightValue
// 187. Any other value is the player's own D-pad.
extern "C" uint32_t sfa_pad_held(uint32_t chan, uint32_t held, int32_t l) {
    if (chan > 3) return held;
    g_side[chan] = 0;
    if ((held & 3u) != 3u || (l != 153 && l != 187)) return held;  // 3: D-pad left and right
    g_side[chan] = l == 187 ? 2 : 1;
    return held & ~3u;
}

// The patch at 800479AC: the side that L's bank has on `chan`. 0 leaves it to the game.
extern "C" uint32_t sfa_bank_side(uint32_t chan) { return chan < 4 ? g_side[chan] : 0; }
