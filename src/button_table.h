// The game's pictures with a button in them (issue #210), by the renderer's content hash
// (TexData::hash, the draw log's `t0=`). Found by decoding every texture on the USA disc
// (GF7E01, revision 0) and looking: docs/dev/button-prompts.md lists each one, where it
// shows and what it is for. Only hashes, sizes and places are here, nothing of the game's.
#pragma once
#include "button_art.h"

#include <cstdint>

namespace button_table {

constexpr int kNone = -2;   // the badge covers the game's button: nothing to clear
constexpr int kClear = -1;  // clear to nothing (a picture with a clear background)
// The same, with a pixel and a half more on each side: a cell of a picture whose parts are drawn alone.
// The badge stays off the cell's edge, where a filter would show it in the next cell's draw.
constexpr int kCell = -3;

// One button in a picture: where it is, the column whose pixels are the background there, and
// the pad control it names, as input_ports::prompt takes it.
struct Spot {
    button_art::Rect at;
    int background;  // kNone, kClear, kCell or a column (the one before it should look the same)
    const char* control;
};
constexpr int kMaxSpots = 11;

// Whose button a picture names.
enum class Whose : uint8_t {
    First,  // player 1's
    View,   // the player's whose view of a split screen it lies in
};
struct Picture {
    uint64_t hash;
    uint16_t w, h;
    const char* name;
    Whose whose;
    int count;
    Spot spots[kMaxSpots];
};

constexpr Picture kPictures[] = {
    // In a mission
    {0x4fb82907e8fbfe28, 72, 56, "vehicle, large", Whose::View, 1, {{{8, 18, 60, 20}, 7, "Z"}}},
    {0x3c979afc57ef9f20, 48, 32, "vehicle, small", Whose::View, 1, {{{1.5f, 14, 45, 12}, 46, "Z"}}},
    {0x834a24c0d3df033a, 64, 56, "scope, large", Whose::View, 1, {{{1, 17, 62, 21}, kClear, "X"}}},
    {0x7eb243a6dde0f77d, 48, 32, "scope, small", Whose::View, 1, {{{0, 0, 48, 15.5f}, kClear, "X"}}},
    {0xcc66a47af5b57116, 40, 16, "Z alone", Whose::View, 1, {{{0, 0, 34, 15}, kClear, "Z"}}},
    {0xa972d3d5bc0b6d57, 152, 32, "scope's zoom, large", Whose::View, 1, {{{5, 6, 61, 21}, 80, "L"}}},
    {0xe67888e502345f9a, 88, 24, "scope's zoom, small", Whose::View, 1, {{{2, 1, 25, 17}, 40, "L"}}},
    {0x2216610ea39da9a3, 136, 32, "scope's back, large", Whose::View, 1, {{{7, 6, 61, 21}, kClear, "X"}}},
    {0x104994938cbf11d4, 80, 24, "scope's back, small", Whose::View, 1, {{{2, 1, 25, 17}, kClear, "X"}}},
    {0xd1b1329ed8750419, 168, 32, "Zoom bar", Whose::View, 1, {{{14, 4, 59, 22}, 76, "L"}}},
    {0xd5e7d7f777a4fdfa, 232, 32, "press X bar", Whose::View, 1, {{{80, 6, 59, 20}, kNone, "X"}}},
    {0x9209305e272694b5, 232, 32, "press Z bar", Whose::View, 1, {{{80, 6, 59, 20}, kNone, "Z"}}},
    // The icons in a line of dialogue: one texture with every button side by side, and each
    // draw takes the part with one of them
    {0x8ca6bda73c8c0b88, 456, 24, "dialogue icons", Whose::First, 11, {
        {{2, 0, 44, 24}, kCell, "L"}, {{50, 0, 44, 24}, kCell, "R"}, {{97, 0, 22, 24}, kCell, "stick"},
        {{121, 0, 22, 24}, kCell, "X"}, {{145, 0, 22, 24}, kCell, "Y"}, {{170, 0, 44, 24}, kCell, "Z"},
        {{217, 0, 22, 24}, kCell, "A"}, {{241, 0, 22, 24}, kCell, "B"}, {{265, 0, 22, 24}, kCell, "cstick"},
        {{290, 0, 44, 24}, kCell, "start"}, {{337, 0, 22, 24}, kCell, "dpad"}}},
    // The pause screens
    {0x79c0b01bdd73f376, 168, 264, "pause, story", Whose::First, 2, {{{28, 232, 18, 18}, 25, "B"}, {{95, 232, 19, 18}, 92, "A"}}},
    {0x67c6d8898ba2639f, 192, 216, "pause, versus", Whose::First, 2, {{{40, 184, 18, 18}, 36, "B"}, {{107, 184, 18, 18}, 103, "A"}}},
    // The title and the menus
    {0x466c28c5269b96e9, 352, 40, "player select, press Start", Whose::First, 1, {{{176, 6, 106, 30}, 170, "start"}}},
    {0xa3c69d053bab4b9f, 104, 16, "title, press Start", Whose::First, 1, {{{53, 0, 51, 16}, kClear, "start"}}},
    {0x2b558dc0885e4d86, 64, 24, "footer, back", Whose::First, 1, {{{2, 3, 18, 18}, 22, "B"}}},
    {0xfb2fe73db9cb0944, 48, 24, "footer, OK", Whose::First, 1, {{{2, 3, 18, 18}, 22, "A"}}},
    {0x9e7ec16e54a4ccd5, 120, 24, "footer, change rule", Whose::First, 1, {{{0, 4, 28, 15}, 29, "Y"}}},
    {0xe47b188e5dba42bb, 144, 24, "footer, random select", Whose::First, 1, {{{2, 4, 28, 15}, 31, "X"}}},
    {0xd75c674ecebe5122, 168, 24, "footer, new player", Whose::First, 1, {{{3, 5, 28, 15}, 32, "Y"}}},
    {0x0fad5481d10f0a50, 168, 24, "footer, character ability", Whose::First, 1, {{{2, 4, 28, 15}, 31, "X"}}},
    {0x55424eddaf2e2197, 168, 24, "footer, controller details", Whose::First, 1, {{{0, 4, 28, 15}, 29, "Y"}}},
    {0x2e1e6218b1ac3b48, 208, 24, "footer, delete player", Whose::First, 1, {{{6, 4, 28, 15}, 3, "X"}}},
    {0x818b08cd84661800, 184, 24, "footer, change letter set", Whose::First, 2, {{{0, 5, 26, 15}, 53, "L"}, {{26, 5, 27, 15}, 53, "R"}}},
    {0x6e087a99e08b630b, 104, 24, "footer, switch", Whose::First, 2, {{{0, 5, 26, 15}, 53, "L"}, {{26, 5, 27, 15}, 53, "R"}}},
    {0xb8cba03ee0a48186, 400, 200, "select vehicle", Whose::First, 2, {{{86, 166, 18, 18}, 82, "B"}, {{167, 166, 18, 18}, 163, "A"}}},
    {0x14db9b6982c03e16, 240, 240, "menu panel, narrow", Whose::First, 2, {{{56, 209, 18, 18}, 52, "B"}, {{137, 209, 18, 18}, 133, "A"}}},
    {0xb0c18c239e7e6a97, 280, 304, "menu panel, wide", Whose::First, 2, {{{74, 273, 18, 18}, 70, "B"}, {{155, 273, 18, 18}, 151, "A"}}},
    // The briefings and the results
    {0xe1300971a19b0983, 56, 24, "briefing, skip", Whose::First, 1, {{{1, 3, 20, 18}, kClear, "A"}}},
    {0x3392ea7044ec1a8c, 152, 24, "briefing, quit", Whose::First, 1, {{{0, 1, 54, 21}, kClear, "start"}}},
    {0x2688654d6ac6c70c, 96, 24, "results, quit", Whose::First, 1, {{{0, 1, 53, 21}, 55, "start"}}},
    {0x8ea7d6178e3705ea, 72, 24, "results, score", Whose::First, 1, {{{2, 3, 18, 18}, 22, "A"}}},
    {0x9e7779fe8ae4f696, 240, 232, "end menu", Whose::First, 2, {{{58, 201, 18, 18}, 54, "B"}, {{139, 201, 18, 18}, 135, "A"}}},
};

// Pictures that show the GameCube controller itself, or that no screen is known to draw: they
// stay as they are. Listed for the log (SFASSAULT_PROMPTLOG).
struct Watched {
    uint64_t hash;
    const char* name;
};
constexpr Watched kWatched[] = {
    {0x78d45e236bead6b5, "Japanese entry, A"},
    {0xe26b179aeb260d6f, "Controller Setting"},
    {0x0d38409752d44589, "Controller Details"},
    {0xbe4624ad15a522f9, "a controller"},
    {0x67137edd08991887, "list icon A"},
    {0x30b94716ee8125f5, "list icon B"},
    {0x8f1a6d8b7221ae3f, "list icon C"},
    {0x841570c46659b8f9, "list icon stick"},
    {0x1b519d62ecee3351, "list icon stick, arrows"},
    {0x34869fa1c46ca4fb, "list icon D-pad"},
    {0x43c9086aae7fba74, "list icon L"},
    {0xbbd7122e78d01fef, "list icon R"},
    {0xebcdac6674f77cd7, "list icon X"},
    {0x89fb10c7b85eeb03, "list icon Y"},
    {0x6695f36c44917457, "list icon Z"},
};

}  // namespace button_table
