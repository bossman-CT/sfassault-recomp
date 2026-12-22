# HUD scale

Issue #223. **Graphics > HUD > HUD scale** (`graphics.hud_scale`) sets the size of the HUD in a
mission or a versus match: 0.75x to 1.5x, in steps of 0.05. **Original** (1x, the default) is
the game's own HUD, and the frames are the same as before, byte for byte.

```powershell
.\build\sfassault.exe --set=graphics.hud_scale=1.25
```

The setting only changes the picture. It does not change the game, so replays and netplay do
not see it. It works at 4:3 and at any wider aspect ([widescreen.md](widescreen.md)).

## What scales

In a mission or a versus match, in the Arwing and on foot, and in versus at 1 to 4 players
(the Landmaster uses the same draws, but it is not checked on every mission):

- the shield and boost bars, the bomb counter and the ship icon (bottom left);
- the hit counter and the combo counter (top right), and the target counter;
- the radar;
- the talk box: its frame, the portrait, the name and the text;
- the versus gauges of each player: the crystal row, the boost bar and the score;
- the aiming reticle, the lock-on box and the labels over targets (the ally names, for
  example). These stay on their point of the scene. Each scales about its own centre.

## What does not scale

- Menus, the title screen, the briefing, the results and loading screens, and movies. They are
  not a mission or a match, so the setting is off there (see "How it works").
- The pause screen. While the game is paused, the whole picture is drawn at 1x, the HUD behind
  the panel as well. The HUD goes back to the chosen size when the game runs again.
- Draws that fill the frame, or the player's view in split screen: backdrops, fades and the
  flashes across the picture.
- Draws that reach past the frame's edges. They follow points of the scene, such as the
  orange lines in the space battle.

## How it works

`src/widescreen.cpp` reads the setting. At the end of each guest frame it tells the renderer
the scale (`gx::render_set_hud_scale`): the chosen value while `game_mode::hud_shown()` says a
mission or a match runs (the game is not paused, it is running, and some player has a pilot),
and 1 at other times. The renderer is gcn-recomp's (`runtime/gx/render_gl.cpp`, `wide_plan`).

`wide_plan` already sorts the 2D draws of a frame that has a 3D scene for widescreen: it finds
the side of the frame each draw lies on, and the panels other draws lie on. The HUD scale uses
the same sort, at any aspect. For each draw it picks an anchor and maps the draw about it, in
the frame's normalized coordinates, after the viewport and before the widescreen map:

| Where the draw lies | Anchor |
|---|---|
| wholly in the outer half of a side (the widescreen rule, split 0.5) | that side's edge, in x |
| anywhere else | the middle, in x |
| the draw's middle in the top or bottom half (more than 5% of the height from the middle) | that edge, in y |
| the draw's middle at the middle | the middle, in y |
| a draw lying on a centred panel | the panel's x anchor, as in widescreen |
| a texture on the pivot list | the draw's own centre, in x and y |

So a bar in the bottom left corner grows up and to the right, the hit counter grows down and
to the left, and the talk box grows up from the bottom edge, about the middle. At 16:9 the
widescreen map then puts the left and right parts at the wide frame's edges, as it does at 1x.

In versus split screen, the region is the player's view, not the frame. Each view's HUD
scales about that view's edges, so the HUD of the left view does not move into the right one.
The backdrop of a view fills it and is not scaled. The draws on it keep their own side, not
the backdrop's, so the gauges stay at the view's corners.

A draw's scissor is scaled with it, unless it spans the whole EFB.

The pivot list (`render_set_hud_pivot_textures`) is the list of scene markers in
`src/widescreen.cpp`, the same textures the widescreen code keeps centred, with four more
textures of the on-foot reticle (the ammo ladder, the bracket's sides and its corner arrows).
Pivot draws that touch each other are one marker. The marker's centre is the middle of its
draws on the core list (`render_set_hud_core_textures`: the reticle's circle and brackets and
the lock-on brackets), so the ladder beside the reticle does not move its centre. The two textures
of the cutscene dialogue box are on the centred list but not on the pivot list: the box
scales as one piece.

### Limits

- At a large scale, parts of the HUD overlap. The talk box scales about the middle of the
  bottom edge and the shield gauge about the bottom left corner. At 1x they touch. As the
  scale grows, the box and its portrait reach over the right part of the gauge and the bomb
  counter, at 4:3 first and most, at 16:9 a little later. At 1.5x the gauge is partly hidden
  while a character talks. The parts do not move out of the way of each other. A fix needs a
  layout for the bottom row, not a scale.
- In 4-player versus each view is a quarter of the picture, so 1.5x makes the HUD fill much
  of it.
- The textures are not sharper at a larger scale. They are the game's own textures, drawn
  larger at the internal resolution.

## Test

`GCN_HUD_SCALE=<value>` forces the scale in every frame that has a scene, whatever the game
is doing (also the pause screen and the briefing). `GCN_DRAWLOG=<frame>` prints
`hud=<scale>@<x>,<y>` for each scaled draw: the anchor in normalized coordinates.
