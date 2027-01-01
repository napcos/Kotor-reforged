<p align="center"><img src="logo.png" alt="Star Wars: Knights of the Old Republic - Reforged" width="800"></p>

# Kotor-reforged

A static recompilation of Star Wars: Knights of the Old Republic (PC, 2003) into a native 64-bit program for Linux and Windows, with improvements.
The original x86 code is translated once, ahead of time, into x64 code; there is no emulator and no 32-bit code at run time.

This is a fan project, not affiliated with the owners of the game. **You need your own copy of the game**: this repository holds no game files and no code generated from them.

**Runs on**: Linux, Steam Deck (SteamOS), Windows 10 and 11, Wine and Proton. **Needs**: the GOG version of the game (1.03). The `swkotor.exe` of Steam is encrypted, so that version cannot be installed. What was tested, and where, is under [State](#state).

## The launcher

<p align="center"><img src="launcher.png" alt="The launcher, with the video settings" width="800"></p>

`kotor-reforged` opens on a launcher, in English and Italian, for mouse, keyboard or controller:

- **Game**: finds the folder of the game or asks for it, and chooses the language of the launcher.
- **Video**: aspect ratio (the one of the screen, 16:9, 16:10 or 21:9) and its resolutions, full screen, new or original interface, size of text and icons, shadows, ambient occlusion, ray tracing, antialiasing, anisotropic filtering, V-Sync, effects, shadows, grass, textures, brightness.
- **Sound**: the echo of rooms.
- **Controller**: PlayStation, Xbox or Steam button names, sticks, camera, and a command for every button.
- **Mods**: installs, turns off and deletes [mods](#mods).
- **Updates**: tells when there is a [newer version](#updates) and installs it.
- **Play**: the first time it converts your `swkotor.exe`, showing how far it is, then starts the game. The launcher stays open while you play: when you close the game you can change the settings and play again. If you close the launcher, the game goes on.

## What it adds

- Full screen at the resolution of the monitor, wide screens included (16:9, 16:10 and wider), with the scene wider instead of stretched. The aspect ratio and the resolution can be chosen in the launcher and in the game options.
- A Vulkan renderer written for this project, in place of the old OpenGL drivers.
- The advanced graphics options of the game: antialiasing 2x and 4x, frame buffer effects, soft shadows.
- [Soft shadows and ambient occlusion](#shadows-and-ambient-occlusion), on every graphics card.
- [Ray tracing](#ray-tracing), on graphics cards that have it: shadows, reflections and indirect light.
- [A new interface](#the-new-interface): during play, menus, conversations, notices, portraits, and a main menu with a live scene. The original one can be chosen instead.
- Interface during play with a size of your choice, and sharp text at high resolutions.
- Cyrillic letters in the new interface, for the translations into Russian and the languages with the same letters: found by itself from the texts of the game (`dialog.tlk`, Windows-1251). The name of the character and of saved games can be typed in Russian too.
- A new logo in the main menu and, if you add one, a sharp wide picture at the start.
- The [launcher](#the-launcher) above, and support for [RecompLauncher](#recomplauncher).
- Controllers: PlayStation, Xbox and all the others that SDL knows. Sticks drive the analog movement and camera that the PC game kept from the Xbox, and every button can be changed.
- Every menu can be used [with the controller alone](#with-a-controller), pazaak included: the PC game left many buttons out of reach without a mouse.
- No desktop between movies and game, and no empty box in the scenes where nobody speaks.
- The echo of rooms: the original has one of 23 echoes for each room, but only for EAX sound cards. Here it is computed by the program, on any computer.
- Native Linux and 64-bit Windows programs that share the same converted code.
- A known bug of the original is gone: above about 74 frames a second the player could stay stuck in or after a fight, because the keys did not stop the combat actions.
- Our own mixer in place of the Miles library, and FFmpeg in place of the Bink one.

## State

The game is playable. Tested with the GOG 1.03 executable:

- **Play**: new game, character creation, dialogues, movement, inventory, combat, experience, loot, saving and loading. All 97 areas of the game were opened; the story was not played from start to end.
- **Hardware**: 1920x1080 at 144 frames a second on a real graphics card, on Linux with Wine. The native Linux program was tested with software Vulkan only.
- **Windows**: tested with Wine and with Proton (GE-Proton 10-25), not yet on a real Windows, where only the build of the program was checked (`.github/workflows/build.yml`); the conversion was run on Linux and in Wine, with the same result to the byte.
- **Controllers**: tried with a pretended one only (`KOTOR_PAD`) on our side: options, messages, conversations, character creation, equipment, party, shops, containers, workbench, saved games, pazaak and galaxy map. Not seen yet: the tree of Force powers and the minigames. Steam Controller and Steam Deck: through Steam, which shows them as an Xbox controller.
- **Steam Deck**: the AppImage is made for systems like SteamOS, and launcher and game were tried at the 1280x800 of its screen, on a computer. Not yet on a real Steam Deck.
- **RecompLauncher**: `recomplauncher.json` follows its schema, and its commands were run by hand; not yet from RecompLauncher itself.
- **Versions of the game**: only GOG 1.03.
- **Ray tracing**: on a real graphics card (a laptop with Linux) it runs at 50 to 60 frames a second at 1920x1080. Tested in about ten areas with software Vulkan, at all its levels and with antialiasing.
- **Shadows and ambient occlusion**: tested with software Vulkan only, on the Endar Spire, Taris, Dantooine and Manaan, at all their levels, with antialiasing and next to ray tracing. How fast they are on a real graphics card is not known yet.
- **New interface**: tested on Linux with software Vulkan, at 16:9, 21:9 and 4:3 and with a pretended controller; on Windows only in Wine, up to the main menu. At 4:3 the options cover a part of Malak. Not seen yet: a party of three, and a character with Force powers.
- **Cyrillic letters**: tested in the main menu, options, character creation, conversations, inventory, character, abilities and saved games, with the texts of our copy written in Cyrillic letters. Not tried with a real Russian translation yet, nor with one that has fonts of its own in `override`.
- **Antialiasing**: seen at 4x. 2x follows the same path, but the software Vulkan used for the tests does not have it.

## Running

| Linux, Steam Deck | Windows, Wine, Proton |
| --- | --- |
| `KOTOR-Reforged-Linux-x64.AppImage`: make it executable and start it (glibc 2.35 or later: Ubuntu 22.04, Debian 12, Arch, Fedora, SteamOS) | `KOTOR-Reforged-Windows-x64.zip`: extract it all and start `kotor-reforged.exe` |

Choose the folder of the game, if it was not found already, and press Play. The first time, the `swkotor.exe` in that folder is converted: it takes a minute or two and 2 GB of memory, and makes `kotor.img`. This file is made from your copy of the game: **do not give it to others**.

`kotor.img`, the log and the name of the folder of the game are kept next to the program, or in `~/.local/share/kotor-reforged` with the AppImage.
A graphics card with Vulkan 1.1 and BC texture compression is needed. Ray tracing needs one with `VK_KHR_ray_query`: GeForce RTX, Radeon RX 6000, Arc or newer. Without it the game is drawn as before.

### Steam Deck

In desktop mode, copy the AppImage to the Deck, make it executable (Properties, Permissions) and add it to Steam with "Add a Non-Steam Game". From then on it starts in gaming mode too. Leave the controller on a gamepad layout in Steam: the game sees it as an Xbox controller, and launcher, menus and game work with it.

### RecompLauncher

The packages hold a [`recomplauncher.json`](tools/release/recomplauncher.json) for [RecompLauncher](https://github.com/elripalda/RecompLauncher): it asks for the folder of the game, converts `swkotor.exe`, shows our settings on the page of the game and starts it without our launcher.

For mods, *Open Mods Folder* opens the `override` folder of the game, and *Play Opens: Our Mods Page* makes Play open our launcher at its page [Mods](#mods), until you put it back on *The Game*. RecompLauncher reads the file of the installed release: if ray tracing or ambient occlusion are missing from the settings, update the game there (they came with 0.4 and 0.5).

### Mods

The page Mods has a list of chosen mods, and *Add a mod* for any other in a zip, 7z or rar file. Their files go to the `override` folder of the game: the content of the `override` folder of the archive if it has one, or else all the files that the game can read there. If an archive has more versions of the same files in different folders, the launcher asks which one.

- **Download** takes the archive from its known address, without a browser: the launcher shows how much was downloaded, the speed and the time left, with *Cancel* and *Change mirror*, then installs the mod and deletes the archive. If that address no longer works, or with *Change mirror*, the page of the mirrors opens inside the launcher, and the download starts there when you press one. `download.log`, next to the settings, says what happened.
- The page is shown by a part of the system: WebKitGTK on Linux (package `webkit2gtk-4.1`, on Ubuntu `libwebkit2gtk-4.1-0`), Microsoft Edge WebView2 on Windows, which Windows 11 always has. Without it, as in Wine, or with *Use the browser*, the page opens in your browser: the launcher waits for the file in your folder of downloads, and the rest is the same. If it is saved elsewhere, use *Choose file*.
- An archive that you choose yourself is not deleted.
- **Turn off** takes the files of the mod out of `override`, and **Turn on** puts them back. **Delete** removes them.
- Your own files in `override` are never lost: if a mod has a file of the same name, yours is put aside and comes back when the mod is turned off or deleted. When two mods have the same file, the last one installed wins.

What is not in use is kept in `kotor-reforged-mods`, in the folder of the game: do not delete it while mods are installed. Mods with an installer of their own (TSLPatcher), and files for other folders of the game such as `modules`, are not supported.

### Updates

When it opens, the launcher asks GitHub if there is a newer release; this can be turned off in the page Game, and *Check for updates* does it when you want. Nothing is installed until you choose to, after seeing what is new. The download is checked with the SHA-256 that GitHub gives, then it takes the place of the AppImage with the same name, or of the program in its folder on Windows, and the launcher opens again. Settings, saved games, mods and what you added to `reforged` stay as they are; the game is converted again only if the converter changed. If something fails, the version of before stays.

Under RecompLauncher, which updates by itself, this is off. A program compiled by you only shows the page of the release.

### Command line

| Option | Effect |
| --- | --- |
| `--game FOLDER`, or only `FOLDER` | starts the game in that folder, without the launcher |
| `--data FOLDER` | keeps `kotor.img`, the logs and our own notes in that folder. The variable `RECOMPLAUNCHER_DATA` does the same |
| `--prepare` | with `--game`, makes `kotor.img` without a window and ends. It writes lines such as `progress 0.45 Converting swkotor.exe`. Codes: 0 done, 13 encrypted `swkotor.exe`, 14 not the one of GOG 1.03, 15 no game in the folder, 1 other errors |
| `--mods` | opens the launcher at its page Mods, also together with `--game` |
| `--program FILE` | with `--prepare`, a `swkotor.exe` that is not in the folder of the game |

### With a controller

In menus, the directional buttons or the left stick move from one button to the other, **A** confirms and **B** goes back (on PlayStation, cross and circle). The shoulder buttons change the page of the menu, and the right stick moves the pointer, for whoever prefers it.

- **Values with an arrow at each side**, such as the difficulty: left and right change them.
- **Pazaak**: choose a card of your hand and press A to play it.
- **Name of the character**: *Random name* gives another one. A name of your own needs a keyboard, or the one of Steam. Games can be saved without a name.

### The new interface

It is on at first. Its pictures are drawn by the program, and the 3D parts use the models of your copy of the game:

- **Main menu**: Darth Malak on the bridge of the Leviathan, with Taris behind him, drawn live. The options and the list of movies open over the same scene.
- **During play**: health, companions, targets and actions in a new look. With a controller in use, its buttons are shown on the screen.
- **Menus**: all in the same look. Those opened while playing let the blurred game show behind them.
- **Conversations**: in one box at the bottom, without the black bars.
- **Portraits**: drawn from the 3D models of the characters, dark side included. They are made at the first start, which takes a few seconds more, and again when `override` changes.

The loading screen, computers, pazaak and the galaxy map are still the original ones. `Hud=0` and `Menus=0` in the [settings](#settings), also in the launcher, bring back the original interface.

### Shadows and ambient occlusion

They work on every graphics card, and are on at first, at the medium level. Each has its level (off, low, medium, high) in the launcher and in the game, in Options, Graphics, Advanced options, where the picture changes at once:

- **Better shadows**: characters and things cast a soft shadow, softer far from what casts it. They take the place of the hard ones of the game.
- **Ambient occlusion**: corners, gaps and places where things touch are darker.

With ray tracing, its shadows and its indirect light are used in their place, if they are on. If the game is slow, choose the low level: both are then made at half the resolution.

### Ray tracing

It is off at first. The level (low, medium, high) and each of its three parts can be changed in the launcher, or while playing in Options, Graphics, Advanced options, where the picture changes at once:

- **Shadows**: everything casts one, softer far from what casts it. They take the place of the stencil shadows of the game.
- **Reflections**: floors, metal and armour that showed a fixed picture mirror what is really around them.
- **Indirect light**: light bounces off walls and things nearby, and corners are darker.

At the low level shadows and light are made at half the resolution; at the high one with more rays. If the game is slow, lower the level first, then the resolution.

### Settings

The launcher has them all. It writes those of the original game in `swkotor.ini`, and ours in `kotor-reforged.ini`, in the folder of the game:

| Name | Meaning |
| --- | --- |
| `Format=Screen` | Shape of the picture: `Screen`, `16:9`, `16:10` or `21:9`. If it is not the one of the monitor, black bars fill the rest. Also in the game: Options, Graphics, Aspect ratio, for the next start |
| `Resolution=0x0` | Resolution of the picture, such as `1920x1080`. `0x0` is the largest of that shape that the monitor can show. Also in the game: Options, Graphics, Screen resolution |
| `[Controller]` | `Enabled`, `Prompts` (the buttons on the screen, while the controller is in use), `Labels` (`Auto`, `Xbox`, `PlayStation`, `Steam`), `DeadZone` and `Sensitivity` in percent, `InvertX`, `InvertY`, `SwapSticks`, and a command for each button, alone or with the left shoulder (`LB+A=Inventory`) |
| `Interface=75` | Size of text and icons during play, from 25 to 100. 100 is as large as in the original game at 800x600 |
| `Hud=1` | The interface during play: 1 for the one of KOTOR Reforged, 0 for the original one |
| `Menus=1` | Menus, main menu, conversations, notices and portraits: 1 for the ones of KOTOR Reforged, 0 for the original ones |
| `SceneShadows=2`, `AmbientOcclusion=2` | [Shadows and ambient occlusion](#shadows-and-ambient-occlusion): 0 off, 1 low, 2 medium, 3 high |
| `RayTracing=0` | [Ray tracing](#ray-tracing): 0 off, 1 low, 2 medium, 3 high |
| `RayShadows`, `RayReflections`, `RayLight` | Its parts, 1 or 0 |

With `FullScreen=0` in `swkotor.ini` the game runs in a window.

### The `reforged` folder

It is next to the program; with the AppImage, it can be next to the AppImage or in `~/.local/share/kotor-reforged`. The game finds its files as if they were in its `override` folder, which is left alone. A file with the same name in the real `override` wins.

| File | Use |
| --- | --- |
| `logo_sw_02.tpc` | the logo of the main menu. Without it the original one is shown |
| `splash.jpg` | shown at the start in place of the legal notice (`movies/legal.bik`), at any size. Not in this repository, because it is made from the art of the game: add your own, or the original one is shown |

## Building

There are two products:

1. `kotor.img`, the converted code of the game, made by `tools/convert.py` from your `swkotor.exe` (GOG 1.03, SHA-256 `9c10e0450a6eeca417e036e3cde7474fed1f0a92aab018446d156944dea91435`). It takes a minute or two and is **the same file for Linux and Windows**, so it can be made once on either.
2. `kotor-reforged`, the program that loads and runs it.

FFmpeg (movies), glslang (shaders) and libarchive (mods and updates) are downloaded and built by the scripts in `tools`. Everything goes to `build/`, which holds code derived from the game: **do not publish it**.

### On Linux, for Linux

Debian or Ubuntu:

```sh
sudo apt install gcc g++ cmake make nasm curl python3 python3-capstone python3-pefile libsdl2-dev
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
tools/libarchive.sh linux
cmake -B build/linux
cmake --build build/linux -j
cp build/kotor/kotor.img build/linux/

build/linux/kotor-reforged /path/to/the/game
```

### On Windows, for Windows

Install [MSYS2](https://www.msys2.org), open its **MSYS2 MINGW64** shell (not the UCRT64 or MSYS one) and install the tools:

```sh
pacman -S --needed git make tar curl diffutils \
    mingw-w64-x86_64-{gcc,cmake,ninja,nasm,SDL2,python,python-capstone,python-pefile}
```

Then, in the folder of this repository, in the same shell:

```sh
python tools/convert.py /c/path/to/swkotor.exe build/kotor

tools/ffmpeg.sh windows
tools/glslang.sh windows
tools/libarchive.sh windows
tools/webview2.sh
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
tools/libarchive.sh windows
tools/webview2.sh
cmake -B build/windows -DCMAKE_TOOLCHAIN_FILE=cmake/mingw.cmake -DSDL2_DIR=$SDL/lib/cmake/SDL2
cmake --build build/windows -j
cp build/kotor/kotor.img $SDL/bin/SDL2.dll build/windows/
```

### The packages for others

`tools/release.sh linux` makes the AppImage and `tools/release.sh windows`, on Linux with mingw-w64, the zip for Windows. They hold the program, the launcher and all the tools of the conversion (Python, SRW, nasm), and nothing from the game.

## How it works

- `tools/analyze.py` finds the code and the addresses in `swkotor.exe`, with the help of `hints`. SRW (`third_party/srw`) turns the code, about 24,000 functions, into x64 assembly; `nasm` and `tools/link.py` make `kotor.img`.
- `runtime` loads the image and stands in for Windows: files, memory, threads, window, input, exceptions, sound, movies and graphics, with SDL 2. The converted code still sees 32-bit addresses.
- `runtime/gl_vulkan.cpp` keeps the OpenGL state that the game asks for, `runtime/shaders.cpp` makes shaders from it, and `runtime/vulkan.cpp` talks to the graphics card.
- `runtime/rays.cpp` is the ray tracing. The solid part of the scene is drawn as always, while each piece is also kept with its place in the world, skinned as the vertex program of the game would. Then compute shaders (`runtime/rays_shaders.hpp`) send rays from every pixel, average the result over time and nearby pixels, and correct the picture before the game draws glass, smoke and interface.
- `runtime/shade.cpp` makes shadows and ambient occlusion without rays. It draws the same pieces again from the camera, for how far they are and where they face, and each character from the side of its light; then the picture is multiplied by what is left of the light. A second map from the light, with the first wall or floor behind the character, keeps the shadow from going through them.
- `runtime/menus.cpp` changes the panels of the game when it starts. `title.cpp` is the live scene of the main menu, `talk.cpp` the box of the conversations, `portraits.cpp` draws the portraits from the models of the characters, once, on the processor. All of it is made on the computer of the player, from the player's files.
- `runtime/menu.cpp` adds our rows to the advanced graphics options of the game.
- `runtime/launcher.cpp` is the launcher, `runtime/pad.cpp` the controllers, `runtime/navigate.cpp` how they move through the menus, `runtime/curtain.cpp` the black window around movies, `runtime/reverb.hpp` the echo of rooms.
- `runtime/display.cpp` holds the changes for modern screens, `runtime/fixes.cpp` the fixes for bugs of the original game.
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
| `KOTOR_PAD=file` | pretends a controller, which does what is added to the file: lines such as `A 1`, `A 0`, `LX -0.5` |
| `KOTOR_QUIET=1` | no launcher and no questions |
| `KOTOR_LANGUAGE=it` | the launcher in Italian, or `en`, whatever the language of the system. It can also be chosen in the launcher |
| `KOTOR_TEST=1` | checks exceptions at the start |
| `KOTOR_WINDOW=1280x720` | runs in a window of this size |
| `KOTOR_GPU=1` | uses graphics card number 1 |
| `KOTOR_NO_RAYS=1` | as if the graphics card had no ray tracing |
| `KOTOR_VALIDATE=1` | turns on the Vulkan validation layers |
| `KOTOR_OPENGL=1` | draws with the OpenGL of the system, for comparisons (`zink`: the one of Mesa on Vulkan) |

Without `KOTOR_LOG`, the log goes to `kotor-reforged.log` next to the program (in `~/.local/share/kotor-reforged` with the AppImage).

## License

[GNU General Public License, version 3](LICENSE), for the code of this project. Third-party code keeps its own licenses, all compatible with it. The game, its names, logos and art belong to their owners and are not covered by this license; the same goes for the logo above, which contains the Star Wars name.

## Credits

Third-party code and licences: [THIRD_PARTY.md](THIRD_PARTY.md).
