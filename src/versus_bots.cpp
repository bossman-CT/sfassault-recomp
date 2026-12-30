// Versus sparring bots (issues #153 and #155): Game > Versus > Versus bots and Bot skill.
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
// - CPU players on Select Player (issue #159). N is the versus session's own count: the
//   setting gives it when the versus menus open, and on Select Player player 1's R adds a CPU
//   to the next empty panel and L removes the last one. The game does nothing with Z, L or R
//   there. The presses are read from the pad the guest read (pad_polled), which the input log
//   records, so a replay counts the same. The count lasts until the title or the main menu.
//   The port draws a "CPU" tag over each CPU's panel and a hint on the next empty one
//   (menu::labels).
// - Joining. The versus menus are one task of m2.rel (module 6, update at 0x6918 into the
//   module's code). Like the title's task (game_mode.cpp) it keeps the screen it shows in the
//   byte at +0x50 and a 1 at +0x88 while that screen takes input. Screen 0x07 is Select Player.
//   There the bot presses A now and then: profile (Guest), character (the port's default) and
//   handicap. Player 1 picks the rest of the menus, the stage and the number of players, and
//   presses Start.
// - On foot (game_mode::of_player). The bot picks a goal: the nearest opponent, or an item
//   when it has only the blaster or is weak (choose_goal). It walks there on a path that
//   bot_nav.cpp plans over a map of the stage, made with the game's own collision rays, and
//   jumps and drops where the path says. With the opponent in sight on its own level it fights:
//   it pitches its aim at the opponent, closes in to the skill's range, dodges to the side,
//   and shoots when its aim is close. When it does not move, or gets no closer on its path,
//   it tells bot_nav, which closes that step. It changes to a picked weapon that suits the range
//   (on Single Stick a push of the C-stick goes to the next one). Paused, or with no
//   pilot, it holds the pad neutral. It plays with the controller setting of its profile (Guest:
//   Single Stick).
// - The attack (Hard and Expert; issue #274). Before, the bots went for items in more than half of
//   a match, stood still in range, and on a path shot only when the path happened to point at
//   the opponent. Now these skills keep on after an opponent that they saw (no items meanwhile), go
//   straight at one in sight, move to and fro in range, and turn to it for a few shots on a path.
// - An opponent in a vehicle (#274) is where the vehicle is: the pilot's own position stays where the
//   pilot got in. The better skills stop and aim up at an Arwing, with the whole lead.
// - Vehicles (#275). A free vehicle that is near enough for the skill comes before the opponent and the items
//   (choose_ride). The bot walks to it, faces it and presses Z when the game offers it. bot_vehicle.cpp drives:
//   the Arwing by rays about it, the Landmaster on bot_nav's map. The bot gets out when the vehicle is nearly
//   destroyed (its pilot goes down with it) and when a Landmaster stays stuck.
// - Skill (Easy, Normal, Hard, Expert; issue #184) changes the reaction delay (how old the
//   opponent positions it acts on are) and how much of it the bot makes up for, the aim error,
//   the fire rate, the lead, how often it rolls and whether a hit or a lock on it makes it roll,
//   how much it goes for the weakest opponent and for items it does not need, the charged
//   shot, and (#205) how much it goes for player 1 when player 1 is the only person. Every
//   skill shoots only at an opponent that it sees: with a lock (the game then aims and leads
//   the shot) or with its aim on the opponent's body.
//
// The input log records the pad the filter leaves, the bot's included, so a replay plays the
// same match back whatever the settings say then. With 0 bots the filter changes nothing.
// In a netplay session there are no bots: the other side would not see them.
//
// Addresses (main.dol, USA GF7E01 revision 0) and the pilot's fields: game_mode.cpp and
// docs/dev/free-aim.md. See docs/dev/versus-bots.md.
// SFASSAULT_BOT_LOG=1 prints what each bot sees and does, twice a second.
#include "bot_nav.h"
#include "bot_vehicle.h"
#include "frame_rate.h"
#include "game_mode.h"
#include "gx/render.h"
#include "hw/pad.h"
#include "input_ports.h"
#include "menu.h"
#include "mmu.h"
#include "netplay.h"
#include "settings.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

using game_mode::Controls;
using game_mode::Mode;

auto& s_count = settings::slider("game.versus_bots", "Game/Versus", "Versus bots", 0, 0, 3)
                    .help("Computer players for versus, on empty controller ports from port 2. The original game "
                          "has none. This is the number at the start of each versus session; on Select Player, "
                          "player 1's R adds one and L removes one, until the title or the main menu. Each bot "
                          "joins Select Player by itself. Bots find their way round the stage, pick up weapons, and "
                          "get into an Arwing or a Landmaster that is free and near. Off in online play. 0 plays as "
                          "the original until you add one.");
auto& s_skill = settings::choice("game.bot_skill", "Game/Versus", "Bot skill", {"Easy", "Normal", "Hard", "Expert"}, 2)
                    .help("How well the bots aim, move and choose. Easy reacts late, misses often, shoots slowly and "
                          "seldom takes a vehicle. Hard reacts quickly, aims well, closes in, keeps after an opponent "
                          "that it saw, rolls away when hit and takes a vehicle when one is near. Expert reacts at "
                          "once, comes closer still, rolls when hit or locked on and goes for the weakest opponent. "
                          "When you are the only person in the match, Hard and Expert go for you first, also when "
                          "you are in a vehicle.");

const bool g_log = getenv("SFASSAULT_BOT_LOG") != nullptr;
// For the measures (docs/dev/versus-bots.md, "Measures"), not for play:
// - SFASSAULT_BOT_P1=1: in the match, player 1 is a bot too (the menus stay player 1's).
// - SFASSAULT_BOT_SKILLS=a,b,c,d: the skill of each port's bot (0 Easy .. 3 Expert; - or
//   nothing: the setting).
// - SFASSAULT_BOT_IGNORE_P1=1: the bots leave player 1 alone (a 3-player match of two bots,
//   with player 1 standing still).
// - SFASSAULT_BOT_STATS=1: hits, damage and deaths of each player, every 10 s and at the end.
//   SFASSAULT_BOT_STATS=quit: the same, and the run ends at the first result screen.
// - SFASSAULT_BOT_P1_PADS=<input log>: in the match, player 1 gets the pads of an input log
//   (channel 0, frame for frame): a person's play from a recording, as a target that moves.
// - SFASSAULT_TEST_RIDE=<kind>,<frame>[,<x>,<z>[,<x>,<z>]]: from that submitted frame on, this PC's player
//   walks straight to each point, then to the nearest free vehicle (6 an Arwing, 7 a Landmaster), and gets
//   in, once. Also online: it only makes the pad (tools/test_online_controls.py).
const bool g_p1_bot = getenv("SFASSAULT_BOT_P1") != nullptr;
const bool g_stats = getenv("SFASSAULT_BOT_STATS") != nullptr;
const bool g_ignore_p1 = getenv("SFASSAULT_BOT_IGNORE_P1") != nullptr;
int g_skill_of[4] = {-1, -1, -1, -1};
const bool g_skills_read = [] {
    if (const char* s = getenv("SFASSAULT_BOT_SKILLS"))
        for (int port = 0; port < 4 && *s; port++) {
            if (*s >= '0' && *s <= '9') g_skill_of[port] = *s - '0';
            while (*s && *s != ',') s++;
            if (*s == ',') s++;
        }
    return true;
}();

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
// The result screen after a battle (#212): the task of m3.rel (module 7), a different module
// from the versus menus. Its update function is at +0x1AE4 of the module's code.
constexpr uint32_t kResultsModule = 7, kResultsUpdate = 0x1AE4;
// Its phase (task +0x34) is 0x1B while the four panels show and the screen takes START; the
// phases before it are the winner's picture. The players' states (below) are words at +0x110 +
// 0x3C x player: 0xD while the player waits, 0x10 after START ("Ready for the next battle").
// When all have pressed START, the End Menu (Retry, Select Player, Select Stage, Exit) comes.
// Found by replaying a 4-player match and watching which words of the task changed.
constexpr uint32_t kResultPhase = 0x34, kResultPlayer = 0x110, kResultStride = 0x3C;
constexpr uint32_t kResultTakesInput = 0x1B, kResultWaiting = 0xD;
// The number of players chosen on Number of Players (2 to 4): the byte at 0x802995FA, in the
// versus block with the stage (versus_stage). Select Player shows a panel for each.
constexpr uint32_t kVersusPlayers = 0x802995FA;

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
    uint32_t task = 0;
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
        v.task = t;
        v.select_player = peek(t + 0x88) == 1 && (peek(t + 0x50) >> 24) == kSelectPlayer;
        break;
    }
    return v;
}
// Read once an update, at port 1's turn in the filter.
VersusMenu g_menu;

// The result screen: the task, and whether it takes input now.
struct VersusResult {
    uint32_t task = 0;
    bool takes_input = false;
};
VersusResult versus_result() {
    VersusResult v;
    uint32_t m = peek(kModules), code = 0;
    for (int n = 0; m && n < 64 && !code; n++, m = peek(m + 4))
        if (peek(m) == kResultsModule) code = peek(peek(m + 0x10) + 8) & ~1u;  // section 1
    if (!code) return v;
    uint32_t t = peek(kTasks);
    for (int n = 0; t >= 0x80000000u && t < 0x81800000u && n < 512; n++, t = peek(t + 0x18)) {
        if (peek(t + 0x20) != code + kResultsUpdate) continue;
        v.task = t;
        v.takes_input = peek(t + kResultPhase) == kResultTakesInput;
        break;
    }
    return v;
}
VersusResult g_result;
// A player's state on the result screen (see kResultPlayer), 0 with no screen.
uint32_t result_state(int port) {
    return g_result.task ? peek(g_result.task + kResultPlayer + kResultStride * (uint32_t)port) : 0;
}
// Each player's step on Select Player: the byte at +0x2DF + 0x3C x player of the menus' task.
// 1 choosing the profile, 3 the character, 8 the handicap, 10 ready; B from ready gives 12,
// and B from 12 gives 3. Other values come between them. B on the profile leaves Select
// Player for Select Stage, whoever presses it. Found by comparing RAM dumps while ports 1 to 4
// pressed A and B on the screen.
constexpr uint32_t kPanelStep = 0x2DF, kPanelStride = 0x3C;
int panel_step(int port) {
    if (!g_menu.task) return 0;
    const uint32_t a = g_menu.task + kPanelStep + kPanelStride * (uint32_t)port;
    return (int)((peek(a & ~3u) >> (24 - 8 * (a & 3))) & 0xFF);
}
// From the versus menus to the next title or main menu: while bots may take ports. Elsewhere
// (the story, the title) no port is touched, whatever the setting says.
bool g_versus;

