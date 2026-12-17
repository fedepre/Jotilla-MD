#!/bin/sh
set -eu
source_image=$1
out=$2
tmp=$(mktemp -d /tmp/jotilla-icon.XXXXXX)
trap 'rm -rf "$tmp"' EXIT HUP INT TERM
iconset="$tmp/Jotilla.iconset"
mkdir -p "$iconset"
for size in 16 32 128 256 512; do
    sips -z "$size" "$size" "$source_image" --out "$iconset/icon_${size}x${size}.png" >/dev/null
    double=$((size * 2))
    sips -z "$double" "$double" "$source_image" --out "$iconset/icon_${size}x${size}@2x.png" >/dev/null
done
iconutil -c icns "$iconset" -o "$tmp/Jotilla.icns"
mkdir -p "$out"
cp "$tmp/Jotilla.icns" "$out/Jotilla.icns"
