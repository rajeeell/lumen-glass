# Copyright 2026 The Lumen Glass Authors
# SPDX-License-Identifier: Apache-2.0
#
# Packages a Release build into dist\LumenGlass-<version>-x64.zip and, with
# -Installer, dist\LumenGlass-<version>-Setup.exe, each with a .sha256 file
# next to it. The installer needs Inno Setup 6.6 or later. Run from the
# repository root after building:
#
#   cmake --build --preset release
#   powershell -ExecutionPolicy Bypass -File tools/package.ps1

param(
    [string]$BuildDir = 'build\Release',
    [string]$OutDir = 'dist',
    [switch]$Installer
)
$ErrorActionPreference = 'Stop'

$match = Select-String -Path CMakeLists.txt -Pattern 'project\(LumenGlass VERSION ([0-9]+\.[0-9]+\.[0-9]+)'
if (-not $match) { throw 'Run this from the repository root (no version found in CMakeLists.txt).' }
$version = $match.Matches[0].Groups[1].Value

$files = 'lumen-glass.exe', 'lumen-explorer.dll', 'lumen-dwm-host.exe', 'lumen-dwm.dll'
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
Lumen Glass gives the Windows 11 shell a glass look: the taskbar, Start,
quick settings, the notification center, pop-up notifications, Alt+Tab,
Task View, the Win+X and taskbar menus, jump lists, window previews and the
volume and brightness bar.
What is behind them shows through frosted and tinted, following light and
dark mode. With refraction on, the glass edge bends what is behind it.
File Explorer's tabs and address bar get Windows' own frosted look while
you use the window. Other app windows and File Explorer's right-click menus
stay as they are.

The emoji panel (Win+.) and clipboard history (Win+V) can have the glass
too. That is off until you turn it on in the settings, because it loads
Lumen Glass into the Windows process that also runs the touch keyboard. It
changes only the background there and does not read what you type or copy.

The glass turns off while battery saver is on or Windows' transparency
effects are off, and comes back by itself.

Needs Windows 11, 64-bit.

HOW TO USE
1. Keep all four files together in one folder: lumen-glass.exe,
   lumen-explorer.dll, lumen-dwm-host.exe and lumen-dwm.dll.
2. Double-click lumen-glass.exe. The shell turns to glass, and the first
   time the settings open: a switch for each part of the shell, sliders for
   blur, tint and refraction, and Start with Windows. Changes show at once.
3. The first time, Windows also asks for administrator rights, for the
   refraction (see below).
4. You can close the settings; the glass stays on. To open them again, click
   the Lumen Glass icon near the clock (it may be behind the ^ arrow), or
   double-click lumen-glass.exe again.
5. To turn it off, right-click that icon and choose Quit. Everything goes
   back to exactly how Windows draws it.

REFRACTION AND ADMINISTRATOR RIGHTS
Refraction is drawn inside Windows' compositor (dwm.exe), by
lumen-dwm-host.exe. The first time, Windows asks for administrator rights
once, to set up a task that runs it from %ProgramData%\LumenGlass. After
that it starts without asking, until you update Lumen Glass. When
refraction turns on, the screen goes dark for about a second while Windows
restarts its compositor. On each new Windows build, the host downloads that
build's symbols for dwmcore.dll from Microsoft's symbol server, once.
Everything else works without administrator rights: set Refraction to 0 to
skip this part. If you answer No, the rest of the glass still works.

SETTINGS
Click the icon near the clock. The settings are kept in
%APPDATA%\LumenGlass\settings.ini. Documentation:
https://github.com/rajeeell/lumen-glass/blob/main/docs/CONFIGURATION.md

WINDOWS SMARTSCREEN
The program is not code-signed yet, so Windows may say it is from an unknown
publisher. Choose "More info", then "Run anyway". You can check the download
against the .sha256 file published with the release.

REMOVING IT
1. If you turned on Start with Windows, turn it off in the settings.
2. Right-click the icon near the clock and choose Quit.
3. If refraction was ever on, run "lumen-dwm-host.exe --uninstall --purge"
   from an administrator command prompt in this folder. It removes the task
   that starts it and %ProgramData%\LumenGlass.
4. Delete this folder, and %APPDATA%\LumenGlass to remove the settings.

LICENSE
Apache License 2.0, see LICENSE.txt. Lumen Glass is an independent project,
not affiliated with Microsoft or Apple.
"@
# Notepad-friendly line endings.
[IO.File]::WriteAllText((Join-Path $stage 'README.txt'), ($readme -replace "`r?`n", "`r`n"), (New-Object Text.UTF8Encoding $false))

$zip = Join-Path $OutDir "$name.zip"
if (Test-Path $zip) { Remove-Item -LiteralPath $zip }
Compress-Archive -Path (Join-Path $stage '*') -DestinationPath $zip

function Write-Hash([string]$path) {
    $hash = (Get-FileHash -Algorithm SHA256 $path).Hash.ToLowerInvariant()
    [IO.File]::WriteAllText("$path.sha256", "$hash  $(Split-Path -Leaf $path)`n", (New-Object Text.UTF8Encoding $false))
    Write-Output "Packaged $path"
    Write-Output "SHA-256 $hash"
}
$zip = (Resolve-Path $zip).Path
Write-Hash $zip

if ($Installer) {
    $iscc = (Get-Command ISCC.exe -ErrorAction SilentlyContinue).Source
    if (-not $iscc) { $iscc = Join-Path ${env:ProgramFiles(x86)} 'Inno Setup 6\ISCC.exe' }
    if (-not (Test-Path $iscc)) { throw 'Inno Setup 6 was not found (https://jrsoftware.org/isinfo.php).' }
    $out = (Resolve-Path $OutDir).Path
    & $iscc /Qp "/DAppVersion=$version" "/DSourceDir=$((Resolve-Path $stage).Path)" "/DOutputDir=$out" (Join-Path $PSScriptRoot 'installer.iss')
    if ($LASTEXITCODE -ne 0) { throw "The installer was not built (ISCC ended with $LASTEXITCODE)." }
    Write-Hash (Join-Path $out "LumenGlass-$version-Setup.exe")
}
