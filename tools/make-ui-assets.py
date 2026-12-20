"""Rebuild the two bitmap assets embedded in settings.exe.

Dependencies: Pillow. Paths may be passed as arguments; defaults point at the
source artwork used for the current local build.
"""
from pathlib import Path
import sys

from PIL import Image, ImageEnhance, ImageFilter

ROOT = Path(__file__).resolve().parent.parent
ASSETS = ROOT / "assets"

# The window is 1200x620 logical pixels. Render the backdrop at 1.25x so it
# stays smooth on a 125% Windows display after GDI+ scales it back down.
BACKDROP_SIZE = (1500, 775)
PREVIEW_SIZE = (1344, 756)  # exactly 16:9, the game's frame aspect


def cover(im: Image.Image, size: tuple[int, int]) -> Image.Image:
    tw, th = size
    sw, sh = im.size
    if sw * th > sh * tw:
        crop_w = round(sh * tw / th)
        left = (sw - crop_w) // 2
        im = im.crop((left, 0, left + crop_w, sh))
    else:
        crop_h = round(sw * th / tw)
        top = (sh - crop_h) // 2
        im = im.crop((0, top, sw, top + crop_h))
    return im.resize(size, Image.Resampling.LANCZOS)


def make_backdrop(src: Path) -> Image.Image:
    art = cover(Image.open(src).convert("RGB"), BACKDROP_SIZE)
    # Keep the artwork recognisable through the glass: a gentle blur and a
    # mild dim only. Legibility comes from the translucent panels/scrims that
    # the settings window paints over it.
    soft = art.filter(ImageFilter.GaussianBlur(9))
    brighter = ImageEnhance.Brightness(soft).enhance(0.88)
    return ImageEnhance.Color(brighter).enhance(1.10)


def make_preview(src: Path) -> Image.Image:
    # A real in-game frame, kept unfiltered so the subtitle preview sits over
    # the same HUD/scene contrast the player sees in the game.
    return cover(Image.open(src).convert("RGB"), PREVIEW_SIZE)


def main() -> None:
    backdrop_src = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(
        r"C:\Users\Hazuk1\Downloads\恶势力专武满级图.png"
    )
    preview_src = Path(sys.argv[2]) if len(sys.argv) > 2 else Path(
        r"C:\Users\Hazuk1\Downloads\实时预览字幕位置参考图.png"
    )
    ASSETS.mkdir(parents=True, exist_ok=True)
    make_backdrop(backdrop_src).save(ASSETS / "ui_background.jpg", quality=89, optimize=True)
    make_preview(preview_src).save(ASSETS / "ui_preview.jpg", quality=90, optimize=True)
    for p in sorted(ASSETS.glob("ui_*.jpg")):
        print(f"{p.name}: {p.stat().st_size} bytes")


if __name__ == "__main__":
    main()
