// On foot: a free camera and free aim (issue #117). See docs/dev/free-aim.md for how the game
// places its camera and turns the pilot, with the addresses.
//
// Controls > On foot > Camera = Free: the right stick and the mouse turn the camera around
// the pilot, apart from where the pilot faces. The left stick (or the keys bound to it) then
// walks relative to the camera, and the pilot turns to face the camera's way while it walks or
// shoots. With the mouse, left button shoots and right button toggles the scope. Aim = Free (with Camera = Free): the pilot always aims at the point at
// the centre of the screen, so shots go there.
//
// Both work with the game's Dual Stick controller setting, where the C-stick aims. They are
// off by default; then nothing here touches the game.
//
// How it stays exact in replays: the host's pad filter turns the right stick into camera
// turns and hands them to the guest through input_pose(), which the input log records, and
// takes the C-stick away from the game. The camera and the pilot are then changed on the
// guest thread, in the camera task's update (patch 8003F868), from logged input only. The
// left stick is turned in the filter, so the log has the stick the game saw.
#include "free_aim.h"
#include "game_mode.h"
#include "gx/render.h"
#include "input_log.h"
#include "input_ports.h"
#include "mmu.h"
#include "mouse_aim.h"
#include "netplay.h"
#include "onfoot_modern.h"
#include "runtime.h"
#include "settings.h"
#include "vehicle_aim.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace free_aim {
namespace {

const char* const kPath = "Controls/On foot";
const char* const kMousePath = "Controls/On foot/Mouse with Camera Free";

bool offline() { return !netplay::active(); }
const char kNotOnline[] = "Not in online play";
// Why an entry that needs the free camera is off.
const char* needs_camera() { return offline() ? "With Camera set to Free" : kNotOnline; }
const char* needs_mouse() { return offline() ? "With Camera set to Free and the mouse on" : kNotOnline; }

auto& s_camera = settings::choice("controls.onfoot.camera", kPath, "Camera", {"Original", "Free"}, 0)
                     .flags(settings::AffectsGuest)
                     .help("Original: the camera stays behind the pilot, as in the game. Free: the right stick turns the "
                           "camera around the pilot; the left stick walks relative to the camera, and the pilot turns "
                           "to face the camera's way while it walks or shoots. Needs the game's Dual Stick controller "
                           "setting (Options > User Settings > your player > Controller Setting). Not in online play.")
                     .enabled_if(offline, kNotOnline);
// Netplay (#36) exchanges pads only, and the turns reach the game as poses made from this
// PC's input. So the free camera stays off in a netplay session, on both sides.
bool camera_free_now() { return s_camera.value() == 1 && !netplay::active(); }
auto& s_aim = settings::choice("controls.onfoot.aim", kPath, "Aim", {"Original", "Free"}, 0)
                  .flags(settings::AffectsGuest)
                  .help("Original: shots go where the pilot faces, as in the game. Free: the pilot always aims at the "
                        "centre of the screen, so shots go where the camera points. Needs Camera set to Free.")
                  .enabled_if(camera_free_now, needs_camera);
auto& s_speed_x = settings::slider("controls.onfoot.camera_speed_x", kPath, "Camera speed, left and right", 1.0f, 0.2f, 3.0f)
                      .format("%.2fx")
                      .help("How fast the right stick turns the camera left and right. 1: 180 degrees a second with "
                            "the stick all the way over.")
                      .enabled_if(camera_free_now, needs_camera);
auto& s_speed_y = settings::slider("controls.onfoot.camera_speed_y", kPath, "Camera speed, up and down", 1.0f, 0.2f, 3.0f)
                      .format("%.2fx")
                      .help("How fast the right stick tilts the camera up and down. 1: 120 degrees a second with the "
                            "stick all the way.")
                      .enabled_if(camera_free_now, needs_camera);
auto& s_invert_x = settings::toggle("controls.onfoot.camera_invert_x", kPath, "Invert camera left and right", false)
                       .help("Pushing the right stick right turns the camera left.")
                       .enabled_if(camera_free_now, needs_camera);
auto& s_invert_y = settings::toggle("controls.onfoot.camera_invert_y", kPath, "Invert camera up and down", false)
                       .help("Pushing the right stick up tilts the camera down, as the game's own Invert Y does for "
                             "aiming.")
                       .enabled_if(camera_free_now, needs_camera);
auto& s_mouse = settings::toggle("controls.onfoot.camera_mouse", kMousePath, "The mouse turns the camera", true)
                    .help("With Camera set to Free, the mouse turns the camera (player 1). The window holds the "
                          "cursor while you play on foot; the menu lets it go. Left button shoots, right button "
                          "toggles the scope, the wheel switches weapons. Move with the keys bound to the control "
                          "stick (Controls > Remap): the pilot walks relative to the camera. This alone needs the "
                          "game's Dual Stick controller setting. With Mouse aiming on, every setting works.")
                    .enabled_if(camera_free_now, needs_camera);
bool camera_mouse() { return s_mouse.value() || mouse_aim::foot_mouse(); }
bool mouse_on() { return camera_free_now() && camera_mouse(); }
auto& s_mouse_speed = settings::slider("controls.onfoot.camera_mouse_speed", kMousePath, "Mouse speed", 0.08f, 0.01f, 0.5f)
                          .format("%.3f deg")
                          .help("Degrees the camera turns for each count of mouse movement.")
                          .enabled_if(mouse_on, needs_mouse);
auto& s_mouse_invert_x = settings::toggle("controls.onfoot.camera_mouse_invert_x", kMousePath, "Invert mouse left and right", false)
                             .help("Moving the mouse right turns the camera left.")
                             .enabled_if(mouse_on, needs_mouse);
auto& s_mouse_invert_y = settings::toggle("controls.onfoot.camera_mouse_invert_y", kMousePath, "Invert mouse up and down", false)
                             .help("Moving the mouse forward tilts the camera down.")
                             .enabled_if(mouse_on, needs_mouse);

// The game's angles: a full turn is 65536.
constexpr double kPi = 3.14159265358979323846;
constexpr double kUnit = kPi / 32768.0;  // radians per unit
constexpr double kDeg = 65536.0 / 360.0;  // units per degree
constexpr int32_t kPitchMin = -12288, kPitchMax = 10240;  // the camera's tilt: -67.5 (down) to 56 degrees

// main.dol's addresses (docs/dev/free-aim.md).
constexpr uint32_t kPlayers = 0x802A2B60, kPlayerStride = 0x48;
// The camera task (fn_8003F224 updates it, fn_8003ED3C builds the view from it).
constexpr uint32_t kCamPlayer = 0x114;    // s32: whose view
constexpr uint32_t kCamEye = 0x40;        // 3 floats
constexpr uint32_t kCamPitch = 0x50;      // s32, negative looks down
constexpr uint32_t kCamYaw = 0x54;        // s32; the view looks along (-sin, -cos) in x and z
constexpr uint32_t kCamActive = 0x1B0;    // s32: the controller in charge
constexpr uint32_t kCamCtrls = 0x1D4;     // its controllers, pointers
constexpr uint32_t kCamCtrlCount = 0x170;
// The pilot.
constexpr uint32_t kPilotPos = 0x70;        // 3 floats
constexpr uint32_t kPilotYaw = 0x156;       // s16; the pilot faces (sin, cos) in x and z
constexpr uint32_t kPilotYawRate = 0x15C;   // s16, added to the yaw each frame
constexpr uint32_t kPilotAimPitch = 0x1E0;  // s16, positive aims down
constexpr uint32_t kPilotAimYaw = 0x1E2;    // s16: the yaw plus the offset below
constexpr uint32_t kPilotAimPitchTo = 0x1E6;
constexpr uint32_t kPilotAimYawOffset = 0x1E8;
// The update function of the camera controller that follows a pilot on foot.
constexpr uint32_t kFollowUpdate = 0x80041250;  // fn_80041250
// The distance from the eye at which the aim meets the line of sight. Shots leave the gun,
// about 1 unit off the line of sight, so they pass within about 1 unit of the line at any
// distance up to twice this.
constexpr double kConverge = 100.0;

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
int16_t peek16(uint32_t a) { return (int16_t)(peek(a & ~3u) >> ((a & 2) ? 0 : 16)); }
void poke16(uint32_t a, int32_t v) {
    const uint32_t w = peek(a & ~3u);
    const uint32_t s = (a & 2) ? 0 : 16;
    mem_w32(a & ~3u, (w & ~(0xFFFFu << s)) | ((uint32_t)(uint16_t)v << s));
}
void pokef(uint32_t a, double d) {
    const float f = (float)d;
    uint32_t v;
    memcpy(&v, &f, 4);
    mem_w32(a, v);
}
bool is_object(uint32_t a) { return a >= 0x80000000u && a < 0x81800000u && (a & 3) == 0; }
int32_t wrap(int64_t a) { return (int32_t)(int16_t)(uint16_t)(a & 0xFFFF); }  // to -32768..32767

// What the filter hands the guest for one player.
struct Pending {
    float yaw = 0, pitch = 0;  // degrees, left and up positive
    float align = 0;           // 1: the pilot walks or shoots, so it turns to the camera's way
};
std::mutex g_lock;
Pending g_pending[4];
// What the guest publishes for the filter: the camera's heading, in the pilot's terms.
std::atomic<int32_t> g_heading[4];
std::atomic<bool> g_live[4];

}  // namespace

