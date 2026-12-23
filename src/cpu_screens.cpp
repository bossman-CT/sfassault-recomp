// Versus: only one player's view on the whole screen, in two cases:
// - against CPU players alone (issue #188). Game > Versus > CPU screens: Hide (the default) or
//   Show.
// - online (issue #276): each PC shows its own player's view. Game > Versus > Online screen:
//   Full screen (the default) or Split screen, which each player sets for their own picture.
//
// Versus splits the screen into one view for each player, the CPU players (versus_bots.cpp)
// too: a half of the screen each at 2 players, a quarter each at 3 and 4. With Hide, while
// player 1 is the only person playing (every other player in the match is a CPU), only
// player 1's view is shown, across the whole screen. Show is the game's own split.
//
// Only the picture changes. The game draws every view as always, and gcn-recomp's renderer
// shows one of them across the frame (gx::render_set_solo_view): its draws through a viewport
// and scissor scaled from the view's box to the frame's, the other views' draws left out.
// The game's memory, its timing and the depth it reads back from the frame (the lens flare's
// test) are what they are with Show, so a match plays the same, a replay is exact with
// either value, and the setting is not a guest setting.
//
// - 3 and 4 players: the view is a quarter of the frame, with the frame's shape, and its HUD
//   is the full HUD drawn into the quarter. Scaled by 2, both are as in a 1-player mission.
// - 2 players: the view is the left half, as tall as the frame. Its scene is shown twice as
//   wide (what lay beyond the view's sides shows), and its HUD keeps its size, the pieces
//   at the view's sides moved out to the frame's. The game culls what lies outside its own
//   view, so the widescreen culling (wide_cull.cpp) widens its planes by 2 for it (widen()).
// - The view: the one holding the centre of the player's camera viewport (camera +0x6C to
//   +0x78, fractions of the frame, at 0x802B2B00 + 4 * player). While that is not set: the
//   place the split gives the player, the left or right half at 2 players and a
//   quarter at 3 and 4. The player is player 1 against CPU players, and online the one who
//   plays on this PC: the host is player 1, the joiner player 2.
//
// - The views the screen does not show (view_hidden(), issue #204): while the game draws
//   one, its index is the word at 0x80385B14 (sda -30220, read by fn_80072930 for the view's
//   draw distance): 0 to 3 for the split views, 4 for the full-screen camera of the
//   countdown. Its entry in the view array (0x8029B2F0 + 0xBC * view) holds the viewport's
//   width and height (+0x18, +0x1C) and its centre (+0x24, +0x28), in the 640 x 448 frame.
//   A view whose box does not hold the point the renderer shows is hidden.
//
// The players in the match: the byte at 0x802A2CB3, the number of views the camera code
// sets up (2 to 4; 1 in a mission). The CPU players: versus_bots.cpp's ports.
// SFASSAULT_CPU_SCREENS_LOG=1 prints each change. See docs/dev/versus-bots.md.
#include "cpu_screens.h"

#include "gx/render_gl.h"
#include "mmu.h"
#include "netplay.h"
#include "settings.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

uint8_t sfa_versus_bot_ports();  // versus_bots.cpp