struct Skill {
    float react;      // s: the opponent positions it acts on are this old
    float aim_error;  // degrees: the most its aim wanders from the opponent
    float fire_gap;   // s between shots, on average
    float fire_cone;  // degrees: with a lock, shoots when its aim is this close to the opponent
    float turn_gain;  // stick units per degree of aim error
    float item_range;  // units: the farthest item it goes for, for an item it needs
    float weak;        // health, as a part of full, below which it goes for items that heal
    float predict;     // 0 to 1: the part of its reaction delay that it makes up for, from the opponent's velocity
    float roll_gap;    // s between rolls while it fights, on average
    float dodge;       // 0 to 1: the chance that a hit makes it roll at once
    float focus;       // units: how much nearer an opponent with no health left seems (it goes for the weakest)
    float greed;       // 0 to 1: how much it wants items that it does not need now (more ammo, other kinds)
    float charge;      // 0 or 1: it charges the blaster for a shot from beyond the middle range
    float lead;        // 0 to 1: how much it aims ahead of a moving opponent, for a shot without a lock
    float prefer;      // units: how much nearer player 1 seems when player 1 is the only person in the match (#205)
    float press;       // units: with the opponent in sight it closes in to this distance (#274)
    float ride_range;  // units: the farthest free vehicle that it goes for (#275)
    float ride_want;   // 0 to 1: the chance that it wants one, drawn again every 20 s
    float chase;       // 0 or 1: on a path with the opponent in sight it turns to it for a few shots, then walks on (#274)
};
// Append new skills at the end: game.bot_skill keeps the index, so a saved value keeps its meaning.
constexpr Skill kSkills[] = {
    {0.50f, 10.0f, 1.10f, 14.0f, 2.0f, 25.0f, 0.25f, 0.0f, 10.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 45.0f, 20.0f, 0.1f, 0.0f},   // Easy
    {0.25f, 5.0f, 0.55f, 10.0f, 3.0f, 40.0f, 0.4f, 0.0f, 6.0f, 0.15f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 35.0f, 40.0f, 0.4f, 0.0f},    // Normal
    {0.08f, 1.2f, 0.22f, 10.0f, 5.0f, 70.0f, 0.5f, 0.5f, 4.0f, 0.5f, 10.0f, 0.5f, 0.0f, 0.6f, 60.0f, 16.0f, 90.0f, 1.0f, 1.0f},    // Hard
    {0.04f, 0.5f, 0.14f, 10.0f, 6.0f, 90.0f, 0.6f, 1.0f, 4.0f, 0.9f, 20.0f, 1.0f, 1.0f, 1.0f, 100.0f, 12.0f, 120.0f, 1.0f, 1.0f},    // Expert
};
constexpr const char* kSkillNames[] = {"Easy", "Normal", "Hard", "Expert"};
constexpr int kSkillCount = (int)(sizeof(kSkills) / sizeof(kSkills[0]));
int skill_index(int port) {
    const int s = port >= 0 && port < 4 && g_skill_of[port] >= 0 ? g_skill_of[port] : s_skill.get();
    return std::clamp(s, 0, kSkillCount - 1);
}

// The measures (SFASSAULT_BOT_STATS): what each player did, from guest memory. A hit is a drop
// of an opponent's health; with two players in the match it is the other player's.
struct Stats {
    int shots = 0, blind = 0;  // presses of fire; of them, with no lock and no line of sight
    int near = 0;              // of them, aimed within the target's width of where it is now
    int locked = 0;            // of them, with a lock
    int hits = 0, damage = 0, kills = 0, deaths = 0;
    int taken = 0, taken_damage = 0;  // hits and damage it took, from anyone
    int at_person = 0, shots_person = 0;  // updates with a person as its target, and its shots at one
    int updates = 0;                      // updates on foot
    int in_sight = 0, on_body = 0;        // updates with its target in sight within 80 units; of them, with its aim on the target's body
    int fight = 0, item = 0, still = 0;   // updates that it fights, goes for an item, stands still (under 3 units a second)
    int walk_sight = 0;                   // updates on a path with its target in sight within 80 units
    int off_aim = 0, rolling = 0;         // of in_sight: its aim is too far off to shoot, it rolls
    int near_p1 = 0;                      // updates within 80 units of player 1
    int ride_shots = 0;  // its shots in a vehicle
    int ride = 0, ride_taken = 0, ride_damage = 0, ride_lost = 0;  // updates in a vehicle, and the hits on it
    int ride_hp = 0;
    uint32_t ride_obj = 0;
    uint32_t kill_frames = 0;  // frames from an opponent's start of life to its death, summed
    uint32_t pilot = 0, life_from = 0;
    int hp = -1;
};
Stats g_stat[4];

// Units. On its own level it walks closer beyond kFar and backs off within kNear; an opponent
// on another level it closes in on, to between kNearLevel and kFarLevel.
constexpr float kFar = 45.0f, kNear = 18.0f, kFarLevel = 14.0f, kNearLevel = 6.0f;
constexpr float kChest = 2.5f;  // above the feet (pilot +0x70), where it aims
constexpr float kDegrees = 180.0f / 3.14159265f;
constexpr float kLockRange = 80.0f;  // the blaster locks within 80 (free-aim.md)
constexpr int kHistory = 128;                 // updates of opponent positions kept

struct Vec {
    float x = 0, y = 0, z = 0;
};

