# Neural Restoration

Choose **View → Neural Restoration** during playback or while paused. For a single session use `--video remastered`. Both Neural Restoration and Smart Upscale automatically reduce noise and refine recognized movie faces. They share one portrait model and reset its history when switching modes. Smart Upscale remains the first-run default. The same selection controls movies, still photographs, game screens, documents and the disc interface. The original audio, game logic, case history and disc files are unchanged.

Noise reduction uses the four nearest neighbors and gives less weight to neighbors across an edge. Neural Restoration uses a narrower color range than Smart Upscale because the restoration models also suppress noise. The player matches face signatures against the untouched disc image, then feeds the cleaned image to both the scene and portrait models. Documents, interface glyphs and transparency masks retain their dedicated processing.

Older `face_detail` and `denoise` preferences are ignored and disappear on the next settings save. Existing shortcuts that include `--no-face-detail` or `--no-denoise` still launch. Both options are ignored.

## What gets enhanced

| Content | Processing |
|---|---|
| Movies, including the TV picture | Full-frame neural restoration with motion history and automatic face refinement on matched frames |
| Office, witness portraits, title, backgrounds and scene layers | A second neural model trained on the palette images from the two discs, with automatic face refinement on selected stills |
| Printed or photographic evidence, handwriting and diagrams | Bounded interpolation that preserves the exact mean of each 2 × 2 output block |
| Menu headings, dialogue choices, buttons, credits and keyed overlays | Contour smoothing from the original font and interface bitmaps, with the original spacing and control positions. Keyed overlays retain their opacity masks. |

No replacement media, network connection, training cache, Python runtime or new data directory is required. The game reads the original disc images directly in ISO or CUE/BIN format. The app's own window decorations, native file picker and diagnostic text in the standalone browser are outside the disc artwork path.

## Reconstruction at up to 6×

After the movie or still network and any matched portrait have produced a 2× picture, a [second-stage decoder](../src/resolution_weights.inc) reconstructs another three samples along each axis. A 284 × 264 interview becomes 1704 × 1584 and the 640 × 320 office becomes 3840 × 1920. These are the texture sizes before fitting to the window. The original framing, movie timestamps and game coordinates stay unchanged.

The decoder compares neighboring block averages to suppress repeating patterns in flat areas. Five 24-channel convolution layers read local brightness differences. The last layer predicts a 3 × 3 grid of brightness corrections and a shared color correction. The shader limits the mean change in each group and keeps the original opacity path. This stage has no frame history. Earlier networks still handle motion and face alignment. Titles, inputs wider than 640 or taller than 480, and systems where this stage fails keep the 2× result. Protected evidence and interface elements bypass the decoder.

### Training and checks

The 24,324 coefficients were trained on CPU. The first 6× decoder used two 4K ImageGen studies of Ruby and the office. We added eight studies, four from each disc, and set aside the entire Disc 1 loft and Disc 2 courtroom close-up for testing the decoder. The eight training pictures cover portraits, interiors and outdoor scenes.

ImageGen can change an expression, a sign or the framing. Each training pair therefore uses a patch of a study and a reduced version of the same picture. We sampled six scales, including softer inputs passed through the player's 2× models. Fine-tuning used 16,500 steps followed by 6,800 with a stronger penalty for changes in stationary areas. Pairs of consecutive frames from eight disc movies supplied the motion and brightness checks during training. The player uses the resulting weights and reads all pictures from the discs.

We compared the two 6× decoders on the two reserved studies at three scales and two blur levels each. Texture error measures how closely the strength of local brightness gradients matches the study in 12 × 12 patches. Lower values are better. The updated decoder reduced this error in all twelve comparisons.

| Reserved study | Earlier texture error | Updated texture error | Earlier brightness error | Updated brightness error |
|---|---:|---:|---:|---:|
| Disc 1 loft | 15.563 | 15.336 | 17.738 | 17.735 |
| Disc 2 courtroom close-up | 2.210 | 2.077 | 4.448 | 4.340 |

These tests measure reconstruction from reductions of the generated studies. Matching the amount of texture does not guarantee that individual features are correct. Gradient correlation on the close-up fell from 0.613 to 0.601. The live output still resolves less detail than the studies, and the original camera detail is unknown.

