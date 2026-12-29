// Online versus from the menu (issue #276): what the page and the invite say about this game. The
// page, the screens and the session are gcn-recomp's (netplay_screens.h, netplay.h). Only a build
// with online play shows them (SFASSAULT_ONLINE_DEFAULT in CMakeLists.txt).
#include "build_stamp.h"  // SFA_BUILD, written at each build (tools/build_stamp.cmake)
#include "netplay.h"

#include <string>

namespace {
// An online test version is named online-test-<n>. A normal version says that online play is a beta.
const bool g_test_version = std::string(SFA_BUILD).rfind("online-test-", 0) == 0;
const std::string g_text =
    g_test_version ? "This is an early online test. Your version: " SFA_BUILD ". You and your friend need the "
                     "same version, and each of you needs your own disc. A match can stop or go wrong. Please "
                     "send a report after each match, a good one too: docs/online-test.md says how."
                   : "Online play is a beta: two players, with a direct connection. A match can stop or go wrong. "
                     "Please tell us how it goes, a good match too: docs/online.md says how. Your version: " SFA_BUILD ".";
const bool g_notice = (netplay::set_notice(g_text.c_str()), true);
const bool g_invite = (netplay::set_invite(SFA_BUILD, "https://github.com/bossman-CT/sfassault-recomp/releases",
                                                   "You also need your own Star Fox Assault disc image (GameCube, USA)."),
                       true);
}  // namespace
