#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
# Compile the same three source archives shipped with the player. No install step.
set -euo pipefail
out=$(realpath -m "${1:?pass a scratch directory}")
archive=$(realpath "${2:?pass Windows-library-sources.zip}")
mkdir -p "$out"/{source,lib}
cd "$out"
jobs=${JOBS:-4}
# A newer build host may default to libm symbols added after the target distro.
# Use an existing target libm at link time only. Never bundle the host's glibc.
link_flags=""
if [[ -n ${TARGET_LIBM:-} ]]; then
  ln -sfn "$(realpath -e "$TARGET_LIBM")" lib/libm.so
  link_flags="-L$out/lib"
fi
unzip -o -q "$archive" -d source
(
  cd source
  sha256sum -c <<'HASHES'
60311d7eb782ba4db8dcf29c01c25e04071973a464a31dd96016dcdbe3ec9427  SDL3-3.4.22.tar.gz
8155bdaf6640bfcec206d543a152832d1737a225eb64edf7d9e4f912f0f04bac  ffmpeg-8.1.4.tar.xz
c51ebe04c8a445f4a7dd5a86e09a27b5c5af547756574edc52fc61c88ebe8427  fluidsynth-2.6.3.tar.gz
HASHES
  for tarball in SDL3-3.4.22.tar.gz fluidsynth-2.6.3.tar.gz ffmpeg-8.1.4.tar.xz; do
    tar -xf "$tarball"
  done
)
cmake -S source/SDL3-3.4.22 -B sdl -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_SHARED_LINKER_FLAGS="$link_flags" \
  -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TEST_LIBRARY=OFF -DSDL_DEPS_SHARED=ON
cmake --build sdl --target SDL3-shared --parallel "$jobs"
cp -L sdl/libSDL3.so.0 lib/

off=()
for option in alsa aufile dbus jack ladspa libsndfile midishare network oss sdl3 \
              pulseaudio pipewire readline openmp signalsmith; do
  off+=("-Denable-$option=OFF")
done
cmake -S source/fluidsynth-2.6.3 -B synth -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_SHARED_LINKER_FLAGS="$link_flags" \
  -DBUILD_SHARED_LIBS=ON -Dosal=cpp11 -Denable-floats=ON "${off[@]}"
cmake --build synth --target libfluidsynth --parallel "$jobs"
cp -L synth/src/libfluidsynth.so.3 lib/

mkdir -p ff
(
  cd ff
  ../source/ffmpeg-8.1.4/configure --disable-autodetect --disable-x86asm --disable-programs \
    --extra-ldflags="$link_flags" \
    --disable-doc --disable-network --disable-all --disable-static --enable-shared --disable-debug \
    --enable-avformat --enable-avcodec --enable-swscale --enable-swresample --enable-avutil \
    --enable-decoder=cinepak,qtrle,smc,pcm_u8,pcm_s8 --enable-demuxer=mov
  make -j "$jobs"
)
for name in avcodec avformat avutil swresample swscale; do
  cp -L ff/lib"$name"/lib"$name".so.[0-9]* lib/
done
strip --strip-unneeded lib/*.so.*
