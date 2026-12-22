# Baut die Mac-Version (Intel und Apple Silicon, ab macOS 13) unter Windows mit Zig.
# Ergebnis: release\snowdrop-<version>-macos.zip
$ErrorActionPreference = 'Stop'
$root = 'C:\obs-build'
$zig = (Get-ChildItem "$root\zig" -Recurse -Filter zig.exe | Select-Object -First 1).FullName
$obsSrc = "$root\obs-studio\obs-studio-33.0.1"
$obsApp = "$root\obs-mac\OBS Studio 33.0.1 (Intel)\OBS.app\Contents"
$qt = "$root\qt6-mac"
$out = "$root\build-mac"
$src = "$PSScriptRoot\src"

$spec = Get-Content "$PSScriptRoot\buildspec.json" -Raw -Encoding UTF8 | ConvertFrom-Json
$name = $spec.name
$version = $spec.version

Remove-Item $out -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force "$out\gen", "$out\x86_64\lib", "$out\arm64\lib" | Out-Null

# Erzeugte Dateien, die sonst CMake anlegt
$utf8 = New-Object Text.UTF8Encoding $false
$support = [IO.File]::ReadAllText("$src\plugin-support.c.in")
$support = $support.Replace('@CMAKE_PROJECT_NAME@', $name).Replace('@CMAKE_PROJECT_VERSION@', $version)
[IO.File]::WriteAllText("$out\gen\plugin-support.c", $support, $utf8)
[IO.File]::WriteAllText("$out\gen\obsconfig.h", "#pragma once`n#define OBS_RELEASE_CANDIDATE 0`n#define OBS_BETA 0`n", $utf8)
foreach ($h in 'downloader', 'drop-dock', 'position-dialog', 'update-check') {
    & "$root\qt6\bin\moc.exe" -D__APPLE__ -DQ_OS_MACOS "$src\$h.hpp" -o "$out\gen\moc_$h.cpp"
    if ($LASTEXITCODE -ne 0) { throw "moc fehlgeschlagen: $h" }
}

# Intel: gegen die Bibliotheken aus dem echten Mac-OBS linken
Copy-Item "$obsApp\Frameworks\libobs.framework\Versions\A\libobs" "$out\x86_64\lib\libobs.dylib"
Copy-Item "$obsApp\Frameworks\obs-frontend-api.dylib" "$out\x86_64\lib\obs-frontend-api.dylib"
foreach ($q in 'QtCore', 'QtGui', 'QtWidgets') {
    Copy-Item "$obsApp\Frameworks\$q.framework\Versions\A\$q" "$out\x86_64\lib\$q.dylib"
    Copy-Item "$qt\lib\$q.dylib" "$out\arm64\lib\$q.dylib"
}
# Apple Silicon: Vorlagen mit denselben Funktionsnamen, Qt gibt es für beide
foreach ($l in 'libobs', 'obs-frontend-api') {
    python -I "$PSScriptRoot\tools\fat-mac.py" stub "$out\x86_64\lib\$l.dylib" "$out\arm64\lib\$l.tbd"
    if ($LASTEXITCODE -ne 0) { throw "Vorlage fehlgeschlagen: $l" }
}
# libcurl gehört zu macOS, OBS benutzt dieselbe
$curl = @"
--- !tapi-tbd
tbd-version: 4
targets: [ x86_64-macos, arm64-macos ]
install-name: '/usr/lib/libcurl.4.dylib'
current-version: 9
compatibility-version: 7
exports:
  - targets: [ x86_64-macos, arm64-macos ]
    symbols: [ _curl_easy_init, _curl_easy_setopt, _curl_easy_perform, _curl_easy_cleanup, _curl_easy_strerror,
               _curl_slist_append, _curl_slist_free_all ]
...

