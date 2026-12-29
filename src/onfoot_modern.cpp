// The Modern on-foot scheme (issue #48): Controls > On foot > Aiming = Modern.
//
// The game turns and pitches the pilot at a rate set by the C-stick (Dual Stick controller
// setting), in step with its own frames: almost nothing below 8 of the pad's 100, then in
// proportion to the deflection above 5, up to its top speed from 75: 100.8 degrees a second at
// 30, 60 and 120 frames a second (docs/dev/onfoot-controls.md). Modern works in those terms, a
// share of the top speed each game frame. It
// decides the share the player wants -- from the right stick through a radial dead zone, a
// response curve from the game's slowest turn up to a speed set for each axis, and an
// acceleration; from the gyro by how far it moves -- and gives the game the
// deflection for it. What a deflection can't give in a frame (a quick turn past the top
// speed, the rounding to whole units) is kept and given in the following frames.
//
// A share holds at any frame rate, since a frame is that much shorter. What lasts longer than a
// frame goes by time (issue #300): the gyro's movement is added up at every input poll, on the guest's
// clock, and becomes frames of top speed by the game's frame rate; the acceleration and the most
// that may wait are set for 60 frames a second and scaled to the rate.
//
// This only changes the pad on its way to the game, so the input log records the result and
// replays need nothing more. Movement (the left stick) and every button are left as they
// are. The mouse adds to the C-stick after this (vehicle_aim.cpp), with either scheme.
#include "onfoot_modern.h"
#include "frame_rate.h"
#include "input_ports.h"
#include "runtime.h"
#include "settings.h"
#include "gx/render.h"

#include <algorithm>
#include <cmath>