void add_turn(int port, float yaw_deg, float pitch_deg) {
    if (port < 0 || port > 3 || !camera_free_now()) return;
    std::lock_guard<std::mutex> g(g_lock);
    g_pending[port].yaw += yaw_deg;
    g_pending[port].pitch += pitch_deg;
}

namespace {

// --- The host's pad filter ---

struct Host {
    std::chrono::steady_clock::time_point last{};
    uint64_t last_tick = 0;  // the same, on the guest's clock
    bool on = false;
    int wheel = 0;       // updates left to hold A after a wheel notch
};
Host g_host[4];

// The right stick's turn, -1 to 1 each way: a radial dead zone, then a square curve.
void shape(float x, float y, float& ox, float& oy) {
    const float m = std::hypot(x, y), dz = 0.12f;
    ox = oy = 0.0f;
    if (m <= dz) return;
    const float n = std::min((m - dz) / (1.0f - dz), 1.0f);
    ox = x / m * n * n;
    oy = y / m * n * n;
}

// The mouse's buttons as the game's (as Aiming = Modern has them): left shoots (R), right
// toggles the scope (X), a wheel notch switches weapons (A, held a few updates).
void mouse_buttons(Host& h, const input_ports::Raw& r, PadState& p) {
    if (r.mbuttons & 1) {
        p.buttons |= PAD_R;
        p.trig_r = 255;
    }
    if (r.mbuttons & 4) p.buttons |= PAD_X;
    if (r.wheel) h.wheel = 3;
    if (h.wheel > 0) {
        p.buttons |= PAD_A;
        h.wheel--;
    }
}

}  // namespace

