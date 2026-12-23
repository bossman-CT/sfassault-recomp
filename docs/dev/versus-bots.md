# Versus sparring bots

Issues #153, #155, #159, #184, #212, #274 and #275, the first steps of #50. The original game has no computer players:
versus needs two to four people. This adds an optional sparring bot that fights on foot,
finds its way round the stage and picks up weapons. The code is `src/versus_bots.cpp` (the
bot) and `src/bot_nav.cpp` (the map and the paths).

## What it does

- **Settings:** Game > Versus > **Versus bots** (0 to 3, default 0) and **Bot skill** (Easy,
  Normal, Hard, Expert; default Hard). Expert (#184) is the fourth choice, so a saved value
  keeps its meaning. In `settings.txt`: `game.versus_bots` and `game.bot_skill`.
  The setting is the number of bots at the start of each versus session.
- **On Select Player** (#159): player 1's **R** adds a CPU player to the next empty panel,
  and **L** removes the last one. On the keyboard (default keys): **W** and **Q**. On a
  controller: the right and left triggers. See "CPU players on Select Player".
- **Ports:** with N bots, the first N ports from port 2 that have no controller and no
  scripted presses are bots. A bot port reads as connected. A controller that you connect
  later takes its port back, and the bot moves to the next free port.
- **When:** bots take ports only from the versus menus to the next title or main menu. The
  story and the title see no extra controller, whatever the setting is.
- **Joining:** you choose VS Mode, the number of players, the setup, the stage and the
  vehicle as usual. On Select Player, each bot presses A by itself: profile (Guest),
  character (the port's default) and handicap. Then you press Start.
- **Between rounds** (#212): on the result screen after a battle, each bot presses START by
  itself, 0.5 to 1 s after the screen takes input. See "CPU players on the result screen".
  The End Menu (Retry, Select Player, Select Stage, Exit) stays for a person.
- **In the match, on foot:**
  - **Goal:** an opponent (see "Target"), or the item that is worth the most for its
    distance, when one is near enough (see "Items").
  - **Target:** the opponent that seems nearest. An opponent on another level seems farther
    (1.5 times the height), one with little health seems nearer (the skill's focus), and the
    one that it fights already seems 8 units nearer, so that it does not swap between two. A
    player with no health (down, until the next life) is not a target. When player 1 is the
    only person in the match (#205), player 1 seems nearer by the skill's "Prefer player 1"
    distance, so Hard and Expert go for the person first. With two or more persons (netplay,
    a second controller) no one is preferred. An opponent in a vehicle is where the vehicle is
    (see "An opponent in a vehicle").
  - **Walking:** the bot follows a path to its goal over a map of the stage (see
    "Navigation"). It jumps up and drops down where the path says.
  - **Fighting:** with the opponent in sight, on its own level (within 4 units of height) and
    within 45 units, the bot fights. It pitches its aim at the opponent's chest, closes in to
    the skill's range ("Closes in to" in the table) and dodges to the side (Single Stick: L +
    stick rolls; Dual Stick: the stick strafes). It backs off when it is nearer than 0.45 times
    that range, and never farther out than 18 units. The time between rolls depends on the skill. Hard and Expert
    also roll when a hit takes health, to the other side, and when the opponent locks on.
  - **The attack** (Hard and Expert, #274). See "More aggressive (#274)" for the causes.
    - It goes straight at an opponent in sight within 80 units when the path to it is about
      straight, and shoots on the way.
    - In range it walks to and fro. Single Stick cannot walk to the side, so the bot stood still
      there before.
    - On a path that goes another way, it turns to an opponent in sight for up to 3 shots or 1 s,
      then it walks on. The next turn comes 0.8 s later at the earliest.
    - It takes no items while an opponent is in sight within 80 units, nor for 3 s after that,
      unless it is weak. When it is not weak, its item range is half as long.
    - It pushes the stick to the end (100) to walk and to turn on a path. Easy and Normal push 80.
    - **Rolls and aim** (#205): the pilot cannot turn during a roll (0.25 s), nor for about
      0.45 s after it, so each roll costs the bot its aim for most of a second. So it does
      not roll while it has a shot, and a roll on a hit or on a lock also waits for the time
      between rolls (before, the bots chained rolls).
    - **Turning:** the stick turns the pilot at about 0.01 degrees a frame (at 120 frames a
      second) for each stick unit. The bot pushes it up to the end (100). Before #205 it
      pushed up to 80: a 30 degree turn took a third of a second.
  - **Shooting** (#184): the bot shoots only at an opponent that it sees, within 80 units.
    With a lock (the lock table), the game turns the shot to the opponent and leads it, so
    an aim within 10 degrees is enough. Without a lock the shot flies where the bot aims, so
    the bot shoots only with its aim on the opponent's body (about 1.2 units each side) where
    the opponent is now. Hard and Expert aim ahead of a moving opponent for that (the shot
    flies at about 167 units a second). The old bot also shot at the position that it acted
    on (up to 0.5 s old), within 6 to 14 degrees: many of those shots went past.
  - **Charged shot** (Expert): from beyond 22 units it holds fire to charge the blaster. It
    lets go when the charge is at level 1 and it has a shot (a lock, or its aim on the body).
    Without a shot it keeps the charge. A charged hit took 120 or more health in the tests.
  - **No path:** when the map has no way to the opponent (for example to a high roof), the
    bot goes to the closest point that it can reach and fights from there.
  - **Stuck:** when the bot moves less than 2.5 units in 2.5 s, or gets no closer on its path
    for 6 s, it tells the map, which closes that step after two tries. After four such
    failures it stays where it is and fights from there for 15 s.
  - **An opponent in a vehicle** (#274): the pilot's own position (+0x70) stays where the pilot
    got in. The bots aimed at that spot before. Now every skill aims at the vehicle (pilot
    +0x100), at its height and with twice the width of a pilot.
    - Hard and Expert aim ahead of a vehicle with the whole lead, also for its height. Hard's
      lead on foot is 60 %. A vehicle crosses the view fast: with 60 % every shot goes behind it.
      This is the one place where Hard aims better than its table says.
    - At an Arwing in the air they stop, hold R and aim up, from up to 96 units away. Farther away
      they walk to the ground under it.
    - A picked weapon has no minimum range against an Arwing in the air, except its own blast.
  - **Weapons:** the bot reads the speed, range and blast of each weapon from the game's own
    table (see "Weapons").
    - Easy and Normal use a picked weapon only with the opponent in clear sight, 25 to
      60 units away and within 3 units of its height. Some picked weapons blast: in the tests
      the bot hurt itself with them at 12 units, and with shots that hit a slope or a wall near it.
    - Hard and Expert follow that rule for weapons that blast or that are thrown. They use a
      weapon that does not blast at every range up to its own.
    - A weapon with a scope fires only through its scope (X). The bots do not use scopes, so they
      leave such a weapon and go back to the blaster.
    - The choice: weapons that fire while the button is held first, then homing and other shots,
      then thrown ones. The bot holds the button for the first kind.
    - On Single Stick a push of the C-stick goes to the next weapon. The bot pushes until the
      weapon that it wants is in hand. It goes back to the blaster when the opponent is closer
      than 20 units or more than 5 units above or below, if the weapon in hand can hurt it there.
- **In a vehicle** (#275): the bot gets into a free Arwing or Landmaster and fights with it. See
  "Vehicles".
- **Elsewhere:** while paused and with no pilot, the bot holds the pad neutral.
- **Controls:** the bot plays with its profile's controller setting. The Guest profile is
  Single Stick. Dual Stick and R Button Run work too, but only Single Stick was tested.
- **Skill:**

  | Skill | Reaction delay | Made up for | Aim error | Time between shots | Lead | Rolls | Roll when hit | Focus | Prefer player 1 | Item range | Greed | Charge | Closes in to | Attack (#274) | Goes for a vehicle (#275) |
  |---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
  | Easy | 0.5 s | none | 10 degrees | 1.1 s | none | every 10 s | never | 0 | 0 | 25 units | 0 | no | 45 units | no | 10 %, within 20 units |
  | Normal | 0.25 s | none | 5 degrees | 0.55 s | none | every 6 s | 15 % | 0 | 0 | 40 units | 0 | no | 35 units | no | 40 %, within 40 units |
  | Hard | 0.08 s | half | 1.2 degrees | 0.22 s | 60 % | every 4 s | 50 % | 10 units | 60 units | 70 units | 0.5 | no | 16 units | yes | always, within 90 units |
  | Expert | 0.04 s | all | 0.5 degrees | 0.14 s | full | every 4 s | 90 % | 20 units | 100 units | 90 units | 1 | yes | 12 units | yes | always, within 120 units |

  - **Reaction delay:** the age of the opponent positions that the bot acts on. **Made up
    for:** the part of that delay that it makes up for, from the opponent's velocity then.
  - **Aim error:** how far its aim wanders from the opponent.
  - **Lead:** how far ahead of a moving opponent it aims, for a shot without a lock.
  - **Rolls:** the time between its rolls while it fights, on average (Single Stick). #205
    doubled it (before: 5, 3, 2 and 2 s).
  - **Prefer player 1:** how much nearer player 1 seems when player 1 is the only person in
    the match (#205). #274 raised it (before: 15 units for Hard and 25 for Expert).
  - **Closes in to:** the distance to an opponent in sight that it walks up to (#274; before, 45
    units for every skill). **Attack:** what Hard and Expert do under "The attack".
  - **Goes for a vehicle:** the chance that it wants one, drawn again every 20 s, and the farthest one
    that it goes for.
  - **Focus:** how much nearer an opponent with no health left seems (it goes for the
    weakest). **Greed:** how much it wants items that it does not need now (see "Items").
  - Weak below (health, as a part of full, below which it goes for items that heal): 25 %,
    40 %, 50 % and 60 %.
  - Before #184 Hard had a 0.1 s delay, a 1.5 degree aim error, 0.3 s between shots, and the
    rolls and the items of Normal. See "Measures" for what the changes did.

With 0 bots the input filter does nothing, so Original play stays exact. It only reads guest
memory, to see the versus menus, so that R on Select Player can add a bot.

## Vehicles

Issue #275. The code is in `choose_ride()` and `drive()` of `src/versus_bots.cpp`, and in
`src/bot_vehicle.cpp`.

- **Which vehicle:** a free vehicle comes before the opponent and the items when it is near enough
  for the skill (see the table). Height counts double in the distance. The bot looks for one 5 times a second.
  - An opponent within 18 units who is nearer than the vehicle comes first.
  - Two bots do not go for the same vehicle.
  - A vehicle with less than a quarter of its health is left.
  - The bot gives up after 20 s on the way, after 4 s without a way on the map, or after 5 s beside
    it. It then leaves that vehicle for 30 s.
- **Getting in:** the bot walks to the vehicle on the map. Within 11 units it faces the vehicle and goes
  straight at it. It presses Z when the game offers the ride (`game_mode::vehicle_in_reach`).
- **The match's rules:** the bot uses only what the game offers. A match without vehicles has none
  to find: in a match with the Sniper Showdown rules, no bot looked for one.
- **Getting out:** the bot presses Z when the vehicle has less than a seventh of its health, because the pilot
  goes down with it. It also gets out of a Landmaster that fails 4 times in a row to drive on.
- **Aim:** the reaction delay, the aim error, the time between shots and the choice of target are
  those of the skill on foot. It shoots only at an opponent in sight, with the nose or the turret on the target.
- **The Landmaster** drives on the bots' own map (see "Navigation").
  - It does not jump. A cell with a wall, a hole or a high step beside it costs more, because the Landmaster is
    wider than a cell.
  - With the opponent in sight within 80 units it turns to the opponent. It drives closer until 30 units, and backs off
    under 14 units.
  - It holds R and pitches the turret when the shell would pass above or below the opponent. The
    turret rests at -0.8 degrees.
  - The game does not turn the shell to a target. So the shell hits only when the turret is on the body. The bot
    aims 2.2 units lower than on foot, at the middle of the body, and shoots only when the turret is on it.
  - After 12 shots in a row without effect it drives on along the way on the map for 4 s. The edge of a
    platform can stop shells that the ray to the opponent does not hit.
  - When it does not move for 1.5 s, it backs for 0.9 s with a turn, and the map tries another way.
- **The Arwing** has no map. It looks along 6 rays, 60 times a second at 120: ahead, 35 degrees to each side,
  35 degrees up, 25 degrees down, and straight down.
  - It flies 36 units above its target. It dives at a target in sight within 125 units and shoots when its nose is on it or a
    few units beside it: in a test about half of the shots up to 3 units beside the target hit.
  - Its circle is about 27 units wide, so it cannot turn to a target inside that. It flies on for up to 2.4 s
    or 105 units, then it turns back. So it also stays over the stage.
  - A wall nearer than 38 units ahead (22 in a dive) or 18 units beside it makes it turn to the side with more
    room and climb.
  - It boosts (Y) when the target is more than 170 units ahead.
- **Up and down:** what the stick does depends on the profile's Invert Y. The bot starts from the Guest's setting
  and learns the other one from how the nose or the turret answers.

What the vehicles do on the Guest's profile (Single Stick), measured with scripted pads:

| | Arwing | Landmaster |
|---|---|---|
| Speed | 43 units a second, 82 with the boost (Y); it does not stop | 22 units a second forward, less in reverse |
| Turn | 90 degrees a second | 80 degrees a second; it turns on for about 0.3 s |
| Aim | the nose, up to 44 degrees up and down | R + stick: the turret, -15 to 45 degrees; it does not drive then |
| Shot | A, 556 units a second, about 100 units | A, 556 units a second |
| Health | 1200 | 1600 |
| Other | it takes off by itself, about 1 s | Y hovers, L + stick rolls, B or X boosts a little |
| Z | the pilot gets out in the air, and the Arwing flies on | the pilot gets out |

Addresses (all from guest memory at run time):

| Address | What |
|---|---|
| `0x802A2CB4` | Byte: 0 in a match without vehicles |
| `0x802A2CE8` | Word: the task that owns the vehicles. u16 at +8 how many; +0x18 the first, and each one's +0x18 the next in the task tree |
| pilot +0x100 | The vehicle that the pilot rides |
| vehicle +4, +5 | Bytes: the kind (6 an Arwing, 7 a Landmaster), and flags (0x10: a pilot can get in) |
| vehicle +0x80 | Its centre, 3 floats |
| vehicle +0x92, +0x96 | s16: the pitch (nose up is negative) and the heading, 65536 a turn |
| vehicle +0xE6 | Byte: the rider's number, 4 or more when nobody rides it |
| vehicle +0xEA, +0xEC | s16: its health, and its full health |
| vehicle +0xF8, +0xF9 | Bytes: not 0 while nobody can get in |
| Landmaster +0x2E4 | Word: the turret's pitch, 65536 a turn, up is positive |

The game offers a vehicle within 10 units of the pilot (height counts double), with nothing between them,
and only while it is in the view of the player's camera (fn_8003ACC4, fn_80082DA0).

## CPU players on Select Player

Issue #159. You add and remove bots on the game's own Select Player screen, without the menu.

- **Buttons:** player 1's R adds a CPU player to the next empty panel. L removes the last
  CPU player. On the keyboard (port 1's default keys), R is W and L is Q. On a controller
  (default layout), R and L are the right and left triggers. The game does
  nothing with Z, L or R on this screen: frame dumps with each pressed on the profile, the
  character and the handicap step are identical to frame dumps without the press. X, Y,
  the D-pad and the stick all have a use there.
- **Panels:** the game shows a panel for each player of the number chosen on Number of
  Players (2 to 4). Number of Players does not need the controllers to be connected. A
  panel with no controller waits on the profile step, so the match cannot start. R adds a
  CPU only while a panel without a controller is free.
- **The count:** the setting gives the number when the versus menus open. R and L change it
  for this versus session only. The title or the main menu ends the session, and the next
  session starts from the setting again. A change of the setting in the menu during a
  session replaces the count. R and L do not change `settings.txt`. This keeps the saved
  setting as a known start, and you do not need the menu to play against fewer bots once.
- **Joining:** a new CPU joins as a bot from the setting does: Guest profile, the port's
  default character, no handicap.
- **Leaving:** the game keeps a panel's choices when its controller goes. So a removed CPU
  first presses B until its panel is back on the profile step, then lets its port go. It
  presses B only on the character, handicap and ready steps, because B on the profile step
  takes Select Player back to Select Stage. After 4 s it lets go in any case. A removal
  takes about 1 s from ready.
- **The tag:** the port draws "CPU - Hard" (the bot skill) at the top of each CPU's panel,
  in a box with the player's color. "W: add CPU" shows in the name row of the next empty
  panel, and "Q: remove CPU" at the foot of the last CPU's panel. The tags are drawn by the
  port's overlay (`menu::labels` in gcn-recomp) over the picture, so they are not in the
  game's frames, in frame dumps or in replays' frames. They follow the picture at 4:3, at
  16:9 and at all window sizes. Select Player is shown 4:3 at 16:9 (its frames have no 3D
  scene across them), with bars at the sides.
- **The names in the hints** (#183): `input_ports::prompt` in gcn-recomp gives what presses
  R and L for player 1 now. It follows the keyboard or the controller, whichever player 1
  used last, and each remap. Examples: "W", "RT" (Xbox), "R2" (PlayStation). With nothing
  bound, or in a target without the desktop frontend, the hint shows "R" and "L".
- **Replays:** the presses are read from the pad that the guest read (`pad_polled`), which
  the input log records. The bots' own pads are in the log too. So a replay gives the same
  frames whatever the setting is, and with the setting above 0 it also shows the same tags.
- **Netplay:** no CPU players, and R and L do nothing.
- **The CPU's character:** player 1 cannot choose it yet. It needs the character's index
  in the panel data, a control that the game does not use on the character step (Z is
  free), and a bot that waits on the character step and presses left and right to it. That
  is a task of its own, with a test for each character: a follow-up of #50.

## CPU players on the result screen

Issue #212. Before this, a bot pressed nothing after the match. A person had to press START
for each bot, or the next round never began.

- **The screen:** after a battle the game shows "1P WINS", then RESULT with a panel for each
  player. A panel shows "READY FOR THE NEXT BATTLE" after the player presses START. A
  press of A shows the score instead.
- **What a bot does:** it presses START one time on the screen. It waits 0.5 to 1 s first,
  and each port waits a different time (a hash of the port and the frame, not `rnd`, so the
  bot's random numbers in the round do not change). START is held for 0.1 s. If the panel
  still waits after 1.5 s, the press did not count, and the bot presses again.
- **When:** only while the screen takes input (phase 0x1B, see the table) and the player's
  own state says "waiting" (0xD). A player that is ready (0x10) gets no press. The
  score page (A) was not tested. If it uses another phase, the bots wait until it goes.
- **Whose ports:** only bot ports (the same ports as in the round). A port with a
  controller is a person's, and the bot does nothing there. There are no bots in netplay,
  so nothing is pressed there.
- **What stays for a person:** when all players are ready, the game saves the memory card
  and shows the End Menu: Retry, Select Player, Select Stage, Exit. The bots do not choose
  there. Player 1 presses A on Retry for the next round (the cursor starts on Retry). A
  match with only bots needs a person for this one choice.
- **The round:** a bot does nothing different in the round itself.
- **Replays:** the START presses are in the input log like all bot pads. A replay does not
  run the bots (the ports are connected in the log), so it does not depend on this. In
  the test, a replay of a 4-player recording through the result screen gave 25 of 25 frame
  dumps identical, with and without the bots' presses.


Issue #188. In a match where player 1 is the only person, the bots' views are of no use. The
port then shows only player 1's view, on the full screen. The code is `src/cpu_screens.cpp`
and gcn-recomp's solo view (`render_set_solo_view`, graphics.md, "Solo view").

- **Setting:** Game > Versus > **CPU screens**: **Hide** (default) or **Show** (the original
  split screen). In `settings.txt`: `game.cpu_screens`.
- **When:** the match has 2 to 4 players, and every port from 2 to the last player is a bot.
  A second person in the match gives the split screen back. Online play has
  a setting of its own ([netplay.md](netplay.md), "Each player's own screen").
- **What you see:** player 1's view fills the frame, with the HUD at its full size.
  - At 3 and 4 players the view is a quarter of the frame, with the frame's shape. It is
    scaled by 2 in each direction, so the scene and the HUD are those of the quarter, sharper.
  - At 2 players the view is the left half, from the top to the bottom of the frame. The
    scene keeps its height and shows more at the sides, as widescreen does. The HUD keeps
    its size: each part keeps its distance from its side of the view. The markers over the
    scene (reticle, lock-on, labels) stay on it. So does everything between 10% and 77% of the
    view's height, such as the small sight on foot, which is made of many pieces.
  - The widescreen setting applies on top, as for one player.
- **Why in the renderer:** the game has its own one-view mode for its cameras. It writes
  different display lists, its time per frame changes, and player 1's lock-on box follows
  the view's size. The match would then part from the console and from its recordings. The
  port changes only how the frame is drawn, so the guest runs exactly as with Show.
- **Culling:** at 2 players the scene is twice as wide as the game's view. The widescreen
  culling (`src/wide_cull.cpp`) draws the joints the game culls at the view's sides in its
  second pass, with the factor doubled (`cpu_screens::widen`). Nothing the guest sees changes.
- **How it decides:** each guest frame it reads the number of views (`0x802A2CB3`) and the
  bot ports from `src/versus_bots.cpp`. It asks for the view that holds the centre of
  player 1's camera viewport (camera pointer at `0x802B2B00`, viewport at `+0x6C`).
- **Replays:** the bots' pads are in the input log, but the bot ports are not. Replay a bot
  recording with `--set=game.versus_bots=N` to show the one view. The guest and the state
  hashes are the same with Hide and Show.
- **Cost** (#204): the game still draws every view, but the port's extra drawing (the second
  pass: draw distance and the widescreen culling, `docs/dev/second-pass.md`) is left out for
  the views that are not shown. The renderer leaves their draws out anyway, so the picture is
  the same: in the test, 80 window and frame dumps of a 4-player round were byte-identical
  with and without the change. The pass ran once for each view, so in a 4-player match it
  cost four times as much as in a mission. `cpu_screens::view_hidden()` tells the pass's
  users when the view being drawn is hidden:
  - the view being drawn: its index is the word at `0x80385B14` (r13 is `0x8038D120`; sda
    -30220, which `fn_80072930` reads for the view's draw distance). 0 to 3 are the split
    views; 4 is the camera that shows the countdown across the whole screen.
  - the view's box: its entry in the view array (`0x8029B2F0` + 0xBC x view) holds the
    viewport's width and height at +0x18 and +0x1C and its centre at +0x24 and +0x28, in the
    640 x 448 frame. A view whose box does not hold the point the renderer shows is hidden.
- **Logs:** `SFASSAULT_CPU_SCREENS_LOG=1` prints each change of the decision.
  `GCN_SOLO_LOG=1` prints the renderer's views and how many draws it maps and leaves out.

## How it works

The bot is one more input source for a port, like a gamepad or a `GCN_INPUT` script. It is a
game filter (`input_ports::add_filter`). The runtime calls it for every port, connected or
not, before the pad goes to the guest. On a bot port the filter sets `connected` and writes
the pad. It decides once a game update (a new submitted frame), reads the match from guest
memory, and holds its pad until the next update. Times are converted with the game's frame
rate (`frame_rate::target()`), so the bot acts the same at 60 and 120.

The game's code is not changed. One patch (`80078734` in `recomp/patches.txt`) calls the map
code at the start of each pilot's update. With 0 bots it returns at once.

### Navigation (`src/bot_nav.cpp`)

The map is not stage data from the disc. The bots build it at run time with the game's own
collision rays, and keep it until the next menu.

- **The ray:** fn_80061F84 is the function that the gun's lock-on uses. Arguments: r3 the
  origin (3 floats), r4 a unit direction, r5 a result block or 0, r6 an object to leave out,
  r7 a mask (0x10, as the gun), f1 a radius (0) and f2 the length. It returns in f1 the length
  left beyond the hit, or -1 for no hit. The result block holds the hit's normal at +8 and the
  hit point at +0x14. It hits only faces that point toward the ray. A ray costs about 35 us.
- **Where it runs:** the patch at 80078734 calls `sfa_bots_pilot` at the start of the pilot's
  update (fn_8007871C, r3 the pilot), on the guest thread. For a bot's pilot the rays run on
  a copy of the CPU, in an uncounted region (`clock_uncounted_begin`: no virtual time
  passes) and under a write journal (`mem_journal_begin`) that puts back every byte of RAM
  that they wrote. The ray's arguments and result live in host memory past RAM
  (`mem_host_block`), which the journal does not cover. So the game sees nothing of the rays.
- **When** (#195): the first bot's pilot that is updated in a frame does the work of all bots, under
  one journal. No pilot has moved by then, so each bot sees what it would see in its own update. At
  120 the bots look in every second frame and plan their way in every fourth, so 60 and 30 times a
  second. At 60 they do both in every frame. Before, each bot had a journal of its own (0.3 ms) and did
  both in every frame: at 120 that was 1.6 ms a frame on Corneria, and up to 4 ms in one part of the match.
  It is 0.3 to 0.7 ms now. The table of the search is also faster, with the same paths. In three
  measured matches on Katina at 120 (item 8 of the tests) the two bots made 11 kills with 160 hits,
  and 8 kills with 101 hits before. So they do not play worse. Three matches are too few to call them better.
- **The grid:** columns of 2 x 2 units in x and z. A downward ray from 40 units above finds
  the floors in a column, top to bottom (up to 4: a roof and the ground under it are two). A
  floor needs a normal y of 0.8 or more to stand on, and 2.2 units of room above it.
- **Steps:** from a floor to a floor in one of the 8 neighbour columns, a step is a walk (it
  climbs or falls at most 1 unit), a jump (it climbs at most 2.2 units) or a drop (it falls
  more). A level ray between the two cells tests if the step is open. For a jump or a drop a
  slanted ray tests the edge too, so that a floor under a solid block is not taken as open.
- **Paths:** A* over the known map. A column not scanned yet counts as a floor at the same
  height with open steps, at 1.15 times the cost, so that known ways win. Steps on the last
  path cost 0.8 times, so that the bot does not swap between two paths that are as good.
  Each failed step adds a cost to the next 6 columns of the path. The bot checks the first 14
  steps of a new path with rays and plans again when a check fails (up to 3 times an update).
- **Budget:** 1440 rays a second for each bot (about 5 % of a core), 5 times as many in the
  first 20 s of a match (the countdown). Spare rays scan the 4 rings of columns around the
  bot, then the stage in a spiral from the first bot's start, 320 units each way. Katina has
  about 100,000 cells when the spiral is complete (about 13 MB), Corneria 103,041.
- **Spare rays' time** (#204): the rays run on the guest thread, so they add to every frame.
  The spare rays (the rings and the spiral) come out of an allowance of host time, which all the
  bots share: 0.5 ms for each 1/60 s in the warm-up, 0.25 ms after it (#195; before, for each guest
  frame, so twice as much at 120). The map and the spiral are shared too, so they fill as fast with one bot as with three. Before, the
  allowance was the ray count alone: in a 4-player match on Corneria the three bots took
  3.5 ms of each guest frame until the spiral was complete (about 1,400 frames, the countdown
  and the first seconds of the round), a third of the guest thread's time. With
  the allowance they took about 1.45 ms, and the spiral took about 60 s on Corneria. The rest (about
  0.9 ms a frame for three bots) was the line of sight, the path checks and one write journal for each
  bot's update. "When", above, has the times since #195.
- **Line of sight:** one ray a look from the bot's head to the opponent's chest.

### Items

| Address | What |
|---|---|
| task kind (top byte of +4) 9, update `0x80023498` | An item object (the task list at `0x802B2900`) |
| item +0x70 | Position: x, y, z floats |
| item +0x168 | Item type, u16. It indexes a table of 14-byte entries at `0x80223B40` |
| table entry +6 | Not 0 for the items that bob and spin (the pickups). 0 for the rings in the air (type 0x14 on Katina) |
| pilot +0xDE | Health, u16. 600 at the start of a life (480 for the Guest profile in the tests), 60 less for each blaster hit |
| pilot +0x200, +0x201 | Bytes: the ID of the weapon in hand, and of the one that it changes to. They differ during a change. 0 is the blaster |
| pilot +0x21A + 2 × weapon ID | The ammo of each of the 17 weapons, s16 ([cheats.md](cheats.md)). 0: the pilot does not have it. The blaster has -1 |
| pilot +0x24E | u16: the blaster's charge. Level 1 from 0x3200 ([free-aim.md](free-aim.md), "Lock-on") |
| pilot +0x632 | Byte: 1 or more for some players, always 0 for others. The bots read it as the number of weapons before #274 |
| pilot +0x633 | Byte: the item type of the latest pickup (0xFF at the start) |

An item object goes away when a player takes it. A new one comes later, maybe in another
place. A pilot takes an item within about 3 units.

The bots learn what each item type does (#184). When a bot takes an item, it looks at what went
up within 1 s: its health (the type heals), its weapons or their ammo (the type arms), or
nothing (another kind, such as a barrier). What the bots learn stays until the game closes.

The bot goes for the item that is worth the most for its distance: an item is a goal when it
is nearer than its worth times the skill's item range. The way counts 2 units for each unit
of height, and an item more than 6 units above or below is left. The worth, about 0 to 1.5:

- An item of a type not known yet: 1 when the bot needs health or a weapon, else 0.6 times
  the skill's greed.
- An item that heals: 1 plus the missing part of the health when the bot is weak (below the
  skill's "weak"); else 1.5 times the greed times the missing part (above 15 % missing).
- An item that arms: 1 when the bot has only the blaster or no ammo; else 0.4 times the greed.
- Another kind: 0.4 times the greed.

So Easy and Normal (greed 0) go only for what they need, as before. Hard and Expert also
stock up on ammo and take the other kinds when the way is short. The full health is the most
health that the pilot had in this life: it is not the same for each character (480 and 660 in
the tests). The bot keeps the item that it picked until the item goes, or for at most 12 s
(4 s when it has no path to it). It does not go back to an item that it gave up on. With an
opponent in sight within 18 units, a bot with good health fights first. Hard and Expert do so
within 80 units, and for 3 s after they saw it (#274).

### Weapons

The game's weapon table is at `0x8022BB20`, 36 bytes for each weapon ID. The bots read from it:

| Address | What |
|---|---|
| entry +10 | Byte: the level, an index of the table of shots |
| entry +11 | Byte: not 0 for a weapon that is thrown |
| entry +0x20 | Word: bit 0x2 the weapon fires while the button is held, bit 0x10 it has a scope |
| `0x802A3050` + 40 × level | s16: the speed of the shot × 3.6. s16 at +2: the range of its lock. u16 at +6: how far it blasts |

### The stage

The byte at `0x802995E4` holds the stage ID (the next byte holds the same value). Select
Stage sets it, and it stays through the match. On the test card: 0 Katina, 2 Outer Sargasso, 10 Great Fox, 11 to 13 Simple Maps 1 to
3. Found by comparing RAM dumps after each right press on Select Stage. The log prints it.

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
| `0x80061F84` | The collision ray (see "Navigation") |
| `0x8007871C` | The pilot's update, r3 the pilot |

**Select Player's panels** (#159):

| Address | What |
|---|---|
| result screen task (m3.rel, module 7; update at +0x1AE4 of its code section) | The task of the screen after a battle. Found in the task tree (`0x802B2900`) by its update function. +0x34: the phase (0x1B while the four panels show and START counts) |
| result task +0x110 + 0x3C × player | Word: the player's state. 0xD waits, 0x10 after START ("Ready for the next battle"). Found by comparing the task's words in a replay of a 4-player match while ports 1 to 4 pressed START. When all are ready, the End Menu comes after the save |
| `0x802995FA` | Byte: the number of players chosen on Number of Players (2 to 4). In the versus block with the stage (`0x802995E4`). Found by comparing RAM dumps of 2, 3 and 4 player runs |
| menus' task +0x2DF + 0x3C × player | Byte: the player's step on Select Player. 1 the profile, 3 the character, 8 the handicap, 10 ready, then 11 a moment later. B from 11 gives 12, B from 12 gives 8, B from 8 gives 3, B from 3 gives 1. B on 1 leaves Select Player. Other values come between them. Found by comparing RAM dumps while ports 1 to 4 pressed A and B |

The panels' left edges in the 640 x 448 picture, from frame dumps: 114 and 379 for 2
players; 49, 244 and 436 for 3; 12, 167, 323 and 478 for 4. Each panel is 152 pixels wide,
from y 63 to 407. The header (Player N) is at the top, the profile's name row at y 88 to 112,
and the box with the choices and the character from y 118.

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
- The rays leave no trace in the guest (see "Navigation"), so a replay with 0 bots, which
  casts none, gives the same frames.
- In a netplay session (`netplay::wanted()`) there are no bots. The other side would not see
  them.

## Measures

Issue #184. Bot against bot, from boot, hidden, with test switches (environment variables, not
settings):

- `SFASSAULT_BOT_SKILLS=a,b,c,d`: each port's skill (0 Easy to 3 Expert; `-` the setting).
- `SFASSAULT_BOT_IGNORE_P1=1`: the bots leave player 1 alone. With 3 players and 2 bots,
  player 1 stands still and the two bots (Guest, Single Stick) fight each other.
- `SFASSAULT_BOT_P1=1`: in the match, player 1 is a bot too. Player 1's profile in the scripted
  menus is Dual Stick, and the bot plays it badly (1 hit against 34 in the test), so the
  measures below use the 3-player match.
- `SFASSAULT_BOT_P1_PADS=<input log>`: in the match, player 1 gets the pads of an input log, frame
  for frame (#274). So a person's play from a recording is the target. The rest of the match goes
  another way than in the recording, so player 1 does not react to it.
- `SFASSAULT_BOT_STATS=quit`: as 1 (below), and the run ends at the first result screen.
- `SFASSAULT_BOT_STATS=1`: a `[botstats]` line for each player every 10 s and 3 frames before
  `GCN_EXIT_AT_FRAME`: shots (presses of fire), blind (no lock and no sight), near (aimed within
  the target's body where it is now), locked, hits and damage (drops of the opponent's health;
  with 2 players in the fight they are the other's), kills, deaths and the mean time to kill.
  Also (#205): taken (hits and damage it took, from anyone), updates on foot, at_person
  (updates with a person as its target; player 1 under `SFASSAULT_BOT_P1` counts as the
  person), shots_person, in_sight (updates with its target in sight within 80 units) and
  on_body (of them, updates with its aim on the target's body where it is now).
  Also (#274): fight, item and still (updates that it fights, goes for an item, or moves at under
  3 units a second), walk_sight, off_aim and rolling (of in_sight: on a path, with its aim too far
  off to shoot, in a roll), near_p1 (within 80 units of player 1), and ride, ride_taken, ride_damage,
  ride_lost and ride_shots (updates in a vehicle, the hits on it, their damage, the vehicles lost, and its shots). Since #274 the
  updates leave out the countdown and the time while the bot is down.

The match is the default one: the first to 3 kills wins. Ports 2 and 3 have different
characters (480 and 660 health), so each pair played in both port orders, on Katina, Simple
Map 1 and Simple Map 2: 6 matches a pair. The menus are the `vs-katina.txt` host script of
`tools\netplay-scripts` up to the setup, then 0, 3 or 4 rights on Select Stage. The script
needs no memory card in `saves\` (a card from an earlier run changes the menus). Live runs are
not repeatable, so a pair can give 4-2 in one set and 3-3 in the next.

Before #184 (the bots of #155 and #159):

| Pair | Matches won | Kills |
|---|---|---|
| Normal against Easy | 6-0 | 18-5 |
| Hard against Normal | 6-0 | 18-6 |

| Skill | Shots | Hits | Near | Blind | Time to kill |
|---|---|---|---|---|---|
| Easy | 745 | 8.7 % | 44 % | 14 | 67 s |
| Normal | 2328 | 10.7 % | 60 % | 16 | 47 s |
| Hard | 1202 | 14.5 % | 74 % | 8 | 32 s |

After (the last set, 18 matches):

| Pair | Matches won | Kills |
|---|---|---|
| Normal against Easy | 6-0 | 18-9 |
| Hard against Normal | 5-1 | 16-6 |
| Expert against Hard | 3-2 (one match not done) | 12-9 |

| Skill | Shots | Hits | Near | Blind | Time to kill |
|---|---|---|---|---|---|
| Easy | 481 | 20.6 % | 83 % | 6 | 52 s |
| Normal | 1431 | 18.0 % | 85 % | 15 | 51 s |
| Hard | 2973 | 10.5 % | 83 % | 17 | 60 s |
| Expert | 1472 | 9.2 % | 84 % | 0 | 63 s |

- **Shooting at nothing** (Cody, at Hard): before, a quarter of Hard's shots and more than
  half of Easy's went past the opponent's body. After, about 1 in 6 for each skill. The
  shots that still go past are mostly at an opponent that rolls between the shot and the hit.
- **Time to kill** went up for Hard and Expert: they roll, and a rolling bot is hard to lock.
  Their hit rate is low because they shoot at a rolling bot. Against a person who does not
  roll as much, they hit more.
- **Expert against Hard:** over the three sets with the charged shot, Expert won 9 matches
  and Hard 5 (kills 37-29). The edge is real but small.

### Player 1 alone against bots (#205)

Cody played a 4-player match on Corneria against 3 Hard bots and won 3-0: "I don't think the
bots got a shot on me". In the replay of that match the bots targeted him in 15 to 37 % of
their updates, and their aim was on his body in few of them (6 % for one bot).

What took the aim off the target, from a traced live match (player 1 a Hard bot):

- **Rolls:** the pilot does not turn during a roll (0.25 s) and for 55 frames (about 0.45 s at
  120 frames a second) after it, with the stick pushed all the way. Hard rolled about every 2
  s, and a hit or a lock on it could start another roll at once.
- **Turning:** the turn rate is about 0.01 degrees a frame for each stick unit (0.8 at 80, the
  old limit). The target's bearing moved at a median of 12 degrees a second (90th percentile 36
  to 60), so the turn is fast enough once the aim is on the target. It is slow to get back
  after a roll.
- **Reaction delay:** 0.08 s at Hard, not a cause.

Live 4-player matches on Corneria (about 62 s of play from the replay's countdown) and Katina,
3 Hard bots and player 1 under `SFASSAULT_BOT_P1` (a Hard bot that counts as the person), 3
matches each:

| Build | Bots target player 1 (ports 2, 3, 4) | Shots at player 1 a match | Aim on the body | Hits on player 1 a match |
|---|---|---|---|---|
| Before | 11 %, 19 %, 12 % (14 %) | 34 | 17 % | 14.3 |
| Aim changes only | 22 %, 4 %, 22 % (16 %) | 49 | 22 % | 14.7 |
| After (aim and Prefer player 1) | 60 %, 25 %, 57 % (47 %) | 38 | 20 % | 10.0 |

With player 1 standing still on Corneria (no input), the bots killed player 1 at frames 25,605
and 25,605 after, and at 27,405 and 29,205 before (the match starts at about 22,250): about 28 s
against 43 to 58 s.

Live matches are not repeatable, and the hits on a bot player 1 changed from 10 to 20 between
matches of the same build. A bot player 1 also rolls when a bot locks on, which a person does
less. So the share of updates on player 1 and the time to kill a player 1 who stands still are
the clear results. The aim changes raise the time with the aim on the body by a few points.

### More aggressive (#274)

The player's report after a match on Corneria against three Hard bots: they shot at the player, "but not
that much". A recording of that match and new matches showed these causes:

1. **Items first.** The bots went for items in 40 to 50 % of all updates. Two mistakes made it worse. The byte
   that they read as the number of weapons stays 0 for some players. The ammo check covered only weapons 1 to 6.
   Such a bot went for one weapon after the other all match.
2. **No attack on a path.** On the way to an opponent in sight, a bot shot only when the path happened to
   point at the opponent.
3. **Standing still.** From 18 to 45 units away the bot stopped. Single Stick cannot walk to the side, so it stood still.
4. **No interest after the first loss of sight.** The next item or a nearer bot took over.
5. **The wrong place for a person in a vehicle.** The bots shot at the spot where the pilot had got in.

The aim (delay, error, time between shots, lead) did not change. The bots only get more chances to shoot. The
one exception is the lead on a vehicle (see "An opponent in a vehicle").

Three matches for each row at the 120 setting, unpaced, three Hard bots, before and after. `Recorded` plays the pads of the
player's recording as player 1 (`SFASSAULT_BOT_P1_PADS`), so player 1 moves and does not react. `Bot` is a
Normal bot as player 1, which fights back.

| Stage, player 1 | | Hits on player 1 in 10 min: each match | Mean | Player 1 down (mean) | Target is player 1 | Goes for items | Stands still |
|---|---|---|---|---|---|---|---|
| Corneria, recorded | before | 47, 95, 0 | 47 | 0.3 | 18 % | 48 % | 46 % |
| | after | 217, 119, 270 | 202 | 1.3 | 51 % | 11 % | 32 % |
| Corneria, bot | before | 299, 432, 374 | 369 | 1.7 | 42 % | 39 % | 43 % |
| | after | 345, 1060, 657 | 688 | 1.7 | 68 % | 12 % | 43 % |
| Katina, bot | before | 155, 206, 149 | 170 | 2.0 | 27 % | 50 % | 46 % |
| | after | 368, 881, 435 | 562 | 3.0 | 55 % | 10 % | 47 % |

- These matches come from before the last change: the bots leave scope weapons alone. One more match each with it gave
  290 hits on Corneria (recorded) and 489 on Katina.
- The matches are short (17 to 89 s of play on foot), so the spread is large. On Corneria with the recorded player and on
  Katina, the worst match after the change has more hits than the best match before it.
- A match on Katina is over sooner: 51 s on average, 68 s before.
- The share of time that the aim is on the target's body stays in the same range (36 to 51 % after, 12 to 47 % before).

**A person who gets into an Arwing** (Corneria, the recorded pads, two matches each). The person flies for the last 34 s.

| | Shots at the person | Hits on foot | Hits on the Arwing |
|---|---|---|---|
| before | 139, 137 | 4, 4 | 6, 7 |
| after | 24, 16 | 6, 4 | 1, 8 |

Before, most of the shots went to the empty boarding spot. Now the bots shoot only when their aim is on the Arwing, so
they shoot less often and more of the shots hit. The number of hits on the Arwing does not go up clearly. In one match
after the change the Arwing lost all of its 1200 health at one time, which one blaster shot cannot do: it is a crash or a heavier hit. A
bot on foot seldom gets a good shot at an Arwing: the blaster reaches 80 units, and the Arwing crosses at 43 units a second.

**The other levels:** hits on player 1 in 10 minutes, one match for each number (Hard: the mean of three).

| Level | Corneria, recorded: before | after | Katina, bot: before | after |
|---|---|---|---|---|
| Easy | 0 | 20 | 36 | 21 |
| Normal | 40 | 38 | 70 | 125 |
| Hard | 47 | 202 | 170 | 562 |
| Expert | not measured | 518 | not measured | 226 |

Easy and Normal stay far below Hard. One match is too few to compare Expert with Hard.

**Cost** (three bots, the log of `SFASSAULT_PASS_TIMES`, unpaced): 0.45 ms a frame on average on Corneria
with the recorded player, 0.49 ms before. With player 1 as a fourth bot it is 0.59 ms on Katina (0.61 before) and 0.73 ms on
Corneria (0.47 before).

**Replay:** a match with three bots was recorded and played back with 0 bots set. All 124 frames compared
(one in 100) are the same.


### Vehicles (#275)

Three Hard bots at the 120 setting, unpaced. "Recorded" and "Bot" as in "More aggressive (#274)". The rows compare
the bots before #274, with #274 (on foot only) and with vehicles. Each number is for 10 minutes of play: damage to player 1 on
foot and knock-outs of player 1.

| Stage, player 1 | Bots | Damage: each match | Mean | Knock-outs (mean) | Bots' time in a vehicle |
|---|---|---|---|---|---|
| Corneria, recorded | before #274 | 2817, 6811, 0 | 3209 | 3 | 0 |
| | #274, on foot | 13009, 10688, 17674 | 13790 | 19 | 0 |
| | vehicles | 12207, 9471, 20078 | 13919 | 15 | 80 % |
| Corneria, bot | #274, on foot | 24855, 27754, 24903 | 25837 | 36 | 0 |
| | vehicles | 15399 | 15399 | 20 | 75 % |
| Katina, bot | before #274 | 9325, 12379, 8920 | 10208 | 17 | 0 |
| | #274, on foot | 22093, 17625, 26129 | 21949 | 37 | 0 |
| | vehicles | 14760, 9143, 15920 | 13274 | 22 | 63 % |

- On foot, the recorded player takes about the same damage from bots in vehicles as from bots on foot. A Normal bot
  as player 1 takes less, but still more than before #274 on Katina. A shell takes 180 health and knocks the player down
  for about 3 s, in which nothing else hits. On foot the bots hit more often with less.
- The bots go down less often: 2 times in a match, 3 to 4 on foot.

**A person in an Arwing** (Corneria, recorded, two matches each, three with vehicles):

| Bots | Hits on the Arwing | Damage | Arwing destroyed |
|---|---|---|---|
| before #274 | 6, 7 | 420, 490 | 0 of 2 |
| #274, on foot | 1, 8 | 1200, 630 | 1 of 2 |
| vehicles | 20, 15, 11 | 1200, 1200, 700 | 2 of 3 |

The third match with vehicles is from the final build. One more match of the other kinds with that build gave 12817 (Corneria,
recorded) and 15665 (Katina) damage to player 1 on foot in 10 minutes, so the same range as the table.

**Crashes and stuck vehicles**, in twelve matches with vehicles:

- The bots went for a vehicle 4 to 9 times in a match. In four matches they lost one vehicle, in eight none.
- No bot left a vehicle because it was stuck. They left 0 to 4 vehicles in a match that were nearly destroyed.

**The Landmaster's aim** was measured with shots that aim beside the target by a known offset. Before the fix the bot aimed at the
same point as on foot, which is above the pilot's head. About 3 % of the shells hit (11 of 378). In three
matches after the fix 12 % hit (10 of 84). Four in a row hit a player who stood in the open.

**The other levels** (one match each: Corneria recorded, Katina bot):

| Level | Damage to player 1 in 10 minutes | Bots' time in a vehicle |
|---|---|---|
| Easy | 2433, 4825 | 13 %, 18 % |
| Normal | 4843, 5206 | 39 %, 13 % |
| Hard (means of three) | 13919, 13274 | 80 %, 63 % |
| Expert | 11254, 18155 | 94 %, 74 % |

**Cost:** 0.60 ms a frame on average with three bots on Corneria (0.45 on foot), 0.67 ms with player 1 as a fourth bot on Katina
(0.59 on foot). The Arwing's rays and the wider way of the Landmaster are the difference.

**Replay:** a match with three bots in vehicles was recorded and played back with 0 bots set. All 124 frames compared (one in
100) are the same.

## Limits

- **Map:** the map starts empty in each match, so the first paths are guesses. Ledges with
  rails, thin walls, and slopes steeper than about 37 degrees can be wrong in the map. The
  bot finds out when it fails a step, and tries another way.
- **High places:** the bot cannot reach a place more than a jump above every floor near it
  (the roofs and high platforms on Katina). It waits below and fights from there.
- **Items:** the bot knows only what each item type did when a bot took it before (heals,
  arms, other). An item more than 6 units above or below is left. It does not know which
  weapon an item gives, so it values every item that arms the same.
- **Scope:** the bot does not look through a weapon's scope (X), and such a weapon does not fire
  without it. So with the Sniper Showdown rules, where the rifle is the only weapon, the bots move but
  do no harm.
- **Weapon change:** only with Single Stick (the Guest's). Dual Stick uses the C-stick to aim.
- **Vehicles:** the bot uses only the plain shot: no bombs, no charged shot and no lock of the Arwing. It does not
  roll away from shots in a vehicle.
- **Vehicles and profiles:** the bot was tested with the Guest's profile only (Single Stick, Invert Y on). In the
  Landmaster the Dual Stick setting is different.
- **Teams:** the bot attacks any other player, also a team mate.
- **Health:** the bot reads each opponent's health (pilot +0xDE) for its target choice. Full
  health is not the same for each character, so the focus counts health up to 600.
- **Crates:** the rays do not hit the crates on Katina, and the gun's lock-on sees through
  them too. So the bot can shoot a crate close by. The crate blows up, and in the tests the
  bot lost 400 of its 480 health that way.
- **Filter order:** game filters run in the order they were added. Modern on-foot aiming
  (`onfoot_modern.cpp`) rebuilds the C-stick of a Dual Stick port from the controller's
  right stick. A bot port with a Dual Stick profile and Modern on can lose its C-stick.

## Follow-ups (#50)

- Vehicles: bombs, the charged shot and the lock of the Arwing, its roll against shots, and the
  Landmaster's roll and hover
- Bots in netplay: the host runs them and sends their input like a remote player's
- Teams
- Item types: which weapon an item gives, and a choice of items by the strength of the weapon
- Cover: a place out of the opponent's sight while the bot waits for health or a charge
- A map cache per stage under `saves/`, so that the first match on a stage starts with a map

## Tests

1. Build: `ninja -C build sfassault`.
2. Bots at 0: `.\tools\regress.ps1` (fortuna, title-short, katina) is SAME.
3. Routes to start from (under `saves\routes`, not in git):
   - `vs-katina-select`: the `vs-katina-dual` route cut at Select Player. Keep the log lines
     up to frame 4380 and end it with `# end 41100 4378`.
   - `vs-stage-select`: the same route cut at Select Stage. Keep the log lines before poll
     37272 (the A press at frame 4051) and end it with `# end 37200 4045`.
4. A match with one bot on each on-foot stage. From `vs-stage-select`, player 1 presses right
   on Select Stage 0, 3 or 4 times (Katina, Simple Map 1, Simple Map 2), then confirms the
   stage, the vehicle (on foot), Select Player and Start. Player 1 then stands still (s1),
   walks forward (s2), or turns and walks (s3):

   ```powershell
   $env:SDL_AUDIODRIVER = 'dummy'
   $env:SFASSAULT_BOT_LOG = '1'
   $env:GCN_EXIT_AT_FRAME = '7900'
   $env:GCN_INPUT = '4100:SR:6,4250:SR:6,4400:SR:6,4550:A:5,4700:A:5,4960:A:5,5100:A:5,5250:A:5,5450:START:5,6450:SU:90'
   .\build\sfassault.exe --replay=saves\routes\vs-stage-select --hidden --fast --scale=1 --set=game.versus_bots=1 2> bots.txt
   ```

   The countdown ends at about frame 6430. On foot the game runs 30 updates a second. From
   the log, measure when the bot first comes within 15 units of player 1, and the longest
   time that it stays within 2.5 units of one spot while farther than 15 units (stuck).
5. A match where the bot takes a weapon: in the log, "picked" goes up, "hand" shows the weapon's
   ID, and "rounds" goes down. The frames show the weapon's ammo counter.
6. CPU players on Select Player. `vs-players` is the `vs-katina-dual` route cut at frame 3700,
   before Number of Players (`# end 34113 3700`). From it, 4 players (two downs), the
   setup, the stage and the vehicle, then R twice, L twice and R once:

   ```powershell
   $env:GCN_DUMP_WINDOW = '1'
   $env:GCN_INPUT = '3715:SD:5,3735:SD:5,3750:A:5,3903:A:5,4051:A:5,4203:A:5,4460:R:5,4500:R:5,4800:L:5,5000:L:5,5200:R:5'
   .\build\sfassault.exe --replay=saves\routes\vs-players --hidden --fast --scale=1 --window=960x720 --dump-dir=build\cpu --dump-every=20 2> cpu.txt
   ```

   The `window_<n>.png` files show the tags. With `SFASSAULT_BOT_LOG=1` the log has each
   count change, each player's step, and each removed CPU's B presses and its exit. Also
   try `--aspect=16:9` and other window sizes.
7. A match with a CPU that R added: from `vs-katina-select` (2 players), press R, then A
   three times and Start (`4420:R:5,4450:A:5,4520:A:5,4590:A:5,4700:START:5`). Replay the
   recording with `--set=game.versus_bots=0` and compare the frames: in the test, 261 of
   261 frames from 4400 to 7000 were identical.
8. The measures (see "Measures"): 3 players (one down on Number of Players), 2 bots, player 1
   left alone, a skill for each bot, then the `[botstats] end` lines:

   ```powershell
   $env:SDL_AUDIODRIVER = 'dummy'
   $env:GCN_EXIT_AT_FRAME = '20000'
   $env:SFASSAULT_BOT_IGNORE_P1 = '1'; $env:SFASSAULT_BOT_STATS = '1'; $env:SFASSAULT_BOT_SKILLS = '-,3,2'
   $env:GCN_INPUT = '<vs-katina.txt host line up to 3903:A:5, with 3715:SD:5 before 3750:A:5>,4550:A:5,4700:A:5,4960:A:5,5100:A:5,5250:A:5,5450:START:5'
   .\build\sfassault.exe --hidden --fast --scale=1 --no-input-log --settings=<an empty file> --set=game.versus_bots=2 2> stats.txt
   ```

   For Simple Map 1 or 2, add 3 or 4 rights on Select Stage (`4100:SR:6,4250:SR:6,...`).
9. Replay a bot match's recording (`saves\inputs\<stamp>`) with bots at 0
   (`--set=game.versus_bots=0`) and the same dump arguments, and compare the frames with
   `tools\frame_diff.py`. They are identical.
10. The result screen (#212). Replay a 4-player recording that ends on the result screen,
    and let the live part run. The bots press START on their own, 0.5 to 1 s after the
    screen takes input, and the End Menu comes. Player 1 then presses A on Retry
    (`GCN_INPUT=1/<frame>:A:6`) and the next round starts. A second result screen works
    the same. With `SFASSAULT_BOT_LOG=1`, the log has a line `START on the result screen`
    for each bot and each screen. To compare a replay with and without the presses, dump
    frames of the replay through the result screen twice and compare them with
    `tools\frame_diff.py`. In the test, 25 of 25 dumps were identical.
