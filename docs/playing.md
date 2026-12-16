# In the 1st Degree Enhanced

## Start the game

Supply both original English discs as standalone ISO images or CUE/BIN pairs. You can mix formats. Select the `.iso` file directly, or select the `.cue` file and keep its BIN beside it. The player reads the files without mounting or extracting them.

* **Windows** — Extract the ZIP and run `InThe1stDegreeEnhanced.exe`. Keep the DLLs and the `soundfonts` directory beside the player.
* **Debian 13 on x86-64** — From the package directory, run `sudo apt install ./inthe1stdegreeenhanced_*_amd64.deb`. Launch In the 1st Degree Enhanced from Games or run `inthe1stdegreeenhanced`. Other Linux builds require matching SDL3, FFmpeg and FluidSynth libraries.

On first launch, select both discs in either order. You can also select just Disc 1. The player looks for `1STDEGREE2.iso` or `1STDEGREE2.cue` in the same folder, trying the format you selected first. If your files have different names or are in different folders, choose the other disc in the second dialog. You can cancel the Disc 2 dialog and play the office until you go to trial.

The player checks that the discs belong together and remembers their locations in `discs.ini` in SDL's per-user `InThe1stDegreeRebuilt/Native` folder. Later launches start from Disc 1 and open Disc 2 when needed. If a location stops working, the player looks beside the other disc before asking you to locate the missing disc. Use **File → Open discs** (Ctrl+O) to change locations manually.

From the command line, you can open both discs with `inthe1stdegreeenhanced 1STDEGREE1.iso --with-disc 1STDEGREE2.iso`. Either path can point to a CUE sheet. Existing shortcuts using `--with-cue` still work.

Select **Start new game** for the introduction or **Skip to office** to start investigating.

After 90 seconds the title starts the introduction automatically. Skip it to return to the title. Only **Start new game** continues through the introduction into the office.

## Picture settings

The first launch uses **Smart Upscale**. Use **View → Neural Restoration** to enhance the game as a whole. You can switch back to **Original** on a still screen or press Space during a movie to compare a paused frame. Original, Soft and Smart Upscale use the original artwork and controls.

* **Original** uses the game's usual linear scaling.
* **Soft** smooths small color variations and doubles the picture with a cubic filter.
* **Smart Upscale** runs the bundled FSRCNNX neural network locally. It doubles the width and height of each new video frame. If OpenGL 3.3 or floating-point render targets are unavailable, the player uses Soft temporarily and retries Smart Upscale on the next launch.
* **Neural Restoration** reconstructs movies and photographs at up to six times their original width and height. This includes portraits, courtroom scenery and the room around the office TV. The office picture reaches 3840 × 1920 before the player fits it to the window. The title stays at 2× to protect the fine print. The first selection and the first photo can pause briefly while the graphics driver prepares the shaders.
* **Documents and controls** keep the original lettering, scroll positions and button areas. The game enlarges reports, photographs entered as evidence and diagrams using a reversible method. It smooths the existing disc fonts and icons without rewriting text. These protections are automatic in Neural Restoration.
* **If the final reconstruction stage fails**, the player keeps the 2× neural picture. If the base movie network is unavailable, the player temporarily selects Soft. A failure limited to still restoration leaves movies enabled and uses local interpolation for scenery. No restoration assets are downloaded or saved to disk.

Smart Upscale and Neural Restoration automatically reduce video noise and refine a prominent face on recognized frames. Neural Restoration also applies these enhancements to photographs and selected portraits. Unmatched frames and systems without the face shader keep the full-frame result. Choose Original to double-check an expression or a clue.

The player saves your visual mode and fullscreen choice in `view.ini` in SDL's per-user `InThe1stDegreeRebuilt/Native` folder. These preferences apply across cases. To restore the defaults, close the game and rename `view.ini`.

For one session use `--video ai` for **Smart Upscale** or `--video remastered` for **Neural Restoration**. The other modes use `--video original` and `--video soft`.

