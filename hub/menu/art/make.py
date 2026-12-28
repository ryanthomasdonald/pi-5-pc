#!/usr/bin/env python3
"""The games' titles, from their own repositories, as the menu wants them: how much of
each pixel the lettering covers (.pgm, 8 bits), 640 wide. Needs Pillow and rsvg-convert:

    hub/menu/art/make.py
"""
import io, pathlib, subprocess
from PIL import Image

here = pathlib.Path(__file__).resolve().parent
games = here.parents[2] / "games"
WIDTH = 640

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
