#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
# Run with a verified release AppImage on an x86-64 build host with rpmbuild.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
image=$(realpath "${1:?pass the verified AppImage}")
out=$(realpath -m "${2:?pass a destination folder}")
scratch=$(mktemp -d)
trap 'rm -rf -- "$scratch"' EXIT
cd "$scratch"
"$image" --appimage-extract >/dev/null
appdir="$scratch/squashfs-root"
version=$("$appdir/AppRun" --version | awk '{print $NF}')
[[ "$version" =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]]
rpmbuild --define "_topdir $scratch" --define "appdir $appdir" \
    --define "player_version $version" -bb "$here/player.spec"
rpmfile="$scratch/RPMS/x86_64/inthe1stdegreeenhanced-$version-1.x86_64.rpm"
rpm -K "$rpmfile"
rpm -qp --requires "$rpmfile"
mkdir check
cd check
rpm2cpio "$rpmfile" | cpio -id --quiet
test "$(usr/bin/inthe1stdegreeenhanced --version)" = "In the 1st Degree Enhanced $version"
cmp "$appdir/usr/share/inthe1stdegreeenhanced/character-redraw.dat" usr/share/inthe1stdegreeenhanced/character-redraw.dat
cmp "$appdir/usr/share/inthe1stdegreeenhanced/soundfonts/GeneralUser-GS.sf2" usr/share/inthe1stdegreeenhanced/soundfonts/GeneralUser-GS.sf2
mkdir -p "$out"
cp "$rpmfile" "$out/"
