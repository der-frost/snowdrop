# Baut das Plugin. Alles Erzeugte landet in C:\obs-build.
#   .\build.ps1             bauen
#   .\build.ps1 -Install    bauen und in OBS einrichten (OBS vorher schließen)
param([switch]$Install)

$ErrorActionPreference = 'Stop'
$root = 'C:\obs-build'
$name = 'snowdrop'

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -products * -latest -property installationPath
$cmake = "$vs\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"

$build = "$root\build"

& $cmake -S $PSScriptRoot -B $build -G 'Visual Studio 18 2026' -A 'x64,version=10.0.26100.0' `
    "-DOBS_SDK_DIR=$($root.Replace('\','/'))"
if ($LASTEXITCODE -ne 0) { throw 'CMake-Konfiguration fehlgeschlagen' }

& $cmake --build $build --config RelWithDebInfo --parallel
if ($LASTEXITCODE -ne 0) { throw 'Bauen fehlgeschlagen' }

if ($Install) {
    if (Get-Process obs64 -ErrorAction SilentlyContinue) { throw 'OBS läuft noch. Bitte erst schließen.' }
    & $cmake --install $build --config RelWithDebInfo --prefix "$env:ProgramData\obs-studio\plugins"
    if ($LASTEXITCODE -ne 0) { throw 'Einrichten fehlgeschlagen' }
    # Die ersten Testversionen hießen obs-bild, beide zusammen gäbe zwei Docks.
    Remove-Item "$env:ProgramData\obs-studio\plugins\obs-bild" -Recurse -Force -ErrorAction SilentlyContinue
    "Eingerichtet in $env:ProgramData\obs-studio\plugins\$name"
}
