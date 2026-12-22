// The port's own button pictures, drawn in code (issue #210): plain shapes with letters, in
// the port's own stroke font. No textures, no logos. Pure functions on RGBA8 pixels
// (red in the low byte, row 0 the top), so they can be tested without the game.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace button_art {

enum class Shape : uint8_t { Round, Pill, Key, Stick };  // a face button, a shoulder or a word, a key, a stick
enum class Icon : uint8_t {
    None,  // the text
    Cross, Ring, Square, Triangle,        // face buttons known by a shape
    South, East, West, North,             // a face button known only by its place: four dots, one full
    PadUp, PadDown, PadLeft, PadRight,    // the D-pad, one arm full
    Up, Down, Left, Right,                // arrow keys
    Arrows,                               // the four arrow keys together
    Menu,                                 // three lines
};

// What one button looks like.
struct Badge {
    Shape shape = Shape::Pill;
    Icon icon = Icon::None;
    std::string text;       // capitals, digits and the marks on keys
    std::string narrow;     // the text to use where `text` would be too small; may be empty
};

// The badge for a button or key named as input_ports::prompt names it ("RT", "Cross",
// "Bottom button", "Return"); `key`: it is on the keyboard or the mouse. A whole stick is "Left
// stick" or "Right stick", and the four arrow keys are "Arrows".
Badge badge_for(const std::string& name, bool key);

// A picture's pixels, w * h.
struct Canvas {
    uint32_t w = 0, h = 0;
    std::vector<uint32_t> px;
};

// `src` (w by h) enlarged `scale` times, each new pixel weighted between the four nearest, as
// a texture filter would show it.
Canvas enlarge(const uint32_t* src, uint32_t w, uint32_t h, uint32_t scale);

// A rectangle in the original picture's pixels.
struct Rect { float x, y, w, h; };

// Clears `r` to nothing, or, with column >= 0, to the pixels of that column of the original
// picture, row by row (a background that runs across the picture).
void erase(Canvas& c, uint32_t scale, const Rect& r, int column);
// Draws the badge as large as fits in `r`, in the middle.
void draw(Canvas& c, uint32_t scale, const Rect& r, const Badge& b);

}  // namespace button_art
