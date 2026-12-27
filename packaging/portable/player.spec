# SPDX-License-Identifier: GPL-3.0-only
Name: inthe1stdegreeenhanced
Version: %{player_version}
Release: 1
Summary: Native player for In the 1st Degree
License: GPL-3.0-only AND Zlib AND LGPL-2.1-or-later
URL: https://github.com/Shin-Aska/InThe1stDegreeEnhanced
ExclusiveArch: x86_64
Requires: glibc >= 2.38, libstdc++ >= 13.2, libgcc, /bin/sh, coreutils
Recommends: zenity
AutoReqProv: no
%global debug_package %{nil}

%description
Play the original English two-disc courtroom game from ISO or CUE/BIN images.
Supply your own game discs. Includes private SDL, FluidSynth and FFmpeg libraries.

%install
mkdir -p "%{buildroot}/usr"
cp -a "%{appdir}/usr/." "%{buildroot}/usr/"

%files
/usr/bin/%{name}
/usr/lib64/%{name}
/usr/share/%{name}
/usr/share/doc/%{name}
/usr/share/applications/%{name}.desktop
/usr/share/icons/hicolor/256x256/apps/%{name}.png
/usr/share/icons/hicolor/scalable/apps/%{name}.svg