// controls.cpp calls this last in its filter, and not through input_ports::add_filter: filters
// run in the order of the static initializers, which goes by the toolchain (last linked first
// with MinGW). This has to come after the others, to take the C-stick that they fill away from
// the game and to add to what they want.
void apply(int port, PadState& p, uint8_t cstick_x, uint8_t cstick_y) {
    if (port < 0 || port > 3) return;
    Host& h = g_host[port];
    const bool on = camera_free_now() && p.connected && game_mode::of_player(game_mode::player_of_port(port)) == game_mode::Mode::OnFoot &&
                    game_mode::controls_of(game_mode::player_of_port(port)) == game_mode::Controls::DualStick;
    const auto now = std::chrono::steady_clock::now();
    const float dt = h.on ? std::clamp(std::chrono::duration<float>(now - h.last).count(), 0.0f, 0.1f) : 0.0f;
    h.last = now;
    const uint64_t tick = now_ticks();
    const float guest_dt = h.on ? std::clamp((float)(tick - h.last_tick) / (float)TB_FREQ, 0.0f, 0.1f) : 0.0f;
    h.last_tick = tick;
    h.on = on;
    // The mouse, on port 1, through input_ports (relative mode while wanted), added to what
    // other filters want there (controls.cpp asks again each update).
    const bool mouse = on && port == 0 && camera_mouse();
    if (mouse) input_ports::want(port, input_ports::wanted(port) | input_ports::WantMouse);
    if (!on) {
        h.wheel = 0;
        return;
    }

    input_ports::Raw r;
    input_ports::raw(port, r);
    const bool use_mouse = mouse && r.mouse;

    // While the game's own camera is in charge (the scope, a cutscene), the C-stick stays the
    // game's, and the mouse aims with it (controls.cpp, by game_camera_mouse below).
    if (!g_live[port].load()) {
        h.wheel = 0;
        return;
    }
    if (use_mouse) mouse_buttons(h, r, p);
    static const bool s_log = getenv("SFASSAULT_AIMLOG") != nullptr;  // for tests, as in vehicle_aim.cpp
    if (s_log && use_mouse && (r.mx || r.my || r.mbuttons))
        fprintf(stderr, "[aim] frame %u port %d free camera: mouse %+g %+g, stick +0 +0, buttons %04X\n",
                (unsigned)gx::g_frames_submitted.load(), port + 1, r.mx, r.my, (unsigned)p.buttons);

    // The camera: the right stick, read raw where a controller gives it (the C-stick may be
    // rebuilt by Aiming = Modern), and the mouse.
    float sx, sy;
    if (r.pad) shape(r.rx, r.ry, sx, sy);
    else shape(((int)cstick_x - 128) / 100.0f, ((int)cstick_y - 128) / 100.0f, sx, sy);
    float dyaw = -sx * 180.0f * s_speed_x.get() * dt;  // left positive
    float dpitch = sy * 120.0f * s_speed_y.get() * dt;
    if (s_invert_x) dyaw = -dyaw;
    if (s_invert_y) dpitch = -dpitch;
    if (use_mouse) {
        dyaw += -r.mx * s_mouse_speed.get() * (s_mouse_invert_x ? -1.0f : 1.0f);
        dpitch += -r.my * s_mouse_speed.get() * (s_mouse_invert_y ? -1.0f : 1.0f);
    }
    // The gyro, where it is on for on foot (Aiming = Modern's, else the mode's own, #118): the
    // camera turns with the controller. Tilting it up looks up. By the guest's clock, as in
    // vehicle_aim.cpp, so a test that runs faster than real time sees the same as a player.
    if (r.gyro) {
        const float modern = onfoot_modern::gyro_turn(), k = (modern > 0.0f ? modern : vehicle_aim::foot_gyro_turn()) * guest_dt;
        dyaw += -r.gx * k;
        dpitch += r.gy * k;
    }
    // The game does not turn the pilot from the C-stick: the guest does it.
    p.cstick_x = p.cstick_y = 0x80;

    // The left stick (or the keys bound to it), walking relative to the camera: turned by how
    // far the camera's heading is from the pilot's (the guest closes the gap while it walks).
    const int lx = (int)p.stick_x - 128, ly = (int)p.stick_y - 128;
    const bool walking = lx * lx + ly * ly > 25 * 25;
    if (lx || ly) {
        const uint32_t pilot = peek(kPlayers + kPlayerStride * port);
        if (is_object(pilot)) {
            const double d = wrap((int64_t)g_heading[port].load() - peek16(pilot + kPilotYaw)) * kUnit;
            // Keys give the corners of the square (100, 100); keep the stick's reach.
            const double m = std::min(std::hypot((double)lx, (double)ly), 127.0), a = std::atan2((double)lx, (double)ly) - d;
            p.stick_x = (uint8_t)std::clamp((int)std::lround(128 + m * std::sin(a)), 1, 255);
            p.stick_y = (uint8_t)std::clamp((int)std::lround(128 + m * std::cos(a)), 1, 255);
        }
    }
    const bool shooting = (p.buttons & PAD_R) || p.trig_r > 0x80;
    add_turn(port, dyaw, dpitch);
    if (walking || shooting) {
        std::lock_guard<std::mutex> g(g_lock);
        g_pending[port].align = 1.0f;
    }
}

