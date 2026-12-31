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

**Update:** `Play.bat` checks GitHub for a newer release each time you start it. If there
is one, it shows the version and the first lines of the release notes, then asks
`Install v0.1.x now? [Y/n]`. It does nothing without a yes. After a yes, it downloads the
release ZIP, checks its SHA-256, installs it in the same folder, rebuilds the game and
starts it. The rebuild reuses `build\` and the tools, so it takes about a minute.
- Your saves, `settings.txt`, `controls.txt`, the disc path (`rom\`), the downloaded tools
  and `build\` do not change.
- A file that the old release had and the new one does not have is deleted. Your own files
  are not.
- The install keeps a backup of every file that it replaces until the build passes. If the
  build fails, the old version comes back, builds again and starts.
- No internet, a wrong checksum or a failed download: the update stops with a message, and
  the old version starts.
- The check sends one plain request to the GitHub API, like a browser does. It sends no
  settings, no system information and no game data.
- `Play.bat -Update` installs a newer release without the question.
  `Play.bat -NoUpdateCheck` skips the check once. To turn the check off, make a file
  `launcher.txt` in the project folder with this line: `check_updates = false`.
- **In the game:** when a newer release exists, a note at the bottom left says so once.
  **F1 > Help > Update** shows the version, the first lines of the release notes and an
  **Update now** button. The button asks first: "The game closes, updates and restarts.
  Continue?" After a yes, the game closes and starts `Play.bat -Update`. This also works
  when Steam starts the game. The game makes the same single request at startup. Turn it
  off in **F1 > Game > Menu > Check for a newer release at startup**.
  `check_updates = false` in `launcher.txt` turns it off too.
- A folder from Git (`git clone`) never updates itself. `Play.bat` only says that a newer
  release exists. Use `git pull` there.
- Releases before v0.1.3 do not have the update check. Update once by hand: extract the new
  ZIP into the same folder and replace the files. Your saves, settings and tools stay.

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

**Continue a save from Dolphin or a console:** in the game, press F1 and open
**Game > Save data**. Click **Browse...**, choose the save, and click **Import**. The game
restarts with the save on its memory card. You can choose:

- a `.gci` file, for example from Dolphin's GCI folder
  (`Documents\Dolphin Emulator\GC\USA\Card A\`) or from its Memory Card Manager,
- a GCI folder (type its path in the field),
- a whole Dolphin memory card, for example `Documents\Dolphin Emulator\GC\MemoryCardA.USA.raw`,
- a `.gcs` or `.sav` file.

The import copies only Star Fox Assault's save and leaves out other games' saves. Before it
writes, it makes a backup of your card in `saves\backups\` (see below). If your
card has a Star Fox Assault save already, the game asks before it replaces it. To import from
the command line, close the game first, then run this in the project folder:

```powershell
.\build\sfassault.exe "--import-save=C:\Path\To\01-GF7E-starfox.dat.gci"
```

If your card has a save already, add `--force` to replace it. **Export** on the same page, or
`--export-save=<folder>` on the command line, writes your save as a `.gci` file
(`saves\export\` from the menu), which Dolphin's Memory Card Manager can import.

**Back up and restore your memory card:** in the game, press F1 and open
**Game > Save data**.

- **Back up now** copies your whole card to `saves\backups\`.
- The game also backs the card up when it starts, and before an import, a restore or an unlock
  from the Cheats menu. It keeps the newest 10 of these (change the number with
  **Automatic backups to keep**). It never deletes a backup that you made with **Back up now**.
- The list shows the date, why the backup was made, and what is on the card: the players'
  names, the versus stages and rules unlocked, and how many times the game saved.
- **Restore** puts a backup on your card and restarts the game. Progress you did not save is
  lost, so restore from the title screen if you can. Your card is backed up first, so you can
  undo a restore with another one. **Delete** removes a backup.

With the game closed, the same work is on the command line (run these in the project folder):
`--backup-save`, `--list-backups`, `--restore-save=<file name from the list>` and
`--delete-backup=<file name>`.

**Add it to Steam:** in Steam, **Games > Add a Non-Steam Game to My Library > Browse**,
pick `build\sfassault.exe`, and add it. Then right-click it, **Properties**, and set
**Start In** to the project folder (for example `"C:\Games\sfassault-recomp\"`, quotes
included). Steam fills in the `build` folder, where the game wouldn't find its saves and
settings.

