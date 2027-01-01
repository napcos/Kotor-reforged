#!/bin/bash
# Makes what can be published: tools/release.sh linux | windows
#   linux    build/KOTOR-Reforged-Linux-x64.AppImage    for glibc 2.35 (Ubuntu 22.04) and later ones; needs squashfs-tools
#   windows  build/KOTOR-Reforged-Windows-x64.zip        from Linux, with mingw-w64
# Both have the launcher and all that turns swkotor.exe of the player into kotor.img. Nothing in them comes from the game.
set -e
case $1 in linux | windows) ;; *) sed -n 2,5p "$0"; exit 1 ;; esac
root=$(cd "$(dirname "$0")/.." && pwd)
build=$root/build
work=$build/release-$1
mkdir -p "$build/get" "$work"
get() {     # file, address, sum
    [ -f "$build/get/$1" ] || curl -fL -o "$build/get/$1" "$2"
    echo "$3  $build/get/$1" | sha256sum -c -
}
python_version=3.12.8+20250115
python_address=https://github.com/astral-sh/python-build-standalone/releases/download/20250115/cpython-3.12.8%2B20250115
wheels=https://files.pythonhosted.org/packages
get nasm.tar.xz http://archive.ubuntu.com/ubuntu/pool/universe/n/nasm/nasm_2.16.01.orig.tar.xz c77745f4802375efeee2ec5c0ad6b7f037ea9c87c92b149a9637ff099f162558
get pefile.whl $wheels/54/16/12b82f791c7f50ddec566873d5bdd245baa1491bac11d15ffb98aecc8f8b/pefile-2024.8.26-py3-none-any.whl 76f8b485dcd3b1bb8166f1128d395fa3d87af26360c2358fb75b80019b957c6f
if [ "$1" = linux ]; then
    get python-linux.tar.gz $python_address-x86_64-unknown-linux-gnu-install_only_stripped.tar.gz 34a5a1619aba16544ec8d6f225be59b333d650f58983eeca25193722dc9016fd
    get capstone-linux.whl $wheels/15/3e/3a4f45dd4eda6fc8051f76bf3ed50ead6040d827000371211fbaaf057625/capstone-5.0.7-py3-none-manylinux_2_17_x86_64.manylinux2014_x86_64.whl b809a9654844ce0d35099121a851ddd2ab2689df1ff6687037babcedcaae6391
    get SDL2-linux.whl $wheels/2b/1c/91fb667c3968b420de5dd76e840259b44b876b6fc84c5889151633fcc06e/pysdl2_dll-2.32.10-py2.py3-none-manylinux_2_28_x86_64.whl 1e6139e3ce832d95d8376b77f4c9288bef34d6b131f844f2a5fcc8873ce8e6da
    get appimage-runtime https://github.com/AppImage/type2-runtime/releases/download/20251108/runtime-x86_64 2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d
    cc=gcc cxx=g++ strip=strip host= end=
else
    get python-windows.tar.gz $python_address-x86_64-pc-windows-msvc-install_only_stripped.tar.gz 8a4e9e748eeee7ae71048a108a55a9bac48f8bedf9dff413a7c87744f0408ef1
    get capstone-windows.whl $wheels/70/39/2138d890a8e827636b9de9924fbc8527fe83e38b6d26605b30ac55e30ebe/capstone-5.0.7-py3-none-win_amd64.whl 4ab8bcb7da8f221ff45926ca168ca33e76f7237d06fbf3c10780002faa2670e1
    get SDL2-mingw.tar.gz https://github.com/libsdl-org/SDL/releases/download/release-2.32.10/SDL2-devel-2.32.10-mingw.tar.gz 83a5d74012311edc3c0d40ea6faecbe57ad692aa033fa5dc273cc937e3938ff2
    suffix=; if command -v x86_64-w64-mingw32-g++-posix >/dev/null; then suffix=-posix; fi
    cc=x86_64-w64-mingw32-gcc$suffix cxx=x86_64-w64-mingw32-g++$suffix strip=x86_64-w64-mingw32-strip host=--host=x86_64-w64-mingw32 end=.exe
fi

# ---- The program
[ -d "$build/ffmpeg-$1" ] || "$root/tools/ffmpeg.sh" "$1"
[ -d "$build/glslang-$1" ] || "$root/tools/glslang.sh" "$1"
[ -d "$build/libarchive-$1" ] || "$root/tools/libarchive.sh" "$1"
[ "$1" = linux ] || [ -d "$build/webview2" ] || "$root/tools/webview2.sh"
if [ "$1" = linux ]; then
    # SDL 2.32.10 as compiled on an old system for the Python package pysdl2-dll; the program itself is linked with the one of this system
    python3 -m zipfile -e "$build/get/SDL2-linux.whl" "$work/sdl"
    cmake -S "$root" -B "$work/program"
else
    [ -d "$work/sdl" ] || { mkdir -p "$work/sdl"; tar xzf "$build/get/SDL2-mingw.tar.gz" -C "$work/sdl" --strip-components=1; }
    cmake -S "$root" -B "$work/program" -DCMAKE_TOOLCHAIN_FILE="$root/cmake/mingw.cmake" -DSDL2_DIR="$work/sdl/x86_64-w64-mingw32/lib/cmake/SDL2"
fi
cmake --build "$work/program" -j"$(nproc)"

