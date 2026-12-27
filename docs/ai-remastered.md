# Neural Restoration

To compare a shot, pause with **Space**, then press **F8** for **Neural Restoration** and **F5** for **Original**.
The player remembers your last selection. For one session, launch with `--video remastered`.

**Smart Upscale** is the default. It doubles video dimensions, reduces noise and refines faces it recognizes.
**Neural Restoration** also processes stills, scenery and menus. It can turn a 284 × 264 interview into a 1704 × 1584 picture and the 640 × 320 office into a 3840 × 1920 picture before fitting them to the window.

The discs contain no high-resolution reference for these shots. The models estimate missing detail. A sharper eyelid, strand of hair or distant sign can be wrong.
Use **Original** when a clue depends on a small detail. Printed evidence follows a [separate rule](#documents-and-controls) that preserves the source values.

Both filters run locally on the original disc images. Playback needs no network connection, Python installation or replacement media.
The filters leave the disc files, audio and case history untouched.

[Filter comparison](#compare-the-four-filters) · [Picture processing](#what-gets-enhanced) · [Character redraw](#character-redraw) · [Playback](#how-playback-works) · [Measurements](#measurements) · [Run the checks](#reproduction) · [Training](#training-data-and-models)

## Compare the four filters

These captures show the same paused frame on the trip to Ruby’s studio. Look at the rails in the foreground, the outline of the red vehicle and the windows on the right. Open an image to inspect it at full size.

| **F5 · Original** | **F6 · Soft** |
| --- | --- |
| [![Original frame with visible blocks along the rails and red vehicle](images/travel-original.png)](images/travel-original.png) | [![Soft filter smoothing the edges of the street and parked cars](images/travel-soft.png)](images/travel-soft.png) |
| **F7 · Smart Upscale** | **F8 · Neural Restoration** |
| [![Smart Upscale on the same street scene](images/travel-smart.png)](images/travel-smart.png) | [![Neural Restoration showing more continuous rails and building edges](images/travel-restored.png)](images/travel-restored.png) |

Press **F5** to check the source when interpreting a detail. The filters estimate texture and edges from the original frame.

## What gets enhanced

| On screen | What Neural Restoration does |
| --- | --- |
| Interviews, testimony and the office TV | Restores each movie frame, using previous frames where the picture is stable. A separate pass handles matched faces. |
| Office, portraits and backgrounds | Removes palette dithering before estimating edges and texture. Recognized scenery has its own model. |
| Trips to interviews | Uses a model for the compression pattern in the three 256 × 192 travel movies. |
| Small courtroom insets | Processes the indexed movie and its matching still with the same palette filter to reduce jumps at the cut. |
| Documents, photographs filed as evidence and diagrams | Enlarges to 2× with reversible interpolation. |
| Title, menus, buttons and credits | Keeps the title at 2×, protects the copyright line and smooths lettering without moving controls. |

These rules apply to the game artwork. The operating system draws its own file picker and window decorations.
For display modes and GPU selection, see the [player guide](playing.md#graphics-setup-and-settings).

### Documents and controls

For each source pixel, the evidence filter writes a 2 × 2 block with equal and opposite adjustments.
Averaging that block recovers the original red, green, blue and alpha values exactly, before window scaling or compression.
The same rule covers a photograph inside a report and the bottom 13 rows of the English title.

The renderer keeps button positions, movie openings and report scroll distances in original game coordinates.
It scales the texture regions used for drawing. It also smooths glyph corners and preserves the transparency mask of keyed overlays.
See `scale_art` and `ArtRenderer::draw` in `src/artwork.cpp`.

### Movies and still photographs

The ordinary movie filter smooths small color differences between each pixel and its four nearest neighbors.
A sharp edge reduces the contribution from across that edge. Neural Restoration uses a narrower color range than Smart Upscale because its movie model also removes noise.

The 2× movie model reads the current color and a measure of brightness change from the preceding frame.
Five 24-channel layers predict corrections to the four RGB pixels produced by bilinear scaling.
The player blends stable areas with the previous result. Moving edges receive little or no previous-frame detail.

The still model reads decoded color and local contrast. It suppresses the colored dots that the original palette uses to suggest intermediate shades.
The player processes stills independently, so opening a document or changing the backdrop cannot advance the movie’s frame history.

### Adaptive scenery

The street outside Ruby’s studio illustrates the problem. Its 632 × 472 photograph uses only 231 palette entries.
Sharpening the palette dots can turn a wall into a rippled surface or merge two reflections in a window.

The player matches decoded colors against 69 distinct photographs used by 75 resources in `src/scenery.inc`.
A matched background gets a dedicated 2× model. At 6×, the filter uses edges in that image to adjust narrow features such as brickwork and window frames.
The adjustment fades on flat surfaces. A separate portrait in front of the room keeps its own processing.

### Travel movies

The three trips in `MOVIES1/NIS` (`140.MOV`, `141.MOV` and `142.MOV`) run at 15 fps.
Their model reads the original Cinepak block pattern in each 256 × 192 frame.
It measures brightness gradients, color changes two pixels apart and detail inside each 2 × 2 cell.

The filter builds a 2× RGB image and stabilizes it across nearby frames.
The 6× stage takes its base color from that image to keep the block grid out of the 1536 × 1152 result.
It averages similar colors on pavement and sky and reduces the averaging near wires and rooflines.

Other exterior shots in `MOVIES1/NIS`, `MOVIES1/NEWSNIS1` and `MOVIES2/NEWSNIS2` use the movie model with a lighter edge correction.
A matched face takes priority over either scenery treatment.

### Face detail on the English discs

The player looks up a signature of the unfiltered pixels to find face position, angle, scale and confidence.
It stores geometry and learned coefficients. No face detector runs during playback.
Different encodes or decoder output can miss a match. Unmatched frames keep the full-frame result.

| Source table | Signatures | Use |
| --- | ---: | --- |
| `src/face_tracks.inc` | 72,619 | Prominent movie faces in both neural filters |
| `src/small_face_tracks.inc` | 14,964 | Additional positions across 61 shots in Neural Restoration |
| `src/still_faces.inc` | 247 | Portrait stills in Neural Restoration. Five more stills share the small movie table. |

The initial scan covered 140,550 frames from all 414 movies. It found usable face positions on 72,723 frames in 267 movies. Repeated frames share a signature.
The [full timing check](disc-profile.md#full-decode-and-scene-captures) counts 140,555 frames across all 414 movies.

The shared portrait model aligns a 128 × 128 crop to the eyes and predicts a 256 × 256 result.
It uses changes since the previous crop and approximate eye and mouth positions. Smart Upscale adjusts large-face contrast.
Neural Restoration also uses a 17-point color curve and a texture model. Ruby’s close-ups receive the strongest color adjustment.
The result can look brighter than the source.

### Small faces in Neural Restoration

The small portrait model keeps the crop aligned with the disc’s compression grid. It estimates 4× brightness and 2× color corrections and blends them into the 6× picture inside a soft ellipse.
The effect tapers as eye spacing increases from 26 to 37 source pixels.
A reviewed small-face position takes priority for this pass. In one group shot, that keeps the filter on Ruby for 15 frames when the main table selects someone behind her.

Eleven small courtroom movies use the palette pattern found in still photographs.
Five Ruby and Yvonne shots start with the exact image shown while choosing a question. Passing both through the same filter makes their restored pixels match at the cut.
The other shots retain their differences in pose or lighting.

### Reconstruction at up to 6×

The ordinary 6× decoder gives the original sample 21% of the weight and the mean of the corresponding 2 × 2 restored block 79%.
Seven 24-channel layers use neighboring brightness differences and detail within that block to predict 36 brightness corrections.
The decoder limits large changes and keeps the opacity of the interpolated picture. Titles and inputs wider than 640 or taller than 480 stay at 2×.

For consecutive movie frames, the player checks whether the 3 × 3 source neighborhood stayed identical.
Where it did, each output channel can move up to two levels toward the previous displayed value. Differences of ten levels or more get no correction.
Inside a small portrait the limits are six and eighteen levels. Stills use no frame history.

## Character redraw

A final pass adds estimated hair strands and fabric weave to eligible 6× frames and portrait stills.
The shader uses source shading, edges, scale, color and tracking confidence to decide where to apply the texture.
On very distant subjects it reduces hair detail and limits fabric detail to strongly saturated red clothing.
It skips untracked shots, overlapping face tracks, tiny subjects and small courtroom insets.

Two rectangles protect the restored face. One stays upright and the other rotates with the head.
Each extends 1.48 eye spacings horizontally and 1.63 vertically from the tracked center.
The shader keeps every pixel inside either rectangle and fades in beyond the boundary.
This pass preserves opacity and stays out of the next frame’s history.

The disc survey found 79,704 eligible frames in 308 movies, with 79,597 unique signatures.
Eligibility allows the pass to run. Local color and edge checks can still leave a pixel untouched.

Hair and clothing follow separate motion estimates. Most shots use two translations.
For 660 frames in three Ruby shots, two 48 × 40 displacement grids track finer movement.
The frame signature selects the correct position after a pause or seek. Static portraits use zero translation.

The RGB decoder reads `character-redraw.dat` beside the executable in a build or Windows ZIP and under `/usr/share/inthe1stdegreeenhanced/` on Debian.
It checks the file layout and checksum before reading the model. The file contains learned features and motion data, with no movie frames.
The source is in `src/character.inc` and `src/character_redraw.inc`.

### Blending the witness into the room

An interview movie can include its own compressed copy of the room. When that copy meets the still backdrop, a rectangle can become visible around the witness.
At 6×, `src/scene_composite.cpp` compares 2 × 2 blocks of the original movie or portrait with the corresponding part of the room.

Only matches connected to a visible edge of the movie can reveal the restored backdrop.
The blend changes gradually on matching blocks. Strong movement, a large color difference or contact with a tracked face restores full movie opacity immediately, even at block corners.
The transition is narrower near the outer edge so the grain of the movie does not trace a rectangle through the room. Tiny insets use a smaller adjustment.
Dark hair and suits can match the shadows in a painting or wood panel. The player protects the area just above the eyes in shadow and limits how far a dark backdrop can show through the movie.

The hair and clothing pass sometimes picks up part of the room behind a witness.
While a face is tracked, the compositor can show the room through that extra texture only after repeated agreement with the backdrop across the surrounding patch.
It keeps the movie wherever the match is uncertain. Still images start with no history.
Cuts, skipped frames and changes to the movie's placement discard the previous blend.
All of this changes opacity on the display copy. The character models, restored RGB values and neural history stay intact.

At the window behind Looper in Disc 2 scene 3505, the old movie changed the white highlight from RGB (255, 255, 255) to (252, 238, 251).
Both sides now measure (255, 255, 255). Where a person moves or the two images disagree, the player keeps the movie and some of its grain.

## How playback works

The filter runs in its own OpenGL 3.3 context and needs floating-point render targets.
The player pauses the clock and audio while switching filters. The first use can take longer while the driver compiles the shaders.
With Neural Restoration selected, the player can preload up to 8 MiB of compressed data for a short clip before starting its clock. Larger movies stream from the disc image.

The decoder queues up to eight frames. The player can prepare one frame ahead when it is due within 75 ms and holds the current picture until the new timestamp.
If two frames are due and the first is less than 100 ms late, it can show both on successive updates. After a longer stall, it catches up to the latest due picture.

For movies with sound, the player estimates audio position from the submitted samples and SDL’s queue.
The video schedule can shift by at most 1 ms per update, up to 250 ms in either direction.
Narration, music and game timers keep their own clock. A file change, seek, resize of the source, filter change, detected cut or timestamp gap of at least 100 ms resets movie history.

The artwork cache holds at most 128 enlarged textures and 96 MiB of pixel data. The renderer, originals, movie queue and shader buffers use additional memory.
Cache entries depend on decoded color, transparency, dimensions and content type. A portrait blended into a room also depends on the backdrop and position.
The least recently used textures go first. Opening a different disc set clears the cache.

### If a filter is unavailable

| What failed | What the player shows |
| --- | --- |
| Main neural movie filter | **Soft** for the session. The saved preference is retried at launch. |
| 6× decoder | The 2× result |
| Face or small portrait shader | The image from the preceding pass |
| RGB redraw model or shader | The embedded brightness model, if available |
| Travel or scenery model | The general movie or still filter |
| Still restoration or texture upload | Local interpolation for stills, or original artwork if the upload fails |

The old `face_detail` and `denoise` preferences disappear on the next settings save.
The player accepts `--no-face-detail` and `--no-denoise` for older shortcuts and ignores both.

## Measurements

These tests answer different questions. Comparisons with the disc measure changes to the recorded pixels.
Comparisons with generated 4K studies measure how closely a filter can reconstruct a study from a smaller copy.
Neither can verify detail missing from the original recording. Errors and brightness changes below use a 0–255 scale.

### Face protection and texture shimmer

A comparison with the preceding 6× build covered 1,169 frames from 18 movies and six stills.
All 422,489,410 samples inside the protected face regions matched exactly. Opacity matched across every image.
The two scenery stills and the street control also matched.

The tradeoff was visible in stationary areas. Among changed pixels with identical 3 × 3 source neighborhoods, the average green-channel change between frames rose from 0.13 to 0.97.
That can appear as shimmer in grainy shots. A separate comparison with the Ruby prototype found identical protected faces and opacity on all 660 frames. Other color samples differed by at most one level.

The earlier brightness model also preserved the protected areas in 80 frames from each of 13 movies and six stills.
On the reserved hearing portrait it increased fine contrast, but mean absolute brightness error rose from 8.78 to 8.81 on hair and from 5.69 to 5.75 on clothing.

### Background compositing

The source check covered all 110,949 frames of 358 movies with one aligned backdrop across the two English discs.
It used the original colors and face tracks, with character redraw excluded. Large jumps in background weight on nearly stationary blocks fell from 12,523,297 to 103,761.
This counts block changes of at least 96 on a 0–255 scale. Multiple blocks can contribute to one visible flash.

The separate display check compared the previous and stabilized blends on 1,328 restored frames from 76 movies.
It included the 38 clips flagged in the earlier audit. The same patches were measured on both versions before video compression.

| What the audit flagged | Clips | Previous blend | Stabilized blend |
| --- | ---: | ---: | ---: |
| Sudden texture change, mean absolute channel change between the selected frames | 21 | 10.37 | 1.24 |
| Visible join, mean absolute channel difference from the room on matching pixels | 11 | 5.72 | 1.37 |

Both measures use a 0–255 scale. Every selected patch improved on its corresponding measure.
All 288,855,042 samples inside the tracked face ellipses stayed fully opaque. All ten matching stills and movie openings remained identical.
The same opacity check passed for nine hand-selected patches of hair and clothing over five frames each. This included the dark sleeve of Simon’s jacket against the wood panel.
Some grain remains next to moving profiles. In six other clips the disc cuts off hair or fingers at the edge of the movie. The compositor leaves those shapes alone.

The small portrait filter also reuses interpolated rows within a frame.
Its output matched the previous calculation exactly in 100 test crops, including faces clipped by the screen edges.

### Small portraits

Ten original movies contributed 80 frames each, with equal weight per movie.
The small portrait pass reduced the visible compression grid, but the result moved farther from the recorded pixel values.

| Measure | Earlier 6× | With small portraits |
| --- | ---: | ---: |
| Frames receiving either face pass | 397 of 800 | 797 of 800 |
| Brightness step at block boundaries relative to the interior | 1.388× | 1.083× |
| Mean frame-to-frame brightness change in stationary areas | 0.447 | 0.392 |
| Mean brightness error after reducing to disc resolution | 2.803 | 4.804 |

A boundary ratio near 1 means the block edges stand out less.
In 12 Cinepak-compressed variants of one reserved courtroom portrait, mean absolute brightness error fell from 9.571 to 9.416, RGB error from 10.817 to 10.537 and gradient correlation rose from 0.467 to 0.493.

### Stills and scenery

The travel test measured how much the filter smoothed three patches in matching frames.
It compared brightness at points two source pixels apart horizontally.

| Sample area | Mean absolute difference before | After |
| --- | ---: | ---: |
| Downtown road | 2.35 | 0.29 |
| Hillside road | 1.20 | 0.54 |
| Boatyard sky | 0.57 | 0.31 |

These differences quantify smoothing. They cannot establish how much real texture survived.
All 48 character frames sampled across four other movies matched the previous Neural Restoration output byte for byte.

The scenery update changed 75 of 569 decoded images. All 252 recognized portraits and 28 sampled movie portraits matched the preceding build pixel for pixel.
Across 40 consecutive frame pairs from each of 11 exterior movies, the change in mean brightness variation at stationary pixels stayed below 0.002 per clip.

| Comparison | Earlier filter | Updated filter |
| --- | ---: | ---: |
| General still model, RGB error on 112 simulated loft tiles at 2× | 12.174 | 10.970 |
| Same tiles, 6× output reduced to 2× | 11.731 | 11.418 |
| Scenery model, RGB error on 140 simulated loft tiles reduced to 2× | 10.75 | 10.35 |
| Street photograph, error in strong brightness differences | 6.77 | 3.57 |

The street test averages each 6 × 6 block back to one pixel and compares signed brightness differences between opposite neighbors where the original difference exceeds 24.
The loft study was held out of training and used to evaluate settings.

### 6× decoder

Before the small portrait update, two decoder versions processed 80 consecutive frames from each of 12 movies and four stills.
Both matched 384 movie portraits. Five clips had supplied training pairs. Four clips were excluded from both training and model selection.

| Mean absolute brightness difference, with equal weight per scene | Earlier 6× | Revised 6× |
| --- | ---: | ---: |
| Movies reduced to the disc grid versus the original | 2.863 | 2.265 |
| Frame-to-frame change in stationary areas | 0.274 | 0.111 |
| Stills reduced to the disc grid versus the original | 3.028 | 2.316 |

Here, “stationary” means that a source pixel and its four direct neighbors retained the same RGB values.
On the four excluded clips, brightness error fell from 3.313 to 2.439 and stationary variation from 0.181 to 0.071.
Smoothing alone can also reduce variation.

Two generated studies were tested at three scales and two blur settings. Higher gradient correlation indicates closer agreement in edge position and direction.

| Reserved study | Brightness error, earlier → revised | Gradient correlation, earlier → revised |
| --- | ---: | ---: |
| Disc 1 loft | 17.735 → 16.785 | 0.356 → 0.383 |
| Disc 2 courtroom close-up | 4.340 → 4.049 | 0.601 → 0.651 |

### Earlier 2× studies

The initial full-frame comparison used 497 frames from six held-out movies.
The target was an offline restoration using motion compensation and Real-ESRGAN 2×, with GFPGAN 1.4 on selected close-ups.

| Mean absolute RGB error against the offline target | Frames | Smart Upscale | Neural Restoration |
| --- | ---: | ---: | ---: |
| Hayes and Looper | 145 | 2.437 | 2.060 |
| Drive, studio and courtroom shots | 352 | 3.712 | 3.283 |
| All six movies | 497 | 3.340 | 2.926 |

The following comparisons measured individual changes to the 2× filter. Each used its own preceding build as the baseline.

- **Face alignment.** On 468 matched frames, eye and mouth RGB error fell from 4.157 to 3.906 and local brightness detail error from 1.957 to 1.830. Ruby’s whole inner-face error rose from 6.58 to 6.72. In a separate sample of one frame per movie, 160 of 162 matched the reference more closely.
- **Contour and texture.** Across 832 frames, contrast increased by 10.3% at existing edges and 25.5% around eyes and mouths. Mean brightness variation in unchanged areas rose from 0.033 to 0.048.
- **Reconstruction.** After averaging 2 × 2 blocks back to disc resolution, mean brightness error fell from 2.83 to 2.28 for the 832 movie frames and from 2.89 to 2.42 for four stills. All 79 held-out test tiles had lower mean squared brightness error.
- **Color and finish.** The 95th percentile of estimated eye and mouth displacement fell from 0.126 to 0.099 source pixels over 1,392 measurements. Mean brightness difference from the disc rose from 2.28 to 3.15 and variation in unchanged areas rose from 0.045 to 0.072.

### Playback timing

At 15 fps, a frame lasts 66.7 ms. The Linux tests used an RTX 4060, SDL OpenGL and dummy audio.
The rows come from different stages of development and use different clips. They exclude loading and first-frame preparation.

| Build and sample | Frames presented | Median work per frame | 95th percentile |
| --- | ---: | ---: | ---: |
| Stabilized background blend, 18 clips at 1080p | 6,481 of 6,481 | 22.1 ms | 53.0 ms |
| Background compositing, 10 clips at 1080p | 2,851 of 2,853 | 38.3 ms | 73.1 ms |
| Same build and clips, second run | 2,853 of 2,853 | 30.9 ms | 69.8 ms |
| Character redraw, 10 clips | 1,687 of 1,687 | 46.7 ms | 74.1 ms |
| Brightness detail, 9 clips | 2,700 of 2,700 | 25.55 ms | 34.89 ms |
| Scenery update, 11 exterior clips | 4,298 of 4,298 | 10.4 ms | 15.6 ms |
| Dedicated travel model, all 3 trips | 1,864 of 1,864 | 9.2 ms | 13.9 ms |
| Small portraits, 6 clips | 1,567 of 1,567 | 23.3 ms | 39.3 ms |
| Courtroom and interview transitions, 15 clips | 3,344 of 3,344 | 11.0 ms | 32.1 ms |
| Still and movie transitions, 3 Ruby clips | 450 of 450 | 35.7 ms | 39.4 ms |

The 18-clip test used six groups of movies in their original positions over restored rooms. The player composited every presented frame and used character redraw on 2,347.
98 frames took longer than 66.7 ms. The player can prepare the next frame ahead of time.

The first of the two earlier 10-clip runs skipped one frame in Ruby’s interview and one in Simon’s testimony while other graphics jobs were running.
The repeat presented every frame, including 173 that took longer than 66.7 ms to process.
Across the earlier 415-frame check, the original opacity calculation took a median 2.9 ms and 6.6 ms at the 95th percentile.

Opening each travel movie and preparing its first frame took 102–367 ms.
Two downtown frames exceeded the 66.7 ms interval, peaking at 136.2 ms. The queue covered both.
A repeat of the 538-frame downtown clip peaked at 31.8 ms and skipped no frames.

The redraw ran on 1,658 frames. Opening a clip and preparing the first picture took 82–396 ms.
Advance preparation let the player show every frame even though 199 took longer than 66.7 ms to process.
This leaves little spare time in some shots. If playback stutters, try **Smart Upscale** or **Soft**.

The earlier Windows tests used an Intel Core i7-1185G7 with Iris Xe graphics, a hidden Direct3D 11 window and dummy audio. **These results cover the 2× builds only.**

| Sample | Frames presented | Average fps | 95th percentile of work per frame |
| --- | ---: | ---: | ---: |
| Smart Upscale, four movies | 528 of 528 | 14.997 | 19.57 ms |
| Neural Restoration, same four movies | 528 of 528 | 14.986 | 26.78 ms |
| Neural Restoration with portrait color and texture, four movies | 528 of 528 | 14.99 | 35.63 ms |
| Earlier whole-game build, ten movies | 3,957 of 3,958 | 14.996 | 25.94 ms |
| Same build, four office recordings | 1,380 of 1,380 | 12.006 | 20.20 ms |

The ten-movie run lost one frame during a 146 ms stall in `MOVIES1/NIS/141.MOV`.
The office recordings mix 66.67 ms and 100 ms frame holds. The 95th percentile of the absolute audio queue offset was 21.33 ms for the movies and 16 ms for the recordings.
Queue timing excludes physical speaker and monitor latency.

### Controls and cache

An earlier Windows review compared 70 screens and 395 buttons across both discs. All button actions, positions and picture timestamps matched.
Averaging the enlarged buffers recovered all 11 evidence images exactly.

The Linux review compared Original and Neural Restoration at three points in each of 347 replies. It checked the question screen, cutaway and next decision.
All 1,041 comparisons preserved the controls and playback position. No artwork fell back to interpolation.

On the RTX 4060, increasing the artwork cache reduced neural artwork builds from 1,154 to 531 and median redraw time after skipping from 50.8 ms to 3.3 ms.
This test measures the first restored draw in a hidden SDL software renderer.

## Reproduction

The following Linux commands use a [source build](https://github.com/Shin-Aska/InThe1stDegreeEnhanced#building-from-source) with tests enabled, a working OpenGL display and both English discs.
Run them from the repository root. Adjust the build directory and image paths to match your system. Either disc can be a CUE sheet.

### Check the filters and controls

```sh
build_dir=build
first=discs/1STDEGREE1.iso
second=discs/1STDEGREE2.iso

"$build_dir/test-video-filter" --gpu "$first" "$second"
"$build_dir/test-story-player" "$first" "$build_dir/reply-review" \
  --test-replies "$second" tests/reply_routes.txt --review-art
```

The first command checks the GPU filters, portrait placement, scene blending, opacity, history resets and mode changes.
Omit both disc paths to run only the synthetic GPU checks. The regular headless CTest run exercises the **Soft** fallback.

The second command checks the 347 reply routes in `tests/reply_routes.txt`.
Expect 1,041 data rows in `reply-review/art.csv`. The columns include first and repeated draw times, cache hits, texture builds, fallback count and button count.
Add `--capture` only if you want both versions of every screen. The 2,082 BMPs used about 8.3 GB in the Linux test.

### Measure playback

Use the same paths in the same shell. The first two commands compare a five-second movie on its own.
The third plays all three travel movies and checks that the dedicated filter stays active.
The last one opens scene 3505 from Disc 2 with the witness and backdrop together.

```sh
SDL_AUDIO_DRIVER=dummy "$build_dir/test-story-player" "$first" "$build_dir/smart" \
  --benchmark-smart "$second" MOVIES1/RQZACK/RA0062.MOV
SDL_AUDIO_DRIVER=dummy "$build_dir/test-story-player" "$first" "$build_dir/remastered" \
  --benchmark-remastered "$second" MOVIES1/RQZACK/RA0062.MOV
SDL_AUDIO_DRIVER=dummy "$build_dir/test-story-player" "$first" "$build_dir/travel" \
  --benchmark-remastered "$second" MOVIES1/NIS/140.MOV MOVIES1/NIS/141.MOV MOVIES1/NIS/142.MOV
SDL_AUDIO_DRIVER=dummy "$build_dir/test-story-player" "$first" "$build_dir/scenes" \
  --benchmark-scenes "$second" 2/3505
```

Each run writes `remastered-playback.csv` in its own output directory, including the Smart Upscale run.
The console reports first-frame preparation separately. Check the presented frame count and the `skipped` column before comparing `work_ms`.
The `composited` column indicates whether the backdrop contributed to the displayed frame.
To repeat the ten-scene check at 1920 × 1080, replace `2/3505` in the last command with
`2/223 1/3007 1/2024 1/2025 1/100 2/3505 2/3503 2/2515 2/3062 2/3501`.
The 18-scene test used six invocations with the following groups in order. Use a separate output directory for each group.

```text
2/2041 1/3009 2/3046 2/2514 1/383
2/5200
2/223 1/3007 1/2024 1/2025 1/100
2/3505 2/3503 2/2515
2/3062 2/3501
2/3026 2/306
```

Each pair selects the disc and the scene asset. The benchmark plays the first eligible movie in each asset.

In one Linux run on Intel UHD Graphics 770, both filters passed the functional checks.
Smart Upscale presented all 75 frames of the five-second clip. Neural Restoration presented 72 of 75, 1,829 of 1,864 across the three trips and 197 of 200 in the courtroom scene.

## Training data and models

The [source archive](https://github.com/Shin-Aska/InThe1stDegreeEnhanced/releases) contains exported coefficients, frame signatures and alignment data.
The original training scripts, private reference images and checkpoints in `research/realtime` are outside the release.
You can build the player, run the checks above and compare the exported models without those files. Repeating the original training would require the private inputs.

### Model inventory

The files below live in `src/` except for `models/character-redraw.dat`. The GPU implementation is in `src/neural_upscale.cpp`.

| Component | Coefficients | Source |
| --- | ---: | --- |
| 2× movie restoration | 24,324 | `remaster_weights.inc` |
| General stills and scenery | 24,324 each | `still_weights.inc`, `scenery_weights.inc` |
| Travel movies | 35,604 | `travel_weights.inc` |
| Aligned faces, including cast biases | 35,796 | `face_weights.inc` |
| Small portraits | 93,656 | `small_portrait_weights.inc` |
| Contour and portrait texture | 3,496 and 6,388 | `detail_weights.inc`, `portrait_detail_weights.inc` |
| 2× brightness reconstruction | 8,132 | `reconstruction_weights.inc` |
| 6× decoder | 40,812 | `resolution_weights.inc` |
| Character brightness | 925 | `character_weights.inc` |
| Hair and fabric RGB decoder | 1,140 | `models/character-redraw.dat` also contains feature grids and motion data |

The SHA-256 digest of `src/remaster_weights.inc` is `84fe5c093108a7bd965ea65ee5653b43e6bee7d286ee08282443756dff891c40`.

### Training history

The original 2× model began with 335 paired frames of Ruby, Simon, Yvonne and James.
The expanded training set used 2,607 distinct pairs from 28 movies. Six separate movies supplied 497 evaluation frames, with no identical source frames across the split.

| Stage | Training details |
| --- | --- |
| 2× pilot | 3,200 steps with 16 channels and seed 2381, then 3,200 with 24 channels, seed 3091 and a local contrast loss |
| Expanded 2× model | 8,000 more steps with seed 4537, 10 crops per batch, learning rate 0.001 and four CPU threads. Stabilization was enabled for evaluation and export. |
| Aligned faces | 1,039 close-ups plus 704 examples across 233 movies, totaling 1,728 distinct input signatures. Two runs of 3,000 and 6,800 steps used seeds 713 and 1321. |
| First still model | 4,800 steps from the expanded movie weights with seed 7150 |

Later models used reductions of generated 4K ImageGen studies. These pictures can differ from the discs in expression, lighting, framing and lettering.
Training used PyTorch on an RTX 4060. The loft and courtroom close-up studies supplied evaluation material for the 6× model.

- **6× decoder.** Five stages totaled 97,500 updates. Eight studies were reduced at six scales with varying blur, Cinepak compression and palette dithering. The player’s 2× models processed those reductions. Another 128 adjacent frame pairs from eight movies provided motion and brightness constraints.
- **Palette stills.** The model used 3,584 pairs and 50,000 updates. The final 20,000 included local color variations from disc artwork. The scenery model started from those weights and used 2,940 examples from five studies for 30,000 additional updates.
- **Travel movies.** The model trained on 9,216 pairs from the three trips, four 4K studies and synthetic lines and gradients. Training included reducing movie crops and recompressing them with Cinepak. The selected checkpoint used 24,000 initial updates and 16,000 more with simulated color and block errors. Another 576 validation pairs came from separate sections of the three movies.
- **Small portraits.** Three stages totaled 82,000 updates using the Ruby, Simon and judge studies and 1,433 larger face crops from 61 movies. Training included simulated block errors and 6,144 Cinepak-compressed samples.
- **Portrait texture.** Another 2,250 steps on the two Ruby studies emphasized fine texture while limiting changes to broad shadows. The color curve in `portrait_tone.inc` comes from those same two portraits.
- **Character redraw.** The brightness model trained for 12,000 updates. The RGB decoder used 7,500 steps on the Ruby study. With the decoder fixed, another 4,500 steps fitted four hair and four fabric samples based on the Ruby, Simon, judge and courtroom studies.

### Optional GPU training on Linux

The `tools/restoration` launcher requires Linux x86-64, Bubblewrap, Python 3 with `venv` and an NVIDIA driver.
The original setup used Python 3.14 and an RTX 4060. This environment is optional for building and playing the game.

From the repository root, run `setup` once to download the packages in `tools/requirements-restoration.txt` and their GPU libraries.
Run `check` to validate the exported models offline.

```sh
tools/restoration setup
tools/restoration check
```

The check compares CPU and CUDA predictions for the 6×, still, travel, small portrait and character models. It verifies the redraw checksum and motion tables.
It also takes one optimizer step in memory using a private interview crop if present or a synthetic patch otherwise. It saves no weights.

Use `tools/restoration python` for an interactive session. The launcher mounts the checkout read-only at `/project` and makes `.ai/` the only persistent writable directory.
The virtual environment, private home, caches and models live there. Save experiments under `.ai/runs/`.
Only `setup` and commands prefixed with `tools/restoration --online` have network access.

Activating the virtual environment directly bypasses the sandbox. To remove it, stop experiments, back up any results you want from `.ai/runs/` and remove `.ai/`.
The exported models and private references under `research/` live outside that directory.
