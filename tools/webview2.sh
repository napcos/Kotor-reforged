#!/bin/sh
# Takes what a program for Windows needs to show web pages with Microsoft Edge: tools/webview2.sh
# The result goes to build/webview2, where cmake looks for it.
set -e
version=1.0.3595.46
sum=f448c20859199ecd846a7d693710d143a8cd019ad1dcdc4cd6332d842d871054
mkdir -p "$(dirname "$0")/../build"
build=$(cd "$(dirname "$0")/../build" && pwd)
archive=$build/webview2-$version.zip
[ -f "$archive" ] || curl -fL -o "$archive" "https://api.nuget.org/v3-flatcontainer/microsoft.web.webview2/$version/microsoft.web.webview2.$version.nupkg"
echo "$sum  $archive" | sha256sum -c -
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
python3 -I -m zipfile -e "$archive" "$work"
mkdir -p "$build/webview2"
cp "$work/build/native/include/WebView2.h" "$work/build/native/x64/WebView2Loader.dll" "$build/webview2/"
cp "$work/LICENSE.txt" "$build/webview2/webview2.txt"
# The compiler for Linux has it with a name in small letters only
cat >"$build/webview2/EventToken.h" <<'H'
#pragma once
typedef struct EventRegistrationToken { __int64 value; } EventRegistrationToken;
H
