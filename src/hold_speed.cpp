// Down to 60 when the PC cannot hold 120 (issue #312): Graphics > Display > Go to 60 if too slow, off
// by default. And one hint when the game runs in slow motion.
//
// The game makes one fixed step a frame. On a PC that is too slow, the runtime's clock follows the
// real time with jumps (clock_pace in gcn-recomp), but a jump makes no game frame: the frames that did
// not fit are lost, and the game runs in slow motion. At 120 it makes two to four times the frames of
// 60, so a PC can be too slow at 120 and fast enough at 60.
//
// The measure: each game frame stands for 1/target of a second. The sum of these over a second of real
// time is the game's speed. It counts only when the PC is the cause: the clock's shortfall
// (clock_shortfall_ns) explains half or more of the loss. The game's own slow frames leave no shortfall.
// The PC cannot hold the rate when 4 of the last 5 seconds are under kBad, or when the mean of the last
// 10 is under kPoor. A fast PC has short dips to 88% and a mean of about 95% (docs/dev/frame-rate.md).
// Only a running mission or match counts (game_mode::hud_shown): no menu, pause or loading.
//
// With the option on, the rate then goes to 60: every frame is a real game update, no interpolation.
// Where the game's own rate is 30 (on foot, four players), that is 2 times its rate. When 60 is too slow
// there too, it goes to the game's own rate, as with the 60 setting. The decision depends on the PC, so it is a setting of its own that the guest reads
// (graphics.frame_rate_held). It is in the input log at its frame, and a replay switches there. It is
// not in settings.txt and not in the menu. It ends only when the front end or a loading screen comes
// (the next match or mission), or when the player changes one of the two settings. After the player's
// change there is no new switch before the next match or mission. So it cannot go back and forth.
//
// 4-player matches run at 60 at most, unless the player picks Same as Frame rate: Graphics > Display >
// 4-player matches (issue #322). The players are the views the camera code sets up, so CPU players count,
// also with their screens hidden. Two latched settings decide it, so a replay has the same. Recordings made
// before this limit existed have no line for graphics.frame_rate_rules, which is 0 for them: no limit.
//
// Online play: nothing below here acts, except that limit. Both PCs need the same rate, and the setting starts as off.
//
// For testing: SFASSAULT_BRAKE_US=<us>[:<seconds>] makes every game frame of a running mission cost at
// least that much time on the guest thread, like a slow PC, from that many seconds of play on.
// SFASSAULT_SPEEDLOG=1 writes the speed of each second. SFASSAULT_SPEED_HINT=1 shows the hints in a
// --hidden run too.
#include "hold_speed.h"

#include "frame_rate.h"
#include "game_mode.h"
#include "input_log.h"
#include "menu.h"
#include "mmu.h"
#include "netplay.h"
#include "runtime.h"
#include "settings.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