## Status

**Playable start to finish on Windows.** The whole game has been played through on this port,
from the first mission to the credits. The [releases](../../releases) contain no game: `Play.bat`
builds it on your PC from your own disc ([Quick start](#quick-start-windows)). See
[docs/status.md](docs/status.md) for the roadmap and known problems, and the
[issues](../../issues) for what's being worked on.

**Works today:**
- Native Windows build, no emulator
- 60 or 120 fps, every frame a real game update (no interpolation). When your PC cannot hold 120,
  Graphics > Display > Go to 60 if too slow (off by default) goes to 60 for that match or mission.
  4-player matches run at 60 by default (Graphics > Display > 4-player matches)
- Widescreen, with the HUD and reticle placed for it
- Any internal resolution (`--scale=N`, fractions such as `2.25` too), or the window's own
  (`--scale=window`, so a 1440p or 4K screen is drawn natively), and fullscreen (F11 or Alt+Enter)
- Draw distance from Original up to 8x (2x by default), so distant fleets and scenery no longer
  pop in late. The game's timing stays exactly the console's at every value. Adaptive draw
  distance (on by default) draws less far while the PC cannot keep up, never less than Original.
- An in-game options menu. Every enhancement keeps an exact Original setting.
- The console's own system font, from your own IPL dump ([System font](#system-font))
- Keyboard and up to four game controllers through SDL, one per port, with remapping, a
  PlayStation-style face-button layout and gyro aiming ([Controls](#controls))
- Mouse aiming on foot, in the Arwing and in the Landmaster, and button prompts that match your
  controller ([Controls](#controls))
- Optional sparring bots for versus on foot, off by default: add and remove CPU players on
  Select Player with R and L, or set a number in Game > Versus
  ([versus-bots.md](docs/dev/versus-bots.md))
- **Online versus (beta):** play with one friend over a direct connection. One of you hosts and sends
  a code. There is no server. Both of you need the same version and your own disc. The code contains
  the host's internet address, so send it only to a person you trust ([Online versus](docs/online.md))
- Play the on-foot story missions (2, 3, 4, 6, 7 and 9) as Falco, Slippy, Krystal, Peppy or Wolf,
  off by default: Game > Story ([story-character.md](docs/dev/story-character.md))
- Texture packs in Dolphin's format ([Texture packs](docs/texture-packs.md)) and mods that replace
  files, pictures or text of the game ([Mods](docs/mods.md)), all off until you turn them on
- A save manager with backups, and import and export of Dolphin and console saves
- Cheats and unlocks, a performance overlay, a speedrun timer and a HUD scale, all off by default

**Known problems:** at a high draw distance, some buildings on Corneria can still go away for a moment
in a busy scene, most of all in versus (#195); the last mission's Queen cutscenes can be slow at a high internal
resolution (#198); with the Droid Sans substitute font, system-font text has almost no space
between words (#25).

**Being worked on:** less display lag at 120 fps (#253), more kinds of mods (#224), a Linux and
Steam Deck build (#98), and other frame rates (#12).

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

On Linux or macOS:

```sh
./build.sh
```

The game is `build/sfassault.exe` (`build/sfassault` elsewhere). It finds the disc image
it was built from, so it needs no arguments. `--scale=N` sets the internal resolution
multiplier (`2.25` works too), `--scale=window` draws at the window's resolution and follows
it, `--aspect=16:9` turns on widescreen, and `--fullscreen` starts in fullscreen. The menu's
Graphics page has the same settings.
The game can use texture packs in Dolphin's format ([Texture packs](docs/texture-packs.md)),
and mods that replace files, pictures or text of the game ([Mods](docs/mods.md)). A tool for people who make
mods changes the game's 3D models ([Models](docs/models.md)).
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
  **Gyro** in **Controls > Arwing**, **Controls > Landmaster > Aiming** and **Controls > On foot**
  turns it on or off for each of the three.
- **Mouse aiming** (player 1), off until you turn it on, for each of the three: **Controls > On foot >
  Mouse**, **Controls > Landmaster > Aiming** and **Controls > Arwing**, each with a speed. Left button
  shoots. Right button toggles the scope on foot, boosts in the Landmaster and drops a bomb in the
  Arwing. The wheel switches weapons on foot. It works with every Controller Setting of the game. With
  Single Stick or R Button Run, the game plays on foot and in the Landmaster as with Dual Stick while
  the mouse is on. Your profile does not change.
- **Invert up and down** for the stick and the gyro in **Controls > Aiming**, for each of the three. On
  foot and in the Landmaster the mouse has its own switch beside Mouse aiming: forward looks up until you
  turn it. In the Arwing the mouse goes with the stick. The free camera on foot has its own inverts.
- **Keyboard and mouse:** press **Controls > Presets > Keyboard and mouse**. It sets the usual keys of PC
  games for player 1, and turns Mouse aiming on for all three modes. Change each key after that in
  **Controls > Remap**. **The port's own keys** on the same page puts the first keys back.

  | Key | On foot | Landmaster | Arwing |
  |---|---|---|---|
  | W, A, S, D | Walk | Drive | Fly |
  | Mouse | Aim | Aim | Fly |
  | Left button | Shoot | Shoot | Shoot |
  | Right button | Scope on and off | Boost | Bomb |
  | Space | Jump | Hover | Boost |
  | Ctrl | Roll | Roll | Barrel roll |
  | Shift | Scope on and off | Boost | Land |
  | Q | Shoot | Shoot | Brake |
  | E | Switch weapons (also the wheel) | Boost | Shoot |
  | C | Barrier | Boost | Bomb |
  | F | Get in | Get out | Get out |
  | Up, Down | | | Loop, turn back |

  In the menus, W, A, S and D move, **E** confirms and **C** goes back. **Enter** is Start (pause).
- **A second player on the keyboard:** `[port 2]` with `connected = always` and some keys.

**Modern or Original on foot and in the Landmaster.** A new player starts with the Modern
controls: no `settings.txt` and no memory card in `saves\` yet. Modern is:

- **Controls > On foot**: Aiming Modern, Camera Free and Aim Free (the right stick turns the
  camera, and shots go to the screen centre).
- **Controls > On foot > Buttons** and **Controls > Landmaster > Buttons**: Layout Modern (the
  tables below).
- **Controls > Aiming**: up looks up when you aim on foot and in the Landmaster.

The first time you are on foot or in the Landmaster, a hint at the bottom right says so, once.
Modern needs the game's **Dual Stick** controller setting (Options > User Settings > your
player > Controller Setting). A new player's profile and Guest start on it. With another
setting, the game's own controls stay, and the hint tells you where to change it.

To go back to the GameCube controls: F1, then **Controls > Presets > Original**. **Controls >
Presets > Modern** sets Modern again. Each setting also stays on its own page. **Original**
also lets Guest and new profiles start on the game's own Single Stick. A player who already has
a `settings.txt` or a memory card keeps the controls they have, and the controller setting of
every profile on the card: the new defaults are for new players only, and a recording replays
with the settings it was recorded with.

**On foot** (the menu, F1: **Controls > On foot > Buttons**): **Layout = Modern** gives the
controller a current shooter's buttons while you are on foot. Original keeps the game's
buttons.

| Action | Modern (Xbox / PlayStation) | Original (positional layout) |
|---|---|---|
| Shoot | RT / R2 | RT / R2 |
| Aim (scope while held) | LT / L2 | none |
| Change weapon | Y / Triangle, RB / R1 | A / Cross |
| Jump | A / Cross | Y / Triangle |
| Roll (with the stick), reset view | B / Circle | LT / L2 |
| Enter a vehicle | X / Square | RB / R1 |
| Barrier | LB / L1 | X / Square |
| Scope on and off | none | B / Circle |

**In the Landmaster** (**Controls > Landmaster > Buttons**), Layout = Modern puts the same ideas
on the same buttons:

| Action | Modern (Xbox / PlayStation) | Original (positional layout) |
|---|---|---|
| Shoot | RT / R2 | RT / R2 |
| Boost | LT / L2 | A / Cross, B / Circle, X / Square |
| Hover | A / Cross | Y / Triangle |
| Roll (with the stick to a side), fix alignment | B / Circle | LT / L2 |
| Get out | X / Square | RB / R1 |

Below each layout, each action has its own choice, so you can move one action to another
button. Both work with the game's **Dual Stick** controller setting (Options > User Settings >
your player > Controller Setting). The pause screen and the menus keep their buttons, and the
keyboard keeps its keys.

**In the Arwing** (**Controls > Arwing > Buttons**), **Layout = Two bank buttons** puts each side of
a bank on its own trigger. You can bank to one side while you steer to the other. Original is the
default, also for new players. It works with every controller setting.

| Action | Two bank buttons (Xbox / PlayStation) | Original (positional layout) |
|---|---|---|
| Bank left; roll left | LT / L2 | none |
| Bank right; roll right | RT / R2 | none |
| Bank and roll to the side of the stick | none | LT / L2 |
| Brake | LB / L1 | RT / R2 |
| Shoot, bomb, boost, land, get out | as in Original | A, X, Y, B, RB |

Press a trigger a part of the way to bank. Press it all the way, or twice quickly, to roll. Each
action can also move to another button.

**Controls > Arwing > Tighter bank turns** (off by default) makes a bank to the side of the turn
turn the ship faster in open flight, and the brake no longer slows that turn. Online, the host's
setting counts for both players.

**Button prompts** (**Controls > Button prompts**): the game paints the GameCube's buttons into
its pictures ("Press Z", "B Back", "A OK"). **Match my controller** draws the button or key that
you play with in their place: Xbox or PlayStation names on a controller, key names on the
keyboard, as they are mapped now. The pictures follow the device you used last. **Original**
keeps the game's pictures. A new player starts with Match my controller; a player who has played
before keeps Original. The game's Controller Setting screens always show the GameCube controller.

With Original button prompts, the game's prompt over a vehicle always says "Press Z". With a
Modern layout, or with the vehicle action moved, the port also shows the real button at the
bottom right while you can get in ("X: get in", or "Square: get in" on a PlayStation
controller), and for a few seconds after you get into the Landmaster ("X: get out"). With the
Original layout nothing shows.

**Landmaster aim speed** (**Controls > Landmaster > Aiming**): **Horizontal aim speed** and
**Vertical aim speed**, from 0.25 to 2 times the game's speed, 1 (the original) by default. The
turret's up and down aim now moves at the original speed at every frame rate; before, it moved
four times as fast at 120 fps.

`sfassault.exe --list-controls` shows each controller's name and what each button is
called. With DS4Windows running, the game can see your DS4 twice (the DS4 and the Xbox pad
DS4Windows makes), on two ports. Close DS4Windows, or have it hide the DS4. With DS4Windows
closed, the game reads the DS4 directly, gyro included.

## System font

Most of the game's menu and dialogue text uses a font that the GameCube keeps in its IPL
(BIOS) ROM. This project cannot include that font, so it uses a free substitute: Rounded,
made from M PLUS Rounded 1c, which is close to the console's font. To use the real font:

1. Dump the IPL from your own GameCube.
2. Copy the dump to `saves\IPL.bin` in the project folder.
3. Start the game. **Graphics > Text** in the menu (F1) shows which font is in use.

The game uses the dump only if it is a known good dump. If not, it uses the Rounded
substitute and the menu says why. **System font** has three choices:

- **Console** (default): your dump, else the Rounded substitute.
- **Rounded substitute**: always the Rounded font.
- **Droid Sans substitute**: the older substitute (Droid Sans), which looks narrower.

Never share your dump or the font in it. The substitute fonts are free fonts made with
Dolphin's gc-font-tool; their licences are in `gcn-recomp\fonts\`.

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
- The substitute system fonts, made with [Dolphin](https://github.com/dolphin-emu/dolphin)'s
  gc-font-tool: Rounded, from M PLUS Rounded 1c by The Rounded M+ Project Authors (SIL Open
  Font License 1.1, Dolphin PR 14929), and Droid Sans by Google (Apache 2.0). Their licences
  are in `gcn-recomp/fonts/`.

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
- **Don't share a mod or a texture pack that is made from the game's files or its text.** It is for your own use
  only. This project has no mods, hosts none and links to none ([Share a mod](docs/mods.md#share-a-mod)).
- *Star Fox* and *Star Fox Assault* are trademarks of Nintendo. They're used here only to
  name the game this project ports. All other trademarks belong to their owners.

The project's own code is under the [MIT license](LICENSE), which grants no rights in the
game itself.
