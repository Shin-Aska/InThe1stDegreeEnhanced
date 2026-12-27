# Portable builds

The AppImage and RPM bundle the shared SDL 3.4.22, FFmpeg 8.1.4 and FluidSynth 2.6.3 libraries built from the archives in `Windows-library-sources.zip`. Their licenses are in `licenses/`. The standalone packaging sources include the build commands. See `THIRD_PARTY.md` for component credits.

These x86-64 packages require glibc 2.38 or later and libstdc++ with GLIBCXX_3.4.32. The player opens disc images using the desktop file picker. A desktop portal or Zenity should be available.

## AppImage

Make the file executable and run it. If FUSE is unavailable, run the AppImage with `--appimage-extract-and-run`. The AppImage uses the [type 2 runtime](https://github.com/AppImage/type2-runtime/tree/75849dce7cc37e4319b633df1f116ca895c71a12). See `licenses/AppImage.txt`.

To use a modified library, extract the AppImage with `--appimage-extract`, replace the library in `squashfs-root/usr/lib64/inthe1stdegreeenhanced/` and start `squashfs-root/AppRun`.

## RPM

The RPM installs the player and its private libraries under `/usr/lib64/inthe1stdegreeenhanced/`. Launch it from Games or run `inthe1stdegreeenhanced`. To test a different library locally, unpack the RPM in a temporary directory, replace the library there and run the unpacked `usr/bin/inthe1stdegreeenhanced`.