On 640 frames from eight actual disc movies, averaging the output back to the disc grid gave a mean absolute brightness error of 2.638 levels out of 255, down from 2.712. On four stills it was nearly unchanged at 3.028 versus 3.024. For movie pixels whose color and four neighbors stayed unchanged, the mean frame-to-frame brightness change at 6× rose from 0.306 to 0.321 levels. Some flicker and compression artifacts remain visible.

On Linux with an RTX 4060, the hidden player ran two movies across both discs with dummy audio. The first SDL OpenGL run skipped four frames during a 379 ms stall. A repeat with OpenGL and a run with SDL software rendering each presented all 489 frames. The 95th percentile of work per frame was 30.0 ms and 34.2 ms respectively. Neural processing ran on the GPU in both cases. The artwork review checked 70 screens without fallback. The earlier Windows and Iris Xe measurements below cover the 2× pipeline only.

### Still photographs and protected artwork

The [artwork renderer](../src/artwork.cpp) keeps logical coordinates in source pixels. When the player switches modes, the drawing code selects the original texture or its enlarged version and scales any source rectangle by the same amount. It never doubles the size of a button, a movie aperture or the scroll distance of a report. The lower 13 rows of the English title use the same reconstruction as evidence to protect the copyright line. Printed evidence uses the conservative method even when it includes an embedded photograph. A 2 × 2 average recovers the original RGBA values before display scaling or video compression.

The [still model](../src/still_weights.inc) contains 24,324 coefficients. It was trained on 471 tiles using offline restoration as supervision. On 79 reserved tiles from different source images, the mean absolute RGB error against the offline target was 4.335 for linear scaling, 3.708 for the movie network and 2.785 for the still network. The still model improved the error on all 79 tiles. This measures similarity to the offline model. Check **Original** when an inferred photographic detail matters. The separate [portrait table](../src/still_faces.inc) contains 177 distinct signatures and alignment parameters, so unrelated images and many defocused shots bypass face refinement.

Still processing has independent graphics state. Restoring a picture cannot advance the movie network's history. The first use can pause while the driver compiles the shaders. The player prepares a new backdrop before starting the movie clock and retains at most 128 enlarged textures totaling up to 48 MiB of pixel data. The limit applies to this cache alone. The renderer, current originals, shader work buffers and movie queue also use memory. Cache keys include the decoded colors, transparency, dimensions and content type. The player evicts the least recently used textures and clears the cache on a disc set change. An unsupported still shader falls back to interpolation. A texture upload failure retains the original artwork.

## Portrait color and fine texture

Neural Restoration uses the original disc pixels to locate a face once, then uses that position for both the scene and portrait passes. The [portrait texture model](../src/portrait_detail_weights.inc) learned from small patches of the two Ruby studies for another 2,250 steps. The training emphasized fine texture and penalized changes to broad shadows. The [finishing pass](../src/photographic_finish.inc) softens small steps in skin tones and brings out existing contours in hair and scenery. It adds less texture near strong edges and on small faces. These changes affect the displayed frame only.

A [17-point color curve](../src/portrait_tone.inc) comes from the distributions of red, green and blue values in the two portraits. Ruby close-ups receive the strongest correction. Other recognized actors receive a lighter one. The game uses the expressions from the discs and stores no reference portraits. Hair strands and skin texture remain uncertain. The picture can look slightly brighter than the original.

On the two stills used for calibration, mean absolute RGB error against the ImageGen studies after smoothing fell from 11.38 to 4.76 and from 11.04 to 5.36 on a 0–255 scale. In ten movie excerpts, the estimated offset of eye and mouth regions from the disc image fell from 0.126 to 0.099 source pixels at the 95th percentile across 1,392 measurements. This checks alignment only. Across all 832 frames, the mean absolute brightness difference from the disc increased from 2.28 to 3.15 levels. Mean frame-to-frame variation in unchanged neighborhoods increased from 0.045 to 0.072 levels.

On Intel Iris Xe, the player presented all 528 frames of four complete movies across both discs at 14.99 fps, including 419 frames with face processing. Frame work took 35.63 ms at the 95th percentile and 43.35 ms at most. The GPU now computes several model outputs together where supported. The test used a hidden Direct3D 11 window and SDL dummy audio. The 66.7 ms frame budget excludes startup, shader compilation and transitions. Heavy competing GPU work can slow playback below 15 fps.

## Reconstruction from the disc image