struct Bot {
    bool started = false;
    uint32_t frame = 0;  // the last update it decided at
    Vec stat_pos;        // for the measures
    uint32_t rng = 1;
    Vec seen[4][kHistory];
    bool seen_ok[4][kHistory] = {};
    PadState out;
    int fire_hold = 0, fire_wait = 0;
    int jump_hold = 0;
    int switch_hold = 0, switch_wait = 0;  // a push of the C-stick to the next weapon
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
    int ready_step = 0, ready_wait = 0, ready_hold = 0;  // START on the result screen: 0 not yet, 1 waits, 2 presses, 3 pressed
    int leave_hold = 0, leave_wait = 0, leave_time = 0, leave_from = 0;  // a CPU removed on Select Player, stepping back
    int log_wait = 0;
    Vec stuck_from;           // where it was at the last progress check on a path
    uint32_t spawn_pilot = 0;  // the pilot it last saw, and where that pilot first stood:
    Vec spawn;                 // it has not moved yet in the countdown
    bool moved = false;
    int route_wait = 0;
    bool route_wait_set = false;
    float route_best = 0.0f;  // the shortest path length left so far, on this goal
    int route_since = 0;      // updates since it got shorter
    int goal_fails = 0;       // failed steps on the way to the opponent
    int siege = 0;            // updates left fighting from where it is
    bool sight = false;
    uint32_t item_goal = 0;  // the item it goes for
    bool item_close = false;
    int item_time = 0, item_noway = 0;
    uint32_t items_done[16] = {};
    int items_count = 0;
    int item_type = 0;
    int heal_type = 0, heal_hp = 0, heal_check = 0;  // an item it took: what did it do?
    int heal_slots = 0, heal_ammo = 0;
    int last_hp = 0, last_slots = 0, last_ammo = 0;  // at the update before
    uint32_t full_pilot = 0;
    int full = 0;              // the most health this pilot had: its full health
    int target = -1;           // the opponent it fights
    int hit_hp = -1;           // its health at the last update, to see a hit
    int their_lock = 0;        // updates that its target has held a lock
    int seen_wait = 0;  // the time that it goes on after an opponent that it saw, before it looks for items
    int burst = 0, burst_shots = 0, burst_wait = 0;  // on a path: turned to its opponent for a few shots
    uint32_t ride_goal = 0;    // the free vehicle that it goes for (#275)
    Vec ride_at;
    int ride_look = 0, ride_time = 0, ride_near = 0, ride_noway = 0;  // to the next look for one; how long on its way, beside it, without a way
    int ride_throw = 0, ride_press = 0, ride_pause = 0;
    bool ride_wants = false;
    bot_vehicle::Driver driver;  // in a vehicle
    uint32_t ride_off = 0;     // one that it gave up on, and for how long it leaves it
    int ride_off_wait = 0;
    bool charging = false;     // holds fire to charge the blaster
    int charge_time = 0;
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

// The vehicle that a pilot rides (pilot +0x100), and its kind: the top byte at +4, 6 an Arwing and 7 a
// Landmaster (game_mode.h). Its position is at +0x70, as a pilot's.
constexpr uint32_t kPilotRide = 0x100, kRideHealth = 0xE8;  // the vehicle, and its health (the s16 at +0xEA)
constexpr uint8_t kKindArwing = 6;
constexpr float kArwingShot = 555.6f, kArwingRange = 100.0f;  // units a second, units
constexpr int kLandmasterLevel = 20;                         // its shell in the table of shots
uint32_t ride_of(uint32_t pilot) {
    const uint32_t v = peek(pilot + kPilotRide);
    return v >= 0x80000000u && v < 0x81800000u && (v & 3) == 0 ? v : 0;
}
int kind_of(uint32_t obj) { return obj ? (int)(peek(obj + 4) >> 24) : 0; }
int ride_health(uint32_t ride) { return (int)(int16_t)(peek(ride + kRideHealth) & 0xFFFF); }

// Where the bot goes: to its opponent, an item or a free vehicle.
struct Goal {
    enum Kind { None, Opponent, Item, Vehicle } kind = None;
    Vec at;
};
// The items: game objects of kind 9 whose update function is fn_80023498. The type is the u16
// at +0x168 (it indexes a table of 14-byte entries at 0x80223B40), the position at +0x70.
constexpr uint32_t kItemUpdate = 0x80023498, kItemTable = 0x80223B40;
constexpr uint8_t kKindItem = 9;
struct Item {
    uint32_t obj = 0;
    Vec at;
    int type = 0;
};
int items(Item* out, int max) {
    int n = 0;
    uint32_t t = peek(kTasks);
    for (int i = 0; t >= 0x80000000u && t < 0x81800000u && i < 2048 && n < max; i++, t = peek(t + 0x18)) {
        if ((peek(t + 4) >> 24) != kKindItem || peek(t + 0x20) != kItemUpdate) continue;
        const int type = (int)(peek(t + 0x168) >> 16);
        // Byte +6 of the type's entry: set for the items that bob and spin, the pickups. Clear
        // for the rings in the air (type 0x14 on Katina).
        const uint32_t e = kItemTable + 14u * (uint32_t)type + 6u;
        if (type > 0x40 || ((peek(e & ~3u) >> (24 - 8 * (e & 3))) & 0xFF) == 0) continue;
        out[n].obj = t;
        out[n].at = {peekf(t + 0x70), peekf(t + 0x74), peekf(t + 0x78)};
        out[n].type = type;
        n++;
    }
    return n;
}

// The versus stage: the byte at 0x802995E4 (the next byte holds the same), set on Select
// Stage and kept through the match.
// On the test card: 0 Katina, 2 Outer Sargasso, 10 Great Fox, 11..13 Simple Maps 1..3.
constexpr uint32_t kVersusStage = 0x802995E4;
int versus_stage() { return (int)(peek(kVersusStage) >> 24); }

// The pilot's state: health is the u16 at +0xDE (600 at the start of a life, 60 less for each
// blaster hit). The ammo is an s16 for each of the 17 weapon IDs, from +0x21A (cheats.md): 0 a
// weapon that the pilot does not have, below 0 no limit (the blaster, ID 0). The byte at +0x200 is
// the weapon in hand and +0x201 the one that it changes to. A pickup does not always put the new weapon
// in hand: on Single Stick a push of the C-stick goes to the next weapon. (Before #274 the bots
// read the byte at +0x632 as the number of weapons, but it stays 0 for some players, and the ammo of
// weapons 1 to 6 only. A bot that was wrong about it went for one weapon after the other all match.)
constexpr uint32_t kPilotCharge = 0x24C;  // the low u16 (+0x24E): the blaster's charge
constexpr uint32_t kPilotHealth = 0xDC, kPilotWeapons = 0x630, kPilotHand = 0x200, kPilotAmmo = 0x21A;
constexpr int kWeapons = 17;
int health(uint32_t pilot) { return (int)(peek(pilot + kPilotHealth) & 0xFFFF); }
int half(uint32_t a) { return (int)(int16_t)(peek(a & ~3u) >> (a & 2 ? 0 : 16)); }
int ammo(uint32_t pilot, int weapon) { return half(pilot + kPilotAmmo + 2u * (uint32_t)weapon); }
int weapon_in_hand(uint32_t pilot) { return (int)(peek(pilot + kPilotHand) >> 24); }
bool changes_weapon(uint32_t pilot) { return weapon_in_hand(pilot) != (int)(peek(pilot + kPilotHand) >> 16 & 0xFF); }
int picked_weapons(uint32_t pilot) {  // with ammo left
    int n = 0;
    for (int w = 1; w < kWeapons; w++) n += ammo(pilot, w) > 0;
    return n;
}
int ammo_sum(uint32_t pilot) {
    int n = 0;
    for (int w = 1; w < kWeapons; w++) n += std::max(0, ammo(pilot, w));
    return n;
}

// The game's own weapon table (0x8022BB20, 36 bytes a weapon) and its table of shots (0x802A3050, 40 bytes a
// level): the shot's speed in units a second, the lock's range (free-aim.md, "Lock-on") and how far
// it blasts.
struct Weapon {
    float speed = 167.0f, range = kLockRange, blast = 0.0f;
    bool rapid = false, scoped = false;  // fires while the button is held; has a scope
    bool thrown = false;
};
Weapon shot_of(uint32_t level) {
    Weapon w;
    const uint32_t shot = 0x802A3050 + 40u * level;
    const float speed = (float)half(shot) / 3.6f, range = (float)half(shot + 2);
    if (speed > 1.0f) w.speed = speed;
    if (range > 1.0f) w.range = range;
    w.blast = (float)half(shot + 6);
    return w;
}
Weapon weapon_of(int id) {
    if (id <= 0 || id >= kWeapons) return Weapon();
    const uint32_t e = 0x8022BB20 + 36u * (uint32_t)id;
    Weapon w = shot_of(peek(e + 8) >> 8 & 0xFF);
    w.rapid = (peek(e + 32) & 0x02) != 0, w.scoped = (peek(e + 32) & 0x10) != 0;
    w.thrown = (peek(e + 8) & 0xFF) != 0;
    return w;
}

// What each item type does: -1 not known yet, else bits of kHeals (the taker's health went up),
// kArms (its weapon slots or ammo went up) and kOther (neither: a barrier, say). The bots learn
// it when they take an item, from what changed within a second. It stays until the game closes.
constexpr int kHeals = 1, kArms = 2, kOther = 4;
int8_t g_kind[0x41];
bool g_kind_set = false;

// How much the bot wants an item of this type now, about 0 to 1.5: an item that it needs
// (health when weak, a weapon when it has only the blaster or no ammo) is worth 1 or more; one
// that it does not need is worth the skill's greed. An item of a type not known yet is worth a
// try. The bot goes for an item when the item is nearer than its worth times the skill's item
// range.
float item_value(const Skill& k, int type, int hp, int full, bool need_arms) {
    const int kind = g_kind[std::clamp(type, 0, 0x40)];
    const float missing = full > 0 ? 1.0f - (float)hp / (float)full : 0.0f;
    const bool weak = missing > 1.0f - k.weak;
    if (kind < 0) return need_arms || weak ? 1.0f : 0.6f * k.greed;
    float v = 0.0f;
    if (kind & kHeals) v = std::max(v, weak ? 1.0f + missing : missing > 0.15f ? 1.5f * k.greed * missing : 0.0f);
    if (kind & kArms) v = std::max(v, need_arms ? 1.0f : 0.4f * k.greed);
    if (kind & kOther) v = std::max(v, 0.4f * k.greed);
    return v;
}

// Where the bot goes: to the item worth the most for its distance, if any is near enough
// (item_value), else to its opponent. With an opponent close by and in sight it fights first,
// unless it is weak. It keeps the item it picked until the item goes (taken), or it gives up on
// it (12 s, or no way to it for 4 s). An item that it gave up on it leaves alone.
Goal choose_goal(int port, Bot& b, const Skill& k, uint32_t me, const Vec& pos, bool has_target, const Vec& aim, float best,
                 const bot_nav::Route& route, int dt, float fps) {
    if (!g_kind_set) std::fill(std::begin(g_kind), std::end(g_kind), (int8_t)-1), g_kind_set = true;
    Goal g;
    if (has_target) g.kind = Goal::Opponent, g.at = aim;
    const int hp = health(me), slots = picked_weapons(me), rounds = ammo_sum(me);
    if (me != b.full_pilot) b.full_pilot = me, b.full = 0;
    b.full = std::max(b.full, hp);
    if (b.heal_check > 0) {
        // An item it took: what went up since the update before it went.
        int8_t& kind = g_kind[std::clamp(b.heal_type, 0, 0x40)];
        int seen = kind < 0 ? 0 : kind & (kHeals | kArms);
        if (hp > b.heal_hp) seen |= kHeals;
        if (slots > b.heal_slots || rounds > b.heal_ammo) seen |= kArms;
        b.heal_check = std::max(0, b.heal_check - dt);
        if (seen) kind = (int8_t)seen;
        else if (b.heal_check == 0 && kind < 0) kind = kOther;
        if (seen && g_log) fprintf(stderr, "[bots] port %d: item type %d: kind %d\n", port + 1, b.heal_type, seen);
        if (seen) b.heal_check = 0;
    }
    Item list[64];
    const int n = items(list, 64);
    int cur = -1;
    for (int i = 0; i < n; i++)
        if (list[i].obj == b.item_goal) cur = i;
    if (cur < 0 && b.item_goal) {
        if (g_log)
            fprintf(stderr, "[bots] port %d: item %08X gone (%s)\n", port + 1, b.item_goal, b.item_close ? "taken" : "away");
        if (b.item_close)
            b.heal_type = b.item_type, b.heal_hp = b.last_hp, b.heal_slots = b.last_slots, b.heal_ammo = b.last_ammo,
            b.heal_check = (int)fps;
        b.item_goal = 0;
    }
    b.last_hp = hp, b.last_slots = slots, b.last_ammo = rounds;
    const bool need_arms = slots == 0;
    const bool weak = hp < (int)(k.weak * (float)std::max(b.full, 1));
    auto worth = [&](const Item& it) { return item_value(k, it.type, hp, b.full, need_arms); };
    // An opponent close by and in sight: fight first, unless weak.
    // The better skills do so in the whole of the blaster's range (#274): they went for items for most of a match,
    // also with an opponent in sight.
    const bool hunts = k.chase > 0.0f;
    const bool busy = has_target && (b.sight || (hunts && b.seen_wait > 0)) && best < (hunts ? kLockRange : kNear) && !weak;
    if (busy) {
        b.item_goal = 0;
        return g;
    }
    auto given_up = [&](uint32_t o) {
        for (uint32_t d : b.items_done)
            if (d == o) return true;
        return false;
    };
    // Not weak, the better skills go for an item only when it is about on their way.
    const float range = hunts && !weak ? 0.5f * k.item_range : k.item_range;
    auto cost = [&](const Item& it) {
        return std::hypot(it.at.x - pos.x, it.at.z - pos.z) + 2.0f * std::fabs(it.at.y - pos.y);
    };
    // The clock runs once the bot can move (not in the countdown).
    if (b.moved) b.item_time += dt;
    b.item_noway = cur >= 0 && !route.found && b.moved ? b.item_noway + dt : 0;
    b.item_close = false;
    // Keep the item while it is still worth its way (a little more than when it chose it).
    if (cur >= 0 && cost(list[cur]) > 1.3f * worth(list[cur]) * range + 4.0f) cur = -1;
    if (cur >= 0) {
        b.item_close = std::hypot(list[cur].at.x - pos.x, list[cur].at.z - pos.z) < 4.5f;
        if (b.item_time > (int)(12.0f * fps) || b.item_noway > (int)(4.0f * fps)) {
            if (g_log) fprintf(stderr, "[bots] port %d: gives up on item %08X\n", port + 1, list[cur].obj);
            b.items_done[b.items_count++ % 16] = list[cur].obj;
            cur = -1;
        }
    }
    if (cur < 0) {
        float top = 0.0f;
        for (int i = 0; i < n; i++) {
            if (given_up(list[i].obj) || std::fabs(list[i].at.y - pos.y) >= 6.0f) continue;
            const float score = worth(list[i]) * range - cost(list[i]);
            if (score > top) top = score, cur = i;
        }
        b.item_goal = cur >= 0 ? list[cur].obj : 0;
        b.item_type = cur >= 0 ? list[cur].type : 0;
        b.item_time = 0, b.item_noway = 0;
        if (cur >= 0 && g_log)
            fprintf(stderr, "[bots] port %d: goes for item %08X type %d (kind %d, worth %.2f) at %.1f %.1f %.1f (health %d/%d, slots %d)\n",
                    port + 1, list[cur].obj, list[cur].type, g_kind[std::clamp(list[cur].type, 0, 0x40)], worth(list[cur]),
                    list[cur].at.x, list[cur].at.y, list[cur].at.z, hp, b.full, slots);
    }
    if (cur >= 0) g.kind = Goal::Item, g.at = list[cur].at;
    return g;
}

// The free vehicle to go for (#275), if one is near enough for the skill. A vehicle comes before an opponent and items, but
// not before an opponent close by. It gives up on one after 20 s, after 5 s
// beside it, or after 4 s without a way to it.
bool choose_ride(int port, Bot& b, const Skill& k, const Vec& pos, float best, bool way, int dt, float fps) {
    b.ride_look = std::max(0, b.ride_look - dt), b.ride_throw = std::max(0, b.ride_throw - dt);
    b.ride_off_wait = std::max(0, b.ride_off_wait - dt);
    if (!b.moved) return false;
    if (b.ride_throw == 0) b.ride_throw = (int)(20.0f * fps), b.ride_wants = rnd(b) < k.ride_want;
    if (b.ride_look == 0) {
        b.ride_look = std::max(1, (int)(0.2f * fps));
        bot_vehicle::Vehicle list[16];
        const int n = bot_vehicle::free_ones(list, 16);
        uint32_t pick = 0;
        float top = 1e9f;
        for (int i = 0; i < n; i++) {
            const bot_vehicle::Vehicle& v = list[i];
            if (v.obj == b.ride_off && b.ride_off_wait > 0) continue;
            if (v.health * 4 < v.full) continue;  // nearly destroyed
            const float d = std::hypot(v.x - pos.x, v.z - pos.z) + 2.0f * std::fabs(v.y - pos.y);
            // Another bot is nearer to it on its way there.
            bool other = false;
            for (int j = 0; j < 4; j++)
                if (j != port && g_bots[j].started && g_bots[j].ride_goal == v.obj) other = true;
            if (other && v.obj != b.ride_goal) continue;
            const bool same = v.obj == b.ride_goal;
            if (!same && (!b.ride_wants || d > k.ride_range || (best < kNear && d > best))) continue;
            const float cost = same ? 0.6f * d : d;
            if (cost < top) top = cost, pick = v.obj, b.ride_at = {v.x, v.y, v.z};
        }
        if (pick != b.ride_goal) {
            b.ride_time = 0, b.ride_near = 0, b.ride_noway = 0;
            if (g_log) fprintf(stderr, "[bots] port %d: goes for vehicle %08X (%.0f units) at %.1f %.1f %.1f\n", port + 1, pick, top, b.ride_at.x, b.ride_at.y, b.ride_at.z);
        }
        b.ride_goal = pick;
    }
    if (!b.ride_goal) return false;
    b.ride_time += dt;
    b.ride_noway = way ? 0 : b.ride_noway + dt;
    if (b.ride_time > (int)(20.0f * fps) || b.ride_near > (int)(5.0f * fps) || b.ride_noway > (int)(4.0f * fps)) {
        if (g_log) fprintf(stderr, "[bots] port %d: gives up on vehicle %08X\n", port + 1, b.ride_goal);
        b.ride_off = b.ride_goal, b.ride_off_wait = (int)(30.0f * fps), b.ride_goal = 0;
        return false;
    }
    return true;
}

// Ports (bits) at the last update: those a controller or a script holds, and the bots'.
uint8_t g_taken = 0, g_taken_next = 0, g_bot_ports = 0, g_bot_ports_next = 0;

// In a vehicle (#275): the driver (bot_vehicle.cpp) flies or drives it at the target. It gets out of a Landmaster that is
// stuck, and of a vehicle that is nearly destroyed: the pilot goes down with it.
struct Prey {
    bool any = false, person = false;
    Vec aim;             // with the lead, at the middle of its body
    uint32_t ride = 0;
    float best = 0.0f;   // units away
    int health = 0;
};
void drive(int port, Bot& b, const Skill& k, uint32_t me, uint32_t own, const Vec& pos, const Prey& t, const Weapon& gun, uint32_t frame, int dt, float fps,
           PadState& p) {
    auto updates = [&](float s) { return std::max(1, (int)std::lround(s * fps)); };
    bot_vehicle::View v;
    v.me = bot_vehicle::ride(me);
    v.fps = fps, v.dt = dt, v.chance = rnd(b), v.fire_gap = k.fire_gap;
    v.has_target = t.any, v.range = std::min(gun.range, 2.0f * kLockRange);
    bot_nav::Request req;
    req.pilot = me;
    if (t.any) {
        // The aim wanders about the target, up to the skill's error, as on foot.
        b.wander += 0.05f * b.wander_speed * (float)dt * (60.0f / fps);
        if (rnd(b) < 0.01f) b.wander_speed = 0.5f + rnd(b);
        const float turn = k.aim_error * std::sin(b.wander) / kDegrees, up = 0.5f * k.aim_error * std::cos(b.wander * 0.7f) / kDegrees;
        const float dx = t.aim.x - pos.x, dz = t.aim.z - pos.z;
        v.x = pos.x + dx * std::cos(turn) + dz * std::sin(turn), v.z = pos.z + dz * std::cos(turn) - dx * std::sin(turn);
        v.y = t.aim.y + std::hypot(dx, dz) * std::tan(up);
        v.health = t.health;
        // The point that a bot on foot aims at (kChest) is above the head: there the game's lock corrects the shot. A
        // Landmaster's shell has no such help. The middle of the body is this far below it (measured from the hits).
        const float low = !t.ride && v.me.kind == bot_vehicle::kLandmaster ? 2.2f : 0.0f;
        v.y -= low;
        v.half = t.ride ? 2.5f : 1.2f;
        v.flies = kind_of(t.ride) == kKindArwing;
        // Only a Landmaster needs a way over the ground.
        req.has_goal = v.me.kind == bot_vehicle::kLandmaster, req.goal = {t.aim.x, v.flies ? pos.y : t.aim.y - kChest, t.aim.z};
        req.has_look = true, req.look = {t.aim.x, t.aim.y - low, t.aim.z};
    }
    bot_vehicle::ask(v.me, req);
    bot_nav::request(port, req);
    v.route = bot_nav::route(port);
    v.sight = v.route.serial != 0 && v.route.sight;
    b.sight = v.sight;
    const int before = b.driver.stuck;
    const bot_vehicle::Press d = bot_vehicle::drive(b.driver, v);
    if (b.driver.stuck > before) bot_nav::failed(port);
    p.stick_x = axis(d.stick_x), p.stick_y = axis(d.stick_y), p.buttons = d.buttons;
    if (d.buttons & PAD_R) p.trig_r = 255;
    if (d.shot) {
        g_stat[port].shots++, g_stat[port].ride_shots++;
        if (t.person) g_stat[port].shots_person++;
    }
    b.ride_press = std::max(0, b.ride_press - dt), b.ride_pause = std::max(0, b.ride_pause - dt);
    const bool leave = v.me.health * 7 < v.me.full || b.driver.stuck >= 4;
    if (leave && b.ride_pause == 0) {
        b.ride_press = updates(0.1f), b.ride_pause = updates(1.0f);
        b.ride_off = own, b.ride_off_wait = updates(40.0f);
        if (g_log) fprintf(stderr, "[bots] frame %u port %d: leaves its vehicle (health %d, stuck %d)\n", frame, port + 1, v.me.health, b.driver.stuck);
    }
    if (b.ride_press) p.buttons = PAD_Z;
    if (g_log && b.log_wait == 0) {
        b.log_wait = updates(0.25f);
        const bot_nav::Route& w = v.route;
        fprintf(stderr,
                "[ride] frame %u port %d kind %d pos %.1f %.1f %.1f yaw %.0f climb %.0f health %d/%d %s target %d ride %d at %.1f %.1f %.1f dist %.1f "
                "sight %d pad %04X %02X %02X feel %.0f %.0f %.0f %.0f %.0f %.0f next %.1f %.1f %.1f left %.0f found %d stuck %d serial %u turret %.1f rate %.0f\n",
                frame, port + 1, v.me.kind, pos.x, pos.y, pos.z, v.me.yaw, v.me.climb, v.me.health, v.me.full, d.doing, b.target + 1, kind_of(t.ride),
                t.aim.x, t.aim.y, t.aim.z, t.best, v.sight, p.buttons, p.stick_x, p.stick_y, w.feel[0], w.feel[1], w.feel[2], w.feel[3], w.feel[4],
                w.feel[5], w.next.x, w.next.y, w.next.z, w.left, w.found, b.driver.stuck, w.serial, v.me.turret, b.driver.rate);
    }
}

// One decision, once a game update: the pad it holds until the next.
void decide(int port, Bot& b, uint32_t frame, int dt) {
    PadState p;
    p.connected = true;
    const float fps = frame_rate::target() ? (float)frame_rate::target() : 60.0f;
    auto updates = [&](float s) { return std::max(1, (int)std::lround(s * fps)); };
    const Skill& k = kSkills[skill_index(port)];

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
    b.ready_wait = std::max(0, b.ready_wait - dt);
    b.ready_hold = std::max(0, b.ready_hold - dt);
    b.log_wait = std::max(0, b.log_wait - dt);
    b.route_wait = std::max(0, b.route_wait - dt);
    b.siege = std::max(0, b.siege - dt);
    b.burst = std::max(0, b.burst - dt);
    b.seen_wait = std::max(0, b.seen_wait - dt);
    b.burst_wait = std::max(0, b.burst_wait - dt);

    const Mode mode = game_mode::of_player(port);
    const uint32_t own = mode == Mode::Arwing || mode == Mode::Landmaster ? ride_of(peek(kPlayers + kPlayerStride * port)) : 0;
    if (mode != Mode::OnFoot && !own) {
        // Select Player: A now and then confirms the profile, the character and the handicap.
        if (mode == Mode::None && g_menu.select_player) {
            if (b.join_wait == 0) b.join_wait = updates(0.8f);
            if (b.join_wait > updates(0.8f) - updates(0.08f)) p.buttons |= PAD_A;
        } else {
            b.join_wait = 0;
        }
        // Result screen (#212): START once, after a moment, as a player who looks and then
        // presses. Only while its own state says that it waits: a person's port is not a bot.
        if (mode == Mode::None && g_result.takes_input && result_state(port) == kResultWaiting) {
            if (b.ready_step == 0) {
                // A hash of the port and the frame, not rnd(): the sequence of rnd stays as it was for the round,
                // and the ports (seeds in a row) get delays that differ.
                uint32_t h = frame * 2654435761u ^ (uint32_t)(port + 1) * 0x85EBCA6Bu;
                h ^= h >> 15, h *= 0x2C1B3C6Du, h ^= h >> 12, h *= 0x297A2D39u, h ^= h >> 15;
                b.ready_step = 1, b.ready_wait = updates(0.5f + 0.5f * (float)(h & 0xFFFF) / 65536.0f);
                if (g_log) fprintf(stderr, "[bots] frame %u port %d: result screen, waits %d updates (dt %d)\n", frame, port + 1, b.ready_wait, dt);
            }
            if (b.ready_step == 1 && b.ready_wait == 0) {
                b.ready_step = 2, b.ready_hold = updates(0.1f);
                if (g_log) fprintf(stderr, "[bots] frame %u port %d: START on the result screen\n", frame, port + 1);
            }
            if (b.ready_step == 2) {
                p.buttons |= PAD_START;
                if (b.ready_hold == 0) b.ready_step = 3, b.ready_wait = updates(1.5f);
            }
            // A press that the game did not take: once more.
            if (b.ready_step == 3 && b.ready_wait == 0) b.ready_step = 0;
        } else {
            b.ready_step = 0;
        }
        for (auto& ok : b.seen_ok)
            for (bool& o : ok) o = false;
        bot_nav::request(port, {});
        b.out = p;
        return;
    }

    const uint32_t me = peek(kPlayers + kPlayerStride * port);
    // In a vehicle the pilot's own position stays where the pilot got in: the vehicle's centre.
    const Vec pos = own ? Vec{peekf(own + 0x80), peekf(own + 0x84), peekf(own + 0x88)} : pilot_pos(me);
    if (me != b.spawn_pilot) b.spawn_pilot = me, b.spawn = pos, b.moved = false;
    if (!b.moved && std::hypot(pos.x - b.spawn.x, pos.z - b.spawn.z) > 0.5f) b.moved = true;
    const float yaw = (float)(int16_t)(peek(me + kPilotAngles) & 0xFFFF) * (360.0f / 65536.0f);

    // The opponents: every other player with a pilot and health left. What it acts on is
    // `react` old; the better skills make up for part of that from the opponent's velocity.
    // It fights the opponent that seems nearest: one on another level seems farther, one with
    // little health nearer (the skill's focus), and the one it fights already a little nearer,
    // so that it does not swap between two.
    const int delay = std::min(kHistory - 1, updates(k.react));
    const int slot = (int)(frame % kHistory), old = (int)((frame + kHistory - delay) % kHistory);
    const int span = std::max(1, std::min(delay, kHistory - 2)), older = (int)((frame + kHistory - delay - span) % kHistory);
    // Player 1 alone with bots (#205: "I don't think the bots got a shot on me"): the skill's
    // prefer makes player 1 seem nearer, so the better skills go for the person first.
    int persons = 0;
    for (int i = 0; i < 4; i++)
        if (game_mode::of_player(i) != Mode::None && !(g_bot_ports >> i & 1)) persons++;
    const bool lone_p1 = persons == 1 && game_mode::of_player(0) != Mode::None && !(g_bot_ports & 1);
    int target = -1;
    float best = 1e30f, score_best = 1e30f;
    Vec aim;
    for (int i = 0; i < 4; i++) {
        b.seen_ok[i][slot] = false;
        if (i == port || game_mode::of_player(i) == Mode::None || (i == 0 && g_ignore_p1)) continue;
        const uint32_t pilot = peek(kPlayers + kPlayerStride * i);
        // An opponent in a vehicle is where the vehicle is (#274). The aim is kChest above the position that the
        // bot keeps: at a vehicle's centre.
        const uint32_t ride = ride_of(pilot);
        b.seen[i][slot] = pilot_pos(ride ? ride : pilot);
        if (ride) b.seen[i][slot].y += kind_of(ride) == kKindArwing ? -kChest : 1.0f - kChest;
        b.seen_ok[i][slot] = true;
        const int hp_i = health(pilot);
        if (hp_i == 0) continue;  // down: it gets up as a new pilot
        Vec t = b.seen_ok[i][old] ? b.seen[i][old] : b.seen[i][slot];
        if (k.predict > 0.0f && b.seen_ok[i][old] && b.seen_ok[i][older]) {
            // Where it is now, from where it was and how it moved then (not across a jump of
            // more than 3 units an update: a new life).
            const Vec& o = b.seen[i][older];
            const float step = std::hypot(t.x - o.x, t.z - o.z) / (float)span;
            if (step < 3.0f) {
                const float f = k.predict * (float)delay / (float)span;
                t.x += (t.x - o.x) * f, t.z += (t.z - o.z) * f;
                if (ride) t.y += (t.y - o.y) * f;
            }
        }
        const float d = std::hypot(t.x - pos.x, t.z - pos.z);
        float score = d + 1.5f * std::fabs(t.y - pos.y) - k.focus * (1.0f - std::min(1.0f, (float)hp_i / 600.0f));
        if (i == b.target) score -= 8.0f;
        if (i == 0 && lone_p1) score -= k.prefer;
        if (score < score_best) score_best = score, best = d, target = i, aim = t;
    }
    b.target = target;
    const int hand = weapon_in_hand(me);
    Weapon gun = weapon_of(hand);
    if (own && kind_of(own) == kKindArwing) gun.speed = kArwingShot, gun.range = kArwingRange;
    else if (own) gun = shot_of(kLandmasterLevel);
    const uint32_t their_ride = target >= 0 ? ride_of(peek(kPlayers + kPlayerStride * target)) : 0;
    const bool air = kind_of(their_ride) == kKindArwing && aim.y - pos.y > 5.0f;  // an Arwing that flies
    const float body_half = their_ride ? 2.5f : 1.2f;                               // units: half of the target's width
    const bool person = target >= 0 && !(g_bot_ports >> target & 1);
    const bool counts = b.moved && health(me) > 0;  // for the measures: not in the countdown, not while down
    g_stat[port].updates += counts;
    if (person) g_stat[port].at_person += counts;
    // Lead: the blaster's shot flies at about 167 units a second (free-aim.md), others as their table says. With a lock the
    // game leads it; without one, the better skills aim where the opponent will be when the shot
    // gets there, from its velocity over the last 0.1 s (the skill's lead, 0 to 1).
    Vec lead;
    if (target >= 0) {
        const int w = std::min(kHistory - 1, updates(0.1f));
        const int from = (int)((frame + kHistory - w) % kHistory);
        const Vec& now = b.seen[target][slot];
        if (b.seen_ok[target][from]) {
            const Vec& o = b.seen[target][from];
            const float d = std::hypot(now.x - pos.x, now.z - pos.z);
            const float t = d / gun.speed * fps / (float)w;  // flight time, in windows of w frames
            if (std::hypot(now.x - o.x, now.z - o.z) < 3.0f * (float)w)
                lead = {(now.x - o.x) * t, their_ride ? (now.y - o.y) * t : 0.0f, (now.z - o.z) * t};
        }
        // A vehicle crosses the view fast: without the whole lead every shot goes behind it.
        const float part = their_ride && k.chase > 0.0f ? 1.0f : k.lead;
        lead = {lead.x * part, lead.y * part, lead.z * part};
        aim.x += lead.x, aim.y += lead.y, aim.z += lead.z;
    }

    if (own) {
        Prey t;
        t.any = target >= 0, t.person = person, t.ride = their_ride, t.best = best;
        if (t.any) t.health = their_ride ? ride_health(their_ride) : health(peek(kPlayers + kPlayerStride * target));
        t.aim = {aim.x, aim.y + kChest, aim.z};
        drive(port, b, k, me, own, pos, t, gun, frame, dt, fps, p);
        b.ride_goal = 0;
        b.out = p;
        return;
    }

    const bool hunts = k.chase > 0.0f;
    float turn = 0.0f, forward = 0.0f, side = 0.0f;
    const float reach_air = air ? std::sqrt((aim.x - pos.x) * (aim.x - pos.x) + (aim.y - pos.y) * (aim.y - pos.y) +
                                            (aim.z - pos.z) * (aim.z - pos.z))
                                : 0.0f;
    bool fire = false;
    float err = 0.0f, pitch_err = 0.0f;

    // The map (bot_nav.cpp): the way to the goal, and whether the opponent is in sight. The
    // answer comes from the bot's pilot's update on the guest thread, so it is an update old.
    const bot_nav::Route last_route = bot_nav::route(port);
    Goal goal = choose_goal(port, b, k, me, pos, target >= 0, aim, best, last_route, dt, fps);
    if (goal.kind == Goal::Opponent && air) goal.at.y = pos.y;  // the ground under it
    const bool to_ride = choose_ride(port, b, k, pos, target >= 0 ? best : 1e9f, last_route.found, dt, fps);
    if (to_ride) goal.kind = Goal::Vehicle, goal.at = b.ride_at, b.item_goal = 0;
    {
        bot_nav::Request req;
        req.pilot = me;
        req.has_goal = goal.kind != Goal::None;
        req.goal = {goal.at.x, goal.at.y, goal.at.z};
        if (target >= 0) req.has_look = true, req.look = {aim.x, aim.y + kChest, aim.z};
        bot_nav::request(port, req);
    }
    const bot_nav::Route route = bot_nav::route(port);
    const bool nav = route.serial != 0 && route.walk;
    b.sight = nav ? route.sight : false;
    if (b.sight && target >= 0) b.seen_wait = updates(3.0f);
    // Fight where it stands: the opponent in sight, on about its level and in range, and no
    // item to fetch. Without a map answer, the old way: straight at it, with blind detours.
    if (b.goal_fails >= 4) b.siege = updates(15.0f), b.goal_fails = 0;
    if (target >= 0 && best < kNear) b.goal_fails = 0;
    // With no way to the opponent (up on a roof it cannot climb, say), it fights from the end
    // of the path, the nearest point it can reach.
    // So it does for a while after failing again and again to get to the opponent (the map
    // can be wrong about a jump).
    const bool stuck_below = (nav && !route.found && route.left < 4.0f) || (b.siege > 0 && goal.kind == Goal::Opponent);
    // With the opponent in sight and the way to it about straight, the better skills go straight at it and shoot
    // from the whole of the blaster's range (#274).
    const bool straight = k.chase > 0.0f && nav && route.sight && route.found && !route.jump && !route.drop && best < kLockRange &&
                          std::fabs(aim.y - pos.y) < 6.0f && route.left < 1.2f * best + 4.0f;
    const bool engage = target >= 0 && goal.kind == Goal::Opponent &&
                        (!nav || stuck_below || (route.sight && std::fabs(aim.y - pos.y) < 4.0f && best < kFar) || straight ||
                         (air && k.chase > 0.0f && route.sight && reach_air < 1.2f * kLockRange));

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
        // It shoots only at an opponent that it sees (#184: "shooting at nothing"). With a lock,
        // the game turns the shot to the opponent and leads it (free-aim.md, "Lock-on"), so a
        // close aim is enough. Without one, the shot flies where the bot aims, so it shoots only
        // with its aim on the opponent's body (about 1.2 units each side) where it is now.
        const uint32_t lock = peek(kLocks + kLockStride * port);
        const bool locked = lock != 0 && lock != 0xFFFFFFFFu;
        const Vec now = {b.seen[target][slot].x + lead.x, b.seen[target][slot].y + lead.y, b.seen[target][slot].z + lead.z};
        const float d_now = std::max(1.0f, std::hypot(now.x - pos.x, now.z - pos.z));
        const float err_now = wrap180(std::atan2(now.x - pos.x, now.z - pos.z) * kDegrees - yaw);
        const float body = std::max(1.0f, std::atan2(body_half, d_now) * kDegrees);
        const float dist3 = std::sqrt(d_now * d_now + (now.y - pos.y) * (now.y - pos.y));
        fire = dist3 < (hunts ? std::min(gun.range, 2.0f * kLockRange) : kLockRange) && (!nav || route.sight) &&
               (locked ? std::fabs(err) < k.fire_cone && std::fabs(pitch_err) < 1.5f * k.fire_cone
                       : std::fabs(err_now) < body && std::fabs(pitch_err) < 2.0f * body);
        if (dist3 < kLockRange && nav && route.sight && counts) {
            g_stat[port].in_sight++;
            if (std::fabs(err_now) < body) g_stat[port].on_body++;
        }
    } else {
        b.wander = 0.0f;
    }

