# Building from source

[![Build and package](https://github.com/Shin-Aska/InThe1stDegreeEnhanced/actions/workflows/build.yml/badge.svg)](https://github.com/Shin-Aska/InThe1stDegreeEnhanced/actions/workflows/build.yml)

[Back to the README](../README.md) · [Windows](#windows-x64) · [Debian](#debian-13-amd64) · [Editor setup](#vs-code-and-clion) · [Tests](#test-with-your-discs) · [Release checks](#release-checks)

To play without compiling the project, download a package from [Releases](https://github.com/Shin-Aska/InThe1stDegreeEnhanced/releases).
For a development build, open a successful [Actions run](https://github.com/Shin-Aska/InThe1stDegreeEnhanced/actions/workflows/build.yml) and download the **Windows-x64** or **Debian-13-amd64** artifact.

Build from the repository root with a C++20 compiler, CMake 3.22 or later, SDL 3.2 or later, FFmpeg and FluidSynth.
The build uses Python 3.10 or later to generate the icons, fallback fonts and embedded shader.
The packaged player runs without Python. To build with a cached instrument bank, see [SoundFont](#soundfont) before configuring.

## Windows x64

Use Visual Studio 2022 with **Desktop development with C++**, the Windows SDK, CMake tools and Ninja. You also need Git for Windows with Git Bash and Python 3.12 with the `py` launcher. Run these commands in PowerShell from a short checkout path.

```powershell
py -3.12 -m venv .venv
.\.venv\Scripts\python.exe -m pip install -r tools/requirements.txt
powershell -NoProfile -ExecutionPolicy Bypass -File tools/build-windows.ps1 -Python .\.venv\Scripts\python.exe
.\build\InThe1stDegreeEnhanced.exe
```

The [build script](../tools/build-windows.ps1) verifies the dependency archives, builds the FFmpeg and FluidSynth DLLs, runs CTest and writes the ZIP to `build/packages/`.
It reuses `build/deps/` on subsequent builds. Use `-DependencyDir` to select a fresh cache when upgrading libraries.

## Debian 13 amd64

```sh
sudo apt-get update
sudo apt-get install build-essential cmake ninja-build python3-venv ca-certificates dpkg-dev file \
  libsdl3-dev libavcodec-dev libavformat-dev libavutil-dev libswresample-dev libswscale-dev libfluidsynth-dev
python3 -m venv .venv
.venv/bin/python -m pip install -r tools/requirements.txt
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DPython3_EXECUTABLE="$PWD/.venv/bin/python"
cmake --build build --parallel 4
ctest --test-dir build --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -B build/packages
./build/inthe1stdegreeenhanced
```

## SoundFont

By default, [CMake](../cmake/GeneralUserGS.cmake) downloads GeneralUser GS 2.0.3 and verifies the bank and license against their SHA-256 checksums. To reuse a local copy, put `GeneralUser-GS.sf2` and `LICENSE.txt` in one directory.

| Build method | How to specify the directory |
| --- | --- |
| CMake | Add `-DIN1D_GENERALUSER_DIR=/path/to/cache` when configuring. |
| Windows script | Pass `-BankDirectory "D:\SoundFonts"`. |
| Editor tasks | Set the `IN1D_GENERALUSER_DIR` environment variable. |

To omit the bank and its download, configure CMake with `-DIN1D_BUNDLE_GENERALUSER=OFF`. See [music and sound](playing.md#music-and-sound) for playback options.

## VS Code and CLion

After setting up the native dependencies, open the repository root. Both editors use [tools/tasks.py](../tools/tasks.py).
The **Build** and **Run** tasks use `RelWithDebInfo` in `build/windows/` or `build/linux/`. **Run all tests** rebuilds for the current host and runs CTest.

- **VS Code** — Choose **Run Windows** in [Run and Debug](../.vscode/launch.json) and press **F5**, or use [Terminal → Run Task](../.vscode/tasks.json) on either platform. For breakpoints, use the [C/C++ extension](https://marketplace.visualstudio.com/items?itemName=ms-vscode.cpptools) with **Debug Windows (C++)** or **Run Linux** with GDB.
- **CLion** — Choose a [run configuration](../.run) with the bundled Shell Script plugin enabled. The shared test configuration calls `python` on both platforms. On Linux, launch CLion from an activated virtual environment if only `python3` is on your path.

The runner uses `python` on Windows and `python3` on Linux. It reuses a prepared `.venv` or `.deps/icons` environment. Otherwise it creates one under the build directory and installs the pinned [icon tools](../tools/requirements.txt).

## Test with your discs

The seven default tests run without game media. They cover synthetic disc images, startup, icons, settings, save files, courtroom rules and the video fallback.
For all 25 tests, put both images in one directory with the names `1STDEGREE1` and `1STDEGREE2`, each ending in `.iso` or `.cue`.
The tests prefer CUE when both formats exist for a disc.

- On Windows, add `-CueDirectory "D:\Games\Discs"` to the build script command.
- On Linux, add `-DDISC_INSPECT_CUE_DIR=/path/to/discs` to the CMake configure command, then rebuild and rerun CTest.
- Editor tasks check `DISC_INSPECT_CUE_DIR`, then the ignored `discs/` folder, then the player’s saved locations if both images share a directory.

The build also produces `disc-inspect`. Run it with `--help` for commands to inspect a volume, list files or check a file’s digest. It stays out of player packages.

## Release checks

Run `build/test-video-filter --gpu` on Linux or `.\build\test-video-filter.exe --gpu` on Windows to exercise the neural filters with OpenGL 3.3. For the full Linux checks, adjust the build directory and disc paths below. The artwork review needs a working graphics context.

```sh
build_dir=build
first=discs/1STDEGREE1.iso
second=discs/1STDEGREE2.iso
"$build_dir/test-video-filter" --gpu "$first" "$second"
"$build_dir/test-story-player" "$first" "$build_dir/reply-review" \
  --test-replies "$second" tests/reply_routes.txt --review-art
"$build_dir/test-movie_timing" "$first" "$second" --all > "$build_dir/movie-timing.txt"
```

The [artwork review](ai-remastered.md#check-the-filters-and-controls) compares controls and playback position at 1,041 points across [347 replies](../tests/reply_routes.txt).
It writes `reply-review/art.csv` in the build directory. Adding `--capture` writes 2,082 BMPs, about 8.3 GB in the Linux run.
The [full decode](disc-profile.md#full-decode-and-scene-captures) writes one row per movie to `movie-timing.txt`.

## Releases

[GitHub Actions](../.github/workflows/build.yml) builds and tests both packages on pull requests, pushes to `main`, manual runs and `v*` tags. Each artifact includes the matching project source. The Windows artifact also includes library sources.

1. Set the project version in [CMakeLists.txt](../CMakeLists.txt). Check the built player with `--version`.
2. Push a matching `vX.Y.Z` tag on the release commit. Once both builds pass, the workflow checks the package names, compares the source archives, writes `SHA256SUMS` and creates a draft release.
3. Review the draft and run the [local disc checks](#release-checks) before publishing.
