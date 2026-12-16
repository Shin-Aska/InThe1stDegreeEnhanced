# SPDX-License-Identifier: GPL-3.0-only
"""Exercise disc discovery and handoff without requiring the original media."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

from test_disc_inspect import fixture_blocks, write_raw


def volume(number, shared=b"same case"):
    # Empty Mohawk catalog. Its directory straddles a sector boundary.
    header = struct.pack(">4sI4sHHIIHH", b"MHWK", 2047, b"RSRC", 0x100, 0, 2055, 2047, 4, 4)
    files = {f"ASSETLI{number}.MHK": header.ljust(2055, b"\0"), "SHARED.MHK": shared}
    return fixture_blocks(files, f"1STDEGREE{number}".encode(), f"RSRC{number}".encode())


def check(folder, first, second, *args):
    prefs = folder / "discs.ini"
    prefs.unlink(missing_ok=True)
    subprocess.run([sys.argv[1], "--test-formats", folder, *args], check=True, timeout=20)
    assert prefs.read_text(encoding="utf-8").splitlines() == [f"disc1={first}", f"disc2={second}"]


with tempfile.TemporaryDirectory(prefix="disc formats ") as temp:
    root = Path(temp).resolve()
    first = root / "1STDEGREE1.ISO"
    second = root / "1stDEGREE2.iSo"
    cue = root / "1STDEGREE2.cue"
    first.write_bytes(b"".join(volume(1)))
    second.write_bytes(b"".join(volume(2)))
    write_raw(root / "trial.bin", volume(2))
    cue.write_text('FILE "trial.bin" BINARY\nTRACK 01 MODE1/2352\nINDEX 01 00:00:01\n', encoding="ascii")

    check(root, first, second, first)
    check(root, first, second, second)
    check(root, first, cue, cue)
    check(root, first, second, second, "--with-disc", first)
    check(root, first, cue, first, "--with-cue", cue)
    # A mismatched ISO must not mask a valid CUE in the same directory.
    second.write_bytes(b"".join(volume(2, b"other case")))
    check(root, first, cue, first)
