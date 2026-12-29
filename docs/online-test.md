# Online versus: guide for testers

This guide is for the **online test version** (`online-test-<n>`, #276). It is separate from the normal
versions. It is an early test: a match can stop or go wrong.

**How to host, join and play is in [online.md](online.md).** This page has only what is different.

## Get the test version

You and your friend need **the same test version**, for example `online-test-1`. Each of you also needs
your own disc image of Star Fox Assault (GameCube, USA). Do not send yours to anybody.

1. Open the [releases page](https://github.com/bossman-CT/sfassault-recomp/releases).
2. Open the release whose name has `online-test`. Download its file `sfassault-recomp-online-test-<n>.zip`.
   Do not take "Source code": it is not complete.
3. Extract the ZIP to a **new folder**. Do not extract it over your normal version.
4. Double-click **Play.bat**. It says that this is an online test version.
5. Select your disc image. Play.bat then builds the game, as for a normal version.
6. Open the menu (F1). The page **Online > Play with a friend** shows your version. Compare it with your
   friend's.

To use your unlocked stages and characters, copy the folder `saves` of your normal version into the new
folder before you start the game. Copy it, do not move it.

## Updates

- A normal version never offers you a test version.
- A test version never becomes a normal version. Play.bat only says when a newer normal version exists.
- When a newer test version exists, Play.bat asks if it must install it. Install it when your friend does
  so too. If you press Enter, your version stays.
- When the test is over, delete the folder of the test version. Copy its `saves` folder first if you
  played missions in it.

## Report the result

Report each match, a good one too: [online.md](online.md#tell-us-how-it-goes) says how. Write "Online test" in the
title. Both players send their own. Add the stage, and how the controls felt.
**Never post a join code or an invite.**
