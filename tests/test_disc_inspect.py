# SPDX-License-Identifier: GPL-3.0-only
import hashlib
from pathlib import Path
import subprocess
import sys
import tempfile


SAMPLES = {
    "1STDEGREE1": {
        "RSRC1/ASSETLI1.MHK": "f6a5c26a2d9f653ffc37de5eb8f815f7fa9e590f14e69a2731bff6b36763f73c",
        "MOVIES1/CLOSNEWS/410.MOV": "1f06c95efed595e364db7b8224317aa9f68fbc5a9728c6c1928152118cb204d1",
    },
    "1STDEGREE2": {
        "RSRC2/ASSETLI2.MHK": "574afdaf3c3950f56034dc8cafc41392c74ad9b9682c50ff36182463c8d19e54",
        "MOVIES2/DEFWITN/305.MOV": "3c96241c52fe1184459ca1ea7c88d474a0243d98cc953478df2e5b1a04d2a1fa",
    },
}


def run(cli, *args, error=None):
    result = subprocess.run(
        [cli, *args], capture_output=True, encoding="utf-8", timeout=30
    )
    if error is None:
        assert result.returncode == 0, (args, result.stderr)
    else:
        assert result.returncode == 1, (args, result.returncode, result.stdout)
        assert error in result.stderr, (args, error, result.stderr)
    return result.stdout


def both_endian(number, width):
    return number.to_bytes(width, "little") + number.to_bytes(width, "big")


def record(name, block, size, *, directory=False):
    length = 33 + len(name) + int(len(name) % 2 == 0)
    data = bytearray(length)
    data[0] = length
    data[2:10] = both_endian(block, 4)
    data[10:18] = both_endian(size, 4)
    data[18:25] = bytes((95, 7, 26, 0, 0, 0, 0))
    data[25] = 2 if directory else 0
    data[28:32] = both_endian(1, 2)
    data[32] = len(name)
    data[33 : 33 + len(name)] = name
    return data


def fixture_blocks(files, label=b"TESTDISC", directory=b"MOVIES"):
    blocks = [bytearray(2048) for _ in range(40)]

    # A boot record can precede the primary descriptor.
    blocks[16][:7] = b"\x00CD001\x01"
    primary = blocks[17]
    primary[:7] = b"\x01CD001\x01"
    primary[40:72] = label.ljust(32)
    primary[80:88] = both_endian(len(blocks), 4)
    primary[128:132] = both_endian(2048, 2)
    primary[156:190] = record(b"\0", 20, 4096, directory=True)
    blocks[18][:7] = b"\xffCD001\x01"

    root_entries = (
        record(b"\0", 20, 4096, directory=True),
        record(b"\1", 20, 4096, directory=True),
        record(directory, 22, 2048, directory=True),
    )
    root_data = b"".join(root_entries)
    blocks[20][: len(root_data)] = root_data
    empty_entry = record(b"EMPTY.;1", 39, 0)
    blocks[21][: len(empty_entry)] = empty_entry

    child_entries = [
        record(b"\0", 22, 2048, directory=True),
        record(b"\1", 20, 4096, directory=True),
    ]
    file_block = 25
    for name, content in files.items():
        child_entries.append(record((name + ";1").encode("ascii"), file_block, len(content)))
        for offset in range(0, len(content), 2048):
            part = content[offset : offset + 2048]
            blocks[file_block][: len(part)] = part
            file_block += 1
    child_data = b"".join(child_entries)
    blocks[22][: len(child_data)] = child_data
    return blocks


def write_raw(path, blocks):
    # The CUE starts this track one physical sector into the image.
    sector_header = bytes((0,)) + b"\xff" * 10 + bytes((0, 0, 2, 0, 1))
    with path.open("wb") as image:
        image.write(bytes(2352))
        for block in blocks:
            image.write(sector_header)
            image.write(block)
            image.write(b"\x7d" * 288)


