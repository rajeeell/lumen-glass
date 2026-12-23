# Copyright 2026 The Lumen Glass Authors
# SPDX-License-Identifier: Apache-2.0
#
# Tests the installer for real: it installs, updates and uninstalls Lumen
# Glass for the current user, and ends Explorer on the way. Meant for a
# machine that is thrown away afterwards (CI). It refuses to run where Lumen
# Glass is already installed or has settings.
#
#   1. The portable copy runs, started from its folder.
#   2. Setup quits it and installs: files, Start menu shortcut, Settings > Apps
#      entry, startup entry. The new copy runs, as one ran before.
#   3. Turning Start with Windows off survives an update, and the update
#      replaces a changed file although the shell had the module loaded.
#   4. Opening the shortcut while it runs opens the settings window.
#   5. Uninstalling removes all of it, and keeps the settings.
#
# Refraction is off in the settings used, so DWM is left alone.
#
# Usage: pwsh tests/setup/setup_test.ps1 -Setup <setup.exe> -Portable <folder>

param(
    [Parameter(Mandatory = $true)][string]$Setup,
    [Parameter(Mandatory = $true)][string]$Portable
)
$ErrorActionPreference = 'Stop'
$Setup = (Resolve-Path $Setup).Path
$Portable = (Resolve-Path $Portable).Path
$app = Join-Path $env:LOCALAPPDATA 'Programs\LumenGlass'
$exe = Join-Path $app 'lumen-glass.exe'
$settings = Join-Path $env:APPDATA 'LumenGlass'
$shortcut = Join-Path $env:APPDATA 'Microsoft\Windows\Start Menu\Programs\Lumen Glass.lnk'
$runKey = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
$uninstallRoot = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall'
$version = [regex]::Match((Split-Path -Leaf $Setup), 'LumenGlass-(.+)-Setup').Groups[1].Value
$log = Join-Path ([IO.Path]::GetTempPath()) 'lumen-setup-test'

if ((Test-Path $app) -or (Test-Path $settings)) { throw 'Lumen Glass is already installed or has settings here: not touching it.' }

Add-Type @'
using System; using System.Runtime.InteropServices;
public static class SetupTest {
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern IntPtr FindWindowExW(IntPtr parent, IntPtr after, string cls, string title);
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr window, out uint pid);
    [DllImport("user32.dll")] static extern IntPtr SendMessageTimeoutW(IntPtr window, uint message, IntPtr w, IntPtr l, uint flags, uint timeout, out IntPtr result);
    // The longest the window took to answer, in ms, asked over and over for a while. Reloads the settings now and then, as a slider does.
    public static long SlowestAnswer(string cls, int forMs) {
        var all = System.Diagnostics.Stopwatch.StartNew(); long slowest = 0; int n = 0;
        while (all.ElapsedMilliseconds < forMs) {
            IntPtr window = FindWindowExW(IntPtr.Zero, IntPtr.Zero, cls, null), result; if (window == IntPtr.Zero) return long.MaxValue;
            var one = System.Diagnostics.Stopwatch.StartNew(); bool reload = ++n % 10 == 0;
            SendMessageTimeoutW(window, reload ? 0x111u : 0u, reload ? new IntPtr(2) : IntPtr.Zero, IntPtr.Zero, 0, 30000, out result);
            slowest = Math.Max(slowest, one.ElapsedMilliseconds); System.Threading.Thread.Sleep(50);
        }
        return slowest;
    }
    public static bool Exists(string cls) { return FindWindowExW(IntPtr.Zero, IntPtr.Zero, cls, null) != IntPtr.Zero; }
    // Processes that hold the module: each has its message-only window.
    public static int[] ModuleHosts() {
        var hosts = new System.Collections.Generic.List<int>(); IntPtr window = IntPtr.Zero;
        while ((window = FindWindowExW(new IntPtr(-3), window, "LumenGlass.ExplorerModule", null)) != IntPtr.Zero) { uint pid; GetWindowThreadProcessId(window, out pid); hosts.Add((int)pid); }
        return hosts.ToArray();
    }
}
'@

