// See button_art.h. Every shape is a distance: a pixel's share of a shape is how far its
// centre lies inside the shape's edge, in pixels, clamped to one, which gives smooth edges
// at any scale.
#include "button_art.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>

namespace button_art {
namespace {

struct Vec { float x, y; };

float seg_dist(Vec p, Vec a, Vec b) {
    const float dx = b.x - a.x, dy = b.y - a.y, len2 = dx * dx + dy * dy;
    const float t = len2 > 0 ? std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / len2, 0.0f, 1.0f) : 0.0f;
    return std::hypot(p.x - a.x - t * dx, p.y - a.y - t * dy);
}

// Signed distance to a rectangle with round corners, about its centre.
float box_dist(Vec p, float hw, float hh, float r) {
    const float qx = std::fabs(p.x) - hw + r, qy = std::fabs(p.y) - hh + r;
    return std::hypot(std::max(qx, 0.0f), std::max(qy, 0.0f)) + std::min(std::max(qx, qy), 0.0f) - r;
}

// ---- The font ----
//
// Each letter is a few strokes on a grid 4 wide and 6 high, y down: pairs of digits are
// points, a space lifts the pen. Drawn with round ends.
const char* strokes(char c) {
    switch (c) {
    case 'A': return "062046 1434";
    case 'B': return "06003041423303 3344453606";
    case 'C': return "4130100105163645";
    case 'D': return "0600304145360600";
    case 'E': return "40000646 0333";
    case 'F': return "400006 0333";
    case 'G': return "4130100105163645432343";
    case 'H': return "0006 4046 0343";
    case 'I': return "2026";
    case 'J': return "404536160504";
    case 'K': return "0006 4003 1346";
    case 'L': return "000646";
    case 'M': return "0600234046";
    case 'N': return "06004640";
    case 'O': return "103041453616050110";
    case 'P': return "0600304142330333";
    case 'Q': return "103041453616050110 2446";
    case 'R': return "06003041423303 2346";
    case 'S': return "413010010213334445361605";
    case 'T': return "0040 2026";
    case 'U': return "000516364540";
    case 'V': return "002640";
    case 'W': return "0016233640";
    case 'X': return "0046 4006";
    case 'Y': return "002340 2326";
    case 'Z': return "00400646";
    case '0': return "103041453616050110 1531";
    case '1': return "112026 1636";
    case '2': return "01103041420646";
    case '3': return "01103041423313334445361605";
    case '4': return "36300444";
    case '5': return "400002324345361605";
    case '6': return "4130100105163645443303";
    case '7': return "004016";
    case '8': return "103041423313020110 1304051636454433";
    case '9': return "4313020110304145361605";
    case '-': return "1333";
    case '=': return "0242 0444";
    case '/': return "0640";
    case '\\': return "0046";
    case '[': return "30101636";
    case ']': return "10303616";
    case ';': return "2121 2416";
    case '\'': return "2022";
    case ',': return "2516";
    case '.': return "2626";
    case '`': return "1021";
    case '+': return "2125 0343";
    case '*': return "2125 0244 4204";
    case '#': return "1016 3036 0242 0444";
    default: return nullptr;
    }
}

struct Stroke { Vec a, b; };
// The strokes of one letter; a mark the font does not have is an empty box.
void letter(char c, std::vector<Stroke>& out) {
    const char* s = strokes(c);
    if (!s) s = "0040460600";
    bool pen = false;
    Vec last{};
    while (*s) {
        if (*s == ' ') {
            pen = false;
            s++;
            continue;
        }
        const char x = *s++;
        const Vec p{(float)(x - '0'), (float)(*s++ - '0')};
        if (pen) out.push_back({last, p});
        last = p;
        pen = true;
    }
}

float advance(char c) { return c == ' ' ? 3.0f : 5.6f; }
float text_width(const std::string& t) {  // in grid units, from the first stroke to the last
    float w = 0;
    for (char c : t) w += advance(c);
    return std::max(w - 1.6f, 1.0f);
}

// ---- Painting ----

constexpr uint32_t rgb(uint32_t hex) { return (hex >> 16 & 0xFF) | (hex & 0xFF00) | (hex & 0xFF) << 16; }
constexpr uint32_t kBody = rgb(0x20262E), kRim = rgb(0xC9D2DB), kInk = rgb(0xFFFFFF), kDim = rgb(0x76808B);
constexpr uint32_t kCap = rgb(0xE8ECEF), kCapSide = rgb(0x8C969F), kCapInk = rgb(0x1B2026);

void blend(uint32_t& d, uint32_t color, float a) {
    if (a <= 0) return;
    a = std::min(a, 1.0f);
    const float da = (d >> 24) / 255.0f, oa = a + da * (1 - a);
    uint32_t out = (uint32_t)std::lround(oa * 255) << 24;
    for (int s = 0; s < 24; s += 8) {
        const float v = ((color >> s & 0xFF) * a + (d >> s & 0xFF) * da * (1 - a)) / oa;
        out |= (uint32_t)std::clamp((int)std::lround(v), 0, 255) << s;
    }
    d = out;
}

// Paints where `dist` (in the canvas's pixels, negative inside) says, in the box given.
template <class F>
void paint(Canvas& c, Vec mid, float hw, float hh, uint32_t color, F dist) {
    const int x0 = std::max(0, (int)std::floor(mid.x - hw - 1)), x1 = std::min((int)c.w, (int)std::ceil(mid.x + hw + 1));
    const int y0 = std::max(0, (int)std::floor(mid.y - hh - 1)), y1 = std::min((int)c.h, (int)std::ceil(mid.y + hh + 1));
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++)
            blend(c.px[(size_t)y * c.w + x], color, 0.5f - dist(Vec{x + 0.5f - mid.x, y + 0.5f - mid.y}));
}

