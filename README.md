<p align="center"><img src="logo.png" alt="Star Wars: Knights of the Old Republic - Reforged" width="800"></p>

# Kotor-reforged

A static recompilation of Star Wars: Knights of the Old Republic (PC, 2003) into a native 64-bit program for Linux and Windows, with improvements.
The original x86 code is translated once, ahead of time, into x64 code; there is no emulator and no 32-bit code at run time.

This is a fan project, not affiliated with the owners of the game. **You need your own copy of the game**: this repository holds no game files and no code generated from them.

## What it adds

- Full screen at the resolution of the monitor, wide screens included, with the scene wider instead of stretched. The resolution can be chosen in the game options.
- A Vulkan renderer written for this project, in place of the old OpenGL drivers.
- The advanced graphics options of the game: antialiasing 2x and 4x, frame buffer effects, soft shadows.
- A smaller interface during play, with a size of your choice, and sharp text at high resolutions.
- A new logo in the main menu and, if you add one, a sharp wide picture at the start.
- Native Linux and 64-bit Windows programs that share the same converted code.
- Our own mixer in place of the Miles library, and FFmpeg in place of the Bink one.

## State

The game is playable. Tested with the GOG 1.03 executable:

- **Play**: new game, character creation, dialogues, movement, inventory, combat, experience, loot, saving and loading. All 97 areas of the game were opened; the story was not played from start to end.
- **Hardware**: 1920x1080 at 144 frames a second on a real graphics card, on Linux with Wine. The native Linux program was tested with software Vulkan only.
- **Windows**: tested with Wine and with Proton (GE-Proton 10-25), not yet on a real Windows, where only the build of the program was checked (`.github/workflows/build.yml`); `tools/convert.py` was run on Linux only.
- **Missing**: gamepads, the echo of rooms.
- **Steam and GOG**: the program plays with the files of either. It never reads the original `swkotor.exe`, so the encrypted one of Steam is no obstacle and is left as it is. Only *making* `kotor.img` needs the GOG 1.03 executable, because `tools/convert.py` cannot read the encrypted one.
- **Antialiasing**: seen at 4x. 2x follows the same path, but the software Vulkan used for the tests does not have it.

## Running

Put these next to each other in a folder of your choice, not necessarily the one of the game:

| Linux | Windows, Wine, Proton |
| --- | --- |
| `kotor-reforged`, `kotor.img`, `reforged` | `kotor-reforged.exe`, `kotor.img`, `SDL2.dll`, `reforged` |

Start the program. It looks for the game in its own folder, then where GOG and Steam install it, and asks for the folder if it finds nothing. The folder can also be given as an argument, or written in a file `kotor-reforged.txt` next to the program.
A graphics card with Vulkan 1.1 and BC texture compression is needed.

### Settings

`kotor-reforged.ini`, made in the folder of the game at the first start:

| Name | Meaning |
| --- | --- |
| `Resolution=0x0` | Resolution of the picture, such as `1920x1080`. `0x0` is the one of the monitor. Also in the game: Options, Graphics, Screen resolution |
| `Interface=75` | Size of text and icons during play, from 25 to 100. 100 is as large as in the original game at 800x600 |

With `FullScreen=0` in `swkotor.ini` the game runs in a window.

### The `reforged` folder

The game finds these files as if they were in its `override` folder, which is left alone. A file with the same name in the real `override` wins.

| File | Use |
| --- | --- |
| `logo_sw_02.tpc` | the logo of the main menu. Without it the original one is shown |
| `splash.jpg` | shown at the start in place of the legal notice (`movies/legal.bik`), at any size. Not in this repository, because it is made from the art of the game: add your own, or the original one is shown |

## Building

There are two products:

1. `kotor.img`, the converted code of the game, made by `tools/convert.py` from your `swkotor.exe` (GOG 1.03, SHA-256 `9c10e0450a6eeca417e036e3cde7474fed1f0a92aab018446d156944dea91435`). It takes a minute or two and is **the same file for Linux and Windows**, so it can be made once on either.
2. `kotor-reforged`, the program that loads and runs it.

FFmpeg (movies) and glslang (shaders) are downloaded and built by the scripts in `tools`. Everything goes to `build/`, which holds code derived from the game: **do not publish it**.

### On Linux, for Linux

Debian or Ubuntu:

```sh
sudo apt install gcc g++ cmake make nasm binutils curl python3 python3-capstone python3-pefile libsdl2-dev
```

Arch:

```sh
sudo pacman -S --needed base-devel cmake nasm curl python python-capstone python-pefile sdl2-compat
```

