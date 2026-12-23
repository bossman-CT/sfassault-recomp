// Where a versus bot can walk (issue #155): a map that the game's own collision rays build at
// run time, and a path on it. See bot_nav.cpp and docs/dev/versus-bots.md.
//
// The bot (versus_bots.cpp, the main thread) says each update where it wants to go. The map
// work runs on the guest thread, in the bot's pilot's update, where the game's ray function can
// be called. It answers with the next point to walk to.
#pragma once

#include <cstdint>

namespace bot_nav {

struct Vec3 {
    float x = 0, y = 0, z = 0;
};
constexpr int kFeelers = 6;

// What a bot asks for, set each update.
struct Request {
    uint32_t pilot = 0;  // the bot's pilot; 0: nothing to do
    bool has_goal = false;
    Vec3 goal;           // a point to walk to: an opponent's or an item's position
    bool has_look = false;
    Vec3 look;           // a point to test the line of sight to (an opponent's chest)
    uint32_t vehicle = 0;  // the vehicle that the pilot rides: the way and the rays start there (issue #275)
    float height = 0.0f;   // in a vehicle: its position is this far above the floor
    bool wide = false;     // a way for a vehicle on the ground: no jumps, and room at the sides
    int feelers = 0;       // rays from the vehicle: a unit direction and a length each
    Vec3 feel[kFeelers];
    float feel_len[kFeelers] = {};
};

// The answer, from the bot's last pilot update.
struct Route {
    uint32_t serial = 0;  // counts answers; 0: none yet
    bool found = false;   // a path to the goal; false: a path toward it only, or none
    bool near = false;    // the bot stands in or next to the goal's cell
    bool walk = false;    // `next` is valid
    Vec3 next;            // where to walk now
    bool jump = false;    // the step to `next` needs a jump
    bool drop = false;    // the step to `next` drops off a ledge
    float left = 0.0f;    // path length to the goal (or to the end of the partial path)
    bool sight = false;   // the ray to `look` reaches it
    float feel[kFeelers] = {};  // how far each feeler gets: its length when it hits nothing
    int cells = 0;        // cells in the map, for the log
    int rays = 0;         // rays cast in the last update
};

void request(int port, const Request& r);
Route route(int port);
// The bot could not make the step it was given (no progress for a while): try another way.
void failed(int port);
// A new match (or none): forget the map.
void reset();

}  // namespace bot_nav
