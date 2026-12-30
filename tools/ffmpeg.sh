#!/bin/sh
# Builds the part of FFmpeg that reads Bink movies and JPEG pictures: tools/ffmpeg.sh linux | windows
# The result goes to build/ffmpeg-linux or build/ffmpeg-windows, where cmake looks for it.
set -e
version=n7.1.1
sum=f117507dc501f2a6c11f9241d8d0c3213846cfad91764361af37befd6b6c523d
case $1 in
linux) cross= ;;
windows)
    cross="--arch=x86_64 --target-os=mingw32"
    case $(uname -s) in MINGW*) ;; *) cross="$cross --cross-prefix=x86_64-w64-mingw32-" ;; esac ;;     # on Windows, in the MINGW64 shell of MSYS2
*) sed -n 2,3p "$0"; exit 1 ;;
esac
mkdir -p "$(dirname "$0")/../build"
build=$(cd "$(dirname "$0")/../build" && pwd)
archive=$build/ffmpeg-$version.tar.gz
[ -f "$archive" ] || curl -fL -o "$archive" https://codeload.github.com/FFmpeg/FFmpeg/tar.gz/refs/tags/$version
echo "$sum  $archive" | sha256sum -c -
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
tar xzf "$archive" -C "$work" --strip-components=1
cd "$work"
# shellcheck disable=SC2086
./configure --prefix="$build/ffmpeg-$1" $cross --disable-everything --disable-autodetect --disable-programs --disable-doc --disable-debug \
    --disable-network --disable-avdevice --disable-avfilter --disable-swscale --disable-swresample --disable-postproc --enable-pic \
    --enable-protocol=file --enable-demuxer=bink,image_jpeg_pipe --enable-parser=mjpeg --enable-decoder=bink,binkaudio_dct,binkaudio_rdft,mjpeg
make -j"$(nproc)" install
