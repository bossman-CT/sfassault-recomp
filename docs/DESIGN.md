# Design rules

These are the project owner's decisions. Follow them when an issue leaves room. Only the owner
changes them. If a task needs something else, ask in the pull request.

How to check a change against them: [testing.md](dev/testing.md) and the
[verify skill](../.claude/skills/verify/SKILL.md).

## The goal

- The port is clearly better than the original game. A faithful copy is the base, not the end.
- [Dusklight](https://github.com/TwilitRealm/dusklight), a port of another GameCube game, sets the
  quality bar.
- The order of work is: single player, then versus with CPU players, then online versus.
- Pop-in, draw distance and frame rate in the heavy levels come first. Corneria is the hardest one.

## Original stays

- **Options, not overrides.** A feature that changes how the game looks or plays is an option.
- **Original** is always one of the choices, and it is exact: the same as on the console.
- Above Original there are better choices, up to "load everything" for a strong PC. The player decides.
- A new feature is off by default. The owner decides when a default changes.
- The help text of an option says what it does and what it costs.

## Frames and input

- 60 and 120 fps are real updates of the game. No interpolated, generated or repeated frames.
- Input lag stays low. A change to the frame rate or the renderer needs a check of it.
- The game has the same speed at 60 and at 120.

## Versus with CPU players

- CPU players must be a challenge. The default skill is Hard.
- They attack the person first, move while they shoot, and use a vehicle that is near.
- They play with the game's own buttons and rules. They get no power that a person does not have.
- With one person and only CPU players, that person gets the full screen.

## Online versus

- It is a beta in normal releases, and the game and the guides say so. It does nothing on the network until
  the player hosts or joins. Test versions have their own name, `online-test-<n>`.
- Players connect directly, by address or short code. The project runs no server and no relay, and
  asks no outside service for an address.

## No game data, and no legal risk

- The project shares code only. Each player uses their own disc and builds the game on their own PC.
- When a choice has a legal side, take the safest one.
- A mod, a text, a model or a texture pack that is made from the game's files is for the player's
  own use. The guides say so. The project ships none, links to none and recommends none.
- A mod changes nothing until the player turns it on.

## Player text

- Use short sentences and plain words. Say what happens, not how the code does it.
- Say what was not tested. Known problems go in the release notes.

## What the owner decides

- Player defaults, and what Original does.
- Releases, and each public text.
- Questions about game data or the law.