    if (engage) {
        // The range it keeps: a middle range on its own level; an opponent on another level is
        // closed in on, so that it can aim at it and jump up to it.
        // So is one it aims at in lock range but cannot lock on for a while: out of sight.
        const uint32_t lock = peek(kLocks + kLockStride * port);
        if (lock != 0 && lock != 0xFFFFFFFFu) b.blind = 0;
        else if (best < kLockRange && std::fabs(err) < 15.0f) b.blind += dt;
        const bool level = std::fabs(aim.y - pos.y) < 4.0f && b.blind < updates(1.5f);
        const float far = level ? std::min(kFar, k.press) : std::min(kFarLevel, k.press);
        const float near = level ? std::min(kNear, 0.45f * k.press) : kNearLevel;
        const bool approach = best > far && !stuck_below && !air;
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
        // Turning right lowers the yaw; the stick turns at a rate, so push in proportion. The
        // rate is about 0.01 degrees a frame (at 120 frames a second) for each stick unit, so it
        // may push the stick all the way (#205: at 80 a 30 degree turn took a third of a second).
        if (std::fabs(steer) > 1.5f) turn = (steer > 0 ? -1.0f : 1.0f) * std::min(100.0f, 12.0f + std::fabs(steer) * k.turn_gain);
        // Turns in place first, so that it walks the straight line to the opponent.
        if (approach) forward = std::fabs(steer) < 30.0f ? (hunts ? 100.0f : 80.0f) : std::fabs(steer) < 60.0f ? 30.0f : 0.0f;
        else if (best < near) forward = -60.0f;
        else {
            // In range: keep moving to the side, changing side now and then.
            if (b.strafe_wait == 0) {
                b.strafe_wait = updates(1.0f + 2.0f * rnd(b));
                b.strafe_dir = rnd(b) < 0.5f ? -1 : 1;
            }
            side = 70.0f * (float)b.strafe_dir;
            // Single Stick cannot walk to the side: the better skills go to and fro (#274). Before, it stood still.
            if (k.chase > 0.0f && std::fabs(steer) < 40.0f) forward = 60.0f * (float)b.strafe_dir;
        }
        // Above it and near: jump now and then, to get up to it.
        if (aim.y - pos.y > 3.0f && best < kFarLevel + 6.0f && b.jump_wait == 0) {
            b.jump_hold = updates(0.2f);
            b.jump_wait = updates(1.5f + rnd(b));
        }
        b.route_wait = 0, b.route_wait_set = false, b.route_best = 0.0f, b.route_since = 0;
    } else if (nav) {
        // Walk the path: turn toward its next point, walk when facing it, jump where the step
        // climbs. It shoots on the way when the opponent is in sight and its aim happens to be
        // close.
        b.progress_wait = 0, b.fails = 0, b.progress_from = 0.0f, b.detour = 0, b.blind = 0;
        const float dx = route.next.x - pos.x, dz = route.next.z - pos.z;
        const float steer = std::hypot(dx, dz) > 0.3f ? wrap180(std::atan2(dx, dz) * kDegrees - yaw) : 0.0f;
        const float most = hunts ? 100.0f : 80.0f;
        if (std::fabs(steer) > 1.5f) turn = (steer > 0 ? -1.0f : 1.0f) * std::min(most, 12.0f + std::fabs(steer) * 3.0f);
        forward = std::fabs(steer) < 30.0f ? most : std::fabs(steer) < 60.0f ? 35.0f : 0.0f;
        // The opponent in sight and in range, but the path goes another way: turn to it for a few shots, then walk on
        // (#274). Before, the bot shot on a path only when the path happened to point at the opponent.
        const bool seen = k.chase > 0.0f && target >= 0 && b.sight && best < kLockRange && !route.jump && !route.drop && b.moved;
        if (seen && b.burst == 0 && b.burst_wait == 0 && std::fabs(err) < 100.0f) {
            b.burst = updates(1.0f), b.burst_shots = 3;
            b.burst_wait = b.burst + updates(0.8f);
        }
        if (!seen || b.burst_shots <= 0) b.burst = 0;
        if (b.burst > 0) {
            turn = 0.0f;
            if (std::fabs(err) > 1.5f) turn = (err > 0 ? -1.0f : 1.0f) * std::min(100.0f, 12.0f + std::fabs(err) * k.turn_gain);
            forward = std::fabs(steer) < 50.0f ? 80.0f : 0.0f;
        }
        if (route.near && goal.kind == Goal::Opponent && best < kNear) forward = 0.0f;
        if (route.jump && std::hypot(dx, dz) < 2.6f && std::fabs(steer) < 20.0f && b.jump_wait == 0) {
            b.jump_hold = updates(0.45f);
            b.jump_wait = updates(1.0f);
        }
        // Hardly moved in a while on the path: the step it was given does not work. Say so, so
        // that the map tries another way, and turn away a moment.
        // Moving, but no shorter in a while: going round in a loop. The same.
        // Not in the countdown: the bot cannot move there.
        if (!b.moved) b.route_since = 0, b.route_wait = updates(2.5f), b.route_wait_set = false;
        b.route_since += dt;
        if (b.route_best == 0.0f || route.left < b.route_best - 2.0f) b.route_best = route.left, b.route_since = 0;
        else if (route.left > b.route_best + 30.0f) b.route_best = route.left, b.route_since = 0;  // a new goal
        if (b.route_since > updates(6.0f) && !route.near) {
            bot_nav::failed(port);
            b.route_best = route.left, b.route_since = 0;
            b.goal_fails++;
        }
        if (b.route_wait == 0) {
            if (b.route_wait_set && std::hypot(pos.x - b.stuck_from.x, pos.z - b.stuck_from.z) < 2.5f && !route.near) {
                bot_nav::failed(port);
                b.goal_fails++;
                b.unstick = updates(0.5f);
                b.unstick_dir = rnd(b) < 0.5f ? -1 : 1;
                b.jump_hold = updates(0.3f);
            }
            b.stuck_from = pos;
            b.route_wait = updates(2.5f);
            b.route_wait_set = true;
        }
        if (!(b.sight && std::fabs(err) < k.fire_cone)) fire = false;
    } else {
        b.progress_from = 0.0f;
        b.blind = 0;
        // An item, but no way from the map yet: straight at it.
        if (goal.kind == Goal::Item) {
            const float steer = wrap180(std::atan2(goal.at.x - pos.x, goal.at.z - pos.z) * kDegrees - yaw);
            if (std::fabs(steer) > 1.5f) turn = (steer > 0 ? -1.0f : 1.0f) * std::min(80.0f, 12.0f + std::fabs(steer) * 3.0f);
            forward = std::fabs(steer) < 30.0f ? 80.0f : std::fabs(steer) < 60.0f ? 35.0f : 0.0f;
            fire = false;
        }
    }

