#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
# Run from the dependency script under Git for Windows with the MSVC environment.
set -euo pipefail
root="$(cygpath -u "$IN1D_ROOT")"
export PATH="$(cygpath -u "$IN1D_VC"):$root/usr/bin:/usr/bin:$PATH"
mkdir -p "$root/ff-build"
cd "$root/ff-build"
../ffmpeg-8.1.4/configure \
  --toolchain=msvc --prefix=../ffmpeg \
  --disable-autodetect --disable-x86asm --disable-programs --disable-doc \
  --disable-network --disable-all --disable-static --enable-shared --disable-debug \
  --enable-avformat --enable-avcodec --enable-swscale --enable-swresample --enable-avutil \
  --enable-decoder=cinepak,qtrle,smc,pcm_u8,pcm_s8 --enable-demuxer=mov
make -j6
make install