namespace {

// --- The guest's side ---

struct Guest {
    bool active = false;
    double heading = 0;  // the camera's heading, in the pilot's terms (units)
    double pitch = 0;    // the camera's tilt (units, negative down)
    uint32_t ctrl_update = 0;
    uint32_t cam = 0;       // the camera task, while the free camera follows the pilot
    bool aiming = false;    // the pilot aims along the line of sight this frame
};
Guest g_guest[4];

// The camera controller in charge of task `cam`: its update function.
uint32_t controller_update(uint32_t cam) {
    const uint32_t n = peek(cam + kCamCtrlCount), i = peek(cam + kCamActive);
    if (i >= n || i >= 8) return 0;
    const uint32_t ctrl = peek(cam + kCamCtrls + 4 * i);
    return is_object(ctrl) ? peek(ctrl + 0x20) : 0;
}

// The controllers that follow a pilot on foot; any other (a cutscene's, the scope's) is left alone.
bool follows_pilot(uint32_t update) {
    static const uint32_t s_extra = getenv("SFASSAULT_FREECAM_CTRL") ? (uint32_t)strtoul(getenv("SFASSAULT_FREECAM_CTRL"), nullptr, 16) : 0;
    return update == kFollowUpdate || (s_extra && update == s_extra);
}

}  // namespace

