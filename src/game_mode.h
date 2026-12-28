// What each player is controlling right now: on foot, an Arwing, a Landmaster, or nothing
// (the title and menus, the pause screen, loading). Read from
// guest memory, so it is what the game itself is doing; see docs/dev/onfoot-controls.md for
// where it comes from.
//
// Any thread may ask; the answer is read afresh each time and is only a snapshot. It is
// meant for the input filter (controls.cpp), whose result the input log records, so a
// replay does not depend on when it was read.
#pragma once

namespace game_mode {

// OnWing: riding on the wing of an Arwing somebody else flies (the plasma cannon gunner), where
// the pilot aims as on foot.
enum class Mode { None, OnFoot, Arwing, Landmaster, OnWing };

// Player 0 to 3: the game's channel 1 to 4 in versus, player 0 in the story.
Mode of_player(int player);
const char* name(Mode m);

// The player that a local controller port plays, for the functions here: the port's own number,
// except online, where the joiner's port plays player 2 and the other ports play nobody (-1, for
// which every function here says None or Unknown). Whatever works on a local pad asks this
// first: without it the joiner's controls followed what the host's player was doing.
int player_of_port(int port);

// The controller setting the player's profile picked (Options > User Settings), which says
// which stick aims on foot. Unknown with no player.
enum class Controls { Unknown, SingleStick, DualStick, RButtonRun };
Controls controls_of(int player);
const char* name(Controls c);

// Whether the aiming stick up looks down for the player now, on foot, on a wing or in the
// Landmaster: the profile's Invert Y Axis for the pilot or the Landmaster at YES, the game's
// default. The port's flips (controls.cpp) are not in it.
bool up_looks_down(int player);

// Whether the game offers the player a vehicle to get into now: the pilot is on foot and near
// enough to one that the game shows its "Press Z / Ride" prompt (issue #162).
bool vehicle_in_reach(int player);

// Whether the player's pilot looks through its weapon's scope now (the game's X turns it on and
// off). Unknown when the player is not on foot (issue #178).
enum class Scope { Unknown, Off, On };
Scope scope_of(int player);

// Whether a mission or a versus match is on screen and running: the game is not paused and at
// least one player has a pilot. The HUD is drawn then (issue #223); the title, the menus, the
// briefing, the pause screen and loading are not.
bool hud_shown();

// The front end's screen, while it takes input: the title ("Press Start") or the main menu
// after it (Single Mode, VS Mode, Options, Bonus Game). Other for anything else, the menus
// behind the main menu and the moments a screen comes or goes included.
enum class FrontEnd { Other, Title, MainMenu };
FrontEnd front_end();

}  // namespace game_mode
