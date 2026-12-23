# Online versus: guide for testers

Online versus is not in a normal release yet. This guide is for the **online test version** (#276).
You play with one friend whom you invite. There is no server and no matchmaking. This is an early test:
a match can stop or go wrong.

## Get the test version

You and your friend need **the same test version**, for example `online-test-1`. Each of you also needs
your own disc image of Star Fox Assault (GameCube, USA). Do not send yours to anybody.

1. Open the [releases page](https://github.com/bossman-CT/sfassault-recomp/releases).
2. Open the release whose name has `online-test`. Download its file `sfassault-recomp-online-test-<n>.zip`.
   Do not take "Source code": it is not complete.
3. Extract the ZIP to a **new folder**. Do not extract it over your normal version. Then your normal
   version stays as it is.
4. Double-click **Play.bat**. It says that this is an online test version.
5. Select your disc image. Play.bat then gets the build tools and builds the game, as for a normal
   version. The first build takes a while.
6. Open the menu (F1). The page **Online > Play with a friend** shows your version. Compare it with your
   friend's.

To use your unlocked stages and characters, copy the folder `saves` of your normal version into the new
folder before you start the game. Copy it, do not move it.

### Updates

- A normal version never offers you a test version.
- A test version never becomes a normal version. Play.bat only says when a newer normal version exists.
- When a newer test version exists, Play.bat asks if it must install it. Install it when your friend does
  so too. If you press Enter, your version stays.
- When the test is over, delete the folder of the test version. Copy its `saves` folder first if you
  played missions in it.

## Before you start

- Use a cable, not Wi-Fi, if you can.
- **The code contains your internet address.** Invite only a person you trust with it. Send the code in a
  private message. Do not post it, and do not show it in a stream.
- **Your saves stay on your PC.** A match uses a new, empty memory card on each PC. Your friend's game gets
  only the list of what the host has unlocked in versus: stages, characters, rules, weapons and the
  Wolfen. It gets no save and no name. The match does not change your own card.

## Host a match

1. Start the game. Save if you play already.
2. Open the menu (F1). Select **Online > Play with a friend**.
3. Press **Host a match**. The game starts again.
4. If Windows asks about the firewall, allow the program.
5. Read **Your connection**. If a line is red, do what it says.
6. Press **Copy invite**. Send it to your friend in a private message.
7. Wait. The match starts when your friend joins.

## Join a match

1. Get the test version that the invite names ("Get the test version", above). Start it with your own disc image.
2. Open the menu (F1). Select **Online > Play with a friend**.
3. Copy the invite. Press **Paste**, then **Join**. The game starts again.
4. If Windows asks about the firewall, allow the program.

## Play

- The host is player 1. The joiner is player 2. Each of you uses the first controller of your own PC.
- The game asks **Create Star Fox: Assault game file?** at the start of each match, because the card is
  new. The host selects **Yes**. The game throws this card away after the match.
- Both of you play as **Guest**. Both of you get the stages and characters that the **host** has unlocked. If
  your friend has more unlocked, let your friend host.
- The host selects **VS. Mode** and the rules. Each of you selects your own character.
- Each of you sees only your own view. Game > Versus > **Online screen** brings the split screen back.
- F1 pauses the game for both. Only the player who paused it can go on.
- The host's settings count for both where they change the game, for example the frame rate.

## Play again

1. One of you opens **Online > Play with a friend** and presses **Leave the match**.
2. The other one sees the end screen. Press **Host the next match**.
3. Copy the new invite and send it. Each match has a new code.

## If it does not work

| What you see | What to do |
|---|---|
| Your router did not open the port | Turn on UPnP in the router, forward the port by hand, or let your friend host |
| Your router has no public address of its own | Let your friend host. If both of you see this, you cannot play directly |
| The joiner gets no answer from the host | Check the firewall on the host's PC. Check that the host still waits. Then change roles |
| The code is not the one this host gives now | Ask for the current code. Each match has a new one |
| The versions or the discs differ | Compare the version on the Online page. Get the test version that the invite names |
| There is no **Online** in the menu | This is a normal version. Get the test version |
| The game feels slow to react | Look at the ping on the Online page. Use a cable, and stop downloads |

## Report the result

Please report good matches too. After the match:

1. Press **Copy a report** on the end screen, or play offline and open **Help > Report a problem**.
2. Open the [bug report form](https://github.com/bossman-CT/sfassault-recomp/issues/new?template=bug_report.yml).
   Paste the report into it. Write "Online test" in the title. Both players send their own.
3. Add this: how far apart you are (same city, same country, another continent), the stage, and how the
   controls felt.

The report has the name of your test version, your system, your settings, the ping, the lost packets, the frame rate and how the match
ended. It has no internet address, no code and no game data. **Never attach files from `saves/` or
`build/`.** They hold game data.