"@ -replace "`r", ''
foreach ($arch in 'x86_64', 'arm64') { [IO.File]::WriteAllText("$out\$arch\lib\libcurl.tbd", $curl, $utf8) }

$common = @('-O2', '-DNDEBUG', '-fPIC', '-fvisibility=hidden', '-Wall',
    "-I$src", "-I$out\gen", '-isystem', "$obsSrc\libobs", '-isystem', "$obsSrc\frontend\api",
    # Nur für simde und curl, reine Header und auf allen Systemen gleich
    '-idirafter', "$root\obs-deps\include")
$cxx = $common + @('-std=c++17', '-fvisibility-inlines-hidden', '-DQT_NO_DEBUG', '-DQT_CORE_LIB', '-DQT_GUI_LIB',
    '-DQT_WIDGETS_LIB', '-isystem', "$qt\include", '-isystem', "$qt\include\QtCore", '-isystem', "$qt\include\QtGui",
    '-isystem', "$qt\include\QtWidgets")

$jobs = @(@{ in = "$out\gen\plugin-support.c"; cmd = 'cc'; flags = $common })
$files = @(Get-ChildItem "$src\*.cpp") + @(Get-ChildItem "$out\gen\*.cpp")
foreach ($f in $files) { $jobs += @{ in = $f.FullName; cmd = 'c++'; flags = $cxx } }

$bundle = "$out\$name.plugin\Contents"
New-Item -ItemType Directory -Force "$bundle\MacOS", "$bundle\Resources" | Out-Null

foreach ($arch in 'x86_64', 'arm64') {
    $target = if ($arch -eq 'arm64') { 'aarch64-macos.13.0' } else { 'x86_64-macos.13.0' }
    $running = foreach ($j in $jobs) {
        $obj = "$out\$arch\" + [IO.Path]::GetFileNameWithoutExtension($j.in) + '.o'
        $argList = @($j.cmd, '-target', $target) + $j.flags + @('-c', $j.in, '-o', $obj) | ForEach-Object { "`"$_`"" }
        $p = Start-Process $zig -ArgumentList ($argList -join ' ') -WindowStyle Hidden -PassThru -RedirectStandardError "$obj.log"
        $null = $p.Handle
        @{ p = $p; obj = $obj }
    }
    $failed = $false
    foreach ($r in $running) {
        $r.p.WaitForExit()
        Get-Content "$($r.obj).log" | Select-Object -First 30
        if ($r.p.ExitCode -ne 0) { $failed = $true; "FEHLER bei $($r.obj)" }
    }
    if ($failed) { throw "Kompilieren fehlgeschlagen ($arch)" }

    $link = @('c++', '-target', $target, '-shared', '-O2', '-s', '-o', "$out\$arch\$name",
        "-Wl,-install_name,@rpath/$name") + $running.obj + (Get-ChildItem "$out\$arch\lib\*").FullName
    & $zig @link
    if ($LASTEXITCODE -ne 0) { throw "Linken fehlgeschlagen ($arch)" }
}
python -I "$PSScriptRoot\tools\fat-mac.py" merge "$bundle\MacOS\$name" "$out\x86_64\$name" "$out\arm64\$name"
if ($LASTEXITCODE -ne 0) { throw 'Zusammenfügen fehlgeschlagen' }
Copy-Item "$PSScriptRoot\data\*" "$bundle\Resources" -Recurse
$plist = @"
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>CFBundleDevelopmentRegion</key>
	<string>en</string>
	<key>CFBundleDisplayName</key>
	<string>$name</string>
	<key>CFBundleExecutable</key>
	<string>$name</string>
	<key>CFBundleIdentifier</key>
	<string>$($spec.platformConfig.macos.bundleId)</string>
	<key>CFBundleInfoDictionaryVersion</key>
	<string>6.0</string>
	<key>CFBundleName</key>
	<string>$name</string>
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
"@ -replace "`r", ''
[IO.File]::WriteAllText("$bundle\Info.plist", $plist, $utf8)

foreach ($arch in 'x86_64', 'arm64') {
    python -I "$PSScriptRoot\tools\check-mac.py" "$bundle\MacOS\$name" "$obsApp" "$qt\lib" $arch
    if ($LASTEXITCODE -ne 0) { throw "Prüfung gegen das Mac-OBS fehlgeschlagen ($arch)" }
}

New-Item -ItemType Directory -Force "$PSScriptRoot\release" | Out-Null
$zip = "$PSScriptRoot\release\$name-$version-macos.zip"
python -I "$PSScriptRoot\tools\zip-mac.py" "$out\$name.plugin" $zip
if ($LASTEXITCODE -ne 0) { throw 'ZIP fehlgeschlagen' }
"Fertig: $zip"