Then, in the folder of this repository:

```sh
python3 tools/convert.py /path/to/swkotor.exe build/kotor

tools/ffmpeg.sh linux
tools/glslang.sh linux
cmake -B build/linux
cmake --build build/linux -j
cp build/kotor/kotor.img build/linux/

build/linux/kotor-reforged /path/to/the/game
```

### On Windows, for Windows

Install [MSYS2](https://www.msys2.org), open its **MSYS2 MINGW64** shell (not the UCRT64 or MSYS one) and install the tools:

```sh
pacman -S --needed git make tar curl diffutils \
    mingw-w64-x86_64-{gcc,cmake,ninja,nasm,lld,llvm,SDL2,python,python-capstone,python-pefile}
```

Then, in the folder of this repository, in the same shell:

```sh
python tools/convert.py /c/path/to/swkotor.exe build/kotor

tools/ffmpeg.sh windows
tools/glslang.sh windows
cmake -B build/windows -G Ninja
cmake --build build/windows
cp build/kotor/kotor.img /mingw64/bin/SDL2.dll build/windows/

build/windows/kotor-reforged.exe
```

### On Linux, for Windows

Besides the packages for Linux above, install the mingw-w64 compiler: `g++-mingw-w64-x86-64` on Debian and Ubuntu, `mingw-w64-gcc` on Arch. Take the mingw package of SDL 2 from its [releases](https://github.com/libsdl-org/SDL/releases/tag/release-2.32.10):

```sh
mkdir -p build
curl -L https://github.com/libsdl-org/SDL/releases/download/release-2.32.10/SDL2-devel-2.32.10-mingw.tar.gz | tar xz -C build
SDL=$PWD/build/SDL2-2.32.10/x86_64-w64-mingw32

python3 tools/convert.py /path/to/swkotor.exe build/kotor      # not needed if already done for Linux

tools/ffmpeg.sh windows
tools/glslang.sh windows
cmake -B build/windows -DCMAKE_TOOLCHAIN_FILE=cmake/mingw.cmake -DSDL2_DIR=$SDL/lib/cmake/SDL2
cmake --build build/windows -j
cp build/kotor/kotor.img $SDL/bin/SDL2.dll build/windows/
```

## How it works

- `tools/analyze.py` finds the code and the addresses in `swkotor.exe`, with the help of `hints`. SRW (`third_party/srw`) turns the code, about 24,000 functions, into x64 assembly; `nasm`, the linker and `tools/pack.py` make `kotor.img`.
- `runtime` loads the image and stands in for Windows: files, memory, threads, window, input, exceptions, sound, movies and graphics, with SDL 2. The converted code still sees 32-bit addresses.
- `runtime/gl_vulkan.cpp` keeps the OpenGL state that the game asks for, `runtime/shaders.cpp` makes shaders from it, and `runtime/vulkan.cpp` talks to the graphics card.
- `runtime/display.cpp` holds the changes for modern screens.
- `tools/compare.py` (needs the Python module `unicorn`) runs every function, original and converted, with the same random values. About 16 differ in each run; many stop early with random values, so it does not cover all of the code.

| Folder | Content |
| --- | --- |
| `tools` | analysis, conversion and checks |
| `hints` | addresses and corrections for the analysis |
| `runtime` | the program that loads and runs `kotor.img` |
| `reforged` | files added to those of the game, copied next to the program |
| `runtime/x64` | macros used by the converted code |
| `third_party/srw` | SRW, with the fixes listed in its README |

### For debugging

| Variable | Effect |
| --- | --- |
| `KOTOR_LOG=1` | writes what the program does |
| `KOTOR_TRACE=Window\|Message` | also the calls whose names contain these words |
| `KOTOR_TEST=1` | checks exceptions at the start |
| `KOTOR_WINDOW=1280x720` | runs in a window of this size |
| `KOTOR_GPU=1` | uses graphics card number 1 |
| `KOTOR_VALIDATE=1` | turns on the Vulkan validation layers |
| `KOTOR_OPENGL=1` | draws with the OpenGL of the system, for comparisons (`zink`: the one of Mesa on Vulkan) |

Without `KOTOR_LOG`, the log goes to `kotor-reforged.log` next to the program.

## License

[GNU General Public License, version 3](LICENSE), for the code of this project. Third-party code keeps its own licenses, all compatible with it. The game, its names, logos and art belong to their owners and are not covered by this license; the same goes for the logo above, which contains the Star Wars name.

## Credits

Third-party code and licences: [THIRD_PARTY.md](THIRD_PARTY.md).