namespace {

using Clock = std::chrono::steady_clock;

constexpr double kBad = 0.85;        // a second with less game time than this is bad
constexpr int kWindow = 5;           // seconds looked back for these
constexpr int kBadSeconds = 4;       // of them, bad: the PC cannot hold the rate
constexpr double kPoor = 0.90;       // nor when the mean of kLong seconds is under this
constexpr int kLong = 10;
constexpr double kSettle = 2.0;      // seconds of play not counted after a load or a change of rate
constexpr double kStall = 0.25;      // a longer frame is a stall (the menu, a load), not a slow frame
constexpr int kHintMs = 8000;

// Before s_drop: the menu then shows it below that option.
auto& s_four = settings::choice("graphics.four_player_rate", "Graphics/Display", "4-player matches", {"60", "Same as Frame rate"}, 0)
                   .help("For Frame rate 120: a versus match with four players, CPU players too, runs at 60. Few PCs hold "
                         "120 with four players, and the game runs in slow motion then. Same as Frame rate lets it run "
                         "at 120. The original runs it at 30. Online, the host's setting counts.")
                   .flags(settings::AffectsGuest);

auto& s_drop = settings::toggle("graphics.hold_speed", "Graphics/Display", "Go to 60 if too slow")
                   .help("For Frame rate 120: when this PC cannot hold 120 for some seconds, the game goes to 60 "
                         "for the rest of the match or mission, and tells you. If 60 is too slow too, it goes to "
                         "the original rate. Without it, the game runs in slow "
                         "motion then. The next match or mission starts at 120 again. No effect online.");

bool never() { return false; }
enum Held { Not = 0, At60 = 1, AtOwn = 2 };
auto& s_held = settings::choice("graphics.frame_rate_held", "Graphics/Display", "Held for now", {"No", "60", "Original"}, Not)
                   .help("Not a setting for players: the game sets it when Go to 60 if too slow acts.")
                   .flags(settings::AffectsGuest | settings::RunOnly)
                   .visible_if(never);

// 1 in every run of a build that has the limit for 4-player matches. A replay reads the recording's line,
// and 0, the default, where it has none.
auto& s_rules = settings::choice("graphics.frame_rate_rules", "Graphics/Display", "Rules", {"0", "1"}, 0)
                    .help("Not a setting for players: it tells a replay which rules the recording was made with.")
                    .flags(settings::AffectsGuest | settings::RunOnly)
                    .visible_if(never);
const bool g_rules_set = (s_rules.set(1), true);

// Whether a match with four players is limited to 60 now. The byte is the number of views the camera code
// set up: 2 to 4 in a match, 1 in a mission (cpu_screens.cpp).
bool four_limited() {
    uint32_t v = 0;
    return s_rules.get() == 1 && s_four.get() == 0 && vm_peek32(0x802A2CB0u, &v) && (v & 0xFF) == 4;
}

// graphics.frame_rate (frame_rate.cpp): 1 is 120.
settings::Setting* rate_setting() {
    static settings::Setting* s = settings::find("graphics.frame_rate");
    return s;
}

// ---- the hint, on the main thread ----

std::atomic<const char*> g_text{nullptr};  // waits for the screen, or is on it
const bool g_show_hidden = getenv("SFASSAULT_SPEED_HINT") != nullptr;

const char* hint() {
    static const char* shown;
    static Clock::time_point until;
    const char* text = g_text;
    if (!text) { shown = nullptr; return nullptr; }
    if (menu::unattended() && !g_show_hidden) { g_text = nullptr; return nullptr; }
    const auto now = Clock::now();
    if (text != shown) {  // the time starts when the screen first takes it
        shown = text;
        until = now + std::chrono::milliseconds(kHintMs);
    }
    if (now < until) return text;
    g_text.compare_exchange_strong(text, nullptr);
    return nullptr;
}
const bool g_hinted = (menu::hint(hint), true);

// Each text at most once a run.
void say(const char* text, bool& said) {
    if (said) return;
    said = true;
    fprintf(stderr, "[speed] hint: %s\n", text);
    g_text = text;
}

// ---- the measure, on the guest thread ----

const bool g_log = getenv("SFASSAULT_SPEEDLOG") != nullptr;

struct Meter {
    Clock::time_point last;
    bool started = false;
    double settle = kSettle;
    double host = 0, game = 0;       // this second so far
    uint64_t short_at = 0;           // clock_shortfall_ns at the last frame
    double lost = 0;                 // and what it grew by in this second
    double speeds[kLong] = {};       // of the last seconds, 1 where the PC was not the cause
    int seconds = 0;                 // how many of them there are since the reset
    uint32_t total = 0;

