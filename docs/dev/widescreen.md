# Widescreen

`--aspect=16:9` shows the game at 16:9 (issue #11). It is off by default. Any wider aspect works
the same way, for example `--aspect=21:9`. Setting `GCN_ASPECT=16:9` in the environment does the same.

```powershell
.\build\sfassault.exe --aspect=16:9 --scale=3
```

The widening itself is generic and lives in gcn-recomp (its `docs/graphics.md`, "Widescreen"). It
narrows every draw's x after the viewport and stretches the frame when it is shown, which keeps
the EFB, its copies and the game's own screen-space maths as they were. This file records what
is specific to this game.

## What is shown wide

| Screen | Shown | Why |
|---|---|---|
| Logos, title screen, menus, the save prompt | 4:3 | 2D only, no 3D scene across the frame |
| Movies (the opening, mission intros) | 4:3 | drawn as 2D pictures |
| Mission briefing | 16:9 | the briefing's 3D window spans the frame. The window's frame and borders span it too, and are stretched with it, and the characters fill the wide window (see below) |
| Missions, including the pause menu over them | 16:9 | |
| Versus matches, split screen at 2, 3 and 4 players | 16:9 | each player's view is widened on its own (below) |

A game that switches between a 2D screen and a 3D one switches between 4:3 and 16:9 with it.
When that change falls on lit frames, the window shows black and the new picture fades in
(see "Changes of aspect around the briefing" below).

## Mission briefing

The briefing (`m5.rel`) draws its characters and the screens behind them through a window:
every scene draw has its viewport and its scissor at x 16 to 624 of 640. The window's frame,
its backdrop and the boxes under it are 2D draws across the frame, so they are left as drawn
and stretched with the wider picture. The scissor did not span the EFB's width, so gcn-recomp
moved it with the narrowed scene, to x 92 to 548 of the EFB. Stretched out, that is the 4:3
window's place inside the wide one, and a character that moved past it was cut there by an
edge nobody could see: Slippy's waving hand, Fox's hand as he points (issue #137).

`src/widescreen.cpp` turns on gcn-recomp's scene scissor setting
(`gx::render_set_wide_scene_scissor(0.9f)`): a scene draw whose scissor spans 90% of the frame
or more keeps it as drawn. So the scissor stays on the window's inner edges, under the
stretched frame, and the characters show across the whole wide window. In the frames
checked, nothing else cut them. Missions draw their scene with a scissor
across the whole EFB, which never moved, so they are drawn as before. At 4:3 nothing is
narrowed, so the setting does nothing. `GCN_WIDE_SCENE_SCISSOR=2` turns it off, to compare.

Checked: the recording of the mission 2 briefing, dumped every 3 s at 16:9 and 4:3 before and
after. The 4:3 frames are the same, byte for byte. At 16:9 the frames with a hand past the old
edge show it whole, and the rest are the same, byte for byte.

### Changes of aspect around the briefing (issue #167)

Module 9 (`m5.rel`) runs the first loading screen ("searching for targets"), the briefing and
the second loading screen ("Now loading"). The loading screens are 2D only, so they are 4:3.
The briefing is 16:9. The loading screens are about 400 small 2D tiles and single letters, so
showing them wide would tear them at the anchor split or stretch them. They stay 4:3.

The aspect changed on lit frames in two places, and the picture jumped in width on screen:

- the first loading screen turns into the briefing's frame with no black frame between them,
  and the frame changed to 16:9 when the briefing's 3D window came in;
- at the briefing's end its 3D window goes away while its 2D frame closes, and the frame
  changed to 4:3 there.

The other changes fall on black frames: the results screen to the first loading screen, and
the second loading screen to the mission.

`src/widescreen.cpp` turns on gcn-recomp's aspect fade (`gx::render_set_aspect_fade(0.2f)`).
At a change of the shown aspect, gcn-recomp reads back a small probe of the frame before and
of the new frame. When both are lit, the new frame is shown black and the picture fades in
over 0.2 s of game time. A change next to a black frame shows as before. Only the window's
picture changes: the game, its timing and the frame dumps do not. At 4:3 no frame is wide, so
nothing fades. `GCN_ASPECT_FADE=0` turns it off, to compare, and stderr logs each change as
`[aspect] frame <n>`.

The briefing runs at 30 frames a second, so the fade is six frames. In the user's recording
(16:9, frame rate 120) the log shows these changes from the results screen to the mission:

| Frame | To | Frames before and after | Fade |
|---|---|---|---|
| 120023 | 4:3 | black, black | no |
| 123484 | 16:9 | lit, lit | yes |
| 124785 | 4:3 | lit, lit | yes |
| 125313 | 16:9 | black, black | no |

The fortuna route shows the same at the mission 1 briefing (frames 2751 and 3943), and a
change from a lit frame to a black one at frame 16449, with no fade. The katina route has one
change, on black frames.

A rule that kept a 2D frame wide while it showed the last wide frame's backdrop was tried
first. It moved the change at the briefing's end about 30 frames later, to the next lit
frame, so it did not remove the jump. It was dropped.

## Split screen (versus)

In versus each player's view is a viewport from one side of the frame to its middle: the left
or right half at 2 players, a quarter at 3 and 4. gcn-recomp's scene test looks for a viewport
almost as wide as the frame, so it found no scene, and a split-screen match was shown 4:3 at
16:9, after a 16:9 flyover (#116). `src/widescreen.cpp` turns on gcn-recomp's split views
(`gx::render_set_wide_split_views`): each view keeps its place and shows a wider scene, and
the HUD in it moves with the view's centre (the view's background is a panel under it, see below).
The reticle and the player labels stay on the scene. The
culling hook (below) narrows every camera's projection by the same factor, so it widens each
view's culling too.

Before it draws a view's scene, the game fills the view with the background colour of the stage,
as a 2D draw through the view's viewport. It shows where the sky and the scenery leave a gap, for
example at the horizon on Zoness. gcn-recomp narrowed this fill with the rest of the view, so
the outer eighth of the view on each side stayed black there (#311). A 2D draw that fills a
view is now left as drawn, and fills the wider view.

This fill is also a panel for gcn-recomp. So the HUD pieces that lie wholly on it, such as the
gauges, stay centred with the view and do not move out to its sides. #311 did not change that.

The band of the "Next point wins" message goes from side to side of the view, but is only 24 pixels
tall. It is left as drawn as well, and its text stays centred (#318).

With player 1 against bots only, CPU screens Hide (#188, versus-bots.md, "CPU screens")
shows player 1's view alone, full screen. It is chosen before the widescreen plan, so the
frame then has one scene across it and is widened as a one-player frame. At 2 players that
view is twice as wide as the game's, so the culling factor is doubled.

In that full-screen view, each small HUD piece was sorted to a side on its own (#318). So the ammo
number moved away from its label, the marks moved off the radar, and the plate of the bomb
counter moved away from its icons. Now:

- **3 and 4 players:** the view has the shape of the frame. Its whole HUD stays centred, as in split
  screen. With a HUD scale other than Original, the HUD goes to the sides as before.
- **2 players:** the view is a half of the frame. The gauges and the radar stay at the sides. The
  banners stay whole in the middle, with their portrait and lights. The "Next point wins" band fills
  the width.

## HUD placement

`src/widescreen.cpp` sets the anchor split to 0.5 (`gx::render_set_wide_anchor`). A 2D draw
lying wholly in the outer half of one side of the 4:3 frame moves out with that side. Everything
else stays centred at its own proportions. In missions:

- the bomb and shield gauge (bottom left) and the hit counter (top right) go to the wide
  frame's corners;
- the comm box crosses the centre's half, so it stays centred, and the portrait inside it stays
  with it. In the cutscenes' wider comm box the portrait lies wholly in the left outer half,
  but it lies on the box, so it stays with it too (see the pause menu, next);
- the dialogue box of the in-engine cutscenes (missions 6 to 10) stays in one piece. The game
  draws it as a row of tiles, each a draw of its own, all at y 342 to 430: a left cap (x 24
  to 184), 8-pixel strips (184 to 520) and a right cap (520 to 616). No tile lies under the
  others, so none is a panel. The strips from x 480 and the right cap lie wholly in the right
  outer half, and the rule by position moved them out to the wide frame's right edge, with a
  gap after the rest of the box (issue #100). The textures of the strip and the right cap are
  on the list of centred textures (see the markers, below), so the whole box stays centred.
  The left cap is not on the list: it crosses the split, and the portrait lies on it. A listed
  draw is never a panel, so listing the left cap would move the portrait out;
- the talk box's portrait keeps its full width. The game draws the speaker's head into the
  EFB's top-left corner (x 0 to 69, y 0 to 65: a backing quad and the head model, through a
  viewport of that size), then copies that rect to a texture and clears it. The box shows
  the texture. In most frames a 160x160 copy comes first, so the portrait's draws are an
  off-screen pass of their own and were left as drawn. In some cutscene frames of missions
  1, 2 and 10 (the box of #100) the portrait comes right after the frame's first, full-frame
  draws, with no copy between, so gcn-recomp took its draws for HUD draws. They lie wholly
  in the left outer half, so they were anchored and narrowed to 3/4 of the rect, and the
  last quarter of the texture stayed black: a black bar about 11 pixels wide at the
  portrait's right edge, in an 853x448 frame (issue #164). gcn-recomp now leaves as drawn
  the draws just before a clearing copy of part of the frame that lie inside its rect, as
  it does an off-screen pass. The same rule leaves the 160x160 pass as drawn when it comes
  first; no frame checked showed a change from that;
- the pause menu stays whole. In mission 2, on foot, the game draws its panel at the left
  of the 4:3 frame (x 16 to 184), with the map to its right; in mission 1's Arwing stages
  it is in the middle, with no map. The panel crosses the split, so it stays centred. The
  timer's digits, the CONTINUE / QUIT highlight and four of the five medal flags lie wholly
  in the left outer half, though, and the rule by position moved them out to the wide
  frame's left edge, off the panel (issue #55). gcn-recomp keeps a draw lying on a centred
  2D panel drawn before it centred with the panel, so they stay in their boxes. A panel is
  a 2D shape lying wholly in the frame. In the space battle an untextured 2D draw (the
  orange lines, it seems) spans most of the frame but reaches past its left edge, so it is
  not one, and the gauge and the counter under it still move out;
- the markers the game places over a point of the scene stay on it: the aiming reticle (a circle
  and brackets), the lock-on brackets, the wingmen's name labels, the bonus popups. The game
  places them with its 4:3 projection and the scene moved by the same map. The rule by position
  alone would have anchored them as they crossed the split, though: the reticle jumped an
  eighth of the frame outward there, its circle and its brackets crossing at different
  frames and tearing apart for a few, and a label left its ship (issue #79).
  `src/widescreen.cpp` lists their textures (`render_set_wide_centred_textures`, by the content
  hashes the draw log's `t0=` shows), and their draws are never anchored. The list is the
  textures that were anchored on one side and not on the other during replays of a space-battle
  route and a long playthrough (about 170,000 frames, several missions), found by tallying each texture's class per draw; a marker added by a
  later mission that jumps is a texture to add (log with `GCN_DRAWLOG`);
- the reticle stays inside the 4:3 frame's width, so it does not reach the wide frame's
  edges: the game keeps it there itself (its centre stayed between about 24 and 616 of 640 across
  in 25,000 frames of the space battle), and what it aims at is what is under it, so showing it farther out would
  put it off its target. Aim feeds targeting, so this was not changed.

`GCN_WIDE_ANCHOR` overrides the split, for trying others (1 keeps everything centred).

The HUD scale setting (`docs/dev/hud-scale.md`) uses the same sort of the draws: it scales each HUD
draw about the edge of the side the rule above puts it on.

## Culling

The game culls each model's joints to its own 4:3 view (issue #94). `fn_80180D0C` builds the
view's four side planes (`0x802FA0F0`) from the projection `fn_80180218` or `fn_801803D0` has
just stored (`0x802FA230`). The model drawing (`fn_80162108`) tests every joint's bounding sphere
against them, and against the near and far planes, in `fn_801626CC`, `fn_80162F4C`,
`fn_80163878`, `fn_80164184`, `fn_80164B70`, `fn_80166950` and `fn_801672D8`. Nothing else
reads the planes. So at 16:9, scenery and objects that lie only in the strips widescreen adds
were never drawn: the Corneria cutscenes with Pepper and Peppy showed it most, with buildings
missing at the far left and right. Mission 1's space battle and the Fortuna base hardly show
it (most of their draws are not culled this way).

Widening the game's planes draws them, but the extra drawing costs guest CPU time. A 16:9 replay
of a long recording then parted from it (a clock jump at frame 278862), and widescreen is not
something a replay or a netplay peer may see. So `src/wide_cull.cpp` leaves the game's planes
and test as they are and uses the second pass (`docs/dev/second-pass.md`):

- the game's own pass runs as on the console. Where it culls a joint, the same test is done again
  on the host, with the left and right planes swapped for the wide frame's (worked out as the game
  works out its own, with the projection's x row narrowed by the factor gcn-recomp narrows a wide
  frame's x by, 3/4 at 16:9). A joint that only the 4:3 side planes cull marks its object;
- in the second pass the test's verdict is "drawn" for exactly those joints and "culled" for the
  rest, so nothing is drawn twice. An object draw distance marked as well is drawn whole, to the
  wide frame's edges.

### The view test before the joints (issue #149)

Before the joints, there is a test for the whole model. Most draw callbacks ask `fn_80068C7C` for
the model's share of its draw range (`docs/dev/draw-distance.md`). That function first tests the
model's bounding sphere against a view cone in the camera: the sine and cosine of its half-angle
across at camera `+148` and `+152`, and a ratio at `+32` for its height (`fn_800182F0` sets all
three). Outside the cone, the share is -1 and the callback draws nothing. The cone is the 4:3
view. So a model that lies wholly in a strip that widescreen adds is not drawn, whatever its
joints. When the camera or the model moves, the model's sphere crosses the 4:3 edge, and the
whole model appears or disappears in the strip. On Katina on foot the hangars and towers at the
far left and right did this (replay `katina-wide2`, frame 37857: a hangar at x 0 to 125 of 853
disappears while the camera does not move; at 4:3 that place is off the screen).

The share hooks of draw distance (`src/draw_distance.cpp`) already run `fn_80068C7C` again on
a copy of the CPU. At widescreen that shadow evaluation now sees the wide frame's cone:
`wide_cull::widen_view` writes it over the camera's three words (the half-angle's tangent times
the factor the frame is wider by, the height kept), and puts the game's words back right after.
The game's own call reads the game's words. A model that only the wide cone draws marks its
object for the second pass, as draw distance does, so it is drawn whole, to the wide frame's
edges. In the second pass the call itself sees the wide cone.

The second pass also gave share -1 to every model the game's pass drew at full strength, to draw
nothing twice, at draw distance 2x and above. That removed the joints in the strips that the
joint test marked for such a model. Now a model of an object that wide culling marked still
draws in the second pass, and only its joints in the strips (`draw_distance::game_drew_model`).

At 4:3 nothing is marked and every verdict is the game's. An orthographic view (`fn_80180F0C`)
has no wide planes. `SFASSAULT_WIDE_CULL=0` turns it off at widescreen, to compare.
`SFASSAULT_WIDE_CULL_LOG=1` prints, every 600 frames, the culled joints tested, the objects
marked, the joints the second pass drew, and how often the host's test disagreed with the game's
own (never so far).

Checked: the recording `20261203-214217` (missions 6 to 10) and the `fortuna` route, replayed at
16:9 with it on and off, have the same pad polls and virtual time at every `GCN_STATE_HASH` line,
at draw distance 2x (the default) and 8x. Since #115 the guest memory is the same too: the
second pass leaves nothing in the game's memory (`docs/dev/second-pass.md`), so the mission 10
run of #100 hashes the same at 4:3, 16:9 and 21:9 at every line, where before the FIFO and the
display-list buffer differed from frame 11940. The projection's parameters for reference:
`fn_80180218` and `fn_801803D0` store its aspect, vertical field of view, near and far planes in
four globals at `0x803868F8` to `0x80386904`; `fn_8016E80C` reads them for `C_MTXPerspective`
(`fn_8013AFB8`); `fn_800B3B38` saves and restores all four.

## Known limits

- At `--scale=1` the scene's pixels are stretched across by 4/3. `--scale=2` or more covers it.
- The briefing's frame spans the whole picture, so it is stretched with the wider picture, not
  kept at its proportions.
- A marker whose texture is not in the list (see the markers above) is still anchored when it
  crosses the split.
