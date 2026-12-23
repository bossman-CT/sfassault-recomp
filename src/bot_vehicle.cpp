// See bot_vehicle.h. The rules for getting in are the game's own (fn_8003ACC4, which looks for the vehicle to offer a
// pilot on foot, and fn_80082DA0, which offers it and takes the Z press):
//
// - The byte at 0x802A2CB4 is 0 in a match without vehicles. The match's setup sets it.
// - The word at 0x802A2CE8 is the task that owns the vehicles: how many is the u16 at +8, the first is at +0x18.
//   The next is the next task in the tree at the same depth (the byte at +0xD; a deeper task belongs to the one before).
// - A vehicle can be taken when bit 0x10 of its byte +5 is set, nobody rides it (byte +0xE6 is 4 or more: the rider's
//   number is below 4), its health (u16 +0xEA) is not 0, and the bytes +0xF8 and +0xF9 are 0.
// - The game offers it within 10 units of the pilot (the height counts double), with nothing between their
//   centres (+0x80), and only while it is in the view of the player's camera. So the bot must face it.
//
// The driver is a synthetic player, as the bot on foot: it presses the vehicle's own buttons and reads what it needs
// from guest memory. What it knows of the vehicles was measured (docs/dev/versus-bots.md, "Vehicles").
#include "bot_vehicle.h"
#include "hw/pad.h"
#include "mmu.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace bot_vehicle {
namespace {

constexpr float kDegrees = 180.0f / 3.14159265f;
constexpr uint32_t kAllowed = 0x802A2CB4, kOwner = 0x802A2CE8, kRide = 0x100, kCentre = 0x80;

uint32_t peek(uint32_t a) {
    uint32_t v = 0;
    return vm_peek32(a, &v) ? v : 0;
}
int byte(uint32_t a) { return (int)(peek(a & ~3u) >> (24 - 8 * (a & 3)) & 0xFF); }
float peekf(uint32_t a) {
    const uint32_t v = peek(a);
    float f;
    memcpy(&f, &v, 4);
    return std::isfinite(f) ? f : 0.0f;
}
float angle(uint32_t a) { return (float)(int16_t)(peek(a & ~3u) & 0xFFFF) * (360.0f / 65536.0f); }  // the s16 at the low half
bool object(uint32_t a) { return a >= 0x80000000u && a < 0x81800000u && (a & 3) == 0; }

Vehicle read(uint32_t o) {
    Vehicle v;
    v.obj = o;
    v.kind = byte(o + 4);
    v.x = peekf(o + kCentre), v.y = peekf(o + kCentre + 4), v.z = peekf(o + kCentre + 8);
    v.health = (int)(int16_t)(peek(o + 0xE8) & 0xFFFF), v.full = (int)(int16_t)(peek(o + 0xEC) >> 16);
    v.yaw = angle(o + 0x96), v.climb = -angle(o + 0x92);
    if (v.kind == kLandmaster) v.turret = (float)(int32_t)peek(o + 0x2E4) * (360.0f / 65536.0f);
    return v;
}

}  // namespace

bool allowed() { return byte(kAllowed) != 0; }

int free_ones(Vehicle* out, int max) {
    if (!allowed()) return 0;
    const uint32_t owner = peek(kOwner);
    if (!object(owner)) return 0;
    const int count = (int)(peek(owner + 8) >> 16);
    int n = 0;
    uint32_t o = peek(owner + 0x18);
    for (int i = 0; i < count && i < 32 && object(o) && n < max; i++) {
        const int kind = byte(o + 4);
        if ((byte(o + 5) & 0x10) && byte(o + 0xE6) >= 4 && (peek(o + 0xE8) & 0xFFFF) != 0 && byte(o + 0xF8) == 0 && byte(o + 0xF9) == 0 &&
            (kind == kArwing || kind == kLandmaster))
            out[n++] = read(o);
        const int depth = byte(o + 0xD);
        o = peek(o + 0x18);
        for (int k = 0; k < 64 && object(o) && byte(o + 0xD) > depth; k++) o = peek(o + 0x18);
    }
    return n;
}

Vehicle ride(uint32_t pilot) {
    const uint32_t o = object(pilot) ? peek(pilot + kRide) : 0;
    return object(o) ? read(o) : Vehicle();
}

