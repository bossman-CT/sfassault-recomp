// Interface > Overlays > Speedrun timer (issue #228). Game time with a split at the end of each
// mission. The timing rule is in docs/dev/overlays.md. It reads the guest's memory only and
// changes nothing in it, so a run plays the same with the timer on or off. The state moves on
// the guest thread, from the guest's own frames and the virtual clock, so a replay of a
// recording gives the same splits each time.
//
// SFASSAULT_SPEEDRUN_LOG=<file> and SFASSAULT_SPEEDRUN_DUMP=<folder> are test aids: they write
// what the game's memory says at each change, for finding more signals.
#include "game_mode.h"
#include "menu.h"
#include "mmu.h"
#include "runtime.h"
#include "settings.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

namespace {

auto& s_on = settings::toggle("interface.speedrun_timer", "Interface/Overlays", "Speedrun timer", false)
                 .help("Shows the game time of a run on the picture, with a split at the end of each mission, "
                       "and writes the splits to saves/splits. The clock runs only while a mission plays: not "
                       "in loads, briefings, results or the pause screen. Turn it on before the briefing of the "
                       "first mission. See docs/dev/overlays.md for the rule.");
auto& s_corner = settings::choice("interface.timer_corner", "Interface/Overlays", "Speedrun timer corner",
                                  {"Top left", "Top right", "Bottom left", "Bottom right", "Top centre"}, 4)
                     .help("Where the speedrun timer sits on the picture. Top centre is the default: the game's own "
                           "counters take the top right and the bottom corners, and the performance overlay sits at "
                           "the top left. A corner is at the edge of the whole picture, also in a wide one.");

// The guest's memory (addresses only; see src/game_mode.cpp for the first two).
constexpr uint32_t kPaused = 0x80386B04u;      // the pause screen is up
constexpr uint32_t kRunning = 0x8038593Cu;     // 0 for about 90 frames before the pause screen, and in some loads
constexpr uint32_t kModuleList = 0x800030C8u;  // the loaded modules: id at +0, next at +4

// Module ids seen in the front end. Any other id is a mission (or a versus stage).
constexpr uint32_t kIdAlways = 8;    // loaded in the menus, the briefing and the results
constexpr uint32_t kIdMenus = 6;     // title and main menu
constexpr uint32_t kIdBriefing = 9;  // the briefing of the next mission
constexpr uint32_t kIdResults = 7;   // the results screen after a mission

struct Split {
    int mission = 0;             // the mission's place in the run, from 1
    uint64_t mission_ticks = 0;  // game time in the mission
    uint64_t run_ticks = 0;      // game time in the run up to the mission's end
};

struct Run {
    bool active = false;  // a mission has started in this run
    bool armed = false;   // a briefing was shown, or a mission of the run finished: the next mission module starts a mission
    bool in_mission = false;
    uint64_t run_ticks = 0, mission_ticks = 0;
    bool prev_counted = false;
    uint64_t prev_now = 0;
    std::vector<Split> splits;
    std::string file;      // saves/splits/<stamp>.txt, made at the run's first mission
    std::string modified;  // keys of cheat settings that are not at their default, joined by ", "
} g_run;

// What the main thread draws, and the guest thread writes.
std::mutex g_shown_mutex;
std::string g_shown_clock, g_shown_split;

FILE* g_log;
const char* g_dump_dir;
int g_dump_n;

uint32_t peek(uint32_t a) {
    uint32_t v = 0;
    return vm_peek32(a, &v) ? v : 0;
}

std::vector<uint32_t> modules() {
    std::vector<uint32_t> out;
    uint32_t m = 0;
    if (!vm_peek32(kModuleList, &m)) return out;
    for (int n = 0; m && n < 64; n++) {
        uint32_t id = 0, next = 0;
        if (!vm_peek32(m, &id) || !vm_peek32(m + 4, &next)) break;
        out.push_back(id);
        m = next;
    }
    return out;
}

std::string join(const std::vector<uint32_t>& v) {
    std::string out;
    for (uint32_t id : v) out += (out.empty() ? "" : ",") + std::to_string(id);
    return out;
}

bool has(const std::vector<uint32_t>& v, uint32_t id) { return std::find(v.begin(), v.end(), id) != v.end(); }

bool has_mission_module(const std::vector<uint32_t>& v) {
    for (uint32_t id : v)
        if (id != kIdAlways && id != kIdMenus && id != kIdBriefing && id != kIdResults) return true;
    return false;
}

std::string clock_text(uint64_t ticks) {
    const uint64_t ms = ticks * 1000 / TB_FREQ;
    char buf[48];
    if (ms >= 3600000)
        snprintf(buf, sizeof buf, "%u:%02u:%02u.%03u", (unsigned)(ms / 3600000), (unsigned)(ms / 60000 % 60),
                 (unsigned)(ms / 1000 % 60), (unsigned)(ms % 1000));
    else
        snprintf(buf, sizeof buf, "%u:%02u.%03u", (unsigned)(ms / 60000), (unsigned)(ms / 1000 % 60), (unsigned)(ms % 1000));
    return buf;
}

// Cheat settings that are off their default: they make the run a modified run.
// Adds them to `out`, so a cheat that was on at any time in the run stays on the list.
void note_modified(std::string& out) {
    for (const settings::Setting* s : settings::all()) {
        if (!(s->flag_bits() & settings::Cheat) || s->is_default()) continue;
        const std::string key = s->key();
        if (out.find(key) == std::string::npos) out += (out.empty() ? "" : ", ") + key;
    }
}

void write_splits() {
    if (g_run.file.empty()) return;
    FILE* f = fopen(g_run.file.c_str(), "wb");
    if (!f) return;
    fprintf(f, "Star Fox Assault speedrun timer\n");
    fprintf(f, "Timing rule: docs/dev/overlays.md (game time: missions only, no loads, briefings, results or pause)\n");
    fprintf(f, "Modified run: %s\n", g_run.modified.empty() ? "no" : g_run.modified.c_str());
    fprintf(f, "Ticks are time-base ticks, %u a second.\n\n", (unsigned)TB_FREQ);
    fprintf(f, "Mission\tMission time\tRun time\tMission ticks\tRun ticks\n");
    for (const Split& s : g_run.splits)
        fprintf(f, "%d\t%s\t%s\t%llu\t%llu\n", s.mission, clock_text(s.mission_ticks).c_str(), clock_text(s.run_ticks).c_str(),
                (unsigned long long)s.mission_ticks, (unsigned long long)s.run_ticks);
    fclose(f);
}

void open_file() {
    namespace fs = std::filesystem;
    const std::string dir = std::string(g_save_dir ? g_save_dir : "saves") + "/splits";
    std::error_code ec;
    fs::create_directories(dir, ec);
    char stamp[32];
    const time_t t = time(nullptr);
    strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", localtime(&t));
    g_run.file = dir + "/" + stamp + ".txt";
}

void publish() {
    const std::string clock = g_run.active ? clock_text(g_run.run_ticks) : "0:00.000";
    std::string split;
    if (!g_run.splits.empty()) {
        const Split& s = g_run.splits.back();
        split = "M" + std::to_string(s.mission) + " " + clock_text(s.mission_ticks);
    }
    std::lock_guard<std::mutex> lk(g_shown_mutex);
    g_shown_clock = clock;
    g_shown_split = split;
}

void reset_run() {
    g_run = Run{};
    publish();
}

void step() {
    const std::vector<uint32_t> mods = modules();
    const uint64_t now = now_ticks();
    const bool paused = peek(kPaused) != 0;
    const bool running = peek(kRunning) != 0;

    // The front end: the menus end a run, a briefing arms the next mission.
    if (has(mods, kIdMenus)) {
        if (g_run.active || g_run.armed) reset_run();
        return;
    }
    if (has(mods, kIdBriefing)) {
        g_run.armed = true;
        g_run.prev_counted = false;
        return;
    }
    // The results screen after a mission: the mission is done.
    if (has(mods, kIdResults)) {
        if (g_run.in_mission) {
            g_run.in_mission = false;
            Split s;
            s.mission = (int)g_run.splits.size() + 1;
            s.mission_ticks = g_run.mission_ticks;
            s.run_ticks = g_run.run_ticks;
            g_run.splits.push_back(s);
            note_modified(g_run.modified);
            write_splits();
            g_run.armed = true;  // the next mission module follows with no briefing, as the last mission does
            publish();
        }
        g_run.prev_counted = false;
        return;
    }

    const bool mission_module = has_mission_module(mods);
    if (!g_run.in_mission) {
        if (!(g_run.armed && mission_module)) {
            g_run.prev_counted = false;
            return;
        }
        // A mission starts. The first one of a run opens the run.
        g_run.in_mission = true;
        g_run.mission_ticks = 0;
        if (!g_run.active) {
            g_run.active = true;
            g_run.run_ticks = 0;
            g_run.splits.clear();
            open_file();
            note_modified(g_run.modified);
        }
        g_run.prev_counted = false;
    }

    // Count the time between two frames that both count: a mission module is loaded (a load
    // that unloads it does not count) and the game is neither paused nor between its fades.
    const bool counted = mission_module && !paused && running;
    if (counted && g_run.prev_counted && now > g_run.prev_now) {
        g_run.mission_ticks += now - g_run.prev_now;
        g_run.run_ticks += now - g_run.prev_now;
    }
    if (counted) note_modified(g_run.modified);
    g_run.prev_counted = counted;
    g_run.prev_now = now;
    publish();
}

void dump_memory(uint32_t frame) {
    char path[512];
    snprintf(path, sizeof path, "%s/mem_%02d_f%u.bin", g_dump_dir, g_dump_n++, frame);
    FILE* f = fopen(path, "wb");
    if (!f) return;
    for (uint32_t a = 0x80003100u; a < 0x803C0000u; a += 4) {
        uint32_t v = 0;
        vm_peek32(a, &v);
        v = __builtin_bswap32(v);
        fwrite(&v, 4, 1, f);
    }
    fclose(f);
}

void log_frame(uint32_t frame) {
    static std::string last, last_mods;
    const std::string mods = join(modules());
    char line[256];
    snprintf(line, sizeof line, "mods=%s paused=%u running=%u mode=%s fe=%d", mods.c_str(), peek(kPaused), peek(kRunning),
             game_mode::name(game_mode::of_player(0)), (int)game_mode::front_end());
    if (last == line) return;
    last = line;
    fprintf(g_log, "%u %llu %s run=%llu\n", frame, (unsigned long long)now_ticks(), line, (unsigned long long)g_run.run_ticks);
    fflush(g_log);
    if (g_dump_dir && mods != last_mods) dump_memory(frame);
    last_mods = mods;
}

void on_frame(uint32_t frame) {
    if ((s_on.value() != 0)) step();
    else if (g_run.active || g_run.armed) reset_run();  // turned off: forget the run
    if (g_log) log_frame(frame);
}

void timer_labels(std::vector<menu::Label>& out) {
    if (!(s_on.value() != 0)) return;
    std::string clock, split;
    {
        std::lock_guard<std::mutex> lk(g_shown_mutex);
        clock = g_shown_clock.empty() ? "0:00.000" : g_shown_clock;
        split = g_shown_split;
    }
    static const bool demo = getenv("SFASSAULT_SPEEDRUN_DEMO") != nullptr;  // a test aid: the split line, for a picture
    if (demo && split.empty()) split = "M9 24:51.732";
    const int corner = (int)s_corner.value();
    // The picture is 640 x 448 guest pixels. The text width is not known here: about 0.62 of its height a character.
    auto place = [&](const std::string& text, float size, float row) {
        menu::Label l;
        l.text = text;
        l.size = size;
        const float w = 0.62f * size * (float)text.size() + 10.0f, h = size + 6.0f, margin = 12.0f;
        if (corner == 4) {
            l.x = 320.0f;  // the middle of the picture
        } else {
            // Pinned to the edge of the whole shown picture: at 16:9 that is past the game's own 4:3 area.
            l.pin = (corner & 1) ? menu::Label::RightEdge : menu::Label::LeftEdge;
            l.x = margin + w / 2;
        }
        l.y = (corner & 2) ? 448.0f - margin - h / 2 - row : margin + h / 2 + row;
        out.push_back(l);
    };
    place(clock, 22.0f, 0.0f);
    if (!split.empty()) place(split, 14.0f, 30.0f);
}

struct Speedrun {
    Speedrun() {
        if (const char* p = getenv("SFASSAULT_SPEEDRUN_LOG")) g_log = fopen(p, "w");
        g_dump_dir = getenv("SFASSAULT_SPEEDRUN_DUMP");
        settings::on_guest_frame(on_frame);
        menu::labels(timer_labels);
    }
} s_speedrun;

}  // namespace
