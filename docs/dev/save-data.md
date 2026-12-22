# The game's save data

What the game keeps on the memory card and in RAM, found for issues #203 and #227 (Cheats >
Unlocks, `src/cheats/unlock.cpp`). Addresses, sizes and names only. Offsets are hexadecimal.

## On the card

The game has one file on the card, `starfox.dat` (game code GF7E), 5 blocks. After the
banner and icon (the first 0x2000 bytes of the file) come two slots of 0x4000 bytes, at file
offsets 0x2000 and 0x6000. The game writes the slots in turn, and it loads the valid slot
with the higher count. Each slot holds:

| Offset | Size | What |
|---|---|---|
| 0x00 | 4 | Checksum of the slot from offset 0x10 (the game's own sum; the loader at 0x8012BC34 checks it) |
| 0x04 | 8 | `STARFOX` and a zero byte |
| 0x0C | 4 | Count: one more at each save |
| 0x10 | 4 | 0x22EC, the size of the body |
| 0x14 | 0x22EC | The body (below) |

## In RAM

The game keeps the body twice:

| Address | What |
|---|---|
| 0x8029E460 | The body the game plays with. Every check of an unlock reads this copy |
| 0x802A074C | The body as last saved. At a save the game copies the first copy onto it (0x8001B3F4). A revert copies it back (0x8001B2C4). 0x8001B30C copies only the unlock groups below |
| 0x802995E2 | Byte: 1 while the game saves to a card. 0 with no card, or with no save on it yet |

A fresh card has no save until the game makes one. In the versus menu script (#116) that is
when Options > User Settings makes the first player. The game saves again when a player is
made or changed, and after a versus match.

## The body

| Offset | Size | What |
|---|---|---|
| 0x00 | 4 | `0001`, the save's version |
| 0x04 | 4 | 0x22EC, the size |
| 0x88 | 4 | Players (profiles) on the card, up to 20 |
| 0x8C | 0x1E | Unlock group 1: bonus extras. The versus match ladder sets 0x91, 0x92, 0x93, 0x95, 0x97 and 0x9F; the badge checks set 0x94. Each byte is one versus weapon or item, by its item type |
| 0xAA | 0x10 | Versus stages, one byte each, 1 for unlocked. A fresh save has 6 (bytes 0, 2, 10 to 13: Katina, Outer Sargasso, Great Fox, Simple Maps 1 to 3). Story progress adds 0xAB and 0xAD to 0xB1 (a card with story progress had 12); the ladder adds 0xB2, 0xB3, 0xB8 and 0xB9 |
| 0xBA | 8 | Versus rules. A fresh save has 3 (Main, Sniper Showdown, Homing Launcher Clash); the ladder adds the other 5 |
| 0xC2 | 1 | Peppy on Select Player |
| 0xC3 | 1 | Wolf on Select Player |
| 0xC4 | 1 | The Wolfen on Select Vehicle, on each versus stage that has the Arwing. The game reads it when it loads the save (0x800118A8), and adds the choice to its table of stages at 0x8021D06C |
| 0xC5 | 3 | The entries of the Bonus Game menu. 0xC6 is Xevious. This version has no entry for 0xC5 and 0xC7 |
| 0xD8 | 4 | Versus matches finished |
| 0xDC | 0x1B4 × 20 | The players: name (16 bytes) first, then options and story progress (below) |

**A player.** Offsets from the start of the player's 0x1B4 bytes. A mission is counted from 0:

| Offset | Size | What |
|---|---|---|
| 0x12 | 1 | The lives that Story mode continues with |
| 0x13 | 1 | The mission that Story mode continues at |
| 0x14 | 1 | Missions open in Mission mode. 10 also opens Survival mode |
| 0x1A | 2 | The teammates' medal, one bit for each mission: every teammate safe at the end |
| 0x1C | 2 | Gold badges, one bit for each mission |
| 0x1E | 2 | Silver badges, one bit for each mission |
| 0x20 | 2 | Bronze badges, one bit for each mission |
| 0x22 | 10 | Flags found, one byte for each mission, 5 at the most |
| 0x38 | 4 × 10 | Best score of each mission |

**The versus match ladder** (0x8001B4EC) runs after a versus match. It sets one flag a call:
the first one still at 0 whose number of matches the count at 0xD8 has reached:

| Matches | Flag |
|---|---|
| 5 | 0x91 |
| 10 | 0xBD (a rule) |
| 15 | 0xC2 (Peppy) |
| 20 | 0x93 |
| 30 | 0xC1 (a rule) |
| 40 | 0xB3 (a stage) |
| 50 | 0xC0 (a rule) |
| 60 | 0xB8 (a stage) |
| 75 | 0x95 |
| 90 | 0x97 |
| 110 | 0xBE (a rule) |
| 130 | 0xB2 (a stage) |
| 150 | 0xC4 (the Wolfen) |
| 170 | 0x92 |
| 200 | 0x9F |
| 230 | 0xBF (a rule) |
| 260 | 0xB9 (a stage) |

**The badge checks** (0x8001B7E4) read the current player's medals. Each one gives its content
when the player has it on all 10 missions:

| Medal | Flag in this version | Flag when the region byte is 1 |
|---|---|---|
| Teammates' medal | 0xC3 (Wolf) | 0xC3 (Wolf) |
| Bronze badges | none | 0xC5 |
| Silver badges | 0xC6 | 0xC6 |
| Gold badges | none | 0x94 |
| All flags found | 0x94 | 0xC7 |

The region byte is at 0x802A2D12. The value 1 is probably the Japanese version.

The REL code of the versus menus checks these bytes before it offers a character, a stage, a
rule or an item (for example 0x8182D33C, which maps an item to its flag).

## Backups

The menu's backups (#225, [menu.md](menu.md#save-data)) show a line for each card, made by
`src/save_summary.cpp` from the fields above: the players' names (up to 4), the versus stages
(of 16) and rules (of 8) unlocked, Peppy and Wolf, the versus matches, and the count of the
slot with the higher count (how many times the game saved). It reads the slot with the
STARFOX mark and the size 0x22EC at 0x10 and the higher count. It does not check the slot's
checksum. Story progress and medals are not in it yet. A card with story progress showed
12 stages unlocked, a fresh one 6.

## Checked in play

On test cards in a worktree (never a player's card), with `SFASSAULT_UNLOCK`:

- Peppy and Wolf: Select Player goes Fox, Falco, Slippy, Krystal, Peppy, Wolf. Without the
  bytes it goes Fox, Falco, Slippy, Krystal.
- After the game's next save (making the first player on a fresh card), the card's newest slot
  holds both bytes, with a new checksum. A new run on that card says "Load complete." and
  shows Peppy and Wolf, with no action.
- Every stage: Select Stage shows Inner Sargasso, Fichina, Sauria, Corneria City and Space
  Station, which a fresh card does not have.
- Every rule: the Rules list has 8 rules, against 3.
- Missions and medals (#227), on a card with no progress: Single Mode offers Story, Mission and
  Survival. The mission list has 10 missions, each with the medal, the three badges and 5 flags.
  The totals are 10, 50, 10, 10 and 10.
- Story: Continue shows Mission 10, Silver level, with 4 lives.
- Extras: Bonus Game has one entry, Xevious, and it opens. After a save (Options >
  User Settings > a player > Record) and a new start, Select Vehicle has the Wolfen beside the
  pilot, the Landmaster and the Arwing. The versus weapons were not checked in a match.
