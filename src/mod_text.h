// The text of mods: what a file in a mod's `text` folder says, and the game's text tables (SELT)
// with new texts in them. src/mod_packs.cpp finds the tables and decides which mod's text counts.
// docs/dev/text.md has the format of the tables, the fonts and the limits.
//
//     # a comment
//     [0000_0000001]                 the key of a line, in every table that has it
//     The first row
//     The second row, with an icon {icon 4}
//     [fpc/select.fpc : a_key]       only in the tables of this file
//
// No state, and nothing of the runtime.
#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace mod_text {

using Bytes = std::vector<uint8_t>;

constexpr uint32_t kNewRow = 0xFFFFFFFF;

struct Text {
    std::string file;  // the disc's file, in small letters, or "" for every table
    std::string key;
    int line = 0;      // of its heading
    std::vector<uint32_t> codes;  // without the 0 at the end
};
struct Problem {
    int line;
    std::string why;
};
// A heading with nothing below it is not a text: it keeps the game's. A text with a problem is left
// out, and the rest is used. False if nothing of the file can be used.
bool parse(const std::string& file, std::vector<Text>& out, std::vector<Problem>& problems);

struct Row {
    std::string key;            // "" if it has other characters than a key can have
    std::vector<uint32_t> own;  // the English text, or empty
};
// False if it is not a table that this can read. Checks every offset.
bool read(const Bytes& table, std::vector<Row>& out);

// The table with new texts, by row, filled with zeros to `size`. Both languages get the English
// text: a USA console shows no other, and that gives the room. Empty if it does not fit, and
// `needs` is the size it would have.
Bytes build(const Bytes& table, const std::vector<Row>& rows, const std::map<size_t, const Text*>& change, uint32_t size, uint32_t& needs);

// The rows of a text without the speaker, and the width of the widest, in units of the substitute
// font Droid Sans. The other fonts are wider, by about the same factor for every row.
struct Shape { int rows, width; };
Shape shape(const std::vector<uint32_t>& codes);

}  // namespace mod_text
