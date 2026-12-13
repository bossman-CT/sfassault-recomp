// Versus sparring bots (issue #153): Game > Versus > Versus bots and Bot skill.
//
// The original game has no computer players: versus needs two to four people. A bot here is a
// synthetic controller on an empty port. It is one more input source for the port, like a
// gamepad or a GCN_INPUT script: an input filter (input_ports::add_filter) that, on a port with
// nothing plugged in, says the port is connected and writes the pad. Each update it reads the
// match from guest memory and decides what to press. The game's code is not changed.
//
// - Ports. With N bots, the first N ports from port 2 that have no controller (and no scripted
//   presses) are bots. A controller plugged in later takes its port back, and the bot moves up.
//   Bots take ports only from the versus menus to the next title or main menu, so the story
//   and the title see no extra controller whatever the setting says.
// - Joining. The versus menus are one task of m2.rel (module 6, update at 0x6918 into the
//   module's code). Like the title's task (game_mode.cpp) it keeps the screen it shows in the
//   byte at +0x50 and a 1 at +0x88 while that screen takes input. Screen 0x07 is Select Player.
//   There the bot presses A now and then: profile (Guest), character (the port's default) and
//   handicap. Player 1 picks the rest of the menus, the stage and the number of players, and
//   presses Start.
// - On foot (game_mode::of_player). The bot turns toward the nearest opponent and pitches its
//   aim at it, walks to a middle range (closer to one on another level, and jumps toward one
//   above it), dodges to the side, and shoots when its aim is close. When walking at the
//   opponent brings it no closer, it walks at an angle for a while; when it does not move at
//   all, it jumps and turns away. In a vehicle, paused, or with no pilot it holds the pad
//   neutral. It plays with the controller setting of its profile (Guest: Single Stick).
// - Skill changes the reaction delay (how old the opponent positions it acts on are), the aim
//   error, the fire rate and the aim it needs before it shoots.
//
// The input log records the pad the filter leaves, the bot's included, so a replay plays the
// same match back whatever the settings say then. With 0 bots the filter changes nothing.
// In a netplay session there are no bots: the other side would not see them.
//
// Addresses (main.dol, USA GF7E01 revision 0) and the pilot's fields: game_mode.cpp and
// docs/dev/free-aim.md. See docs/dev/versus-bots.md.
// SFASSAULT_BOT_LOG=1 prints what each bot sees and does, twice a second.
#include "frame_rate.h"
#include "game_mode.h"
#include "gx/render.h"
#include "input_ports.h"
#include "mmu.h"
#include "netplay.h"
#include "settings.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

using game_mode::Controls;
using game_mode::Mode;

auto& s_count = settings::slider("game.versus_bots", "Game/Versus", "Versus bots", 0, 0, 3)
                    .help("Computer players for versus, on empty controller ports from port 2. The original game "
                          "has none. Pick the number of players as usual: each bot joins Select Player by itself. "
                          "Bots fight on foot only: they do not use vehicles or items and do not find their way "
                          "around walls. Off in online play. 0 plays as the original.");
auto& s_skill = settings::choice("game.bot_skill", "Game/Versus", "Bot skill", {"Easy", "Normal", "Hard"}, 1)
                    .help("How well the bots aim and how quickly they react. Easy reacts late, misses often and "
                          "shoots slowly. Hard reacts quickly and aims well.");

const bool g_log = getenv("SFASSAULT_BOT_LOG") != nullptr;

constexpr uint32_t kPlayers = 0x802A2B60, kPlayerStride = 0x48;
constexpr uint32_t kPilotPos = 0x70, kPilotAngles = 0x154;  // x, y, z floats; s16 pitch at +0x154, yaw at +0x156
constexpr uint32_t kPilotAimPitch = 0x1E0;                  // s16, positive aims down
// The lock table: +0 the ID of what the player's reticle locks on, or -1 (free-aim.md, "Lock-on").
// The game locks only on what a ray from the gun reaches, so no lock while aimed at an opponent
// in range means something is in the way.
constexpr uint32_t kLocks = 0x802B2530, kLockStride = 0x20;
constexpr uint32_t kModules = 0x800030C8, kTasks = 0x802B2900;
constexpr uint32_t kMenusModule = 6, kVersusMenuUpdate = 0x6918;
constexpr uint8_t kSelectPlayer = 0x07;

uint32_t peek(uint32_t a) {
    uint32_t v = 0;
    return vm_peek32(a, &v) ? v : 0;
}
float peekf(uint32_t a) {
    const uint32_t v = peek(a);
    float f;
    memcpy(&f, &v, 4);
    return std::isfinite(f) ? f : 0.0f;
}