Neural Restoration now reconstructs fine structure automatically for movies, scenery and portraits. The [reconstruction model](../src/reconstruction_weights.inc) uses horizontal, vertical and diagonal brightness differences in the current noise-reduced image to predict how the four pixels of a 2 × 2 block should differ. It runs alongside the contour and portrait models described below.

The player compares the average brightness of each restored block with its input sample. It allows larger corrections only in the direction of that difference, limits changes in flat areas, and gives the new estimate less weight near the eyes and mouth. The reconstruction preserves the existing alpha and uses a common adjustment for all three color channels. The ordinary movie model still stabilizes similar frames. The new detail estimate uses the current frame alone and stays out of the temporal history.

The 8,132 learned coefficients ship inside the executable. No new art, downloaded frames or runtime services are needed. Smart Upscale, text, interface masks and protected evidence retain their previous processing. Inferred textures may be inaccurate or make compression patterns more visible. **Original** remains the reference for what the disc contains.

### Comparison with the previous detail filter

We averaged each 2 × 2 block back to the input grid and compared brightness with the original decoded image. In 832 frames from ten movies the average absolute difference fell from 2.83 to 2.28 levels out of 255. In four stills it fell from 2.89 to 2.42. Edge contrast at the locations of previously visible edges increased by 8.0% on the movie sample and 3.5% around tracked eyes and mouths. A separate test deliberately reduced 79 held-out picture tiles at known offsets. All 79 reconstructions had lower mean squared brightness error against their larger reference tiles. These tests cannot verify missing detail against the original camera negatives.

The Windows player presented all 528 frames of four complete movies across both discs at 15.00 fps on Intel Iris Xe. Frame work took 42.25 ms at the 95th percentile and 62.57 ms at most. This hidden Direct3D 11 benchmark used SDL dummy audio and excluded setup and transitions. It covers selected movies on one machine.

## Fine detail before the reconstruction pass

After restoring the scene, Neural Restoration runs a [3,496-parameter model](../src/detail_weights.inc) on luminance to bring out contours in movies and stills. It limits the change using nearby brightness values. The game saves the image **before** this pass for the next frame, so repeated frames cannot accumulate sharpening.

For matched portraits the player emphasizes the eyes and mouth. A [6,388-parameter model](../src/portrait_detail_weights.inc) estimates subtle texture from a fixed pattern aligned with the face. The player uses cubic interpolation to map the result back into the scene. Smart Upscale keeps its previous portrait processing. Both modes still apply noise reduction and automatic face detail.

The two models learned from small patches of ImageGen studies of Ruby and the office. The game uses the trained coefficients and the original discs. Fine texture is inferred and may accentuate compression marks. A 284 × 264 shot of Ruby produces a 568 × 528 intermediate picture. The larger ImageGen study can invent individual strands of hair and skin detail that the live filter cannot reproduce reliably. Use **Original** to check the source.

In ten excerpts totaling 832 frames, the player applied portrait processing to the same 560 frames as before. Average contrast at previously visible edges increased by 10.3% overall and 25.5% around tracked eyes and mouths. These measurements describe edge sharpness. They cannot establish the accuracy of inferred details. In regions with identical source pixels and neighbors on consecutive frames, the average frame-to-frame luminance change rose from 0.033 to 0.048 on a 0–255 scale.

On Windows with Intel Iris Xe graphics, four complete movies across the two discs presented all 528 frames at 14.988 fps, including 419 frames with portrait processing. Frame work took 38.97 ms at the 95th percentile and 49.49 ms at most. This hidden Direct3D 11 test used SDL dummy audio and excluded loading and transitions. Results vary with scene and hardware.

## Earlier automatic enhancement checks

On Windows with Iris Xe graphics, each mode played the same four complete movies from both discs. The player presented all 528 frames in each run and applied face refinement at the same 419 timestamps. Smart Upscale averaged 14.997 fps with 19.57 ms of work per frame at the 95th percentile. Neural Restoration averaged 14.986 fps with 26.78 ms at the 95th percentile. The benchmark used a hidden Direct3D 11 window and SDL dummy audio. It excludes setup and movie transitions.

The View menu ends with Smart Upscale and Neural Restoration. The menu and settings tests cover keyboard navigation, hit areas below the last row and loading preferences saved with both features off. Snapshots from both discs matched with and without the two retired command-line switches. The four-movie sample covers selected scenes. It cannot establish timing for every movie or GPU.

