# Third-party material

The rest of this repository is under the GNU GPL, version 3 (`LICENSE`), except the logo and the names of the game, which belong to their owners.

- `third_party/srw`: SRW, by Roman Pauer. See its README.
- `runtime/x64`: support macros for the output of SRW, copied unchanged from `SRW-games/Septerra Core/SRW/x64` of the same project and commit. MIT, see the header of each file.
- `third_party/minimp3`: `minimp3.h` from [minimp3](https://github.com/lieff/minimp3), master branch on 2026-12-30, unchanged. CC0, see the header of the file.
- `third_party/stb`: `stb_truetype.h` and `stb_image.h` from [stb](https://github.com/nothings/stb), master branch on 2026-12-30, unchanged. MIT or public domain, see the end of each file.
- `third_party/rajdhani`: the font of the launcher, [Rajdhani](https://github.com/google/fonts/tree/main/ofl/rajdhani) by Indian Type Foundry, unchanged. SIL Open Font License 1.1 (`OFL.txt`).
- `third_party/fira`: the font for Cyrillic letters, [Fira Sans Condensed](https://github.com/google/fonts/tree/main/ofl/firasanscondensed) by The Mozilla Foundation and Telefonica S.A., unchanged. SIL Open Font License 1.1 (`OFL.txt`).
- FFmpeg 7.1.1, not kept here: `tools/ffmpeg.sh` downloads the source, unchanged, and builds only the reader of Bink movies and JPEG pictures, which is linked into the program. LGPL 2.1 or later: whoever distributes the program must follow it (text of the license, source of FFmpeg, and the means to link again).
- glslang 15.1.0 and Vulkan-Headers 1.3.275, not kept here: `tools/glslang.sh` downloads them, unchanged. glslang is linked into the program: BSD, MIT, Apache 2.0 and, for its generated parser, GPL 3 with the Bison exception (its LICENSE.txt). Vulkan-Headers: Apache 2.0 or MIT.
- libarchive 3.8.12, xz 5.8.5 (only liblzma) and zlib 1.4, not kept here: `tools/libarchive.sh` downloads them, unchanged, and they are linked into the program. libarchive: BSD (its COPYING); liblzma: 0BSD; zlib: zlib license.
- WebView2 SDK 1.0.3595.46 by Microsoft, only for Windows, not kept here: `tools/webview2.sh` downloads it, unchanged. The package for Windows has its `WebView2Loader.dll`. BSD (its LICENSE.txt). WebKitGTK on Linux and WebView2 itself on Windows are parts of the system and are not distributed.
- Only in the packages, not kept here, downloaded unchanged by `tools/release.sh`: SDL 2.32.10 (zlib license; the one for Linux as compiled for `pysdl2-dll`), Python 3.12.8 as compiled by [python-build-standalone](https://github.com/astral-sh/python-build-standalone) (PSF license, less the parts that are not used), capstone 5.0.7 (BSD), pefile 2024.8.26 (MIT), nasm 2.16.01 (BSD), and the start of the AppImage from [type2-runtime](https://github.com/AppImage/type2-runtime) (MIT).
- `hints/functions.txt`: addresses from `kotor1_0_3.db` of [Kotor Patch Manager](https://github.com/LaneDibello/Kotor-Patch-Manager), under this license:

```
MIT License

Copyright (c) 2025 Lane Dibello and KotOR Patch Manager contributors

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.

```