See [Neural Restoration](ai-remastered.md) for details on the model, example hardware measurements and limitations.

## Investigate and try the case

1. Open **Witnesses**, choose a person, then a topic. Select a speaker to preview a question. The choices stay visible, so you can switch previews or click the question text to ask it. Listening to a full preview avoids hearing the same question twice. Return to Witnesses to change interviewees.
2. Browse **Tapes** and **Documents** for clues. A tape plays all its parts. **Play All** queues the whole collection. Click the video or press Esc to stop a tape and stay in that collection. For long reports, drag the scroll thumb, hold an arrow, use the wheel or press Page Up, Page Down, Home or End. Select the vertical **Exit** button to return to Documents. Reading reports gives no points.
3. Choose **Go to trial** and predict the verdict. You can listen to each prediction first. In the opening statement, choose how much to emphasize each motive. Change either row as often as you like, then select **Done**.
4. Call witnesses and question them. Choose **Done with witness** when finished. You can rest after your first regular witness. Save before resting if you want to try a different approach. The judge can end a weak case immediately, even if you still have witnesses available.
5. If the defense calls a witness, **No Questions** immediately declines cross-examination. After you ask a question, **Done With Witness** asks for confirmation. Cases reaching the jury return to Disc 1 for the verdicts, reactions and news. At **The End**, select **Case results** or press Esc to review the counts, replay the verdict or view the credits. The directed ruling has its own replay controls.

## Controls

| Input | Action |
| --- | --- |
| Mouse or arrows, Tab and Enter | Select a visible control |
| Alt+F / Alt+P / Alt+V | Open File, Playback or View. Use the arrows to move between menus and commands, Enter to select or Esc to dismiss. |
| S / L / Q on the title screen | Start a new game / load a saved game / quit |
| W / T / D or 1 / 2 / 3 | Witnesses, Tapes or Documents in the office |
| G or F4 | Go to trial from the office |
| C | Finish a witness or rest the prosecution when available |
| Space / R | Pause or resume / restart the current scene |
| Click the picture, Skip, Enter or Esc during a scene | Stop this part and continue. A selected question and its answer count as one part. |
| S during a case scene | Skip the entire sequence and keep the chosen action |
| Esc outside playback | Close a prompt or go back |
| Ctrl+S / Ctrl+L | Save / load |
| Ctrl+N / Ctrl+O | New case / open discs |
| M / Ctrl+T / F2 | Browse movies / browse tapes / return to the case |
| F11 | Toggle fullscreen |

## Saves and audio

The default save is `case.in1d` in SDL's per-user InThe1stDegreeRebuilt/Native folder. Saving during an answer keeps your choice and resumes at the next decision. Listening to a speaker preview alone never asks the question. Use `--case-file <path>` for a separate slot and `--resume` to load at launch. Older saves can use a new location or image format for the same discs. The player checks the discs against the saved case before resuming.

New saves use version 4. Version 3 saves open directly. If you continued calling witnesses after the earlier build let you rest a weak case, the player keeps that testimony and skips the superseded rest. A save at the ruling itself now opens on the directed acquittal. Versions 1 and 2 still open with the prototype rules. Start a new case for the restored rules. The port does not import the historical Windows save format.

The packages include [GeneralUser GS 2.0.3](https://github.com/mrbumpy409/GeneralUser-GS) by S. Christian Collins. FluidSynth plays the discs' MIDI scores with this bank. The films and spoken questions retain their recorded sound. The bank's license is beside the SF2 file.

To use a different General MIDI bank, pass `--soundfont "path/to/bank.sf2"` to the executable or set the `IN1D_SOUNDFONT` environment variable before starting the game. The command-line setting takes priority. With no override or bundled bank, the player falls back to the Windows General MIDI bank or the default FluidSynth bank.

See [Disc profile](disc-profile.md) for release compatibility, technical evidence and known differences. It contains spoilers.