## Earlier Neural Restoration preset checks

On Intel Iris Xe, the Windows player presented all 528 frames of four movies across both discs at 14.985 fps with the fixed preset. The 95th percentile of frame work was 24.42 ms. These timings use the same hidden-window and dummy-audio procedure described below. The two legacy switches together produced the same Neural Restoration snapshots as a normal launch.

The face pass matched the same 560 of 832 comparison frames as before. In 468 tracked close-ups, mean absolute eye and mouth RGB error against the offline reference went from 3.906 to 3.914 on a 0–255 scale. Across all 832 frames, full-image error went from 3.181 to 3.198. Noise reduction can smooth fine textures. The earlier training and performance results below describe the preceding builds.

## Whole-game validation before the fixed preset

The Windows release on an Intel Core i7-1185G7 with Iris Xe graphics passed all 21 automated tests and the GPU smoke test. A separate game run compared Original and Neural Restoration at 70 stops across both English discs. The player kept the same picture timestamp, button actions and coordinates in 395 button checks. All 11 evidence images could be reconstructed exactly from their enlarged buffers. Sampled Original, Soft and Smart Upscale movie frames were identical to the previous release.

The largest observed artwork cache held 44.1 MiB. No artwork fell back. Switching modes and drawing took 61 ms at the median. The slowest switch took 1.35 seconds on first use at the title. Repeated draws reused the prepared artwork. These numbers measure CPU submission and preparation. They exclude display latency.

| Playback test | Source cadence | Frames presented | Measured fps | 95th percentile of work per frame |
|---|---:|---:|---:|---:|
| Ten full movies on both discs | 15 fps | 3,957 of 3,958 | 14.996 | 25.94 ms |
| Four office recordings with the room and TV visible | About 12 fps | 1,380 of 1,380 | 12.006 | 20.20 ms |

With Face detail enabled, a 146 ms stall in `MOVIES1/NIS/141.MOV` caused the one skipped frame. The four recordings use a mix of 66.67 ms and 100 ms holds on the original disc. The player restored the room once and reused it for all four recordings. Comparing all displayed timestamps to a separate decode confirmed the original timing of the frames shown.

These measurements used a hidden Direct3D 11 window and SDL dummy audio. They include preparing frames during idle ticks and exclude opening movies and preparing the first picture. The 95th percentile of the absolute audio queue offset was 21.33 ms for the ten movies and 16 ms for the office recordings. The tests cover selected routes and media. They do not measure physical speaker latency or guarantee playback performance on other machines.

## How playback works

The 24,324-parameter full-frame network runs locally in a private OpenGL 3.3 context. The embedded [weights](../src/remaster_weights.inc) and [GPU implementation](../src/neural_upscale.cpp) are compiled into the player. A compatible driver must support floating-point render targets. On failure the player switches to Soft for the session and keeps the saved preference for the next launch. Selecting a neural mode during playback pauses the clock and audio during shader setup.

The model uses the current RGB frame and a color-gated luma change from the preceding frame. Five 24-channel layers and a twelve-channel head predict subpixel RGB residuals over bilinear scaling. Before detail refinement the player blends similar pixels with the last restored frame. Moving edges receive little or no prior contribution. The player clears the history between files and on a seek, a change in resolution or mode, or a gap of at least 100 ms. A sampled color-change check also clears history on abrupt edits inside a movie.

Between presentations, the player can use one idle tick to restore the next queued frame. It keeps the current picture on screen until the next timestamp. Changing filters or reloading a movie clears the prepared picture. If exactly two pictures are due and the first is less than 100 ms late, the player can still show both on successive ticks. After a longer stall it catches up to the latest due frame. With an active movie soundtrack, the player estimates audio position from submitted samples and the SDL queue. It smooths the difference from the game clock, adjusting video scheduling by at most 1 ms per tick up to a 250 ms offset. This leaves narration, MIDI and game timers on their original clock. The decoder can read ahead within the existing eight-frame limit when sound is buffered and video has fallen behind. Very slow devices can still drop images. When the GPU is busy with other work, switch to Soft or Original if necessary.

## Face detail on the English discs

Neural Restoration restores the entire video frame, including scenery, lighting, clothes and hair. The [face pass](../src/face_detail.inc) then refines one prominent face. The surrounding pixels keep the full-frame result. Artwork outside a movie window, such as the room around the office TV, goes through the independent still-image path.

