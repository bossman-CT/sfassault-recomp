# Button prompts

The game names GameCube buttons on the screen: "PRESS Z RIDE" near a vehicle, "B BACK  A OK" at
the bottom of a menu. **Controls > Button prompts** (`controls.button_prompts`, issue #210) sets
what they show:

- **Original** (the setting's default): the game's own pictures.
- **Match my controller**: the button or key that the player uses, as it is mapped now. A first
  start (no `settings.txt`, no memory card) turns it on. A player who has played keeps Original.

## Where the prompts are

Every prompt is a picture. No text holds a button's name: the executable, the modules and the
message files were searched in ASCII, in Shift-JIS (also full width) and in UTF-16. A line of
dialogue shows its button as an icon between the words ("Try out your bombs" and the B button),
and all these icons are parts of one texture. So one mechanism is enough: the picture is changed,
not the text.

The pictures are textures in `NUTC` containers: the `tex_pack_*.nut` files and the containers in
the `fpc/*.fpc` files. All textures of the USA disc (GF7E01, revision 0) were decoded and looked
at. The USA game loads `fpc/select.fpc` for its menus. `fpc/select.bin` holds the Japanese menus
and nothing loads it, so the pictures that are only there are left out.

`src/button_table.h` lists each picture by the renderer's content hash (the draw log's `t0=`),
with the place of each button in it.

### In a mission or a match

| Picture | Size | GameCube button | Where it shows | What the button does | Hash |
|---|---|---|---|---|---|
| vehicle, large | 72 x 56 | Z | a mission or a match, near a vehicle, on foot | gets into the vehicle | `4fb82907e8fbfe28` |
| vehicle, small | 48 x 32 | Z | the same, in a small view | gets into the vehicle | `3c979afc57ef9f20` |
| scope, large | 64 x 56 | X | on foot with a weapon that has a scope | turns the scope on | `834a24c0d3df033a` |
| scope, small | 48 x 32 | X | the same, in a small view | turns the scope on | `7eb243a6dde0f77d` |
| Z alone | 40 x 16 | Z | not seen in a run | the Z button alone | `cc66a47af5b57116` |
| scope's zoom, large | 152 x 32 | L | the scope view, over the zoom bar | zooms | `a972d3d5bc0b6d57` |
| scope's zoom, small | 88 x 24 | L | the same, in a small view | zooms | `e67888e502345f9a` |
| scope's back, large | 136 x 32 | X | the scope view | turns the scope off | `2216610ea39da9a3` |
| scope's back, small | 80 x 24 | X | the same, in a small view | turns the scope off | `104994938cbf11d4` |
| Zoom bar | 168 x 32 | L | not seen in a run | zooms | `d1b1329ed8750419` |
| press X bar | 232 x 32 | X | not seen in a run | the X button | `d5e7d7f777a4fdfa` |
| press Z bar | 232 x 32 | Z | not seen in a run | the Z button | `9209305e272694b5` |

### In a line of dialogue

The texture is 456 x 24 and has every button side by side: L, R, the stick, X, Y, Z, A, B, C,
Start, the D-pad and four arrows. Each draw takes the part with one of them. Hash
`8ca6bda73c8c0b88`. It shows in the message box at the bottom of the
screen in a mission, and in the text of Controller Setting ("Move with" the stick, and so on).

A whole stick shows as "L" or "R" in a ring, or as the four arrow keys, or as four letters on one
key ("IJKL"). The D-pad and the arrows stay as they are on a controller. The C stick has no
default key, so it stays as it is on the keyboard.

In the Arwing with **Two bank buttons**, no button is the game's L. L shows as the button that banks
left (`sfa_bank_button`), and R as the button that brakes.

### The pause screens

| Picture | Size | GameCube button | Where it shows | What the button does | Hash |
|---|---|---|---|---|---|
| pause, story | 168 x 264 | B and A | the pause screen of a mission | back; OK | `79c0b01bdd73f376` |
| pause, versus | 192 x 216 | B and A | the pause screen of a match | back; OK | `67c6d8898ba2639f` |

### The menus, the briefings and the results

| Picture | Size | GameCube button | Where it shows | What the button does | Hash |
|---|---|---|---|---|---|
| title, press Start | 104 x 16 | Start | the title | goes to the main menu | `a3c69d053bab4b9f` |
| player select, press Start | 352 x 40 | Start | Select Player, when every player is ready | starts the match | `466c28c5269b96e9` |
| footer, back | 64 x 24 | B | the footer of the menus | back | `2b558dc0885e4d86` |
| footer, OK | 48 x 24 | A | the footer of the menus | OK | `fb2fe73db9cb0944` |
| footer, change rule | 120 x 24 | Y | the footer, versus | changes the rule | `9e7ec16e54a4ccd5` |
| footer, random select | 144 x 24 | X | the footer, versus | picks at random | `e47b188e5dba42bb` |
| footer, new player | 168 x 24 | Y | the footer, Select Player | makes a profile | `d75c674ecebe5122` |
| footer, character ability | 168 x 24 | X | the footer, versus characters | shows the abilities | `0fad5481d10f0a50` |
| footer, controller details | 168 x 24 | Y | the footer, Controller Setting | opens Controller Details | `55424eddaf2e2197` |
| footer, delete player | 208 x 24 | X | the footer, User Settings | deletes a profile | `2e1e6218b1ac3b48` |
| footer, change letter set | 184 x 24 | L and R | the footer, name entry | changes the letters | `818b08cd84661800` |
| footer, switch | 104 x 24 | L and R | the footer, Play Data | changes the page | `6e087a99e08b630b` |
| select vehicle | 400 x 200 | B and A | Select Vehicle, before a mission | back; on, off, confirm | `b8cba03ee0a48186` |
| menu panel, narrow | 240 x 240 | B and A | Level Select, before a mission | back; OK | `14db9b6982c03e16` |
| menu panel, wide | 280 x 304 | B and A | not seen in a run | back; OK | `b0c18c239e7e6a97` |
| briefing, skip | 56 x 24 | A | a mission briefing | next line | `e1300971a19b0983` |
| briefing, quit | 152 x 24 | Start | a mission briefing | ends the briefing | `3392ea7044ec1a8c` |
| results, quit | 96 x 24 | Start | versus results | quits | `2688654d6ac6c70c` |
| results, score | 72 x 24 | A | versus results | shows the score | `8ea7d6178e3705ea` |
| end menu | 240 x 232 | B and A | End Menu, after a match | back; OK | `9e7779fe8ae4f696` |

### Pictures that stay as they are

These show the GameCube controller itself, or a list of its buttons beside it. The game's
controls are explained on them, so another controller's names would be wrong there.

| Picture | Hash |
|---|---|
| Japanese entry, A | `78d45e236bead6b5` |
| Controller Setting | `e26b179aeb260d6f` |
| Controller Details | `0d38409752d44589` |
| a controller | `be4624ad15a522f9` |
| list icon A | `67137edd08991887` |
| list icon B | `30b94716ee8125f5` |
| list icon C | `8f1a6d8b7221ae3f` |
| list icon stick | `841570c46659b8f9` |
| list icon stick, arrows | `1b519d62ecee3351` |
| list icon D-pad | `34869fa1c46ca4fb` |
| list icon L | `43c9086aae7fba74` |
| list icon R | `bbd7122e78d01fef` |
| list icon X | `ebcdac6674f77cd7` |
| list icon Y | `89fb10c7b85eeb03` |
| list icon Z | `6695f36c44917457` |

### Not seen in a run

Eight listed pictures did not show in any run: "scope, small", the small zoom and back of the
scope, "Z alone", "Zoom bar", "press X bar", "press Z bar" and "menu panel, wide". The small ones
are for a split screen. Their badges were checked only on the decoded textures, outside the game.
If one shows, `SFASSAULT_PROMPTLOG=1` names it.

## How it works

1. gcn-recomp's renderer asks the port, for each draw of a listed texture, which picture to use
   (`gx::render_set_texture_swap`; its `docs/graphics.md`, "Texture swaps"). The answer 0 is the
   game's own texture.
2. `src/button_prompts.cpp` answers with a number that stands for the names of the buttons. The
   names come from `input_ports::prompt`: the button or key bound to that GameCube control now,
   on the device that the player used last. The remapping and the Modern layouts count.
3. The first time, it makes the picture: the game's own, enlarged by the internal scale, with the
   old button cleared and a badge drawn in its place. The renderer keeps the result.

The badges are drawn in code (`src/button_art.cpp`): plain shapes and a stroke font. A round
badge is a face button, a pill is a shoulder button or a word, and a light cap is a key or a mouse
button. The PlayStation shapes are lines. A controller of an unknown make has a badge of four dots
with one dot full, for the button's place. There are no logos and no textures from any game.

Special cases:

- **The scope with Modern.** On foot with the Modern layout no button is X, and Aim (LT / L2)
  holds the scope. The pictures for X then show Aim's button.
- **Nothing bound.** A control that nothing presses keeps the game's button.
- **Split screen.** A picture in a player's view shows that player's button. Menus show player
  1's. With only player 1's view on the screen (Game > Versus > CPU screens), it is player 1's.
- **The hint line** of the Modern layouts ("X: get in") still shows, with either value.

Only the texture that the GPU samples changes. The game's memory, its textures there and the pad
stay the same, so a replay and netplay are the same with either value. With Original, every draw
takes the game's own texture. The headset's views and the benchmark draw the game's pictures.

## Tests

- `SFASSAULT_PROMPTLOG=1` prints each listed picture when it appears: the frame, its place, the
  player and what the badges say. It also prints the pictures that stay as they are.
- `GCN_FAKE_PAD=xbox` or `playstation` adds a controller that nobody presses (gcn-recomp's
  `docs/diagnostics.md`). A replay then shows that controller's names. With `none` the names are
  the keyboard's.
- `--set=controls.button_prompts=match_my_controller` turns the setting on for a run.

Results (issue #210), all from replays at 2x:

- **Match my controller:** each picture in the tables that is not in "Not seen in a run" was
  looked at in the game, with an Xbox controller, a PlayStation controller and the keyboard. The
  small vehicle prompt was looked at in the four views of a versus match with four different
  controllers: player 4's prompt names player 4's button.
- **The Modern layout on foot:** the vehicle prompt says X (RB with Original), and the scope's
  prompts say LT in the place of B.
- **The last device used:** with scripted presses on Select Player, the footer changed from the
  controller's names to the keyboard's and back, at the first press on the other device.
- **Original:** 133 frames of a versus recording (every 60th up to frame 8000: the menus and a
  match) are the same bytes as from a build of `main`. `tools\regress.ps1` shows SAME for
  fortuna, title-short and katina (419, 22 and 166 frames).
- **Guest state:** the hashes (`GCN_STATE_HASH=60`) are the same with either setting, in
  mission 1 up to frame 12960 and in the versus recording up to frame 16260.

Not tested: a real controller, and a remap in `controls.txt`. The names come from the same
function as the vehicle hint's (`input_ports::prompt`).
