# SPDX-License-Identifier: GPL-3.0-only
from collections import Counter
from pathlib import Path
import json
import os
import struct
import subprocess
import sys
import tempfile


def read_bitmap(path):
    raw = path.read_bytes()
    assert raw[:2] == b"BM", path
    start, = struct.unpack_from("<I", raw, 10)
    width, height, planes, bits = struct.unpack_from("<iiHH", raw, 18)
    assert width > 0 and height != 0 and planes == 1 and bits in (24, 32)
    step = bits // 8
    pitch = (width * step + 3) & ~3
    rows = [raw[start + y * pitch:start + y * pitch + width * step] for y in range(abs(height))]
    return width, abs(height), step, rows[::-1] if height > 0 else rows


def snapshot(exe, disc, movie, time, path, *options):
    env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software")
    if "--video" not in options:
        options = ("--video", "original", *options)
    result = subprocess.run([exe, disc, movie, *options, "--at", str(time), "--snapshot", path],
                            check=True, capture_output=True, text=True, env=env, timeout=45)
    assert movie in result.stdout and "bytes read from the disc image" in result.stdout, result.stdout
    return read_bitmap(path)


def verify_tape(exe, discs, work):
    clip = "MOVIES1/RUBTAPES/RTP_2.MOV"
    disc = discs[0]
    first = snapshot(exe, disc, clip, 6, work / "first.bmp")
    second = snapshot(exe, disc, clip, 9, work / "second.bmp")
    reference = snapshot(exe, disc, clip, 9, work / "explicit.bmp", "--scene",
                         "RSRC1/AL236_1.MHK", "250", "250", "252", "48", "320", "240")
    assert reference == second, "The inferred tape background and opening differ from the disc coordinates"

    width, height, step, early = first
    assert (width, height, step) == second[:3]
    # The 632 × 320 scene is centered in the player's 768 × 420 content area.
    scale = 768 / 632
    stage_y = 54 + (420 - 320 * scale) / 2
    left = int((16 + 252 * scale) * width / 800)
    right = int((16 + 572 * scale) * width / 800 + 1)
    top = int((stage_y + 48 * scale) * height / 520)
    bottom = int((stage_y + 288 * scale) * height / 520 + 1)
    lower_changes = 0
    soft = snapshot(exe, disc, clip, 6, work / "soft.bmp", "--video", "soft")
    assert soft[:3] == first[:3] and soft[3] != early, "Soft did not change the picture"
    for y, (before, after) in enumerate(zip(early, second[3])):
        filtered = soft[3][y]
        if not top <= y < bottom:
            assert before == after == filtered, f"Tape pixels spilled into scene row {y}"
            continue
        assert before[:left*step] == filtered[:left*step] and before[right*step:] == filtered[right*step:], y
        assert before[:left*step] == after[:left*step] and before[right*step:] == after[right*step:], y
        if y >= top + 5 * (bottom - top) // 6:
            lower_changes += sum(before[x:x+3] != after[x:x+3] for x in range(left*step, right*step, step))
    assert lower_changes > 1000, "The lower part of the TV did not receive the new movie frames"

    part = "MOVIES1/YVOTAPES/YTP_1B.MOV"
    composed = snapshot(exe, disc, part, 2, work / "tape-part.bmp")
    reference = snapshot(exe, disc, part, 2, work / "explicit-part.bmp", "--scene",
                         "RSRC1/AL236_1.MHK", "250", "250", "252", "48", "320", "240")
    assert composed == reference, "The second part of the extended tape record lost the TV opening"

    snapshot(exe, discs[1], "MOVIES2/DEFWITN/305.MOV", 2, work / "disc2.bmp")