The two discs contain 414 movies. Scanning 140,550 decoded frames produced 72,723 frames with a usable track in 267 movies. Those counts describe the offline scan. The actual player looks up a signature of each decoded frame in a [table](../src/face_tracks.inc) containing 72,619 distinct keys, face geometry, confidence and a movie group. A few frames repeat. There are no pre-rendered face images in the executable. Different encodes or decoder output can miss the lookup.

The [35,796-parameter model](../src/face_weights.inc) uses a 128 × 128 crop aligned to the eyes, a change signal from the preceding crop, normalized coordinates and approximate eye and mouth locations. Seven hidden layers predict a 256 × 256 result. Smart Upscale compensates for some lost contrast on large faces. Neural Restoration uses the portrait finishing pass described above. Both blend the correction into the full-frame image. Very small faces, strong profiles and short detections can be skipped. If the extra shader fails, the full-frame filter continues.

Training used 1,039 close-up examples and 704 additional examples across 233 movies, with 1,728 distinct input signatures. These include other scenes with familiar characters. Six entire movies were held out. The offline reference estimates detail, so a closer match cannot establish the original appearance of an obscured feature.

### Close-up results

On the 468 frames with an active track in six character excerpts, mean absolute RGB error in eye and mouth regions fell from 4.157 to 3.906 on a 0–255 scale. The average absolute error in local luma detail fell from 1.957 to 1.830. The latter compares the difference between each pixel and a Gaussian blur with a 1.45-pixel standard deviation. Both metrics improved in each character excerpt. The eye and mouth motion checks peaked at zero frames of lag. Twelve frames in Looper's turn retained full-frame restoration alone.

The average improvement hides some tradeoffs. Ruby's full inner-face color error increased from 6.58 to 6.72 against the separately graded close-up. A studio medium shot had lower RGB error but higher fine-detail error. Eyelids, glasses, teeth and small faces can still be softer or less accurate than the offline target. In the comparison of ten excerpts, 560 of 832 frames changed and there were no pixel changes outside the tracked regions.

An additional check used one fresh frame from each of 162 movies, excluding training inputs and the six test movies. The reference was the isolated face restoration used for the additional training examples. Eye and mouth error fell from 5.902 to 5.208, with improvements in 160 of the 162 samples. This measures similarity to that model. A human review remains useful for judging expression, color and texture.

### Earlier movie-only run with Face detail

The Windows release on an Intel Core i7-1185G7 with Iris Xe graphics showed 3,956 of 3,958 frames across ten complete movies. The source runs at 15 fps. Measured playback averaged 14.993 fps, with 3,173 displayed frames receiving the extra pass. The player skipped one frame during a stall in Yvonne's movie and one in Ruby's studio scene. The 95th percentile of frame work was 20.58 ms including advance preparation, within the 66.67 ms budget. Six frames went over budget, with a maximum of 159.29 ms. Transitions, shader setup and first-frame preparation are excluded.

The test used a hidden Direct3D 11 window and the SDL dummy audio driver. The median absolute audio queue offset was 5.33 ms, the 95th percentile was 16 ms and the largest transient offset was 146.67 ms. This measures relative media timing. Physical monitor and speaker latency may differ. All 21 CTest cases and the OpenGL hardware test passed.

## Full-frame model before face detail

The first version used 335 matched original and offline frames from Ruby, Simon, Yvonne and James. The final training run covered 2,607 distinct pairs across 28 movies on the two English discs. These include interiors, street scenes, courtroom reactions, close-ups and profiles. Separate movies supplied 497 test frames. No identical source frames crossed the split.

The offline reference uses motion compensation and whole-frame restoration. Selected close-ups also use face restoration. It is a visual target. Without original high-resolution camera footage, the accuracy of inferred fine details cannot be established.

| Test footage | Frames | Smart Upscale with denoising | Neural Restoration | Error reduction |
|---|---:|---:|---:|---:|
| Hayes and Looper | 145 | 2.437 | 2.060 | 15.5% |
| Drive, studio and courtroom shots | 352 | 3.712 | 3.283 | 11.6% |
| All six test movies | 497 | 3.340 | 2.926 | 12.4% |