$script:failed = 0
function Check([string]$what, [bool]$ok) {
    Write-Host ("  {0}  {1}" -f $(if ($ok) { 'ok    ' } else { 'FAILED' }), $what)
    if (-not $ok) { $script:failed++ }
}
function Wait-Until([scriptblock]$condition, [int]$seconds = 20) {
    $watch = [Diagnostics.Stopwatch]::StartNew()
    while ($watch.Elapsed.TotalSeconds -lt $seconds) { if (& $condition) { return $true }; Start-Sleep -Milliseconds 200 }
    return [bool](& $condition)
}
function Invoke-Quiet([string]$file, [string]$name) {
    $process = Start-Process $file -ArgumentList '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', "/LOG=`"$log-$name.txt`"" -PassThru
    $null = $process.Handle
    if (-not $process.WaitForExit(120000)) { $process.Kill(); throw "$name did not finish within 2 minutes" }
    Check "$name ends with code 0 (was $($process.ExitCode))" ($process.ExitCode -eq 0)
}
function Get-Copies { @(Get-Process lumen-glass -ErrorAction SilentlyContinue | ForEach-Object Path) }
function Get-Entry { @(Get-ChildItem $uninstallRoot -ErrorAction SilentlyContinue | Where-Object { $_.GetValue('DisplayName') -eq 'Lumen Glass' }) }
function Get-Startup { (Get-ItemProperty $runKey -ErrorAction SilentlyContinue).LumenGlass }

try {
    New-Item -ItemType Directory -Force $settings | Out-Null
    Set-Content (Join-Path $settings 'settings.ini') "[Glass]`r`nRefraction=0`r`nBlur=9"

    Write-Host '1. The portable copy runs'
    Start-Process (Join-Path $Portable 'lumen-glass.exe')
    Check 'it started' (Wait-Until { [SetupTest]::Exists('LumenGlass.Controller') })
    $slowest = [SetupTest]::SlowestAnswer('LumenGlass.Controller', 8000)
    Check "it keeps answering while it loads the module (slowest answer: $slowest ms)" ($slowest -lt 1000)
    $shell = Wait-Until { [SetupTest]::ModuleHosts().Count -gt 0 } 30
    $explorer = [bool](Get-Process explorer -ErrorAction SilentlyContinue)
    Write-Host "  Explorer runs: $explorer; the module is loaded in: $([SetupTest]::ModuleHosts() -join ', ')"
    Check 'the shell has the module, if there is a shell' ($shell -or -not $explorer)

    Write-Host '2. Install'
    $before = [SetupTest]::ModuleHosts()
    Invoke-Quiet $Setup 'install'
    foreach ($file in 'lumen-glass.exe', 'lumen-explorer.dll', 'lumen-dwm-host.exe', 'lumen-dwm.dll', 'LICENSE.txt') {
        $target = Join-Path $app $file
        Check "$file is installed" ((Test-Path $target) -and (Get-FileHash $target).Hash -eq (Get-FileHash (Join-Path $Portable $file)).Hash)
    }
    Check 'the shell processes with the old module ended' (-not (Get-Process -Id $before -ErrorAction SilentlyContinue | Where-Object { $before -contains $_.Id }))
    Check 'the Start menu has it' (Test-Path $shortcut)
    $link = (New-Object -ComObject WScript.Shell).CreateShortcut($shortcut)
    Check "the shortcut opens the settings ($($link.TargetPath) $($link.Arguments))" ($link.TargetPath -eq $exe -and $link.Arguments -eq '--open-settings')
    $entry = @(Get-Entry)
    Check 'Settings > Apps lists it once, with its version' ($entry.Count -eq 1 -and $entry[0].GetValue('DisplayVersion') -eq $version)
    Check "it starts at sign-in ($(Get-Startup))" ((Get-Startup) -eq "`"$exe`"")
    Check 'the installed copy runs, and only that one' (Wait-Until { $copies = @(Get-Copies); $copies.Count -eq 1 -and $copies[0] -eq $exe })

    Write-Host '3. Update'
    if ($shell) { Check 'the shell has the module again' (Wait-Until { [SetupTest]::ModuleHosts().Count -gt 0 } 30) }
    Remove-ItemProperty $runKey LumenGlass
    # Stands for a file of an older version: a loaded one cannot be written, but it can be moved aside.
    $module = Join-Path $app 'lumen-explorer.dll'
    $locked = $false
    try { [IO.File]::Open($module, 'Open', 'ReadWrite', 'None').Close() } catch { $locked = $true }
    Write-Host "  the module's file is in use: $locked"
    Check 'the file is in use, if the shell has it' ($locked -or -not $shell)
    [IO.File]::AppendAllText((Join-Path $app 'LICENSE.txt'), 'old')
    Invoke-Quiet $Setup 'update'
    Check 'the files are replaced' ((Get-FileHash (Join-Path $app 'LICENSE.txt')).Hash -eq (Get-FileHash (Join-Path $Portable 'LICENSE.txt')).Hash -and (Get-FileHash $module).Hash -eq (Get-FileHash (Join-Path $Portable 'lumen-explorer.dll')).Hash)
    Check 'Start with Windows stays off' (-not (Get-Startup))
    Check 'Settings > Apps still lists it once' (@(Get-Entry).Count -eq 1)
    Check 'it runs again' (Wait-Until { $copies = @(Get-Copies); $copies.Count -eq 1 -and $copies[0] -eq $exe })
    if ($explorer) { Check 'the taskbar is back' (Wait-Until { [SetupTest]::Exists('Shell_TrayWnd') }) }

    Write-Host '4. The shortcut'
    Check 'no settings window yet' (-not [SetupTest]::Exists('LumenGlass.Settings'))
    Start-Process $shortcut
    Check 'the settings window opens' (Wait-Until { [SetupTest]::Exists('LumenGlass.Settings') })
    Check 'still one copy' (Wait-Until { @(Get-Copies).Count -eq 1 })

    Write-Host '5. Uninstall'
    Set-ItemProperty $runKey LumenGlass "`"$exe`""
    Invoke-Quiet (Join-Path $app 'unins000.exe') 'uninstall'
    # The uninstaller finishes from a copy of itself.
    Check 'the folder is gone' (Wait-Until { -not (Test-Path $app) })
    Check 'no copy runs' (@(Get-Copies).Count -eq 0)
    Check 'no shell process has the module' ([SetupTest]::ModuleHosts().Count -eq 0)
    Check 'the shortcut is gone' (-not (Test-Path $shortcut))
    Check 'Settings > Apps no longer lists it' (@(Get-Entry).Count -eq 0)
    Check 'the startup entry is gone' (-not (Get-Startup))
    Check 'the settings are kept' ((Get-Content (Join-Path $settings 'settings.ini') -Raw) -match 'Blur=9')
    if ($explorer) { Check 'the taskbar is back' (Wait-Until { [SetupTest]::Exists('Shell_TrayWnd') }) }
} finally {
    Get-Process lumen-glass -ErrorAction SilentlyContinue | Stop-Process -Force
    if ($script:failed) { Get-ChildItem "$log-*.txt" | ForEach-Object { Write-Host "--- $($_.Name)"; Get-Content $_ -Tail 60 } }
}
if ($script:failed) { Write-Host "FAILED: $($script:failed) check(s)"; exit 1 }
Write-Host 'PASSED'
