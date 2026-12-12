# Online versus: netplay (issue #36)

The plan is delay-based lockstep, the way Dolphin's netplay works. Each player runs the game, only
controller inputs cross the network, and every PC computes the same match. That only works if two
instances fed the same inputs stay identical. Phase 1 checks this on one PC. This file has the
results, what has to match at the start, the risks, the design for phase 2, and what phase 2
built and how it tested.

## Where it stands (2026-12-11)

- **Phase 1 is done.** Two instances fed the same inputs stay identical (below). The regression
  check that was left is done too: `tools\regress.ps1 -Route fortuna,title-short -Every 600` is
  SAME against main's pin with netplay off. The versus check is phase 2's test.
- **Phase 2 is done.** Two instances on one PC play versus matches in lockstep over localhost,
  with no desync, also under simulated packet loss and lag. See "Phase 2: what was built" and
  "Phase 2 results" at the end.
- **Phases 3 and 4** (internet with NAT and room codes, a menu) are still to do.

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
- **EFB peeks.** CPU reads of the EFB go to `efb_peek`. Only the runtime's weak default exists,
  which returns 0, so every PC reads the same 0. That isn't what a console returns. If this game
  turns out to need real peeks, a real implementation would read the GPU's EFB at the
  player's resolution. Netplay would then need the peek answered from a 1x copy (a small
  native-resolution readback of just that pixel's block) so every player reads the same value.
- **Frame pacing.** The guest waits at a frame's end for the front end to catch up
  (`kFeMaxFrames`). Virtual time doesn't move during that wait, so a slower renderer
  (`--scale=4`) changes nothing the guest can see.

The audio device thread doesn't touch guest memory either. It only drains a host-side sample
ring. AX mixing runs when the guest's DSP mail asks for it, on the guest's timeline.

### What the test does not cover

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
| Disc | Every DVD read lands in RAM | SHA-1 of the image (`065341b8575adea00fd0a75e389f135d32840423` for GF7E01 rev 0), compared in the handshake. Cache it: hashing 1.4 GB takes seconds |
| Build | The recompiled code is the game | A build ID compiled in by CMake: this repo's commit, the gcn-recomp commit, `recomp/*.txt` (patches, HLE, idle) and `main.dol`'s SHA-1. Each player builds from their own disc, so the exe itself won't be byte-identical across compilers. The ID should also carry the compiler and its version: refuse a different ID, and warn on a different compiler |
| Memory card | It decides what versus has unlocked (stages, characters, modes), and the game loads its save from it | See "Unlock state" below |
| RTC | The calendar the game reads; it may seed randomness | The host's start time in the handshake, given to `rtc_set_base()` before boot, as a replay does with its log's `# epoch` |
| Pads plugged in | The game reads which ports have a controller | Set by the session (one channel per player), not by each PC's USB devices. A replay already ignores live pads completely |
| Guest-affecting settings | Settings flagged `AffectsGuest` and the `GCN_*` variables that change the guest: `GCN_VI_RATE`, `GCN_CPU_SCALE`, `GCN_CATCHUP`, `GCN_CLOCK=host` (never allowed), step scaling | The host's values in the handshake, applied on both sides. This game has no `AffectsGuest` settings yet. Its 120 fps work (#12) would add some |
| System fonts | `OSInitFont` reads them into RAM | They come from a player's IPL dump or one of the fork's two substitutes (`fonts/rounded/`, `fonts/`), by the System font setting. The handshake compares a hash of them (`exi_font_digest()`) and stops with a message that names the setting when they differ (#135) |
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

Option 2 fits the issue best. Option 1 is a fallback until the flags are known. Either way, the
card is a scratch copy during a match. Saves the game makes then are thrown away, so a player's
real card is never touched.

## Risks for later phases

1. **The clock's catch-up jumps (the main one).** In a live run, when the host falls more than
   4 ms behind real time, virtual time jumps to catch up (`clock_pace` in the fork's
   `cpu.cpp`). How often that happens depends on the host's speed, so two PCs would jump at
   different moments and part within a frame. Waiting for a late remote input would cause
   jumps too, since the guest stands still in real time while it waits. Phase 2 must turn
   catch-up off in netplay, and re-anchor the pacer after each wait (as the menu's pause does)
   rather than catching up. Without catch-up, a slow PC slows the match down for everyone,
   which is what Dolphin does. Later the jumps could be shared: each input packet would carry
   the sender's lag, and both sides would make the larger jump at the same SI tick.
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
     differ between C libraries. It only matters once that scaling is on.
   - NaN payloads differ between x86-64 and ARM64. The boss bug (#42) showed this game's maths
     can reach infinities and NaNs. Cross-architecture play (a Mac on Apple silicon against a PC) should stay off
     until it's tested.
4. **Pausing.** The menu's pause is invisible to the guest, but in lockstep a paused player
   stalls the other. Netplay should send the pause to both and show who paused.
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
   reason (`--netplay-bind`).
8. **The host's settings text (phase 3).** Over the internet the host can be anyone. The joiner
   must keep taking only its own `AffectsGuest` keys from WELCOME, clamped to their ranges, as
   `apply_logged` in the fork's `runtime/settings.cpp` does today. Any new field that the host
   sends needs the same limit on the joiner's side.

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
- **Unlock state.** Option 1: the host sends its memory card (512 KB, in 1 KB chunks with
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
  game adds the aspect ratio (#115: the wide culling and the second pass run guest code for a
  wide picture) and the variables `SFASSAULT_WIDE_CULL`, `SFASSAULT_FPS`, `SFASSAULT_FPS_AT`
  and `SFASSAULT_FPS_MULT`. The fork adds `GCN_CPU_SCALE`, `GCN_VI_RATE` and `GCN_FONT_DIR`.
  The checks run in the handshake, and their digest goes with every state hash. A change during
  a match (a new aspect ratio from the F1 menu) stops the match with a message.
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

- **Pausing.** The F1 menu pauses only the local guest. The other instance then waits and
  prints `waiting for the other player` every 2 s. After 20 s without packets it stops. The
  network thread keeps sending while a guest is paused, so a pause alone does not trigger this.
- **Scripted input lands within one frame.** The frontend applies `GCN_INPUT` by the submitted
  frame on the main thread, so a press can land one frame late. The press is then sent like any
  other input, so both sides still see the same frame. Only the script's timing against the
  menus moves.
- **No free camera.** Controls > On foot > Camera = Free (#117) gives its turns to the game as
  poses made from this PC's stick and mouse. Netplay exchanges pads only, so the free camera stays
  off on both sides during a session (`src/free_aim.cpp`). Risk 6 in "Risks for later phases"
  says what online play needs to support it. A replay of a session's input log made with Camera = Free does not match the session.
- **No window during the handshake.** The host waits for the joiner before it opens its window.
  Phase 4 adds a menu.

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
- **Refusal.** A joiner at 16:9 against a host at 4:3 gets exit code 5 and `the host refused: a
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
