#!/usr/bin/env python3
"""Generate src/app.ico from assets/icon.png.

Run this after replacing assets/icon.png; build.bat also tries to run it when
Python with Pillow is available. The generated icon is embedded into the exe,
so the window and the file both use it.
"""

from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "assets" / "icon.png"
TARGET = ROOT / "src" / "app.ico"

# Sizes Windows picks from, from the title bar (16) up to large thumbnails (256).
SIZES = [(16, 16), (24, 24), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)]


def main() -> None:
    if not SOURCE.exists():
        raise SystemExit(f"missing {SOURCE}")
    image = Image.open(SOURCE).convert("RGBA")
    TARGET.parent.mkdir(parents=True, exist_ok=True)
    image.save(TARGET, format="ICO", sizes=SIZES)
    print(f"wrote {TARGET} from {SOURCE.name} ({image.width}x{image.height})")


if __name__ == "__main__":
    main()