namespace onfoot_modern {
namespace {

const char* const kPath = "Controls/On foot";

auto& s_scheme = settings::choice("controls.onfoot.scheme", kPath, "Aiming", {"Original", "Modern"}, 0)
                     .help("Original: the game's own aiming. Modern: the right stick with a dead zone, a response "
                           "curve, acceleration and a speed for each axis, plus gyro aiming if turned on "
                           "below. Works with the game's Dual Stick controller setting (Options > User Settings > "
                           "your player > Controller Setting), where the C-stick aims; with the others the game's "
                           "own aiming stays. Up and down follow the game's Invert Y Axis for the pilot and Flip "
                           "aim up/down on foot, as with Original.");
bool modern() { return s_scheme.get() == 1; }
auto& s_sens_x = settings::slider("controls.onfoot.sensitivity_x", kPath, "Horizontal speed", 0.75f, 0.2f, 1.0f)
                     .format("%.2f")
                     .help("Turn speed with the right stick all the way over, as a share of the game's top speed "
                           "(about 100 degrees a second). Acceleration takes it the rest of the way.")
                     .enabled_if(modern, "With Aiming set to Modern");
auto& s_sens_y = settings::slider("controls.onfoot.sensitivity_y", kPath, "Vertical speed", 0.6f, 0.2f, 1.0f)
                     .format("%.2f")
                     .help("Looking up and down with the right stick all the way, as a share of the game's top speed.")
                     .enabled_if(modern, "With Aiming set to Modern");
auto& s_curve = settings::slider("controls.onfoot.curve", kPath, "Response curve", 2.0f, 1.0f, 3.0f)
                    .format("%.1f")
                    .help("How speed grows with how far the stick is pushed. 1 is a straight line, as the game "
                          "has it; 2 and above keep small movements slow for fine aim and save speed for the "
                          "edge.")
                    .enabled_if(modern, "With Aiming set to Modern");
auto& s_deadzone = settings::slider("controls.onfoot.deadzone", kPath, "Dead zone", 0.08f, 0.0f, 0.3f)
                       .format("%.2f")
                       .help("How far the right stick moves before it aims, as a share of its travel, measured "
                             "around the centre (radial). Raise it if the view drifts.")
                       .enabled_if(modern, "With Aiming set to Modern");
auto& s_accel = settings::toggle("controls.onfoot.acceleration", kPath, "Acceleration", true)
                    .help("Holding the right stick at the edge speeds turning up to the game's top speed after a "
                          "moment, for quick turns without giving up fine aim.")
                    .enabled_if(modern, "With Aiming set to Modern");
auto& s_gyro = settings::toggle("controls.onfoot.gyro", kPath, "Gyro aiming", false)
                   .help("Turning the controller (DualShock 4, DualSense, Switch Pro and the like) turns the view, "
                         "on foot only. Uses the gyro dead zone, smoothing and hold button set for the port in "
                         "controls.txt, and none of its other gyro settings.")
                   .enabled_if(modern, "With Aiming set to Modern");
auto& s_gyro_sens = settings::slider("controls.onfoot.gyro_sensitivity", kPath, "Gyro speed", 1.5f, 0.25f, 5.0f)
                        .format("%.2fx")
                        .help("At 1 the view turns as far as the controller does, the same at 30, 60 and 120 frames a "
                              "second. The game's top speed (100 degrees a second) still limits how fast; a quicker "
                              "turn catches up a moment later.")
                        .enabled_if(modern, "With Aiming set to Modern");

// The game's response: the share of its top speed a deflection gives each frame. Below kFirst the
// aim still turns, and the pilot's body follows when the aim is about 22 degrees ahead of it. There the
// game's smoothing settles a little under the line when the stick goes up to a deflection, and a
// little over it when the stick comes down (docs/dev/onfoot-controls.md): the line is the middle.
constexpr int kZero = 5;     // where the line meets zero
constexpr int kLeast = 8;    // the smallest deflection used: about 4 degrees a second
constexpr int kFirst = 14;   // the stick's slowest turn
constexpr int kFull = 75;    // the top speed's deflection
constexpr float kTop = 100.8f;  // degrees a second at the top speed, at every frame rate
float share_of(int d) { return d >= kFull ? 1.0f : d < kLeast ? 0.0f : (float)(d - kZero) / (kFull - kZero); }
const float kSlowest = share_of(kFirst), kLeastShare = share_of(kLeast);

struct Axis {
    float owed = 0.0f;      // top-speed frames asked for and not yet given
    bool rotation = false;  // some of it is the gyro's, which is given in full
    float last = 0.0f;      // what the deflection given last gives each frame
};

// After `frames` frames of the last deflection, the deflection that gives the most of what is
// owed in the next frame (keeping at most `keep` owed).
int deflect(Axis& a, int frames, float keep) {
    a.owed = std::clamp(a.owed - a.last * (float)frames, -keep, keep);
    if (std::fabs(a.owed) < 0.01f) a.rotation = false;
    const float want = std::fabs(a.owed);
    int d = 0;
    // From rest a slow turn waits for two frames' worth of the least deflection, so that a very slow one is
    // not given as single frames, which the game smooths away.
    if (want >= kLeastShare * (a.last != 0.0f ? 0.5f : 2.0f))
        d = std::clamp((int)std::lround(kZero + want * (kFull - kZero)), kLeast, kFull);
    if (a.owed < 0) d = -d;
    a.last = share_of(std::abs(d)) * (d < 0 ? -1.0f : 1.0f);
    return d;
}

// The right stick's share of the top speed along one axis: nothing for the first 5% of the
// axis's part of the push (so pushing straight up doesn't drift sideways), then from the
// game's slowest turn up to `top` along the curve.
float shape(float v, float top) {
    const float n = (std::fabs(v) - 0.05f) / 0.95f;
    if (n <= 0.0f) return 0.0f;
    const float hi = std::max(top, kSlowest);
    return (v < 0 ? -1.0f : 1.0f) * (kSlowest + (hi - kSlowest) * std::pow(std::min(n, 1.0f), s_curve.get()));
}

uint8_t to_pad(int d) { return (uint8_t)std::clamp(128 + d, 1, 255); }

struct State {
    Axis x, y;
    float held = 0.0f;   // 60ths of a second the stick has been at the edge
    float boost = 0.0f;  // the acceleration, 0 to 1
    float turn_x = 0.0f, turn_y = 0.0f;  // the gyro's since that frame, in seconds of top speed
    bool active = false;
    uint64_t at = 0;     // guest time of the last poll
    uint32_t frame = 0;  // the game frame last worked out
    uint8_t out_x = 0x80, out_y = 0x80;  // the C-stick it gave
};
State g_state[4];

}  // namespace

bool enabled() { return modern(); }
float gyro_turn() { return modern() && s_gyro ? s_gyro_sens.get() : 0.0f; }

unsigned apply(int port, PadState& p, bool active) {
    if (port < 0 || port > 3) return 0;
    State& s = g_state[port];
    const bool on = active && modern() && p.connected;
    const unsigned want = on ? (s_gyro ? input_ports::WantGyro : 0u) : 0u;
    if (!on) {
        s = State();
        return want;
    }
    input_ports::Raw r;
    input_ports::raw(port, r);

    // The gyro: degrees a second for the time since the last poll, as seconds of the top speed.
    const uint64_t now = now_ticks();
    const float dt = s.active ? std::clamp((float)(now - s.at) / (float)TB_FREQ, 0.0f, 0.1f) : 0.0f;
    s.at = now;
    if (r.gyro) {
        const float k = s_gyro_sens.get() / kTop * dt;
        s.turn_x += r.gx * k;
        s.turn_y += r.gy * k;
    }

    // Worked out once a game frame, since the game reads the pad once a frame, so that what a
    // deflection gave is known: its share for each frame it stood.
    const uint32_t frame = gx::g_frames_submitted.load();
    if (!s.active) {
        s.active = true;
        s.frame = frame - 1;
    }
    if (frame == s.frame) {
        p.cstick_x = s.out_x;
        p.cstick_y = s.out_y;
        return want;
    }
    const int frames = (int)std::min<uint32_t>(frame - s.frame, 8);
    s.frame = frame;
    const float fps = frame_rate::shown();
    const float sixtieths = frames * 60.0f / fps;  // how long they lasted

    // The right stick: a radial dead zone, then each axis's part of the push through the
    // curve, up to its speed, which the acceleration raises to the top speed.
    float want_x = 0.0f, want_y = 0.0f;
    if (r.pad) {
        const float m = std::hypot(r.rx, r.ry), dz = s_deadzone.get();
        if (m > dz) {
            const float n = std::min((m - dz) / std::max(1.0f - dz, 0.01f), 1.0f);
            if (s_accel && n > 0.9f) {
                s.held += sixtieths;
                if (s.held > 7.0f) s.boost = std::min(s.boost + sixtieths / 15.0f, 1.0f);  // after 0.12 s, over 0.25 s
            } else {
                s.held = s.boost = 0.0f;
            }
            const float sx = s_sens_x.get(), sy = s_sens_y.get();
            want_x = shape(n * r.rx / m, sx + (1.0f - sx) * s.boost);
            want_y = shape(n * r.ry / m, sy + (1.0f - sy) * s.boost);
        } else {
            s.held = s.boost = 0.0f;
        }
    }
    // Letting go of the stick stops at once: what its rounding left is dropped, unless the
    // gyro is owed some of it.
    if (want_x == 0.0f && !s.x.rotation) s.x.owed = s.x.last * frames;
    if (want_y == 0.0f && !s.y.rotation) s.y.owed = s.y.last * frames;
    s.x.owed += want_x * frames;
    s.y.owed += want_y * frames;
    // The gyro's movement, as frames of the top speed.
    if (s.turn_x != 0.0f) s.x.owed += s.turn_x * fps, s.x.rotation = true;
    if (s.turn_y != 0.0f) s.y.owed += s.turn_y * fps, s.y.rotation = true;
    s.turn_x = s.turn_y = 0.0f;
    // How much may wait: about a frame for the stick, so letting go stops at once; more for
    // the gyro, so a quick turn is given in full a moment later: 50 and 10 60ths of a second (less
    // up and down, where the game stops at its limit).
    const float rate = fps / 60.0f;
    const float keep_x = s.x.rotation ? 50.0f * rate : 1.5f + frames, keep_y = s.y.rotation ? 10.0f * rate : 1.5f + frames;
    s.out_x = to_pad(deflect(s.x, frames, keep_x));
    s.out_y = to_pad(deflect(s.y, frames, keep_y));
    p.cstick_x = s.out_x;
    p.cstick_y = s.out_y;
    return want;
}

}  // namespace onfoot_modern
