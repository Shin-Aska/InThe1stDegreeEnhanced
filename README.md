<img align="right" src="packaging/inthe1stdegree.svg" alt="A gold 1° above the Golden Gate Bridge" width="112">

# In the 1st Degree Enhanced

[![Build and package](https://github.com/Shin-Aska/InThe1stDegreeEnhanced/actions/workflows/build.yml/badge.svg)](https://github.com/Shin-Aska/InThe1stDegreeEnhanced/actions/workflows/build.yml)

Play the original two-CD English edition of *In the 1st Degree* on Windows or Linux.
As the prosecutor, you interview witnesses, review tapes and documents, and decide which evidence to present at trial.
Your questions and opening statement can change the verdict and the closing news.

**You’ll need your own game discs.** The native player reads ISO images and CUE/BIN pairs directly, in any combination.
There’s no need to mount the images, install the original Windows game or run an emulator.

## Play

Download the player from [Releases](https://github.com/Shin-Aska/InThe1stDegreeEnhanced/releases).
Development builds are available as **Windows-x64** and **Debian-13-amd64** artifacts in successful [Actions runs](https://github.com/Shin-Aska/InThe1stDegreeEnhanced/actions/workflows/build.yml).

| Platform | How to start |
| --- | --- |
| Windows x64 | Extract the ZIP ending in `-Windows-x64.zip` and run `InThe1stDegreeEnhanced.exe` from the extracted folder. Keep the other files alongside it. |
| Debian 13 amd64 | In the download folder, run `sudo apt install ./inthe1stdegreeenhanced_*_amd64.deb`. Launch from **Games** or run `inthe1stdegreeenhanced`. |

1. If **Graphics setup** appears, choose a GPU or select **Automatic** to use the system default. Click **Start game**.
2. Select the `.iso` or `.cue` file for each disc in either order. Keep each BIN with its CUE sheet. If you open Disc 1 alone, the player looks for `1STDEGREE2.iso` or `1STDEGREE2.cue` beside it. You can locate Disc 2 later at trial.
3. Choose **Start new game** for the introduction or **Skip to office** to start investigating.
4. Open **Witnesses** and choose a person and a topic. Click the speaker to hear a question or the text to ask it.

Press **F1** or choose **View → Keyboard shortcuts** for a one-page guide. Close it with **Esc** or **F1** to return to the same point in the case.

Press **Ctrl+S** to choose a folder and name for your `.in1d` save. Use a new name to keep a separate case at any decision.
Press **Ctrl+L** to [load a saved case](docs/playing.md#save-and-resume). To change disc locations, use **File → Open discs**.

Open **View → Achievements** to see [12 achievements](docs/playing.md#achievements) across **Casework** and **Verdicts**. Progress carries over as you try different cases and endings.

### Picture settings

Open **F10 → Layout** to choose [Classic, fixed 16:9 or Adaptive](docs/playing.md#screen-layout). Classic is the default. Adaptive moves the interview controls beside the scene on ultrawide displays.

Press **F5–F8** to change the filter immediately and remember your choice. Pause with **Space** to compare the same frame.
You can also choose a **Filter** in Settings and select **Save changes**.

| Key | Filter | What changes |
| --- | --- | --- |
| **F5** | Original | Scales the disc image to fit the window. Use it to check a clue or expression. |
| **F6** | Soft | Smooths video and doubles its dimensions without a neural filter. |
| **F7** | Smart Upscale (default) | Doubles the width and height of each video frame, reduces noise and refines recognized faces. |
| **F8** | Neural Restoration | Enlarges movies and photographs up to 6×, adds detail to tracked characters and smooths menus. Printed evidence uses a separate 2× filter that preserves the source values. |

Both neural filters work offline. If the GPU lacks OpenGL 3.3 or floating-point render targets, the player uses **Soft**.
Restart the player to switch GPUs.

- The [player guide](docs/playing.md) covers controls, saves, sound, trial procedure and troubleshooting.
- [Neural Restoration](docs/ai-remastered.md) explains how the filters work, which details they estimate and how to [measure playback](docs/ai-remastered.md#measure-playback).
- The [disc profile](docs/disc-profile.md) documents the English release, case rules and test routes. **Contains spoilers.**

## Building from source

Build from the repository root with a C++20 compiler, CMake 3.22 or later, SDL 3.2 or later, FFmpeg and FluidSynth.
The build uses Python 3.10 or later to generate the icons, fallback fonts and embedded shader.
The packaged player runs without Python. To build with a cached instrument bank, see [SoundFont](#soundfont) before configuring.

### Windows x64

Use Visual Studio 2022 with **Desktop development with C++**, the Windows SDK, CMake tools and Ninja. You also need Git for Windows with Git Bash and Python 3.12 with the `py` launcher. Run these commands in PowerShell from a short checkout path.

```powershell
py -3.12 -m venv .venv
.\.venv\Scripts\python.exe -m pip install -r tools/requirements.txt
powershell -NoProfile -ExecutionPolicy Bypass -File tools/build-windows.ps1 -Python .\.venv\Scripts\python.exe
.\build\InThe1stDegreeEnhanced.exe
```

The [build script](tools/build-windows.ps1) verifies the dependency archives, builds the FFmpeg and FluidSynth DLLs, runs CTest and writes the ZIP to `build/packages/`.
It reuses `build/deps/` on subsequent builds. Use `-DependencyDir` to select a fresh cache when upgrading libraries.

### Debian 13 amd64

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

### SoundFont

By default, [CMake](cmake/GeneralUserGS.cmake) downloads GeneralUser GS 2.0.3 and verifies the bank and license against their SHA-256 checksums. To reuse a local copy, put `GeneralUser-GS.sf2` and `LICENSE.txt` in one directory.

| Build method | How to specify the directory |
| --- | --- |
| CMake | Add `-DIN1D_GENERALUSER_DIR=/path/to/cache` when configuring. |
| Windows script | Pass `-BankDirectory "D:\SoundFonts"`. |
| Editor tasks | Set the `IN1D_GENERALUSER_DIR` environment variable. |

To omit the bank and its download, configure CMake with `-DIN1D_BUNDLE_GENERALUSER=OFF`. See [music and sound](docs/playing.md#music-and-sound) for playback options.

### VS Code and CLion

After setting up the native dependencies, open the repository root. Both editors use [tools/tasks.py](tools/tasks.py).
The **Build** and **Run** tasks use `RelWithDebInfo` in `build/windows/` or `build/linux/`. **Run all tests** rebuilds for the current host and runs CTest.

- **VS Code** — Choose **Run Windows** in [Run and Debug](.vscode/launch.json) and press **F5**, or use [Terminal → Run Task](.vscode/tasks.json) on either platform. For breakpoints, use the [C/C++ extension](https://marketplace.visualstudio.com/items?itemName=ms-vscode.cpptools) with **Debug Windows (C++)** or **Run Linux** with GDB.
- **CLion** — Choose a [run configuration](.run) with the bundled Shell Script plugin enabled. The shared test configuration calls `python` on both platforms. On Linux, launch CLion from an activated virtual environment if only `python3` is on your path.

The runner uses `python` on Windows and `python3` on Linux. It reuses a prepared `.venv` or `.deps/icons` environment. Otherwise it creates one under the build directory and installs the pinned [icon tools](tools/requirements.txt).

### Test with your discs

The seven default tests run without game media. They cover synthetic disc images, startup, icons, settings, save files, courtroom rules and the video fallback.
For all 25 tests, put both images in one directory with the names `1STDEGREE1` and `1STDEGREE2`, each ending in `.iso` or `.cue`.
The tests prefer CUE when both formats exist for a disc.

- On Windows, add `-CueDirectory "D:\Games\Discs"` to the build script command.
- On Linux, add `-DDISC_INSPECT_CUE_DIR=/path/to/discs` to the CMake configure command, then rebuild and rerun CTest.
- Editor tasks check `DISC_INSPECT_CUE_DIR`, then the ignored `discs/` folder, then the player’s saved locations if both images share a directory.

The build also produces `disc-inspect`. Run it with `--help` for commands to inspect a volume, list files or check a file’s digest. It stays out of player packages.

#### Release checks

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

The [artwork review](docs/ai-remastered.md#check-the-filters-and-controls) compares controls and playback position at 1,041 points across [347 replies](tests/reply_routes.txt).
It writes `reply-review/art.csv` in the build directory. Adding `--capture` writes 2,082 BMPs, about 8.3 GB in the Linux run.
The [full decode](docs/disc-profile.md#full-decode-and-scene-captures) writes one row per movie to `movie-timing.txt`.

## Releases

[GitHub Actions](.github/workflows/build.yml) builds and tests both packages on pull requests, pushes to `main`, manual runs and `v*` tags. Each artifact includes the matching project source. The Windows artifact also includes library sources.

To prepare a release, update the version in [CMakeLists.txt](CMakeLists.txt) and push a matching `vX.Y.Z` tag on that commit. After both builds pass, the workflow checks the package names and source archives, writes `SHA256SUMS` and creates a draft release. Review the draft and run the [local disc checks](#release-checks) before publishing.

## License

The player code, build scripts and original icon use [GPL-3.0-only](LICENSE). Game media is separate. See [third-party notices](THIRD_PARTY.md) for library sources, licenses and SoundFont terms.
