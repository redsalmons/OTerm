#!/usr/bin/env python3
"""Generate macOS and Windows icons from OceanTerm.svg on macOS (requires Pillow)."""

import subprocess
from pathlib import Path
from tempfile import TemporaryDirectory

from PIL import Image

root = Path(__file__).resolve().parent

with TemporaryDirectory() as tmp:
    png = Path(tmp) / "OceanTerm.png"
    subprocess.run(["sips", "-s", "format", "png", root / "OceanTerm.svg",
                    "--out", png], check=True)
    image = Image.open(png).convert("RGBA")
    iconset = Path(tmp) / "OceanTerm.iconset"
    iconset.mkdir()
    for size in (16, 32, 128, 256, 512):
        for scale, suffix in ((1, ""), (2, "@2x")):
            pixels = size * scale
            icon = image.resize((pixels, pixels), Image.Resampling.LANCZOS)
            icon.save(iconset / f"icon_{size}x{size}{suffix}.png")

    subprocess.run(["iconutil", "-c", "icns", iconset, "-o", root / "OceanTerm.icns"],
                   check=True)
    image.save(root / "src/OceanTerm.ico", bitmap_format="bmp",
               sizes=[(n, n) for n in (16, 24, 32, 48, 64, 128, 256)])
