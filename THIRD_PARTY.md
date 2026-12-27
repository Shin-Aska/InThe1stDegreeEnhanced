# Third-party notices

*In the 1st Degree Enhanced* is an independent player. The project’s [GPL-3.0-only license](LICENSE) covers its own code, build scripts and original icon.
The game, names, recordings, artwork, text and disc data belong to their respective owners. The player ships without game media. Supply your own copies of both discs.

## Shared libraries

| Library | Windows build | License | Notice in the Windows runtime folder |
| --- | --- | --- | --- |
| [SDL 3.4.22](https://github.com/libsdl-org/SDL/releases/tag/release-3.4.22) | Official Visual C++ DLL | [zlib](https://www.libsdl.org/license.php) | `licenses/SDL3.txt` |
| [FFmpeg 8.1.4](https://ffmpeg.org/releases/) | Built from unmodified source | [LGPL-2.1-or-later](https://ffmpeg.org/legal.html) | `licenses/FFmpeg.txt` |
| [FluidSynth 2.6.3](https://github.com/FluidSynth/fluidsynth/releases/tag/v2.6.3) | Built from unmodified source | [LGPL-2.1-or-later](https://www.fluidsynth.org/wiki/LicensingFAQ/) | `licenses/FluidSynth.txt` |

This software uses libraries from the FFmpeg project under the LGPLv2.1.
The Windows build enables the MOV demuxer and decoders for Cinepak, QuickTime RLE, SMC and signed and unsigned 8-bit PCM.
GPL and nonfree FFmpeg components are disabled. FluidSynth renders MIDI in memory for playback through SDL.

Microsoft’s terms apply to the Visual C++ runtime files bundled with the Windows player.
The portable EXE stores these files and notices in a versioned folder under `%LOCALAPPDATA%\InThe1stDegreeEnhanced\Runtime`.
The AppImage and RPM bundle shared builds of the same three libraries. Their licenses are in `usr/share/doc/inthe1stdegreeenhanced/licenses/` under the AppImage root or the RPM installation root. The [AppImage runtime](https://github.com/AppImage/type2-runtime/tree/75849dce7cc37e4319b633df1f116ca895c71a12) has a [separate notice](packaging/portable/AppImage-LICENSE).
The Debian package links to system libraries. Their notices are under `/usr/share/doc/` in each library’s package directory.

### Corresponding source

[Releases](https://github.com/Shin-Aska/InThe1stDegreeEnhanced/releases) and [build artifacts](https://github.com/Shin-Aska/InThe1stDegreeEnhanced/actions/workflows/build.yml) include the matching player source in `InThe1stDegreeEnhanced-source.zip`.
The Windows artifact and tagged releases also include `Windows-library-sources.zip` with the SDL, FFmpeg and FluidSynth sources.
The [portable packaging scripts](packaging/portable/) cover the standalone launcher, AppImage and RPM.
See `tools/build-windows.ps1` for archive checksums and build options, and `tools/build-ffmpeg.sh` for the FFmpeg configuration.

You may replace the shared libraries with compatible modified builds.
When redistributing binaries, include the applicable notices and keep the corresponding source available.

## FSRCNNX shader

Smart Upscale uses [FSRCNNX 1.1](https://github.com/igv/FSRCNN-TensorFlow/releases/tag/1.1), copyright 2017–2021 igv, under the GNU Lesser General Public License, version 3 or later.
The source tree includes the license in `third_party/fsrcnnx/COPYING.LESSER`. Player packages include it in `licenses/FSRCNNX.txt` beside the documentation, with GNU GPL version 3 in [LICENSE](LICENSE).

The build embeds the learned passes from `third_party/fsrcnnx/FSRCNNX_x2_8-0-4-1.glsl` using `tools/embed_fsrcnnx.py`.
The OpenGL code in `src/neural_upscale.cpp` binds the textures and combines the final pixel shuffle with chroma reconstruction.
To use a modified shader, replace the GLSL file with one that keeps the same pass layout and rebuild the player.

## GeneralUser GS SoundFont

[GeneralUser GS 2.0.3](https://github.com/mrbumpy409/GeneralUser-GS/tree/684543d5e5efaef08d02be50dcda8d552478fa60) by S. Christian Collins is a separate, unmodified instrument bank.
Its [license](https://github.com/mrbumpy409/GeneralUser-GS/blob/684543d5e5efaef08d02be50dcda8d552478fa60/documentation/LICENSE.txt) permits use in software projects and notes uncertainty about the origins of some samples.

Bundled builds keep `GeneralUser-GS.sf2` and `LICENSE.txt` together in `soundfonts/` beside the Windows executable or in `/usr/share/inthe1stdegreeenhanced/soundfonts/` on Debian.
Configure CMake with `-DIN1D_BUNDLE_GENERALUSER=OFF` to omit the bank.

## Fonts and build tools

Graphics setup and Settings use the original bitmap fonts from Disc 1 when available. Graphics setup also reads the office view from that disc.
For systems where Disc 1 is unavailable, `tools/render_icon.py` generates fallback lettering from Pillow’s built-in [Aileron Regular](https://dotcolon.net/fonts/aileron/) by dot colon, released with no rights reserved.

Python, Pillow, resvg-py, MSYS2 GNU Make and the compilers are build tools. The player runs without them.