def test_synthetic(cli):
    with tempfile.TemporaryDirectory(prefix="disc-inspect test ") as directory:
        root = Path(directory)
        media = root / "media files"
        media.mkdir()
        image = media / "caf\u00e9 disc.bin"
        cue = root / "fixture.cue"
        cue_source = (
            'REM synthetic fixture\r\nFILE "media files/caf\u00e9 disc.bin" BINARY\r\n'
            "  track 01 mode1/2352\r\n  index 01 00:00:01\r\n"
        )
        cue.write_bytes(cue_source.encode("utf-8-sig"))

        files = {"FRAMES.DAT": bytes(range(256)) * 13 + bytes(37)}
        for size in (55, 56, 63, 64, 65):
            files[f"LEN{size}.DAT"] = bytes(range(size))
        blocks = fixture_blocks(files)
        write_raw(image, blocks)
        iso = root / "caf\u00e9 disc.IsO"
        iso_data = b"".join(blocks)
        iso.write_bytes(iso_data)
        indexed = root / "indexed.cue"
        indexed.write_text('FILE "indexed.bin" BINARY\nTRACK 01 MODE1/2048\nINDEX 01 00:00:01\n', encoding="ascii")
        (root / "indexed.bin").write_bytes(bytes(2048) + iso_data)

        for disc, sector_size in ((cue, 2352), (iso, 2048), (indexed, 2048)):
            info = run(cli, "info", disc)
            assert "Volume: TESTDISC\n" in info, info
            assert f"Track: MODE1/{sector_size}\n" in info, info
            assert "ISO 9660 blocks: 40\n" in info, info
            assert run(cli, "list", disc).splitlines() == ["DIR\t-\tMOVIES", "FILE\t0\tEMPTY"]
            assert "FILE\t3365\tFRAMES.DAT\n" in run(cli, "list", disc, "/movies")
            for name, content in files.items():
                path = f"movies\\{name.lower()};1"
                digest = hashlib.sha256(content).hexdigest()
                assert run(cli, "hash", disc, path).strip() == f"{digest}  {path}"
            assert run(cli, "hash", disc, "EMPTY").split()[0] == hashlib.sha256(b"").hexdigest()
            run(cli, "hash", disc, "MOVIES/UNKNOWN", error="path component not found")
            run(cli, "hash", disc, "MOVIES", error="Path is a directory")

        iso.write_bytes(iso_data[:-2048])
        run(cli, "info", iso, error="volume size is out of range")
        iso.write_bytes(iso_data[:-1])
        run(cli, "info", iso, error="incomplete 2,048-byte block")
        iso.write_bytes(bytes(len(iso_data)))
        run(cli, "info", iso, error="Invalid ISO 9660 volume descriptor")

        invalid = root / "invalid.cue"
        for source, error in (
            (cue_source.replace("caf\u00e9 disc.bin", "absent.bin"), "Could not open image"),
            (cue_source.replace("mode1/2352", "MODE2/2352"), "TRACK 01 MODE1/2352"),
            (cue_source.replace("00:00:01", "00:00:75"), "seconds or frames are out of range"),
        ):
            invalid.write_bytes(source.encode("utf-8"))
            run(cli, "info", invalid, error=error)

        image_data = image.read_bytes()
        image.write_bytes(image_data[:-2352])
        run(cli, "info", cue, error="volume size is out of range")
        image.write_bytes(image_data[:-1])
        run(cli, "info", cue, error="incomplete raw sector")


def verify_originals(cli, discs):
    for disc, (volume, files) in zip(discs, SAMPLES.items(), strict=True):
        info = run(cli, "info", disc)
        assert f"Volume: {volume}\n" in info, info
        for path, expected in files.items():
            parent, filename = path.rsplit("/", 1)
            listing = run(cli, "list", disc, parent)
            assert any(line.endswith(f"\t{filename}") for line in listing.splitlines()), listing
            actual = run(cli, "hash", disc, path).strip()
            assert actual == f"{expected}  {path}", (disc, actual, expected)
            print(f"{expected}  {volume}/{path}")


if __name__ == "__main__":
    executable = Path(sys.argv[1]).resolve()
    if len(sys.argv) > 2:
        verify_originals(executable, map(Path, sys.argv[2:]))
    else:
        test_synthetic(executable)
