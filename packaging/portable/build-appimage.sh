#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
app=inthe1stdegreeenhanced
player=$(realpath "${1:?pass the Release player}")
deb=$(realpath "${2:?pass the matching Debian package}")
libs=$(realpath "${3:?pass the build-libraries.sh output directory}")
runtime=$(realpath "${4:?pass the stripped x86_64 AppImage type 2 runtime}")
output=$(realpath -m "${5:?pass an output directory}")
version=$(dpkg-deb -f "$deb" Version)
test "$(dpkg-deb -f "$deb" Architecture)" = amd64
test "$(dpkg-deb -f "$deb" Package)" = "$app"
test "$(LD_LIBRARY_PATH="$libs/lib" "$player" --version)" = "In the 1st Degree Enhanced $version"
mkdir -p "$output"
scratch=$(mktemp -d)
trap 'rm -rf -- "$scratch"' EXIT
root="$scratch/AppDir"
dpkg-deb -x "$deb" "$root"
cd "$root"
private="usr/lib64/$app"
docs="usr/share/doc/$app"
mkdir -p "$private"
cp "$player" "$private/$app"
cp "$libs"/lib/*.so.* "$private/"
ln -s "../../share/$app/character-redraw.dat" "$private/"
ln -s "../../share/$app/soundfonts" "$private/"
cp "$here/launch-linux" "usr/bin/$app"
ln -s "usr/bin/$app" AppRun
ln -s "usr/share/applications/$app.desktop" "$app.desktop"
ln -s "usr/share/icons/hicolor/256x256/apps/$app.png" "$app.png"
ln -s "$app.png" .DirIcon
cp "$libs/source/SDL3-3.4.22/LICENSE.txt" "$docs/licenses/SDL3.txt"
cp "$libs/source/fluidsynth-2.6.3/LICENSE" "$docs/licenses/FluidSynth.txt"
cp "$libs/source/ffmpeg-8.1.4/COPYING.LGPLv2.1" "$docs/licenses/FFmpeg.txt"
cp "$here/AppImage-LICENSE" "$docs/licenses/AppImage.txt"
cp "$here/Portable.md" "$docs/"
test -f "$private/character-redraw.dat"
test -f "$private/soundfonts/GeneralUser-GS.sf2"
test "$(./AppRun --version)" = "In the 1st Degree Enhanced $version"
# A type 2 AppImage stores the SquashFS immediately after its ELF runtime.
mksquashfs . "$scratch/payload" -noappend -comp gzip -all-root -no-xattrs -no-progress -processors 4
cat "$runtime" "$scratch/payload" >"$scratch/image"
chmod 755 "$scratch/image"
test "$("$scratch/image" --appimage-offset)" = "$(stat -c %s "$runtime")"
test "$("$scratch/image" --appimage-extract-and-run --version)" = "In the 1st Degree Enhanced $version"
mv "$scratch/image" "$output/InThe1stDegreeEnhanced-$version-x86_64.AppImage"
