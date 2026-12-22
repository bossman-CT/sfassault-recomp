# The game's text

Issue #224, step 4. A mod can change the text in the tables below, but not yet the text in `main.dol`. The
player's guide is [mods.md](../mods.md). The facts come from the USA disc (GF7E01, revision 0), from the code that reads and
draws the text, and from one test in the game. This page has no text of the game, only keys, sizes and
addresses.

## Where the text is

| Text | Where | Tables | Lines |
|---|---|---|---|
| The talk box in a mission | `fpc/s_NN_01.fpc`, near the end | 10 | 2,104 |
| Cutscenes inside a mission | the same files, in the entry of each cutscene | 36 | 352 |
| Briefings: the speaker's name and the line, and the title | `fpc/b0N01.fpc`, entry 2 | 18 | 156 |
| Films | `movie/mNNNN.fpc` | 8 | 130 |
| Menus: titles, choices, help texts | `fpc/select.fpc` | 1 | 469 |
| Results | `fpc/ressc1.fpc`, `ressc2.fpc`, `resvs.fpc` | 3 | 190 |
| Messages about the memory card | `main.dol`, `0x802350C0` and `0x80235580` | 2 | 8 |
| The loading screen: the goal of each mission, stages, rules, status lines | `main.dol`, plain ASCII from `0x80211A60` to about `0x80212970` | none | about 50 |

- The 76 tables on the disc have 3,401 lines. 2,603 of the English texts are different: about 115,000 characters.
- `fpc/select.bin` has three older tables, only in Japanese. The game does not load that file.
- The menus' module `m2.rel` has a few words in its own data, for example the title of the choice of difficulty. The names
  for a new player and for a guest are in `main.dol` (`0x80222B78`, `0x80222D2C`). No other text was found in the 23
  modules (`.rel`). They ask for a line by its key.
- **Words in pictures** are not in the tables, for example the logo, the button prompts and the pause menu. The
  names over the talk box and the `MISSION START` sign also do not look like the text font. A mod
  can already replace pictures (step 2).

## The format

Each table is one block of a chain (`NPAC`, [mods.md](mods.md)). All numbers are 32-bit and big-endian.

| Offset | What it is |
|---|---|
| `0x00` | the name `SELT` |
| `0x04` | the number of lines, `n` |
| `0x08` | the number of languages. It is 2: Japanese, then English |
| `0x0C` | 0 |
| `0x10` | `n` rows of 24 bytes: a key of 16 bytes, then the offset of the text in each language. The offset is from the start of the table. 0 is no text |
| after the rows | the texts |

A text is a list of 32-bit codes. A code of 0 ends it. The three highest bits say what a code is:

| Code | What it is |
|---|---|
| `0xFFFFFFFF` | a new row |
| `0xA000` and a number | the speaker. It is the first code of most lines and is not drawn. The talk box takes the head and the face from it ([models.md](models.md)) |
| `0xC000` and two bytes | a character of the system font. An English one has its byte first, then 0. A Japanese one is Shift-JIS |
| `0x4n08` and a number | a small kana of 12 x 12 above a Japanese character, from a texture |
| `0x6018` or `0x6030` and a number | an icon, for example a button, 24 x 24 from a texture. The low byte of the first half (24 or 48) is the width that it takes |
| `0x0`, `0x2`, `0x8` as the highest digit | other tiles from a texture. No table of the disc has them |

The English texts use 85 icons: 60 of the first kind and 25 of the second.

### Which language shows

A byte at `0x802A2D12` has the language: 1 is Japanese, everything else is English. `main` sets it to 2 at
the start (`0x8000DE88`), and again in `0x8001D968`. If it is 1, the Japanese text comes out wrong, because
the game loads only the Western font (see below).

## The functions

