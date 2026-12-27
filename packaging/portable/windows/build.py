# SPDX-License-Identifier: GPL-3.0-only
"""Wrap a tested Windows x64 player folder, preserving the original icon sizes."""
import argparse
import ctypes
from pathlib import Path
import shutil
import struct
import subprocess


def icon_from_pe(exe, output):
    # Load as data only. Convert the icon group offsets to an ordinary ICO file.
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    pointer = ctypes.c_void_p
    for func in (kernel.LoadLibraryExW, kernel.FindResourceW, kernel.LoadResource, kernel.LockResource):
        func.restype = pointer
    module = pointer(kernel.LoadLibraryExW(str(exe), None, 2))
    if not module:
        raise ctypes.WinError(ctypes.get_last_error())

    def resource(kind, index):
        entry = pointer(kernel.FindResourceW(module, pointer(index), pointer(kind)))
        size = kernel.SizeofResource(module, entry)
        buf = kernel.LockResource(pointer(kernel.LoadResource(module, entry)))
        if not buf or not size:
            raise ctypes.WinError(ctypes.get_last_error())
        return ctypes.string_at(buf, size)

    try:
        group = resource(14, 1)
        count = struct.unpack_from("<H", group, 4)[0]
        directory = bytearray(group[:6])
        pixels = bytearray()
        for i in range(count):
            info, index = struct.unpack_from("<12sH", group, 6 + 14*i)
            directory += info + struct.pack("<I", 6 + 16*count + len(pixels))
            pixels += resource(3, index)
        output.write_bytes(directory + pixels)
    finally:
        kernel.FreeLibrary(module)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("payload", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    payload = args.payload.resolve()
    output = args.output.resolve()
    for name in ("InThe1stDegreeEnhanced-Performance.exe", "SDL3.dll", "character-redraw.dat",
                 "soundfonts/GeneralUser-GS.sf2", "soundfonts/LICENSE.txt", "LICENSE", "THIRD_PARTY.md"):
        if not (payload / name).is_file():
            raise SystemExit(f"Incomplete player folder: {name}")
    player = payload / "InThe1stDegreeEnhanced.exe"
    version = subprocess.check_output([player, "--version"], text=True).strip().split()[-1]
    build = output.parent / "windows-build"
    build.mkdir(parents=True, exist_ok=True)
    icon_from_pe(player, build / "inthe1stdegree.ico")
    subprocess.run(["cmake", "-S", Path(__file__).parent.resolve(), "-B", build,
                    "-G", "Visual Studio 17 2022", "-A", "x64",
                    f"-DPLAYER_VERSION={version}", f"-DPAYLOAD={payload}"], check=True)
    subprocess.run(["cmake", "--build", build, "--config", "Release"], check=True)
    output.mkdir(parents=True, exist_ok=True)
    shutil.copy2(build / "Release" / f"InThe1stDegreeEnhanced-{version}-Windows-x64.exe", output)
