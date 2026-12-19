"""Draw the app icon drafts and build the Windows icon (assets/icon/).

All the art is original and made by this script: plain polygons (stars, an arrowhead,
rings, streaks) on a coloured badge, in this project's own colours. Nothing comes from the
game, the disc or the internet.

    python tools/make_icon.py            # write every draft (SVG and 256 px PNG) and app.ico
    python tools/make_icon.py --use 2    # the same, with app.ico made from draft 2

app.ico (16, 24, 32, 48, 64, 128 and 256 px) is what the exe embeds (src/sfassault.rc), and
the game window shows it too (src/app_icon.cpp). To change the icon, run the second line
with the draft you want and rebuild. Needs Pillow (pip install pillow).

Each draft is a list of shapes in a 256 x 256 box. A shape is a fill colour and one or more
closed outlines, filled even-odd, so a second outline inside the first cuts a hole (a ring).
The same outlines go to the SVG and to the PNG, so the two always match.
"""
import argparse
import math
import os

from PIL import Image, ImageChops, ImageDraw

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "assets", "icon")
DEFAULT_DRAFT = 1  # the draft app.ico is made from when --use is not given
ICO_SIZES = [16, 24, 32, 48, 64, 128, 256]
SUPERSAMPLE = 8  # render this many times larger, then reduce: smooth edges at every size

# This project's colours.
NAVY = "#142340"
DEEP = "#0d1730"
ORANGE = "#ff7a1a"
GOLD = "#ffc23d"
CYAN = "#39c6e8"
WHITE = "#f4f7fb"


# ---- Outlines ----
def rotate(points, deg, cx=128.0, cy=128.0):
    a = math.radians(deg)
    c, s = math.cos(a), math.sin(a)
    return [(cx + (x - cx) * c - (y - cy) * s, cy + (x - cx) * s + (y - cy) * c) for x, y in points]


def translate(points, dx, dy):
    return [(x + dx, y + dy) for x, y in points]


def rounded_rect(x, y, w, h, r, steps=24):
    pts = []
    corners = [(x + w - r, y + r, -90), (x + w - r, y + h - r, 0), (x + r, y + h - r, 90), (x + r, y + r, 180)]
    for cx, cy, start in corners:
        for i in range(steps + 1):
            a = math.radians(start + 90 * i / steps)
            pts.append((cx + r * math.cos(a), cy + r * math.sin(a)))
    return pts


def ellipse(cx, cy, rx, ry, steps=160, a0=0.0, a1=360.0):
    return [(cx + rx * math.cos(math.radians(a0 + (a1 - a0) * i / steps)),
             cy + ry * math.sin(math.radians(a0 + (a1 - a0) * i / steps))) for i in range(steps + 1)]


def circle(cx, cy, r):
    return ellipse(cx, cy, r, r)


def star(cx, cy, points, outer, inner, deg=-90.0):
    pts = []
    for i in range(points * 2):
        r = outer if i % 2 == 0 else inner
        a = math.radians(deg + 180.0 * i / points)
        pts.append((cx + r * math.cos(a), cy + r * math.sin(a)))
    return pts


def capsule(x0, y0, x1, y1, r, steps=16):
    """A bar with round ends from (x0, y0) to (x1, y1), r wide on each side."""
    a = math.atan2(y1 - y0, x1 - x0)
    pts = []
    for cx, cy, start in ((x1, y1, a - math.pi / 2), (x0, y0, a + math.pi / 2)):
        for i in range(steps + 1):
            t = start + math.pi * i / steps
            pts.append((cx + r * math.cos(t), cy + r * math.sin(t)))
    return pts


