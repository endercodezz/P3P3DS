"""Draw icon.svg into icon.ico, icon.png and icon.icns (Windows, Linux, macOS). Needs Pillow.

icon.svg is the source; run this after changing it and commit the results. Only the shapes it
uses are understood: rect with rx, and circle.
"""
from pathlib import Path
from xml.etree import ElementTree

from PIL import Image, ImageDraw

HERE = Path(__file__).resolve().parent
SIDE, OVER = 1024, 4  # the largest picture, and how much finer it is drawn before it is reduced


def draw():
    root = ElementTree.parse(HERE / "icon.svg").getroot()
    scale = SIDE * OVER / float(root.get("viewBox").split()[2])
    image = Image.new("RGBA", (SIDE * OVER,) * 2)
    pen = ImageDraw.Draw(image)
    for shape in root:
        kind = shape.tag.rsplit("}", 1)[-1]
        if kind == "title":
            continue
        number = lambda name: float(shape.get(name, 0)) * scale
        if kind == "rect":
            x, y = number("x"), number("y")
            pen.rounded_rectangle((x, y, x + number("width"), y + number("height")), number("rx"), shape.get("fill"))
        elif kind == "circle":
            x, y, r = number("cx"), number("cy"), number("r")
            pen.ellipse((x - r, y - r, x + r, y + r), shape.get("fill"))
        else:
            raise SystemExit(f"icon.svg: <{kind}> is not supported here")
    return image.resize((SIDE, SIDE), Image.Resampling.LANCZOS)


def main():
    icon = draw()
    icon.save(HERE / "icon.ico", sizes=[(n, n) for n in (16, 20, 24, 32, 40, 48, 64, 128, 256)])
    icon.resize((256, 256), Image.Resampling.LANCZOS).save(HERE / "icon.png", optimize=True)
    icon.save(HERE / "icon.icns")


if __name__ == "__main__":
    main()
