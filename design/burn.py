"""Draws the maker's signature as a raw laser burn: ragged charred groove, slag on the
edge, heat colours in the metal around it. Usage: burn.py Jost-SemiBold.ttf signature.png,
then paste it into panel.html as a data URI."""
import sys
import numpy as np
from PIL import Image, ImageDraw, ImageFont
from scipy.ndimage import distance_transform_edt, gaussian_filter as blur, map_coordinates

S, W, H = 4, 328, 48                     # pixels per panel unit, size in panel units
SIZE, BASE, LEFT, TRACK = 21.5, 30, 18, 1.5
TEXT = "Engineered by Guy_BioRg"
rng = np.random.default_rng(11)


def noise(scale, sx=1.0):
    n = blur(rng.normal(size=(H * S, W * S)), (scale, scale * sx))
    return n / n.std()


def burn(font_file):
    font = ImageFont.truetype(font_file, int(SIZE * S))
    image = Image.new("L", (W * S, H * S))
    pen, x = ImageDraw.Draw(image), LEFT * S
    for c in TEXT:                       # the beam never lands twice in quite the same place
        pen.text((x, BASE * S + rng.normal(0, .8)), c, font=font, fill=255, anchor="ls")
        x += font.getlength(c) + TRACK * S
    mask = np.asarray(image) / 255.0
    yy, xx = np.mgrid[0:H * S, 0:W * S].astype(float)
    mask = map_coordinates(mask, [yy + 1.1 * noise(3) + .5 * noise(1), xx + 1.1 * noise(3) + .5 * noise(1)], order=1)

    # The groove: wider where the beam lingered, eaten away where it skipped.
    near = np.clip(blur(mask, 3) * 8, 0, 1)
    groove = blur(mask, 1.15) + near * .09 * noise(5) + .08 * noise(1.2) * (blur(mask, 2) > .08)
    groove = np.clip((groove - .40) / .16, 0, 1)
    spatter = np.clip((noise(1.4) - 3.0) / .5, 0, 1) * np.clip(blur(mask, 16) * 6, 0, 1)
    core = np.maximum(groove, spatter * .8)
    d = distance_transform_edt(groove < .5) + 2.6 * noise(7) + 1.4 * noise(2.5)
    patchy = np.clip(.62 + .38 * noise(14), .1, 1.1)                       # the metal never heats evenly

    rgb, alpha = np.zeros((H * S, W * S, 3)), np.zeros((H * S, W * S))

    def lay(colour, a):
        nonlocal rgb, alpha
        a = np.clip(a, 0, 1)
        out = a + alpha * (1 - a)
        rgb = (np.asarray(colour) * a[..., None] + rgb * (alpha * (1 - a))[..., None]) / np.maximum(out, 1e-6)[..., None]
        alpha = out

    ring = lambda centre, width: np.exp(-((d - centre) / width) ** 2)
    smoke = np.roll(blur(mask, (15, 9)), -9, axis=0)
    lay((70, 45, 28), smoke * (.75 + .25 * noise(9)) * .55)               # soot drawn upwards
    lay((74, 78, 120), ring(20, 7) * .13 * patchy)                                  # temper colours, blue
    lay((128, 62, 88), ring(14, 5) * .17 * patchy)                                  # purple
    lay((150, 92, 38), ring(7.5, 5) * .50 * patchy)                              # straw to bronze
    lay((66, 33, 14), np.clip(1 - d / 7, 0, 1) ** 1.3 * .85)                    # scorched rim
    lip = np.clip(np.roll(core, (3, 1), (0, 1)) - core, 0, 1)
    lay((255, 236, 200), lip * np.clip(.55 + .45 * noise(3), 0, 1) * .85)  # bright slag on the lower lip

    char = 20 + 9 * noise(1.1) + 7 * noise(4) + 9 * np.sin(yy * 2 * np.pi / 5.2)
    shade = np.clip(np.roll(core, (4, 1), (0, 1)), 0, 1)                   # upper wall in shadow
    char = np.clip(char * (.35 + .8 * shade), 3, 60)[..., None] * np.array([1.0, .74, .55])
    lay(char, core)
    lay((226, 140, 70), core * np.clip((noise(1.0) - 2.1) / .6, 0, 1) * .8)  # beads of molten metal
    return Image.fromarray(np.dstack([np.clip(rgb, 0, 255), alpha * 255]).astype("uint8"), "RGBA")


if __name__ == "__main__":
    burn(sys.argv[1]).save(sys.argv[2])
