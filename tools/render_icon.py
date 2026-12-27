# SPDX-License-Identifier: GPL-3.0-only
"""Render the original vector artwork into the desktop, PE and SDL icons."""
import io
from pathlib import Path
import struct
import sys

from PIL import Image, ImageFont
from resvg_py import svg_to_bytes


def settings_font(output: Path) -> None:
    """Make two monochrome fallback strips for setup without Disc 1."""
    with (output / "settings_font.inc").open("w", encoding="ascii") as file:
        for name, size in (("normal", 14), ("large", 18)):
            font = ImageFont.load_default(size=size)
            widths, columns = [], []
            for code in range(32, 127):
                char = chr(code)
                mask, (left, top) = font.getmask2(char, mode="L", anchor="ls")
                width = max(left + mask.size[0], round(font.getlength(char))) + 2
                bits = [0] * width
                for y in range(mask.size[1]):
                    line = y + top + size - 2
                    if not 0 <= line <= size:
                        continue
                    for x in range(mask.size[0]):
                        if mask.getpixel((x, y)) >= 104:
                            start = max(0, left + x)
                            bits[start] |= 1 << line
                            bits[start+1] |= 1 << line
                widths.append(width)
                columns.extend(bits)
            for key, values in (("widths", widths), ("pixels", columns)):
                file.write(f"constexpr unsigned {name}_{key}[] = {{\n")
                for offset in range(0, len(values), 24):
                    file.write("    " + ", ".join(map(str, values[offset:offset+24])) + ",\n")
                file.write("};\n")


def build(source: Path, output: Path) -> None:
    output.mkdir(parents=True, exist_ok=True)
    settings_font(output)
    # Embed the case file artwork in the player just like the window icon.
    # This keeps the SDL 3.2 build independent of an external PNG loader.
    with Image.open(source.with_name("case-bridge.png")) as bridge:
        pixels = bridge.convert("RGB").resize((640, 320), Image.Resampling.LANCZOS).tobytes()
    with (output / "case_bridge.inc").open("w", encoding="ascii") as file:
        for i in range(0, len(pixels), 48):
            file.write(",".join(map(str, pixels[i:i+48])) + ",\n")
    buttons = svg_to_bytes(svg_path=str(source.with_name("case-tools.svg")),
                           width=576, height=72, skip_system_fonts=True)
    pixels = Image.open(io.BytesIO(buttons)).convert("RGBA").tobytes()
    with (output / "case_tools.inc").open("w", encoding="ascii") as file:
        for i in range(0, len(pixels), 48):
            file.write(",".join(map(str, pixels[i:i+48])) + ",\n")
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