namespace {

float wrap180(float d) {
    while (d >= 180.0f) d -= 360.0f;
    while (d < -180.0f) d += 360.0f;
    return d;
}
int updates(const View& v, float s) { return std::max(1, (int)std::lround(s * v.fps)); }
void down(int& t, int dt) { t = std::max(0, t - dt); }

// The feelers of the Arwing, about its heading: ahead, ahead to each side, ahead and up, ahead and down, straight down.
enum Feeler { kAhead, kLeft, kRight, kUp, kLow, kDown };
struct Ray {
    float turn, climb, len;  // degrees left of the heading, degrees above level, units
};
constexpr Ray kRays[bot_nav::kFeelers] = {{0, 0, 60}, {35, 0, 50}, {-35, 0, 50}, {0, 35, 50}, {0, -25, 60}, {0, -90, 80}};

// The Arwing flies at 43 units a second (82 with the boost) and does not stop. The stick to a side turns it at up to 90
// degrees a second, so its circle is about 27 units wide each way: it cannot turn to a target inside that. The stick up
// or down points the nose up to 44 degrees up or down, in proportion.
// On its way to a target it flies above the roofs, and it dives at one that it sees.
constexpr float kNoseMost = 44.0f, kCruise = 36.0f, kLowest = 8.0f, kDive = 125.0f;
Press fly(Driver& d, const View& v) {
    Press p;
    p.doing = "level";
    const float* feel = v.route.feel;
    const bool felt = v.route.serial != 0;
    const float ground = felt ? feel[kDown] : 20.0f;  // the height above what is under it
    float want_turn = 0.0f, want_climb = std::clamp((14.0f - ground) * 2.0f, 0.0f, 30.0f);
    down(d.away, v.dt), down(d.side_hold, v.dt);
    bool aimed = false;
    if (v.has_target) {
        const float dx = v.x - v.me.x, dy = v.y - v.me.y, dz = v.z - v.me.z;
        const float flat = std::hypot(dx, dz), far = std::sqrt(flat * flat + dy * dy);
        const float err = wrap180(std::atan2(dx, dz) * kDegrees - v.me.yaw), up = std::atan2(dy, flat) * kDegrees;
        // Above the target, and clear of what is under it.
        want_climb = std::clamp(std::max(kCruise + dy, 14.0f - ground) * 1.5f, -20.0f, 30.0f);
        // Past the target, or too close to turn to it: straight on a while, then back.
        if (d.away == 0 && ((flat < 60.0f && std::fabs(err) > 60.0f) || (flat < 18.0f && !v.flies))) d.away = updates(v, 2.4f);
        if (flat > 105.0f) d.away = 0;
        if (d.away > 0) {
            p.doing = "away";
        } else {
            p.doing = "attack";
            want_turn = err;
            // It points the nose at the target once that is about ahead.
            if (std::fabs(err) < 35.0f && v.sight && flat < kDive) want_climb = up;
            else if (v.flies && flat < kDive) want_climb = std::max(up, 14.0f - ground);
            // Its shots hit a little beside where the nose points too (measured: about half of them, up to 3 units off).
            const float off = v.me.climb - up, unit = kDegrees / std::max(far, 1.0f);  // degrees a unit at the target
            aimed = v.sight && far < v.range && std::fabs(err) < (v.half + 1.4f) * unit && off > -1.5f * unit && off < 4.5f * unit;
        }
        if (flat > 170.0f && std::fabs(err) < 15.0f && (!felt || feel[kAhead] >= kRays[kAhead].len)) p.buttons |= PAD_Y;
    }
    // Not into the ground, nor into a wall: round it to the side with more room, and up when there is more room there.
    if (felt) {
        if (ground < kLowest) want_climb = std::max(want_climb, 25.0f);
        else if (feel[kLow] < 26.0f && v.me.climb < -5.0f && ground < 14.0f) want_climb = std::max(want_climb, 5.0f);
        // Half a second ahead, or beside it on the side that it turns to.
        const float beside = want_turn > 20.0f ? feel[kLeft] : want_turn < -20.0f ? feel[kRight] : 50.0f;
        const bool dive = aimed || (want_climb < -8.0f && v.sight);  // the wall ahead is behind the target
        if (feel[kAhead] < (dive ? 22.0f : 38.0f) || beside < 18.0f) {
            // To the target's side when there is room.
            if (d.side_hold == 0)
                d.side = want_turn > 0.0f && feel[kLeft] > 32.0f ? -1 : want_turn < 0.0f && feel[kRight] > 32.0f ? 1 : feel[kLeft] > feel[kRight] ? -1 : 1;
            d.side_hold = updates(v, 0.3f);
        }
        if (d.side_hold > 0) {
            p.doing = "round";
            want_turn = d.side < 0 ? 90.0f : -90.0f;
            want_climb = std::max(want_climb, feel[kUp] > feel[kAhead] + 5.0f ? 35.0f : 10.0f);
        }
    }
    // Turning left (the stick to the left) raises the heading. The ship goes on turning a moment, so it steers by where
    // it will point then.
    const float follow = p.doing[0] == 'a' && d.away == 0 && std::fabs(want_turn) < 40.0f ? d.to_rate : 0.0f;
    p.stick_x = std::clamp(-7.0f * (want_turn - 0.1f * (d.rate - follow)) - 1.1f * follow, -100.0f, 100.0f);
    const float push = std::clamp(1.85f * want_climb + 5.0f * (want_climb - v.me.climb), -100.0f, 100.0f);
    p.stick_y = push * (float)d.up_sign;
    // Which way up is, from how the nose answers a hard push.
    const float ends = kNoseMost * d.last_push / 100.0f - d.last_climb;  // how far the nose has to go for that push
    if (std::fabs(d.last_push) > 50.0f && ends * d.last_push > 0.0f && std::fabs(ends) > 15.0f) {
        const float moved = (v.me.climb - d.last_climb) * (d.last_push > 0 ? 1.0f : -1.0f);
        if (moved < -0.3f) {
            if (++d.up_wrong >= 6) d.up_sign = -d.up_sign, d.up_wrong = 0;
        } else if (moved > 0.3f) {
            d.up_wrong = 0;
        }
    }
    d.last_push = push, d.last_climb = v.me.climb;
    p.shot = aimed;
    return p;
}

// The Landmaster on Single Stick (the Guest's): the stick turns the hull (80 degrees a second) and drives it (22 units a
// second), R + the stick up or down pitches the turret and does not drive, A shoots, Z gets out. The hull goes on turning
// for about 0.3 s after the stick lets go, so the driver steers by where it will point then.
constexpr float kHullLag = 0.3f;
constexpr float kRest = -0.8f;  // degrees: the turret without R
Press roll(Driver& d, const View& v) {
    Press p;
    p.doing = "path";
    down(d.check, v.dt), down(d.back, v.dt), down(d.drive_on, v.dt);
    // A dozen shots without effect: something is in the way that the ray does not see. Closer, by the way on the map.
    if (v.health != d.their_health) d.their_health = v.health, d.wasted = 0;
    if (d.wasted >= 12) d.wasted = 0, d.drive_on = updates(v, 4.0f);
    if (!v.sight) d.aims = false;
    float steer = 0.0f, forward = 0.0f, flat = 1e9f, err = 0.0f;
    if (v.has_target) {
        flat = std::hypot(v.x - v.me.x, v.z - v.me.z);
        err = wrap180(std::atan2(v.x - v.me.x, v.z - v.me.z) * kDegrees - v.me.yaw);
    }
    const float up = std::atan2(v.y - v.me.y, std::max(1.0f, flat)) * kDegrees;
    if (v.has_target && v.sight && flat < 0.8f * v.range && (d.drive_on == 0 || flat < 14.0f)) {
        p.doing = "fight";
        steer = err;
        forward = flat > 30.0f ? 100.0f : flat < 14.0f ? -60.0f : 0.0f;
        if (std::fabs(steer) > 45.0f) forward = 0.0f;
        // The shell goes straight, with no help from the game: it hits only with the turret on the body.
        const float body = std::max(0.7f, std::atan2(0.8f * v.half, std::max(flat, 1.0f)) * kDegrees);
        const float off = up - v.me.turret;
        p.shot = std::fabs(err) < body && std::fabs(off) < body;
        // The target is above or below the turret's rest: R and the stick, and R held to keep it there.
        d.aims = std::fabs(err) < 40.0f && flat < 60.0f && up > -14.0f && up < 44.0f && std::fabs(up - kRest) > (d.aims ? 0.4f : 0.7f) * body;
        if (d.aims) {
            p.buttons |= PAD_R;
            p.doing = "aim";
            const float lift = std::fabs(off) < 0.35f * body ? 0.0f : (off > 0 ? 1.0f : -1.0f) * std::min(100.0f, 22.0f + 6.0f * std::fabs(off));
            forward = lift * (float)d.pitch_sign;
            const float moved = (v.me.turret - d.last_pitch) * d.last_lift;
            if (moved < 0.0f && std::fabs(d.last_lift) > 40.0f && ++d.pitch_wrong >= updates(v, 0.15f)) d.pitch_sign = -d.pitch_sign, d.pitch_wrong = 0;
            if (moved > 0.0f) d.pitch_wrong = 0;
            d.last_lift = lift;
        } else {
            d.last_lift = 0.0f;
        }
        d.last_pitch = v.me.turret;
    } else if (v.route.serial && v.route.walk) {
        const float dx = v.route.next.x - v.me.x, dz = v.route.next.z - v.me.z;
        steer = std::hypot(dx, dz) > 0.5f ? wrap180(std::atan2(dx, dz) * kDegrees - v.me.yaw) : 0.0f;
        forward = std::fabs(steer) < 35.0f ? 100.0f : std::fabs(steer) < 70.0f ? 30.0f : 0.0f;
    }
    if (p.buttons & PAD_R) d.check = std::max(d.check, updates(v, 0.5f));  // it does not drive now
    // No way on: back a moment, with a turn, and let the map try another way.
    if (d.check == 0) {
        const float moved = std::hypot(v.me.x - d.from_x, v.me.z - d.from_z);
        if (d.time > updates(v, 2.0f) && forward > 60.0f && d.back == 0 && moved < 2.0f) {
            d.back = updates(v, 0.9f), d.back_dir = v.chance < 0.5f ? -1 : 1, d.stuck++;
        } else if (moved > 12.0f) {
            d.stuck = 0;
        }
        d.from_x = v.me.x, d.from_z = v.me.z, d.check = updates(v, 1.5f);
    }
    if (d.back > 0) p.doing = "back", forward = -100.0f, steer = 40.0f * (float)d.back_dir, p.shot = false;
    const float follow = v.sight && d.back == 0 && std::fabs(steer) < 45.0f && p.doing[0] != 'p' ? d.to_rate : 0.0f;
    p.stick_x = std::clamp(-4.0f * (steer - kHullLag * (d.rate - follow)) - 1.25f * follow, -100.0f, 100.0f);
    p.stick_y = forward;
    return p;
}

}  // namespace