# ---- What converts the program of the game
tools=$work/tools
if [ ! -f "$tools/nasm$end" ]; then
    mkdir -p "$tools" "$work/nasm"; tar xJf "$build/get/nasm.tar.xz" -C "$work/nasm" --strip-components=1
    (cd "$work/nasm" && ./configure $host CC=$cc CFLAGS=-O2 LDFLAGS=-static && make -j"$(nproc)" nasm$end)
    $strip -o "$tools/nasm$end" "$work/nasm/nasm$end"
fi
srw=$root/third_party/srw
mkdir -p "$work/srw"
(cd "$work/srw" && rm -f ./*.o && $cc -O2 -w -DHAVE_STRING_H=1 -I"$srw/udis86-1.7.2" -c "$srw"/*.c "$srw"/udis86-1.7.2/libudis86/*.c \
    && $cxx -std=c++20 -O2 -w -DHAVE_STRING_H=1 -I"$srw/udis86-1.7.2" -c "$srw"/*.cpp && $cxx -static -s ./*.o -o "$tools/srw$end")

# ---- All together
out=$work/KOTOR-Reforged
rm -rf "$out"
mkdir -p "$out/reforged" "$out/converter/bin" "$out/converter/runtime" "$out/licenses/third_party"
cp "$tools/nasm$end" "$tools/srw$end" "$out/converter/bin/"
cp -r "$root/hints" "$out/converter/"
cp -r "$root/runtime/x64" "$out/converter/runtime/"
# A kotor.img made by another version of these is made again
(cd "$root" && find tools/{prepare,convert,analyze,assemble,link}.py hints runtime/x64 third_party/srw -type f ! -name '*.pyc' | LC_ALL=C sort | xargs sha256sum | sha256sum | cut -c1-16) >"$out/converter/version"
cp "$root/tools/release/recomplauncher.json" "$out/"
mkdir "$out/converter/tools"; for f in prepare convert analyze assemble link; do cp "$root/tools/$f.py" "$out/converter/tools/"; done
tar xzf "$build/get/python-$1.tar.gz" -C "$out/converter"
python=$out/converter/python
if [ "$1" = linux ]; then lib=$python/lib/python3.12; else lib=$python/Lib; fi
for w in pefile capstone-$1; do python3 -m zipfile -e "$build/get/$w.whl" "$lib/site-packages"; done
# the parts of Python that nothing here uses
rm -rf "$lib"/{test,idlelib,tkinter,turtledemo,ensurepip,lib2to3,pydoc_data,config-3.12-x86_64-linux-gnu} "$lib"/site-packages/pip* "$python"/{include,share,tcl,libs,Scripts} "$python"/lib/{tcl,tk,itcl,thread,pkgconfig}* "$python"/DLLs/{tcl,tk,_tkinter,_test}*
find "$python" -name __pycache__ -prune -exec rm -rf {} +
cp "$root/reforged/logo_sw_02.tpc" "$out/reforged/"
cp "$root/LICENSE" "$out/licenses/"; cp "$root/THIRD_PARTY.md" "$out/licenses/"
for t in rajdhani/OFL.txt fira/OFL.txt srw/README.md; do mkdir -p "$out/licenses/third_party/${t%/*}"; cp "$root/third_party/$t" "$out/licenses/third_party/$t"; done
cp "$work/nasm/LICENSE" "$out/licenses/third_party/nasm.txt"
cp "$build/libarchive-$1"/*.txt "$out/licenses/third_party/"
if [ "$1" = linux ]; then $strip -o "$out/kotor-reforged" "$work/program/kotor-reforged"; else cp "$work/program/kotor-reforged.exe" "$out/"; fi      # the other one is already stripped
if [ "$1" = windows ]; then
    cp "$work/sdl/x86_64-w64-mingw32/bin/SDL2.dll" "$build/webview2/WebView2Loader.dll" "$out/"
    cp "$build/webview2/webview2.txt" "$out/licenses/third_party/"
    sed 's/$/\r/' "$root/tools/release/README-Windows.txt" >"$out/README.txt"
    rm -f "$build/KOTOR-Reforged-Windows-x64.zip"
    (cd "$work" && python3 -m zipfile -c "$build/KOTOR-Reforged-Windows-x64.zip" KOTOR-Reforged)
    ls -l "$build/KOTOR-Reforged-Windows-x64.zip"
else
    mkdir "$out/lib"; cp "$work/sdl/sdl2dll/dll/libSDL2-2.0.so" "$out/lib/libSDL2-2.0.so.0"
    # The program can run on systems as old as Ubuntu 22.04
    ! objdump -T "$out/kotor-reforged" | grep -E "GLIBC_2\.(3[6-9]|[4-9][0-9])"
    cp "$root/tools/release/kotor-reforged.desktop" "$root/tools/release/kotor-reforged.png" "$out/"
    ln -s kotor-reforged.png "$out/.DirIcon"; ln -s kotor-reforged "$out/AppRun"
    mksquashfs "$out" "$work/files.squashfs" -root-owned -noappend -comp zstd -quiet
    cat "$build/get/appimage-runtime" "$work/files.squashfs" >"$build/KOTOR-Reforged-Linux-x64.AppImage"
    chmod +x "$build/KOTOR-Reforged-Linux-x64.AppImage"
    ls -l "$build/KOTOR-Reforged-Linux-x64.AppImage"
fi
