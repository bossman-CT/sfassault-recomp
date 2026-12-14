// Widescreen settings for Star Fox Assault's HUD (issue #11). gcn-recomp does the widening
// itself (--aspect=16:9, render_set_aspect); this only says where the HUD goes.
//
// The in-mission HUD sits in the 4:3 frame's corners: the bomb and shield gauge at the
// bottom left, the hit counter at the top right. Both lie wholly in the outer quarter of
// their side of the frame. The comm box and the portrait in it cross the centre's half,
// so they stay centred under the bottom edge. The pause menu's panel, at the left of the
// frame on foot, crosses the half too, and the timer, highlight and flags on it go with it
// (gcn-recomp keeps a draw lying on a centred panel centred).
// With the split at 0.5, the gauge and the counter keep their distance from the wide
// frame's corners, and everything else stays centred, with its proportions.
//
// The markers the game puts over a point of the scene move with that point, so they cross
// the split and, by position alone, would jump to the edge as they do, their pieces tearing
// apart where each crosses it (issue #79). The aiming reticle, its circle and brackets, is
// the one that shows it most: the game keeps it inside the 4:3 frame's width, and it must
// stay where it aims, so it is centred like the scene, not anchored. These textures' draws
// stay centred (render_set_wide_centred_textures). The list is the 2D textures that cross
// the split in replays of a space-battle route and a long playthrough (the draw log's `t0=` hashes): the reticle and lock-on
// brackets, the labels and the markers of allies and enemies, and the flashes and effects
// laid over the scene.
//
// The dialogue box of the in-engine cutscenes (missions 6 to 10) is a row of tiles, each a
// draw of its own: a left cap, 8-pixel strips and a right cap. No tile lies under the
// others, so none is a panel. The strips and the cap past the split lie wholly in the
// right outer half, and the rule by position moved them out to the wide frame's edge, away
// from the rest of the box (issue #100). Their textures are on the same list, so the box
// stays centred in one piece. The left cap is not on it: it crosses the split, and the
// portrait lies on it, which keeps the portrait centred (a listed draw is never a panel).
// In versus split screen each player's view runs from one side of the frame to its middle.
// Each is widened on its own (render_set_wide_split_views), and the HUD in it is placed by the
// view's halves, as the in-mission HUD is by the frame's. Without it a split-screen match
// was shown 4:3 at 16:9, after a 16:9 flyover (issue #116).
// The mission briefing (m5.rel) draws its characters through a window: viewport and scissor
// x 16 to 624 of 640. Its frame and backdrop span the picture, so they are left as drawn and
// stretched with it. The scene's scissor moved with the narrowed scene, though, to the 4:3
// window's place, and cut the characters where they moved past it (issue #137). A scene's
// scissor across 90% of the frame or more now stays as drawn (render_set_wide_scene_scissor),
// on the window's inner edges. Missions draw their scene with a scissor across the whole EFB,
// which moves with nothing either way.
// The briefing is wide, and the 2D screens before and after it (the loading screens, the
// briefing's own frame as it opens and closes) are 4:3. The aspect changed on lit frames
// there, so the picture jumped in width while on screen (issue #167). A change on lit
// frames now shows a black frame, and the new picture fades in over 0.2 s
// (render_set_aspect_fade). Changes next to a black frame, such as at a mission's start,
// show as before. At 4:3 the aspect never changes, so nothing fades.
// See docs/dev/widescreen.md.
#include "gx/render_gl.h"

#include <cstdint>

namespace {
// Content hashes of the textures, as GCN_DRAWLOG prints them.
constexpr uint64_t kSceneMarkers[] = {
    0xfd76946037015a35, 0x0f173a78621357ac,  // reticle: the circle, the brackets
    0x3372c4b30e503d77, 0x8cf5a057de96756a,  // lock-on brackets
    0x6c716c1541fca279, 0x1624a4f7548fc57f, 0x4dcc7ec584c423b5, 0x7704753e8017f414,
    0x55e5ccc57641fc3d, 0xdbac22d3e15980c6, 0xe817f73a63a7d61e, 0xe843a5c5ad428d77,
    0xf48a16a5d87426ee, 0xfad3148c9905750f, 0x54fe824ccbb7a37c, 0xbf88ee9c80e9bb40,
    0x2e9c66f818445369, 0xcd9bbec80747f48d, 0x6432a6aacfad6180, 0x1960c099b160fc53,
    0x209ac4fb2f3eebed, 0x5d444f2a66b55532, 0xfcf23dabf96043ca, 0x49ecec18027be227,
    0xeb16cf3aa5e9b4d6, 0x9c73aa5e639f09ec,
    0x8a85e8f1917f2a67, 0xc8f5138dc68de8a3,  // cutscene dialogue box: the strip, the right cap
};

struct WidescreenHud {
    WidescreenHud() {
        gx::render_set_wide_anchor(0.5f);
        gx::render_set_wide_split_views(true);
        gx::render_set_wide_scene_scissor(0.9f);
        gx::render_set_aspect_fade(0.2f);
        gx::render_set_wide_centred_textures(kSceneMarkers, sizeof(kSceneMarkers) / sizeof(kSceneMarkers[0]));
    }
} s_widescreen_hud;
}  // namespace
