# Online versus: play with a friend

Online versus is a **beta**. You play with one friend, over a direct connection between your two PCs.
There is no server, no matchmaking and no player list. A match can stop or go wrong.

**Is there no Online menu?** Then your version does not have online play. The release notes say which versions
have it. The [guide for testers](online-test.md) is about the separate test version.

## What you need

- Two players, each with their own PC and their own disc image of Star Fox Assault (GameCube, USA). Do not
  send yours to anybody.
- **The same version on both PCs.** The page **Online > Play with a friend** shows yours. If the versions
  differ, the player with the older one starts Play.bat and installs the update.
- The host's router must let the friend in. Most home routers do it when the game asks (UPnP or NAT-PMP).
- Use a cable, not Wi-Fi, if you can.

## Your address and your saves

- **The code contains the host's internet address.** Send it only to a person you trust with it, in a
  private message. Do not post it, and do not show it in a stream.
- **The host's PC also sees the joiner's internet address.** A direct connection needs both. Join only a person
  you trust with yours.
- **Your saves stay on your PC.** A match uses a new, empty memory card on each PC. Your friend's game gets
  only the list of what the host has unlocked in versus. It gets no save and no name.

## Host a match

1. Start the game. Save if you play already, because the game starts again to go online.
2. Open the menu (F1). Select **Online > Play with a friend**.
3. Press **Host a match**. The game starts again.
4. If Windows asks about the firewall, allow the program ("The firewall question", below).
5. Read **Your connection**. If a line is red, do what it says.
6. Press **Copy invite**. Send it to your friend in a private message.
7. Wait. The match starts when your friend joins.

## Join a match

1. Compare your version with the version in the invite.
2. Open the menu (F1). Select **Online > Play with a friend**.
3. Copy the invite. Press **Paste**, then **Join**. The game starts again.
4. If Windows asks about the firewall, allow the program.

## The firewall question

The first time, Windows can ask if this program may use the network. Allow it for the kind of network that you
are on. At home, that is mostly **Private**. Windows Settings > Network & internet shows which one it is.
Without it, your friend's packets do not arrive at the host.

If you pressed Cancel, or if the question went away before you answered, Windows blocks the game and does not
ask again. Then open Windows Security > Firewall & network protection > **Allow an app through
firewall**, and allow `sfassault.exe` there. Do not turn the firewall off.

## The port

The host's game uses **UDP port 7000**. It asks the router to send this port to your PC, and it closes the port
again at the end. If the router does not do it, **Your connection** has a red line. Do one of these:

- Turn on UPnP in the router's settings, and host again.
- Forward UDP port 7000 to your PC in the router's settings. The screen shows your PC's address.
  Remove the rule when you do not play online any more.
- Let your friend host. The joiner needs no open port.

## Play

- The host is player 1. The joiner is player 2. Each of you uses the first controller of your own PC.
- The game asks **Create Star Fox: Assault game file?** at the start, because the card is new. The host
  selects **Yes**. The game throws this card away at the end.
- Both of you play as **Guest**, with the stages and characters that the **host** has unlocked.
- The host selects **VS. Mode** and the rules. Each of you selects your own character.
- Each of you sees only your own view. Game > Versus > **Online screen** brings the split screen back.
- F1 pauses the game for both. Only the player who paused it can go on.
- The host's settings count for both where they change the game, for example the frame rate.
- Each of you keeps your own controls: the preset, the buttons, the mouse and the gyro.
- **The free camera on foot is off online**, for both players. The camera is the game's own.

## Another match

**You do not need a new code.** Stay in the game after the results. In the game's own end menu, select **Retry** for
the same match again, or **Select Stage** for another stage.

You need a new code only when one of you left, or when the connection was lost:

1. The host presses **Host the next match** on the end screen, or **Host a match** on the Online page.
2. The host copies the new invite and sends it.

## If it does not work

| What you see | What to do |
|---|---|
| Your router did not open the port | See "The port", above |
| Your router has no public address of its own | Let your friend host. If both of you see this, you cannot play directly |
| The joiner gets no answer from the host | Check the firewall on the host's PC. Check that the host still waits. Then change roles |
| The code is not the one this host gives now | Ask for the current code |
| The versions or the discs differ | Install the same version on both PCs. Each of you needs the USA disc |
| The game feels slow to react | Look at the ping on the Online page. Use a cable, and stop downloads |

## Tell us how it goes

Please report good matches too. We tested online play mostly between two games on one PC, so your
report helps.

1. Press **Copy a report** on the end screen, or play offline and open **Help > Report a problem**.
2. Open the [bug report form](https://github.com/bossman-CT/sfassault-recomp/issues/new?template=bug_report.yml).
   Paste the report into it, and write "Online" in the title.
3. Fill in **Online match**: how far apart you are, cable or Wi-Fi, and the host's router.

The report has your version, your system, your settings and the numbers of the match. It has no internet
address, no code and no game data. **Never post a join code or an invite.** Never attach files from `saves/`
or `build/`: they hold game data.
