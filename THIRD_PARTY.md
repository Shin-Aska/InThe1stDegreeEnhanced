# Distribution notes

In the 1st Degree Enhanced is an independent player. The project's GPL-3.0-only license covers its own code, scripts and original icon. The game, its names, recordings, artwork, text and disc data remain with their respective owners. No game or disc image is distributed here. Use your own copies of both discs.

## Libraries

| Library | Windows build | Terms |
| --- | --- | --- |
| [SDL](https://github.com/libsdl-org/SDL/releases/tag/release-3.4.22) | SDL 3.4.22, official VC shared library | [zlib](https://www.libsdl.org/license.php) |
| [FFmpeg](https://ffmpeg.org/releases/) | 8.1.4, shared libraries compiled from unmodified source | [LGPL v2.1 or later](https://ffmpeg.org/legal.html) |
| [FluidSynth](https://github.com/FluidSynth/fluidsynth/releases/tag/v2.6.3) | 2.6.3, shared library compiled from unmodified source | [LGPL v2.1 or later](https://www.fluidsynth.org/wiki/LicensingFAQ/) |

This software uses libraries from the FFmpeg project under the LGPLv2.1. The Windows build enables the MOV demuxer and the Cinepak, QuickTime RLE, SMC and 8-bit PCM decoders. It does not enable GPL or nonfree FFmpeg components. FluidSynth renders MIDI to memory for playback through SDL. The Windows ZIP contains the library license texts in `licenses/`. Microsoft Visual C++ runtime files remain under Microsoft's terms. Debian uses dynamically linked system packages and their accompanying notices in `/usr/share/doc`.

The matching project source and Windows library source archives accompany builds under [Actions](https://github.com/Shin-Aska/InThe1stDegreeEnhanced/actions) and [Releases](https://github.com/Shin-Aska/InThe1stDegreeEnhanced/releases). The source includes build instructions, dependency checksums and configuration flags in `tools/`. If you redistribute a binary, keep its corresponding source available and include the applicable notices. You may replace the shared libraries with compatible modified builds.

## Video upscaler

[FSRCNNX 1.1](https://github.com/igv/FSRCNN-TensorFlow/releases/tag/1.1), copyright 2017–2021 igv, is included under the [GNU Lesser General Public License version 3 or later](third_party/fsrcnnx/COPYING.LESSER). The installed player includes this text in `licenses/FSRCNNX.txt` and the GNU GPL version 3 in `LICENSE`.

The source tree contains the upstream `third_party/fsrcnnx/FSRCNNX_x2_8-0-4-1.glsl` shader. The build embeds its learned passes using `tools/embed_fsrcnnx.py`. The OpenGL host in `src/neural_upscale.cpp` supplies the texture bindings and combines the final pixel shuffle with chroma reconstruction. To use a modified shader with the same pass layout, replace that source file and rebuild the player.

## Instrument bank

[GeneralUser GS 2.0.3](https://github.com/mrbumpy409/GeneralUser-GS/tree/684543d5e5efaef08d02be50dcda8d552478fa60) by S. Christian Collins is a separate, unmodified SoundFont. Its [license](https://github.com/mrbumpy409/GeneralUser-GS/blob/684543d5e5efaef08d02be50dcda8d552478fa60/documentation/LICENSE.txt) permits use in software projects and notes uncertainty about the origins of some individual samples. Bundled builds install that text alongside the bank in `soundfonts/LICENSE.txt`. Set `-DIN1D_BUNDLE_GENERALUSER=OFF` at configure time for a build without the bank.

## Build tools

Python, Pillow, resvg-py, MSYS2 GNU Make and the compilers are build tools. The player does not require them at runtime.