namespace {

auto& s_screens = settings::choice("game.cpu_screens", "Game/Versus", "CPU screens", {"Hide", "Show"}, 0)
                      .help("With CPU players: Hide shows only your view, across the whole screen, while every "
                            "other player in the match is a CPU. Show splits the screen as the original does.");

auto& s_online = settings::choice("game.online_screen", "Game/Versus", "Online screen", {"Full screen", "Split screen"}, 0)
                     .help("Online: Full screen shows only your view, across the whole screen. Split screen shows both "
                           "players' views as the original does. Each player sets this for their own screen.")
#ifdef GCN_NETPLAY_LOCAL_ONLY
                     .visible_if([] { return netplay::wanted(); })
#endif
    ;

constexpr uint32_t kViews = 0x802A2CB3;    // byte: the views the camera code set up
constexpr uint32_t kCameras = 0x802B2B00;  // + 4 * player: the player's camera
constexpr uint32_t kCamViewport = 0x6C;    // x, y, width, height: fractions of the frame
constexpr float kFrameW = 640.0f, kFrameH = 448.0f;
constexpr uint32_t kCurView = 0x80385B14;   // the view being drawn
constexpr uint32_t kViewArray = 0x8029B2F0;  // + 0xBC * view
constexpr uint32_t kViewSize = 0xBC;

std::atomic<float> g_widen{1.0f};
std::atomic<int> g_shown{-1};  // the player whose view alone is shown, or -1
// The guest thread's own copy of the decision: the point shown (x < 0: every view) and the
// number of views.
float g_solo_x = -1.0f, g_solo_y = 0.0f;
int g_solo_views = 0;
const bool g_log = getenv("SFASSAULT_CPU_SCREENS_LOG") != nullptr;

uint32_t peek(uint32_t a) {
    uint32_t v = 0;
    return vm_peek32(a, &v) ? v : 0;
}
float peekf(uint32_t a) {
    const uint32_t v = peek(a);
    float f;
    memcpy(&f, &v, 4);
    return f;
}

// The guest thread, at the end of each guest frame.
void frame(uint32_t frame) {
    const int views = (int)((peek(kViews & ~3u) >> (24 - 8 * (kViews & 3))) & 0xFF);
    const bool online = netplay::wanted();
    const int player = online ? netplay::player() : 0;
    const uint8_t bots = sfa_versus_bot_ports();
    bool solo = views >= 2 && views <= 4 && player < views && (online ? s_online : s_screens).get() == 0;
    // Against CPU players: only while every other player is one.
    for (int port = 1; solo && !online && port < views; port++) solo = (bots >> port & 1) != 0;
    // The player's view: the centre of its camera's viewport.
    float x = (player & 1 ? 0.75f : 0.25f) * kFrameW;
    float y = (views == 2 ? 0.5f : player & 2 ? 0.75f : 0.25f) * kFrameH;
    if (solo) {
        const uint32_t cam = peek(kCameras + 4 * (uint32_t)player);
        if (cam >= 0x80000000u && cam < 0x81800000u) {
            const float vx = peekf(cam + kCamViewport), vy = peekf(cam + kCamViewport + 4);
            const float vw = peekf(cam + kCamViewport + 8), vh = peekf(cam + kCamViewport + 12);
            if (vw > 0.1f && vh > 0.1f && vx >= 0.0f && vy >= 0.0f && vx + vw <= 1.001f && vy + vh <= 1.001f)
                x = (vx + 0.5f * vw) * kFrameW, y = (vy + 0.5f * vh) * kFrameH;
        }
    }
    gx::render_set_solo_view(solo ? x : -1.0f, y);
    // The HUD that stays at a side lies above or below these heights (the timer; the gauge, the
    // counters and the radar, from 0.78 on). What lies between them is over the scene: the sights
    // and the scopes with their labels.
    gx::render_set_solo_scene_band(0.1f, 0.77f);
    g_solo_x = solo ? x : -1.0f, g_solo_y = y, g_solo_views = views;
    g_widen.store(solo && views == 2 ? 2.0f : 1.0f);
    g_shown.store(solo ? player : -1);
    static int last = -1;
    const int now = solo ? views : 0;
    if (g_log && now != last) {
        if (solo) fprintf(stderr, "[cpu screens] frame %u: %d players, only player %d's view, at %.0f, %.0f\n", frame, views, player + 1, x, y);
        else fprintf(stderr, "[cpu screens] frame %u: every view (%d views, CPU ports %X)\n", frame, views, bots);
        last = now;
    }
}

const bool g_hooked = (settings::on_guest_frame(frame), true);

}  // namespace

namespace cpu_screens {
float widen() { return g_widen.load(std::memory_order_relaxed); }
int shown_player() { return g_shown.load(std::memory_order_relaxed); }

bool view_hidden() {
    if (g_solo_x < 0.0f) return false;
    const uint32_t view = peek(kCurView);
    if (view >= (uint32_t)g_solo_views) return false;
    const uint32_t e = kViewArray + kViewSize * view;
    const float w = peekf(e + 0x18), h = peekf(e + 0x1C), cx = peekf(e + 0x24), cy = peekf(e + 0x28);
    if (!(w > 1.0f && h > 1.0f && w <= kFrameW + 1.0f && h <= kFrameH + 1.0f)) return false;
    return std::fabs(g_solo_x - cx) > 0.5f * w || std::fabs(g_solo_y - cy) > 0.5f * h;
}
}  // namespace cpu_screens
