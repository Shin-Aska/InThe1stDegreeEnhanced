# SPDX-License-Identifier: GPL-3.0-only
"""Smoke test the actual player and all generated icon sizes without game data."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from PIL import Image

player, icons = map(Path, sys.argv[1:3])
with Image.open(icons / "inthe1stdegree.ico") as icon:
    sizes = {16, 20, 24, 32, 40, 48, 64, 128, 256}
    assert icon.ico.sizes() == {(s, s) for s in sizes}
    for size in sizes:
        icon.ico.getimage((size, size)).load()
    with Image.open(icons / "inthe1stdegree.png") as png:
        assert png.size == (256, 256)
        assert png.convert("RGBA").tobytes() == icon.convert("RGBA").tobytes()

env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_AUDIO_DRIVER="dummy", SDL_RENDER_DRIVER="software")
with tempfile.TemporaryDirectory() as folder:
    def launch(*args):
        return subprocess.run([player, *args], env=env, cwd=folder, capture_output=True, timeout=20)

    version = launch("--version")
    assert version.returncode == 0 and version.stdout.startswith(b"In the 1st Degree Enhanced "), version
    if len(sys.argv) > 3:
        assert version.stdout.strip() == f"In the 1st Degree Enhanced {sys.argv[3]}".encode(), version

    help_result = launch("--help")
    assert help_result.returncode == 0 and b"--with-cue" in help_result.stdout, help_result
    assert b"--with-disc" in help_result.stdout and b"disc.iso" in help_result.stdout
    assert b"--video" in help_result.stdout
    assert b"--gpu" in help_result.stdout and b"--list-gpus" in help_result.stdout
    devices = launch("--list-gpus")
    assert devices.returncode == 0 and b"auto\tSystem default" in devices.stdout, devices
    invalid_gpu = launch("--gpu", "bad device")
    assert invalid_gpu.returncode == 1 and b"--list-gpus" in invalid_gpu.stderr, invalid_gpu
    if os.name == "nt":
        performance = player.with_name("InThe1stDegreeEnhanced-Performance.exe")
        result = subprocess.run([performance, "--help"], cwd=folder, env=env, capture_output=True, timeout=20)
        assert result.returncode == 0 and b"--gpu" in result.stdout, result
        image = performance.read_bytes()
        assert b"NvOptimusEnablement" in image and b"AmdPowerXpressRequestHighPerformance" in image
    assert b"--no-denoise" not in help_result.stdout and b"--no-face-detail" not in help_result.stdout
    assert b"ai = Smart Upscale" in help_result.stdout and b"remastered = Neural Restoration" in help_result.stdout
    invalid = launch("--video", "unknown")
    assert invalid.returncode == 1 and b"original, soft, ai or remastered" in invalid.stderr, invalid
    # Opening the image happens after SDL creates its hidden window and software renderer.
    bad_cue = Path(folder) / "broken.cue"
    bad_cue.write_text("REM empty disc\n", encoding="ascii")
    failure = launch("--no-denoise", "--no-face-detail", bad_cue, "--snapshot", "unexpected.bmp")
    assert failure.returncode == 1, failure
    assert b"CUE sheet must contain FILE, TRACK, and INDEX 01" in failure.stderr, failure
    bad_iso = Path(folder) / "broken.ISO"
    bad_iso.write_bytes(bytes(17 * 2048))
    failure = launch(bad_iso, "--snapshot", "unexpected.bmp")
    assert failure.returncode == 1 and b"Invalid ISO 9660 volume descriptor" in failure.stderr, failure
    assert not (Path(folder) / "unexpected.bmp").exists()