Press drive(Driver& d, const View& v) {
    if (d.obj != v.me.obj) d = Driver(), d.obj = v.me.obj;
    d.time += v.dt;
    down(d.fire_hold, v.dt), down(d.fire_wait, v.dt);
    if (d.time > v.dt) d.rate += 0.3f * (wrap180(v.me.yaw - d.last_yaw) * v.fps / (float)v.dt - d.rate);
    d.last_yaw = v.me.yaw;
    // How fast the direction to the target turns, to stay on one that crosses the view.
    if (v.has_target) {
        const float to = std::atan2(v.x - v.me.x, v.z - v.me.z) * kDegrees, moved = wrap180(to - d.last_to);
        const float now = std::fabs(moved) < 5.0f * (float)v.dt ? std::clamp(moved * v.fps / (float)v.dt, -90.0f, 90.0f) : 0.0f;
        d.to_rate += 0.15f * (now - d.to_rate);
        d.last_to = to;
    } else {
        d.to_rate = 0.0f;
    }
    Press p = v.me.kind == kArwing ? fly(d, v) : roll(d, v);
    const bool wants = p.shot;
    p.shot = false;
    if (wants && d.fire_wait == 0 && d.fire_hold == 0) {
        p.shot = true;
        d.wasted++;
        d.fire_hold = updates(v, 0.07f);
        d.fire_wait = updates(v, v.fire_gap * (0.7f + 0.6f * v.chance));
    }
    if (d.fire_hold) p.buttons |= PAD_A;
    return p;
}

void ask(const Vehicle& me, bot_nav::Request& r) {
    r.vehicle = me.obj;
    r.wide = me.kind == kLandmaster;
    r.height = 1.0f;
    if (me.kind != kArwing) return;
    r.feelers = bot_nav::kFeelers;
    for (int i = 0; i < bot_nav::kFeelers; i++) {
        const float turn = (me.yaw + kRays[i].turn) / kDegrees, up = kRays[i].climb / kDegrees;
        r.feel[i] = {std::sin(turn) * std::cos(up), std::sin(up), std::cos(turn) * std::cos(up)};
        r.feel_len[i] = kRays[i].len;
    }
}

}  // namespace bot_vehicle
