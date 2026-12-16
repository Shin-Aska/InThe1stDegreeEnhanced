<img align="right" src="packaging/inthe1stdegree.svg" alt="A gold 1° above the Golden Gate Bridge" width="112">

# In the 1st Degree Enhanced

[![Build and package](https://github.com/Shin-Aska/InThe1stDegreeEnhanced/actions/workflows/build.yml/badge.svg)](https://github.com/Shin-Aska/InThe1stDegreeEnhanced/actions/workflows/build.yml)

A native C++20 and SDL3 player for the original two English **In the 1st Degree** CDs. Investigate the case, interview witnesses, examine tapes and documents, then try the case through the verdict and closing news.

**Bring your own game discs.** The player reads standalone ISO images and CUE/BIN pairs directly. You can use either format for each disc. It needs no mounted drives, Windows 3.1 installation, Win16 runtime or DOSBox. The game data is separate from the player.

## Play

1. Get the Windows x64 ZIP or Debian 13 amd64 package from [Releases](https://github.com/Shin-Aska/InThe1stDegreeEnhanced/releases). For development builds, open a successful [Actions run](https://github.com/Shin-Aska/InThe1stDegreeEnhanced/actions/workflows/build.yml) and download the artifact for your system.
2. On Windows, extract the player ZIP and open `InThe1stDegreeEnhanced.exe` in the extracted folder. Keep its DLLs and `soundfonts` folder together. On Debian, run `sudo apt install ./inthe1stdegreeenhanced_*_amd64.deb` in the download folder and launch it from Games.
3. On first launch, select both discs or just Disc 1. For an ISO, select the `.iso` file. For CUE/BIN, select the `.cue` file and keep its BIN beside it. The player looks for `1STDEGREE2.iso` or `1STDEGREE2.cue` beside Disc 1, remembers both locations and loads Disc 2 at trial. Use **File → Open discs** to change them.
4. Choose **Start new game** for the introduction or **Skip to office** to begin investigating.

Choose **Original**, **Soft**, **Smart Upscale** or **Neural Restoration** under **View**, even while paused. Smart Upscale is the default. Both neural modes automatically reduce video noise and refine recognized faces. [Neural Restoration](docs/ai-remastered.md) also restores still photographs, portraits, scenery and the game interface directly from the two discs. Document enlargement preserves every source pixel. No replacement artwork or movies are required. Both neural filters run offline and fall back to Soft when OpenGL 3.3 or floating-point render targets are unavailable. The game remembers your visual mode and fullscreen choice across launches.

The [player guide](docs/playing.md) covers controls, saves, music and trial procedure. Saves from the native Rebuilt preview stay in the same folder. The [disc profile](docs/disc-profile.md) describes supported data, known differences and test routes. It contains spoilers.

## Building from source

Build from the repository root. CMake downloads and checks GeneralUser GS 2.0.3 at configure time. To use an offline copy, set `-DIN1D_GENERALUSER_DIR=/path/to/cache` with `GeneralUser-GS.sf2` and its `LICENSE.txt` in that folder. To omit the download and bank, set `-DIN1D_BUNDLE_GENERALUSER=OFF` when configuring CMake. The SVG in `packaging/` generates the Windows, Linux and SDL window icons.

### VS Code and CLion

Open the folder containing `CMakeLists.txt`. Both editors share [the same build and test runner](tools/tasks.py).

* **VS Code on Windows** — Open **Run and Debug** (Ctrl+Shift+D), select **Run Windows** and press **F5**. The [launch configuration](.vscode/launch.json) uses the built-in JavaScript Debug Terminal to build and start the native player. It works without a C++ debugger. To run directly from the task list, choose **Terminal → Run Task → Run Windows**.
* **Native debugging in VS Code** — Install the recommended [C/C++ extension](https://marketplace.visualstudio.com/items?itemName=ms-vscode.cpptools) and choose **Debug Windows (C++)** for breakpoints, or **Run Linux** with GDB on Linux. Both build the game first.
* **CLion** — Use the **Run** configuration selector with the bundled Shell Script plugin enabled.

| Task | Action |
| --- | --- |
| Build Windows | Compile with MSVC and Ninja in `build/windows` |
| Build Linux | Compile with CMake and Ninja in `build/linux` |
| Run Windows | Refresh the Windows build and launch `InThe1stDegreeEnhanced.exe` |
| Run Linux | Refresh the Linux build and launch `inthe1stdegreeenhanced` |
| Run all tests | Refresh the current platform's build and run CTest with failure output |

Choose the task for the OS running the editor or its remote workspace. Editor builds use `RelWithDebInfo` for optimized playback with debug symbols. Release packaging uses `Release`.

Install the native dependencies below first. Windows needs `python` on PATH and the Python 3.12 launcher. Linux uses `python3`. For the shared CLion test command, make `python` available on Linux by activating the virtual environment or installing `python-is-python3` on Debian. The runner reuses a prepared `.venv` or creates its own icon environment in the build folder. Set `IN1D_GENERALUSER_DIR` in the editor environment to use a local SoundFont cache.

**Run all tests** automatically includes the original-disc tests when the player has remembered both discs in one folder under the standard names `1STDEGREE1` and `1STDEGREE2`, each with a `.cue` or `.iso` extension. You can also put the disc files in the ignored `discs/` folder or set `DISC_INSPECT_CUE_DIR` in the editor environment. Without a matching pair, the runner reports that only the media-free tests are enabled. Run tasks use the player's normal disc picker and saved preferences.

### Windows x64

Install Visual Studio 2022 with **Desktop development with C++**, the Windows SDK, CMake tools and Ninja, plus Git for Windows and Python 3.12. Run in PowerShell from a short checkout path. The script checks the SHA-256 of every SDK and dependency archive, builds shared FFmpeg and FluidSynth libraries, then builds, tests and packages the player.

```powershell
py -3.12 -m venv .venv
.\.venv\Scripts\python.exe -m pip install -r tools/requirements.txt
powershell -NoProfile -ExecutionPolicy Bypass -File tools/build-windows.ps1 -Python .\.venv\Scripts\python.exe
.\build\InThe1stDegreeEnhanced.exe
```

The first build takes longer because it compiles the media libraries. The resulting ZIP is in `build/packages/`. The default dependency cache is `build/deps/`. Use a fresh build directory when dependency versions change.

### Debian 13 amd64

```sh
sudo apt-get update
sudo apt-get install build-essential cmake ninja-build python3-venv ca-certificates dpkg-dev file \
  libsdl3-dev libavcodec-dev libavformat-dev libavutil-dev libswresample-dev libswscale-dev libfluidsynth-dev
python3 -m venv .venv
.venv/bin/pip install -r tools/requirements.txt
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DPython3_EXECUTABLE="$PWD/.venv/bin/python"
cmake --build build --parallel
ctest --test-dir build --output-on-failure
cpack --config build/CPackConfig.cmake -B build/packages
./build/inthe1stdegreeenhanced
```

### Test with your discs

The default tests cover synthetic ISO and CUE/BIN discs, mixed-format disc selection, player startup, icon generation, checkpoint writing and legacy rules. To enable the full suite, pass `-CueDirectory "D:\Games\Discs"` to the Windows build script or add `-DDISC_INSPECT_CUE_DIR=/path/to/discs` to the Linux configure command. Include both English discs with the standard filenames above. If both formats exist for one disc, the tests use its CUE. Rebuild before running CTest. Test outputs and snapshots belong in the build directory.

The `disc-inspect` command-line tool is built alongside the player. Run `disc-inspect --help` for usage. It is a development tool and stays out of player packages.

On a machine with OpenGL 3.3, run `build/test-video-filter --gpu` (Windows `build\test-video-filter.exe --gpu`) to exercise the neural filters, denoising and frame history. The normal headless test covers the Soft fallback.

## Releases

[GitHub Actions](.github/workflows/build.yml) builds and tests both platforms on pull requests, pushes to `main` and manual runs. Each artifact includes the player package and matching project source. The Windows artifact also includes the source for the three shared libraries.

To prepare a release, update the project version in `CMakeLists.txt`, then push a matching `vX.Y.Z` tag on that commit. Once both builds pass, the workflow verifies versions and source contents, computes SHA-256 checksums and creates a **draft** release. Review the draft and the full local disc tests before publishing.

## License

The player code, build scripts and original icon are licensed under [GPL-3.0-only](LICENSE). This independent project includes no original game media. The game and third-party components retain their own terms. See [third-party notices](THIRD_PARTY.md) for library versions, source archives and the separate SoundFont license.
