# In the 1st Degree Enhanced player guide

[Start the game](#start-the-game) · [Investigate](#investigate-the-case) · [Trial](#go-to-trial) · [Achievements](#achievements) · [Controls](#controls) · [Saves](#save-and-resume) · [Graphics](#graphics-setup-and-settings) · [Sound](#music-and-sound) · [Troubleshooting](#troubleshooting)

## Start the game

Use the two original English CDs as ISO images or CUE/BIN pairs. You can mix the two formats.
The player reads the images directly, so leave them where you plan to keep them.

[Download the player](https://github.com/Shin-Aska/InThe1stDegreeEnhanced/releases) for your system. Choose one of the following packages.

### Windows x64

Double-click `InThe1stDegreeEnhanced-2.0.0-Windows-x64.exe`. The first launch puts the player, graphics helper and supporting files in a versioned folder under `%LOCALAPPDATA%\InThe1stDegreeEnhanced\Runtime`. Later launches reuse those files. Keep the downloaded EXE wherever you like.

Your [saved cases and settings](#save-and-resume) live separately. If a cached file is damaged, close the player, remove only the affected version’s runtime folder and open the downloaded EXE again.

### Linux AppImage

Make the AppImage executable in your file manager, or run these commands from the download folder.

```sh
chmod +x InThe1stDegreeEnhanced-2.0.0-x86_64.AppImage
./InThe1stDegreeEnhanced-2.0.0-x86_64.AppImage
```

If your system blocks FUSE mounting, run `./InThe1stDegreeEnhanced-2.0.0-x86_64.AppImage --appimage-extract-and-run`.

### Debian and RPM packages

| System | Command from the download folder |
| --- | --- |
| Debian 13 amd64 | `sudo apt install ./inthe1stdegreeenhanced_2.0.0_amd64.deb` |
| RPM desktops using DNF | `sudo dnf install ./inthe1stdegreeenhanced-2.0.0-1.x86_64.rpm` |

Open **In the 1st Degree Enhanced** from **Games** or run `inthe1stdegreeenhanced` after installation.
The AppImage and RPM need an x86-64 desktop with glibc 2.38 or later and libstdc++ with GLIBCXX_3.4.32. A desktop file portal or Zenity provides the file picker.

### First launch

1. If **Graphics setup** appears, choose a graphics processor or select **Automatic** for the system default. Leave **Remember my GPU choice** checked to skip setup next time, then click **Start game**.
2. Select both discs in either order. For an ISO, choose the `.iso` file. For a CUE/BIN pair, choose the `.cue` file and keep the BIN where the CUE sheet says it is.
3. Choose **Start new game** to watch the introduction and enter the office. **Skip to office** takes you straight to the investigation.

You can start with Disc 1 alone. The player looks beside it for `1STDEGREE2.iso` or `1STDEGREE2.cue`, trying the same format first.
If the second dialog opens, locate Disc 2 or cancel to explore the office. You’ll need Disc 2 when you go to trial.

The player remembers both paths. If you move the images, save your case first, use **File → Open discs** (**Ctrl+O**) to select the new locations, then press **Ctrl+L** and choose your save.

After 90 seconds at the title screen, the introduction plays automatically and returns to the title. Choose **Start new game** to continue into the office.

## Investigate the case

![Office with Ruby, Simon and Yvonne along the bottom and the case file on the right](images/office.png)

*In the 16:9 office, choose a witness along the bottom. Use the case file on the right to switch to tapes or documents.*

### Witnesses

Choose a witness and a topic to see the questions you can ask. You can return to **Witnesses** and switch people without losing your progress.

- Click the **speaker** to hear a question. You can switch previews or press **Esc** to stop listening without asking anything.
- Click the **text** to ask the question. If the preview is playing, the voice continues from the same point. If it finished, the witness answers immediately.
- Once you ask, skipping the response keeps your choice. Save before asking if you want to try another line of questioning.

![Ruby in her studio with the Gun topic and two questions](images/ruby-interview.png)

*Select **Gun** in Topics. Try the blue speaker beside a question, then click the wording when you’re ready to ask it.*

### Tapes and documents

Select a tape to play all its parts. **Play All** queues the collection. Click the picture or press **Esc** to stop playback and clear the queue.

Open a report under **Documents**. Drag the scroll bar, hold an arrow or use the mouse wheel.
**Up** and **Down** move one step, **Page Up** and **Page Down** move a page, and **Home** and **End** jump to the top or bottom.
Choose **Exit** in Classic or **Back to documents** in the other layouts to return to the list. Reading a report can help you choose questions, but it adds no points on its own.

## Go to trial

**Save before leaving the office** if you want to revisit your interviews. Keep both discs available through the end of the case.

1. Select **Go to trial** and confirm. Preview the predictions with the speaker buttons, then click the text of your prediction.
2. In your opening statement, choose how strongly to argue each motive. Make a choice in **both rows**, even if you leave a motive out. You can revise either row until you click **Done**.
3. Call a prosecution witness and ask questions. Choose **Done With Witness** to finish early. You can rest after your first regular witness. The judge can dismiss a weak case as soon as you rest, even with witnesses left to call.
4. If the defense calls a witness, **No Questions** declines cross-examination immediately. Once you ask a question, **Done With Witness** asks for confirmation.

Cases that reach the jury return to Disc 1 for the verdicts, reactions and news.
At **The End**, choose **Case results** or press **Esc** to see your score, replay the verdict or watch the credits.
If the judge dismissed the case, use **Replay ruling** on the results screen.

## Achievements

Open **View → Achievements** to pause play and see your collection. **Casework** tracks six milestones for interviews, testimony, predictions and scoring. **Verdicts** tracks six milestones for rulings and jury outcomes. You’ll need several endings to earn all 12.

Click the **Casework** or **Verdicts** tab, or switch between them with **Left** and **Right**. Click a row or use **Up**, **Down** and **Enter** to enlarge a portrait. **Left** and **Right** then browse all 12 portraits. **Esc** returns to the list, then closes it. Playback resumes only if it was running.

Locked portraits appear in grayscale. One witness stays hidden until you earn the achievement. The player reads the pictures from your discs, so if you see a disc number in a picture’s place, you can still check your progress.

A brief notice lists each new achievement after the scene finishes. Click it to open the collection. Skipping a scene keeps the choice. Previewing a question or replaying a verdict won't earn anything extra.

Only the final score in **Case results** counts. A score of 75 or higher earns **A Strong Case**. A score of 100 also earns **Perfect Score**, even if the jury returns a lesser verdict.

Starting a new case or loading an earlier save keeps your collection. Resuming a version 3 or 4 save credits the milestones in its history without replaying notices.

![Casework tab with six locked achievement portraits and separate Casework and Verdicts totals](images/achievements.png)

*The two tabs keep separate totals. A question mark hides the identity of the surprise witness.*

## Controls

Press **F1** or choose **View → Keyboard shortcuts** for a one-page guide with a tip for the current screen.
Click **Close** or press **F1** or **Esc** to return. Playback resumes only if it was running when you opened the guide.

![Keyboard shortcuts in a 4:3 window showing navigation, playback, files, picture settings, office and trial keys](images/shortcuts.png)

*The bottom line changes with the current screen. This example shows the tip for previewing a question.*

Click a control or move through the available choices with the arrow keys or **Tab** and press **Enter**.
In a menu, use the arrows to move between menus and commands. Press **Esc** to close it.

| During play | Action |
| --- | --- |
| **Ctrl+S** / **Ctrl+L** | Choose where to save or which case to load |
| **Ctrl+N** / **Ctrl+O** | Start a new case or open discs |
| **Alt+F** / **Alt+P** / **Alt+V** | Open File, Playback or View |
| **F5** / **F6** / **F7** / **F8** | Select Original, Soft, Smart Upscale or Neural Restoration |
| **F10** | Open Settings or cancel changes |
| **F11** | Switch between windowed and fullscreen play |
| **Space** | Pause or resume playback |
| **R** | Restart the current scene |
| **Skip**, click the picture, **Enter** or **Esc** | Skip the current part of a scene. A question and its answer count as one part. |
| **S** during a case scene | Skip the entire sequence and keep the choice |
| **Esc** outside playback | Cancel a prompt or go back |

| Where | Shortcut |
| --- | --- |
| Title screen | **S** starts the game, **L** opens the file picker and **Q** quits |
| Office | **W** or **1** opens Witnesses, **T** or **2** opens Tapes, **D** or **3** opens Documents |
| Office or interview | **G** or **F4** opens the trial confirmation |
| Courtroom | **C** finishes a witness or rests the prosecution when available |
| Results | **N** starts a new case |
| Media browser | **M** browses movies, **Ctrl+T** browses tapes and **F2** returns to the case |

The **View** menu also lists **Office** (**F2**), **Interviews** (**F3**) and **Courtroom** (**F4**).
During an investigation, **F2** and **F3** both return to the witness list.

## Save and resume

**File → Save case** (**Ctrl+S**) opens your system’s Save dialog. Choose a folder and keep the suggested date and time or type a name like `Before trial`. The player adds `.in1d` for you. Use a different name for each decision you want to revisit. You can keep as many files as you have space for.

**File → Load case** (**Ctrl+L**) opens a file picker. Choose any saved case, or press **L** at the title screen to open the same picker. The player remembers the folder of your last successful save or load. Canceling returns you to the current case with playback as you left it.

If you save during an answer, loading that file picks up at the next decision.
A preview alone leaves the question unasked. Saves retain your case history and report position. Movie timestamps and music positions reset.

If you played an earlier Enhanced or Rebuilt release, look for `case.in1d` in the shared data folder below. You can open it directly and save under a new name to keep the original.

| Platform | Default folder |
| --- | --- |
| Windows | `%APPDATA%\InThe1stDegreeRebuilt\Native\` |
| Linux | `~/.local/share/InThe1stDegreeRebuilt/Native/` or `$XDG_DATA_HOME/InThe1stDegreeRebuilt/Native/` if set |

| File | Contents |
| --- | --- |
| `case.in1d` | Single save from earlier releases, if present |
| `last-case.txt` | Path to the last case you saved or loaded with the file picker |
| `achievements.ini` | Achievements earned across all case saves on this computer under your user account |
| `discs.ini` | Paths to the two images |
| `view.ini` | Layout, filter, window mode, monitor and saved GPU choice |

Launch with `--resume` to open the last case directly. If you haven’t chosen a file yet, the player looks for `case.in1d`.
Use `--case-file "path/to/alternate.in1d" --resume` to open a specific save. For that session, **Ctrl+S** replaces the specified file and **Ctrl+L** reloads it without a file picker. This leaves the remembered path unchanged.

The player checks the case data on the discs, so you can switch between ISO and CUE/BIN copies of the same edition.

New cases use save format 4. Version 3 saves open directly, including cases with testimony after an early rest that older builds allowed you to undo.
Versions 1 and 2 use the prototype rules. Start a new case to use the current rules. Saves from the original Windows game are incompatible.

## Graphics setup and Settings

Press **F10** or click **Settings**. The game pauses while the panel is open.
**Save changes** applies the layout, filter, video mode and monitor immediately. **Cancel** or **Esc** discards your edits.
Playback resumes only if it was running when you opened the panel.

Use **Tab** or **Shift+Tab** to move between controls. **Space** opens a list or toggles a checkbox.
Use the arrows to highlight a choice, **Enter** to select it or **Esc** to close the list.
**Left** and **Right** cycle through a closed list. Outside a list, **Enter** saves unless **Cancel** or the Windows settings link has focus.

![Settings with Filter, Video mode, Monitor and Layout below the graphics processor selector](images/settings.png)

*Check the active GPU at the top right. Select a filter or layout, then choose **Save changes**.*

### Screen layout

Open **Settings** with **F10**, choose a **Layout**, then select **Save changes**.
The player remembers this choice separately from your saved case, filter and video mode.

| Layout | During a case |
| --- | --- |
| Classic (4:3) | Keeps the original playfield with the menu above it. This is the default. |
| Widescreen (fixed 16:9) | Places the case file beside the picture and interview questions below it. On a wider monitor, equal black margins keep this arrangement centered. |
| Adaptive | Fits the controls to the window. Narrow windows put navigation along the bottom. Ultrawide windows move interview topics and questions to the right. |

![Adaptive ultrawide interview with Topics and Questions stacked to the right of Ruby](images/ultrawide.png)

*On an ultrawide screen, Adaptive puts both lists beside the witness. Compare the [16:9 interview](#witnesses).*

On a 16:9 display the two widescreen options have the same arrangement. The sidebar stays the same width as you move between interviews, movies, documents and the courtroom.
During playback, **Space**, **R** and **Esc** appear beside their buttons. While a witness answers, you can still see the topic and the question you chose.
Narrower pictures are centered on black to preserve their original framing. In narrow Adaptive windows, navigation stays along the bottom throughout the case.
Adaptive uses the available width from 5:4 through 3440 × 1440 proportions. Beyond that range it centers the interface on black.
For example, on a 5120 × 1440 monitor, Adaptive uses the middle 3440 pixels and leaves 840 pixels on each side.

**Browse movies** and **Browse tapes** use the separate media browser. Press **F2** to return to the case layout.

### Picture settings

Press **F5–F8** during play to switch filters and save your preference. A brief label shows which filter is active.
Inside Settings, these keys select a filter for **Save changes**. **Cancel** discards the selection.

| Key | Filter | Effect | One-session option |
| --- | --- | --- | --- |
| **F5** | Original | Fits the original picture to the window with linear scaling | `--video original` |
| **F6** | Soft | Smooths small color differences and doubles video dimensions with a cubic filter | `--video soft` |
| **F7** | Smart Upscale (default) | Doubles video dimensions with FSRCNNX, reduces noise and refines recognized faces | `--video ai` |
| **F8** | Neural Restoration | Restores movies, photographs and portraits at up to 6× and smooths lettering and controls | `--video remastered` |

Both neural filters work offline. Only **Neural Restoration** changes still artwork and menus.
It can estimate texture in hair, clothing and scenery. To check a clue, pause with **Space** and press **F5** for **Original**.
Reports and diagrams use a separate enlargement method that preserves the source values. See [Neural Restoration](ai-remastered.md) for examples and limitations.

### Video mode and monitor

- **Windowed** lets you resize the window. On Wayland, drag the window to the monitor you want.
- **Borderless** fills the monitor at the desktop resolution.
- **Fullscreen** requests a matching fullscreen mode and falls back to **Borderless** if necessary.

**F11** toggles between **Windowed** and the last fullscreen style used in this session.
Under **Monitor**, **Automatic (current monitor)** follows the window. If you disconnect a saved monitor, the game uses the current display.

### Graphics processor

On a system with multiple GPUs, **Graphics setup** appears until you save a choice.
If the saved GPU goes missing, setup opens with **Automatic** selected. To pick again, clear **Remember my GPU choice** or launch with `--gpu ask`.

During play, **Settings** shows which GPU runs the neural filter. To switch GPUs, select one, check **Remember my GPU choice**, save your settings and your case, then restart the game.

- **Windows** — If **Driver override** appears, select **Open Windows Graphics Settings**. In the [runtime folder](#windows-x64), set `InThe1stDegreeEnhanced-Performance.exe` to high performance or `InThe1stDegreeEnhanced.exe` to power saving. Restart the game. Both programs share saves and settings. Identical adapters may appear as one option.
- **Linux** — The player detects GPUs through switcheroo-control or the kernel’s DRM interface and sets PRIME options for its own process. You can launch the game normally.

## Music and sound

FluidSynth plays the MIDI scores from the discs using [GeneralUser GS 2.0.3](https://github.com/mrbumpy409/GeneralUser-GS) by S. Christian Collins.
The movies and spoken questions use their recorded audio.

To change instruments, pass `--soundfont "path/to/bank.sf2"` or set `IN1D_SOUNDFONT`.
The command-line option takes priority, followed by the environment variable, the bundled bank, the Windows General MIDI bank where available and FluidSynth’s default bank.

## Command line

These examples use the installed Linux command. Substitute your own disc and save paths.
On Windows, use `.\InThe1stDegreeEnhanced-2.0.0-Windows-x64.exe` with the same arguments. For the AppImage, use `./InThe1stDegreeEnhanced-2.0.0-x86_64.AppImage`.

```sh
inthe1stdegreeenhanced 1STDEGREE1.iso --with-disc 1STDEGREE2.cue
inthe1stdegreeenhanced --case-file "alternate.in1d" --resume
inthe1stdegreeenhanced --list-gpus
inthe1stdegreeenhanced --gpu auto --video original
```

For a single session, replace `auto` with an ID from `--list-gpus`. Older shortcuts using `--with-cue` still work.
Run the player with `--help` for movie previews, snapshots and other options.

## Troubleshooting

| Symptom | What to check |
| --- | --- |
| The player asks for a disc again | Reconnect the drive. For a CUE/BIN pair, check that the CUE’s `FILE` entry matches the BIN path, including capitalization on Linux. |
| The discs contain different case data | Select one image of each disc from the same English edition. Renaming files doesn’t change their contents. |
| A neural filter switches to Soft | Both neural filters need OpenGL 3.3 and floating-point render targets. The game retries your saved filter on the next launch. |
| A scene pauses briefly or video stutters | The first picture can take longer while shaders compile or a short clip loads. For persistent stutter, try Smart Upscale, Soft or Original. |
| You can’t use the saved display settings | Close the player and rename `view.ini` in the [save folder](#save-and-resume). This resets graphics preferences and leaves the case intact. |
| Speech plays but the score is silent | Check the SoundFont path and remove any stale `IN1D_SOUNDFONT` override. The packaged bank is `soundfonts/GeneralUser-GS.sf2`. |

For edition details and differences from the original program, see the [disc profile](disc-profile.md). **It contains spoilers.**
