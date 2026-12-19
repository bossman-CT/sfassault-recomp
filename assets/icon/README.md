# App icon

Original art made for this project. `tools/make_icon.py` draws every file here from plain
shapes (stars, an arrowhead, a ring, streaks) in this project's own colours. Nothing comes
from the game, the disc or the internet, and there are no logos or characters.

| File | What it is |
|---|---|
| `draft-1.svg`, `draft-1.png` | Dart: a white arrowhead on an orange flame, between two stars |
| `draft-2.svg`, `draft-2.png` | Orbit: a gold star inside a tilted cyan ring |
| `draft-3.svg`, `draft-3.png` | Comet: a white star with three speed streaks |
| `app.ico` | The icon the exe embeds: 16, 24, 32, 48, 64, 128 and 256 px |

The exe embeds `app.ico` through `src/sfassault.rc`. The game window shows the same icon:
`src/app_icon.cpp` tells SDL2 to use the exe's icon for its window.

## Change the icon

To make `app.ico` from another draft, run this command, then rebuild:

```
python tools/make_icon.py --use 2
```

To change the default, set `DEFAULT_DRAFT` in `tools/make_icon.py`. The script needs Pillow
(`pip install pillow`). The build does not: `app.ico` is committed.
