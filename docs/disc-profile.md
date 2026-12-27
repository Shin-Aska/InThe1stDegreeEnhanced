# English two-disc profile

**Spoilers for the trial and all endings.** For setup and controls, see the [player guide](playing.md).

The native player reads the case tables, artwork and recordings from the two English CDs.
This reference connects the original resources and executable offsets to the behavior implemented in `src/disc_case.cpp`, `src/story_screen.cpp` and `src/cue_player.cpp`.

[Disc identification](#disc-identification) · [Questions and answers](#questions-and-answers) · [Trial rules](#trial-rules) · [Screen layout](#screen-layout) · [Playback](#playback) · [Music](#music) · [Reproduction checks](#reproduction-checks)

## Disc identification

| Volume label | Main content | QuickTime movies |
| --- | --- | ---: |
| `1STDEGREE1` | Office, interviews, pretrial coverage, verdicts and closing news | 198 |
| `1STDEGREE2` | Courtroom, testimony and the defense case | 216 |

The player identifies each disc by its ISO 9660 volume label and checks that the two shared case archives match.
Filenames matter for automatic discovery and the test suite. You can select renamed images manually.

- **ISO** images use 2,048-byte blocks.
- **CUE/BIN** pairs need one `FILE` of type `BINARY`, one `TRACK 01` in `MODE1/2352` or `MODE1/2048`, and one `INDEX 01`. Relative BIN paths start at the CUE sheet’s directory.

Disc 1 contains an uncompressed copy of the installed `DEGREE.EXE` named `DEGREE.EX_`.
The player reads it as data and checks its size (612,864 bytes) and SHA-256 digest before using fixed offsets.
Other pressings and localized editions need separate validation.

With a source build, run these commands from the repository root to check your images. Substitute the paths of your ISO images or CUE sheets.

```sh
build/disc-inspect info discs/1STDEGREE1.iso
build/disc-inspect info discs/1STDEGREE2.iso
build/disc-inspect hash discs/1STDEGREE1.iso DEGREE.EX_
```

The expected digest for `DEGREE.EX_` is `68cc3833653e4b53545156ea5aa3cf9708cc7f76533ad072b6fb815c5b72b761`.

Addresses below refer to the original executable before relocation. In `13:1af8`, the segment is decimal and the offset is hexadecimal.
A bare offset in a group uses the same segment. Data offsets are hexadecimal. Resource IDs and native input tokens are decimal.

## Questions and answers

The case score starts at 10. Each witness has a separate starting value and side in `WITN`.
Answers can change both values independently, with each limited to 0–100 (`13:1af8`, `35:0042`, `2:2348`, `35:054a`).

A topic points to a `QSET` of up to three questions. The player keeps the set’s order and applies any changes to question visibility (`26:02e8`, `27:04a7`).
Each `QUES` record supplies three inclusive upper bounds and three possible `ANSW` IDs.
The player checks slots 2, 1 and 0 in that order, taking the first nonempty slot whose bound covers the selected value (`27:0000, 075c, 092f`).

Source 1 selects the case score. **All 313 questions on these discs use source 2**, the current witness value.
For example, question 2041 returns answer 2126 at a value of 34, answer 2037 at 35–39 and answer 2036 at 40.

| Question graph | Sets | Prompts |
| --- | ---: | ---: |
| Office | 88 | 170 |
| Courtroom | 90 | 143 |
| Total | 178 | 313 |

Following all nonzero answer slots and the conditional starting set finds 348 distinct answers.
The archive holds 363. None of the 15 unreferenced answers can be selected by a question, including two that name the missing scene `ASET 4019`.

One referenced answer is also unreachable through play. Simon’s question 3063 selects answer 3041 at 20 and answer 3040 at 21.
The test explores 13,817 states and finds that Simon’s value ranges from 25 to 100 when that question is available.
That leaves **347 playable replies** for the screen tests.

### Answer record

Each `ANSW` record contains 17 big-endian 16-bit words (`9:0024, 07e2`). The indices below start at zero.

| Words | Meaning |
| --- | --- |
| 0–1 | Scene sequence (`ASET`) and next question set |
| 2–3 | Signed changes to case score and witness value |
| 4–7 | Pretrial news, courtroom starting set, opposing examination and testimony news |
| 8–10 | Defense witness, statement row and cross-examination row. Match by topic name, falling back to the second topic. |
| 11 | Unused by the native reader |
| 12–13 | Grand theft and homicide verdict flags |
| 14–15 | Question to hide and question to reveal |
| 16 | Special action such as ending a visit or adding a witness |

### Table selection and exceptions

| Original routine | Selection rule |
| --- | --- |
| `12:01b3, 0298` | Use the first active nonempty row or the default. A later selection can replace it. |
| `12:03db` | Use the highest active news row. |
| `12:0477, 05c6` | Verdicts use the first active row or inclusive score ceiling. Defense witnesses use active minimum scores. |
| `32:0f62, 0f9f`, `31:0527` | Convert topic IDs to examination tables and follow the order at data offset `1c4e`. |

A few transitions depend on earlier testimony.

- **Ruby** can end the office visit without a departure scene. Simon then gets introduction 103 (`27:0d15`). In court, answer 2119 withdraws Ruby’s first topic and its examination (`27:0aad`).
- **Yvonne** can switch from pending set 2523 to 2570 (`27:10d5`). Answer 2576 adds Looper to the prosecution list (`13:0000`, `33:0525`). Report 522 takes precedence over her other reports (`31:0869`, `33:2f31`).
- **Simon** uses the third report when the first two are 535 and 532 (`31:09f9`, `33:31fd`).

## Trial rules

### Prediction and opening

Starting from the desk selects scene 214. Leaving an interview selects 215, which adds an establishing shot (`25:1b0d`).
Pretrial news, prediction and the opening follow `25:19f2–1dc6, 0555–071c`.
The four prediction rows map from top to bottom to grades 3 through 0 and spoken prompts `tWAV 1133–1136` (`24:014b, 0460`, `25:1ca7`).
The prediction affects closing news.

The opening has two independent groups, 80–82 and 90–92 (`22:010c, 04ae`).
Native inputs 220–222 edit the theft motive and 230–232 edit jealousy.
A zero choice explicitly omits that motive. **Done** at (551, 328) submits input 235 once both rows have a choice (`22:0069`).
The two choices determine the opening clips (`33:1b53–1eba`).

### Testimony

The trial dispatcher at `33:0e2b` uses the jump table at `33:1004`. Routines `33:34eb, 3854` resume the trial after a movie.

| Stage | Behavior | Original routines |
| --- | --- | --- |
| Prosecution | Number witnesses in examination order. Rest becomes available after finishing one regular witness. | `33:06e6, 1eba, 17ea` |
| Topics | Open the available topic automatically for Looper and Hayes. | `35:0458`, `31:0a79` |
| Cross-examination | Select the opposing questions, dismissal and testimony news. Scene 5728 triggers an extra clip, 290. | `33:21af, 22aa, 2939, 2e88–325a` |
| Defense | **No Questions** immediately plays 344. After a question, **Done With Witness** asks for confirmation before 305. | `33:3994, 1726, 14d5, 37cf, 10bc`, `14:12f6` |

### Resting the prosecution

The same rules apply when the player rests early or runs out of witnesses. Order matters.

1. **Check for a directed acquittal.** At 17 points or fewer, the judge grants the motion in scenes 310 and 311. The case ends without a jury vote. Message `4038` selects phase 13 and returns to idle (`33:0d5d, 32a0, 33bd, 3495`, `2:1c9b`).
2. **Score the opening.** For each motive, the two levels of commitment earn 5 or 10 points if supported and cost 2 or 3 points if unsupported. An omitted motive scores zero. The first two evidence groups at `15d6` count here. The third affects the news (`22:00cd, 03ef`).
3. **Choose defense witnesses.** The automatic call for Hayes starts at 26 points, except when the score is at least 85 and the gun evidence is present. His topic changes above 50. Other calls depend on the active rows of table 5150 (`33:23ae, 24ee, 2635`). With the gun evidence, a score of at least 85 or the alternate Simon flag changes James’s testimony (`27:1141`).

A regression test starts at 18 with two unsupported commitments. The score drops to 12, but the case proceeds because it passed the first check.

### Verdicts and closing news

The jury uses tables 5400 and 5425 for grand theft and homicide.
Without an evidence override, the homicide table selects acquittal through 40 points, manslaughter at 41–66 and second degree from 67.
The player maps theft result 5402 to 5400. A guilty theft verdict paired with homicide acquittal raises the homicide result to manslaughter.

**First degree requires both confrontation questions**, 4028 and 4044. Even 100 points alone produce at most second degree.
Finishing the second answer sends message `403c` to phase 17. Scenes 345 and 306 set up the first-degree ending (`35:0d7d`, `2:1c9b`, `33:277b`).

The closing sequence uses `33:2884`. The two verdicts and reaction clips follow `33:0867, 08cd, 2bee, 2cb2`.
First degree leads to news clip 410. Other endings combine the prediction and verdict using the table at `16b4`, followed by coverage of the opening commitments and evidence (`24:05c2`, `33:1fe0–21af, 3a10, 3a3f`).

## Screen layout

Coordinates below refer to the original playfield. The native SDL menu adds 40 pixels above it.
Routine `13:04e0` combines a backdrop, optional foreground, palette and placement from six words.

| Screen or resource | Data offset | Notes |
| --- | --- | --- |
| Title and end screens | `1402`, `140e`, `148c` | Three buttons share the baseline at y = 444 (`19:0414`). |
| Office and tape collections | `1776`, `178e` | The menu uses four of the five tape slots in order 0, 2, 4, 1. |
| Interviews and testimony | `1e38`, `1d88` | Three interview portraits and six courtroom portraits |
| Prediction, opening and witness list | `16fc`, `1a98`, `1a8c` | Separate layouts for each trial stage |
| Confirmation dialogs | `10a9–10fe`, `1044` | Three prompts and their button positions |

| Classic 4:3 | Adaptive ultrawide |
| --- | --- |
| [![Classic interview with the navigation and questions below the picture](images/classic.png)](images/classic.png) | [![Adaptive interview with the same topic and questions on the right](images/ultrawide.png)](images/ultrawide.png) |

Both captures show Ruby’s **Gun** topic. Follow the speaker beside the first question to see how the same preview control moves between layouts.

### Menus and topics

Disc 1 supplies the fonts `QUESTI14.FON` and `THEMES18.FON`. The menu artwork comes from `RSRC1/SHARED.MHK`.
`MENU` entries 100, 110, 120 and 200 define icons, row spacing and marker positions. `MITM` entries 210–212 and 214 supply courtroom names in call order.
Label widths include one extra pixel. Rows expand vertically and uppercase topic names use separate spacing (`7:03fa`, `15:1199`, `32:0179`).

For prosecution witnesses, `THTR` words 2 and 3 set the office and courtroom rows independently of `THST` storage order.
The first topic starts at (43, 385) and the first question at (290, 388) (`32:0468, 0605`, `27:0548`).

### Reports

The 618-pixel-wide image starts at x = −4 in a 472-pixel-high viewport starting at y = 4.
Shared bitmaps 118–126 use palette 100. **Exit** sits at (625, 435). The scroll control spans (625, 44) to (640, 436) with 360 pixels between arrows (`11:0531, 0574, 08a5, 099c, 09fa`).

A step moves 10 pixels and a page moves 47 steps. The last step snaps to 259 or 285 pixels.
The player saves the pixel offset (`11:078d, 080b`, `54:06a0, 18a4, 1a60`).

## Playback

### Title, travel and tapes

- The title timer runs for 90 seconds (`19:02cc, 0328`). The idle introduction plays scenes 40 and 60 and returns to the logos. A player-started introduction continues to 250 and the office. Six credit pages last 10 seconds each (`14:038a–0512`).
- The first trip and the first departure from each witness are separate events. Departure clips 110–112 play only once. Returning to a witness preserves topic progress (`25:16b8, 1775, 18f9`).
- Tape menus show three clips per column. Each entry selects a `CLIP`, so one click on `ASET 5520` plays three movies (`30:0024, 03b1, 07bb`). **Play All** advances on natural completion. Interrupting clears the queue and restores the collection still. On completion the native player holds the final frame for replay (`30:068d, 0df9, 0962`).

### Previews, cutaways and skips

A second preview stops the first. Only a completed preview suppresses a repeat reading (`27:0842, 0643, 092f`, `24:02cc`).
Choosing the line mid-preview keeps its audio stream and elapsed time. The same applies to predictions (`2:2f9c`, `27:0e4b, 09ed`, `9:0b99`, `24:0353`, `25:1d56`).

During the spoken question the player shows the next answer’s pose.
The delay in milliseconds is `max(0, tWAV_bytes - 11000) / 11`, using integer division and counting the header.
The pose comes from movie payload offset 36 and sits four pixels below the backdrop alignment (`4:1344, 1449, 2352, 239f, 0e0e, 0eae`).
The audio clock keeps running until the response starts. The SDL test checks the change between 776 and 777 ms for question 2003.

The original program applies the choice before playing its response (`9:08f7, 0916, 0bb0`).
Clicking the picture, **Skip**, **Enter** or **Esc** stops one `ASET`, including its question. The native **S** shortcut skips the sequence.
Both paths keep the answer, including the transition for James.

| Original routines | Effect |
| --- | --- |
| `2:2832, 2fd5, 2e6e`, `4:0aef, 177a` | Stop the movie, voice and timer, restore suspended music and tell the continuation the scene was interrupted. |
| `4:0847`, `25:20d7`, `33:3854` | Natural completion uses the same continuation to advance. |
| `27:0e22, 0aad, 0dfc` | Process answer effects on either exit and suppress a redraw when appropriate. |

### QuickTime edits

All 414 movies use a 600 Hz movie and picture clock with mono 8-bit audio.
The decoder reads `mvhd` and the audio and video `elst` tables, then applies each unit-rate edit once.
A frame spanning a cut appears at the cut. The first picture appears at time zero and the last holds to the end, even with sound disabled.

| Movie | Timing or decoding check |
| --- | --- |
| `RA0062.MOV`, `RT00021.MOV` | Silent lead-ins last 6,400 and 3,200 stereo frames at 48 kHz. |
| `RT00022A.MOV` | The source audio clock runs at 11,127 Hz. |
| `412.MOV` | A 20-tick silence precedes an edit that jumps backward. |
| `YA0021.MOV`, `410B.MOV` | The first reuses its final pictures. The second holds its last picture for 560 ticks. |
| `HA0001.MOV` | Hayes’s 16.6-second inset uses zero padding in the alpha channel. The decoder treats it as opaque. |
| `142.MOV` | After preloading, the entire drive to the warehouse plays without another disc read. |

## Music

The player renders 33 format-0 MIDI scores in stereo at 48 kHz. **28 tracks loop** during a case.
Tracks 1100, 1109, 1202, 1203 and 1303 play once. Standalone previews play through once.

- **Loop boundaries.** The last start marker wins (`1:1c0b–1d2b`, especially `1:1c2a`). In 1109 the second start and the end coincide at tick 122,879, so the seek leaves the position unchanged. The end event follows at 122,880 (`1:172d, 175d`).
- **Events at the boundary.** The player processes zero-delta events before seeking, including five notes after the end marker in 1302. It consumes the target tick silently (`1:1f57, 14ef, 1880, 1f3f`).
- **Fades.** Track 1303 sends 512 volume messages across 16 channels. Its 1,920 ticks last 115,200 frames (2.4 seconds). The next cue waits for the full fade even if the outgoing music ends first (`14:0554, 06a6, 072d`).

Explicit `ASET` music instructions take priority over scene cues. A zero selector at offset 8 keeps the current theme.
Nonzero selectors in 24 office and nine court responses switch Ruby’s music to 1108 or 1109 in interviews and 1207 or 1208 in court (`4:1c08, 1553`).
Command 4 suspends music until the next movie boundary or completion, as in scene 5657 (`4:0fb5`). Command 5 with zero stops it.

| Cue | Original routines |
| --- | --- |
| Start a `tMID` track or look up a witness theme at `176a` or `1d7c` | `14:0ec6, 1056` |
| Rotate office music, then select travel, pretrial, prediction and opening cues | `25:22c4, 1775, 19f2, 1c06, 0555` |
| Change trial music | `33:1b53, 1e23, 1eba, 21af, 2939, 2e88, 33bd, 277b, 2884` |
| Stop at dismissal or entry to 5900 | `33:10bc, 2714` |
| Select 1112–1115 by homicide grade | `33:2bee` |

## Achievements

The native player derives 12 achievements from the case history. It records new achievements when the scene ends or is skipped, after the player’s choice takes effect. One clickable notice lists all the new awards for that scene. Loading a valid version 3 or 4 save merges its milestones silently. Previews and verdict replays leave the collection alone.

| Achievement | Trigger in one case |
| --- | --- |
| Three Sides | Finish at least one topic in each of the three office interviews. Ruby ending a visit early does not complete a topic. |
| Surprise Witness | Ask Looper a question on the stand. Adding her to the witness list or calling her alone is insufficient. |
| Promises Kept | Emphasize both motives in the opening, clear the directed acquittal check and support both motives with evidence by the time the prosecution rests. |
| Called It | Predict the exact homicide grade. **No comment** and a jury acquittal both use zero, which is excluded. |
| A Strong Case | Finish with a score of at least 75. |
| Perfect Score | Finish with a score of 100. This also qualifies for **A Strong Case**. |
| Case Dismissed | Receive a directed acquittal when the prosecution rests. |
| The Verdict Is In | Receive any jury verdict, including an acquittal. A directed ruling bypasses the jury. |
| Reasonable Doubt | The jury acquits on both charges (5400 and 5425). |
| A Lesser Charge | Receive a manslaughter verdict (5426), including a verdict raised from acquittal by a theft conviction. |
| In the 2nd Degree | Secure a second-degree murder conviction (5427). |
| In the 1st Degree | Secure the first-degree murder verdict (5428). |

The score awards use the final case score after defense testimony. Each jury result uses the actual homicide verdict after all evidence corrections. A 100-point second-degree case and a 98-point first-degree case earn different combinations.

The portraits use interview close-ups, testimony, the opening statement, the prediction screen, the courtroom, the judge’s ruling, reactions to each verdict, two city views and the player icon. The player reads the disc images on demand and stores only unlock flags in `achievements.ini`.

## Native behavior and limits

The SDL menus, shortcuts, results panel, replay controls and save format are native additions.
Version 4 records both opening choices and submission separately. The version 3 reader translates the old two-step opening.
If a player continued after an early rest in an older build, the reader drops that rest and keeps the later testimony. A save ending at the ruling resumes on the acquittal.

Loading replays the saved choices, restores the last music selector for the visit and uses disc stills at the next decision.
Movie positions, preview flags and MIDI positions are temporary. The player cannot import original Windows saves.

The bundled bank uses [the author’s FluidSynth settings](https://github.com/mrbumpy409/GeneralUser-GS/blob/684543d5e5efaef08d02be50dcda8d552478fa60/documentation/README.md#302-fluidsynth).
The historical hardware mix, device latency, exact fade timing and some interrupted transitions remain unverified.
Preview scene 342 references a missing movie. No known playable route calls it.

## Reproduction checks

Enable the [disc tests](https://github.com/Shin-Aska/InThe1stDegreeEnhanced#test-with-your-discs) and rebuild.
From the repository root, run the focused checks below. Replace `build` with your configured build directory.

```sh
ctest --test-dir build -R '^cue-play[.](disc-case|story-player|reply-screens|layouts|ultrawide-replies|movie-timing|midi)$' -V --no-tests=error
```

| CTest name | Coverage |
| --- | --- |
| `cue-play.disc-case` | Question thresholds, alternate topics, opening edits, evidence, migration and score boundaries at 17/18, 25/26, 40/41, 50/51, 59/60, 66/67 and 84/85 |
| `cue-play.story-player` | SDL input, reports, multipart tapes, previews, disc changes, saves, defense controls, all four homicide outcomes, the directed ruling, credits and rejection of impossible histories |
| `cue-play.reply-screens` | Replays the saved commands before each of 347 replies, selects a visible topic, cancels the preview, asks the question and checks the pending answer across the cutaway and skip |
| `cue-play.layouts` | Switches layouts and resizes the window during travel, interviews, playback, document review and trial |
| `cue-play.ultrawide-replies` | Repeats all 347 reply checks with the topics and questions in the Adaptive sidebar |
| `cue-play.movie-timing` | Durations, edits, opacity and buffering across 15 movies |
| `cue-play.midi` | Loop boundaries, sound output and the 2.4-second fade |

The case simulation uses seed `20261212`. Its 2,048 runs covered 304 distinct scenes. Of those cases, 137 reached the jury and 1,911 ended in directed acquittals.
The simulation often dismisses witnesses early, so these counts describe test coverage only.

### Case routes

The exact command sequences are in `tests/story_routes.hpp` and `tests/test_disc_case.cpp`.
Each line in `tests/reply_routes.txt` starts with the expected final answer ID, followed by the commands that reach it.

| Test route | Score | Grand theft | Homicide |
| --- | ---: | --- | --- |
| Dismiss Ruby immediately and rest | 10 | Directed acquittal | No jury vote |
| Ruby, no commitments, decline cross-examination | 38 | Not guilty | Not guilty |
| Yvonne, no commitments, decline cross-examination | 34 | Guilty | Manslaughter |
| All four prosecution witnesses, both commitments, decline cross-examination | 100 | Guilty | Second degree |
| Ruby, Yvonne and Looper, both commitments and both confrontation questions | 98 | Guilty | First degree |

### Full decode and scene captures

These optional Linux commands assume both discs have their standard names in `discs/`.

```sh
build/test-movie_timing discs/1STDEGREE1.iso discs/1STDEGREE2.iso --all > build/movie-timing.txt
SDL_VIDEO_DRIVER=dummy SDL_AUDIO_DRIVER=dummy SDL_RENDER_DRIVER=software \
  build/test-story-player discs/1STDEGREE1.iso build/story-captures --capture --audio
```

A full decode covers **414 movies and 140,555 frames**.
Each row lists the path, movie duration, audio duration and frame timestamps in 600 Hz ticks.
The second command checks music selection and writes local scene captures. Player packages exclude captures and disc material.
