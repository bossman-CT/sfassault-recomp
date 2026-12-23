// The vehicles for the versus bots (issue #275): which are free, and how a bot drives one. See bot_vehicle.cpp
// and docs/dev/versus-bots.md, "Vehicles".
#pragma once

#include "bot_nav.h"

#include <cstdint>

namespace bot_vehicle {

constexpr int kArwing = 6, kLandmaster = 7;  // the kind: the top byte at +4 of the object

struct Vehicle {
    uint32_t obj = 0;
    int kind = 0;
    float x = 0, y = 0, z = 0;        // its centre
    float yaw = 0, climb = 0;         // degrees: the heading, as a pilot's, and the nose above level
    float turret = 0;                 // degrees: the Landmaster's turret above level
    int health = 0, full = 0;
};

// Whether the match has vehicles to get into at all.
bool allowed();
// The vehicles that nobody rides and that a pilot can get into. Returns how many.
int free_ones(Vehicle* out, int max);
// The vehicle that `pilot` rides; obj 0 on foot.
Vehicle ride(uint32_t pilot);

// What a bot's driver sees at an update.
struct View {
    Vehicle me;
    bool has_target = false, sight = false;  // sight: nothing between it and the target
    float x = 0, y = 0, z = 0;               // where to aim: the target with the lead, and the skill's error
    float half = 1.2f;                       // half of the target's width
    int health = 0;                          // the target's, or its vehicle's
    bool flies = false;                      // the target is in the air
    float fire_gap = 0.2f;                   // s between shots
    float range = 100.0f;                    // units: how far it shoots
    float chance = 0.5f;                     // 0 to 1, a new throw each update
    float fps = 60.0f;
    int dt = 1;                              // updates since the last
    bot_nav::Route route;
};

// What it presses, in stick units (-100 to 100).
struct Press {
    float stick_x = 0, stick_y = 0;
    uint16_t buttons = 0;
    bool shot = false;    // a new press of fire
    const char* doing = "";  // for the log
};

// What a driver keeps from update to update.
struct Driver {
    uint32_t obj = 0;  // the vehicle that it is for
    int time = 0;      // updates in it
    int fire_hold = 0, fire_wait = 0;
    float last_yaw = 0, rate = 0;      // how fast it turns, in degrees a second
    float last_to = 0, to_rate = 0;    // and the direction to its target
    // Arwing
    int away = 0;                      // flies on for a while before it turns back
    int up_sign = -1, up_wrong = 0;    // +1: the stick up climbs. -1 with Invert Y on, as the Guest
    float last_push = 0, last_climb = 0;
    int side = 0, side_hold = 0;       // round an obstacle: -1 left, 1 right
    // Landmaster
    int pitch_sign = -1, pitch_wrong = 0;  // +1: the stick up raises the turret. -1 with Invert Y on
    bool aims = false;                    // holds R
    float last_pitch = 0, last_lift = 0;
    float from_x = 0, from_z = 0;      // where it was at the last check
    int check = 0, back = 0, back_dir = 1, stuck = 0;
    int wasted = 0, their_health = 0;  // shots since its target last lost health
    int drive_on = 0;                  // goes on along the way, though it sees the target
};

Press drive(Driver& d, const View& v);
// The rays that the driver needs from the map's thread, and how the map plans for it.
void ask(const Vehicle& me, bot_nav::Request& r);

}  // namespace bot_vehicle