// The versus menus' task: whether it runs, and whether it shows Select Player and takes input.
struct VersusMenu {
    bool present = false, select_player = false;
};
VersusMenu versus_menu() {
    VersusMenu v;
    uint32_t m = peek(kModules), code = 0;
    for (int n = 0; m && n < 64 && !code; n++, m = peek(m + 4))
        if (peek(m) == kMenusModule) code = peek(peek(m + 0x10) + 8) & ~1u;  // section 1
    if (!code) return v;
    uint32_t t = peek(kTasks);
    for (int n = 0; t >= 0x80000000u && t < 0x81800000u && n < 512; n++, t = peek(t + 0x18)) {
        if (peek(t + 0x20) != code + kVersusMenuUpdate) continue;
        v.present = true;
        v.select_player = peek(t + 0x88) == 1 && (peek(t + 0x50) >> 24) == kSelectPlayer;
        break;
    }
    return v;
}
// Read once an update, at port 1's turn in the filter.
VersusMenu g_menu;
// From the versus menus to the next title or main menu: while bots may take ports. Elsewhere
// (the story, the title) no port is touched, whatever the setting says.
bool g_versus;

struct Skill {
    float react;      // s: the opponent positions it acts on are this old
    float aim_error;  // degrees: the most its aim wanders from the opponent
    float fire_gap;   // s between shots, on average
    float fire_cone;  // degrees: shoots when its aim is this close
    float turn_gain;  // stick units per degree of aim error
};
constexpr Skill kSkills[3] = {
    {0.50f, 10.0f, 1.10f, 14.0f, 2.0f},  // Easy
    {0.25f, 5.0f, 0.55f, 9.0f, 3.0f},    // Normal
    {0.10f, 1.5f, 0.30f, 6.0f, 4.0f},    // Hard
};

// Units. On its own level it walks closer beyond kFar and backs off within kNear; an opponent
// on another level it closes in on, to between kNearLevel and kFarLevel.
constexpr float kFar = 45.0f, kNear = 18.0f, kFarLevel = 14.0f, kNearLevel = 6.0f;
constexpr float kChest = 2.5f;  // above the feet (pilot +0x70), where it aims
constexpr float kDegrees = 180.0f / 3.14159265f;
constexpr float kFireRange = 90.0f, kLockRange = 80.0f;  // the blaster locks within 80 (free-aim.md)
constexpr int kHistory = 128;                 // updates of opponent positions kept

struct Vec {
    float x = 0, y = 0, z = 0;
};

struct Bot {
    bool started = false;
    uint32_t frame = 0;  // the last update it decided at
    uint32_t rng = 1;
    Vec seen[4][kHistory];
    bool seen_ok[4][kHistory] = {};
    PadState out;
    int fire_hold = 0, fire_wait = 0;
    int jump_hold = 0;
    int dodge_hold = 0, dodge_wait = 0, dodge_dir = 1;
    int strafe_wait = 0, strafe_dir = 1;
    int unstick = 0, unstick_dir = 1;
    int progress_wait = 0, detour = 0, detour_dir = 1, fails = 0;
    float progress_from = 0.0f;
    Vec still_from;
    int still = 0;
    float wander = 0.0f, wander_speed = 1.0f;
    int jump_wait = 0;
    int blind = 0;  // updates aimed at the opponent in lock range without a lock
    int aim_hold = 0;
    int pitch_sign = 1, pitch_wrong = 0;  // +1: pushing up raises the pitch value (aims lower)
    float last_lift = 0.0f, last_pitch = 0.0f;
    int join_wait = 0;
    int log_wait = 0;
};
Bot g_bots[4];

float rnd(Bot& b) {  // 0 to 1, a fixed sequence per port
    b.rng = b.rng * 1664525u + 1013904223u;
    return (float)(b.rng >> 8) / 16777216.0f;
}

uint8_t axis(float v) {  // -100 to 100 pad units, as GCN_INPUT counts them
    const int n = 0x80 + (int)std::lround(std::clamp(v, -100.0f, 100.0f));
    return (uint8_t)std::clamp(n, 1, 255);
}

float wrap180(float d) {
    while (d >= 180.0f) d -= 360.0f;
    while (d < -180.0f) d += 360.0f;
    return d;
}

Vec pilot_pos(uint32_t pilot) { return {peekf(pilot + kPilotPos), peekf(pilot + kPilotPos + 4), peekf(pilot + kPilotPos + 8)}; }

