# SPDX-License-Identifier: GPL-3.0-only
"""Translate the pinned mpv shader's pass bindings into a table for the SDL player."""
from pathlib import Path
import re
import sys

source, destination = map(Path, sys.argv[1:])
layers = source.read_text(encoding="utf-8").split("//!HOOK LUMA")[1:]
# The player combines the last pixel shuffle with restoring the source colors.
if len(layers) != 14 or "//!BIND SUBCONV1" not in layers[-1]:
    raise ValueError("Expected the FSRCNNX 2x 8-0-4-1 shader")
available = {"LUMA"}
table = ["// Generated from FSRCNNX by igv, LGPL-3.0-or-later. See third_party/fsrcnnx."]
for layer in layers[:-1]:
    inputs = re.findall(r"^//!BIND (\w+)", layer, re.MULTILINE)
    output = re.search(r"^//!SAVE (\w+)", layer, re.MULTILINE).group(1)
    if not 1 <= len(inputs) <= 3 or not set(inputs) <= available or output in inputs:
        raise ValueError(f"Unexpected shader inputs for {output}")
    available.add(output)
    body = layer[layer.index("vec4 hook()"):].strip()
    names = ", ".join(f'"{name}"' for name in inputs)
    table.append(f'{{"{output}", {{{names}}}, R"glsl({body})glsl"}},')
destination.write_text("\n".join(table) + "\n", encoding="utf-8")
