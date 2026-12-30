#!/bin/sh
# Builds glslang, which compiles the shaders, and takes the Vulkan headers: tools/glslang.sh linux | windows
# The result goes to build/glslang-linux or build/glslang-windows, where cmake looks for it.
set -e
case $1 in
linux) cross= ;;
windows)
    case $(uname -s) in
    MINGW*) cross= ;;       # on Windows, in the MINGW64 shell of MSYS2
    *)  suffix=; if command -v x86_64-w64-mingw32-g++-posix >/dev/null; then suffix=-posix; fi        # Debian and Ubuntu have two of them
        cross="-DCMAKE_SYSTEM_NAME=Windows -DCMAKE_C_COMPILER=x86_64-w64-mingw32-gcc$suffix -DCMAKE_CXX_COMPILER=x86_64-w64-mingw32-g++$suffix" ;;
    esac ;;
*) sed -n 2,3p "$0"; exit 1 ;;
esac
mkdir -p "$(dirname "$0")/../build"
build=$(cd "$(dirname "$0")/../build" && pwd)
get() {     # file, address, sum
    [ -f "$build/$1" ] || curl -fL -o "$build/$1" "$2"
    echo "$3  $build/$1" | sha256sum -c -
}
get glslang-15.1.0.tar.gz https://codeload.github.com/KhronosGroup/glslang/tar.gz/refs/tags/15.1.0 4bdcd8cdb330313f0d4deed7be527b0ac1c115ff272e492853a6e98add61b4bc
get vulkan-headers-1.3.275.tar.gz https://codeload.github.com/KhronosGroup/Vulkan-Headers/tar.gz/refs/tags/v1.3.275 7161da645dbd33fd4ea61eec08e0d77389a640010acbf4afc00234f84df9b314
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir "$work/glslang" "$work/headers"
tar xzf "$build/glslang-15.1.0.tar.gz" -C "$work/glslang" --strip-components=1
tar xzf "$build/vulkan-headers-1.3.275.tar.gz" -C "$work/headers" --strip-components=1
# shellcheck disable=SC2086
cmake -S "$work/glslang" -B "$work/build" $cross -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$build/glslang-$1" -DCMAKE_INSTALL_LIBDIR=lib \
    -DENABLE_OPT=OFF -DENABLE_GLSLANG_BINARIES=OFF -DENABLE_HLSL=OFF -DENABLE_SPVREMAPPER=OFF -DBUILD_EXTERNAL=OFF -DGLSLANG_TESTS=OFF -DBUILD_SHARED_LIBS=OFF
cmake --build "$work/build" -j"$(nproc)" --target install
cp -r "$work/headers/include/vulkan" "$work/headers/include/vk_video" "$build/glslang-$1/include/"
