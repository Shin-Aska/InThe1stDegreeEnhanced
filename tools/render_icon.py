# SPDX-License-Identifier: GPL-3.0-only
"""Render the original vector artwork into the desktop, PE and SDL icons."""
import io
from pathlib import Path
import struct
import sys

from PIL import Image
from resvg_py import svg_to_bytes


def build(source: Path, output: Path) -> None:
    output.mkdir(parents=True, exist_ok=True)
    sizes = (16, 20, 24, 32, 40, 48, 64, 128, 256)
    directory = bytearray(struct.pack("<HHH", 0, 1, len(sizes)))
    data = bytearray()
    for size in sizes:
        png = svg_to_bytes(svg_path=str(source), width=size, height=size, skip_system_fonts=True)
        offset = 6 + 16 * len(sizes) + len(data)
        directory += struct.pack("<BBBBHHII", size % 256, size % 256, 0, 0, 1, 32, len(png), offset)
        data += png
        if size == 64:
            pixels = Image.open(io.BytesIO(png)).convert("RGBA").tobytes()
            # SDL 3.2 has no built-in PNG loader. Embed a small copy for the
            # window so launching from a different working directory works.
            lines = [", ".join(str(x) for x in pixels[i:i+32]) for i in range(0, len(pixels), 32)]
            (output / "window_icon.inc").write_text(",\n".join(lines) + "\n", encoding="ascii")
        if size == 256:
            (output / "inthe1stdegree.png").write_bytes(png)
    (output / "inthe1stdegree.ico").write_bytes(directory + data)


if __name__ == "__main__":
    build(Path(sys.argv[1]), Path(sys.argv[2]))