void line_art(Canvas& c, Vec mid, float hw, float hh, uint32_t color, float radius, const std::vector<Stroke>& s) {
    paint(c, mid, hw + radius, hh + radius, color, [&](Vec p) {
        float d = 1e9f;
        for (const Stroke& k : s) d = std::min(d, seg_dist(p, k.a, k.b));
        return d - radius;
    });
}

// `t` in the middle of a box, as high as fits: squeezed to three quarters of its width at most,
// then made lower.
void text(Canvas& c, Vec mid, float w, float h, uint32_t color, const std::string& t) {
    const float units = text_width(t);
    float uy = h / 7.0f, ux = uy;  // 6 of the grid and half a stroke on each side
    if ((units + 1) * ux > w) ux = w / (units + 1);
    uy = std::min(uy, ux / 0.75f);
    const float r = std::max(0.62f * std::min(ux, uy), 0.45f);
    std::vector<Stroke> all;
    float x = -units * ux / 2;
    for (char ch : t) {
        std::vector<Stroke> one;
        if (ch != ' ') letter(ch, one);
        for (Stroke s : one)
            all.push_back({{x + s.a.x * ux, (s.a.y - 3) * uy}, {x + s.b.x * ux, (s.b.y - 3) * uy}});
        x += advance(ch) * ux;
    }
    line_art(c, mid, units * ux / 2, 3 * uy, color, r, all);
}

