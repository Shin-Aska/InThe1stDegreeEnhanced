<img align="right" src="packaging/inthe1stdegree.svg" alt="A gold 1° above the Golden Gate Bridge" width="100">

# In the 1st Degree Enhanced

Play *In the 1st Degree* with a native 64-bit player for Windows and Linux. As the prosecutor, interview witnesses, review the evidence and take your case to trial.

**You’ll need both discs from the original English edition.** The player reads ISO images and CUE/BIN pairs directly, in any combination. No mounting or emulator required.

## Get started

[Download the player from Releases](https://github.com/Shin-Aska/InThe1stDegreeEnhanced/releases).

| Platform | How to start |
| --- | --- |
| Windows x64 | Download the single `-Windows-x64.exe` and double-click it. The player unpacks its files into your user profile on first launch. |
| Linux AppImage | Make the `.AppImage` executable, then run it. [AppImage instructions](docs/playing.md#linux-appimage) |
| Debian 13 amd64 | In the download folder, run `sudo apt install ./inthe1stdegreeenhanced_*_amd64.deb`. Launch from **Games** or run `inthe1stdegreeenhanced`. |
| Linux RPM | Install the `.x86_64.rpm` with your distribution’s package manager. Launch from **Games**. |

The AppImage and RPM target x86-64 desktops with glibc 2.38 or newer and libstdc++ with GLIBCXX_3.4.32.

1. If **Graphics setup** appears, choose **Automatic** or select a GPU, then click **Start game**.
2. Select the `.iso` or `.cue` file for each disc in either order. Keep each BIN where its CUE sheet expects it.
3. Choose **Start new game** for the introduction or **Skip to office** to start interviewing witnesses.

![Ruby in her studio with the case file on the right and two questions about the gun below the picture](docs/images/ruby-interview.png)

*Ruby’s interview in the Adaptive layout at 16:9 with Neural Restoration enabled. Click a speaker to preview a question or click the text to ask it.*

## During a case

- **F1** opens the keyboard guide with a tip for the current screen.
- **Ctrl+S** saves a named `.in1d` file. **Ctrl+L** opens a saved case.
- **F5–F8** switch between Original, Soft, Smart Upscale and Neural Restoration. Press **Space** to compare a paused frame.
- **F10** opens Settings. Choose Classic 4:3, fixed 16:9 or Adaptive, which also supports ultrawide displays.

## Guides

- [Player guide](docs/playing.md) covers interviews, trial, [saves](docs/playing.md#save-and-resume), [12 achievements](docs/playing.md#achievements) and [troubleshooting](docs/playing.md#troubleshooting).
- [Neural Restoration](docs/ai-remastered.md) explains the offline filters and their limits.
- [Building from source](docs/building.md) covers Windows and Debian builds, editor setup, tests and packaging.
- [Disc profile](docs/disc-profile.md) documents the case rules and test routes. **Contains spoilers.**

## License

The player code, build scripts and original icon use [GPL-3.0-only](LICENSE). The game and artwork shown in the screenshot belong to their respective owners. See [third-party notices](THIRD_PARTY.md) for credits and licenses.
