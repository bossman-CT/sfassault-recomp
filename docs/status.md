# Status and roadmap

**Current state: the whole game is playable on Windows, start to finish.** A full playthrough
reached the credits on 2026-12-04, with the final-mission crash fixed (#89). The Windows build
compiles 7,690 recompiled functions from `main.dol` and all 23 modules. Widescreen, 60 or 120 fps (real game updates, no interpolation), any internal
resolution, a draw-distance slider, an in-game menu (F1), controllers 1-4 with remapping and
gyro, and a build-from-your-own-disc script are in. A release ZIP with `Play.bat` gets the
build tools itself (#34). Widescreen edge culling (#94) and 120 fps in the game's 30 fps
scenes (#12) are in. Local versus runs at 2, 3 and 4 players, in split screen at 4:3 and
16:9 (#116). Next: Linux and macOS, and the versus checks still open (#122, #123).

## Reference disc

| | |
|---|---|
| Disc ID | `GF7E01` (USA), revision 0 |
| Disc SHA-1 | `065341b8575adea00fd0a75e389f135d32840423` (1,459,978,240 bytes) |
| `main.dol` SHA-1 | `ae7201e7acd5a29acc807d7668a856392fd37ff9` |
| Code modules | 23 `.rel` files, linked at run time with `OSLink` |
| Symbol maps on the disc | None: 962 files, the only text file a 68-byte sound `.ini` |
| Redump | Matches disc 1857: size, CRC-32 07166d23, MD5 and SHA-1 |

Each milestone has a matching GitHub milestone, and each item has an issue. Pick an
issue, say you're working on it, and open a pull request when you're done (see
[CONTRIBUTING.md](../CONTRIBUTING.md)).

## Milestone 0: Analysis

Everything the recompiler needs to know about the game's executable.

- [x] Record the reference disc: `GF7E01`, its revision and the SHA-1 of a clean dump
- [x] Extract `main.dol` and record its SHA-1 in `CMakeLists.txt`
- [x] Generate `analysis/config.yml` and `analysis/symbols.txt` with decomp-toolkit
- [x] Symbols for the 23 relocatable modules, and `OSLink`/`OSUnlink` named for the recompiler
- [x] Identify the SDK functions for `recomp/hle.txt` and `recomp/special_calls.txt`
- [x] Find the scheduler's idle loop for `recomp/idle.txt`
- [x] Check whether the disc ships any symbol or map files that would name functions
- [x] Confirm the game's native frame rate, per mode: menus and flight 60, on foot,
      cutscenes, the open-area missions' Arwing and versus on foot 30 (`docs/dev/frame-rate.md`, #7)

## Milestone 1: Boots

- [x] Configure and build on Windows with clang (LLVM-MinGW)
- [x] Reach the Nintendo and Namco logos
- [x] Reach the title screen
- [x] Reach the main menu
- [x] Create a save on the emulated memory card
- [x] Load that save after a restart
- [x] Audio plays: music and sound effects
- [x] Keyboard input works through SDL
- [x] Controller input works through SDL (DS4 via DS4Windows)

## Milestone 2: First mission

- [x] Mission 1's briefing and mission load and play
- [x] Finish mission 1, start to end, including cutscenes (played through the boss into mission 2 on the #42 fix)
- [x] No crashes or hangs over a full run (a full playthrough on 2026-12-04, after the fix for #89)
- [ ] Compare against Dolphin and record any visual differences

## Milestone 3: Full game

- [x] Every story mission completable (full playthrough, 2026-12-04)
- [ ] Versus multiplayer, including 4-player split screen. Matches at 2, 3 and 4 players run,
      on foot and in Arwings, at 4:3 and 16:9 and at 60 and 120 fps, with the HUD and the
      pause menu right (#116, scripted input for ports 2-4). 16:9 now widens each player's
      view. Still to check: a match to its end, team battles, the Landmaster, the other
      rules, and real controllers on ports 2-4 (#122)
- [ ] Unlockables work: medals, versus content and bonus extras. A card with story progress
      shows its medals and badges, the Story, Mission and Survival modes, 12 versus stages
      (a fresh card has 6), 3 rules and 4 characters, and keeps Xevious locked without the
      silver badges (#116). Still to check: earning a medal or an unlock in play (#123)
- [ ] Builds and runs on Linux and macOS
- [x] Build from your own disc with one script: `build.bat` checks the tools and the disc,
      then builds (#34)
- [x] A release ZIP whose launcher fetches the tools itself, so players install nothing by
      hand (#34)
- [x] `Play.bat` offers to install a newer release, after a yes (#110)
- [x] The game shows "Update available" and Help > Update > Update now, which asks first;
      this also covers Steam, which starts the game without `Play.bat` (#129)

## Milestone 4: Enhancement menu and core options

The goal is a port as feature-rich as Ship of Harkinian: everything below is a toggle
in an in-game menu, off by default where it changes the original experience. The menu
comes first because every later feature plugs into it. A menu framework that isn't
specific to this game should go upstream to gcn-recomp so other ports can use it.

- [x] In-game menu (Dear ImGui), opened with F1, Esc, a controller's Back or L + R + Start,
      with settings saved to `settings.txt` (see `docs/dev/menu.md`)
- [ ] Graphics: internal resolution, anti-aliasing, VSync, fullscreen and window modes
      (internal resolution, fractional or matched to the window, and fullscreen are in the
      menu)
- [x] Widescreen: projection, HUD placement and culling (`--aspect=16:9`, or Graphics >
      Aspect ratio in the menu; see `docs/dev/widescreen.md`)
- [ ] High and unlocked frame rates (#12): 120 fps is in, with real game updates (Graphics >
      Display > Frame rate). The game's 30 fps scenes run at 120 too, at four game updates
      a frame (#12). Unlocked and other refresh rates are still to do.
- [x] Down to 60 when the PC cannot hold 120, off by default, and a hint that names the
      cause of slow motion (#312, `docs/dev/frame-rate.md`, "When the PC is too slow")
- [x] 4-player matches at 60 at most by default, with a setting for 120 (#322,
      `docs/dev/frame-rate.md`, "4-player matches run at 60")
- [x] HUD scale: Graphics > HUD > HUD scale, 0.75x to 1.5x, Original by default (#223,
      `docs/dev/hud-scale.md`)
- [x] Draw distance: Original, then 2x to 8x, with the game's timing unchanged (#76,
      `docs/dev/draw-distance.md`), and an Adaptive draw distance option that draws less far
      while the PC cannot keep up (#142)
- [x] Faster recompiled game code: about 20% less CPU time on the game's thread in the Corneria
      city at 8x, bit-exact (#221, `docs/dev/second-pass.md`, "The recompiled code itself")
- [x] System font: the console's own font, from the player's own IPL dump in `saves\IPL.bin`,
      with the substitute font as the fallback (#106, Graphics > Text > System font)
- [x] A closer substitute system font, made from M PLUS Rounded 1c (Dolphin PR 14929), as the
      fallback; the Droid Sans substitute stays selectable (#135)
- [ ] Upscaling: FSR first (vendor-neutral), DLSS after it if motion vectors are feasible. FSR 1 is in (#13 phase 1)
- [x] Controls: per-controller remapping, keyboard and mouse, mouse and gyro aiming, rumble:
      remapping of each player's controller, keyboard and mouse buttons in the menu, with
      PlayStation names (#40, Controls > Remap); controllers moved between players 1-4 (Controls >
      Players); rumble strength; gyro on a stick; mouse and gyro aiming on foot, in the Arwing and
      in the Landmaster, with gyro and invert Y per mode (#118,
      [onfoot-controls.md](dev/onfoot-controls.md)); the mouse aims on foot and in the Landmaster with
      every controller setting, and forward looks up; a Keyboard and mouse preset with WASD (#297)
- [ ] Controls: a versus round with four real controllers
- [x] Audio: separate music, effects and voice volume (Audio > Volume), the console's AX
      compressor, and an optional Even out loudness (#172; see `docs/dev/audio.md`)
- [x] Audio quality: a clean 32-to-48 kHz step, the DSP's own voice filters, and an optional
      Enhanced resampling (Audio > Quality; see `docs/dev/audio.md`)

## Milestone 5: Enhancements, cheats and mods

- [x] Quality of life: skip logos and intros, skippable cutscenes, faster menus (Game > Quality of life; see `docs/dev/quality-of-life.md`)
- [ ] Gameplay options: difficulty tweaks, invert-axis choices per vehicle
- [x] On foot: free camera (the right stick orbits the camera) and free aim (shots go to the
      screen centre), off by default, with Dual Stick; mouse and keyboard too (#117,
      [free-aim.md](dev/free-aim.md))
- [x] On foot and in the Landmaster: a Modern button layout (triggers shoot and aim or boost,
      Y / Triangle changes weapons on foot) and a button choice for each action, off by default,
      with Dual Stick (#141, [onfoot-controls.md](dev/onfoot-controls.md))
- [x] In the Arwing: a layout with bank left and bank right on the two triggers and the brake on
      LB / L1, and a button choice for each action, off by default (#294,
      [onfoot-controls.md](dev/onfoot-controls.md))
- [x] In the Arwing: tighter bank turns in open flight, off by default (#294,
      [onfoot-controls.md](dev/onfoot-controls.md))
- [x] With a Modern layout or a moved vehicle action, a hint names the real button to get into
      and out of a vehicle (#162, [onfoot-controls.md](dev/onfoot-controls.md))
- [x] The game's own button prompts show the player's buttons: Xbox, PlayStation or keyboard,
      with the current mapping (#210, Controls > Button prompts,
      [button-prompts.md](dev/button-prompts.md)); Match my controller for new players, Original
      for the rest
- [x] Modern controls on foot and in the Landmaster for new players, with a one-time hint, and
      Controls > Presets to set Modern or Original together (#173,
      [onfoot-controls.md](dev/onfoot-controls.md))
- [x] New players' profile and Guest start on the game's Dual Stick controller setting, which
      Modern needs (#209, [onfoot-controls.md](dev/onfoot-controls.md))
- [x] The Landmaster's aim: the turret's pitch at the original speed at 120 fps, and a
      horizontal and a vertical aim speed, 1 by default (#163, [frame-rate.md](dev/frame-rate.md))
- [ ] Versus bots (#50). Step 1 is done: optional sparring bots on foot, 0 to 3, Easy to Hard
      (Game > Versus; #153, [versus-bots.md](dev/versus-bots.md)). Step 2 is done: the bots
      find their way round the stage on a map made with the game's collision rays, and pick
      up and use weapons (#155). Step 3 is done: R and L on Select Player add and remove CPU
      players, with a "CPU" tag on their panels (#159). Against bots only, player 1's view
      fills the screen (Game > Versus > CPU screens; #188). Step 4 is done: an Expert skill,
      a harder Hard, shots only at an opponent in sight, rolls when hit or locked on, lead,
      a charged shot, the target and the items by value (#184). The bots press START
      themselves on the result screen between rounds (#212). Step 5 is done: Hard and Expert
      attack more: they close in, keep after an opponent, shoot on their way and shoot at
      vehicles (#274). Step 6 is done: the bots get into a free Arwing or Landmaster near
      them and fight with it (#275). Still to do: netplay, teams, scope weapons and the CPU's
      character
- [x] Cheats: infinite health, ammo, bombs, boost and lives (Cheats > Gameplay, #227), and
      unlock everything: missions, medals, bonus extras and versus content (Cheats > Unlocks,
      #203 and #227)
- [ ] Another character in the on-foot story missions (#260). Falco, Slippy, Krystal, Peppy and Wolf in
      missions 2, 3, 4, 6, 7 and 9, off by default: Game > Story
      ([story-character.md](dev/story-character.md)). Still to do: a person plays them to their ends
- [ ] Cosmetics: Arwing, Landmaster and character color editors
- [ ] Save editor in the menu
- [x] Save manager: back up the memory card, restore and delete backups, with a summary of each,
      automatic backups at the game's start and before an import, a restore or an unlock, and
      the newest 10 kept: Game > Save data (#225)
- [x] Import a save from Dolphin or a console (.gci, .gcs, .sav, a GCI folder or a raw card of
      any size; only this game's saves) and export it to .gci: Game > Save data, or
      `--import-save=<file>` and `--export-save=<folder>` (#171)
- [x] Texture packs in Dolphin's format, PNG or DDS, from the `textures` folder: Graphics >
      Textures, Original by default ([texture-packs.md](texture-packs.md), #14). A pack from
      Dolphin itself is not tried yet
- [ ] Mod loader for audio and other asset replacements (#224). Whole files of the disc are done:
      the Mods menu, off by default ([mods.md](mods.md)). Textures in a mod are done too. Single
      entries of `.pac` and `.fpc` files are done too ([dev/mods.md](dev/mods.md)). Text is
      done for the talk box, cutscenes, briefings, films, menus and results ([dev/text.md](dev/text.md)). The
      text in `main.dol` is open: the loading screen and the messages about the memory card
- [x] Speedrun tools: in-game timer and mission splits: Interface > Overlays > Speedrun timer,
      with splits in `saves/splits/` and the timing rule in [overlays.md](dev/overlays.md) (#228)
- [x] A tool for new 3D models: a model from your own disc to glTF and back, as a mod
      ([models.md](models.md), #261). The project has no models. The places of the joints are open
- [ ] Developer tools: FPS and frame-time overlay, object viewer, free camera. The overlay is
      done: Interface > Overlays > Performance overlay, with FPS and Full views
      ([overlays.md](dev/overlays.md), #228). The object viewer and the free camera are not.
- [ ] Online versus, delay-based lockstep (#36). Phase 1 found that two instances fed the same
      inputs stay identical, at any internal resolution and aspect ratio
      ([netplay.md](dev/netplay.md)). Retested on all 12 stages for a public test version, with
      one desync found and fixed (#276). Phase 2 is done: two instances on one PC play versus
      matches in lockstep over localhost, with no desync, also under simulated packet loss and
      lag (`--netplay-host`, `--netplay-join`, `tools\netplay.ps1`). Phase 3 is built: two PCs
      play by a join code that holds a secret (no server), with a build ID
      from the source, a disc digest that matches .iso and .ciso, router port mapping (UPnP,
      NAT-PMP), a delay from the measured ping, a shared pause, shared catch-up jumps that keep
      120 fps in real time, and checks on every packet. A match uses a new card on each PC with the
      host's versus unlocks, and no card is sent. The faults of a security review are fixed. A real router (UPnP) opened and closed the port, and a join
      through the public address worked. It waits for a real test between two homes
      ([guide for testers](online-test.md), and what to prove in [netplay.md](dev/netplay.md)). Phase 4, a menu to host and join with
      one code, is built. The test version `online-test-1` is public (#276). Normal versions
      have it as a beta: one line in `CMakeLists.txt` turns it on or off (#304)

## Milestone 6: Other versions

- [ ] PAL (`GF7P01`)
- [ ] Japan (`GF7J01`)

## Known problems

- System-font text has almost no space between words with the Droid Sans substitute (#25). The
  console's font, from an IPL dump (#106), is not tested yet.
- Replays of a recording that plays on from a route aren't exact (#52).