Values are frame-weighted mean absolute errors in 8-bit RGB levels against the offline reference. Lower is closer. The expanded model improved the error on each of the ten measured excerpts relative to Smart Upscale. A version trained only on the four pilot clips was closer to the special color grade on the original Ruby clip but generalized poorly to the other scenes.

The average luma change in nearly still regions fell from 0.247 to 0.202 on the held-out footage. It rose on the hillside drive. Smoothing also reduces this number. The eye and mouth motion checks on the six character clips found their strongest correlation at zero frames of delay. Local matching found no displacement above one native pixel at the tracked landmarks. These checks can miss subtle expression changes. In the comparison the live model retains more compression artifacts around glasses and eyelids and resolves less texture in teeth, hair and distant windows than the offline result. Use Original to inspect a subtle detail.

## Full-frame benchmark before face detail

The reference machine ran Windows on an Intel Core i7-1185G7 with Iris Xe graphics. The playback experiment used a hidden Direct3D 11 window and SDL dummy audio. It reads the CUEs and runs the native decoder, GL filter, SDL texture upload and presentation. Testing the queue measures relative media timing. Speaker latency and physical display timing require a separate hardware check.

A separate benchmark processed 832 excerpt frames twice in fresh processes. Both runs produced identical RGBA bytes. The first run took 7.30 ms per frame at the median and 11.12 ms at the 95th percentile. The second took 5.69 and 10.11 ms respectively. Each had one call above the 66.67 ms frame budget. The first recorded a 340 ms stall during Yvonne. The repeat recorded 73 ms on the first Ruby frame. These timings include GL transfers and exclude setup, decoding and presentation. Shader setup took 0.54–0.74 seconds across these two runs.

### Full movie timing

The ten-movie run used the original 15 fps timeline and presented 3,957 of 3,958 frames at an effective 14.95 fps. All 832 frames within the comparison excerpts appeared. A 163 ms stall late in the full Yvonne movie cost one frame. Per-frame work took 10.27 ms at the median, 13.49 ms at the 95th percentile and 14.93 ms at the 99th percentile against a 66.67 ms budget. File opening and first-frame preparation took 51–119 ms per movie before the clock started.

Across frames with sound, the median absolute offset was 13.3 ms and the 95th percentile was 24 ms. It reached 96 ms during the stall. The largest change in median offset between the first and last ten overlapping frames fell from 115 ms before the scheduling correction to 5.3 ms after it. The calculation excludes ten frames of picture extending past the end of the actual soundtrack in two movies. The raw trace keeps those rows. These are measurements from one system. Driver behavior, device load and audio timing can differ elsewhere.

## Reproduction

The original 2× study used a separate `../research/realtime` workspace. The 6× decoder study uses the ignored `research/realtime` directory in the Linux checkout. These private research folders contain preparation tools, checkpoints and comparisons and are outside the release. The player includes the exported coefficients, frame signatures and alignment metadata. The steps below describe the original 2× study.

1. Use the original English CUEs and the offline restoration pipeline with Real-ESRGAN 2×, GFPGAN 1.4 on selected close-ups and motion stabilization. Verify alignment and hash the RGB buffers. Reserve entire test movies before sampling.
2. Train the 16-channel pilot for 3,200 steps with seed 2381. Widen it to 24 channels and train on the same 335 pairs for 3,200 steps with seed 3091 and the local contrast loss.
3. Verify the expanded split and continue from the wide checkpoint for 8,000 steps using 10 crops per batch, seed 4537, learning rate 0.001 and four CPU threads. Enable stabilization for evaluation and export.
4. Check GPU output against the CPU model, inspect the selected frames, then rebuild the player. The local study runs the CTest suite, GPU smoke test, comparison with the installed release and ten complete movies.
5. Index the movies and generate the additional face targets. Train the aligned model for 3,000 steps with seed 713 and continue for 6,800 steps with seed 1321. Pack the tracking table, run the face comparison and check the native player again.
6. Inventory the original stills, filter the portrait alignments and train the still model for 4,800 steps with seed 7150 from the expanded movie weights. Run the GPU artwork checks, compare screens on both discs and replay the ten movies and four office recordings. The research directory contains the exact commands and a combined audit.

The full-frame weights file has SHA-256 `84fe5c093108a7bd965ea65ee5653b43e6bee7d286ee08282443756dff891c40`. The release can be built with the standard toolchain without running any training steps.