def verify_office(exe, discs, work):
    env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software")
    path = work / "office.bmp"
    result = subprocess.run([exe, discs[0], "--snapshot", path],
                            capture_output=True, text=True, env=env, timeout=45)
    assert result.returncode == 0, result.stderr
    assert "Office loaded | 3 witness collections | 4 tape collections | 11 documents" in result.stderr, result.stderr
    width, height, step, rows = read_bitmap(path)
    # Sample the photograph inside the office preview, away from its controls.
    colors = {rows[y][x * step:x * step + 3]
              for y in range(height // 3, 2 * height // 3, 7)
              for x in range(width // 2, 9 * width // 10, 11)}
    assert len(colors) > 120, "The office artwork was missing from its preview"


def verify_closing_news(exe, discs, work):
    env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software")
    disc = discs[0]
    for asset in (411, 414):
        path = work / f"news-{asset}.bmp"
        result = subprocess.run([exe, disc, "--asset", "1", str(asset), "--snapshot", path],
                                capture_output=True, text=True, env=env, timeout=45)
        clip = f"MOVIES1/CLOSNEWS/{asset}.MOV"
        assert result.returncode == 0, result.stderr
        assert clip in result.stdout and "bytes read from the disc image" in result.stdout, result.stdout
        assert f"ASET:{asset}" in result.stderr and "tBMP:11000" in result.stderr, result.stderr
        width, height, step, rows = read_bitmap(path)

        def colors(left, top, right, bottom):
            # The 640 × 480 scene fits a 768 × 420 stage at (16, 54) in the player canvas.
            scale = 420 / 480
            x_start, x_end = (round((120 + x * scale) * width / 800) for x in (left, right))
            y_start, y_end = (round((54 + y * scale) * height / 520) for y in (top, bottom))
            return Counter(row[x:x+3] for row in rows[y_start:y_end] for x in range(x_start * step, x_end * step, step))

        assert len(colors(50, 114, 326, 318)) > 100, "The movie did not render in its authored opening"
        assert colors(336, 108, 343, 324).keys() == {bytes(3)}, "The movie crossed the gap before the credits"
        credits = colors(347, 179, 612, 270)
        assert credits[bytes((57, 156, 255))] > 100, "The amber credits did not render from the disc palette"
        assert credits[bytes((209, 164, 76))] > 100, "The blue credits did not render from the disc palette"
        assert credits[bytes(3)] > sum(credits.values()) * .75, "The credits background is missing its transparent pixels"


def verify_scene_edges(exe, discs, work):
    env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software")

    def frame(disc, asset, movie, size, mode):
        path = work / f"scene-{disc}-{asset}.bmp"
        result = subprocess.run([exe, discs[disc - 1], "--asset", str(disc), str(asset),
                                 "--video", mode, "--snapshot", path],
                                capture_output=True, text=True, env=env, timeout=45)
        assert result.returncode == 0, result.stderr
        scale = 1 if mode == "original" else 2
        expected = f"{movie} | {size[0]*scale}x{size[1]*scale}"
        assert expected in result.stdout and "bytes read from the disc image" in result.stdout, result.stdout
        return read_bitmap(path)

    for mode in ("original", "soft"):
        width, height, step, rows = frame(2, 229, "MOVIES2/NEWSNIS2/229.MOV", (256, 192), mode)
        # The news clip fades in from black. The story test checks a lit frame.
        assert rows[round(75 * height / 520)][round(140 * width / 800) * step:][:3] == bytes(3)
        assert rows[round(320 * height / 520)][round(600 * width / 800) * step:][:3] == bytes(3)

        width, height, step, rows = frame(1, 3041, "MOVIES1/SQLETTER/SA0041.MOV", (240, 312), mode)
        # Its final video row extends below the 640 × 320 backdrop and needs clipping.
        below = round((72 + 320 * 1.2) * height / 520)
        start, stop = (round(x * width / 800) * step for x in (340, 540))
        assert all(rows[below][x:x+3] == bytes((12, 8, 5)) for x in range(start, stop, step))

        # A zero alpha channel used to leave the witness stand empty for
        # all 249 frames. Check for Hayes's dark jacket over the wood panel.
        width, height, step, rows = frame(2, 4501, "MOVIES2/HQBRUISE/HA0001.MOV", (128, 84), mode)
        left, right = (round(x * width / 800) for x in (280, 336))
        top, bottom = (round(y * height / 520) for y in (264, 293))
        dark = sum(max(row[x:x+3]) < 68 for row in rows[top:bottom]
                   for x in range(left * step, right * step, step))
        assert dark > (right-left) * (bottom-top) // 4, "Hayes disappeared from the witness stand"


def verify_paired_discs(exe, discs, work):
    first, second = discs
    for disc, movie in ((first, "MOVIES1/RUBTAPES/RTP_2.MOV"), (second, "MOVIES2/DEFWITN/305.MOV")):
        single = snapshot(exe, disc, movie, 2, work / "single.bmp")
        paired = snapshot(exe, second, movie, 2, work / "paired.bmp", "--with-disc", first)
        assert paired[:3] == single[:3], movie
        # The paired session has a different disc label in the menu bar.
        content_start = single[1] // 10
        assert paired[3][content_start:] == single[3][content_start:], movie

    env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software")
    office = subprocess.run([exe, second, "--with-disc", first, "--snapshot", work / "paired-office.bmp"],
                            capture_output=True, text=True, env=env, timeout=45)
    assert office.returncode == 0, office.stderr
    assert "Office loaded" in office.stderr, office.stderr

    duplicate = subprocess.run([exe, first, "--with-disc", first, "--snapshot", work / "duplicate.bmp"],
                                capture_output=True, text=True, env=env, timeout=45)
    assert duplicate.returncode != 0 and "Select one file for Disc 1 and one for Disc 2" in duplicate.stderr


def verify_checkpoint(exe, discs, work, inspector):
    def fingerprint(disc, archive):
        return subprocess.check_output([inspector, "hash", disc, archive], text=True, timeout=15).split()[0]

    first, second = discs
    shared = fingerprint(first, "RSRC1/SHARED.MHK")
    first_assets = fingerprint(first, "RSRC1/ASSETLI1.MHK")
    second_assets = fingerprint(second, "RSRC2/ASSETLI2.MHK")
    prefix = f"IN1D-CASE 1\nshared {shared}\n"
    first_entry = f"1 {first_assets} {json.dumps(str(first), ensure_ascii=False)}\n"
    second_entry = f"2 {second_assets} {json.dumps(str(second), ensure_ascii=False)}\n"
    header = prefix + "discs 2\n" + first_entry + second_entry
    evidence = 'documents 1 357\nrecordings 1\n"MOVIES1/RUBVISIT/100.MOV"\n'
    history = evidence + "answers 2\n1 2000 2001 2003\n2 4500 4502 4504\n"
    env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software")
    case = work / "checkpoint.in1d"

    def resume(text, output="checkpoint.bmp", *discs):
        case.write_text(text, encoding="utf-8")
        return subprocess.run([exe, *discs, "--resume", "--case-file", case, "--snapshot", work / output],
                              capture_output=True, text=True, env=env, timeout=45)

    result = resume(header + "interview 1 2000 2001 2002 1\n" + history, "interview.bmp")
    assert result.returncode == 0, result.stderr
    assert "Case resumed | 2 completed answers | 1 documents | 1 recordings" in result.stderr, result.stderr
    assert "QSET:2002 | 2 choices" in result.stderr, result.stderr

    completed = resume(header + "interview 2 4500 4502 0 0\n" + history, "completed.bmp")
    assert completed.returncode == 0 and "QSET:0 | 0 choices" in completed.stderr, completed.stderr

    for scroll in (0, 230):
        document = resume(header + f"office 2 0 357 {scroll} 7\n" + history, f"doc-{scroll}.bmp")
        assert document.returncode == 0, document.stderr
    assert read_bitmap(work / "doc-0.bmp") != read_bitmap(work / "doc-230.bmp"), "The saved scroll position had no effect"

    missing_disc = json.dumps(str(work / "moved.cue"), ensure_ascii=False)
    moved_header = header.replace(json.dumps(str(first), ensure_ascii=False), missing_disc)
    moved = resume(moved_header + "office 2 0 357 0 7\n" + history, "moved.bmp", first)
    assert moved.returncode == 0, moved.stderr

    single_header = prefix + "discs 1\n" + first_entry
    single_history = evidence + "answers 1\n1 2000 2001 2003\n"
    paired = resume(single_header + "interview 1 2000 2001 2002 0\n" + single_history,
                    "keep-disc-2.bmp", first, "--with-cue", second)
    assert paired.returncode == 0 and paired.stderr.count("1STDEGREE2 |") == 2, paired.stderr

    mismatch = resume(header.replace(first_assets, "0" * 64) + "office 0 0 0 0 0\n" + history)
    assert mismatch.returncode != 0 and "does not match the case save" in mismatch.stderr, mismatch.stderr
    wrong_set = resume(header + "interview 1 2000 2001 2001 0\n" + history)
    assert wrong_set.returncode != 0 and "does not follow the completed answer" in wrong_set.stderr, wrong_set.stderr
    truncated = resume(header + "office 0 0 0 0 0\n" + history[:-8])
    assert truncated.returncode != 0 and "Invalid or incomplete case save" in truncated.stderr, truncated.stderr

    current_header = header.replace("IN1D-CASE 1", "IN1D-CASE 2", 1)
    trial_history = "documents 1 356\nrecordings 0\nanswers 1\n2 2000 2003 2103\ntrial 1\n"
    closing = resume(current_header + "closing 2 2000 2003 2053 0\n" + trial_history, "closing.bmp")
    assert closing.returncode == 0 and "Closing arguments | score 22 / 100" in closing.stderr, closing.stderr
    for viewed, status in ((0, "ready"), (1, "viewed")):
        verdict = resume(current_header + f"verdict 5400 5425 {viewed}\n" + trial_history, f"verdict-{viewed}.bmp")
        assert verdict.returncode == 0 and f"murder ASET:5425 | score 22 | {status}" in verdict.stderr, verdict.stderr

    wrong_verdict = resume(current_header + "verdict 5401 5428 1\n" + trial_history)
    assert wrong_verdict.returncode != 0 and "verdict does not match this case record" in wrong_verdict.stderr
    wrong_topic = resume(current_header + "interview 2 0 0 start 0\n" + trial_history.replace("2003 2103", "2002 2103"))
    assert wrong_topic.returncode != 0 and "saved question does not belong to this topic" in wrong_topic.stderr


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="cue-play-") as directory:
        checks = {"tape": verify_tape, "office": verify_office, "paired": verify_paired_discs, "checkpoint": verify_checkpoint,
                  "closing-news": verify_closing_news, "scene-edges": verify_scene_edges}
        discs = (Path(sys.argv[2]).resolve(), Path(sys.argv[3]).resolve())
        checks[sys.argv[4]](Path(sys.argv[1]).resolve(), discs, Path(directory), *map(Path, sys.argv[5:]))
