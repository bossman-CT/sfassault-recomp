# Online versus: netplay (issue #36)

The plan is delay-based lockstep, the way Dolphin's netplay works. Each player runs the game, only
controller inputs cross the network, and every PC computes the same match. That only works if two
instances fed the same inputs stay identical. Phase 1 checks this on one PC. This file has the
results, what has to match at the start, the risks, the design for phase 2, what phases 2
and 3 built, and how they tested.

## Where it stands (2026-12-23)

- **Phase 1 is done.** Two instances fed the same inputs stay identical (below). The regression
  check that was left is done too: `tools\regress.ps1 -Route fortuna,title-short -Every 600` is
  SAME against main's pin with netplay off. The versus check is phase 2's test.
- **Phase 2 is done.** Two instances on one PC play versus matches in lockstep over localhost,
  with no desync, also under simulated packet loss and lag. See "Phase 2: what was built" and
  "Phase 2 results" at the end.
- **Phase 3 is built and tested on one PC.** Two PCs play by direct address or a join code
  (`FOX-XXXX-XXXX-XXXX-XXXX-XXXX`), and the clock keeps real time at 120 fps with shared catch-up jumps. See "Phase 3: two PCs by direct address". A real test on two PCs
  and two networks is still to do: "What needs a real two-PC test" has the steps.
