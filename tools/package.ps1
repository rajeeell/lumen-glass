# Copyright 2026 The Lumen Glass Authors
# SPDX-License-Identifier: Apache-2.0
#
# Packages a Release build into dist\LumenGlass-<version>-x64.zip, with a
# .sha256 file next to it. Run from the repository root after building:
#
#   cmake --build --preset release
#   powershell -ExecutionPolicy Bypass -File tools/package.ps1

param(
    [string]$BuildDir = 'build\Release',
    [string]$OutDir = 'dist'
)
$ErrorActionPreference = 'Stop'

$match = Select-String -Path CMakeLists.txt -Pattern 'project\(LumenGlass VERSION ([0-9]+\.[0-9]+\.[0-9]+)'
if (-not $match) { throw 'Run this from the repository root (no version found in CMakeLists.txt).' }
$version = $match.Matches[0].Groups[1].Value

$files = 'lumen-glass.exe', 'lumen-explorer.dll'
foreach ($file in $files) {
    if (-not (Test-Path (Join-Path $BuildDir $file))) { throw "$file not found in $BuildDir. Build the release preset first." }
}

$name = "LumenGlass-$version-x64"
$stage = Join-Path $OutDir $name
if (Test-Path $stage) { [IO.Directory]::Delete((Resolve-Path $stage), $true) }
New-Item -ItemType Directory -Force $stage | Out-Null

foreach ($file in $files) { Copy-Item (Join-Path $BuildDir $file) $stage }
Copy-Item LICENSE (Join-Path $stage 'LICENSE.txt')

$readme = @"
Lumen Glass $version (preview)
https://github.com/rajeeell/lumen-glass

WHAT IT DOES
This preview makes the Windows 11 taskbar's background see-through, so the
blur behind it shows. The full glass effect (refraction and a bright rim),
Start, flyouts and app windows come in later versions.

HOW TO USE
1. Keep lumen-glass.exe and lumen-explorer.dll together in one folder.
2. Double-click lumen-glass.exe. A tray icon appears (it may be under the ^
   arrow next to the clock) and the taskbar turns see-through.
3. To turn it off, right-click the tray icon and choose Quit. The taskbar
   goes back to exactly how Windows draws it.

No administrator rights are needed. Lumen Glass does not start with Windows
yet: run it again after you sign in.

SETTINGS
%APPDATA%\LumenGlass\settings.ini. Open it from the tray icon, edit, then
choose "Reload settings". Documentation:
https://github.com/rajeeell/lumen-glass/blob/main/docs/CONFIGURATION.md

WINDOWS SMARTSCREEN
The program is not code-signed yet, so Windows may say it is from an unknown
publisher. Choose "More info", then "Run anyway". You can check the download
against the .sha256 file published with the release.

REMOVING IT
Quit it from the tray icon, delete this folder, and delete
%APPDATA%\LumenGlass if you want to remove the settings too. Nothing else is
installed.

LICENSE
Apache License 2.0, see LICENSE.txt. Lumen Glass is an independent project,
not affiliated with Microsoft or Apple.
"@
# Notepad-friendly line endings.
[IO.File]::WriteAllText((Join-Path $stage 'README.txt'), ($readme -replace "`r?`n", "`r`n"), (New-Object Text.UTF8Encoding $false))

$zip = Join-Path $OutDir "$name.zip"
if (Test-Path $zip) { Remove-Item -LiteralPath $zip }
Compress-Archive -Path (Join-Path $stage '*') -DestinationPath $zip

$hash = (Get-FileHash -Algorithm SHA256 $zip).Hash.ToLowerInvariant()
[IO.File]::WriteAllText("$zip.sha256", "$hash  $name.zip`n", (New-Object Text.UTF8Encoding $false))

Write-Output "Packaged $zip"
Write-Output "SHA-256 $hash"
