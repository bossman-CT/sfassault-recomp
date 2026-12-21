# The gameplay cheats

Cheats > Gameplay (issue #227, `src/cheats/player.cpp`): infinite health, weapon ammo, smart
bombs, boost and lives. This page has the values in the game's memory that they use.
Addresses, sizes and names only. Offsets are hexadecimal. Cheats > Unlocks is a different
part: see [save-data.md](save-data.md).

## How a cheat works

- Each cheat is a toggle, off by default. With all of them off, the port writes no guest memory.
- While a cheat is on, it sets the game's own value to its full amount at the end of each guest
  frame. It does nothing else.
- A health or an ammo of 0 stays 0. The pilot is already lost, or does not have the weapon.
- The cheats are for player 1 only. They do nothing in netplay.
- The toggles are settings that the guest reads (`while_on`). A recording holds them, and its
  replay uses the values in the recording.
- When a cheat goes on or off, the log (`saves/last-run.log`) says so:
  `[cheats] cheats.infinite_health is on from frame 1: a modified run`.

## The player table

One entry for each player at 0x802A2B60, 0x48 bytes each. Most of it is a copy for the
picture on the screen.

| Offset | Type | What |
|---|---|---|
| 0x00 | pointer | The pilot |
| 0x0B | u8 | Smart bombs |
| 0x0C | u8 | Bomb type |
| 0x15 | s8 | Lives |
| 0x18, 0x1A | s16 | The pilot's health, and the full amount |
| 0x1C, 0x1E | s16 | The vehicle's health, and the full amount |
| 0x20 | float | Boost gauge, 1.0 when full |

## The pilot

The object whose update function (at +0x20) is 0x8007871C.

| Offset | Type | What |
|---|---|---|
| 0xDE, 0xE0 | s16 | Health, and the full amount (600, or 480 for a guest) |
| 0xE7 | u8 | Smart bombs, a copy |
| 0xEA, 0xEC | s16 | The vehicle's health and the full amount, copies |
| 0x100 | pointer | The vehicle |
| 0x21A | s16[17] | Ammo for each weapon ID. Below 0 is unlimited |

The weapon table is at 0x8022BB20, 36 bytes for each weapon ID. Its s16 values are the ammo at
the start (+4), the ammo in a pickup (+6) and the most the weapon can hold (+8).

## The vehicle

The high byte at +0x04 is the kind: 6 is the Arwing, 7 is the Landmaster.

| Offset | Type | What |
|---|---|---|
| 0xE7 | u8 | Smart bombs, 9 at the most |
| 0xEA, 0xEC | s16 | Health, and the full amount (1200 for the Arwing) |
| 0xEE | s16 | Landmaster: boost, 1001 when full |
| 0x330 | float | Arwing in all-range mode (update function 0x8004AE38): boost, 180 when full |
| 0x380 | float | Arwing on rails (update function 0x800514B8): boost, 180 when full |

## Other values

| Address | Type | What |
|---|---|---|
| 0x802A2D20 | s8 | Lives, 99 at the most |
| 0x802A2C9D | u8 | Mode: 1 in versus |

## Tests

`SFASSAULT_CHEAT_LOG=1` prints each value that a cheat puts back. It also prints health,
bombs, lives and the mode each time they change.

A replay starts from the default settings. To test a cheat on a recorded route, copy the route
and add a line `setting 0 cheats.infinite_health on` to its input log.

The results are in the pull request for #227.
