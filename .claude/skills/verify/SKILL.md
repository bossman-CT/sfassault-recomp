---
name: verify
description: Check a change to the Star Fox Assault port with a build, exact replays and pictures. Use before you call a change to src, recomp, tools, CMake files or the gcn-recomp pin done, before you open or merge a pull request, before a release, and when a check fails. A change to docs only needs just the game data check.
---

# Verify a change

Run the commands in PowerShell from the root of your worktree.

## 1. Always

```powershell
powershell -ExecutionPolicy Bypass -File .claude\skills\verify\run.ps1 quick
```

It runs the game data check, builds, and replays the three default routes with 0 differences allowed. It takes about
3 minutes after a small change, and about 4 in a new worktree. A new worktree gets the routes from the main checkout.

- A route result other than `SAME` is a FAIL. Look at the pictures in `build\regress\<route>-changes`.
- Is the change of the picture intended? Say so in the pull request, with the frames. Update the baseline only after the
  merge.
- `BASELINE` compared nothing, so it is not a pass.
- The game data check does not see files that git ignores, because they cannot go into a commit by mistake.

## 2. The tests near your change

| You changed | Also run |
|---|---|
| Texture packs, the texture cache, mods, the recompiler | `run.ps1 units` |
| Texture packs or texture upload | `tools/test_texture_pack.py` in `gcn-recomp` makes a pack. Run it on NVIDIA **and** on AMD (part 4) |
| Mods | `python tools\test_mods.py` |
| 3D models | `python tools\model_files.py check` |
| Controls | `tools\test-dual-stick.ps1`, `tools\test_vehicle_mouse.py`, `tools\test_mouse_aim.py`, `tools\test_keyboard_mouse.py` and `tools\test_arwing_bank.py` (their headers have the commands). Then `python tools\netplay_matrix.py 60-corneria 120-titania` |
| Anything that the game's logic reads: patches, frame rate, threads, memory | `tools\determinism.ps1 -Route fortuna`, then `python tools\netplay_matrix.py 60-corneria 120-titania` |
| CPU players | A match with bots ([versus-bots.md](../../../docs/dev/versus-bots.md), `SFASSAULT_BOT_STATS`). Use 3 matches or more, because one match says little |
| Online play | `python tools\netplay_matrix.py 120-corneria loss-120 far-60`, and the network safety tests (below) |
| Speed or draw distance | Paced runs of both builds, one after the other, in a quiet window (part 6) |
| `Play.bat`, the ZIP or a release | `tools\test_release.ps1`, with `-Part new` and `-Part update`. For a release with online play on, also the full `python tools\netplay_matrix.py --amd-dll <main checkout>\build\amd-gl-267-tools\amdgl.dll` on the release commit |

[testing.md](../../../docs/dev/testing.md) explains the replays and their limits.

**The network safety tests.** They need a build with online play: `cmake -B build -DGCN_NETPLAY_ONLINE=ON`, then
`ninja -C build`. `tools\build.ps1` and `run.ps1 quick` set the value back to the default of `CMakeLists.txt`. All of the
tests stay on 127.0.0.1 with a fake router. `test_release.ps1` runs them itself when the ZIP has online play on.

```powershell
.\build\sfassault.exe --netplay-code-test
.\build\sfassault.exe --netplay-squat-test
.\build\sfassault.exe --netplay-fuzz=1000000
.\build\sfassault.exe --netplay-portmap-fuzz=300000
python gcn-recomp\tools\fake_router.py build\sfassault.exe
python gcn-recomp\tools\netplay_menu_test.py build\sfassault.exe build\netplay\menu
```

Each exits with 0 when it passes. **The online matrix** (`tools\netplay_matrix.py`) plays matches between two hidden games
and needs no online build. Without names it plays 32 matches, 3 at a time (6 heavy processes), so run it alone.

## 3. Look at it

For a visible change, take pictures and open them. Do not trust a test alone.

```powershell
powershell -ExecutionPolicy Bypass -File .claude\skills\verify\run.ps1 shot -Route katina -From 3000
powershell -ExecutionPolicy Bypass -File .claude\skills\verify\run.ps1 shot -From 6000 -To 6300 -Every 30 -Scale 4
```

- For motion or pop-in, look at a strip of frames, not one frame.
- Make the same pictures with the old build, and compare them: `python tools\frame_diff.py <old> <new> <out>`.
- Compare the result with [DESIGN.md](../../../docs/DESIGN.md).

## 4. Try to break it

Think of the cases near your change, and try them:

- 60 and 120 fps, 4:3 and 16:9, scale 1 and 4, Original and the highest draw distance
- on foot, in the Arwing and in the Landmaster
- a new player with no settings, and an old settings file and memory card
- 1 and 4 players in versus
- the other graphics driver: `run.ps1 shot -Amd`

**The AMD test.** One OpenGL driver can hide a fault of another one: black texture packs on AMD passed every test on
NVIDIA (#267). `-Amd` loads `build\amd-gl-267-tools\amdgl.dll` of the main checkout. It is a local tool that gives one run
to the AMD chip of this PC, with no change to Windows. It is not in the repository. Without it, write "not tested on AMD".

## 5. Say what you ran

Write in the pull request: each check with PASS or FAIL, the numbers before and after, and what you did not check. Do
not write that something works when you did not run it. A replay is not live play: say when no person played it.

Pictures, recordings and memory cards hold game data. Never commit them or attach them.

## 6. Rules on this PC

- Never show a game window, and never play sound: `--hidden` and `SDL_AUDIODRIVER=dummy`. `run.ps1` does this.
- Never build in the main checkout while its game runs. The user plays from it.
- Stop only the processes that you started, by their ID.
- Wait while 4 or more heavy processes (`sfassault`, `ninja`) run. `run.ps1` does this.
- `build\quiet-window.txt` in the main checkout means that a session measures speed. Start no build and no run then.
  To measure, make the file with your name and the time, wait until no other game or build runs, and delete it within 60
  minutes. A file older than 75 minutes does not count.
- Delete frame dumps when you are done. They are large.
