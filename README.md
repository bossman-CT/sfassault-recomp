# sfassault-recomp

A native PC port of **Star Fox Assault** (GameCube, 2005), made by statically recompiling
the game's PowerPC code to C with [gcn-recomp](https://github.com/ethannicholas/gcn-recomp).

> [!IMPORTANT]
> **This repository contains no game code or data.** You need your own copy of the game.
> The build reads your disc image and produces the recompiled code on your machine; none
> of it is ever committed or distributed. This is an independent fan project, not
> affiliated with or endorsed by Nintendo or Namco; see [Legal](#legal).

## Quick start (Windows)

You cannot share the built game, because it contains the game's recompiled code. So each
player builds it on their own PC from their own disc. `Play.bat` does all of the work. You
do not install anything by hand.

1. **Download the ZIP.** Get the latest `sfassault-recomp-<version>.zip` from
   [Releases](https://github.com/bossman-CT/sfassault-recomp/releases). Extract it to a
   folder, for example `C:\Games`. The new `sfassault-recomp` folder is the project folder.
   The ZIP contains only source code and scripts. It contains no game code or data.

2. **Dump your disc.** Dump **your own** *Star Fox Assault* disc (USA, `GF7E01`) to an
   `.iso` file ([how](#getting-your-game-files)).

3. **Double-click `Play.bat`** in the project folder. If Windows shows a security warning,
   select **Run** (or **More info**, then **Run anyway**). The first time, `Play.bat`:
   - asks for your disc image, then checks it: revision 0, SHA-1
     `065341b8575adea00fd0a75e389f135d32840423`;
   - downloads the build tools (about 245 MB) into `tools\toolchain\`: LLVM-MinGW, CMake,
     Ninja and Python, at pinned versions with SHA-256 checks. It installs nothing,
     changes no settings and needs no administrator rights;
   - builds the game, then starts it.

   The first time took 2 minutes on an 8-core Ryzen 7 9800X3D with a fast connection.
   Expect more time on a slower PC. The project folder then uses about 1.7 GB. After that,
   `Play.bat` starts the game in a few seconds.

4. **Keep the disc image where it is.** The game reads it each time it starts. To select a
   different disc image, run `.\tools\play.ps1 -ChangeDisc` in PowerShell.

Everything stays in this folder: to remove the game, delete the folder.

**F1** or **Esc** (or a controller's Back/View button) opens the menu: graphics, controls,
and quitting. **F11** toggles fullscreen.

**Update:** extract the new ZIP into the same folder and replace the files. Your saves,
settings and tools stay. Then run `Play.bat`. It rebuilds only what changed.

**From Git, for developers:** clone with
`git clone --recursive https://github.com/bossman-CT/sfassault-recomp.git`. Then run
`Play.bat`, or install the tools yourself and run `build.bat` ([Building](#building)).

**Start the game without `Play.bat`:** start `build\sfassault.exe` with the project folder
as the working folder:

```powershell
cd C:\Games\sfassault-recomp
.\build\sfassault.exe
```

If you double-click `sfassault.exe` in `build\`, the game keeps its saves and settings in
`build\`. A Steam shortcut (below) or a Windows shortcut with **Start in** set to the
project folder prevents this.

**Where things live**, all in the project folder: your memory card (the game's saves) in
`saves\memcard_a.raw`, what you change in the menu in `settings.txt`, your controls in
`controls.txt` if you make one ([Controls](#controls)), a recording of every run's
input in `saves\inputs\`, and your own IPL dump in `saves\IPL.bin` if you have one
([System font](#system-font)).

**Add it to Steam:** in Steam, **Games > Add a Non-Steam Game to My Library > Browse**,
pick `build\sfassault.exe`, and add it. Then right-click it, **Properties**, and set
**Start In** to the project folder (for example `"C:\Games\sfassault-recomp\"`, quotes
included). Steam fills in the `build` folder, where the game wouldn't find its saves and
settings.

## Status

**Playable start to finish on Windows.** The whole game has been played through on this port,
from the first mission to the credits. There's no packaged release yet: you build it yourself
from your own disc (below). See [docs/status.md](docs/status.md) for the roadmap and known
problems, and the [issues](../../issues) for what's being worked on.

**Works today:**
- Native Windows build, no emulator
- 60 or 120 fps, every frame a real game update (no interpolation)
- Widescreen, with the HUD and reticle placed for it
- Any internal resolution (`--scale=N`, fractions such as `2.25` too), or the window's own
  (`--scale=window`, so a 1440p or 4K screen is drawn natively), and fullscreen (F11 or Alt+Enter)
- Draw distance from Original up to 8x (2x by default), so distant fleets and scenery no longer
  pop in late. The game's timing stays exactly the console's at every value.
- An in-game options menu. Every enhancement keeps an exact Original setting.
- The console's own system font, from your own IPL dump ([System font](#system-font))
- Keyboard and up to four game controllers through SDL, one per port, with remapping, a
  PlayStation-style face-button layout and gyro aiming ([Controls](#controls))

**Known problems:** in widescreen, some objects at the far left and right edges are missing
(#94); two modules (`m7`, `m009`) aren't built yet (#22); system-font text has almost no space
between words (#25).

**Being worked on:** the widescreen edges (#94), a launcher so you don't need to build from
source (#34), unlocked frame rates (#12), and input-latency measurements (#66).

## Planned features

The aim is a port as feature-rich as Ship of Harkinian, with everything adjustable from
an in-game menu:

- Native Windows, Linux and macOS builds, with no emulator
- Any internal resolution, widescreen, and high or unlocked frame rates
- Upscaling (FSR, then DLSS where possible)
- Modern controls: remapping, keyboard and mouse, mouse and gyro aiming
- Quality-of-life options, cheats, cosmetics and a save editor
- HD texture packs and mods
- Speedrun and developer tools
- PAL and Japanese versions after the USA version

## Supported versions

| Region | Disc ID | Status |
|---|---|---|
| USA | `GF7E01` | In progress |
| Europe | `GF7P01` | Planned |
| Japan | `GF7J01` | Planned |

## Getting your game files

1. Dump **your own** disc with a Wii or a GameCube running homebrew, using
   [CleanRip](https://wiki.dolphin-emu.org/index.php?title=Ripping_Games). Don't
   download images: that's piracy, and those dumps are often modified.
2. If your dump is `.rvz`, `.gcz` or `.wia`, convert it to `.iso` in Dolphin
   (right-click the game, **Convert File...**, format **ISO**).
3. `Play.bat` asks for the file. With `build.bat`, put it in [`rom/`](rom/README.md), for
   example `rom/game.iso`.

## Building

Playing on Windows? The [Quick start](#quick-start-windows)'s `Play.bat` does all of
this. The details, for other platforms and for development:

Requirements: CMake 3.20+, Ninja, Python 3, Git, and clang with C++20 support. SDL2 is
built automatically on Windows the first time. On Windows, use
[LLVM-MinGW](https://github.com/mstorsjo/llvm-mingw), which brings its own Windows
libraries (plain LLVM also needs Visual Studio's Build Tools):

```powershell
winget install Kitware.CMake Ninja-build.Ninja MartinStorsjo.LLVM-MinGW.UCRT Python.Python.3.13
```

Known to build with CMake 4.4.4, Ninja 1.13.2, LLVM-MinGW 20261020 (clang 23.1.4, UCRT)
and Python 3.13.15. `Play.bat` downloads these versions (`tools/play.ps1`).

```sh
git clone --recursive https://github.com/bossman-CT/sfassault-recomp.git
cd sfassault-recomp
```

Then, on Windows:

```powershell
.\build.ps1
```

On Linux (new, and not yet tested with a disc on a real Linux PC: please report how it
goes in [#98](https://github.com/bossman-CT/sfassault-recomp/issues/98)):

```sh
./play.sh      # check the disc, build, then start the game
./build.sh     # only check and build (tools/build.sh --help lists the options)
```

The Linux scripts use your system's packages and download nothing. If a package is
missing, they print the command that installs it, for example on Ubuntu or Debian:

```sh
sudo apt install cmake ninja-build clang pkg-config libsdl2-dev libgl-dev python3
```

On Fedora, `sudo dnf install cmake ninja-build clang pkgconf-pkg-config SDL2-devel
mesa-libGL-devel python3`. On Arch, `sudo pacman -S --needed cmake ninja clang pkgconf
sdl2 mesa python`. Add `--gcc` to build with gcc in place of clang. On a Steam Deck, see
[Steam Deck](#steam-deck) below. macOS is not supported yet.

`./launch.sh` starts the built game from any folder: it makes the project folder the
working folder, where the game keeps `saves/` and `settings.txt`. Add `launch.sh`, not
`build/sfassault`, to Steam or to a desktop shortcut.

### Steam Deck

SteamOS keeps its system folders read-only, so the build runs in a
[distrobox](https://distrobox.it/) container with Ubuntu 24.04. SteamOS 3.5 and later
include distrobox. The container is only for the build: Ubuntu 24.04 is older than SteamOS,
so the game it builds also runs on SteamOS itself, in Game Mode.

1. Switch to Desktop Mode and open **Konsole**.
2. Make the build container. This is necessary one time only, and it takes a few minutes:

   ```sh
   distrobox create --yes --name sfa-build --image docker.io/library/ubuntu:24.04
   distrobox enter sfa-build -- sudo apt-get update
   distrobox enter sfa-build -- sudo apt-get install -y cmake ninja-build clang pkg-config libsdl2-dev libgl-dev python3 git binutils
   ```

3. Get the source into your home folder:

   ```sh
   cd ~
   distrobox enter sfa-build -- git clone --recursive https://github.com/bossman-CT/sfassault-recomp.git
   ```

4. Copy your disc image into `~/sfassault-recomp/rom/`, for example with the Dolphin
   file manager, or in Konsole. Use the path of your own file:

   ```sh
   cp "/run/media/deck/YOUR-SD-CARD/Star Fox Assault (USA).iso" ~/sfassault-recomp/rom/
   ```

5. Build. The first build takes a while:

   ```sh
   distrobox enter sfa-build -- ~/sfassault-recomp/play.sh --no-launch
   ```

   At the end, the build checks whether SteamOS has every library the game needs. If it
   does not, `launch.sh` starts the game in the container. You do not have to do anything.

6. Add the game to Steam: in Steam, **Games > Add a Non-Steam Game to My Library...**,
   **Browse...**, set the file type to **All Files**, and select
   `/home/deck/sfassault-recomp/launch.sh`. Do not select a Proton version for it.
7. Switch to Game Mode and start it from your library. The Deck's controls work as a
   controller. The View button (left of the screen) opens the menu.

To update, get the new source and do step 5 again:

```sh
distrobox enter sfa-build -- git -C ~/sfassault-recomp pull --recurse-submodules
```

The game is `build/sfassault.exe` (`build/sfassault` on Linux). It finds the disc image
it was built from, so it needs no arguments. `--scale=N` sets the internal resolution
multiplier (`2.25` works too), `--scale=window` draws at the window's resolution and follows
it, `--aspect=16:9` turns on widescreen, and `--fullscreen` starts in fullscreen. The menu's
Graphics page has the same settings.
While playing, **F11** or **Alt+Enter**
toggles fullscreen and **Esc** quits.

## Controls

The keyboard and the first controller play on port 1. Each controller you connect after it
gets the next port, up to four, and keeps its port until it's unplugged. The game prints
which controller went where when it starts.

To change the controls, copy [`controls.example.txt`](controls.example.txt) to
`controls.txt` next to where you run the game and uncomment what you want. Everything is
per port, or for one kind of controller:

- **Face buttons:** `layout = modern` makes the bottom button confirm and the right one go
  back (Cross = A, Circle = B). The default, `positional`, keeps the GameCube's arrangement.
- **Remapping:** any GameCube control from any button, key or joystick: `A = gamepad circle`.
- **Gyro aiming** on a DS4, DualSense or Switch Pro controller: `gyro = stick`, with
  sensitivity, dead zone, smoothing, invert and an optional hold-to-aim button.
- **A second player on the keyboard:** `[port 2]` with `connected = always` and some keys.

`sfassault.exe --list-controls` shows each controller's name and what each button is
called. With DS4Windows running, the game can see your DS4 twice (the DS4 and the Xbox pad
DS4Windows makes), on two ports. Close DS4Windows, or have it hide the DS4. With DS4Windows
closed, the game reads the DS4 directly, gyro included.

## System font

Most of the game's menu and dialogue text uses a font that the GameCube keeps in its IPL
(BIOS) ROM. This project cannot include that font, so it uses a free substitute (Droid
Sans), which looks narrower. To use the real font:

1. Dump the IPL from your own GameCube.
2. Copy the dump to `saves\IPL.bin` in the project folder.
3. Start the game. **Graphics > Text** in the menu (F1) shows which font is in use.

The game uses the dump only if it is a known good dump. If not, it uses the substitute
and the menu says why. To use the substitute with a dump present, set **System font** to
**Substitute**. Never share your dump or the font in it.

## Testing and feedback

Tried it? Tell us how it went:

- **Bugs:** in the game, press F1 and choose **Help > Report a problem**. **Open on GitHub**
  opens the bug report form in your browser with your build, system and settings filled in.
  Without a GitHub account, use **Copy system info** and paste it where you ask. You can also
  open an [issue](../../issues/new/choose) yourself.
- **Questions, ideas and impressions:** post in [Discussions](../../discussions).

**If the game closes by itself**, it says why in `saves/crash.txt` (one line per crash, with
the time) and, when started from Steam or a shortcut, in `saves/last-run.log`, the whole
message log of the last run (`last-run.prev.log` is the run before). Paste the end of the log
into your bug report.

**Never attach game files to an issue.** That includes recordings and routes
(`saves/inputs/`, `saves/routes/`), the memory card (`memcard_a.raw`) and frame dumps: they
hold game data, such as the save icon and images of the game. Screenshots and short clips
are fine. The bug report form asks when in your run the bug happened instead.

## Contributing

Pull requests are welcome. Read [CONTRIBUTING.md](CONTRIBUTING.md) first: the most
important rule is that **no game data, disc images, extracted files or generated code**
can ever go into an issue or pull request.

Issues labeled [`good first issue`](../../issues?q=is%3Aissue+is%3Aopen+label%3A%22good+first+issue%22)
are a good place to start, and [Where help is wanted](CONTRIBUTING.md#where-help-is-wanted)
lists the bigger pieces we'd most like help with.

## Credits

- [gcn-recomp](https://github.com/ethannicholas/gcn-recomp) by Ethan Nicholas: the
  recompiler and GameCube runtime this port is built on (MIT)
- [decomp-toolkit](https://github.com/encounter/decomp-toolkit) and
  [dtk-template](https://github.com/encounter/dtk-template) by encounter, for analyzing
  the executable
- [gabefletch/StarFoxAssault](https://github.com/gabefletch/StarFoxAssault): the
  `main.dol` symbols and splits in `analysis/` (CC0)
- [xSNAIRZx/star-fox-assault-recomp](https://github.com/xSNAIRZx/star-fox-assault-recomp):
  the relocatable-module symbols in `analysis/rels/` (MIT, see
  [analysis/rels/LICENSE](analysis/rels/LICENSE))

## Legal

This is an independent fan project. It is **not affiliated with, endorsed by or sponsored
by Nintendo, Namco or Bandai Namco**.

- **You need your own, legally obtained copy of the game**, dumped from a disc you own.
  This project doesn't provide the game, and doesn't link to anywhere that does.
- **This repository contains no game data:** no code, assets, disc images or extracted
  files, only original code and documentation, with addresses and names that describe the
  executable. The game's code is recompiled on your machine, from your disc.
- **Don't share your build.** `build/` holds the game's recompiled code, and `saves/` holds
  your memory card and recordings, so neither may be uploaded or passed on. The project
  publishes no builds of the game.
- *Star Fox* and *Star Fox Assault* are trademarks of Nintendo. They're used here only to
  name the game this project ports. All other trademarks belong to their owners.

The project's own code is under the [MIT license](LICENSE), which grants no rights in the
game itself.
