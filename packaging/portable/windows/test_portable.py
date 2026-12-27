# SPDX-License-Identifier: GPL-3.0-only
"""Check an isolated download on a fresh Windows CI user profile."""
import hashlib
import os
from pathlib import Path
import subprocess
import sys
import tempfile

download, payload = map(lambda value: Path(value).resolve(), sys.argv[1:])
version = subprocess.check_output([payload / "InThe1stDegreeEnhanced.exe", "--version"])
assert list(download.parent.iterdir()) == [download]
env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_AUDIO_DRIVER="dummy", SDL_RENDER_DRIVER="software")


def run(*options):
    return subprocess.run([download, *options], env=env, cwd=folder, capture_output=True, timeout=30)


with tempfile.TemporaryDirectory(prefix="Two words ") as folder:
    first = run("--version")
    assert first.returncode == 0 and first.stdout == version, first
    root = Path(os.environ["LOCALAPPDATA"]) / "InThe1stDegreeEnhanced" / "Runtime"
    cache, = root.glob(version.decode().strip().split()[-1] + "-*")
    for item in payload.rglob("*"):
        if item.is_file():
            copy = cache / item.relative_to(payload)
            assert hashlib.sha256(copy.read_bytes()).digest() == hashlib.sha256(item.read_bytes()).digest(), item
    app = cache / "InThe1stDegreeEnhanced.exe"
    stamp = app.stat().st_mtime_ns
    second = run("--help")
    assert second.returncode == 0 and b"--gpu" in second.stdout, second
    assert app.stat().st_mtime_ns == stamp, "Relaunch replaced the cached application"
    model = cache / "character-redraw.dat"
    model.unlink()
    name = "test case é.iso"
    (Path(folder) / name).write_bytes(bytes(17 * 2048))
    invalid = run(name, "--snapshot", "unexpected.bmp")
    assert invalid.returncode == 1 and b"Invalid ISO 9660 volume descriptor" in invalid.stderr, invalid
    assert model.read_bytes() == (payload / model.name).read_bytes()
    assert list(download.parent.iterdir()) == [download]
    print("Verified single-file launch, cache reuse, complete payload, recovery, Unicode paths and exit status")
