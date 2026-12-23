// Online versus from the menu (issue #276): what the invite says about this game. The page, the
// screens and the session are gcn-recomp's (netplay_screens.h, netplay.h).
#include "build_stamp.h"  // SFA_BUILD, written at each build (tools/build_stamp.cmake)
#include "netplay.h"

namespace {
const bool g_invite = (netplay::set_invite(SFA_BUILD, "https://github.com/bossman-CT/sfassault-recomp/releases",
                                                   "You also need your own Star Fox Assault disc image (GameCube, USA)."),
                       true);
}  // namespace
