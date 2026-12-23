#!/bin/bash
# Baut snowdrop direkt auf dem Mac, für den Prozessor dieses Macs.
#   bash build-mac.sh             bauen und packen (release/snowdrop-<version>-macos-<prozessor>.zip)
#   bash build-mac.sh --install   bauen und für den eigenen Benutzer einrichten
#
# Nötig sind Apples Kommandozeilen-Werkzeuge (xcode-select --install) und ein
# installiertes OBS. Header von OBS und Qt lädt das Skript beim ersten Mal
# herunter und prüft ihre Prüfsummen (aus buildspec.json).
#
# OBS an einem anderen Ort: OBS_APP="/Pfad/zu/OBS.app" bash build-mac.sh
# Die fertige Datei für Intel und Apple Silicon zusammen baut build-mac.ps1.
set -euo pipefail
root=$(cd "$(dirname "$0")" && pwd)
work=${SNOWDROP_BUILD_DIR:-$HOME/Library/Caches/snowdrop-build}
app="${OBS_APP:-/Applications/OBS.app}/Contents/Frameworks"
arch=$(uname -m)
mode=${1:-}

fail() { echo "FEHLER: $*" >&2; exit 1; }

[ "$(uname -s)" = Darwin ] || fail "Dieses Skript läuft nur auf dem Mac."
xcode-select -p >/dev/null 2>&1 || fail "Die Kommandozeilen-Werkzeuge fehlen: xcode-select --install"
[ -f "$app/libobs.framework/Versions/A/libobs" ] || fail "OBS nicht gefunden. Pfad angeben mit OBS_APP=..."