# ---- The drafts ----
def draft_1():
    """Dart: a white arrowhead climbing straight up on an orange flame, between two stars."""
    badge = rounded_rect(8, 8, 240, 240, 52)
    dart = [(128, 28), (192, 186), (128, 156), (64, 186)]
    flame = [(104, 164), (152, 164), (128, 234)]
    return [
        (NAVY, [badge]),
        (ORANGE, [flame]),
        (WHITE, [dart]),
        (GOLD, [star(202, 62, 4, 32, 9)]),
        (CYAN, [star(54, 82, 4, 18, 5)]),
    ]


def draft_2():
    """Orbit: a gold five-point star inside a tilted cyan ring, on a rounded square."""
    badge = rounded_rect(8, 8, 240, 240, 52)
    tilt = -24
    ring_outer = rotate(ellipse(128, 128, 112, 44), tilt)
    ring_inner = rotate(ellipse(128, 128, 94, 30), tilt)
    # The half of the ring in front of the star: the lower half, before the tilt.
    front = ellipse(128, 128, 112, 44, 80, 0, 180) + ellipse(128, 128, 94, 30, 80, 180, 0)
    return [
        (NAVY, [badge]),
        (CYAN, [ring_outer, ring_inner]),
        (GOLD, [star(128, 124, 5, 84, 36)]),
        (CYAN, [rotate(front, tilt)]),
        (WHITE, [star(204, 56, 4, 14, 4)]),
    ]


def draft_3():
    """Comet: a white four-point star with three speed streaks, on a round badge."""
    return [
        (DEEP, [circle(128, 128, 120)]),
        (ORANGE, [capsule(44, 172, 112, 104, 13)]),
        (CYAN, [capsule(72, 212, 132, 152, 11)]),
        (GOLD, [capsule(28, 128, 80, 76, 9)]),
        (WHITE, [star(156, 100, 4, 74, 22, -90)]),
    ]


DRAFTS = {1: draft_1, 2: draft_2, 3: draft_3}


# ---- Output ----
def to_svg(shapes):
    out = ['<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 256 256" width="256" height="256">']
    for colour, outlines in shapes:
        d = " ".join("M" + " L".join(f"{x:.2f},{y:.2f}" for x, y in pts) + " Z" for pts in outlines)
        out.append(f'  <path fill="{colour}" fill-rule="evenodd" d="{d}"/>')
    out.append("</svg>")
    return "\n".join(out) + "\n"


def render(shapes, size):
    big = size * SUPERSAMPLE
    k = big / 256.0
    img = Image.new("RGBA", (big, big), (0, 0, 0, 0))
    for colour, outlines in shapes:
        mask = Image.new("L", (big, big), 0)
        for pts in outlines:
            one = Image.new("L", (big, big), 0)
            ImageDraw.Draw(one).polygon([(x * k, y * k) for x, y in pts], fill=255)
            mask = ImageChops.difference(mask, one)  # even-odd: a second outline cuts a hole
        img.paste(Image.new("RGBA", (big, big), colour), (0, 0), mask)
    return img.resize((size, size), Image.Resampling.BOX)


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--use", type=int, choices=sorted(DRAFTS), default=DEFAULT_DRAFT,
                    help=f"the draft app.ico is made from (default {DEFAULT_DRAFT})")
    args = ap.parse_args()
    os.makedirs(OUT, exist_ok=True)
    for n, draw in DRAFTS.items():
        shapes = draw()
        with open(os.path.join(OUT, f"draft-{n}.svg"), "w", newline="\n") as f:
            f.write(to_svg(shapes))
        render(shapes, 256).save(os.path.join(OUT, f"draft-{n}.png"), optimize=True)
    # Each size drawn from the outlines, not reduced from the 256 px picture.
    shapes = DRAFTS[args.use]()
    images = [render(shapes, s) for s in ICO_SIZES]
    images[-1].save(os.path.join(OUT, "app.ico"), format="ICO",
                    sizes=[(s, s) for s in ICO_SIZES], append_images=images[:-1])
    print(f"wrote draft-1..{len(DRAFTS)} (SVG, PNG) and app.ico from draft {args.use} in {OUT}")


if __name__ == "__main__":
    main()