// An icon in a circle of radius `r`.
void icon(Canvas& c, Vec mid, float r, uint32_t ink, uint32_t dim, Icon i) {
    const float s = r * 0.46f, pen = std::max(r * 0.12f, 0.5f);
    auto lines = [&](std::vector<Stroke> v) { line_art(c, mid, r, r, ink, pen, v); };
    switch (i) {
    case Icon::Cross: lines({{{-s, -s}, {s, s}}, {{-s, s}, {s, -s}}}); break;
    case Icon::Ring:
        paint(c, mid, r, r, ink, [&](Vec p) { return std::fabs(std::hypot(p.x, p.y) - s * 1.1f) - pen; });
        break;
    case Icon::Square:
        lines({{{-s, -s}, {s, -s}}, {{s, -s}, {s, s}}, {{s, s}, {-s, s}}, {{-s, s}, {-s, -s}}});
        break;
    case Icon::Triangle: {
        const float k = s * 1.15f;
        lines({{{0, -k}, {k, k * 0.72f}}, {{k, k * 0.72f}, {-k, k * 0.72f}}, {{-k, k * 0.72f}, {0, -k}}});
        break;
    }
    case Icon::South: case Icon::East: case Icon::West: case Icon::North: {
        const Vec at[4] = {{0, 1}, {1, 0}, {-1, 0}, {0, -1}};
        for (int n = 0; n < 4; n++) {
            const bool on = n == (int)i - (int)Icon::South;
            const float d = r * 0.5f, q = r * (on ? 0.27f : 0.17f);
            paint(c, {mid.x + at[n].x * d, mid.y + at[n].y * d}, q, q, on ? ink : dim,
                  [&](Vec p) { return std::hypot(p.x, p.y) - q; });
        }
        break;
    }
    case Icon::PadUp: case Icon::PadDown: case Icon::PadLeft: case Icon::PadRight: {
        const Vec at[4] = {{0, -1}, {0, 1}, {-1, 0}, {1, 0}};
        const float a = r * 0.2f, d = r * 0.42f;
        paint(c, mid, a, a, dim, [&](Vec p) { return box_dist(p, a, a, 0); });
        for (int n = 0; n < 4; n++) {
            const bool on = n == (int)i - (int)Icon::PadUp, up = n < 2;
            paint(c, {mid.x + at[n].x * d, mid.y + at[n].y * d}, a, a, on ? ink : dim,
                  [&](Vec p) { return box_dist(p, up ? a : a * 1.1f, up ? a * 1.1f : a, a * 0.3f); });
        }
        break;
    }
    case Icon::Up: lines({{{0, s}, {0, -s}}, {{-s * 0.7f, -s * 0.2f}, {0, -s}}, {{s * 0.7f, -s * 0.2f}, {0, -s}}}); break;
    case Icon::Down: lines({{{0, -s}, {0, s}}, {{-s * 0.7f, s * 0.2f}, {0, s}}, {{s * 0.7f, s * 0.2f}, {0, s}}}); break;
    case Icon::Left: lines({{{s, 0}, {-s, 0}}, {{-s * 0.2f, -s * 0.7f}, {-s, 0}}, {{-s * 0.2f, s * 0.7f}, {-s, 0}}}); break;
    case Icon::Right: lines({{{-s, 0}, {s, 0}}, {{s * 0.2f, -s * 0.7f}, {s, 0}}, {{s * 0.2f, s * 0.7f}, {s, 0}}}); break;
    case Icon::Arrows: {
        const Vec to[4] = {{0, -1}, {0, 1}, {-1, 0}, {1, 0}};
        const float far = r * 0.74f, near = r * 0.46f, side = r * 0.26f;
        std::vector<Stroke> v;
        for (const Vec& t : to) {
            const Vec tip{t.x * far, t.y * far};
            v.push_back({{t.x * near + t.y * side, t.y * near + t.x * side}, tip});
            v.push_back({{t.x * near - t.y * side, t.y * near - t.x * side}, tip});
        }
        lines(v);
        break;
    }
    case Icon::Menu:
        lines({{{-s, -s * 0.8f}, {s, -s * 0.8f}}, {{-s, 0}, {s, 0}}, {{-s, s * 0.8f}, {s, s * 0.8f}}});
        break;
    default: break;
    }
}

std::string upper(std::string s) {
    for (char& c : s) c = (char)toupper((unsigned char)c);
    return s;
}

}  // namespace