// One decision, once a game update: the pad it holds until the next.
void decide(int port, Bot& b, uint32_t frame, int dt) {
    PadState p;
    p.connected = true;
    const float fps = frame_rate::target() ? (float)frame_rate::target() : 60.0f;
    auto updates = [&](float s) { return std::max(1, (int)std::lround(s * fps)); };
    const Skill& k = kSkills[std::clamp(s_skill.get(), 0, 2)];

    b.fire_hold = std::max(0, b.fire_hold - dt);
    b.fire_wait = std::max(0, b.fire_wait - dt);
    b.jump_hold = std::max(0, b.jump_hold - dt);
    b.dodge_hold = std::max(0, b.dodge_hold - dt);
    b.dodge_wait = std::max(0, b.dodge_wait - dt);
    b.strafe_wait = std::max(0, b.strafe_wait - dt);
    b.unstick = std::max(0, b.unstick - dt);
    b.progress_wait = std::max(0, b.progress_wait - dt);
    b.detour = std::max(0, b.detour - dt);
    b.jump_wait = std::max(0, b.jump_wait - dt);
    b.aim_hold = std::max(0, b.aim_hold - dt);
    b.join_wait = std::max(0, b.join_wait - dt);
    b.log_wait = std::max(0, b.log_wait - dt);

    const Mode mode = game_mode::of_player(port);
    if (mode != Mode::OnFoot) {
        // Select Player: A now and then confirms the profile, the character and the handicap.
        if (mode == Mode::None && g_menu.select_player) {
            if (b.join_wait == 0) b.join_wait = updates(0.8f);
            if (b.join_wait > updates(0.8f) - updates(0.08f)) p.buttons |= PAD_A;
        } else {
            b.join_wait = 0;
        }
        for (auto& ok : b.seen_ok)
            for (bool& o : ok) o = false;
        b.out = p;
        return;
    }

    const uint32_t me = peek(kPlayers + kPlayerStride * port);
    const Vec pos = pilot_pos(me);
    const float yaw = (float)(int16_t)(peek(me + kPilotAngles) & 0xFFFF) * (360.0f / 65536.0f);

    // The opponents: every other player with a pilot. What it acts on is `react` old.
    const int delay = std::min(kHistory - 1, updates(k.react));
    const int slot = (int)(frame % kHistory), old = (int)((frame + kHistory - delay) % kHistory);
    int target = -1;
    float best = 1e30f;
    Vec aim;
    for (int i = 0; i < 4; i++) {
        b.seen_ok[i][slot] = false;
        if (i == port || game_mode::of_player(i) == Mode::None) continue;
        b.seen[i][slot] = pilot_pos(peek(kPlayers + kPlayerStride * i));
        b.seen_ok[i][slot] = true;
        const Vec& t = b.seen_ok[i][old] ? b.seen[i][old] : b.seen[i][slot];
        const float d = std::hypot(t.x - pos.x, t.z - pos.z);
        if (d < best) best = d, target = i, aim = t;
    }

    float turn = 0.0f, forward = 0.0f, side = 0.0f;
    bool fire = false;
    float err = 0.0f, pitch_err = 0.0f;
    if (target >= 0) {
        // The aim wanders about the opponent, up to the skill's error.
        b.wander += 0.05f * b.wander_speed * (float)dt * (60.0f / fps);
        if (rnd(b) < 0.01f) b.wander_speed = 0.5f + rnd(b);
        const float bearing = std::atan2(aim.x - pos.x, aim.z - pos.z) * kDegrees;
        err = wrap180(bearing + k.aim_error * std::sin(b.wander) - yaw);
        // The aim pitch: positive aims down. Aimed at the chest, kChest above the feet.
        const float pitch = (float)(int16_t)(peek(me + kPilotAimPitch) >> 16) * (360.0f / 65536.0f);
        pitch_err = -std::atan2(aim.y + kChest - (pos.y + kChest), std::max(best, 1.0f)) * kDegrees +
                    0.5f * k.aim_error * std::cos(b.wander * 0.7f) - pitch;

        // The range it keeps: a middle range on its own level; an opponent on another level is
        // closed in on, so that it can aim at it and jump up to it.
        // So is one it aims at in lock range but cannot lock on for a while: out of sight.
        const uint32_t lock = peek(kLocks + kLockStride * port);
        if (lock != 0 && lock != 0xFFFFFFFFu) b.blind = 0;
        else if (best < kLockRange && std::fabs(err) < 15.0f) b.blind += dt;
        const bool level = std::fabs(aim.y - pos.y) < 4.0f && b.blind < updates(1.5f);
        const float far = level ? kFar : kFarLevel, near = level ? kNear : kNearLevel;
        const bool approach = best > far;
        // No closer after a while of walking at it: something is in the way. Walk at an angle to
        // it, to one side, for longer each time it fails (2.5, 5, then 10 s, to get round a long
        // wall), then try the other side.
        if (best < far + 8.0f) b.progress_wait = 0, b.fails = 0, b.progress_from = 0.0f;
        else if (b.progress_wait == 0) {
            if (b.progress_from > 0.0f && best > b.progress_from - 4.0f) {
                if (++b.fails > 3) b.fails = 1, b.detour_dir = -b.detour_dir;
                b.detour = updates(2.5f * (float)(1 << (b.fails - 1)));
            } else if (b.progress_from > 0.0f) {
                b.fails = 0;
            }
            b.progress_from = best;
            b.progress_wait = updates(1.5f) + b.detour;
        }
        const float steer = b.detour && approach ? wrap180(err + 75.0f * (float)b.detour_dir) : err;
        // Turning right lowers the yaw; the stick turns at a rate, so push in proportion.
        if (std::fabs(steer) > 1.5f) turn = (steer > 0 ? -1.0f : 1.0f) * std::min(80.0f, 12.0f + std::fabs(steer) * k.turn_gain);
        // Turns in place first, so that it walks the straight line to the opponent.
        if (approach) forward = std::fabs(steer) < 30.0f ? 80.0f : std::fabs(steer) < 60.0f ? 30.0f : 0.0f;
        else if (best < near) forward = -60.0f;
        else {
            // In range: keep moving to the side, changing side now and then.
            if (b.strafe_wait == 0) {
                b.strafe_wait = updates(1.0f + 2.0f * rnd(b));
                b.strafe_dir = rnd(b) < 0.5f ? -1 : 1;
            }
            side = 70.0f * (float)b.strafe_dir;
        }
        // Above it and near: jump now and then, to get up to it.
        if (aim.y - pos.y > 3.0f && best < kFarLevel + 6.0f && b.jump_wait == 0) {
            b.jump_hold = updates(0.2f);
            b.jump_wait = updates(1.5f + rnd(b));
        }
        fire = best < kFireRange && std::fabs(err) < k.fire_cone && std::fabs(pitch_err) < 1.5f * k.fire_cone;
    } else {
        b.wander = 0.0f;
        b.progress_from = 0.0f;
        b.blind = 0;
    }

    // Stuck: walking but not moving for half a second -> jump and turn away for a while.
    const bool walking = std::fabs(forward) > 40.0f && b.dodge_hold == 0 && b.aim_hold == 0;
    if (walking && std::hypot(pos.x - b.still_from.x, pos.z - b.still_from.z) < 1.0f) {
        b.still += dt;
        if (b.still > updates(0.5f)) {
            b.jump_hold = updates(0.15f);
            b.unstick = updates(0.6f);
            b.unstick_dir = rnd(b) < 0.5f ? -1 : 1;
            b.still = 0;
        }
    } else {
        b.still = 0;
        b.still_from = pos;
    }
    if (b.unstick) {
        turn = 60.0f * (float)b.unstick_dir;
        forward = 80.0f;
        fire = false;
    }

    if (fire && b.fire_wait == 0 && b.fire_hold == 0) {
        b.fire_hold = updates(0.07f);
        b.fire_wait = updates(k.fire_gap * (0.7f + 0.6f * rnd(b)));
    }

    // Pitch: the stick that pitches pushes in proportion to the error. Which way up is depends
    // on the profile's Invert Y (YES for the Guest: up aims down), so the bot learns it from how
    // the pitch answered its last push.
    float lift = 0.0f;
    if (target >= 0 && std::fabs(pitch_err) > 2.0f && b.unstick == 0) {
        lift = (float)b.pitch_sign * (pitch_err > 0 ? 1.0f : -1.0f) * std::min(70.0f, 15.0f + std::fabs(pitch_err) * 3.0f);
    }
    {
        const float pitch_now = (float)(int16_t)(peek(me + kPilotAimPitch) >> 16);
        if (std::fabs(b.last_lift) > 25.0f) {
            const float moved = (pitch_now - b.last_pitch) * (b.last_lift > 0 ? 1.0f : -1.0f) * (float)b.pitch_sign;
            // A push meant to raise the pitch value lowered it, again and again: the other way.
            if (moved < -60.0f) {
                if (++b.pitch_wrong >= 3) b.pitch_sign = -b.pitch_sign, b.pitch_wrong = 0;
            } else if (moved > 60.0f) {
                b.pitch_wrong = 0;
            }
        }
        b.last_pitch = pitch_now;
    }

    switch (game_mode::controls_of(port)) {
    case Controls::DualStick:  // the stick walks and strafes, the C-stick turns and pitches, R shoots
        p.stick_x = axis(side);
        p.stick_y = axis(forward);
        p.cstick_x = axis(turn);
        p.cstick_y = axis(lift);
        if (b.fire_hold) p.buttons |= PAD_R, p.trig_r = 255;
        break;
    case Controls::RButtonRun:  // the stick turns and pitches, R runs forward, A shoots
        p.stick_x = axis(turn);
        p.stick_y = axis(lift);
        if (forward > 40.0f) p.buttons |= PAD_R, p.trig_r = 255;
        if (b.fire_hold) p.buttons |= PAD_A;
        break;
    default:  // Single Stick, the Guest's: the stick turns and walks, R + the stick aims, L + the stick rolls, A shoots
        // In range with the pitch off: hold R a moment and aim with the stick (it stops walking).
        if (target >= 0 && b.aim_hold == 0 && b.unstick == 0 && forward <= 40.0f && std::fabs(pitch_err) > 4.0f &&
            std::fabs(err) < 30.0f)
            b.aim_hold = updates(0.35f);
        if (b.aim_hold) {
            p.buttons |= PAD_R;
            p.trig_r = 255;
            p.stick_x = axis(turn);
            p.stick_y = axis(lift);
            b.last_lift = lift;
        } else {
            b.last_lift = 0.0f;
            if (side != 0.0f && b.dodge_wait == 0 && b.unstick == 0) {
                b.dodge_hold = updates(0.25f);
                b.dodge_wait = updates(1.5f + 2.0f * rnd(b));
                b.dodge_dir = b.strafe_dir;
            }
            if (b.dodge_hold) {
                p.buttons |= PAD_L;
                p.trig_l = 255;
                p.stick_x = axis(90.0f * (float)b.dodge_dir);
            } else {
                p.stick_x = axis(turn);
                p.stick_y = axis(forward);
            }
        }
        if (b.fire_hold) p.buttons |= PAD_A;
        break;
    }
    if (game_mode::controls_of(port) != Controls::SingleStick && game_mode::controls_of(port) != Controls::Unknown)
        b.last_lift = lift;
    if (b.jump_hold) p.buttons |= PAD_Y;

    if (g_log && b.log_wait == 0) {
        b.log_wait = updates(0.5f);
        fprintf(stderr,
                "[bots] frame %u port %d pos %.1f %.1f %.1f yaw %.0f target %d at %.1f %.1f %.1f dist %.1f err %.1f "
                "pitch %.1f lock %08X pad %04X %02X %02X\n",
                frame, port + 1, pos.x, pos.y, pos.z, yaw, target + 1, aim.x, aim.y, aim.z, target >= 0 ? best : 0.0f, err,
                pitch_err, peek(kLocks + kLockStride * port), p.buttons, p.stick_x, p.stick_y);
    }
    b.out = p;
}