// Turns camera task `cam`'s result (eye at +0x40, pitch and yaw at +0x50 and +0x54) as one
// rigid turn about the point of its line of sight nearest the pilot: by `dyaw` about the
// vertical, and to the tilt `to_pitch`. A tilt below the game's raises the eye over the
// pilot; a tilt above it only turns the view, so the eye does not drop behind the pilot's head.
void orbit(uint32_t cam, uint32_t pilot, int32_t dyaw, int32_t to_pitch) {
    const int32_t pitch = (int32_t)peek(cam + kCamPitch), yaw = (int32_t)peek(cam + kCamYaw);
    const double ex = peekf(cam + kCamEye), ey = peekf(cam + kCamEye + 4), ez = peekf(cam + kCamEye + 8);
    const double px = peekf(pilot + kPilotPos), pz = peekf(pilot + kPilotPos + 8);
    const double fy = std::sin(pitch * kUnit), fh = std::cos(pitch * kUnit);
    const double fx = -std::sin(yaw * kUnit) * fh, fz = -std::cos(yaw * kUnit) * fh;
    // The pivot: along the line of sight, level with the pilot.
    const double t = ((px - ex) * fx + (pz - ez) * fz) / std::max(fh * fh, 0.01);
    const double cx = ex + fx * t, cy = ey + fy * t, cz = ez + fz * t;
    // The eye, back from the pivot along the new line of sight, turned about the vertical.
    const double d = std::max(t, 0.0);
    const double ny = std::min(to_pitch, pitch) * kUnit, nyaw = (yaw + dyaw) * kUnit;
    const double nfy = std::sin(ny), nfh = std::cos(ny);
    const double nfx = -std::sin(nyaw) * nfh, nfz = -std::cos(nyaw) * nfh;
    pokef(cam + kCamEye, cx - nfx * d);
    pokef(cam + kCamEye + 4, cy - nfy * d);
    pokef(cam + kCamEye + 8, cz - nfz * d);
    mem_w32(cam + kCamPitch, (uint32_t)to_pitch);
    mem_w32(cam + kCamYaw, (uint32_t)wrap((int64_t)yaw + dyaw));
}

bool camera_free() { return s_camera.get() == 1 && !netplay::active(); }
bool camera_set_free() { return s_camera.value() == 1; }
bool camera_mouse_set() { return s_mouse.value(); }

bool turns_camera(int port) { return port >= 0 && port < 4 && camera_free_now() && g_host[port].on && g_live[port].load(); }

bool game_camera_mouse(float& x, float& y) {
    if (!mouse_on()) return false;
    x = s_mouse_speed.get() * (s_mouse_invert_x ? -1.0f : 1.0f);
    y = s_mouse_speed.get() * (s_mouse_invert_y ? -1.0f : 1.0f);
    return true;
}

}  // namespace free_aim