Badge badge_for(const std::string& name, bool key) {
    struct Known { const char* name; Shape shape; Icon icon; const char* text; const char* narrow; };
    static const Known kPad[] = {
        {"Cross", Shape::Round, Icon::Cross, "", ""},
        {"Circle", Shape::Round, Icon::Ring, "", ""},
        {"Square", Shape::Round, Icon::Square, "", ""},
        {"Triangle", Shape::Round, Icon::Triangle, "", ""},
        {"Bottom button", Shape::Round, Icon::South, "", ""},
        {"Right button", Shape::Round, Icon::East, "", ""},
        {"Left button", Shape::Round, Icon::West, "", ""},
        {"Top button", Shape::Round, Icon::North, "", ""},
        {"D-pad up", Shape::Round, Icon::PadUp, "", ""},
        {"D-pad down", Shape::Round, Icon::PadDown, "", ""},
        {"D-pad left", Shape::Round, Icon::PadLeft, "", ""},
        {"D-pad right", Shape::Round, Icon::PadRight, "", ""},
        {"Menu", Shape::Round, Icon::Menu, "", ""},
        {"Options", Shape::Pill, Icon::None, "OPTIONS", "OPT"},
        {"Create", Shape::Pill, Icon::None, "CREATE", "CRE"},
        {"Select", Shape::Pill, Icon::None, "SELECT", "SEL"},
        {"Touchpad", Shape::Pill, Icon::None, "TOUCH", "PAD"},
        {"Left shoulder", Shape::Pill, Icon::None, "LB", ""},
        {"Right shoulder", Shape::Pill, Icon::None, "RB", ""},
        {"Left trigger", Shape::Pill, Icon::None, "LT", ""},
        {"Right trigger", Shape::Pill, Icon::None, "RT", ""},
        {"Left stick click", Shape::Pill, Icon::None, "LS", ""},
        {"Right stick click", Shape::Pill, Icon::None, "RS", ""},
        {"Left stick", Shape::Stick, Icon::None, "L", ""},
        {"Right stick", Shape::Stick, Icon::None, "R", ""},
        {"Paddle 1", Shape::Pill, Icon::None, "P1", ""},
        {"Paddle 2", Shape::Pill, Icon::None, "P2", ""},
        {"Paddle 3", Shape::Pill, Icon::None, "P3", ""},
        {"Paddle 4", Shape::Pill, Icon::None, "P4", ""},
    };
    static const Known kKeys[] = {
        {"Return", Shape::Key, Icon::None, "ENTER", "ENT"},
        {"Space", Shape::Key, Icon::None, "SPACE", "SPC"},
        {"Backspace", Shape::Key, Icon::None, "BKSP", "BKS"},
        {"Escape", Shape::Key, Icon::None, "ESC", ""},
        {"CapsLock", Shape::Key, Icon::None, "CAPS", "CAP"},
        {"Left Shift", Shape::Key, Icon::None, "SHIFT", "SHF"},
        {"Right Shift", Shape::Key, Icon::None, "SHIFT", "SHF"},
        {"Left Ctrl", Shape::Key, Icon::None, "CTRL", "CTL"},
        {"Right Ctrl", Shape::Key, Icon::None, "CTRL", "CTL"},
        {"Left Alt", Shape::Key, Icon::None, "ALT", ""},
        {"Right Alt", Shape::Key, Icon::None, "ALT", ""},
        {"Up", Shape::Key, Icon::Up, "", ""},
        {"Down", Shape::Key, Icon::Down, "", ""},
        {"Left", Shape::Key, Icon::Left, "", ""},
        {"Right", Shape::Key, Icon::Right, "", ""},
        {"Arrows", Shape::Key, Icon::Arrows, "", ""},
        {"Left mouse button", Shape::Key, Icon::None, "LMB", ""},
        {"Right mouse button", Shape::Key, Icon::None, "RMB", ""},
        {"Middle mouse button", Shape::Key, Icon::None, "MMB", ""},
        {"Mouse button 4", Shape::Key, Icon::None, "MB4", ""},
        {"Mouse button 5", Shape::Key, Icon::None, "MB5", ""},
    };
    Badge b;
    const Known* const first = key ? std::begin(kKeys) : std::begin(kPad);
    const Known* const last = key ? std::end(kKeys) : std::end(kPad);
    for (const Known* k = first; k != last; k++)
        if (name == k->name) {
            b.shape = k->shape;
            b.icon = k->icon;
            b.text = k->text;
            b.narrow = k->narrow;
            return b;
        }
    b.text = upper(name);
    if (key && b.text.compare(0, 7, "KEYPAD ") == 0) b.text = "KP" + b.text.substr(7);
    b.shape = key ? Shape::Key : b.text.size() == 1 ? Shape::Round : Shape::Pill;
    if (b.text.size() > 4) b.narrow = b.text.substr(0, 3);
    return b;
}

Canvas enlarge(const uint32_t* src, uint32_t w, uint32_t h, uint32_t scale) {
    Canvas c;
    c.w = w * scale;
    c.h = h * scale;
    c.px.resize((size_t)c.w * c.h);
    if (scale == 1) {
        memcpy(c.px.data(), src, c.px.size() * 4);
        return c;
    }
    auto at = [&](int x, int y) {
        return src[(size_t)std::clamp(y, 0, (int)h - 1) * w + std::clamp(x, 0, (int)w - 1)];
    };
    for (uint32_t y = 0; y < c.h; y++) {
        const float fy = (y + 0.5f) / scale - 0.5f;
        const int y0 = (int)std::floor(fy);
        const float ty = fy - y0;
        for (uint32_t x = 0; x < c.w; x++) {
            const float fx = (x + 0.5f) / scale - 0.5f;
            const int x0 = (int)std::floor(fx);
            const float tx = fx - x0;
            const uint32_t q[4] = {at(x0, y0), at(x0 + 1, y0), at(x0, y0 + 1), at(x0 + 1, y0 + 1)};
            const float k[4] = {(1 - tx) * (1 - ty), tx * (1 - ty), (1 - tx) * ty, tx * ty};
            uint32_t out = 0;
            for (int s = 0; s < 32; s += 8) {
                float v = 0;
                for (int i = 0; i < 4; i++) v += (q[i] >> s & 0xFF) * k[i];
                out |= (uint32_t)std::lround(v) << s;
            }
            c.px[(size_t)y * c.w + x] = out;
        }
    }
    return c;
}

