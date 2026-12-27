"""Generate the LiteView application icon (dev-only; needs Pillow).

Usage: python scripts/make_icon.py
Pillow is loaded from samples/_tools, where the dev sample scripts install it.
"""

from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "samples" / "_tools"))

from PIL import Image, ImageDraw, ImageFilter  # noqa: E402


def vertical_gradient(size, top, mid, bottom):
    w, h = size
    img = Image.new("RGB", (1, h))
    pixels = img.load()
    for y in range(h):
        t = y / max(1, h - 1)
        if t < 0.55:
            k = t / 0.55
            c = tuple(round(top[i] + (mid[i] - top[i]) * k) for i in range(3))
        else:
            k = (t - 0.55) / 0.45
            c = tuple(round(mid[i] + (bottom[i] - mid[i]) * k) for i in range(3))
        pixels[0, y] = c
    return img.resize((w, h), Image.Resampling.BICUBIC)


def make_icon(size=1024):
    img = vertical_gradient((size, size), (28, 46, 78), (14, 24, 43), (7, 11, 19))
    img = img.convert("RGBA")

    # Soft cool glow behind the sun.
    glow = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    gd = ImageDraw.Draw(glow)
    gd.ellipse((370, 30, 1010, 670), fill=(111, 180, 255, 95))
    glow = glow.filter(ImageFilter.GaussianBlur(120))
    img = Image.alpha_composite(img, glow)

    # Sun.
    sun_mask = Image.new("L", (size, size), 0)
    ImageDraw.Draw(sun_mask).ellipse((574, 248, 806, 480), fill=255)
    sun = vertical_gradient((size, size), (255, 246, 205), (255, 217, 132), (255, 188, 86)).convert("RGBA")
    img.paste(sun, (0, 0), sun_mask)

    # Mountains, back to front.
    layers = [
        ([(36, 770), (300, 512), (470, 662), (648, 456), (858, 676), (988, 566), (988, 988), (36, 988)],
         (35, 65, 110, 255)),
        ([(36, 804), (258, 636), (424, 760), (610, 566), (818, 790), (988, 650), (988, 988), (36, 988)],
         (91, 143, 202, 255)),
        ([(36, 884), (298, 724), (520, 864), (722, 684), (988, 886), (988, 988), (36, 988)],
         (233, 242, 255, 255)),
    ]
    for points, color in layers:
        layer = Image.new("RGBA", (size, size), (0, 0, 0, 0))
        ImageDraw.Draw(layer).polygon(points, fill=color)
        img = Image.alpha_composite(img, layer)

    # Rounded-square mask.
    mask = Image.new("L", (size, size), 0)
    ImageDraw.Draw(mask).rounded_rectangle((40, 40, size - 40, size - 40), radius=214, fill=255)
    out = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    out.paste(img, (0, 0), mask)

    # Subtle inner highlight border.
    border = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    ImageDraw.Draw(border).rounded_rectangle((40, 40, size - 40, size - 40), radius=214,
                                             outline=(255, 255, 255, 46), width=6)
    out = Image.alpha_composite(out, border)
    return out


def main():
    assets = ROOT / "assets"
    assets.mkdir(parents=True, exist_ok=True)
    master = make_icon(1024)
    master.resize((256, 256), Image.Resampling.LANCZOS).save(assets / "app_icon.png")
    master.save(
        assets / "app.ico",
        format="ICO",
        sizes=[(16, 16), (20, 20), (24, 24), (32, 32), (40, 40), (48, 48), (64, 64), (128, 128), (256, 256)],
    )
    print("wrote", assets / "app.ico")


if __name__ == "__main__":
    main()
