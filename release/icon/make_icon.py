#!/usr/bin/env python3
"""Rebuild eatlead.ico (and preview.png) from the SVG sources next to this script.

    python3 release/icon/make_icon.py [--chrome PATH]

The SVGs are the source; eatlead.ico is committed so that building the game needs neither this
script nor its tools. Run it after changing an SVG and commit both. Needs Pillow and a Chrome or
Chromium to draw the SVGs (headless, transparent background), found on PATH or given with --chrome.

Each size is drawn from the SVG made for it: icon-16.svg at 16 px, icon-32.svg at 24 and 32 px,
icon.svg from 48 px up. The 256 px image is stored as PNG and the rest as 32-bit bitmaps, which
every Windows version and resource compiler reads.
"""

import argparse
import io
import pathlib
import shutil
import struct
import subprocess
import sys
import tempfile

from PIL import Image

HERE = pathlib.Path(__file__).resolve().parent
SIZES = [(16, "icon-16.svg"), (20, "icon-16.svg"), (24, "icon-32.svg"), (32, "icon-32.svg"),
         (40, "icon.svg"), (48, "icon.svg"), (64, "icon.svg"), (128, "icon.svg"),
         (256, "icon.svg")]


def find_chrome(given):
    if given:
        return given
    for name in ("google-chrome", "chromium", "chromium-browser", "chrome", "msedge"):
        path = shutil.which(name)
        if path:
            return path
    sys.exit("No Chrome or Chromium found; pass --chrome PATH")


def render(chrome, svg, size, work):
    page = work / f"{svg.stem}-{size}.html"
    out = work / f"{svg.stem}-{size}.png"
    page.write_text('<html><body style="margin:0;background:transparent">'
                    f'<img src="{svg.as_uri()}" width="{size}" height="{size}" style="display:block">'
                    "</body></html>", encoding="utf-8")
    # The page area is smaller than the window (and has a minimum size), so draw into a much
    # bigger window and crop.
    window = size + 256
    subprocess.run([chrome, "--headless=new", "--disable-gpu", "--no-sandbox", "--hide-scrollbars",
                    "--force-device-scale-factor=1", "--default-background-color=00000000",
                    f"--window-size={window},{window}", f"--screenshot={out}", page.as_uri()],
                   check=True, capture_output=True)
    return Image.open(out).convert("RGBA").crop((0, 0, size, size))


def bmp_entry(image):
    """A 32-bit BGRA DIB with an all-zero AND mask, as an .ico stores it."""
    size = image.width
    header = struct.pack("<IiiHHIIiiII", 40, size, size * 2, 1, 32, 0, 0, 0, 0, 0, 0)
    rows = []
    for y in range(size - 1, -1, -1):  # bottom-up
        row = bytearray()
        for x in range(size):
            r, g, b, a = image.getpixel((x, y))
            row += bytes((b, g, r, a))
        rows.append(bytes(row))
    mask_row = b"\0" * (((size + 31) // 32) * 4)
    return header + b"".join(rows) + mask_row * size


def png_entry(image):
    buffer = io.BytesIO()
    image.save(buffer, format="PNG", optimize=True)
    return buffer.getvalue()


def write_ico(images, path):
    entries = [png_entry(im) if im.width >= 256 else bmp_entry(im) for im in images]
    out = bytearray(struct.pack("<HHH", 0, 1, len(images)))
    offset = 6 + 16 * len(images)
    for image, data in zip(images, entries):
        dim = image.width % 256  # 0 means 256
        out += struct.pack("<BBBBHHII", dim, dim, 0, 0, 1, 32, len(data), offset)
        offset += len(data)
    for data in entries:
        out += data
    path.write_bytes(bytes(out))


def write_preview(images, path):
    """Each size at 1x and enlarged 4x (16-48 px) on a light and a dark strip, for review."""
    pad = 16
    big = [im for im in images if im.width in (16, 24, 32, 48)]
    width = pad + sum(im.width + pad for im in images if im.width <= 128) + 256 + pad
    strip = pad * 2 + 256
    zoom_w = pad + sum(im.width * 4 + pad for im in big)
    canvas = Image.new("RGBA", (max(width, zoom_w), strip * 2 + pad * 2 + 48 * 4 + pad * 2),
                       (255, 255, 255, 255))
    for row, colour in enumerate(((243, 243, 243, 255), (32, 32, 32, 255))):
        top = row * strip
        canvas.paste(Image.new("RGBA", (canvas.width, strip), colour), (0, top))
        x = pad
        for im in images:
            if im.width > 128 and im.width != 256:
                continue
            canvas.alpha_composite(im, (x, top + (strip - im.width) // 2))
            x += im.width + pad
    top = strip * 2 + pad
    x = pad
    for im in big:
        canvas.alpha_composite(im.resize((im.width * 4, im.height * 4), Image.NEAREST), (x, top))
        x += im.width * 4 + pad
    canvas.convert("RGB").save(path, optimize=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--chrome", help="Chrome, Chromium or Edge to draw the SVGs with")
    parser.add_argument("--out", type=pathlib.Path, default=HERE, help="where to write the files")
    args = parser.parse_args()
    chrome = find_chrome(args.chrome)
    with tempfile.TemporaryDirectory() as tmp:
        images = [render(chrome, HERE / svg, size, pathlib.Path(tmp)) for size, svg in SIZES]
    for (size, svg), image in zip(SIZES, images):
        if image.size != (size, size) or image.getextrema()[3][1] == 0:
            sys.exit(f"{svg} drew nothing at {size} px")
        # Every drawing is centred, so lopsided margins mean Chrome cut the image off.
        left, top, right, bottom = image.getbbox()
        if abs(left - (size - right)) > 1 or abs(top - (size - bottom)) > 1:
            sys.exit(f"{svg} at {size} px came out cut off ({image.getbbox()})")
    args.out.mkdir(parents=True, exist_ok=True)
    write_ico(images, args.out / "eatlead.ico")
    write_preview(images, args.out / "preview.png")
    print(f"wrote {args.out / 'eatlead.ico'} ({', '.join(str(s) for s, _ in SIZES)} px) "
          f"and {args.out / 'preview.png'}")


if __name__ == "__main__":
    main()
