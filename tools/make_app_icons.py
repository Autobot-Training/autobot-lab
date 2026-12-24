"""Makes the app icons in assets/brand/app from the logo pack. Run it again when the logo changes:

    python3 tools/make_app_icons.py        (needs Pillow)

The smallest icons leave out the "5", which would only be a blur.
"""
from pathlib import Path

from PIL import Image, ImageDraw

BRAND = Path(__file__).resolve().parent.parent / "assets" / "brand"
MARK = BRAND / "boron-logo-pack/png/transparent/boron-mark-white-transparent-1024.png"
DARK = (0x0D, 0x10, 0x14, 255)
SMALL = 32  # pixels, up to which the "5" is left out


def tile(shape: float, radius: float, simple: bool) -> Image.Image:
    """The mark on a dark rounded square that takes `shape` of the picture's width."""
    big = 2048
    out = Image.new("RGBA", (big, big))
    margin = big * (1 - shape) / 2
    ImageDraw.Draw(out).rounded_rectangle((margin, margin, big - margin, big - margin), big * shape * radius, fill=DARK)
    mark = Image.open(MARK).convert("RGBA")
    if simple:
        unit = mark.width / 128  # the logo is drawn on 128 x 128
        mark.paste((255, 255, 255, 0), tuple(round(v * unit) for v in (28, 28, 43, 47)))
    side = round(big * shape)
    mark = mark.resize((side, side), Image.LANCZOS)
    out.alpha_composite(mark, (round(margin), round(margin)))
    return out


def sizes(shape: float, radius: float, pixels: list[int]) -> list[Image.Image]:
    full, simple = tile(shape, radius, False), tile(shape, radius, True)
    return [(simple if px <= SMALL else full).resize((px, px), Image.LANCZOS) for px in pixels]


out = BRAND / "app"
out.mkdir(exist_ok=True)
mac = sizes(824 / 1024, 0.225, [1024, 32, 64, 128, 256, 512])  # the margin and corners of other Mac apps
mac[0].save(out / "boron.icns", append_images=mac[1:])
windows = sizes(1, 0.18, [256, 16, 20, 24, 32, 40, 48, 64, 128])
windows[0].save(out / "boron.ico", sizes=[i.size for i in windows], append_images=windows[1:])
windows[0].save(out / "boron.png")