    void begin_second() { host = game = lost = 0; }
    void reset() {
        started = false;
        settle = kSettle;
        seconds = 0;
        begin_second();
    }
    // One game frame of a running mission. Whether the PC cannot hold the rate.
    bool frame(uint32_t frame, uint32_t target) {
        const auto now = Clock::now();
        const double dt = std::chrono::duration<double>(now - last).count();
        const uint64_t short_now = clock_shortfall_ns();
        const double short_dt = (double)(short_now - short_at) / 1e9;
        const bool first = !started;
        last = now, short_at = short_now, started = true;
        if (first || dt > kStall) return false;
        if (settle > 0) { settle -= dt; return false; }
        host += dt, game += 1.0 / target, lost += short_dt;
        if (host < 1.0) return false;
        const double speed = game / host;
        const bool pc = lost >= 0.5 * (host - game);
        speeds[seconds++ % kLong] = pc ? speed : 1.0;
        total++;
        if (g_log)
            fprintf(stderr, "[speed] frame %u second %u: %.1f%% of full speed at %u fps, PC late by %.0f ms%s\n", frame, total,
                    100.0 * speed, target, 1000.0 * lost, pc ? "" : ", not the PC's fault");
        begin_second();
        int bad = 0;
        for (int i = 1; i <= std::min(seconds, kWindow); i++) bad += speeds[(seconds - i) % kLong] < kBad;
        double sum = 0;
        for (double s : speeds) sum += s;
        return bad >= kBadSeconds || (seconds >= kLong && sum < kPoor * kLong);
    }
};
Meter g_meter;

// A screen between two matches or missions is loaded: the menus (m2.rel, module 6), a match's results
// (m3.rel, module 7), the loading screen and briefing (m5.rel, module 9), or m4.rel (module 8), which
// the game links with each of them and unlinks when the match or mission starts.
bool between() {
    uint32_t p = 0;
    if (!vm_peek32(0x800030C8u, &p)) return false;
    for (int n = 0; p && n < 64; n++) {
        uint32_t id = 0, next = 0;
        if (!vm_peek32(p, &id) || !vm_peek32(p + 4, &next)) return false;
        if (id >= 6 && id <= 9) return true;
        p = next;
    }
    return false;
}

void brake() {
    static const char* e = getenv("SFASSAULT_BRAKE_US");
    static const double us = e ? atof(e) : 0.0;
    static const double from = e && strchr(e, ':') ? atof(strchr(e, ':') + 1) : 0.0;
    if (!(us > 0) || !game_mode::hud_shown()) return;
    static Clock::time_point last;
    static double played;
    auto now = Clock::now();
    const double dt = std::chrono::duration<double>(now - last).count();
    if (dt < kStall) played += dt;
    if (played >= from) {
        const auto end = now + std::chrono::nanoseconds((int64_t)(us * 1000));
        if (us > 3000) std::this_thread::sleep_for(std::chrono::nanoseconds((int64_t)((us - 2000) * 1000)));
        while ((now = Clock::now()) < end) std::this_thread::yield();
    }
    last = Clock::now();
}

void on_frame(uint32_t frame) {
    brake();
    if (input_replay_active()) {
        // The log says when it is held. Play that goes on after the replay starts from there.
        if (s_held.value() != s_held.read()) s_held.set_value(s_held.read());
        g_meter.reset();
        return;
    }
    // A test at a forced rate, online play, and a run without a pace (--fast) are left alone.
    static const bool forced = getenv("SFASSAULT_FPS") != nullptr;
    if (forced || netplay::wanted() || netplay::active() || !clock_is_virtual() || !(clock_scale() > 0) || !rate_setting()) return;

    static bool players_choice;  // the player changed the rate while it was held: no switch until the next match
    static double last_rate = -1.0;
    static bool last_drop;
    static int last_four;
    const double rate = rate_setting()->value();
    const bool drop = s_drop.get();
    const int held = (int)s_held.value();
    const int four = (int)s_four.value();
    if (last_rate >= 0 && (rate != last_rate || drop != last_drop || four != last_four)) {
        if (held) {
            s_held.set(Not);
            players_choice = rate != last_rate || four != last_four;
            fprintf(stderr, "[speed] frame %u: the player changed the setting, no longer held\n", frame);
        }
        g_meter.reset();
    }
    last_rate = rate, last_drop = drop, last_four = four;

    if (between()) {
        if (held) {
            s_held.set(Not);
            fprintf(stderr, "[speed] frame %u: the match or mission is over, no longer held\n", frame);
        }
        players_choice = false;
        g_text = nullptr;
        g_meter.reset();
        return;
    }
    const uint32_t target = frame_rate::target();
    if (!target || !game_mode::hud_shown()) {
        g_meter.started = false;  // a pause: its frames do not count
        g_meter.begin_second();
        return;
    }
    if (!g_meter.frame(frame, target)) return;

    static bool said_held, said_own, said_120, said_60;
    const bool limited = four_limited();
    if (rate != 1.0 || (limited && !drop)) {
        say("Slow motion: this PC is too slow for these settings. In the menu (F1), Graphics > Rendering:\n"
            "set a lower Draw distance or Internal resolution.", said_60);
    } else if (!drop) {
        say("Slow motion: this PC cannot hold 120 fps here. In the menu (F1), Graphics > Display:\n"
            "set Frame rate to 60, or turn on Go to 60 if too slow.", said_120);
    } else if (!held && !limited && !players_choice) {
        s_held.set(At60);
        fprintf(stderr, "[speed] frame %u: this PC cannot hold 120, held at 60 until the next match or mission\n", frame);
        say("This PC cannot hold 120 fps here. The game now runs at 60 fps\nuntil the next match or mission.", said_held);
        g_meter.reset();
    } else if ((held == At60 || (!held && limited && !players_choice)) && step_scale() < 1.0) {  // above the game's own rate: one more step down
        s_held.set(AtOwn);
        fprintf(stderr, "[speed] frame %u: this PC cannot hold 60, held at the original rate until the next match or mission\n", frame);
        say("This PC cannot hold 60 fps here. The game now runs at its original\nframe rate until the next match or mission.", said_own);
        g_meter.reset();
    }
}

const bool g_hooked = (settings::on_guest_frame(on_frame), true);

}  // namespace

int hold_speed::top_fps() {
    switch (s_held.get()) {
    case At60: return 60;
    case AtOwn: return 0;
    default: return four_limited() ? 60 : 120;
    }
}
