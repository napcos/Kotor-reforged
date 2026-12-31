#!/bin/sh
# Builds libarchive, which reads the zip, 7z and rar files of mods and updates: tools/libarchive.sh linux | windows
# The result goes to build/libarchive-linux or build/libarchive-windows, where cmake looks for it.
set -e
case $1 in
linux) cross= ;;
windows)
    case $(uname -s) in
    MINGW*) cross= ;;       # on Windows, in the MINGW64 shell of MSYS2
    *)  suffix=; if command -v x86_64-w64-mingw32-gcc-posix >/dev/null; then suffix=-posix; fi        # Debian and Ubuntu have two of them
        cross="-DCMAKE_SYSTEM_NAME=Windows -DCMAKE_C_COMPILER=x86_64-w64-mingw32-gcc$suffix -DCMAKE_RC_COMPILER=x86_64-w64-mingw32-windres" ;;
    esac ;;
*) sed -n 2,3p "$0"; exit 1 ;;
esac
mkdir -p "$(dirname "$0")/../build"
build=$(cd "$(dirname "$0")/../build" && pwd)
get() {     # file, address, sum
    [ -f "$build/$1" ] || curl -fL -o "$build/$1" "https://github.com/$2/$1"
    echo "$3  $build/$1" | sha256sum -c -
}
get zlib-1.4.tar.gz madler/zlib/releases/download/v1.4 02dd159783677a749c04adbdd02b55b8a2bcc7e054f51b76b549199a916ad584
get xz-5.8.5.tar.gz tukaani-project/xz/releases/download/v5.8.5 7393bd41ebac79c9817547f27b599a55db5574978f5902453f5a9e6665fec789
get libarchive-3.8.12.tar.gz libarchive/libarchive/releases/download/v3.8.12 6f7a14d9988277aa115ef9b6c83a4aaae8e0ff0aa5861ed1e743dbd81f4d7454
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
make_it() {     # name, what cmake needs
    name=$1; shift
    mkdir "$work/$name"; tar xzf "$build/$name.tar.gz" -C "$work/$name" --strip-components=1
    # shellcheck disable=SC2086
    cmake -S "$work/$name" -B "$work/$name-build" $cross -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$work/out" -DCMAKE_INSTALL_LIBDIR=lib \
        -DCMAKE_PREFIX_PATH="$work/out" -DCMAKE_POSITION_INDEPENDENT_CODE=ON -DBUILD_SHARED_LIBS=OFF -DBUILD_TESTING=OFF "$@"
    cmake --build "$work/$name-build" -j"$(nproc)" --target install
}
make_it zlib-1.4 -DZLIB_BUILD_TESTING=OFF -DZLIB_BUILD_SHARED=OFF
z=$(ls "$work"/out/lib/libz*.a | head -1)
make_it xz-5.8.5 -DXZ_NLS=OFF -DXZ_TOOL_XZ=OFF -DXZ_TOOL_XZDEC=OFF -DXZ_TOOL_LZMADEC=OFF -DXZ_TOOL_LZMAINFO=OFF -DXZ_TOOL_SCRIPTS=OFF -DXZ_DOC=OFF
make_it libarchive-3.8.12 -DZLIB_INCLUDE_DIR="$work/out/include" -DZLIB_LIBRARY="$z" -DLIBLZMA_INCLUDE_DIR="$work/out/include" -DLIBLZMA_LIBRARY="$work/out/lib/liblzma.a" -DCMAKE_C_FLAGS=-DLZMA_API_STATIC \
    -DENABLE_TEST=OFF -DENABLE_TAR=OFF -DENABLE_CPIO=OFF -DENABLE_CAT=OFF -DENABLE_UNZIP=OFF -DENABLE_WERROR=OFF -DENABLE_INSTALL=ON \
    -DENABLE_BZip2=OFF -DENABLE_LZ4=OFF -DENABLE_ZSTD=OFF -DENABLE_LIBB2=OFF -DENABLE_LIBXML2=OFF -DENABLE_EXPAT=OFF -DENABLE_WIN32_XMLLITE=OFF \
    -DENABLE_OPENSSL=OFF -DENABLE_MBEDTLS=OFF -DENABLE_NETTLE=OFF -DENABLE_CNG=OFF -DENABLE_ICONV=OFF -DENABLE_ACL=OFF -DENABLE_XATTR=OFF
mkdir -p "$build/libarchive-$1/lib" "$build/libarchive-$1/include"
cp "$z" "$build/libarchive-$1/lib/libz.a"
cp "$work/out/lib/liblzma.a" "$work/out/lib/libarchive.a" "$build/libarchive-$1/lib/"
cp "$work"/out/include/archive*.h "$build/libarchive-$1/include/"
cp "$work/libarchive-3.8.12/COPYING" "$build/libarchive-$1/libarchive.txt"
cp "$work/xz-5.8.5/COPYING.0BSD" "$build/libarchive-$1/liblzma.txt"
cp "$work/zlib-1.4/LICENSE" "$build/libarchive-$1/zlib.txt"
