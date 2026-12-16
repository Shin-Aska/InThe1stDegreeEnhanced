# SPDX-License-Identifier: GPL-3.0-only
"""Shared native build, play and test commands for VS Code and CLion."""
import argparse
import os
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
WINDOWS = sys.platform == "win32"
HOST = "windows" if WINDOWS else "linux"
BUILD = ROOT / "build" / HOST
BUILD_TYPE = "RelWithDebInfo"
TASKS = ("build-windows", "build-linux", "run-windows", "run-linux", "test")


def run(*args):
    subprocess.run(args, cwd=ROOT, check=True)


def icon_python():
    binary = "Scripts/python.exe" if WINDOWS else "bin/python"
    # Reuse an existing development environment, or bootstrap the pinned icon tools.
    for folder in (ROOT / ".venv", ROOT / ".deps/icons"):
        if (folder / binary).is_file():
            return folder / binary
    venv = BUILD / "venv"
    python = venv / binary
    if not python.is_file():
        base = ["py", "-3.12"] if WINDOWS else [sys.executable]
        run(*base, "-m", "venv", venv)
    requirements = ROOT / "tools/requirements.txt"
    stamp = venv / "icon-requirements.txt"
    if not stamp.exists() or stamp.read_bytes() != requirements.read_bytes():
        run(python, "-m", "pip", "install", "-r", requirements)
        stamp.write_bytes(requirements.read_bytes())
    return python


def disc_directory():
    # CTest's original-media fixtures use the standard filenames in one folder.
    def complete(folder):
        try:
            names = {path.stem.lower() for path in folder.iterdir()
                     if path.suffix.lower() in (".cue", ".iso") and path.is_file()}
        except OSError:
            return False
        return {"1stdegree1", "1stdegree2"} <= names

    if value := os.environ.get("DISC_INSPECT_CUE_DIR"):
        folder = Path(value).expanduser().resolve()
        if not complete(folder):
            sys.exit(f"DISC_INSPECT_CUE_DIR needs 1STDEGREE1 and 1STDEGREE2 (.cue or .iso) in {folder}")
        return folder
    if complete(ROOT / "discs"):
        return ROOT / "discs"
    base = os.environ.get("APPDATA") if WINDOWS else os.environ.get("XDG_DATA_HOME") or Path.home() / ".local/share"
    if base:
        prefs = Path(base) / "InThe1stDegreeRebuilt/Native/discs.ini"
        if prefs.is_file():
            entries = dict(line.split("=", 1) for line in prefs.read_text(encoding="utf-8").splitlines() if "=" in line)
            first, second = (Path(entries.get(f"disc{n}", "")) for n in (1, 2))
            if first.is_absolute() and first.parent == second.parent and complete(first.parent):
                return first.parent
    return None


def build(discs):
    python = icon_python()
    bank = os.environ.get("IN1D_GENERALUSER_DIR")
    if WINDOWS:
        # The release script sets up MSVC and the verified media SDKs in its own process.
        deps = ROOT / ".deps" if (ROOT / ".deps/sdl").is_dir() else ROOT / "build/deps"
        options = ["-Python", python, "-BuildDir", BUILD, "-DependencyDir", deps,
                   "-BuildType", BUILD_TYPE, "-BuildOnly"]
        if discs:
            options.extend(["-CueDirectory", discs])
        if bank:
            options.extend(["-BankDirectory", bank])
        # Windows PowerShell must load its own modules even when the IDE inherited PowerShell 7's path.
        env = os.environ.copy()
        env.pop("PSMODULEPATH", None)
        subprocess.run(["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File",
                        "tools/build-windows.ps1", *options], cwd=ROOT, env=env, check=True)
    else:
        options = [f"-DIN1D_GENERALUSER_DIR={bank}"] if bank else []
        run("cmake", "-S", ROOT, "-B", BUILD, "-G", "Ninja", f"-DCMAKE_BUILD_TYPE={BUILD_TYPE}",
            "-DBUILD_TESTING=ON", f"-DPython3_EXECUTABLE={python}",
            f"-DDISC_INSPECT_CUE_DIR={discs or ''}", *options)
        run("cmake", "--build", BUILD, "--parallel", os.environ.get("CMAKE_BUILD_PARALLEL_LEVEL") or "4")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("task", choices=TASKS)
    task = parser.parse_args().task
    if sys.platform not in ("win32", "linux") or (task != "test" and not task.endswith("-" + HOST)):
        parser.error("Use a Windows task on Windows or a Linux task on Linux. Tests use the current host.")
    discs = disc_directory()
    print(f"Building for {HOST} in {BUILD}", flush=True)
    build(discs)
    if task.startswith("run-"):
        player = BUILD / ("InThe1stDegreeEnhanced.exe" if WINDOWS else "inthe1stdegreeenhanced")
        # Pass the IDE console explicitly so the Windows GUI player can report startup errors.
        subprocess.run([player], cwd=ROOT, stdout=sys.stdout, stderr=sys.stderr, check=True)
    elif task == "test":
        if not discs:
            print("Running media-free tests only. Set DISC_INSPECT_CUE_DIR to enable the disc tests.", flush=True)
        # Use the same CTest that configured the build, including Visual Studio's bundled copy.
        cache = (BUILD / "CMakeCache.txt").read_text(encoding="utf-8")
        ctest = next(line.split("=", 1)[1] for line in cache.splitlines() if line.startswith("CMAKE_CTEST_COMMAND:"))
        run(ctest, "--test-dir", BUILD, "--output-on-failure", "--no-tests=error")


if __name__ == "__main__":
    try:
        main()
    except subprocess.CalledProcessError as error:
        sys.exit(error.returncode)
    except OSError as error:
        sys.exit(str(error))
