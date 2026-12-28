"""Draws the maker's signature as a laser engraving: a clean shallow groove with lit walls,
a dark annealed floor with the beam's scan lines, and the metal's grain showing through.
Usage: engrave.py PirataOne-Regular.ttf signature.png, then paste it into panel.html as a data URI."""
import sys
import numpy as np
from PIL import Image, ImageDraw, ImageFont
from scipy.ndimage import distance_transform_edt, gaussian_filter as blur

OUT, OVER, W, H = 4, 3, 262, 40          # pixels per panel unit, supersampling, size in panel units
S = OUT * OVER
TEXT = "Engineered by Guy_BioRg"


def engrave(font_file, size=22.0, base=26, left=6, track=1.2):
    rng = np.random.default_rng(3)
    font = ImageFont.truetype(font_file, int(size * S))
    image = Image.new("L", (W * S, H * S))
    pen, x = ImageDraw.Draw(image), left * S
    for c in TEXT:
        pen.text((x, base * S), c, font=font, fill=255, anchor="ls")
        x += font.getlength(c) + track * S
    mask = np.asarray(image) / 255.0
    inside, outside = distance_transform_edt(mask > .5) / S, distance_transform_edt(mask <= .5) / S
    yy = np.arange(H * S)[:, None] / S

    # Height of the surface in panel units: steep walls, then a floor scored line by line.
    wall = .42
    t = np.clip(inside / wall, 0, 1)
    height = blur(-.5 * t * t * (3 - 2 * t), .05 * S) + .16 * blur(np.exp(-(outside / .22) ** 2) * (mask <= .5), .05 * S)
    gy, gx = np.gradient(height, 1 / S)
    light = -(gx * -.45 + gy * -.89)                                       # lamp above, a little to the left
    light = np.clip(light / 1.1, -1, 1) * -1

    rgb, alpha = np.zeros((H * S, W * S, 3)), np.zeros((H * S, W * S))

    def lay(colour, a):
        nonlocal rgb, alpha
        a = np.clip(a, 0, 1)
        out = a + alpha * (1 - a)
        rgb = (np.asarray(colour, float) * a[..., None] + rgb * (alpha * (1 - a))[..., None]) / np.maximum(out, 1e-6)[..., None]
        alpha = out

    core = blur(mask, .03 * S)
    lay((120, 74, 34), np.exp(-(outside / .8) ** 2) * .10 * (mask <= .5))   # a breath of heat colour
    grain = blur(rng.normal(size=mask.shape), (.05 * S, 1.6 * S)); grain /= grain.std()
    scan = .5 + .5 * np.cos(2 * np.pi * yy / .62)
    lay((38, 26, 17), core * (.86 + .05 * grain + .07 * scan))              # oxide, not quite opaque
    lay((150, 112, 72), core * t * np.clip(.16 * (1 - scan) + .05 * grain, 0, 1))
    shadow = np.clip(np.roll(1 - mask, (int(.55 * S), int(.25 * S)), (0, 1)), 0, 1)
    lay((10, 6, 3), core * blur(shadow, .22 * S) * .75)                     # the upper wall shades the floor
    # The lower lip catches the lamp, as every cut in bright metal does.
    lip = np.clip(np.roll(mask, (int(.62 * S), int(.28 * S)), (0, 1)) - mask, 0, 1)
    lay((255, 251, 238), blur(lip, .07 * S) * .95)
    lay((255, 248, 230), np.clip(light, 0, 1) * .8)
    lay((14, 9, 5), np.clip(-light, 0, 1) * .55)

    a8 = (alpha[..., None] * np.dstack([np.clip(rgb, 0, 255), np.full(alpha.shape, 255.0)]))
    small = a8.reshape(H * OUT, OVER, W * OUT, OVER, 4).mean((1, 3))
    small[..., :3] /= np.maximum(small[..., 3:] / 255, 1e-4)
    return Image.fromarray(np.clip(small, 0, 255).astype("uint8"), "RGBA")


if __name__ == "__main__":
    engrave(sys.argv[1]).save(sys.argv[2])