// The patch at 8003F868, in fn_8003F224 (the camera task's update), right after it has copied
// its controllers' blended result into the task (r30).
extern "C" void sfa_freecam_orbit(CPU* c) {
    using namespace free_aim;
    const uint32_t cam = c->r[30];
    const uint32_t player = peek(cam + kCamPlayer);
    if (player > 3) return;
    Guest& g = g_guest[player];
    const uint32_t pilot = peek(kPlayers + kPlayerStride * player);
    const uint32_t update = camera_free() ? controller_update(cam) : 0;
    const bool want = camera_free() && is_object(pilot) && game_mode::of_player((int)player) == game_mode::Mode::OnFoot &&
                      game_mode::controls_of((int)player) == game_mode::Controls::DualStick && follows_pilot(update);
    if (getenv("SFASSAULT_FREECAM_LOG") && update != g.ctrl_update)
        fprintf(stderr, "[freecam] player %u: camera controller %08X (%s)\n", player + 1, update, want ? "follows" : "left alone");
    g.ctrl_update = update;
    if (!want) {
        // Turns made while the camera cannot follow are dropped, not saved up for later.
        g.active = false;
        g.aiming = false;
        g.cam = 0;
        g_live[player] = false;
        std::lock_guard<std::mutex> l(g_lock);
        g_pending[player] = Pending();
        return;
    }
    // This frame's turn, from the filter, or from the log in a replay.
    Pending pe;
    {
        std::lock_guard<std::mutex> l(g_lock);
        pe = g_pending[player];
        g_pending[player] = Pending();
    }
    float v[3] = {pe.yaw, pe.pitch, pe.align};
    bool valid = true;
    static const char* const kKinds[4] = {"freecam1", "freecam2", "freecam3", "freecam4"};
    input_pose(kKinds[player], &valid, v, 3);
    const int32_t yaw = (int32_t)peek(cam + kCamYaw), pitch = (int32_t)peek(cam + kCamPitch);
    if (!g.active) {
        g.active = true;
        g.heading = wrap((int64_t)yaw - 0x8000);
        g.pitch = pitch;
    }
    g.heading = std::remainder(g.heading + v[0] * kDeg, 65536.0);
    g.pitch = std::clamp(g.pitch + v[1] * kDeg, (double)kPitchMin, (double)kPitchMax);
    const int32_t heading = (int32_t)std::lround(g.heading), tilt = (int32_t)std::lround(g.pitch);
    orbit(cam, pilot, wrap((int64_t)heading + 0x8000 - yaw), tilt);
    g_heading[player] = heading;
    g_live[player] = true;
    g.cam = cam;

    // The pilot: turned to the camera's way while it walks or shoots (Aim = Free: always),
    // aiming at the point at the centre of the screen.
    g.aiming = s_aim.get() == 1 || v[2] != 0.0f;
    if (!g.aiming) return;
    const double ex = peekf(cam + kCamEye), ey = peekf(cam + kCamEye + 4), ez = peekf(cam + kCamEye + 8);
    const double fy = std::sin(tilt * kUnit), fh = std::cos(tilt * kUnit);
    const double fx = -std::sin((heading + 0x8000) * kUnit) * fh, fz = -std::cos((heading + 0x8000) * kUnit) * fh;
    const double qx = ex + fx * kConverge - peekf(pilot + kPilotPos), qz = ez + fz * kConverge - peekf(pilot + kPilotPos + 8);
    const double qy = ey + fy * kConverge - (peekf(pilot + kPilotPos + 4) + 1.0);
    const int32_t aim_yaw = wrap(std::lround(std::atan2(qx, qz) / kUnit));
    const int32_t aim_pitch = std::clamp((int32_t)std::lround(-std::atan2(qy, std::hypot(qx, qz)) / kUnit), -12288, 12288);
    poke16(pilot + kPilotYaw, aim_yaw);
    poke16(pilot + kPilotYawRate, 0);
    poke16(pilot + kPilotAimYaw, aim_yaw);
    poke16(pilot + kPilotAimYawOffset, 0);
    poke16(pilot + kPilotAimPitch, aim_pitch);
    poke16(pilot + kPilotAimPitchTo, aim_pitch);
}

namespace free_aim {
namespace {

// The camera task's line of sight: the eye and a unit vector along the view.
struct Sight {
    double ex, ey, ez, fx, fy, fz;
};
Sight sight_of(uint32_t cam) {
    const int32_t pitch = (int32_t)peek(cam + kCamPitch), yaw = (int32_t)peek(cam + kCamYaw);
    const double fh = std::cos(pitch * kUnit);
    return {peekf(cam + kCamEye), peekf(cam + kCamEye + 4), peekf(cam + kCamEye + 8),
            -std::sin(yaw * kUnit) * fh, std::sin(pitch * kUnit), -std::cos(yaw * kUnit) * fh};
}

// The reticle point for the lock search that sfa_freeaim_lock set up, while it runs.
struct Reticle {
    bool on = false;
    double x = 0, y = 0, z = 0;
};
Reticle g_reticle;

}  // namespace
}  // namespace free_aim

// The patch at 80077CCC, in fn_80077AF4 (the pilot's update), just before it calls
// fn_800335CC, which builds the aim direction, the reticle and the lock-on from the gun (r5)
// and a direction (r6). While the pilot aims along the free camera's line of sight, the
// direction becomes the one from the gun to the point kConverge along the line of sight, and
// the reticle point moves to that point (sfa_freeaim_reticle), so the reticle and the lock
// search's box sit at the centre of the screen. With Camera = Original, it returns at once.
extern "C" void sfa_freeaim_lock(CPU* c) {
    using namespace free_aim;
    g_reticle.on = false;
    if (!camera_free()) return;
    const uint32_t pilot = c->r[30];
    int player = -1;
    for (int i = 0; i < 4; i++)
        if (peek(kPlayers + kPlayerStride * i) == pilot) player = i;
    if (player < 0) return;
    const Guest& g = g_guest[player];
    if (!g.aiming || !is_object(g.cam)) return;
    const Sight s = sight_of(g.cam);
    const double px = s.ex + s.fx * kConverge, py = s.ey + s.fy * kConverge, pz = s.ez + s.fz * kConverge;
    const double dx = px - peekf(c->r[5]), dy = py - peekf(c->r[5] + 4), dz = pz - peekf(c->r[5] + 8);
    const double n = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (n < 1e-3) return;
    pokef(c->r[6], dx / n);
    pokef(c->r[6] + 4, dy / n);
    pokef(c->r[6] + 8, dz / n);
    g_reticle = {true, px, py, pz};
}