# Liest einen Wert aus einem Abschnitt der buildspec.json.
spec() {
	awk -v block="\"$1\": {" -v key="\"$2\":" '
		index($0, block) { on = 1 }
		on && index($0, key) { gsub(/[",]/, ""); print $2; exit }' "$root/buildspec.json"
}
version=$(sed -n 's/^    "version": "\(.*\)",*$/\1/p' "$root/buildspec.json")
[ -n "$version" ] || fail "Version in buildspec.json nicht gefunden"

fetch() { # Datei, Adresse, Prüfsumme
	mkdir -p "$work/downloads"
	if [ ! -f "$work/downloads/$1" ]; then
		echo "Lade $1 ..."
		curl -fL --progress-bar -o "$work/downloads/$1.part" "$2"
		mv "$work/downloads/$1.part" "$work/downloads/$1"
	fi
	if [ "$(shasum -a 256 "$work/downloads/$1" | cut -d' ' -f1)" != "$3" ]; then
		rm -f "$work/downloads/$1"
		fail "Prüfsumme von $1 stimmt nicht, Datei gelöscht. Bitte noch einmal versuchen."
	fi
}

obs=$(spec obs-studio version)
deps=$(spec prebuilt version)
qt=$(spec qt6 version)
github="https://github.com/obsproject"
fetch "obs-studio-$obs.zip" "$github/obs-studio/archive/refs/tags/$obs.zip" "$(spec obs-studio windows-x64)"
fetch "macos-deps-$deps.tar.xz" "$github/obs-deps/releases/download/$deps/macos-deps-$deps-universal.tar.xz" "$(spec prebuilt macos)"
fetch "macos-qt6-$qt.tar.xz" "$github/obs-deps/releases/download/$qt/macos-deps-qt6-$qt-universal.tar.xz" "$(spec qt6 macos)"

sdk="$work/sdk-$obs-$deps-$qt"
if [ ! -f "$sdk/fertig" ]; then
	echo "Entpacke ..."
	rm -rf "$sdk"
	mkdir -p "$sdk/deps" "$sdk/qt" "$sdk/include"
	unzip -q "$work/downloads/obs-studio-$obs.zip" "obs-studio-$obs/libobs/*" "obs-studio-$obs/frontend/api/*" -d "$sdk"
	tar -xf "$work/downloads/macos-deps-$deps.tar.xz" -C "$sdk/deps"
	tar -xf "$work/downloads/macos-qt6-$qt.tar.xz" -C "$sdk/qt"
	for q in QtCore QtGui QtWidgets; do
		cp -R "$sdk/qt/lib/$q.framework/Versions/A/Headers" "$sdk/include/$q"
	done
	touch "$sdk/fertig"
fi
[ -f "$sdk/deps/include/simde/x86/sse2.h" ] || fail "simde fehlt in den OBS-Abhängigkeiten"

build="$work/build"
gen="$build/gen"
rm -rf "$build"
mkdir -p "$gen"

# Erzeugte Dateien, die sonst CMake anlegt
sed -e "s/@CMAKE_PROJECT_NAME@/snowdrop/g" -e "s/@CMAKE_PROJECT_VERSION@/$version/g" \
	"$root/src/plugin-support.c.in" >"$gen/plugin-support.c"
printf '#pragma once\n#define OBS_RELEASE_CANDIDATE 0\n#define OBS_BETA 0\n' >"$gen/obsconfig.h"
for header in "$root"/src/*.hpp; do
	if grep -q Q_OBJECT "$header"; then
		name=$(basename "$header" .hpp)
		"${MOC:-$sdk/qt/libexec/moc}" "$header" -o "$gen/moc_$name.cpp"
	fi
done

echo "Baue snowdrop $version für $arch ..."
target=(-arch "$arch" -mmacosx-version-min=13.0)
flags=(-O2 -DNDEBUG -fPIC -fvisibility=hidden -Wall "-ffile-prefix-map=$root=." "-I$root/src" "-I$gen"
	-isystem "$sdk/obs-studio-$obs/libobs" -isystem "$sdk/obs-studio-$obs/frontend/api"
	-idirafter "$sdk/deps/include")
cxxflags=(-std=c++17 -fvisibility-inlines-hidden -DQT_NO_DEBUG -DQT_CORE_LIB -DQT_GUI_LIB -DQT_WIDGETS_LIB
	-isystem "$sdk/include" -isystem "$sdk/include/QtCore" -isystem "$sdk/include/QtGui" -isystem "$sdk/include/QtWidgets")

pids=()
clang "${target[@]}" "${flags[@]}" -c "$gen/plugin-support.c" -o "$build/plugin-support.o" &
pids+=($!)
for source in "$root"/src/*.cpp "$gen"/*.cpp; do
	name=$(basename "$source" .cpp)
	clang++ "${target[@]}" "${flags[@]}" "${cxxflags[@]}" -c "$source" -o "$build/$name.o" &
	pids+=($!)
done
for pid in "${pids[@]}"; do wait "$pid" || fail "Kompilieren fehlgeschlagen"; done

plugin="$build/snowdrop.plugin"
mkdir -p "$plugin/Contents/MacOS" "$plugin/Contents/Resources"
# Direkt gegen die Bibliotheken des installierten OBS linken
clang++ "${target[@]}" -shared -o "$plugin/Contents/MacOS/snowdrop" -Wl,-install_name,@rpath/snowdrop "$build"/*.o \
	"$app/libobs.framework/Versions/A/libobs" "$app/obs-frontend-api.dylib" \
	"$app/QtCore.framework/Versions/A/QtCore" "$app/QtGui.framework/Versions/A/QtGui" \
	"$app/QtWidgets.framework/Versions/A/QtWidgets" -lcurl
strip -x "$plugin/Contents/MacOS/snowdrop"
cp -R "$root/data/locale" "$plugin/Contents/Resources/locale"
cat >"$plugin/Contents/Info.plist" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>CFBundleExecutable</key>
	<string>snowdrop</string>
	<key>CFBundleIdentifier</key>
	<string>$(spec macos bundleId)</string>
	<key>CFBundleInfoDictionaryVersion</key>
	<string>6.0</string>
	<key>CFBundleName</key>
	<string>snowdrop</string>
	<key>CFBundlePackageType</key>
	<string>BNDL</string>
	<key>CFBundleShortVersionString</key>
	<string>$version</string>
	<key>CFBundleVersion</key>
	<string>$version</string>
	<key>LSMinimumSystemVersion</key>
	<string>13.0</string>
</dict>
</plist>
EOF
# Ohne Apple-Konto, aber Apple Silicon verlangt mindestens diese Signatur
codesign --force --sign - "$plugin"

case "$mode" in
--install)
	plugins="$HOME/Library/Application Support/obs-studio/plugins"
	mkdir -p "$plugins"
	rm -rf "$plugins/snowdrop.plugin"
	cp -R "$plugin" "$plugins/"
	echo "Eingerichtet in $plugins. OBS neu starten."
	;;
*)
	mkdir -p "$root/release"
	archive="$root/release/snowdrop-$version-macos-$arch.zip"
	rm -f "$archive"
	ditto -c -k --keepParent "$plugin" "$archive"
	echo "Fertig: $archive"
	;;
esac
