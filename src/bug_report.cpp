// What Help > Report a problem (issue #103) says about this game: the repository its link
// opens, the build, the game version and what the player is in. The page, the system
// information, the settings, the crash message and the link are gcn-recomp's (report.h).
#include "report.h"
#include "build_stamp.h"  // SFA_BUILD, written at each build (tools/build_stamp.cmake)
#include "game_mode.h"
#include "mmu.h"

#include <cstdint>
#include <string>

namespace {

// The modules the game has linked, from the SDK's list (0x800030C8: id at +0, next at +4).
// A mission links its own, so their names narrow down where the player is. The names are
// those of the files on the disc, by the ID in each module's header; m7 and m009 share m8's.
std::string modules() {
    static const char* kNames[] = {"",    "md0",   "md1",   "md2",  "m0",   "m1",    "m2",   "m3",
                                   "m4",  "m5",    "m6",    "m8",   "m9",   "m10",   "mb01a", "mb01b",
                                   "mb02", "mb05", "mb10a", "mbg0", "mbg1", "mbg2"};
    constexpr uint32_t kCount = sizeof(kNames) / sizeof(kNames[0]);
    std::string out;
    uint32_t m = 0;
    if (!vm_peek32(0x800030C8u, &m)) return out;
    for (int n = 0; m && n < 64; n++) {
        uint32_t id = 0, next = 0;
        if (!vm_peek32(m, &id) || !vm_peek32(m + 4, &next)) break;
        out += out.empty() ? "" : ", ";
        out += id > 0 && id < kCount ? std::string(kNames[id]) : std::to_string(id);
        m = next;
    }
    return out;
}

// "Title screen", "In a mission or match: Arwing", with the modules linked.
std::string where() {
    std::string out;
    switch (game_mode::front_end()) {
    case game_mode::FrontEnd::Title: out = "Title screen"; break;
    case game_mode::FrontEnd::MainMenu: out = "Main menu"; break;
    default: break;
    }
    if (out.empty()) {
        // Each player who controls something, as in versus.
        for (int p = 0; p < 4; p++) {
            const game_mode::Mode mode = game_mode::of_player(p);
            if (mode == game_mode::Mode::None) continue;
            out += out.empty() ? "In a mission or match: " : ", ";
            out += "player " + std::to_string(p + 1) + " " + game_mode::name(mode);
        }
    }
    if (out.empty()) out = "A menu, a cutscene, a loading screen or the game's pause screen";
    const std::string m = modules();
    return m.empty() ? out : out + " (modules: " + m + ")";
}

const bool s_installed = [] {
    report::set_repository("https://github.com/bossman-CT/sfassault-recomp");
    report::set_build(SFA_BUILD);
    report::set_game_version("USA (GF7E01)");  // the bug report form's option
    report::set_where(where);
    return true;
}();

}  // namespace