    // Beside the vehicle: straight at it, and Z once the game offers it (only while it is in the view).
    bool get_in = false, beside = false;
    b.ride_press = std::max(0, b.ride_press - dt), b.ride_pause = std::max(0, b.ride_pause - dt);
    if (to_ride) {
        const float d = std::hypot(b.ride_at.x - pos.x, b.ride_at.z - pos.z);
        if (d < 11.0f) {
            beside = true, b.ride_near += dt;
            const float steer = wrap180(std::atan2(b.ride_at.x - pos.x, b.ride_at.z - pos.z) * kDegrees - yaw);
            turn = std::fabs(steer) > 1.5f ? (steer > 0 ? -1.0f : 1.0f) * std::min(100.0f, 12.0f + std::fabs(steer) * 3.0f) : 0.0f;
            forward = std::fabs(steer) < 40.0f && d > 3.0f ? 80.0f : 0.0f;
            side = 0.0f, fire = false, b.burst = 0, b.aim_hold = 0;
            if (game_mode::vehicle_in_reach(port) && b.ride_pause == 0) b.ride_press = updates(0.1f), b.ride_pause = updates(0.6f);
            get_in = b.ride_press > 0;
        }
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

    // Picked weapons: some blast, and in the tests the bot hurt itself with them, close by or
    // when the shot hit a slope or a wall near it. So it uses one only with the opponent in
    // clear sight, 25 to 60 units away and on its own level. Closer than 20 units, or more than
    // 5 units above or below, it changes back to the blaster.
    const float reach3 = target >= 0 ? std::sqrt((aim.x - pos.x) * (aim.x - pos.x) + (aim.y - pos.y) * (aim.y - pos.y) +
                                                 (aim.z - pos.z) * (aim.z - pos.z))
                                     : 1e9f;
    // Some rules (Homing Launcher Clash) give every player one weapon with no limit in place of the blaster.
    const bool only = hand != 0 && ammo(me, hand) < 0;
    auto usable = [&](int id) {
        if (id <= 0 || target < 0 || !b.sight) return false;
        const Weapon w = weapon_of(id);
        if (only && id == hand) return reach3 < w.range && (w.blast == 0.0f || reach3 > w.blast + 4.0f);
        // A weapon with a scope fires only through it, and the bot does not use scopes.
        if (w.scoped) return false;
        // The better skills use a weapon that does not blast at any range (#274). At an Arwing in the air nothing
        // blasts near the bot. What is thrown does not get there.
        if (hunts && w.blast == 0.0f && !w.thrown) return reach3 < w.range;
        if (hunts && air) return !w.thrown && reach3 > w.blast + 10.0f && reach3 < w.range;
        return reach3 > 25.0f && reach3 < 60.0f && std::fabs(aim.y - pos.y) < 3.0f;
    };
    // The weapon that it wants in hand: the best that it may use, else the one that it has while that does no
    // harm, else the blaster.
    int want = -1;
    if (target >= 0) {
        float top = 0.0f;
        for (int w = 1; w < kWeapons; w++) {
            if (ammo(me, w) <= 0 || !usable(w)) continue;
            const Weapon g = weapon_of(w);
            const float value = (g.rapid ? 3.0f : g.thrown ? 1.5f : air ? 4.0f : 2.0f) + (w == hand ? 0.5f : 0.0f);
            if (value > top) top = value, want = w;
        }
        const bool harm = !hunts || gun.blast > 0.0f || gun.thrown || gun.scoped;
        if (want < 0 && hand != 0 && !only && harm && (gun.scoped || reach3 < 20.0f || std::fabs(aim.y - pos.y) > 5.0f)) want = 0;
    }
    if (hand != 0 && !usable(hand)) fire = false;
    if (changes_weapon(me)) fire = false;
    // The charged shot (Expert): fire held charges the blaster (the u16 at pilot +0x24E, level 1
    // from 0x3200; free-aim.md, "Lock-on"). A charged shot locks within 160 units, twice the
    // range, in a wider box. So beyond the middle range, with the opponent in sight, it holds
    // fire, and lets go when the charge is at level 1 and it has a shot: a lock, or its aim on
    // the opponent (as for a plain shot). Without a shot it keeps the charge, and walks on.
    // After 3 s it lets go at the next plain shot that it may take within the middle range.
    const bool blaster = hand == 0;
    const int charge = (int)(peek(me + kPilotCharge) & 0xFFFF);
    const uint32_t lock_now = peek(kLocks + kLockStride * port);
    bool charge_shot = false;
    if (b.charging) {
        b.charge_time += dt;
        if (!blaster) {
            b.charging = false;  // a weapon change: the charge is gone
        } else if (target >= 0 && b.sight && fire && (charge >= 0x3200 || (b.charge_time > updates(3.0f) && reach3 < kFar))) {
            b.charging = false, charge_shot = true;
            b.fire_wait = updates(k.fire_gap * (0.7f + 0.6f * rnd(b)));
        }
    } else if (k.charge > 0.0f && target >= 0 && b.sight && blaster && reach3 > kNear + 4.0f &&
               reach3 < 2.0f * kLockRange && b.fire_wait == 0 && b.fire_hold == 0 && b.unstick == 0) {
        b.charging = true, b.charge_time = 0;
    }
    const bool could_fire = fire;  // for the measures
    if (b.charging) fire = false;
    if (charge_shot && g_log)
        fprintf(stderr, "[bots] frame %u port %d: charged shot, charge %04X lock %08X dist %.1f\n", frame, port + 1, charge,
                lock_now, reach3);
    if ((fire && b.fire_wait == 0 && b.fire_hold == 0) || charge_shot) {
        const uint32_t lock = lock_now;
        g_stat[port].shots++;
        if (person) g_stat[port].shots_person++;
        if ((lock == 0 || lock == 0xFFFFFFFFu) && !b.sight) g_stat[port].blind++;
        if (lock != 0 && lock != 0xFFFFFFFFu) g_stat[port].locked++;
        if (target >= 0) {
            const Vec& now = b.seen[target][slot];
            const float d = std::max(1.0f, std::hypot(now.x - pos.x, now.z - pos.z));
            const float e = wrap180(std::atan2(now.x - pos.x, now.z - pos.z) * kDegrees - yaw);
            if (b.sight && std::fabs(e) < std::max(2.0f, std::atan2(1.5f, d) * kDegrees)) g_stat[port].near++;
        }
        b.burst_shots--;
        if (!charge_shot) {
            b.fire_hold = updates(0.07f);
            b.fire_wait = updates(k.fire_gap * (0.7f + 0.6f * rnd(b)));
        }
    }
    const bool hold_fire = b.fire_hold || b.charging || (hunts && gun.rapid && could_fire);

    // Hit: the better skills roll away at once (the opponent's lock then needs more lead than
    // the game allows, free-aim.md), to the other side than the last roll.
    {
        const int hp = health(me);
        if (b.hit_hp > 0 && hp < b.hit_hp && hp > 0 && engage && b.unstick == 0 && b.dodge_wait == 0 && rnd(b) < k.dodge) {
            b.dodge_dir = -b.dodge_dir;
            b.dodge_hold = updates(0.25f);
            b.dodge_wait = updates(k.roll_gap * (0.6f + 0.8f * rnd(b)));
            b.strafe_dir = b.dodge_dir, b.strafe_wait = updates(1.0f);
            b.aim_hold = 0;
        }
        b.hit_hp = hp;
        // The opponent locks on (its lock entry, as its red reticle on the split screen): after
        // the skill's reaction delay, the same chance to roll. A roll makes the lock need more
        // lead than the game allows, so the shot flies straight.
        const uint32_t their = target >= 0 ? peek(kLocks + kLockStride * target) : 0xFFFFFFFFu;
        if (their != 0 && their != 0xFFFFFFFFu && engage) {
            const int before = b.their_lock;
            b.their_lock += dt;
            const int at = updates(k.react + 0.05f);
            if (before < at && b.their_lock >= at && b.unstick == 0 && b.dodge_hold == 0 && b.dodge_wait == 0 && rnd(b) < k.dodge) {
                b.dodge_dir = -b.dodge_dir;
                b.dodge_hold = updates(0.25f);
                b.dodge_wait = updates(k.roll_gap * (0.6f + 0.8f * rnd(b)));
                b.strafe_dir = b.dodge_dir, b.strafe_wait = updates(1.0f);
                b.aim_hold = 0;
            }
        } else {
            b.their_lock = 0;
        }
    }

    // Pitch: the stick that pitches pushes in proportion to the error. Which way up is depends
    // on the profile's Invert Y (YES for the Guest: up aims down), so the bot learns it from how
    // the pitch answered its last push.
    float lift = 0.0f;
    if (target >= 0 && std::fabs(pitch_err) > (air ? 0.7f : 2.0f) && b.unstick == 0) {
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
        if (hold_fire) p.buttons |= PAD_R, p.trig_r = 255;
        break;
    case Controls::RButtonRun:  // the stick turns and pitches, R runs forward, A shoots
        p.stick_x = axis(turn);
        p.stick_y = axis(lift);
        if (forward > 40.0f) p.buttons |= PAD_R, p.trig_r = 255;
        if (hold_fire) p.buttons |= PAD_A;
        break;
    default:  // Single Stick, the Guest's: the stick turns and walks, R + the stick aims, L + the stick rolls, A shoots
        // In range with the pitch off: hold R a moment and aim with the stick (it stops walking).
        if (target >= 0 && b.aim_hold == 0 && b.unstick == 0 && b.dodge_hold == 0 && forward <= 40.0f && !beside &&
            std::fabs(pitch_err) > (air ? 1.0f : 4.0f) && std::fabs(err) < 30.0f)
            b.aim_hold = updates(0.35f);
        if (b.aim_hold) {
            p.buttons |= PAD_R;
            p.trig_r = 255;
            p.stick_x = axis(turn);
            p.stick_y = axis(lift);
            b.last_lift = lift;
        } else {
            b.last_lift = 0.0f;
            // Not while it has a shot: the pilot cannot turn during a roll, nor for about 0.45 s
            // after it (#205), so a roll costs the bot its aim for most of a second.
            if (side != 0.0f && b.dodge_wait == 0 && b.unstick == 0 && !fire) {
                b.dodge_hold = updates(0.25f);
                b.dodge_wait = updates(k.roll_gap * (0.6f + 0.8f * rnd(b)));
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
        if (hold_fire) p.buttons |= PAD_A;
        break;
    }
    if (game_mode::controls_of(port) != Controls::SingleStick && game_mode::controls_of(port) != Controls::Unknown)
        b.last_lift = lift;
    if (b.jump_hold) p.buttons |= PAD_Y;
    if (get_in) p.buttons = PAD_Z, b.jump_hold = 0;
    // Change weapons: to a picked weapon with ammo left when it may use it, back toward the
    // blaster when it should not (each push goes to the next weapon). Only Single Stick has the
    // C-stick free for that.
    b.switch_wait = std::max(0, b.switch_wait - dt);
    if (b.switch_hold) {
        b.switch_hold = std::max(0, b.switch_hold - dt);
        p.cstick_x = axis(100.0f);
    } else if (b.switch_wait == 0 && game_mode::controls_of(port) == Controls::SingleStick && want >= 0 && want != hand &&
               !changes_weapon(me)) {
        b.switch_hold = updates(0.1f);
        b.switch_wait = updates(hunts ? 0.5f : 1.0f);
        p.cstick_x = axis(100.0f);
    }

    if (g_stats && b.moved && health(me) > 0) {
        Stats& st = g_stat[port];
        const Vec& was = b.stat_pos;
        const float speed = std::hypot(pos.x - was.x, pos.z - was.z) * fps / (float)std::max(1, dt);
        b.stat_pos = pos;
        st.fight += engage, st.item += goal.kind == Goal::Item, st.still += speed < 3.0f;
        const bool seen = target >= 0 && b.sight && reach3 < kLockRange;
        st.walk_sight += seen && !engage;
        st.off_aim += seen && !could_fire && b.dodge_hold == 0, st.rolling += seen && b.dodge_hold > 0;
        const uint32_t p1 = peek(kPlayers);
        if (port != 0 && game_mode::of_player(0) != Mode::None) {
            const Vec q = pilot_pos(p1);
            st.near_p1 += std::hypot(q.x - pos.x, q.y - pos.y, q.z - pos.z) < kLockRange;
        }
    }

    if (g_log && b.log_wait == 0) {
        b.log_wait = updates(0.5f);
        fprintf(stderr,
                "[bots] frame %u stage %d port %d pos %.1f %.1f %.1f yaw %.0f target %d at %.1f %.1f %.1f dist %.1f err %.1f "
                "pitch %.1f lock %08X pad %04X %02X %02X | %s goal %d next %.1f %.1f %.1f%s%s left %.1f found %d sight %d "
                "cells %d rays %d | hp %d weapons %08X hand %08X want %d picked %d rounds %d\n",
                frame, versus_stage(), port + 1, pos.x, pos.y, pos.z, yaw, target + 1, aim.x, aim.y, aim.z, target >= 0 ? best : 0.0f, err,
                pitch_err, peek(kLocks + kLockStride * port), p.buttons, p.stick_x, p.stick_y,
                engage ? "fight" : nav ? "walk" : "blind", (int)goal.kind, route.next.x, route.next.y, route.next.z,
                route.jump ? " jump" : "", route.drop ? " drop" : "", route.left, route.found, route.sight, route.cells,
                route.rays, health(me), peek(me + kPilotWeapons), peek(me + kPilotHand), want, picked_weapons(me), ammo_sum(me));
    }
    b.out = p;
}

int g_assigned;  // bots given a port in this update
// The versus session's CPU players: the setting when the versus menus open, then player 1's
// R and L on Select Player. 0 outside a session.
int g_cpus = 0;
int g_cpus_setting = -1;  // the setting g_cpus last took, to follow a change made in the menu
uint16_t g_p1_held = 0;   // player 1's buttons as the guest last read them
bool g_had_bots = false;
std::atomic<uint8_t> g_bot_ports_shared{0};  // g_bot_ports, for other threads (cpu_screens.cpp)

int versus_players() {
    const int n = (int)((peek(kVersusPlayers & ~3u) >> (24 - 8 * (kVersusPlayers & 3))) & 0xFF);
    return std::clamp(n, 2, 4);
}
// Panels on Select Player with no controller: the most CPU players that can join.
int free_panels() {
    int n = 0;
    for (int port = 1; port < versus_players(); port++)
        if (!(g_taken >> port & 1)) n++;
    return n;
}

void stats_print(const char* when) {
    const uint32_t frame = gx::g_frames_submitted.load();
    for (int i = 0; i < 4; i++) {
        const Stats& s = g_stat[i];
        if (s.pilot == 0) continue;
        const bool bot = (g_bot_ports >> i & 1) || (i == 0 && g_p1_bot);
        fprintf(stderr,
                "[botstats] %s frame %u player %d %s skill %d shots %d blind %d near %d locked %d hits %d damage %d kills %d "
                "deaths %d ttk %.1f taken %d taken_damage %d updates %d at_person %d shots_person %d in_sight %d on_body %d "
                "fight %d item %d still %d walk_sight %d off_aim %d rolling %d near_p1 %d ride %d ride_taken %d ride_damage %d ride_lost %d ride_shots %d\n",
                when, frame, i + 1, bot ? "bot" : "person", skill_index(i), s.shots, s.blind, s.near, s.locked, s.hits, s.damage, s.kills,
                s.deaths, s.kills ? (float)s.kill_frames / (float)s.kills / 60.0f : 0.0f, s.taken, s.taken_damage, s.updates, s.at_person,
                s.shots_person, s.in_sight, s.on_body, s.fight, s.item, s.still, s.walk_sight, s.off_aim, s.rolling, s.near_p1, s.ride,
                s.ride_taken, s.ride_damage, s.ride_lost, s.ride_shots);
    }
    fflush(stderr);
}

// Once a frame (SFASSAULT_BOT_STATS): health drops, deaths and who caused them.
void stats_update() {
    static uint32_t last = 0, print_at = 0;
    // GCN_EXIT_AT_FRAME ends the process without atexit handlers: print the last line before.
    static const uint32_t exit_at = getenv("GCN_EXIT_AT_FRAME") ? (uint32_t)atol(getenv("GCN_EXIT_AT_FRAME")) : 0;
    const uint32_t frame = gx::g_frames_submitted.load();
    if (frame == last) return;
    last = frame;
    static bool ended = false;
    if (exit_at && frame + 3 >= exit_at && !ended) stats_print("end"), ended = true;
    // The hits on a vehicle: its health is the s16 at +0xEA (cheats.md).
    for (int i = 0; i < 4; i++) {
        const Mode m = game_mode::of_player(i);
        Stats& s = g_stat[i];
        const uint32_t ride = m == Mode::Arwing || m == Mode::Landmaster ? peek(peek(kPlayers + kPlayerStride * i) + kPilotRide) : 0;
        const int hp = ride ? ride_health(ride) : 0;
        if (ride) s.ride++;
        if (ride && ride == s.ride_obj && hp < s.ride_hp) s.ride_taken++, s.ride_damage += s.ride_hp - std::max(0, hp), s.ride_lost += hp <= 0;
        s.ride_obj = ride, s.ride_hp = hp;
    }
    int active[4], n = 0;
    for (int i = 0; i < 4; i++)
        if (game_mode::of_player(i) == Mode::OnFoot && !(i == 0 && g_ignore_p1)) active[n++] = i;
    for (int j = 0; j < n; j++) {
        const int i = active[j];
        Stats& s = g_stat[i];
        const uint32_t pilot = peek(kPlayers + kPlayerStride * i);
        const int hp = health(pilot);
        if (pilot != s.pilot) {
            if (g_log && s.pilot) fprintf(stderr, "[botstats] frame %u player %d: new pilot (hp %d before)\n", frame, i + 1, s.hp);
            s.pilot = pilot, s.hp = hp, s.life_from = frame;
            continue;
        }
        const int by = n == 2 ? active[1 - j] : -1;
        if (hp < s.hp && s.hp > 0) {
            s.taken++, s.taken_damage += s.hp - hp;
            if (by >= 0) g_stat[by].hits++, g_stat[by].damage += s.hp - hp;
            if (hp == 0) {
                s.deaths++;
                if (by >= 0) g_stat[by].kills++, g_stat[by].kill_frames += frame - s.life_from;
                if (g_log) fprintf(stderr, "[botstats] frame %u player %d: down\n", frame, i + 1);
            }
        } else if (hp > s.hp && s.hp == 0) {
            s.life_from = frame;
        }
        s.hp = hp;
    }
    if (n >= 2 && frame >= print_at) {
        if (print_at) stats_print("at");
        print_at = frame + 600;
    }
}

// Once an update, at port 1's turn: the session, and player 1's R and L on Select Player.
void session() {
    if (g_stats) stats_update();
    g_assigned = 0;
    g_taken = g_taken_next, g_taken_next = 0;
    g_bot_ports = g_bot_ports_next, g_bot_ports_next = 0;
    g_bot_ports_shared.store(g_bot_ports, std::memory_order_relaxed);
    const bool was = g_versus;
    if (netplay::wanted()) {
        g_versus = false;
        g_result = VersusResult();
    } else {
        g_menu = versus_menu();
        g_result = g_versus && g_cpus > 0 ? versus_result() : VersusResult();
        if (g_menu.present) g_versus = true;
        else if (game_mode::front_end() != game_mode::FrontEnd::Other) g_versus = false;
    }
    static const bool quits = g_stats && !strcmp(getenv("SFASSAULT_BOT_STATS"), "quit");
    if (quits && g_result.task) {
        stats_print("end");
        std::_Exit(0);
    }
    const int setting = s_count.get();
    if (!g_versus) g_cpus = 0, g_cpus_setting = -1;
    else if (!was || setting != g_cpus_setting) g_cpus = setting, g_cpus_setting = setting;
    const uint16_t held = pad_polled(0).buttons;
    const uint16_t pressed = held & (uint16_t)~g_p1_held;
    g_p1_held = held;
    if (g_versus && g_menu.select_player && (pressed & (PAD_R | PAD_L))) {
        // A count above the free panels (from the setting) acts from what the panels show.
        const int room = free_panels(), shown = std::min(g_cpus, room);
        if ((pressed & PAD_R) && shown < room) g_cpus = shown + 1;
        else if ((pressed & PAD_L) && !(pressed & PAD_R) && shown > 0) g_cpus = shown - 1;
        if (g_log) fprintf(stderr, "[bots] frame %u: %d CPU players (%d free panels)\n", gx::g_frames_submitted.load(), g_cpus, room);
    }
    if (g_log && g_menu.select_player) {
        static int last[4] = {-1, -1, -1, -1};
        for (int i = 0; i < 4; i++) {
            const int s = panel_step(i);
            if (s != last[i]) fprintf(stderr, "[bots] frame %u: player %d step %d\n", gx::g_frames_submitted.load(), i + 1, s), last[i] = s;
        }
    }
    // Forget the map in the menus between matches: the next match may be on another stage.
    // Not watched when no bots play, so that the setting at 0 changes nothing.
    const bool bots = g_versus && g_cpus > 0;
    if ((bots && g_menu.present) || (!bots && g_had_bots)) bot_nav::reset();
    g_had_bots = bots;
}

// SFASSAULT_BOT_P1_PADS: the lines of channel 0 of an input log, as "poll frame chan connected
// buttons stick_x stick_y cstick_x cstick_y trig_l trig_r tick" (the pad in hex).
struct PadLine {
    uint32_t frame;
    PadState pad;
};
bool played_pad(uint32_t frame, PadState& p) {
    static const std::vector<PadLine> lines = [] {
        std::vector<PadLine> v;
        const char* path = getenv("SFASSAULT_BOT_P1_PADS");
        FILE* f = path ? fopen(path, "r") : nullptr;
        if (!f) return v;
        char line[256];
        while (fgets(line, sizeof line, f)) {
            unsigned poll, at, chan, on, w[7];
            if (sscanf(line, "%u %u %u %u %x %x %x %x %x %x %x", &poll, &at, &chan, &on, &w[0], &w[1], &w[2], &w[3], &w[4], &w[5], &w[6]) != 11 ||
                chan != 0)
                continue;
            PadLine l;
            l.frame = at;
            l.pad.connected = on != 0;
            l.pad.buttons = (uint16_t)w[0];
            l.pad.stick_x = (uint8_t)w[1], l.pad.stick_y = (uint8_t)w[2], l.pad.cstick_x = (uint8_t)w[3], l.pad.cstick_y = (uint8_t)w[4];
            l.pad.trig_l = (uint8_t)w[5], l.pad.trig_r = (uint8_t)w[6];
            v.push_back(l);
        }
        fclose(f);
        return v;
    }();
    auto it = std::upper_bound(lines.begin(), lines.end(), frame, [](uint32_t a, const PadLine& l) { return a < l.frame; });
    if (it == lines.begin()) return false;
    p = (it - 1)->pad;
    return true;
}

void filter(int port, PadState& p) {
    if (port < 0 || port > 3) return;
    if (port == 0) session();
    static const bool pads = getenv("SFASSAULT_BOT_P1_PADS") != nullptr;
    if (port == 0 && pads && g_versus && game_mode::of_player(0) != Mode::None && played_pad(gx::g_frames_submitted.load(), p)) return;
    // A test bot on port 1 (SFASSAULT_BOT_P1), in the match only.
    if (port == 0 && g_p1_bot && g_versus && !netplay::wanted() && game_mode::of_player(0) != Mode::None) {
        Bot& b = g_bots[0];
        const uint32_t frame = gx::g_frames_submitted.load();
        if (!b.started) {
            b = Bot();
            b.started = true;
            b.rng = 0x9E3779B9u * 7u;
            b.frame = frame;
            b.out.connected = true;
        }
        if (frame != b.frame) {
            decide(0, b, frame, (int)std::min<uint32_t>(frame - b.frame, 8));
            b.frame = frame;
        }
        p = b.out;
        return;
    }
    if (port > 0 && p.connected) g_taken_next |= (uint8_t)(1u << port);
    // A CPU removed on Select Player first steps its panel back to the profile with B, so
    // that the panel is empty again, as one that nobody joined. The game leaves a panel as it
    // is when its controller goes.
    if (port > 0 && !p.connected && g_assigned >= g_cpus && g_versus && !netplay::wanted() && g_bots[port].started &&
        g_menu.select_player) {
        Bot& b = g_bots[port];
        const uint32_t frame = gx::g_frames_submitted.load();
        if (frame != b.frame) {
            const int dt = (int)std::min<uint32_t>(frame - b.frame, 8);
            const float fps = frame_rate::target() ? (float)frame_rate::target() : 60.0f;
            b.frame = frame;
            b.out = PadState();
            b.out.connected = true;
            b.leave_hold = std::max(0, b.leave_hold - dt);
            b.leave_wait = std::max(0, b.leave_wait - dt);
            b.leave_time += dt;
            const int step = panel_step(port);
            // B only on a step that it takes back, never on the profile; held a moment (a
            // press of one update was not taken), then a pause.
            // It lets go once the step changes, so that B is never held on the profile.
            if (step != b.leave_from) b.leave_hold = 0;
            if (b.leave_wait == 0 && (step == 3 || step == 8 || step == 10 || step == 11 || step == 12)) {
                b.leave_hold = std::max(1, (int)std::lround(0.1f * fps));
                b.leave_wait = (int)(0.5f * fps);
                b.leave_from = step;
            }
            if (b.leave_hold) b.out.buttons = PAD_B;
            if ((step <= 1 && b.leave_hold == 0 && b.leave_wait < (int)(0.3f * fps)) || b.leave_time > (int)(4.0f * fps)) {
                if (g_log) fprintf(stderr, "[bots] frame %u port %d: left (step %d)\n", frame, port + 1, step);
                b.started = false;
                bot_nav::request(port, {});
                return;
            }
        }
        p = b.out;
        return;
    }
    if (port == 0 || p.connected || g_assigned >= g_cpus || !g_versus || netplay::wanted()) {
        if (port > 0 && g_bots[port].started) {
            g_bots[port].started = false;
            bot_nav::request(port, {});
        }
        return;
    }
    g_assigned++;
    g_bot_ports_next |= (uint8_t)(1u << port);
    Bot& b = g_bots[port];
    const uint32_t frame = gx::g_frames_submitted.load();
    b.leave_hold = 0, b.leave_wait = 0, b.leave_time = 0;  // added again while it stepped back
    if (!b.started) {
        b = Bot();
        b.started = true;
        b.rng = 0x9E3779B9u * (uint32_t)(port + 1);
        b.frame = frame;
        b.out.connected = true;
        if (g_log) fprintf(stderr, "[bots] frame %u port %d: bot (%s)\n", frame, port + 1, kSkillNames[skill_index(port)]);
    }
    if (frame != b.frame) {
        decide(port, b, frame, (int)std::min<uint32_t>(frame - b.frame, 8));
        b.frame = frame;
    }
    p = b.out;
}

// SFASSAULT_TEST_RIDE (see the top), with either stick layout of the game.
void ride_test(int port, PadState& p) {
    static int kind = 0;
    static uint32_t from = 0;
    static const bool on = getenv("SFASSAULT_TEST_RIDE") && sscanf(getenv("SFASSAULT_TEST_RIDE"), "%d,%u", &kind, &from) == 2;
    static float way[4];
    static int ways = on ? std::max(0, sscanf(getenv("SFASSAULT_TEST_RIDE"), "%*d,%*u,%f,%f,%f,%f", &way[0], &way[1], &way[2], &way[3])) / 2 : 0;
    static int at_way = 0;
    static bool done = false;
    const uint32_t frame = gx::g_frames_submitted.load();
    if (!on || done || port != netplay::port_of_channel(netplay::wanted() ? netplay::player() : 0) || frame < from) return;
    const int player = game_mode::player_of_port(port);
    const Mode m = game_mode::of_player(player);
    if (m == Mode::Arwing || m == Mode::Landmaster) {
        done = true;
        fprintf(stderr, "[ride] player %d is in: %s (frame %u)\n", player + 1, game_mode::name(m), frame);
        return;
    }
    if (m != Mode::OnFoot) return;
    const uint32_t pilot = peek(kPlayers + kPlayerStride * (uint32_t)player);
    const Vec pos = pilot_pos(pilot);
    const float yaw = (float)(int16_t)(peek(pilot + kPilotAngles) & 0xFFFF) * (360.0f / 65536.0f);
    bot_vehicle::Vehicle v[16];
    const int n = bot_vehicle::free_ones(v, 16);
    const bot_vehicle::Vehicle* best = nullptr;
    float d = 1e9f;
    for (int i = 0; i < n; i++) {
        const float far = std::hypot(v[i].x - pos.x, v[i].z - pos.z);
        if (v[i].kind == kind && far < d) d = far, best = &v[i];
    }
    static uint32_t said = 0, still_since = 0, unstick_until = 0, z_from = 0;
    static Vec still;
    const float fps = frame_rate::target() ? (float)frame_rate::target() : 60.0f;
    if (!best) return;
    float to_x = best->x, to_z = best->z;
    if (at_way < ways) {
        to_x = way[2 * at_way], to_z = way[2 * at_way + 1], d = std::hypot(to_x - pos.x, to_z - pos.z) + 11.0f;
        if (d < 14.0f) at_way++;
    }
    float steer = std::atan2(to_x - pos.x, to_z - pos.z) * kDegrees - yaw;
    steer = std::remainder(steer, 360.0f);
    if (frame - said >= (uint32_t)fps * 2)
        said = frame, fprintf(stderr, "[ride] frame %u: player %d at %.1f %.1f %.1f, %.1f units away, %.1f up, %.0f degrees to turn\n",
                              frame, player + 1, pos.x, pos.y, pos.z, d, best->y - pos.y, steer);
    // Stuck for half a second: jump, and go to one side for a moment.
    if (std::hypot(pos.x - still.x, pos.z - still.z) > 1.0f || std::fabs(steer) > 40.0f) still = pos, still_since = frame;
    if (frame - still_since > (uint32_t)(0.5f * fps) && d > 11.0f) unstick_until = frame + (uint32_t)(0.7f * fps), still_since = frame;
    const bool unstick = frame < unstick_until;
    const float turn = unstick ? 70.0f : std::fabs(steer) > 1.5f ? (steer > 0 ? -1.0f : 1.0f) * std::min(100.0f, 12.0f + std::fabs(steer) * 3.0f) : 0.0f;
    // The game offers the ride within 10 units, while the vehicle is in the view: stop beside it, not on it.
    const float ahead = unstick || (std::fabs(steer) < 40.0f && d > 8.0f) ? 100.0f : d < 6.0f ? -60.0f : 0.0f;
    const bool dual = game_mode::controls_of(player) == game_mode::Controls::DualStick;
    p.stick_x = (uint8_t)std::lround(128.0f + (dual ? 0.0f : turn));
    p.cstick_x = (uint8_t)std::lround(128.0f + (dual ? turn : 0.0f));
    p.stick_y = (uint8_t)std::lround(128.0f + ahead);
    p.cstick_y = 128;
    if (dual) {  // Aiming = Modern makes the C-stick from the controller's own right stick, after this
        input_ports::Raw r;
        input_ports::raw(port, r);
        r.pad = true, r.rx = turn / 100.0f, r.ry = 0.0f;
        input_ports::set_raw(port, r);
    }
    if (unstick) p.buttons |= PAD_Y;
    if (game_mode::vehicle_in_reach(player) && frame - z_from > (uint32_t)(0.6f * fps)) z_from = frame;
    if (z_from && frame - z_from < (uint32_t)(0.1f * fps)) p.buttons |= PAD_Z;
}

const bool g_added = (input_ports::add_filter(filter), input_ports::add_filter(ride_test), true);

// The tags on Select Player, in the guest picture's pixels (640 x 448). The panels are 152
// wide, from y 63 to 407: the header (Player N) at the top, under it the row that shows the
// profile's name once chosen, then the box with the choices and the character. Their left
// edges for 2, 3 and 4 players were measured in frame dumps.
constexpr float kPanelLeft[3][4] = {{114, 379}, {49, 244, 436}, {12, 167, 323, 478}};
constexpr float kPanelWidth = 152, kNameRow = 100, kTagRow = 133, kFootRow = 393;
constexpr uint32_t kPlayerColor[4] = {0xFFD02018, 0xFF2850E0, 0xFFE8D020, 0xFF20C040};

// What player 1 presses for GameCube `control` ("R", "L"), from the keyboard or controller
// used last and as it is mapped now; else the GameCube's name.
std::string p1_button(const char* control) {
    const std::string name = input_ports::prompt(0, control);
    return name.empty() ? control : name;
}

void cpu_labels(std::vector<menu::Label>& out) {
    if (!g_versus || !g_menu.select_player || netplay::wanted()) return;
    const int n = versus_players();
    int free_port = -1, last_bot = -1;
    for (int port = 1; port < n; port++) {
        if (g_bot_ports >> port & 1) last_bot = port;
        // The next free panel, once empty: a panel that a removed CPU left keeps its choices
        // until it has stepped back to the profile.
        else if (!(g_taken >> port & 1) && free_port < 0) free_port = panel_step(port) == 1 ? port : 0;
    }
    auto centre = [&](int port) { return kPanelLeft[n - 2][port] + kPanelWidth / 2; };
    for (int port = 1; port < n; port++) {
        if (!(g_bot_ports >> port & 1)) continue;
        menu::Label l;
        l.x = centre(port), l.y = kTagRow, l.size = 15;
        l.text = std::string("CPU - ") + kSkillNames[skill_index(port)];
        l.back = 0xD8101820u, l.edge = kPlayerColor[port];
        out.push_back(l);
    }
    menu::Label hint;
    hint.size = 11, hint.color = 0xFFD0D0D0u, hint.back = 0xB0000000u;
    if (free_port > 0) {
        hint.x = centre(free_port), hint.y = kNameRow, hint.text = p1_button("R") + ": add CPU";
        out.push_back(hint);
    }
    if (last_bot >= 0) {
        hint.x = centre(last_bot), hint.y = kFootRow, hint.text = p1_button("L") + ": remove CPU";
        out.push_back(hint);
    }
}
const bool g_labels_added = (menu::labels(cpu_labels), true);

}  // namespace

// The ports (bits) that bots played at the last update: cpu_screens.cpp. Any thread.
uint8_t sfa_versus_bot_ports() { return g_bot_ports_shared.load(std::memory_order_relaxed); }
