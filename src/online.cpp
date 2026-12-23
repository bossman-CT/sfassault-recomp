// Online versus from the menu (issue #276): what the invite says about this game. The page, the
// screens and the session are gcn-recomp's (netplay_screens.h, netplay.h).
#include "build_stamp.h"  // SFA_BUILD, written at each build (tools/build_stamp.cmake)
#include "netplay.h"

#include <string>

namespace {
// Until online play is in a normal release (#276).
const std::string g_test = std::string("This is an early online test. Your version: " SFA_BUILD ". You and your friend need the "
                                       "same version, and each of you needs your own disc. A match can stop or go wrong. Please "
                                       "send a report after each match, a good one too: docs/online-test.md says how.");
const bool g_notice = (netplay::set_notice(g_test.c_str()), true);
const bool g_invite = (netplay::set_invite(SFA_BUILD, "https://github.com/bossman-CT/sfassault-recomp/releases",
                                                   "You also need your own Star Fox Assault disc image (GameCube, USA)."),
                       true);
}  // namespace