// After that call: the reticle point is only for that one search.
extern "C" void sfa_freeaim_lock_done(void) { free_aim::g_reticle.on = false; }

// The patch at 800337F0, in fn_800335CC, after it has put the reticle point (r1+108) at the
// gun plus the aim direction times the reticle distance, before it projects it onto the
// screen. The lock search's box is centred there.
extern "C" void sfa_freeaim_reticle(CPU* c) {
    using namespace free_aim;
    if (!g_reticle.on) return;
    g_reticle.on = false;
    pokef(c->r[1] + 108, g_reticle.x);
    pokef(c->r[1] + 112, g_reticle.y);
    pokef(c->r[1] + 116, g_reticle.z);
}

// --- A developer's probe, for docs/dev/free-aim.md ---
//
// SFASSAULT_FREEAIM_LOG=<item>,...: each guest frame with player 1 on foot, prints the frame
// and each item: a hex address, p+<hex> (from player 1's pilot), c+<hex> (from player 1's
// camera task) or *<hex>+<hex> (through the word at an address); <item>#<hex bytes> prints a
// range. SFASSAULT_FREEAIM_SKIP, _EVERY and _FRAMES pick the frames; after _FRAMES the run ends.
// SFASSAULT_FREEAIM_UNTIL=<frame> ends the run at that submitted frame.
namespace free_aim {
namespace {

uint32_t g_camera[4];  // each player's camera task, as fn_8003ED3C last handed it over

struct Item {
    int base;  // 0 absolute, 1 pilot, 2 through a pointer, 3 camera task
    uint32_t ptr, off;
    uint32_t words = 1;
};
uint32_t env_num(const char* name, uint32_t def) { return getenv(name) ? (uint32_t)atoi(getenv(name)) : def; }
const uint32_t g_every = std::max<uint32_t>(1, env_num("SFASSAULT_FREEAIM_EVERY", 1));
const uint32_t g_limit = env_num("SFASSAULT_FREEAIM_FRAMES", 0);
const uint32_t g_skip = env_num("SFASSAULT_FREEAIM_SKIP", 0);
const uint32_t g_until = env_num("SFASSAULT_FREEAIM_UNTIL", 0);  // a frame: the run ends there
const uint32_t g_from = env_num("SFASSAULT_FREEAIM_FROM", 0);    // a frame: the probe starts there
uint32_t g_seen = 0;
std::vector<Item> g_items = [] {
    std::vector<Item> v;
    const char* e = getenv("SFASSAULT_FREEAIM_LOG");
    if (!e) return v;
    std::string s = e;
    size_t p = 0;
    while (p < s.size()) {
        size_t q = s.find(',', p);
        if (q == std::string::npos) q = s.size();
        std::string t = s.substr(p, q - p);
        p = q + 1;
        Item it{0, 0, 0};
        const size_t hash = t.find('#');
        if (hash != std::string::npos) {
            it.words = std::max<uint32_t>(1, (uint32_t)strtoul(t.c_str() + hash + 1, nullptr, 16) / 4);
            t = t.substr(0, hash);
        }
        if (t.empty()) continue;
        if (t.rfind("p+", 0) == 0 || t.rfind("c+", 0) == 0) {
            it.base = t[0] == 'p' ? 1 : 3;
            it.off = (uint32_t)strtoul(t.c_str() + 2, nullptr, 16);
        } else if (t[0] == '*') {
            it.base = 2;
            char* end;
            it.ptr = (uint32_t)strtoul(t.c_str() + 1, &end, 16);
            it.off = *end == '+' ? (uint32_t)strtoul(end + 1, nullptr, 16) : 0;
        } else {
            it.off = (uint32_t)strtoul(t.c_str(), nullptr, 16);
        }
        v.push_back(it);
    }
    return v;
}();

// SFASSAULT_FREEAIM_TARGETS=1 (with the probe on): each logged frame, the lockable objects in
// the game's target pool (docs/dev/free-aim.md, "Lock-on"): ID, flags, distance from the
// pilot, height above it, the angles off the camera's line of sight (right and up), and its
// velocity (units a second). LOCK marks player 1's lock.
void log_targets(uint32_t frame, uint32_t pilot) {
    const uint32_t pool = peek(0x802A65A0), count = peek(0x802A65A8) >> 16, cam = g_camera[0];
    if (!is_object(pool) || !is_object(cam) || !is_object(pilot) || count > 300) return;
    const double px = peekf(pilot + kPilotPos), py = peekf(pilot + kPilotPos + 4), pz = peekf(pilot + kPilotPos + 8);
    const double ex = peekf(cam + kCamEye), ey = peekf(cam + kCamEye + 4), ez = peekf(cam + kCamEye + 8);
    const int32_t pitch = (int32_t)peek(cam + kCamPitch), yaw = (int32_t)peek(cam + kCamYaw);
    const double fh = std::cos(pitch * kUnit), fx = -std::sin(yaw * kUnit) * fh, fy = std::sin(pitch * kUnit),
                 fz = -std::cos(yaw * kUnit) * fh;
    const uint32_t lock = peek(0x802B2530);
    for (uint32_t i = 0; i < count; i++) {
        const uint32_t e = pool + 0xA0 * i, obj = peek(e);
        if (!is_object(obj) || peek(e + 4) != peek(obj)) continue;
        const uint32_t flags = peek(obj + 200) >> 16;
        const double tx = peekf(e + 0x40), ty = peekf(e + 0x44), tz = peekf(e + 0x48);
        const double dist = std::sqrt((tx - px) * (tx - px) + (ty - py) * (ty - py) + (tz - pz) * (tz - pz));
        if (dist > 400 && peek(obj) != lock) continue;
        // The angles off the line of sight: to the right (yaw) and up (pitch), in degrees.
        const double dx = tx - ex, dy = ty - ey, dz = tz - ez;
        const double h_t = std::atan2(-dx, -dz), h_f = std::atan2(-fx, -fz);
        double ah = std::remainder(h_f - h_t, 2 * kPi) * 180 / kPi;
        const double av = (std::atan2(dy, std::hypot(dx, dz)) - std::asin(std::clamp(fy, -1.0, 1.0))) * 180 / kPi;
        if ((std::fabs(ah) > 30 || std::fabs(av) > 30) && peek(obj) != lock) continue;
        fprintf(stderr, "[target] %u id %X flags %04X dist %.1f up %.1f right %.1f above %.1f vel %.2f %.2f %.2f%s\n", frame,
                peek(obj), flags, dist, ty - py, ah, av, peekf(e + 0x90), peekf(e + 0x94), peekf(e + 0x98),
                peek(obj) == lock ? " LOCK" : "");
    }
}

void log_frame(uint32_t frame) {
    if (g_until && frame >= g_until) {
        fflush(stderr);
        std::_Exit(0);
    }
    if (g_items.empty() || frame < g_from || game_mode::of_player(0) != game_mode::Mode::OnFoot) return;
    const uint32_t n = g_seen++;
    if (n < g_skip || (n - g_skip) % g_every) return;
    const uint32_t pilot = peek(kPlayers);
    std::string line;
    char buf[64];
    snprintf(buf, sizeof(buf), "[freeaim] %u pilot %08X cam %08X", frame, pilot, g_camera[0]);
    line += buf;
    for (const Item& it : g_items) {
        const uint32_t a0 = it.base == 1 ? pilot + it.off
                            : it.base == 3 ? g_camera[0] + it.off
                            : it.base == 2 ? peek(it.ptr) + it.off
                                           : it.off;
        for (uint32_t w = 0; w < it.words; w++) {
            const uint32_t a = a0 + 4 * w;
            snprintf(buf, sizeof(buf), " %08X=%08X(%g)", a, peek(a), peekf(a));
            line += buf;
        }
    }
    line += '\n';
    fwrite(line.data(), 1, line.size(), stderr);
    if (getenv("SFASSAULT_FREEAIM_TARGETS")) log_targets(frame, pilot);
    if (g_limit && n >= g_skip + g_limit) {
        fflush(stderr);
        std::_Exit(0);
    }
}

const bool g_hooked = (settings::on_guest_frame(log_frame), true);

}  // namespace
}  // namespace free_aim

// The patch at 8003F144, in fn_8003ED3C, just before it builds a player's view from the
// camera task (r31). Only the probe uses it.
extern "C" void sfa_freecam_view(CPU* c) {
    const uint32_t cam = c->r[31];
    const uint32_t player = free_aim::peek(cam + 0x114);
    if (player < 4) free_aim::g_camera[player] = cam;
}
