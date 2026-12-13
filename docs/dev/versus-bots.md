# Versus sparring bots

Issue #153, the first step of #50. The original game has no computer players: versus needs
two to four people. This adds an optional sparring bot that fights on foot. The code is
`src/versus_bots.cpp`.

## What it does

- **Settings:** Game > Versus > **Versus bots** (0 to 3, default 0) and **Bot skill** (Easy,
  Normal, Hard; default Normal). In `settings.txt`: `game.versus_bots` and `game.bot_skill`.
- **Ports:** with N bots, the first N ports from port 2 that have no controller and no
  scripted presses are bots. A bot port reads as connected. A controller that you connect
  later takes its port back, and the bot moves to the next free port.
- **When:** bots take ports only from the versus menus to the next title or main menu. The
  story and the title see no extra controller, whatever the setting is.
- **Joining:** you choose VS Mode, the number of players, the setup, the stage and the
  vehicle as usual. On Select Player, each bot presses A by itself: profile (Guest),
  character (the port's default) and handicap. Then you press Start.
- **In the match, on foot:**
  - The bot turns toward the nearest opponent and pitches its aim at the opponent's chest.
  - On its own level it keeps a middle range (18 to 45 units) and dodges to the side
    (Single Stick: L + stick rolls; Dual Stick: the stick strafes).
  - It closes in (to 6 to 14 units) on an opponent on another level, and on an opponent that
    it cannot lock on for 1.5 s. It jumps now and then toward an opponent above it.
  - It shoots when its aim is close.
  - When it walks at the opponent but gets no closer, it walks at 75 degrees to one side,
    for 2.5 s, then 5 s, then 10 s, then it tries the other side.
  - When it does not move at all for 0.5 s, it jumps and turns away.
- **Elsewhere:** in a vehicle, while paused and with no pilot, the bot holds the pad neutral.
- **Controls:** the bot plays with its profile's controller setting. The Guest profile is
  Single Stick. Dual Stick and R Button Run work too, but only Single Stick was tested.
- **Skill:**

  | Skill | Reaction delay | Aim error | Time between shots | Aim needed to shoot |
  |---|---|---|---|---|
  | Easy | 0.5 s | 10 degrees | 1.1 s | 14 degrees |
  | Normal | 0.25 s | 5 degrees | 0.55 s | 9 degrees |
  | Hard | 0.1 s | 1.5 degrees | 0.3 s | 6 degrees |

  The reaction delay is the age of the opponent positions that the bot acts on. The aim error
  is how far its aim wanders from the opponent.

With 0 bots the input filter does nothing, so Original play stays exact.

## How it works

The bot is one more input source for a port, like a gamepad or a `GCN_INPUT` script. It is a
game filter (`input_ports::add_filter`). The runtime calls it for every port, connected or
not, before the pad goes to the guest. On a bot port the filter sets `connected` and writes
the pad. It decides once a game update (a new submitted frame), reads the match from guest
memory, and holds its pad until the next update. Times are converted with the game's frame
rate (`frame_rate::target()`), so the bot acts the same at 60 and 120.

The game's code is not changed.

### Addresses

main.dol, USA GF7E01 revision 0:

| Address | What |
|---|---|
| `0x802A2B60` + 0x48 × player | +0: the player's pilot ([onfoot-controls.md](onfoot-controls.md)) |
| pilot +0x70 | Position: x, y, z floats (the feet) |
| pilot +0x156 | Yaw, s16. The pilot faces (sin yaw, cos yaw) in x and z. Turning right lowers it |
| pilot +0x1E0 | Aim pitch, s16. Positive aims down ([free-aim.md](free-aim.md)) |
| pilot +0x136 | The profile's controller setting (`game_mode::controls_of`) |
| `0x802B2530` + 0x20 × player | +0: the ID of what the reticle locks on, or -1 ([free-aim.md](free-aim.md), "Lock-on") |
| `0x802B2900` | The task tree: first task at +0, next at +0x18, update function at +0x20 |
| `0x800030C8` | The SDK's module list: ID at +0, next at +4, section table at +0x10 |

**The versus menus** are one task of m2.rel (module 6). Its update function is at 0x6918 into
the module's code section. The task runs from VS Mode to the start of the match. Like the
title's task (`game_mode::front_end`), it keeps the screen in the byte at +0x50 and a 1 at
+0x88 while that screen takes input. Screen 0x07 is Select Player; 0x06 is that screen as it
comes in. Found by logging the task tree and the task's words through the
`vs-katina-dual` route (VS Mode at frame 3616, Select Player at 4381, the match at 5185).

**The lock as a line-of-sight test:** the game locks only on a target that a ray from the gun
reaches. So when the bot aims at an opponent within the blaster's lock range (80 units) and
gets no lock for 1.5 s, something is in the way. In the test match the entry held 0xF8 while
the bot locked on player 1, and -1 while a wall was between them.

### Replays and netplay

- The input log records the pad that the filters leave, the bot's pad too. A replay plays the
  same match back, whatever the bot settings are at the time of the replay. The bot settings
  are not guest settings (`AffectsGuest`), so they are not in the log.
- The bot runs on the main thread, so a live run with a bot is not repeatable frame for frame:
  the bot can read the guest a frame earlier or later from run to run. Only the recording
  makes the match repeatable.
- In a netplay session (`netplay::wanted()`) there are no bots. The other side would not see
  them.

## Limits

- **Walls and levels:** the bot has no map. It walks straight at its opponent and detours
  when it gets no closer. On Katina it often ends up below a ledge, or behind a wall from
  its opponent. It cannot climb more than a jump.
- **Items:** the bot does not pick up items or change weapons.
- **Vehicles:** the bot does not enter vehicles. In a vehicle it holds the pad neutral.
- **Teams:** the bot attacks the nearest opponent, also a team mate.
- **Death:** the bot does not know an opponent's health. It treats every player with a
  pilot as alive.
- **Filter order:** game filters run in the order they were added. Modern on-foot aiming
  (`onfoot_modern.cpp`) rebuilds the C-stick of a Dual Stick port from the controller's
  right stick. A bot port with a Dual Stick profile and Modern on can lose its C-stick.

## Follow-ups (#50)

- Stage routes: a navigation graph per stage, maybe learned from recordings of human play
- Item pickups and weapon changes
- Vehicles: Arwing and Landmaster bots, and leaving a vehicle
- Bots in netplay: the host runs them and sends their input like a remote player's
- Teams, and an opponent's health (to skip a defeated opponent)

## Tests

1. Build: `ninja -C build sfassault`.
2. Bots at 0: `.\tools\regress.ps1` (fortuna, title-short, katina) is SAME.
3. A match on Katina with one bot:
   - Cut the `vs-katina-dual` route at Select Player: keep the log lines up to frame 4380
     and end it with `# end 41100 4378`. Save it as the route `vs-katina-select`.
   - Play on from it with one bot. Player 1 confirms Select Player and starts, then walks to
     the low ground on the -z side of the spawn:

     ```powershell
     $env:SDL_AUDIODRIVER = 'dummy'
     $env:SFASSAULT_BOT_LOG = '1'
     $env:GCN_EXIT_AT_FRAME = '9000'
     $env:GCN_DUMP_RANGE = '4300-9100'
     $env:GCN_INPUT = '4460:A:5,4600:A:5,4750:A:5,4950:START:5,6000:SR:60,6070:SU:20,6100:SR:40'
     .\build\sfassault.exe --replay=saves\routes\vs-katina-select --hidden --fast --scale=1 --set=game.versus_bots=1 --dump-dir=build\bots\rec --dump-every=30
     ```

   - Look at the frames: the bot joins Select Player, walks to player 1, shoots, and player
     1's health bar goes down.
   - `SFASSAULT_BOT_LOG=1` prints, twice a second, the bot's position, its target, the aim
     errors, the lock entry and its pad.
   - Because the bot is not repeatable in a live run, it does not reach player 1 in every
     run. Keep a run where it does.
4. Replay that run's recording with bots at 0 (`--replay=saves\inputs\<stamp>
   --set=game.versus_bots=0`, the same dump arguments) and compare the frames with
   `tools\frame_diff.py`. They are identical.