| Address | What it does |
|---|---|
| `0x800A8E98` | finds a text by its key and language. It compares the keys from the first one on. The menus use it, with 71 calls |
| `0x800A8F88`, `0x800A90B0` | the number of a key, and the key of a number |
| `0x800A9010` | finds a text by its number and language |
| `0x800A9068` | counts the rows of a text |
| `0x800A8774` | draws a text from the left, with a maximum number of rows |
| `0x800A7D78`, `0x800A8278` | the same, in the middle |
| `0x800A7084` | the width of a character, from the system font (`0x80132D18`, the SDK's `OSGetFontWidth`) |
| `0x800A6738` | draws ASCII text with values in it, like `printf`. The loading screen uses it |

## How a line finds its voice

A key of a line is `SSSS_LLLXXYY`: the scene (`0000` is any place in a mission), the line, a variant and the speaker.

- `main.dol` has a table for each mission, from `0x80249DA4` on. Each row has 32 bytes: the key at 0, the
  number of the line at 4, and the **number of the voice** at 8.
- When a mission starts, `0x800B49DC` looks for each key in the text table and writes the number of the text
  at 18 in the row. The tenth character of the key can be 0 or 9 there. So a variant with 9 uses the
  text of the one with 0, or the other way round.
- **The key is the only link.** The voice has its number from `main.dol` and not from the text table. The text
  can change without an effect on the voice.
- The bank of voices of a mission (`se/telNN.chd`) has as many sounds as the text table has lines. In the
  cutscenes and briefings (`se/aNNNN`, `se/b0N01`), the two numbers are the same or close.
- The text tables have no times. No code was found that sets the time of a line from the length of its text.

So a mod must keep every key. The cutscenes and films ask for a line by its number, so the order must stay
too. Only the texts can change.

## The fonts and their characters

All text of the tables is drawn with the **console's system font**. The game asks the SDK for it.
On a USA console, the SDK loads the Western font only, with one byte for each character.

- It has the characters `0x20` to `0xFF` of Windows-1252. All accents of French, German, Spanish,
  Italian, Portuguese, Dutch and the Nordic languages are there.
- It has no Polish, Czech, Turkish, Greek, Cyrillic or Asian characters.
- The port gives the game this font from the player's IPL dump or from one of two substitutes. Both
  substitutes have all these characters. The widths differ: `w` is 20 in Rounded and 15 in Droid Sans.
- The English texts of the disc use 76 of these codes. Three Japanese characters are in a few places too, for the name of a language and a space.
- Each character is a cell of 24 x 24. The Western font has one sheet with room for 441 cells and uses 224.

## Limits

| What | Limit |
|---|---|
| Rows in the talk box | 3. The game does not draw more |
| Rows in a briefing | the name of the speaker, and 3 more |
| Rows in a film or a cutscene | 2 in the code for films (`0x800C2EC8`). The disc has 3 in some cutscenes |
| Rows in the menus | 1 to 3, set at each place |
| Length of a row | **no check and no automatic new row.** A longer row goes over the edge of the box |
| Characters in a code | one of 256, see the fonts |

The longest rows of the disc, in the units of the font's widths. A new row that is not longer fits:

| Text | Characters | Rounded | Droid Sans |
|---|---|---|---|
| Talk box | 24 | 306 | 214 |
| Cutscenes | 43 | 526 | 376 |
| Briefings | 41 | 492 | 346 |
| Films | 52 | 632 | 447 |
| Menus | 53 | 654 | 466 |

### Size of a table

- The talk box's table goes to a new piece of the heap, with the size of the entry (`0x800B15AC`). The other places are not checked.
- **A mod does not need a larger table.** No one sees the Japanese texts, and they take a large part of each
  table. All tables have 890 KB. With English only they have 590 KB.
- Both languages of a row can use the same offset. Then a new text can be 45% longer than the English
  one in the tightest table, and 63% on average, at the same size of the table.
- The same size means the same load time. So such a mod does not move a replay in time.

## How the loader changes the text

[src/mod_text.cpp](../../src/mod_text.cpp) reads a mod's text files and makes the tables.
[src/mod_packs.cpp](../../src/mod_packs.cpp) finds the 76 tables in the disc's `.fpc` files. It does this only
if a mod with a `text` folder is on.

1. For each mod in the order, its own files come first, then its texts. A later mod wins for each key.
2. The loader takes the table as the mods before have left it. It replaces the texts and keeps the keys, the
   order, and the code of the speaker in front of a text.
3. Both languages of a line get the English text. A line that the mod does not change keeps its own English text.
4. The table gets zeros at its end, up to the size on the disc. So no size, no load time and no other entry changes.
5. If a table is too large, none of the mod's texts for it is used. The page and the log say how much too large.

- The loader refuses an unknown key, a character outside Windows-1252, and an icon that the disc's texts do not use.
  The rest of the file is used.
- Too many rows, or a row that is longer than the longest of the disc in that kind of place, gives a note. The text is
  used. The widths for this come from Droid Sans. The other fonts are wider by about the same factor.
- The digest covers the tables as the game gets them. So a replay and netplay treat texts as other files.
- `[fpc/select.fpc : key]` is for one file. Four keys have different texts in different files.

A text mod is for the player's own use, and must not be shared ([the rule](../mods.md#share-a-mod)). The project
has none, hosts none and links to none.

`tools\text_files.py` writes the list of texts from your disc, and checks a mod by the same rules.
`tools\check_no_game_data.py` refuses that list, a text table, and each file with more than 30 keys of texts.

### Tests

- `sfassault_packs_test` has tables that it makes up: keys, scopes, damaged tables and files, and mods over each other.
- `python tools\test_mods.py text` makes its mods from your disc. One has the game's own texts for every key: all
  frames must be the disc's. One has made-up texts for every key.

With made-up texts for every key, the route `mission1-boss` ran to frame 42700, through all of the first mission. The menus,
the briefing, the talk box, the cutscenes of the mission and the subtitle of a film showed them, and the replay
stayed in step. The results, the other missions and another font than Rounded are not tested in the game.

## The first test in the game

This was before the loader had the `text` folder. A test mod gave the English and the Japanese offsets of 10 tables the same made-up text of 4 rows. The rows
had accents, `¿`, `¡`, `€` and one very long row. The route `fortuna` ran to frame 5400, hidden, with the Rounded font:

- The briefing and the talk box showed the new text, with all accents.
- The talk box showed 3 rows of the 4. The long row went out of the box, to the edge of the picture.
- The faces and names in the talk box stayed right.
- The loading screen kept its text, because it comes from `main.dol`.