int g_assigned;  // bots given a port in this update

void filter(int port, PadState& p) {
    if (port < 0 || port > 3) return;
    const int want = s_count.get();
    if (port == 0) {
        g_assigned = 0;
        if (want > 0 && !netplay::wanted()) {
            g_menu = versus_menu();
            if (g_menu.present) g_versus = true;
            else if (game_mode::front_end() != game_mode::FrontEnd::Other) g_versus = false;
        } else {
            // Not watched now, so forget it: bots turned on again later (in the story, say)
            // wait for the versus menus.
            g_versus = false;
        }
    }
    if (port == 0 || p.connected || g_assigned >= want || !g_versus || netplay::wanted()) {
        if (port > 0) g_bots[port].started = false;
        return;
    }
    g_assigned++;
    Bot& b = g_bots[port];
    const uint32_t frame = gx::g_frames_submitted.load();
    if (!b.started) {
        b = Bot();
        b.started = true;
        b.rng = 0x9E3779B9u * (uint32_t)(port + 1);
        b.frame = frame;
        b.out.connected = true;
        if (g_log) fprintf(stderr, "[bots] frame %u port %d: bot (%s)\n", frame, port + 1, s_skill.get() == 0 ? "easy" : s_skill.get() == 2 ? "hard" : "normal");
    }
    if (frame != b.frame) {
        decide(port, b, frame, (int)std::min<uint32_t>(frame - b.frame, 8));
        b.frame = frame;
    }
    p = b.out;
}

const bool g_added = (input_ports::add_filter(filter), true);

}  // namespace
