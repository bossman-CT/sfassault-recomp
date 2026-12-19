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
//   jumps and drops where the path says. With the opponent in sight on its own level it fights
//   as before: it pitches its aim at the opponent, keeps a middle range, dodges to the side,
//   and shoots when its aim is close. When it does not move, or gets no closer on its path,
//   it tells bot_nav, which closes that step. With a picked weapon it shoots that weapon (on
//   Single Stick a push of the C-stick goes to it). In a vehicle, paused, or with no pilot it
//   holds the pad neutral. It plays with the controller setting of its profile (Guest: Single
//   Stick).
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
#include "bot_nav.h"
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
                          "joins Select Player by itself. Bots fight on foot only: they find their way round the "
                          "stage and pick up weapons, but do not use vehicles. Off in online play. 0 plays as the "
                          "original until you add one.");
auto& s_skill = settings::choice("game.bot_skill", "Game/Versus", "Bot skill", {"Easy", "Normal", "Hard"}, 2)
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
    float fire_cone;  // degrees: shoots when its aim is this close
    float turn_gain;  // stick units per degree of aim error
    float item_range;  // units: the farthest item it goes for
    float weak;        // health, as a part of full, below which it goes for items
};
constexpr Skill kSkills[3] = {
    {0.50f, 10.0f, 1.10f, 14.0f, 2.0f, 25.0f, 0.25f},  // Easy
    {0.25f, 5.0f, 0.55f, 9.0f, 3.0f, 40.0f, 0.4f},     // Normal
    {0.10f, 1.5f, 0.30f, 6.0f, 4.0f, 55.0f, 0.5f},     // Hard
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
    int heal_type = 0, heal_hp = 0, heal_check = 0;  // an item it took: did its health go up?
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

// Where the bot goes: to its opponent, or to an item.
struct Goal {
    enum Kind { None, Opponent, Item } kind = None;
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
// blaster hit). The word at +0x630 is the weapons: byte +0x632 the slots in use (1: the
// blaster only), byte +0x633 the item type of the latest pickup. The u16s at +0x21C..+0x226
// hold the ammo of the picked weapons (the blaster's, at +0x218, is 0xFFFF). Byte +0x201 is
// 0 while the blaster is in hand (byte +0x200 keeps the last picked weapon's for a while). A pickup does not always put the new weapon in hand: on
// Single Stick a push of the C-stick goes to the next weapon.
constexpr uint32_t kPilotHealth = 0xDC, kPilotWeapons = 0x630, kPilotHand = 0x200, kPilotAmmo = 0x21C;
constexpr int kFullHealth = 600;
int health(uint32_t pilot) { return (int)(peek(pilot + kPilotHealth) & 0xFFFF); }
int weapon_slots(uint32_t pilot) { return (int)((peek(pilot + kPilotWeapons) >> 8) & 0xFF); }
bool blaster_in_hand(uint32_t pilot) { return ((peek(pilot + kPilotHand) >> 16) & 0xFF) == 0; }
bool has_ammo(uint32_t pilot) {
    for (uint32_t a = kPilotAmmo; a < kPilotAmmo + 12; a += 4)
        if (peek(pilot + a)) return true;
    return false;
}

// Which item types heal: -1 not known yet, 0 no, 1 yes. The bots learn it when they take an
// item: a type heals when the taker's health goes up within a second.
int8_t g_heals[0x41];
bool g_heals_set = false;

// Where the bot goes: to an item when it has only the blaster (any item), or when it is weak
// (an item of a type that heals, or that it has not tried yet), else to its opponent. It keeps
// the item it picked until the item goes (taken), or it gives up on it (12 s, or no way to it
// for 4 s). An item that it gave up on it leaves alone.
Goal choose_goal(int port, Bot& b, const Skill& k, uint32_t me, const Vec& pos, bool has_target, const Vec& aim, float best,
                 const bot_nav::Route& route, int dt, float fps) {
    if (!g_heals_set) std::fill(std::begin(g_heals), std::end(g_heals), (int8_t)-1), g_heals_set = true;
    Goal g;
    if (has_target) g.kind = Goal::Opponent, g.at = aim;
    const int hp = health(me);
    if (b.heal_check > 0) {
        b.heal_check = std::max(0, b.heal_check - dt);
        if (hp > b.heal_hp) g_heals[b.heal_type] = 1, b.heal_check = 0;
        else if (b.heal_check == 0 && g_heals[b.heal_type] < 0) g_heals[b.heal_type] = 0;
    }
    Item list[64];
    const int n = items(list, 64);
    int cur = -1;
    for (int i = 0; i < n; i++)
        if (list[i].obj == b.item_goal) cur = i;
    if (cur < 0 && b.item_goal) {
        if (g_log)
            fprintf(stderr, "[bots] port %d: item %08X gone (%s)\n", port + 1, b.item_goal, b.item_close ? "taken" : "away");
        if (b.item_close) b.heal_type = b.item_type, b.heal_hp = hp, b.heal_check = (int)fps;
        b.item_goal = 0;
    }
    const bool want_weapon = weapon_slots(me) <= 1;
    const bool weak = hp < (int)(k.weak * (float)kFullHealth);
    // An opponent close by and in sight: fight first, unless weak.
    const bool busy = has_target && b.sight && best < kNear && !weak;
    if (!(want_weapon || weak) || busy) {
        b.item_goal = 0;
        return g;
    }
    auto wanted = [&](const Item& it) {
        if (want_weapon) return true;
        return g_heals[std::clamp(it.type, 0, 0x40)] != 0;
    };
    auto given_up = [&](uint32_t o) {
        for (uint32_t d : b.items_done)
            if (d == o) return true;
        return false;
    };
    // The clock runs once the bot can move (not in the countdown).
    if (b.moved) b.item_time += dt;
    b.item_noway = cur >= 0 && !route.found && b.moved ? b.item_noway + dt : 0;
    b.item_close = false;
    if (cur >= 0 && !wanted(list[cur])) cur = -1;
    if (cur >= 0) {
        b.item_close = std::hypot(list[cur].at.x - pos.x, list[cur].at.z - pos.z) < 4.5f;
        if (b.item_time > (int)(12.0f * fps) || b.item_noway > (int)(4.0f * fps)) {
            if (g_log) fprintf(stderr, "[bots] port %d: gives up on item %08X\n", port + 1, list[cur].obj);
            b.items_done[b.items_count++ % 16] = list[cur].obj;
            cur = -1;
        }
    }
    if (cur < 0) {
        float near = 1e9f;
        for (int i = 0; i < n; i++) {
            const float h = std::hypot(list[i].at.x - pos.x, list[i].at.z - pos.z), dy = std::fabs(list[i].at.y - pos.y);
            if (!given_up(list[i].obj) && wanted(list[i]) && h < k.item_range && dy < 6.0f && h + 2.0f * dy < near) near = h + 2.0f * dy, cur = i;
        }
        b.item_goal = cur >= 0 ? list[cur].obj : 0;
        b.item_type = cur >= 0 ? list[cur].type : 0;
        b.item_time = 0, b.item_noway = 0;
        if (cur >= 0 && g_log)
            fprintf(stderr, "[bots] port %d: goes for item %08X type %d at %.1f %.1f %.1f (health %d, slots %d)\n", port + 1,
                    list[cur].obj, list[cur].type, list[cur].at.x, list[cur].at.y, list[cur].at.z, hp, weapon_slots(me));
    }
    if (cur >= 0) g.kind = Goal::Item, g.at = list[cur].at;
    return g;
}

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
    b.route_wait = std::max(0, b.route_wait - dt);
    b.siege = std::max(0, b.siege - dt);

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
        bot_nav::request(port, {});
        b.out = p;
        return;
    }

    const uint32_t me = peek(kPlayers + kPlayerStride * port);
    const Vec pos = pilot_pos(me);
    if (me != b.spawn_pilot) b.spawn_pilot = me, b.spawn = pos, b.moved = false;
    if (!b.moved && std::hypot(pos.x - b.spawn.x, pos.z - b.spawn.z) > 0.5f) b.moved = true;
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

    // The map (bot_nav.cpp): the way to the goal, and whether the opponent is in sight. The
    // answer comes from the bot's pilot's update on the guest thread, so it is an update old.
    const bot_nav::Route last_route = bot_nav::route(port);
    const Goal goal = choose_goal(port, b, k, me, pos, target >= 0, aim, best, last_route, dt, fps);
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
    // Fight where it stands: the opponent in sight, on about its level and in range, and no
    // item to fetch. Without a map answer, the old way: straight at it, with blind detours.
    if (b.goal_fails >= 4) b.siege = updates(15.0f), b.goal_fails = 0;
    if (target >= 0 && best < kNear) b.goal_fails = 0;
    // With no way to the opponent (up on a roof it cannot climb, say), it fights from the end
    // of the path, the nearest point it can reach.
    // So it does for a while after failing again and again to get to the opponent (the map
    // can be wrong about a jump).
    const bool stuck_below = (nav && !route.found && route.left < 4.0f) || (b.siege > 0 && goal.kind == Goal::Opponent);
    const bool engage = target >= 0 && goal.kind == Goal::Opponent &&
                        (!nav || stuck_below || (route.sight && std::fabs(aim.y - pos.y) < 4.0f && best < kFar));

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
        fire = best < kFireRange && std::fabs(err) < k.fire_cone && std::fabs(pitch_err) < 1.5f * k.fire_cone &&
               (!nav || route.sight);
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
        const float far = level ? kFar : kFarLevel, near = level ? kNear : kNearLevel;
        const bool approach = best > far && !stuck_below;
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
        b.route_wait = 0, b.route_wait_set = false, b.route_best = 0.0f, b.route_since = 0;
    } else if (nav) {
        // Walk the path: turn toward its next point, walk when facing it, jump where the step
        // climbs. It shoots on the way when the opponent is in sight and its aim happens to be
        // close.
        b.progress_wait = 0, b.fails = 0, b.progress_from = 0.0f, b.detour = 0, b.blind = 0;
        const float dx = route.next.x - pos.x, dz = route.next.z - pos.z;
        const float steer = std::hypot(dx, dz) > 0.3f ? wrap180(std::atan2(dx, dz) * kDegrees - yaw) : 0.0f;
        if (std::fabs(steer) > 1.5f) turn = (steer > 0 ? -1.0f : 1.0f) * std::min(80.0f, 12.0f + std::fabs(steer) * 3.0f);
        forward = std::fabs(steer) < 30.0f ? 80.0f : std::fabs(steer) < 60.0f ? 35.0f : 0.0f;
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
    const bool special_ok = target >= 0 && b.sight && reach3 > 25.0f && reach3 < 60.0f && std::fabs(aim.y - pos.y) < 3.0f;
    const bool special_bad = target >= 0 && (reach3 < 20.0f || std::fabs(aim.y - pos.y) > 5.0f);
    if (!blaster_in_hand(me) && !special_ok) fire = false;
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
    // Change weapons: to a picked weapon with ammo left when it may use it, back toward the
    // blaster when it should not (each push goes to the next weapon). Only Single Stick has the
    // C-stick free for that.
    b.switch_wait = std::max(0, b.switch_wait - dt);
    if (b.switch_hold) {
        b.switch_hold = std::max(0, b.switch_hold - dt);
        p.cstick_x = axis(100.0f);
    } else if (b.switch_wait == 0 && game_mode::controls_of(port) == Controls::SingleStick && weapon_slots(me) > 1 &&
               (blaster_in_hand(me) ? has_ammo(me) && special_ok : special_bad)) {
        b.switch_hold = updates(0.1f);
        b.switch_wait = updates(1.0f);
        p.cstick_x = axis(100.0f);
    }

    if (g_log && b.log_wait == 0) {
        b.log_wait = updates(0.5f);
        fprintf(stderr,
                "[bots] frame %u stage %d port %d pos %.1f %.1f %.1f yaw %.0f target %d at %.1f %.1f %.1f dist %.1f err %.1f "
                "pitch %.1f lock %08X pad %04X %02X %02X | %s goal %d next %.1f %.1f %.1f%s%s left %.1f found %d sight %d "
                "cells %d rays %d | hp %d weapons %08X hand %08X ammo %08X %08X %08X %08X\n",
                frame, versus_stage(), port + 1, pos.x, pos.y, pos.z, yaw, target + 1, aim.x, aim.y, aim.z, target >= 0 ? best : 0.0f, err,
                pitch_err, peek(kLocks + kLockStride * port), p.buttons, p.stick_x, p.stick_y,
                engage ? "fight" : nav ? "walk" : "blind", (int)goal.kind, route.next.x, route.next.y, route.next.z,
                route.jump ? " jump" : "", route.drop ? " drop" : "", route.left, route.found, route.sight, route.cells,
                route.rays, health(me), peek(me + kPilotWeapons), peek(me + kPilotHand), peek(me + 0x218), peek(me + 0x21C), peek(me + 0x220),
                peek(me + 0x224));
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
// Ports (bits) at the last update: those a controller or a script holds, and the bots'.
uint8_t g_taken = 0, g_taken_next = 0, g_bot_ports = 0, g_bot_ports_next = 0;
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

// Once an update, at port 1's turn: the session, and player 1's R and L on Select Player.
void session() {
    g_assigned = 0;
    g_taken = g_taken_next, g_taken_next = 0;
    g_bot_ports = g_bot_ports_next, g_bot_ports_next = 0;
    g_bot_ports_shared.store(g_bot_ports, std::memory_order_relaxed);
    const bool was = g_versus;
    if (netplay::wanted()) {
        g_versus = false;
    } else {
        g_menu = versus_menu();
        if (g_menu.present) g_versus = true;
        else if (game_mode::front_end() != game_mode::FrontEnd::Other) g_versus = false;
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

void filter(int port, PadState& p) {
    if (port < 0 || port > 3) return;
    if (port == 0) session();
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
        if (g_log) fprintf(stderr, "[bots] frame %u port %d: bot (%s)\n", frame, port + 1, s_skill.get() == 0 ? "easy" : s_skill.get() == 2 ? "hard" : "normal");
    }
    if (frame != b.frame) {
        decide(port, b, frame, (int)std::min<uint32_t>(frame - b.frame, 8));
        b.frame = frame;
    }
    p = b.out;
}

const bool g_added = (input_ports::add_filter(filter), true);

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
    static const char* const kSkillName[3] = {"Easy", "Normal", "Hard"};
    for (int port = 1; port < n; port++) {
        if (!(g_bot_ports >> port & 1)) continue;
        menu::Label l;
        l.x = centre(port), l.y = kTagRow, l.size = 15;
        l.text = std::string("CPU - ") + kSkillName[std::clamp(s_skill.get(), 0, 2)];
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
