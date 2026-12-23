#!/bin/bash
# Baut snowdrop unter Linux gegen das installierte OBS.
#   ./build-linux.sh             bauen und packen (release/snowdrop-<version>-linux-<system>.tar.gz)
#   ./build-linux.sh --install   bauen und für den eigenen Benutzer einrichten
#
# Arch:   obs-studio cmake ninja gcc simde
# Ein Bau läuft nur auf Systemen mit mindestens so neuem Qt und glibc.
set -euo pipefail
root=$(cd "$(dirname "$0")" && pwd)
work=${SNOWDROP_BUILD_DIR:-$HOME/.cache}/snowdrop-build
version=$(sed -n 's/.*"version": "\([0-9]*\.[0-9]*\.[0-9]*\)",*$/\1/p' "$root/buildspec.json" | tail -n 1)
system=$(. /etc/os-release && echo "$ID")
mode=${1:-}
build="$work/build"

# Außerhalb des Projekts bauen, damit dort nichts liegen bleibt.
rm -rf "$work/src"
mkdir -p "$work/src"
cp -r "$root"/{cmake,data,src,CMakeLists.txt,buildspec.json} "$work/src"

flags="-ffile-prefix-map=$work/src=. -ffile-prefix-map=$build=build"
cmake -S "$work/src" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
	-DCMAKE_C_FLAGS="$flags" -DCMAKE_CXX_FLAGS="$flags" >"$work/cmake.log" || { cat "$work/cmake.log"; exit 1; }
cmake --build "$build"

# Aufbau, wie OBS ihn unter ~/.config/obs-studio/plugins erwartet
stage="$work/stage"
rm -rf "$stage"
mkdir -p "$stage/snowdrop/bin/64bit" "$stage/snowdrop/data"
cp -L "$build/snowdrop.so" "$stage/snowdrop/bin/64bit/snowdrop.so"
cp -r "$root/data/locale" "$stage/snowdrop/data"
strip --strip-unneeded "$stage/snowdrop/bin/64bit/snowdrop.so"
find "$stage" -type d -exec chmod 755 {} +
find "$stage" -type f -exec chmod 644 {} +
chmod 755 "$stage/snowdrop/bin/64bit/snowdrop.so"

case "$mode" in
--install)
	target="${XDG_CONFIG_HOME:-$HOME/.config}/obs-studio/plugins"
	mkdir -p "$target"
	rm -rf "$target/snowdrop"
	cp -r "$stage/snowdrop" "$target"
	echo "Eingerichtet in $target/snowdrop"
	;;
*)
	mkdir -p "$root/release"
	archive="$root/release/snowdrop-$version-linux-$system.tar.gz"
	# Ohne Benutzername und Uhrzeit des Baurechners
	tar -C "$stage" --owner=0 --group=0 --numeric-owner --mtime='2026-01-01 UTC' --sort=name -czf "$archive" snowdrop
	echo "Fertig: $archive ($(stat -c %s "$archive") Bytes)"
	;;
esac
