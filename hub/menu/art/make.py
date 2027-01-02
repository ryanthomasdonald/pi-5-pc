#!/usr/bin/env python3
"""The games' titles, from their own repositories, as the menu wants them: how much of
each pixel the lettering covers (.pgm, 8 bits), 480 wide. Mario 64's is drawn here. Needs Pillow and rsvg-convert:

    hub/menu/art/make.py
"""
import io, pathlib, subprocess
from PIL import Image, ImageDraw

here = pathlib.Path(__file__).resolve().parent
games = here.parents[2] / "games"
WIDTH = 480

def save(name, im):
    cover = im.convert("RGBA").getchannel("A")
    cover = cover.crop(cover.getbbox())
    cover = cover.resize((WIDTH, round(WIDTH * cover.height / cover.width)), Image.LANCZOS)
    cover.save(here / f"{name}.pgm")
    print(name, cover.size)

save("doom", Image.open(games / "doom/docs/images/title-dark.png"))
save("quake", Image.open(games / "quake/docs/images/title-dark.png"))
svg = subprocess.run(["rsvg-convert", "-w", "2560", games / "half-life/docs/logo-dark.svg"],
                     check=True, capture_output=True).stdout
save("half-life", Image.open(io.BytesIO(svg)))

# MARIO 64, in fat round strokes: each letter's in a box of its width x 100, and how it leans
LETTERS = [
    (100, -5, [[(0, 100), (12, 0), (50, 62), (88, 0), (100, 100)]]),
    (84, 4, [[(0, 100), (42, 0), (84, 100)], [(20, 70), (64, 70)]]),
    (72, -4, [[(0, 100), (0, 0), (42, 0), (62, 8), (68, 27), (62, 46), (42, 55), (4, 55)], [(38, 56), (72, 100)]]),
    (0, 3, [[(0, 0), (0, 100)]]),
    (84, -3, "O"),
    None,
    (70, 4, "6"),
    (78, -4, [[(58, 100), (58, 0), (0, 68), (78, 68)]]),
]
def mario():
    k, fat, gap, x = 8, 27, 42, 40
    im = Image.new("L", (900 * k, 180 * k), 0)
    for letter in LETTERS:
        if letter is None:
            x += 34
            continue
        wide, lean, strokes = letter
        one = Image.new("L", im.size, 0)
        d = ImageDraw.Draw(one)
        at = lambda p: ((x + p[0]) * k, (40 + p[1]) * k)
        def ring(x0, y0, x1, y1):
            half = fat / 2
            d.ellipse([*at((x0 - half, y0 - half)), *at((x1 + half, y1 + half))], fill=255)
            d.ellipse([*at((x0 + half, y0 + half)), *at((x1 - half, y1 - half))], fill=0)
        def stroke(points):
            d.line([at(p) for p in points], fill=255, width=fat * k, joint="curve")
            for p in points:
                px, py = at(p)
                d.ellipse([px - fat * k / 2, py - fat * k / 2, px + fat * k / 2, py + fat * k / 2], fill=255)
        if strokes == "O":
            ring(0, 0, wide, 100)
        elif strokes == "6":
            ring(0, 36, wide, 100)
            stroke([(0, 66), (3, 42), (14, 21), (31, 7), (52, 0)])
        else:
            for points in strokes:
                stroke(points)
        one = one.rotate(lean, Image.BICUBIC, center=at((wide / 2, 50)))
        im.paste(255, mask=one)
        x += wide + gap
    out = Image.new("RGBA", im.size, (255, 255, 255, 0))
    out.putalpha(im)
    return out

save("mario-64", mario())