void erase(Canvas& c, uint32_t scale, const Rect& r, int column) {
    const uint32_t x0 = (uint32_t)std::max(r.x * scale, 0.0f), y0 = (uint32_t)std::max(r.y * scale, 0.0f);
    const uint32_t x1 = std::min((uint32_t)((r.x + r.w) * scale), c.w);
    const uint32_t y1 = std::min((uint32_t)((r.y + r.h) * scale), c.h);
    // The middle of the column. At an even scale that is between two pixels, and the left one has
    // a little of the column before it.
    const uint32_t from = column < 0 ? 0 : std::min((uint32_t)column * scale + (scale - 1) / 2, c.w - 1);
    for (uint32_t y = y0; y < y1; y++) {
        const uint32_t v = column < 0 ? 0 : c.px[(size_t)y * c.w + from];
        for (uint32_t x = x0; x < x1; x++) c.px[(size_t)y * c.w + x] = v;
    }
}

void draw(Canvas& c, uint32_t scale, const Rect& r, const Badge& b) {
    const Vec mid{(r.x + r.w / 2) * scale, (r.y + r.h / 2) * scale};
    const float h = r.h * scale, max_w = r.w * scale;
    const bool words = b.icon == Icon::None;
    // The text's width at its full height, and the shape round it.
    std::string t = b.text;
    auto wanted = [&](const std::string& s) { return (text_width(s) + 1) * h * 0.58f / 7.0f + h * 0.62f; };
    if (words && wanted(t) > max_w * 1.35f && !b.narrow.empty()) t = b.narrow;
    float w = std::min(h, max_w);
    if (words && (b.shape == Shape::Pill || t.size() > 1)) w = std::clamp(wanted(t), w, max_w);
    const bool round = b.shape == Shape::Round || b.shape == Shape::Stick;
    const float hw = w / 2, hh = round ? hw : h / 2;
    const float rim = std::max(hh * 0.13f, 0.7f);
    if (b.shape == Shape::Key) {
        // A key: a light cap with a darker side below it.
        const float corner = hh * 0.34f, side = hh * 0.2f;
        paint(c, mid, hw, hh, kBody, [&](Vec p) { return box_dist(p, hw, hh, corner); });
        paint(c, mid, hw, hh, kCapSide, [&](Vec p) { return box_dist(p, hw - rim * 0.7f, hh - rim * 0.7f, corner * 0.8f); });
        const Vec top{mid.x, mid.y - side / 2};
        const float tw = hw - rim * 0.7f, th = hh - rim * 0.7f - side / 2;
        paint(c, top, tw, th, kCap, [&](Vec p) { return box_dist(p, tw, th, corner * 0.8f); });
        if (words) text(c, top, 2 * tw - h * 0.16f, h * 0.56f, kCapInk, t);
        else icon(c, top, th * 1.15f, kCapInk, kCapSide, b.icon);
        return;
    }
    const float corner = round ? hw : hh * 0.62f;
    paint(c, mid, hw, hh, kRim, [&](Vec p) { return box_dist(p, hw, hh, corner); });
    paint(c, mid, hw, hh, kBody, [&](Vec p) { return box_dist(p, hw - rim, hh - rim, std::max(corner - rim, 0.0f)); });
    if (b.shape == Shape::Stick) {
        // A stick from above: a cap in a wide ring.
        const float cap = hw * 0.68f;
        paint(c, mid, cap, cap, kDim, [&](Vec p) { return std::fabs(std::hypot(p.x, p.y) - cap) - rim * 0.5f; });
        text(c, mid, 1.3f * cap, 1.3f * cap, kInk, t);
        return;
    }
    if (words) text(c, mid, 2 * hw - h * (round ? 0.3f : 0.26f), hh * 2 * 0.58f, kInk, t);
    else icon(c, mid, hh - rim * 0.5f, kInk, kDim, b.icon);
}

}  // namespace button_art