- **Retested on main on 2026-12-23** for the public test version (#276): all 12 stages at 60 and
  120 fps, with different settings on the two sides. One desync was found and fixed. See "Retest on
  main".
- **Phase 4 is built** (#276): the menu hosts and joins. See "The menu". The user chose direct address
  with a join code first, and no server. Room codes through a hosted server wait until
  blocked ports prove common.

## Phase 1 result: two instances stay identical

Two instances replaying the same route stayed **identical in every byte of guest memory, at every
checkpoint**, even with different internal resolutions and aspect ratios. The instances ran at the
same time on one PC, each with its own copy of the route.

| Run (`tools\determinism.ps1`) | Route | Checkpoints | Result |
|---|---|---|---|
| Same settings twice | `fortuna` (frames 60 to 50,820) | 847, one every 60 frames | SAME |
| `--scale=1` vs `--scale=4` | `fortuna` (60 to 50,520) | 842 | SAME |
| `--aspect=4:3` vs `--aspect=16:9` | `fortuna` (60 to 50,340) | 839 | SAME |
| Same settings twice (smoke test) | `title-short` (10 to 2,660) | 266, one every 10 frames | SAME |

Each checkpoint compares hashes of all 24 MB of main RAM, 16 MB of ARAM, the locked cache, the
virtual time and the pad-poll count. The `fortuna` route covers boot, the title screen, the
briefing, the space battle and Fortuna base, about 14 minutes of play. Each pair took 4 to 5
minutes, with all six instances running at once.

No region of memory differed between runs, so nothing had to be excluded from the hash.

### The tool

- `GCN_STATE_HASH=<every>[:<file>]` (our gcn-recomp fork, `runtime/state_hash.cpp`; its
  `docs/diagnostics.md` has the details). It hashes guest state at the end of every `<every>`th
  submitted frame. It runs on the guest thread at the frame boundary, where no other thread
  writes guest memory, and it only reads. Each log line has the frame, the poll count, the
  virtual time, the overall hash, hashes of RAM, ARAM and the locked cache, and a hash for each
  1 MB block. One hash takes 2.1 ms (2.8 to 3.0 ms with six instances running).
- `gcn-recomp\tools\state_hash_diff.py a.txt b.txt` compares two logs. It reports the first
  frame that differs and which blocks differ there.
- `tools\determinism.ps1 -Route <name> [-A '<args>'] [-B '<args>'] [-Every N] [-UpTo frame]`
  runs both instances (hidden, silent, unpaced, default settings) and compares their logs.
  Output goes to `build\determinism\<tag>\`.
- Finding a divergence: the diff names the frame and the blocks. `GCN_RAM_DUMP_AT=<frame>` on
  each side gives the bytes to compare. `GCN_WATCH_ADDR` on a replay then finds what wrote them.

The checkpoints use submitted frames (the guest's frame boundaries), not presented frames.
The presented-frame count belongs to the render thread, so it isn't part of the guest's state.

### Why the renderer can't cause a desync in this game

The renderer has three ways to write into guest memory. This game uses none of them:

- **EFB copies to RAM.** A copy reaches RAM only if the game installs a write-back filter
  (`gx::set_copy_writeback`, landed on the guest thread two display copies later). This game
  doesn't, so texture copies stay on the GPU. Display (XFB) copies never land in RAM either.
- **EFB peeks.** The game reads the depth of the picture to find whether the sun is hidden
  ([lens-flare.md](lens-flare.md)). Since #85 the runtime answers with the depth that the GPU
  drew. That value depends on the internal resolution, the aspect ratio, the GPU and the draw
  distance. So a session answers each depth read with 0 on both sides (`neutral_host` in the
  fork's `runtime/runtime.h`), as on phase 1's builds. The sun then has no lens flare in online
  play. See "Retest on main" below for the desync that this fixes.
- **Frame pacing.** The guest waits at a frame's end for the front end to catch up
  (`kFeMaxFrames`). Virtual time doesn't move during that wait, so a slower renderer
  (`--scale=4`) changes nothing the guest can see.

The audio device thread doesn't touch guest memory either. It only drains a host-side sample
ring. AX mixing runs when the guest's DSP mail asks for it, on the guest's timeline.

### What the test does not cover

This was the state at phase 1. The later sections cover the first two points.

- **Versus mode itself.** No versus route exists yet. Recording one needs two players (or a
  `GCN_INPUT` script with `2/` presses) through the versus menus. Then
  `.\tools\determinism.ps1 -Route <versus-route>` checks it like `fortuna`. This is the next
  step to finish phase 1 as the issue describes it ("a full versus match on a few stages").
- **The live clock.** A replay makes the clock jumps its recording made (see "Risks" below) and
  none of its own, so these runs never exercised the one host-timing path that reaches the guest.
- **Two different PCs.** The floating-point analysis below suggests two x86-64 builds will
  agree, but it hasn't been tested.

## What must match at the start

Nothing can be synced once a match is under way: there are no save states, so both instances must
boot together and see the same world from the first instruction.

| What | Why it matters | How phase 2 gets it |
|---|---|---|
| Disc | Every DVD read lands in RAM | Phase 3: a digest of what the game can read (header, apploader, `main.dol`, file table, every file), so .iso and .ciso match. Cached by path, size and time |
| Build | The recompiled code is the game | Phase 3: a build ID made by CMake from the source (`gcn-recomp/tools/build_id.py`): the fork's runtime and recompiler, this repo's tables, symbols, `src/` and CMake files, `main.dol`'s SHA-1 and the architecture. The compiler is not in it; the handshake notes a different compiler and does not refuse |
| Memory card | It decides what versus has unlocked (stages, characters, modes), and the game loads its save from it | See "Unlock state" below |
| RTC | The calendar the game reads; it may seed randomness | The host's start time in the handshake, given to `rtc_set_base()` before boot, as a replay does with its log's `# epoch` |
| Pads plugged in | The game reads which ports have a controller | Set by the session (one channel per player), not by each PC's USB devices. A replay already ignores live pads completely |
| Guest-affecting settings | Settings flagged `AffectsGuest` and the `GCN_*` variables that change the guest: `GCN_VI_RATE`, `GCN_CPU_SCALE`, `GCN_CATCHUP`, `GCN_CLOCK=host` (never allowed), step scaling | The host's values in the handshake, applied on both sides. This game has no `AffectsGuest` settings yet. Its 120 fps work (#12) would add some |
| System fonts | `OSInitFont` reads them into RAM | A session uses the Rounded substitute on both sides, whatever the System font setting and the player's IPL dump are (`neutral_host`). The handshake still compares a hash of them (`exi_font_digest()`) |
| Time zone | The RTC gives local time, so two players in two zones would read two times | A session's RTC runs in UTC on both sides (`neutral_host`) |
| SRAM | Language, sound mode | A constant in the runtime (`hw/exi.cpp`), so it's the same for everyone |

### Unlock state

The issue suggests agreeing on unlock flags rather than sending card files. Two ways:

1. **Use the host's card.** The host sends a digest of its card, and the joiner uses the
   host's bytes on a scratch copy (it's 512 KB, sent once). This is the least work, and it's
   exact, but it does send a save file.
2. **A shared fresh card.** Each player starts with a blank scratch card, and a game hook
   (in this repo's `src/`) sets the versus unlock flags in RAM at a fixed frame. The flags
   are either "everything" or a list the host chooses. This keeps saves private, but it needs
   the unlock flags' addresses found first. That work overlaps with the "unlock everything"
   cheat on the roadmap.

Option 2 fits the issue best. Option 1 was the fallback until the flags were known. **Option 2 is
built since part 8 of #276: see [A new card for each match](#a-new-card-for-each-match-2026-12-23).** The versus
flags are known (#203, [save-data.md](save-data.md)): stages at body +0xAA (16 bytes),
rules at +0xBA (8), Peppy +0xC2 and Wolf +0xC3, in both RAM copies of the body (0x8029E460 and
0x802A074C). `src/cheats/unlock.cpp` sets them the way option 2 would. Either way, the
card is a scratch copy during a match. Saves the game makes then are thrown away, so a player's
real card is never touched.

## Risks for later phases

1. **The clock's catch-up jumps (the main one).** Phase 3 measured it and built shared jumps:
   see "Clock jumps" in phase 3. In a live run, when the host falls more than
   4 ms behind real time, virtual time jumps to catch up (`clock_pace` in the fork's
   `cpu.cpp`). How often that happens depends on the host's speed, so two PCs would jump at
   different moments and part within a frame. Waiting for a late remote input would cause
   jumps too, since the guest stands still in real time while it waits. Phase 2 must turn
   catch-up off in netplay, and re-anchor the pacer after each wait (as the menu's pause does)
   rather than catching up. Without catch-up, a slow PC slows the match down for everyone,
   which is what Dolphin does. Phase 3 shares the jumps: each input carries the sender's lag,
   and both sides make the smaller jump at the same SI tick.
2. **Polls are per register read.** The SI reads the live pad on every read of its registers:
   about 9 a frame here (458,513 polls over `fortuna`'s 50,322 frames). Lockstep can't wait on
   each of those. Netplay should latch the pads once per tick of the SI's 120 Hz timer
   (`si_poll_tick`, a virtual-time event) and answer every read until the next tick from that
   latch. The tick count is then the input frame the peers exchange.
3. **Floating point across PCs.** The generated code is built with `-ffp-contract=off`, no
   `-march` and no fast-math. `frsqrte` and `fres` are exact `1.0 / sqrt(x)` and `1.0 / x`, not
   host estimate instructions, which differ between Intel and AMD. The game HLEs no maths (only
   context switching, `OSReport`, `OSPanic` and `OSResetSystem`). So each operation is plain
   IEEE and should round the same on any x86-64 PC, whichever clang built it. Two exceptions:
   - The step scaling for higher frame rates (`step.cpp`) uses the host's `pow`, which can
     differ between C libraries. This game lists no sites for it (`recomp/steps.txt`), so it never runs.
   - NaN payloads differ between x86-64 and ARM64. The boss bug (#42) showed this game's maths
     can reach infinities and NaNs. Cross-architecture play (a Mac on Apple silicon against a PC) should stay off
     until it's tested.
4. **Pausing.** The menu's pause is invisible to the guest, but in lockstep a paused player
   stalls the other. Netplay should send the pause to both and show who paused. Done in
   phase 3.
5. **Two instances on one PC (phase 2's setup).** Every instance sees every controller and the
   keyboard. Each needs to be told which local device is its player's.
6. **Free camera and free aim on foot (#117, a known requirement).** Online play must support
   them later. Today `src/free_aim.cpp` makes each player's turns on the local PC: from each port's
   raw right stick, player 1's mouse, the camera speed and invert settings, and the frame time.
   The guest gets them through `input_pose()` reads (kinds `freecam1` to `freecam4`), not
   through the pads. Netplay must meet two needs:
   - **The turns travel with the input.** Each player's turns for a frame must go to the peer
     with that player's pad input for the same tick. Both guests then read the same poses.
     Otherwise the peers desync as soon as a player turns the camera.
   - **The settings match or travel.** `controls.onfoot.camera` and `controls.onfoot.aim`
     change the guest. They are guest-affecting settings already, so the handshake sends the
     host's values. The camera speed, invert and mouse settings change the size of each turn.
     If the turns travel, these can stay each player's own choice. If not, they must go into
     the handshake as guest-affecting settings, or be sent per player as part of the input.

   Until then, the free camera stays off on both sides during a session (see "Known limits").
7. **The firewall (phase 3).** Play between two PCs needs a socket open to the network, and the
   OS firewall then asks the user to allow the program. Phase 3 must do this on purpose and with
   the user's knowledge: say before the first online session that Windows will ask, and why,
   and never open the socket for a session on one PC. Phase 2 binds to 127.0.0.1 for this
   reason (`--netplay-bind`). Done in phase 3 (`--netplay-online` and the notice).
8. **The host's settings text (phase 3).** Over the internet the host can be anyone. The joiner
   must keep taking only its own `AffectsGuest` keys from WELCOME, clamped to their ranges, as
   `apply_logged` in the fork's `runtime/settings.cpp` does today. Any new field that the host
   sends needs the same limit on the joiner's side. Done in phase 3 for every field of every
   packet, and fuzzed.

## Phase 2 design: two instances on one PC over localhost

The generic parts go in our gcn-recomp fork, as a new `runtime/netplay.cpp`. Game-specific setup
(the unlock state) goes in this repo.

**Starting a session.** `--netplay-host=<port> [--netplay-delay=<ticks>]` on one instance and
`--netplay-join=127.0.0.1:<port>` on the other. Each also gets `--netplay-pad=<n>`, the local
controller to use. The host's player is P1 and the joiner is P2. Both connect before the guest
boots. The handshake (the host sends, the joiner checks and confirms) carries:

- protocol version, build ID, disc SHA-1 and font hash (refuse on any mismatch, with a message
  naming which one);
- the start time, the guest-affecting settings, the input delay and the channel each player has;
- the card digest, or the card itself (see "Unlock state").

Then both boot. No guest instruction runs before the handshake finishes.

**Input exchange, keyed by SI tick.** The 120 Hz SI timer is the input clock. At tick `T`
(on the guest thread, at the same instruction on both sides):

1. Read this PC's pad and send it, tagged `T + delay`.
2. Wait until every player's input for `T` has arrived. For the first `delay` ticks, all
   players have a neutral pad (connected, nothing pressed).
3. Latch the inputs for all four channels. Every SI read until the next tick returns the
   latched state. `input_pad_poll` already does this for a replay, so the netplay inputs can
   enter there.

The wait blocks the guest thread in real time, and virtual time doesn't move. When it ends, the
pacer is re-anchored rather than caught up. Catch-up jumps are off for the whole session.

**Delay.** Each tick is 8.3 ms. On localhost 1 tick is plenty. Over the internet, 2 to 4 ticks
(17 to 33 ms) covers a round trip of up to about 60 ms. Phase 3 can pick the delay from the
measured round trip.

**Transport.** UDP, one packet per tick, each carrying:

- the sender's inputs for every tick not yet acknowledged (so a lost packet is covered by the
  next one);
- an acknowledgement of the other side's last tick;
- the sender's latest state hash.

Localhost never loses packets. Phase 2 should still test loss and lag with switches that drop or
delay packets (`GCN_NETPLAY_DROP=<percent>`, `GCN_NETPLAY_LAG=<ms>`), because phase 3 will meet both.

**Desync detection.** Every 60 frames (once a second), each side computes `state_hash_compute()`
(2 to 3 ms) and sends `(frame, hash)`. When the two hashes for a frame differ, both stop with
`desync at frame N`. Each then keeps its state-hash log, a RAM dump of that frame and its input
log.

**Recording.** Each side writes a normal input log with all four channels. When the two are in
sync, the logs are identical. Either log replays the match exactly on one PC, so a desync can be
reproduced, bisected with `tools\determinism.ps1` and fixed offline.

**What phase 2 changes in the fork:**

- `hw/si.cpp`: latch per tick in netplay.
- `input_log.cpp`: netplay inputs enter where replay inputs do.
- `cpu.cpp` (`clock_pace`): no catch-up, and re-anchor after a wait.
- `main.cpp`: the switches and the handshake before boot.
- `state_hash.cpp`: already there.

**Testing phase 2.**

1. Two windows on one PC, each with its own controller, both recording. Play a versus match,
   then check the two input logs are identical, and that replaying each gives matching hash logs.
2. Run one instance at `--scale=4` and the other at `--scale=1`, so they run at different speeds
   and the wait path gets used.
3. Run with `GCN_NETPLAY_LAG` and `GCN_NETPLAY_DROP`, and confirm the hashes still match.

## Phase 2: what was built (2026-12-11)

Two instances on one PC play a versus match in lockstep over localhost. The generic parts are in
the fork (`runtime/netplay.h` and `.cpp`, and "Netplay" in its `docs/diagnostics.md`). The
game-specific checks are in `src/netplay_checks.cpp`. `tools\netplay.ps1` runs a session with
two hidden instances and compares the results.

### How to start a session

```powershell
build\sfassault.exe --netplay-host=7000 --netplay-pad=1
build\sfassault.exe --netplay-join=127.0.0.1:7000 --netplay-pad=2
```

- The host is player 1 and the joiner is player 2.
- `--netplay-pad=<n>` is the local controller port that the instance sends. On one PC with two
  controllers, the host uses port 1 and the joiner uses port 2. Each instance ignores the other
  ports, the keyboard included when it is not on its own port.
- `--netplay-delay=<ticks>` on the host sets the input delay. The default is 2 ticks (16.7 ms).
  On one PC, 1 tick is enough.
- The host starts first and waits up to 120 s for the joiner.

### Changes from the design

- **Build check.** The handshake compares a digest of the executable file, not a build ID made
  by CMake. On one PC both instances run the same file, so this is exact. Phase 3 needs the
  CMake build ID, because two players build from their own discs with their own compilers.
- **Disc check.** The handshake compares a 64-bit digest of the whole image file, not the SHA-1.
  The digest is kept in `saves\netplay\disc.txt` by path, size and time, so only the first
  session reads the whole image. Both players need the same format (.iso or .ciso).
- **Font check.** After the boot loader, both sides compare a hash of guest memory and a digest
  of the system fonts (`check_boot`). This also covers anything else that the loader reads.
- **Unlock state.** (Until 2026-12-23. Now each side makes an empty card, and no card is sent: see
  [below](#a-new-card-for-each-match-2026-12-23).) Option 1: the host sends its memory card (512 KB, in 1 KB chunks with
  acknowledgements). Both sides play on a scratch copy, `saves\netplay\memcard_p1.raw` and
  `memcard_p2.raw`. Saves that the game makes during a session are thrown away. The host opens
  its scratch copy once before it sends it, so that a card that needs a fix (a zero serial) or
  a card that does not exist yet (formatted) is the same on both sides. Option 2 (a fresh card
  and unlock flags set by a hook) waits for the flags' addresses (the cheat item in
  `docs/status.md`).
- **Settings.** The host sends the values of its `AffectsGuest` settings (frame rate, draw
  distance, skip intro, skip cutscenes). The joiner's guest starts from them. Neither guest
  takes a change during the session, because the other guest would not take it. The joiner
  takes only keys that its own build marks `AffectsGuest`, each clamped to that setting's range
  (`apply_logged` in the fork's `runtime/settings.cpp`). Other keys in the host's text are
  skipped, so a host cannot change the joiner's other settings.
- **Loopback only.** Both sides bind their UDP socket to 127.0.0.1. A socket bound to every
  address makes Windows Firewall show a "Windows Security Alert" window for each new exe path.
  `--netplay-bind=0.0.0.0` asks for the network on purpose; a joiner given an address that is
  not on this PC stops with a message without it. `tools\netplay.ps1` uses loopback only, so a
  test never makes the firewall ask. The delay the joiner takes from the host is clamped to 1
  to 30 ticks, as `--netplay-delay` is.
- **Game checks.** `netplay::add_check(name, fn)` adds a value that both sides must share. This
  game adds the variables that change the game (`src/netplay_checks.cpp`): `SFASSAULT_WIDE_CULL`, `SFASSAULT_FPS`,
  `SFASSAULT_FPS_AT`, `SFASSAULT_FPS_MULT`, `SFASSAULT_FPS_MULT_FROM`, `SFASSAULT_DRAW_DISTANCE`,
  `SFASSAULT_DRAW_DISTANCE_FROM`, `SFASSAULT_SEEN_SIZE`, `GCN_GX_TOKEN_LAG` and `GCN_RESET_AFTER`. A session ignores
  the controller setting of `SFASSAULT_TEST_CONTROLS`. The fork adds `GCN_CPU_SCALE` and `GCN_VI_RATE`, and compares the fonts themselves after loading.
  The checks run in the handshake, and their digest goes with every state hash. A change during
  a match stops the match with a message. The aspect ratio was a check until 2026-12-23. The
  players can now have different aspect ratios (see "Retest on main").
- **Re-anchoring.** The pacer re-anchors only after a wait of more than 50 ms. After a shorter
  wait, the pacer runs the guest without sleep until it is level with the host's clock again.
  The guest cannot see this, and the match keeps real time. A re-anchor after every short wait
  would make the match slower than real time.
- **Desync report.** On a desync, both sides stop with the frame and the 1 MB blocks that differ.
  They do not write a RAM dump, because the frame is already past when the hashes arrive. Each
  side's input log replays the match exactly, so `GCN_RAM_DUMP_AT=<frame>` on a replay gives the
  bytes. `GCN_NETPLAY_DESYNC_AT=<frame>` changes one byte of RAM on one side, to test this path.
- **Stopping.** `GCN_EXIT_AT_FRAME=<n>` stops an instance cleanly at the end of frame n. When one
  side leaves, it tells the other, which stops too. Exit codes: 0 normal, 3 desync, 4 no packet
  from the other side for 20 s, 5 refused by the host.
- **Input logs.** The default folders are `saves\inputs\<stamp>-p1` and `-p2`, because two
  instances on one PC start in the same second. The logs are identical except for the comment
  lines.

### Known limits

- **Pausing.** (Phase 2; phase 3 sends the pause to both.) The F1 menu paused only the local
  guest. The other instance then waited and printed `waiting for the other player` every 2 s.
- **Scripted input lands within one frame.** The frontend applies `GCN_INPUT` by the submitted
  frame on the main thread, so a press can land one frame late. The press is then sent like any
  other input, so both sides still see the same frame. Only the script's timing against the
  menus moves.
- **No free camera.** Controls > On foot > Camera = Free (#117) gives its turns to the game as
  poses made from this PC's stick and mouse. Netplay exchanges pads only, so the free camera stays
  off on both sides during a session (`src/free_aim.cpp`). Risk 6 in "Risks for later phases"
  says what online play needs to support it. A replay of a session's input log made with Camera = Free does not match the session.
- **No window during the handshake.** The host waits for the joiner before it opens its window.
  All messages before the match go to the console. Phase 4 adds a menu.

## Phase 2 results

Each run is `tools\netplay.ps1` with two hidden instances on one PC (Windows 11, 2026-12-11).
The host drives the menus and both players move and fire through each match by `GCN_INPUT`.
"Checks" is the number of state hashes (every 60 frames) that the two instances compared during
the session. In every run, the two input logs are identical and the two state-hash logs are SAME
at every frame (`state_hash_diff.py`).

| Run | Script, frames | Network | Checks | Result |
|---|---|---|---|---|
| Three stages, unpaced | `vs-three-stages`, 71,600 | localhost, delay 2 | 1193 | in sync |
| Three stages, unpaced, bad network | `vs-three-stages`, 71,600 | 10% loss each way, 30-50 ms lag, delay 4 | 1193 | in sync |
| Three stages, real time, bad network | `vs-three-stages`, 71,600 | 10% loss each way, 30-50 ms lag, delay 4 | 1193 | in sync, 22.1 min |
| Three stages, real time | `vs-three-stages`, 68,280 (stopped by the script's 35-minute limit, in match 3) | localhost, delay 2 | 1138 | in sync to the stop |
| One match, real time, joiner at `--scale=4` | `vs-katina`, 9,000 | localhost, delay 2 | 149 | in sync |
| Host at 120 fps, joiner at its default | `vs-katina`, 9,000 | localhost, delay 2 | 150 | in sync, joiner at 120 |
| Long idle match | `vs-katina`, 30,000 | localhost, delay 2 | 500 | in sync |
| Desync test (`-DesyncAt 600`) | `vs-katina` | localhost | 9, then the desync | both stop, code 3 |

- **The matches.** `vs-three-stages` sets the rules to a 5-minute time battle, then plays Katina
  Outpost on foot, Outer Sargasso Hideout in Arwings, and the next Arwing stage. Each match runs
  to its results screen, both players press START, and the end menu's Select Stage leads to the
  next stage. Frame dumps from the host showed each step.
- **Loss and lag.** In the unpaced bad-network run each side dropped about 71,000 of 710,000
  packets and waited for the other about 150,000 times, 71 ms at most. In the real-time run
  each side dropped about 42,000 of 422,000 packets and waited about 98,000 times, 0.6 s at most.
  Nothing went out of sync.
- **Desync test.** The joiner changed one byte at 0x80C00000 at frame 600. Both stopped at the
  next check with `desync at frame 600` and the block `RAM 80C00000-80CFFFFF`.
- **Replays.** The host's and the joiner's input logs of the 120 fps run each replay the session
  exactly: the replays' state-hash logs are SAME as the session's at all 150 frames.
- **Refusal** (this check is gone since 2026-12-23). A joiner at 16:9 against a host at 4:3 gets exit code 5 and `the host refused: a
  setting both players must share differs: the host has aspect ratio=1.3333, the joiner aspect
  ratio=1.7778`.
- **Netplay off.** `tools\regress.ps1 -Route fortuna,title-short -Every 600` is SAME against a
  baseline from main (b2fcaaf, fork 33e8b1b).
- **After the rebase.** The runs above used main b2fcaaf. On main b09c7f8 with fork 99de18f,
  `tools\regress.ps1` is still SAME. A 6,000-frame `vs-katina` session is in sync (100 checks),
  and so is a 9,000-frame one with the host at Camera = Free (150 checks; both sides latch Free,
  and the free camera stays off).
- **Loopback bind.** On fork 9ab7d49 a 6,000-frame `vs-katina` session from two new exe paths
  is in sync (100 checks), and Windows makes no new firewall rule for them
  (`Get-NetFirewallApplicationFilter`). A joiner given 192.0.2.1 stops at once with the message.
  `tools\regress.ps1` is still SAME.

### Speed in real time

The real-time bad-network run took 22.1 minutes for 19.9 minutes of game (71,600 frames), so it
kept about 90% of real time. The real-time run on a clean network stopped at its 35-minute
limit at frame 68,280, about half of real time, because other test instances ran at the same
time. The lockstep itself costs nothing measurable. In 90 s from start, with the same script:

| Run | Frame reached |
|---|---|
| One instance, catch-up on (normal play) | 4800 |
| One instance, `GCN_CATCHUP=0` | 3900 |
| Netplay session, both instances | 3900 |

Hidden test instances at Idle priority do not always keep real time on this PC. Normal play hides
this with the clock's catch-up jumps; netplay turns them off, as the design says, so the game
slows down instead. A netplay session runs as fast as one instance without catch-up. A PC that
keeps real time in normal play without catch-up jumps also keeps it in netplay. Phase 3 can
share the jumps between peers (risk 1) if slow PCs need it.

## Phase 3: two PCs by direct address (2026-12-13)

Two players on different PCs and networks play a versus match. The joiner types the host's
join code (`FOX-XXXX-XXXX-XXXX-XXXX-XXXX`) or address. There is no server. The code holds the host's
public address, its port and the session's secret, so nothing is looked up. Room codes through a hosted server stay out
of scope; the user may plan them later if blocked ports prove common. The generic parts are in the fork (`runtime/netplay.cpp`, `runtime/portmap.cpp`,
`tools/build_id.py`, `tools/fake_router.py`, and "Netplay" in its `docs/diagnostics.md`).

### How to play over the internet

Netplay over the network is on in normal versions, as a beta ("The switch", below). A build with it off plays netplay
on this PC only: it refuses `--netplay-online`, a join code with a remote address and `--netplay-bind`. To test
over the network, configure the build with `-DGCN_NETPLAY_ONLINE=ON` first, for example
`cmake -B build -DGCN_NETPLAY_ONLINE=ON`, then build again.

The menu does all of this with one code: see "The menu". These are the same steps with switches:

1. Both players build the same version of this repo (the same commit), each from their own
   disc, with `-DGCN_NETPLAY_ONLINE=ON`. The disc can be a .iso or a .ciso.
2. The host starts the game with `--netplay-host=7000 --netplay-online`. Any free UDP port
   from 1024 to 65535 is good.
3. Windows Defender Firewall shows a "Windows Security Alert" window. The game says first, in
   its console, what Windows asks and why. The host allows the game on Private networks.
4. The game asks the router to forward the port (UPnP, then NAT-PMP). It prints one of these:
   - `give player 2 this code:  FOX-XXXX-XXXX-XXXX-XXXX-XXXX`. The host sends the code to player 2 in a
     private message. Whoever has the code can join, and can read the host's public address from
     it. So the host does not post it or show it in a stream. Each session has a new code.
   - `the router did not forward the port`. The host forwards UDP port 7000 to the PC address
     that the message names, in the router's settings.
   - `the code for player 2 needs your public address`. The router did not give it. The host
     looks up the public address (the router's status page shows it) and starts again with
     `--netplay-public=<that address>`. The game then prints the code. The game never asks an
     outside "what is my IP" service.
5. Player 2 starts the game with `--netplay-join=FOX-XXXX-XXXX-XXXX-XXXX-XXXX`. The code implies
   `--netplay-online`. A typo stops the game at once with a clear message, before anything is
   sent. The firewall asks player 2 too; player 2 allows it.
6. The host measures the round trip and picks the input delay. Both consoles print
   `ping <ms>; input delay <n> ticks`, and both windows show it for 8 seconds.
7. On the same home network, player 2 uses the second code that the host prints. It holds the
   host's local address.

### What was built

- **Build ID.** The handshake compares a build ID, not a digest of the executable. CMake makes
  it at every build with `tools/build_id.py`: a SHA-256 of the fork's `runtime/` and
  `recomp/` folders and `CMakeLists.txt`, and this repo's `recomp/` tables,
  `analysis/symbols.txt`, `analysis/rels/`, `src/` and `CMakeLists.txt`, with `main.dol`'s
  SHA-1 and the architecture (x86-64 or ARM64). Line ends become LF first, so a Windows and a
  Linux checkout of one commit get one ID, and so does a release ZIP. Docs, tools and
  settings files are not in it. A mismatch stops the joiner with exit code 5 and a message
  that names both versions, for example `the host has sfassault-recomp commit f45a600,
  gcn-recomp commit d845502 (build b8f146ba4e0823e6), the joiner ...`. The version text comes
  from git (`commit <hash>`, `with local changes` when tracked files differ), or from
  `VERSION.txt` in a release ZIP.
- **Is a different compiler safe?** Yes, on x86-64, with a check. Risk 3 holds: the generated
  code is built with `-ffp-contract=off` and no fast-math, `frsqrte` and `fres` are exact, and
  the game HLEs no maths. Each operation is one IEEE operation with one correct result on
  any x86-64 compiler. The compiler and the system are not in the ID; the handshake prints a
  note when they differ. Two limits stay:
  - Host code that feeds the guest must not use a function that the C library rounds as it likes
    (`pow`, `sin`, `exp`). The UCRT is a part of Windows, so two Windows PCs can also have different versions
    of it. See "Rounding on two PCs" below. A Windows player against a Linux player is not
    tested. If they part, the state hash stops the match with `desync at frame N`.
  - x86-64 against ARM64 never plays: the architecture is in the ID (risk 3, NaN payloads).
- **Disc check.** The digest covers what the game can read from the disc: the header,
  `bi2.bin`, the apploader, `main.dol`, the file table and every file it names, each with
  its place on the disc. The filler between files is not in it. So a .iso, a .ciso and a
  scrubbed image of one disc match, and another revision or region does not. The digest is
  kept in `saves/netplay/disc-content.txt` by path, size and time. `--netplay-disc-digest=<image>`
  prints it, so two players can compare before a session.
- **Network.** `--netplay-online` binds the socket to every address, one socket for IPv4 and
  IPv6. Without it, both sides bind 127.0.0.1, as in phase 2. `--netplay-join` takes an IPv4
  address, a host name or `[IPv6]:port`. A joiner given an address that is not on this PC
  without `--netplay-online` stops and says to add it.
- **Join code.** `FOX-XXXX-XXXX-XXXX-XXXX-XXXX` holds the host's public IPv4 address with port 7000
  and the session's secret (see "The secret in the code"). Another port makes it 3 characters
  longer. The characters are base-31 digits with no
  look-alikes (no 0, O, 1, I or L), and the last one is a check character. A wrong
  character, a swap of two neighbours or a wrong length is refused with a message that says
  to check the code with the host. Case and dashes do not matter, and the `FOX-` can be left
  out. The host prints the code when it knows its public address: from the router's UPnP or
  NAT-PMP answer, or from `--netplay-public=<IPv4>`. Only a public address makes a code. When
  the address is private (carrier-grade NAT), loopback or invalid, the host gets no code and
  a message that says to check its public address. A code that reads as 127.x (a test on one
  PC) keeps the joiner on loopback. The prefix comes from
  `CODE_PREFIX FOX` in `CMakeLists.txt`; the fork's default is `GC`. There is no IPv6 code:
  a player with IPv6 or a host name joins by `[address]:port/<key>`. `--netplay-code-test` checks
  3,000 codes, every one-character typo and every swap of neighbours.
- **Port mapping** (`runtime/portmap.cpp`, our own code, no library). The host asks the
  router with UPnP IGD (an SSDP search, the device description, then `AddPortMapping` on its
  WANIPConnection or WANPPPConnection service) and then with NAT-PMP (RFC 6886, to the default
  gateway). The lease is 2 hours (UPnP routers that take only permanent leases get one). The
  host prints the public address from the router. When the router's public address is itself
  private (carrier-grade NAT), the host is told that player 2 probably cannot reach it. When
  no router answers, the message names the UDP port to forward and the PC's local address.
  `shutdown()`, every stop and a failed handshake remove the mapping; after a crash the next start
  removes it (see "The security review"). While the session is open, a thread renews the lease at half its time (each hour). `--netplay-no-portmap` skips the router. PCP is not built: most PCP routers
  answer NAT-PMP too. The router is not trusted blindly: see "Trust rules" below. The wait for
  player 2 starts after the router has answered.
- **Firewall consent (risk 7).** Before the first socket that is not on loopback, the game
  prints what Windows will ask, why, which choice to make, and where to take the permission
  away later. It prints this in full the first time (`saves/netplay/firewall-notice.txt`
  remembers) and in one line after that. A one-PC session and every test bind 127.0.0.1 only.
- **Untrusted peer (risk 8).** Every field of every packet is checked before use:
  - packets over 1400 bytes and strings over 1000 bytes are dropped; a damaged packet is not
    used at all;
  - a start time outside 2000 to 2100, a delay outside 1 to 30 and an input count over 100 are
    refused;
  - pad buttons that do not exist are cleared (on both sides, so the logs agree), and a
    remote pad is always "connected";
  - remote inputs are kept only within the ring of ticks still to play;
  - text from the other side (a refusal, a version) is printed as printable ASCII only;
  - from the host's settings the joiner takes only its own `AffectsGuest` keys, clamped
    (`apply_logged`, unchanged);
  - a stranger without the code gets no welcome (see "The secret in the code"), and a repeated
    proof gets the welcome again at most every 100 ms;
  - a forged hello cannot hold the host or make it send much (see "Trust rules" below).
  The other player can still stop a match (a goodbye, a false desync) or send bad inputs for
  its own player. That is the same as leaving the match.
- **Delay from the round trip.** When the joiner has the session, the host sends 20 pings, 25 ms apart (up to
  64 in 3 s when few come back). The delay is half the median round trip, plus half the gap
  from the median to the slowest tenth, plus 6 ms, in whole ticks of 8.3 ms, from 1 to 30.
  Examples: one PC 1 tick, a 30 ms round trip 3 ticks, 60 ms 5 ticks, 100 ms 7 ticks.
  `--netplay-delay` on the host overrides it. The host sends the delay in START; the joiner
  confirms. During play every input packet carries the sender's clock and an echo of the
  other's, so the round trip is measured all the time. The summary line and the window show it.
- **Pausing (risk 4).** The menu's pause goes to the other side in every input packet (a
  flag, taken only from a packet newer than the last). Both guests pause while either
  player's pause is on. Each player can end only their own pause. Both windows show a line
  at the bottom: `Player 1 paused the game. Only player 1 can resume it.` on the other side,
  `You (player 1) paused the game for both players.` on the side that paused. Both sides keep
  sending packets while paused, so the 20 s timeout stays on and still finds a player who is
  gone; the window says how long no packet has come.
  `GCN_NETPLAY_PAUSE_AT=<frame>:<seconds>` tests it.
- **Test switches.** `--netplay-fuzz=<packets>[:<seed>]` fuzzes the packet parser,
  `--netplay-portmap-fuzz=<count>[:<seed>]` the port mapping's parsers, and
  `--netplay-squat-test` checks the forged-hello rules.
  `--netplay-portmap-test=<port>` maps and removes a port; `tools/fake_router.py` runs it
  against a fake router on 127.0.0.1. `tools\netplay.ps1 -PauseAt <frame>:<s>` tests the pause;
  `-Delay 0` (the default now) takes the delay from the ping.

### Trust rules

A security review of the first phase 3 commit found ways for a stranger to misuse the host.
These rules close them.

**The other player's packets.**

- A hello is padded to 1400 bytes; a shorter one gets no answer. The welcome is no larger. So a hello with a forged sender address cannot make the host send more to that address
  than it got (no amplification).
- A joiner that does not answer the welcome for 3 s is dropped. Its address is ignored for 10 s,
  and the host waits for player 2 again. Before this, one hello held the host for 2 minutes
  and made it send about 800 KB/s of card data to the address in the hello.
- The 20 s timeout stays on while the other side is paused. Before this, a pause flag from
  the other side turned the timeout off for ever.
- A packet that does not fit (a text over 1000 bytes) stops the instance with a message;
  nothing goes out cut. The settings both players share are checked for length before the
  host waits.
- Setting names and values from the host are printed as printable ASCII only.

**The router's answers.** Any device on the home network can answer the SSDP search, and a
description can name any address. Before this, the game sent requests to whatever address
the answers named, put any path in the request line, and took any public address for the
join code.

- Only the gateway is asked anything: the default route's next hop, which must be a private
  address. An SSDP answer counts only from it.
- The LOCATION, the description's URLBase and its control address must all be on the
  gateway. A path goes into a request only without spaces or control characters (no CR or
  LF).
- Responses are read to 256 KB. Chunk sizes are checked before use: the old parser looped for
  ever on a size near 2^64 on Linux and macOS. At most 4 descriptions are tried, the tag
  search is linear, and the UPnP part stops after 8 s.
- NAT-PMP answers count only from the gateway's address and port.
- The public address comes from the gateway alone. A join code is made only from a public
  address.

### The secret in the code (2026-12-23)

Before this, anyone who found the host's port and had the same build and disc could join first.
The public test makes that likely enough to close it (#276).

**What the code holds.** Each online session makes a new secret: 12 random characters of the
code, 7.9e17 values (59 bits). The system's random generator makes it.

**How the joiner proves it.** The secret never goes over the network.

1. HELLO: the joiner sends a random nonce, padded to 1400 bytes.
2. CHALLENGE: the host answers with a salt and a cookie. The host stores nothing. The cookie
   depends on the joiner's address, so a forged address never sees it.
3. PROOF: the joiner sends the cookie back, and nothing about itself. A tag
   (HMAC-SHA-256) proves that it has the secret. The tag's key comes from the secret through
   100,000 rounds of PBKDF2.
4. WELCOME: the host answers with a tag of its own, so the joiner knows that the host has the
   secret too. After this, each side has a key for the packets that it sends. Every packet ends
   in a 16-byte tag.
5. READY: only now the joiner sends its build and digests of its disc and its settings checks. The
   host compares them. It accepts the joiner, or says what differs.

**Limits on guesses.** Five wrong codes from one address make that address wait for a minute. For
IPv6 the limit counts for a /48 network. A joiner sends its proof again until it gets an answer. The
same proof again is not a new try. The host remembers 4,096 addresses and never drops one that waits.
There is no limit for all addresses together, because strangers could use it to close the session. A
million guesses a second need 25,000 years for all the codes.

**Joins by plain address.** A host that the network can reach always has a secret. So a plain
`<address>:<port>` gets the answer that the host wants a code. `<address>:<port>/<key>` joins by
host name or IPv6. The host prints the key. Only a host on 127.0.0.1 (a test on one PC) takes
a player without a secret.

**What a stranger learns.** Without the code: that a host is there, its protocol number and that
it wants a code. The build, the settings and the mods go only to a player who has the code.

| Threat | What happens |
|---|---|
| A stranger finds the port | They cannot join. They learn no build, setting or address |
| A stranger tries codes | 5 tries per address and minute. They cannot close the session |
| Packets with a forged sender address | No proof is possible. The host never sends more than it gets |
| Someone else answers at the host's address | They do not have the secret, so their welcome has a wrong tag. The joiner does not take it, and has told them nothing but its protocol. They can try secrets against its proof: 280,000 years for one fast graphics card |
| A packet that ends or changes the match | It has no right tag, so it is ignored |
| A stranger floods the host's connection | Not stopped. The match can lag or end. The next session has a new code, but the address stays the same |
| Someone listens on the network between the players | They can read the inputs and the settings (with the list of versus unlocks): packets have tags but no encryption. They can also try secrets against a recording, with the same work. The secret is worth nothing after the session |
| The friend passes the code on | Whoever comes first joins. The host can see only that a player joined |
| The friend is hostile | They have the host's address, and they can end the match or send bad inputs for their own player. They cannot run code or change files: every field is checked (see "Untrusted peer") |

So an invite is for a person that the host trusts with their internet address.

### The security review (2026-12-23)

A review of the code before the public test found eight faults. The fork's `netplay.cpp`,
`portmap.cpp` and `main.cpp` have the fixes. The protocol was 6 then (7 since #302).

| Fault | Now | Test |
|---|---|---|
| 65 addresses together never waited after wrong codes, and 100,000 wrong codes closed the session | A table of 4,096 addresses that never drops one that waits. No limit in all | `--netplay-squat-test`: 200 addresses still wait after 5,000 others and after a full table; 100,000 wrong codes, then the friend joins |
| A host whose session failed or ended still took a player | The network thread ends and the port closes | Menu test `closed` and `ended`: the screen is there, the port is free, the friend gets no answer |
| A joiner that stopped after READY held the host for up to an hour | 10 s for the start. Then the host waits for the next player. The same when no ping is answered, or when the joiner leaves before the start | Menu test `no-start` and `no-pong`, through a relay that keeps those packets back |
| A router mapping could stay after a late answer, a refused removal or a crash | Each mapping is noted in a file before the router is asked. The next start takes it back | `tools/fake_router.py`, 12 new cases. Menu test `crash` |
| A card transfer that started again kept its old progress | Gone: no card is sent (part 8) | |
| The joiner told its build, its disc and its settings, with the path in `GCN_FONT_DIR`, before the host had proved itself | They go after the welcome, as digests. No path at all | `--netplay-squat-test`: the proof has only its nonce, its cookie and its tag. Menu test `differs` |
| The answering side alone chooses the salt, and the secret had 40 bits | 59 bits | `--netplay-code-test` |
| `--netplay-portmap-test` asked the router also in a build without online play | Refused | Run in such a build |

**The salt.** The host still chooses it. With the joiner's nonce in it, the host would have to do the
100,000 rounds for each proof that a stranger sends. That would let strangers keep the host busy. A
false host that chooses the salt could make a table of all secrets before the match. With 40 bits
that was about 110 days for one fast graphics card. With 59 bits it is 280,000 years.

**Files.** `saves/netplay/router-<port>-<n>.txt` is there while a mapping is. The next start of any kind
reads it, also for a game offline, and asks only the same router. The router first says whose mapping it
is, because the port may be another device's now. A lease that is long over is not asked for.

**Sessions after the fixes,** on main with the CPU players' and draw distance changes of the same day:
Titania and Corneria at 120 fps with 10% loss and 30 + 20 ms lag (350 and 340 state checks), Sauria at
60 fps with 20% loss (108) and Katina at 60 fps (123) are in sync. A replay of the Titania log is SAME, hidden and
headless.

### The switch (#304)

One line near the top of `CMakeLists.txt` decides if normal versions have online play:

```cmake
set(SFASSAULT_ONLINE_DEFAULT ON)
```

The project owner decides if it is `ON` or `OFF`. Nothing else in the code changes with it: the menu, the
notice, the launcher's build and the release test follow it. The README, `docs/DESIGN.md` and
`docs/status.md` say which one it is.

- `GCN_NETPLAY_ONLINE` is a CMake cache value, so a build folder keeps it. In the folder of a release ZIP,
  `VERSION.txt` and the switch decide at each build ("The online test version", below).
- `tools\build.ps1` compares the cached value with the switch at each build, in a clone too, and
  configures again when they differ. So an update turns online play on or off in an old folder.
- In a clone, `cmake -B build -DGCN_NETPLAY_ONLINE=ON` overrides the switch until the next `tools\build.ps1`.
- CMake prints the value.

**The release test.** `tools\test_release.ps1` reads the switch in the ZIP and checks that the build has that
state. When it is ON, it also runs the network safety tests, the menu test and one match with the built
game. `tools\netplay_matrix.py` is the longer check of a release with online play: all 12 stages at 60 and
120 fps, long matches, a far friend, loss, and AMD graphics. A run fails when the logs do not
show state checks for the whole match.

**The texts.** The Online page of a normal version says that online play is a beta. A test version says that
it is an early test (`src/online.cpp`). The players' guides are [online.md](../online.md) and
[online-test.md](../online-test.md).

### The online test version (2026-12-23)

The public can test online versus before it is in a normal release (#276). Players build from a ZIP, so
the ZIP decides.

**The marker** is the version's name, `online-test-<n>`, on the first line of `VERSION.txt`.

| Who | With the marker | Without it |
|---|---|---|
| `tools\build.ps1` (Play.bat uses it) | configures with `GCN_NETPLAY_ONLINE=ON` | configures with the switch's value, also when the build folder had the other one |
| `CMakeLists.txt`, in a folder with `VERSION.txt` and no `.git` | sets ON | sets the switch's value, also against `-D` |
| `tools\play.ps1` | says that this is a test version | |
| Bug report, match report, invite, Online page | name `online-test-<n> (commit ..., online test ZIP)` | name the release |

Every ZIP has its own `VERSION.txt`. Thus a normal ZIP over the folder of a test version takes the
marker away, by an update or by hand.

**Why no player gets it by surprise.** Launchers and games since v0.2.0 (v0.3.0 and v0.3.1 too) read the
list of releases, and take only tags of the form `vX.Y.Z`. They do not look at the pre-release mark: all
releases have it. So the tag's name must keep the test version out. `online-test-1` does.

| This folder | Newer normal version | Newer test version |
|---|---|---|
| Normal version | offers it, as before | says nothing |
| Test version | says that it exists, and that the way to it is a new folder; installs nothing | offers it; Enter alone means no; reminds the player that the friend needs it too |

The game in a test version looks for nothing. Help > Update says why. The launcher also refuses a
download whose `VERSION.txt` does not name the version that the player accepted.

**To make one:**

1. `python tools/make_release_zip.py --online-test 1 --ref <commit>` writes
   `dist/sfassault-recomp-online-test-1.zip`. Then run the checks of the "Release ZIP" workflow on it.
2. Give the GitHub release the tag `online-test-1` on that commit. **Never use a tag of the form
   `vX.Y.Z` for it:** every player would get the offer.
3. Mark it as a pre-release, and not as the latest release.
4. Attach the ZIP with its name unchanged. The update needs the name and GitHub's SHA-256 digest.

Do not leave 20 test versions newer than the newest normal version: the launchers read only the newest
20 releases. The tag does not change the name of a later normal ZIP: `make_release_zip.py` and
`build_stamp.cmake` read only `v*` tags.

**Tested** on one PC with a stand-in for GitHub's list (`tools/update_test_server.py`):

- Two new folders, each with the test ZIP and built by Play.bat, played the vs-katina script. The host
  and the joiner started from the Online page, with the code. 9,000 frames, 149 state checks: SAME.
- v0.3.1, built from its own ZIP: its launcher and its game pass over `online-test-1` and
  `online-test-2`. With v9.0.0 in the same list, it offers v9.0.0, installs it, and has no online play.
- A test version: Enter keeps it, `y` installs `online-test-2` with online play, and v9.0.0 is only a
  message.
- A normal ZIP by hand over a test version: online play goes off, and `--netplay-online` is refused.
- A release v9.0.0 with a test ZIP in it: the new launcher refuses the file. v0.3.1 has no such check.

### Clock jumps (risk 1)

Netplay turns the pacer's own catch-up jumps off (phase 2). The question was whether a normal
PC keeps real time without them, with the default settings (adaptive draw distance on).

- **At 60 fps, yes.** The phase 2 and phase 3 sessions at 60 ran at 99.9 to 100% of real
  time on both sides, two instances on one PC, also with 10% loss and 30 ms lag.
- **At 120 fps, no.** A 120 fps session without jumps ran at 96.7% of real time (two
  instances). One instance replaying its log ran at 98.0% (`--hidden`) and 98.3%
  (`--headless`), so the renderer is not the cause. The shortfall comes in bursts, in the
  heavy parts of the match: the pacer re-anchored about 30 times, each after the guest fell
  100 ms behind, 3.8 s in all. The game then runs slower than real time for a moment.
  `GCN_CLOCKLOG` now counts these re-anchors and the time they gave up.

So phase 3 adds **shared jumps** (`shared_jump` in the fork's `netplay.cpp`):

1. With its input for tick T, each side sends how far its guest clock is behind its host
   clock, in ms (0 to 100). Each side measures it when it makes that input, at tick T minus
   the delay.
2. At tick T both sides have both numbers, so both make the same choice: a jump by the
   smaller of the two lags, less the shared jumps made since the numbers were measured. A
   jump is made only when 4 ms or more is left, as the pacer's own jumps.
3. The jump is made at the first `clock_pace` after that tick, the same back-edge count on
   both sides, and goes into the input log like any jump. A replay makes it at the same count.

The smaller lag, not the larger: only a jump that both sides need is made. A side that is
behind alone (it waited for a late packet) runs unpaced until level, as before. In lockstep a
slow side holds the other back within the input delay, so a slow PC soon makes both lags grow.

Result, at 120 fps with 10% loss and 30 + 20 ms lag (`p3-120-bad` below): 1,683 shared jumps,
the same count and the same 16,869 ms on both sides. In the match the guest kept real time:
20.0 virtual seconds in every 20 host seconds, at 110 to 116 presented frames a second. The
state hashes and input logs were the same on both sides. An unpaced `--hidden` replay of the
host's log is SAME as the live run at all 300 frames, so the recorded jumps replay exactly. A jump does not invent a frame: every presented frame is a
real game update (see "A jump is not a dropped frame" in the fork's `docs/diagnostics.md`).

### Phase 3 results

Each session is `tools\netplay.ps1 -Script vs-katina` with two hidden instances on one PC over
127.0.0.1 (Windows 11, 2026-12-13), delay from the ping. In every run the two input logs are
identical and the two state-hash logs are SAME at every frame.

| Run | Frames | Network | Ping, delay | Checks | Result |
|---|---|---|---|---|---|
| 60 fps, pause test | 9,000 | localhost | 0.0 ms, 1 tick | 150 | in sync, 100% real time |
| 60 fps, bad network, 25 s pause | 9,000 | 10% loss, 30 + 20 ms lag | 107.5 ms, 8 ticks | 149 | in sync, 99.9% real time |
| 120 fps (host's setting), 25 s pause, no shared jumps | 18,000 | localhost | 0.6 ms, 1 tick | 300 | in sync, 96.7% real time |
| 120 fps, bad network, 15 s pause, shared jumps | 18,000 | 10% loss, 30 + 20 ms lag | 93.9 ms, 8 ticks | 299 | in sync, real time in the match |

- **Pause.** In both paused runs the other side printed `player 1 paused the game` and then
  `player 1 resumed the game`, and neither side timed out while the pause was on.
- **Ping under simulated lag.** The handshake's ping (94 to 108 ms) is above the live round
  trip that the summary line gives (72 ms): `GCN_NETPLAY_LAG` holds every packet, and the
  ping burst meets the 10% loss too. On a real network the two are closer.
- **Replays.** An unpaced `--hidden` replay of the shared-jump run's host log is SAME at all
  300 frames. A `--headless` replay of the same log parts from frame 5,220. A `--headless`
  replay of the run without shared jumps parts at the same frame, so the shared jumps are not
  the cause; the headless renderer stub gives the guest something the renderer does not. (Found in
  the retest below: the depth reads.)
- **Build ID.** A copy of the exe with its build ID changed to `00000000deadbeef` joins and
  stops with exit code 5 and a message that names both builds.
- **Disc.** A .iso and a scrubbed .ciso of it (63 blocks of filler dropped) give the same
  content digest, `54eb023cd081a2a8`. One byte changed inside `main.dol` gives another.
- **Fuzz.** `--netplay-fuzz` with 2,000,000 packets (seed 7 and 11) and 3,000,000 packets
  (seeds 1, 2 and 3): no crash, every bound held. After the trust rules: 1,000,000 packets
  (seed 5) pass, and `--netplay-portmap-fuzz` with 1,000,000 inputs (seeds 1 and 2) passes.
- **Port mapping.** `tools/fake_router.py`: 81 of 81 cases pass, 60 of them damaged
  descriptions, and every lie in "Trust rules" is refused in 4 s or less. No test asked the
  real router anything.
- **Forged hellos.** `--netplay-squat-test` passes: the forged hellos got 3,339 bytes back for
  31,059 sent and were dropped, then the real joiner got the whole card, again from 0 after a
  damaged one.
- **After the trust rules.** A 60 fps session with 10% loss, 30 + 20 ms lag and a 5 s pause
  (2,400 frames) is in sync: 39 checks, input logs the same, state hashes SAME.
- **Join codes.** `--netplay-code-test`: 20,000 codes read back, and 5,864,436 typos, swaps
  and bad codes are all refused.

### Rounding on two PCs (#303)

IEEE gives `+`, `-`, `*`, `/`, `sqrt` and `fma` one correct result. The C library's other functions have none:
each library, and each version of the Windows UCRT, can give another last bit.

| Host code | Function | Reaches the game? |
|---|---|---|
| `sfassault_ease_k` (`src/frame_rate.cpp`), when the game runs at 2 or 4 times its own rate | `pow` with the exponents 1/2 and 1/4 | Yes. Now it uses `sqrt`, once or twice |
| `step.cpp` in the fork | `pow` | No. `recomp/steps.txt` lists no sites |
| The resampling tables of the console mix (`ax.cpp` in the fork) | `sin`, `cos`, rounded to 16 bits | Yes, but the last bit of `sin` cannot change an entry. The nearest entry is 0.0003 from a rounding boundary, and a last bit moves it by about 0.00000000001 |
| `src/onfoot_modern.cpp` | `pow` | Only through the local pad, which both games get |

**What the new code changes.** A program compared `pow` and `sqrt` for 20 million random values at each multiple. The
root differs in its last bit (of 53) for 0.05 % of the values at 2 times, and for 14 % at 4 times. The product, in
the single precision that the game keeps, differed for none. At the game's own rate the code does not run.

### Each player's own controls (#303)

This is done: in a match, each player keeps their own controls.

Before, the host's `controls.dual_stick_default` decided Guest's controller setting for both players. An Original
player with a Modern host played as Dual Stick, and a Modern player with an Original host had no Modern controls.

- In a session, and in a replay of its log, Guest starts on the game's Single Stick on both PCs.
- Each PC looks at its own player's settings. If they need Dual Stick, the pad carries the mark of the mouse
  (see [onfoot-controls.md](onfoot-controls.md#the-mouse-with-every-controller-setting-297)). Both games
  read the mark and play that one player as Dual Stick.
- The settings that need it: Aiming = Modern, a button layout or a moved button on foot or in the Landmaster, and
  `controls.dual_stick_default`.
- A change in the menu during a match works at once, in both directions. The setting has the fork's flag
  `PerPlayer`, so the menu does not disable it in a match as it does the host's settings.
- A controller setting that the player picks in the game's own Options during the session stays.
- A log of a session from an older build, with a host that had `controls.dual_stick_default` on, does not replay the same.

`controls.arwing.tight_turns` changes the game's flight itself. It stays the host's, for both players.

**The test.** `python tools/test_online_controls.py` plays matches in which the two sides have different controls. The
players act one after the other. The test reads both pilots and both vehicles from the game's memory, on both sides.
Each case runs at the 60 setting (a versus match runs at 30 frames a second there, as in the original) and at 120.

| Case | What it proves |
|---|---|
| `foot-modern-original`, `foot-original-modern` | The Modern player turns with the right stick, walks sideways with the left one and jumps with A. The Original player turns with the left stick and jumps with Y |
| `foot-aim`, `foot-aim-swapped` | The gyro of one player and the mouse of the other turn only their own aim, by the right angle. With the mouse off, that player is on Single Stick again |
| `arwing`, `arwing-swapped` | LT banks left with Two bank buttons, and to the side of the stick with the original buttons. A bank turn is 162 degrees a second for both with the host's Tighter bank turns, and 118.8 for both without |
| `tank-<side>-<preset>`, `tank-join-mouse` | The stick that turns the Landmaster and the button that hovers are those of the driver's preset |

`--lossy` adds 10 % loss and 10 + 10 ms lag. `--replay` also plays the host's input log again and compares the players.
`SFASSAULT_TEST_RIDE` (`src/versus_bots.cpp`) walks the pilot to the vehicle.

Results on 2026-12-29, on one PC over loopback: all cases pass with `--replay` (226 checks). Four cases pass with
`--lossy`, at 60 and 120. The build before #303 fails the two on-foot preset cases. Two routes at 120 have the same state
hashes with the old and the new build (333 and 712 hashes). Not tested: two PCs, and a real mouse, gyro or controller.

### Retest on main (2026-12-23)

The port changed much since phase 3, so all of it was tested again before the public test (#276).
Main at 2eadd81 had one fault that ends matches, and some things that could become one.

**The desync on main.** On Sauria, a host at the default scale and a joiner with `--scale=4`
part at frame 3,360. The first blocks that differ are RAM 80500000 to 806FFFFF. The cause is the
depth read of the lens flare (#85): the game reads the depth that the GPU drew, and that value
depends on the resolution. Corneria and Titania stay in sync with the same settings.

**What changed.** The fork's `neutral_host` is on during a session and during a replay of its log:

| What | Before | Now |
|---|---|---|
| Depth reads | The GPU's depth, which differs with scale, aspect ratio, draw distance and GPU | 0 on both sides. The sun has no lens flare online |
| Clock | Each player's local time | UTC on both sides |
| System fonts | The player's setting or IPL dump; the handshake refused a difference | The Rounded substitute on both sides |
| Aspect ratio | The handshake refused a difference | Each player has their own |

Also:

- The joiner's local controls did not follow their player. The joiner plays as player 2 on local
  port 1, so the control scheme, the rumble, the button names and the free aim now ask
  `netplay::channel_of_port` which player a local port plays.
- Every other setting is flagged `AffectsGuest` (the host's value counts for both), or changes
  only the picture, the sound or the local controller.

**How it was tested.** `tools\netplay.ps1 -Stage <name>` starts a versus match on any of the 12
stages. It uses a scratch card with every stage unlocked and random presses for both players.
`-HostSet`, `-JoinSet`, `-HostEnv` and `-JoinEnv` give each side its own settings. In the runs
marked "mixed" the two sides differ as much as they can:

- Host: aspect ratio 4:3, draw distance 8.
- Joiner: `--scale=4`, 21:9, adaptive draw distance off, modern controls and buttons, button
  pictures for the controller, faster menus, HUD at 1.5, the other system font, and the time zone
  UTC+9.

| Run | Network | State checks | Result |
|---|---|---|---|
| Main, Sauria, joiner at 4x scale | localhost | 55 | **Desync at frame 3,360** |
| All 12 stages at 120 fps, mixed | localhost | 198 to 227 each, 2,552 in all | in sync, 12 of 12 |
| All 12 stages at 60 fps, mixed | localhost | 99 to 113 each, 1,272 in all | in sync, 12 of 12 |
| Corneria, 120 fps, real time, 5 s pause | 10% loss, 30 + 20 ms lag | 211 | in sync |
| Corneria, 60 fps, real time, 5 s pause | 10% loss, 30 + 20 ms lag | 105 | in sync |
| Zoness, 120 fps, real time | 10% loss, 30 + 20 ms lag | 199 | in sync |
| Titania, 60 fps, real time | 10% loss, 30 + 20 ms lag | 101 | in sync |
| Three full matches to their results, 60 fps (71,600 frames) | localhost | 1,193 | in sync |

- "Mixed" is the list above. The 24 runs go as fast as the PC allows, with 2,400 frames of random
  play. "Real time" runs are paced. In every run the two input logs are the same too.
- The host dumped frames in the 24 runs. All 12 stages show the right place with both players in play.
- **Clock.** At 120 fps with the bad network, both sides made the same 608 shared jumps (4.1 s) on
  Corneria.
- **Replays.** A replay of a session's log is SAME as the live session, with `--hidden` and with
  `--headless` (Sauria at 120 fps, Titania at 60 fps). In phase 3 the headless replay parted. The depth
  reads caused that too.
- **Without netplay nothing changed.** The routes `title-short` and `fortuna` give the same state
  hashes on main and on this change, one every 60 frames to the end (50,322 frames).

**What the host sends.** Until part 8 of #276 the host sent its whole memory card (512 KB) to the
joiner. Now no card is sent: see the next section.

### A new card for each match (2026-12-23)

A match uses an empty memory card that each PC makes itself. **No card goes over the network**, and
neither player's own card is written.

- **The card.** Both sides format the same 512 KB card. The format time is the session's start time, so
  the bytes are the same on both. The card is in memory only. Until #305 it was a file: see
  [A desync at frame 60](#a-desync-at-frame-60-2026-12-29). Each input log has a copy for its replay.
- **The unlocks.** The host reads its own card and takes 34 yes-or-no values from it: 16 stages, 8 rules,
  Peppy, Wolf, the Wolfen, and 7 weapons and items. They go to the joiner as two numbers with the other
  settings that the guest reads (`netplay.versus_places`, `netplay.versus_extras`). The code is
  `src/netplay_unlocks.cpp`; the fork calls it through `netplay::set_host_setup`.
- **Whose unlocks.** The host's, as on one console with one card. The joiner's own card is not read at all.
- **In the game.** Both games set the same bytes in the save data in RAM ([save-data.md](save-data.md)) at
  the end of the same guest frame, when the game has made that data (about frame 660, before the
  title). A byte is only set, never cleared. The two numbers are in both input logs, so a replay has them.
- **What the players see.** The game finds no save, and asks **Create Star Fox: Assault game file?** Yes
  and No both work. Both players are "Guest". The controls that a player set in the game's own User
  Settings do not come along. The port's own settings do.
- **Why not a generated card.** A list of 34 values is all that a match needs. A card can hold more than
  was meant, and it needs 512 KB of transfer with its own checks. The code for that transfer is gone
  (protocol 5).

| Test | Result |
|---|---|
| Every packet of a session through a relay on 127.0.0.1 (`gcn-recomp/tools/netplay_capture.py`), menus and a match, 71,897 packets, 17 MB. The host's card had two typed names, the joiner's own card two others | no name, and none of 4,009 pieces of 8 bytes of the host's card. A planted piece is found |
| The two real cards before and after the session | not changed (SHA-256) |
| A host with everything unlocked, frames of both sides | 16 stages, Fox, Falco, Slippy, Krystal, Peppy and Wolf, and the Wolfen, the 8 rules, the same on both |
| A host with no card, a joiner with everything unlocked | both have only what a new save has: 6 stages, 4 characters, no Wolfen |
| "No" to the game file, then "Yes" to go on without saving | the same unlocks |
| Corneria, 120 fps, localhost | 200 state checks, in sync |
| Titania, 120 fps, 10% loss, 30 + 20 ms lag | 350 state checks, in sync. A replay of its log is SAME, hidden and headless |
| Katina, 60 fps, localhost | 123 state checks, in sync |
| Sauria, 60 fps, 20% loss, 30 + 20 ms lag | 108 state checks, in sync |

**The router's port.** The lease is 2 hours. The host now renews it at half of the lease that the router
gave, so each hour. When the router does not take a renewal, the host asks again after 1/16 of the
lease, 60 seconds at most. At the end of the session the port is closed as before. A router that takes only
permanent mappings needs no renewal. `tools/fake_router.py` tests it with a lease of 4 seconds
(`GCN_PORTMAP_LEASE`): renewed 4 times or more with no gap, renewed after two refusals, a gateway that
grants less than asked, and the port closed at the end each time. All 52 cases
pass. `tools/netplay_menu_test.py` has a match longer than its lease: renewed in play, never late, and the
port closed at the end.

### Each player's own screen (2026-12-23)

Online, each PC shows only its own player's view, on the full screen (#276). The code is
`src/cpu_screens.cpp`, with the renderer's solo view that the CPU players' screens use
([versus-bots.md](versus-bots.md)).

- **Setting:** Game > Versus > **Online screen**: **Full screen** (default) or **Split screen**
  (the original). In `settings.txt`: `game.online_screen`. Each player sets it for their own
  picture. The menu shows it only in a build with online play.
- **Which view:** the host's PC shows player 1, and the joiner's PC shows player 2. The view is
  the one around the centre of that player's camera viewport.
- **What it changes:** only how the frame is drawn. The guest runs the split screen on both PCs,
  so one player can use Full screen and the other Split screen.
- **Speed:** the other view is not shown. The second pass, the widescreen culling and the adaptive
  draw distance leave that view out (`view_hidden()`), and they ask which view is drawn now, not
  which player it is.
- **Button names on the HUD** follow the player whose view is shown.

**The sight.** In this view the small sight on foot stood at the wrong place, with its pieces apart.
Matches against CPU players had the same fault. Each piece went to the side of the screen that
it lay on. Now everything between 10% and 77% of the view's height stays with the scene
(`render_set_solo_scene_band`), and the sight's textures are on the list in `src/widescreen.cpp`.

| Match, with random presses | State checks | Result |
|---|---|---|
| Corneria, 120 fps, both on Full screen | 191 | in sync |
| Titania, 60 fps, both on Full screen, joiner at 16:9 | 101 | in sync |
| Katina, 60 fps, host on Split screen, joiner on Full screen at 16:9 | 89 | in sync |

The frames of both sides show the right player's view, with the HUD at the sides of the screen.

### The menu (2026-12-23)

**Online > Play with a friend** is in the menu (F1) of a build with `-DGCN_NETPLAY_ONLINE=ON`. A
build without it has no Online menu at all. The page and the screens are generic
(`runtime/netplay_screens.cpp` in the fork). `src/online.cpp` gives the invite its version and its
download page.

- **The game starts again.** Both guests must run the same frames from the boot. So Host and Join
  ask first, then start the program again. What was not saved is lost, and the page says so.
- **Host a match** opens a screen with the connection check, **Copy invite**, the code (hidden at first) and the
  progress. The window answers all the time, and Cancel stops the wait. A host waits for one hour.
- **Copy invite** copies a text for a private message: the exact version, where to get it, that the
  friend needs their own disc image, the code, and a request not to pass the code on. The screen says that
  the code contains the host's internet address.
- **Join:** the friend pastes the code, or the whole invite. A typo shows at once, before the game
  starts again. A joiner stops after 90 seconds without an answer.
- **During the match** the page shows the ping and the delay, and Leave the match.
- **The end:** when the other player leaves, the connection is lost or the two games part, the
  screen says what happened and what to do. It has Play offline and Quit. After an error the
  host has Try again, and after a match either player can host the next one.
- **Errors are sentences.** Different versions, discs, mods or settings, a wrong code, a host that
  does not answer and a port in use each have their own text.

`python gcn-recomp/tools/netplay_menu_test.py build/sfassault.exe build/netplay/menu` tests it with two
hidden instances on 127.0.0.1 and a fake router.

The test's cases are: a match to its end, the other player leaves, a desync, a second match hosted
on the same port, settings that differ, a wrong code, a typo, no router, a provider's NAT, and a PC with
a public address. All pass. A build without `GCN_NETPLAY_ONLINE` has no Online menu.

### Clear screens and refusals (#302, 2026-12-29)

The protocol is 7 now. The generic parts are in the fork (`netplay.cpp`, `netplay_screens.cpp`,
`overlay.cpp`). This game's texts are in `src/netplay_unlocks.cpp` and `src/free_aim.cpp`.

| Part | What the player sees |
|---|---|
| A refusal | The reason crosses the network as a number, with the version's name. Each PC writes its own text. Thus a false host cannot show its words or a link on the joiner's screen |
| Another version | With two names `vX.Y.Z`, the text says which side is older, and to start Play.bat and install the update. With other names, it shows both and says where to get the same version |
| Another protocol | Both sides get a clear text. A joiner of protocol 6 gets one too, in the old form |
| The host's screen | It says that the friend was refused, and why. The host waits on, and the same code works |
| A pasted invite | Its version line is compared at once, before the game starts again |
| The code | Hidden until **Show the code**. **Copy invite** is the main button. The code for the home network is hidden too: it holds the same secret |
| The joiner's address | A line beside the code field and in the question says that the friend can see it |
| Settings in a match | Each setting that the game reads shows the value in force, is disabled and has "(the host's)" beside it |
| The free camera | The Online page says that it is not in online play. In a match, Controls > On foot says it beside the entry |
| Reset and Quit | In a match the question says that the match ends for both players |
| The firewall | The host's screen and the no-answer text name the page in Windows Security. The game changes no rule |
| The next match | The Online page says: select Retry or Select Stage in the game |
| The order | The host's screen has the invite first, then the progress, then the connection |
| Check again | On the host's screen, when the router did not open the port or did not tell the address |

**Not built: play again with the same friend and no new code** (audit item flow-8). Both programs start
again for each session, so the next secret must reach both PCs. The packets have tags but no encryption, so a
listener can read a secret that one side sends. A secret made from the last session's key is known to
anyone who has the old code and a recording. A safe way needs a key exchange. It also needs a saved
request on both sides, and a new address when the router gives another port. That is not a small change.

**The tests.** `netplay_menu_test.py` has new cases for each refusal: `version`, `version-host`,
`version-name`, `protocol`, `protocol-host`, and with `--old=<exe>` a real build of protocol 6 on each side
(`old-joiner`, `old-host`). `page` and `in-match` make pictures of the menu. `--netplay-squat-test` sends each
refusal, old and new, with a false text to the joiner's parser.

Results on one PC, over loopback, with the fake router (2026-12-29):

| Check | Result |
|---|---|
| `netplay_menu_test.py`, all cases, with `--old=` a build of protocol 6 | passed, 31 cases, 134 checks |
| `--netplay-squat-test` | passed |
| `--netplay-fuzz=1000000` | passed. It found one fault first: a zero byte passed the filter for version names |
| `--netplay-code-test`, `--netplay-portmap-fuzz=300000` | passed |
| `tools/fake_router.py` | 64 of 64 cases passed |
| `tools\netplay.ps1 -Stage corneria -Fps 120 -Fast` | in sync, 260 hashes equal |
| The same with `-Drop 10 -Lag 10 -Jitter 10 -Delay 4` | in sync, 260 hashes equal |

No test used two PCs, a real router, the internet or the firewall window.

### The connection check (2026-12-23)

The host's screen checks the connection before the host sends the invite. It asks only the home
router, and no outside service.

| What the router says | What the screen says |
|---|---|
| It forwards the port, and its address is public | OK twice, and the code |
| It does not forward the port | Turn on UPnP and select Check again, forward the port by hand (the port and the PC's address are there), or let the friend host |
| Its own address is private (another router, or the provider's NAT) | The friend cannot reach this PC. Let the friend host, or ask the provider for a public IPv4 address |
| No address | The host reads it from the router's status page and types it. Then the code appears |
| No router: the PC has a public address of its own | OK. No port needs to be opened |

**What the check cannot prove:** that packets from the internet arrive. The PC's firewall, the
provider, or a router that reports a mapping but does not make it can still stop them. The screen
says this. Only the friend's try shows that it works. When both players are behind a provider's NAT,
no direct connection is possible.

### The report (2026-12-23)

**Help > Report a problem** has the last online match of the past 24 hours. The end screen of a match has
**Copy a report** with the same text. An example:

```
Last online match:
  Version: online-test-1 (commit 0123456, online test ZIP)
  Player 2 (joined)
  Ping: 74 ms at the start, 71 ms at the end
  Input delay: 6 ticks (50 ms), chosen by the host
  Lost packets: 9.8% of the other player's 5120
  Time: 41 s, 0 s of it paused; 2400 frames, 59.9 frames/s on average
  Waits for the other player: 31, 212 ms in all, the longest 24 ms
  State checks passed: 40
  How it ended: desync at frame 2460
```

- **How it ended** is one of: finished, connection lost, desync with its frame, or why the match
  did not start. "The program stopped without an end" means a crash or a killed process.
- **What is not in it:** no IP address, no join code, no game data. `netplay::redact` replaces
  addresses and codes in every text of the report and in everything netplay prints. The test
  `--netplay-code-test` checks it with 300 random addresses and codes.
- **The log** (`saves/last-run.log`, or the console) says "a player on the internet (IPv4)" in place
  of the address. A session from the menu prints no code. A session with `--netplay-host` still
  prints the code in the console, because the host has no other way to get it.

### Results of the secret (2026-12-23)

| Test | Result |
|---|---|
| `--netplay-code-test`: 3,000 codes, 2.4 million typos | each code reads back, each typo is found |
| `--netplay-squat-test`: a stranger, forged packets, wrong codes, a host without the secret | passed. The stranger sent 321,040 bytes and got 14,430 back. The joiner refused the false host |
| `--netplay-fuzz=1000000`, both sides | passed |
| `--portmap-fuzz=300000` | passed |
| `gcn-recomp/tools/fake_router.py` | 46 of 46 cases passed |
| A real joiner with the code of another session | refused, with a sentence that says why |

| Match with the secret | Network | State checks | Result |
|---|---|---|---|
| Corneria, 120 fps | localhost | 191 | in sync |
| Katina, 60 fps | localhost | 89 | in sync |
| Titania, 120 fps, real time | 10% loss, 30 + 20 ms lag | 202 | in sync |
| Sauria, 60 fps, real time | 20% loss, 50 + 30 ms lag | 84 | in sync |

### A desync at frame 60 (2026-12-29)

One session of 38 stopped with `desync at frame 60` (#305), and later a second one. Up to 4 sessions ran at
once from one folder.

**The cause: a shared file.** The empty card was a file: `saves/netplay/memcard_p1.raw` for each host
and `memcard_p2.raw` for each joiner. Two hosts in one folder thus had the same file. A side wrote the file
in the handshake and read it later, at the boot. The time between them is long when the shaders are not in the
driver's cache (5.9 s in that run). Another session could write the file in that time: its new card, or
the game file that its game made. `check_boot` did not see this, because the card is not in RAM at
that time.

**The proof.** The state hash of a replay depends on the card in its folder:

| Replay to frame 60 | Card | Hash |
|---|---|---|
| The joiner's log | its own | the joiner's |
| The host's log | its own | **the joiner's**, so the host was the wrong side |
| The host's log | the card with the game file that the Sauria session of the same second wrote | **the host's**, all 64 bits |

The two replays of the host's log differ in 159 bytes of RAM, in 6 places from 0x802F98A6 to 0x8033EE73.

**The fix.** The card is in memory (`g_memcard_empty_since` in the fork), so no other process can change it. The
state check is not changed.

**Who could see it.** Only sessions in one folder on one PC: tests, or a player who hosts twice at the
same time. Two players on two PCs have two folders, so this fault could not stop their match.

`python tools/netplay_starts.py --starts 400` runs many short sessions in one folder, 4 at a time:

| Build | Folder | Starts | Desync at the start | Card file not writable |
|---|---|---|---|---|
| Before | one for all | 100 | 22 | 5 |
| Before | one for each session | 200 | 0 | 0 |
| Now | one for all | 400 | 0 | 0 |

Also in sync, up to 4 sessions at once in one folder: the settings of the failed run 8 times, and
Corneria, Sauria and Titania at 60 and 120 fps, clean and with 10% loss and 10 + 10 ms lag (12 runs).

A replay has its own copy of the card, `memcard_replay.raw`, in the folder of the log. Do not replay one
folder twice at the same time. `tools\determinism.ps1` makes two copies for this reason.

### A real router (2026-12-29)

One PC, a TP-Link M5 router with UPnP. The router's own list of mappings was read before and after each step.

| Step | Result |
|---|---|
| Host | The router opened the UDP port and gave its public address. The check was green |
| A normal end | The mapping was gone |
| The game was killed | The mapping stayed. The next start of the game closed it |
| Join with the real code, through the public address | In sync, 29 state checks, both sides ended normally |
| The Windows firewall question | Windows made **Block** rules for the program as soon as the question showed, and changed them to Allow after a click on Allow. A question that goes away without an answer leaves the block |

Both copies of the game ran on the same PC, so no packet came from another network.

### What needs a real two-PC test

All tests above ran on one PC, and almost all over 127.0.0.1 with a fake router. [online-test.md](../online-test.md)
is the guide for the testers. Only a test on two real networks can prove these points:

| Point | How to see it |
|---|---|
| Other routers open the port (UPnP or NAT-PMP), and a friend on another network gets in | The check is green, and the friend's join works |
| The mapping goes when the game closes | The router's UPnP page has no `GameCube netplay (gcn-recomp)` after the match |
| The advice helps when the router does not open the port | A port forwarded by hand and a typed address make a code that works |
| A provider's NAT is found | A player on such a connection gets the red line, and the match works when the other one hosts |
| Windows asks about the firewall once, and play works after Allow | On both PCs, on a Private and on a Public network |
| A PC with no Allow gives a clear result | The joiner's screen says that the host did not answer |
| The delay fits a real ping, and the controls feel right | Ping and delay from the report, and what the players say: same city, same country, another continent |
| Real packet loss and jitter, on Wi-Fi too | Lost packets and waits from the report |
| Two different processors (Intel and AMD) and graphics cards stay in sync | Matches to the end, with state checks passed and no desync |
| A long match, over an hour | It goes on. After an hour the log says `the router renewed the forwarding`. After 2 hours the match still goes on |
| A short loss of the connection | Wi-Fi off for 5 seconds: the match waits, then goes on. After 20 seconds it ends with its reason |
| Joining by IPv6 or by host name | `--netplay-join=[<address>]:<port>/<key>` from the command line |
| The code on the same home network | The second code on the host's screen works for a friend on the same router |

**The first test.** One player hosts, and the other joins with the invite only. They get no other help. Then
they change roles. They play a match to its end each time, pause once from each side, and send both
reports.
