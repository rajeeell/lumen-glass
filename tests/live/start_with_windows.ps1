# Copyright 2026 The Lumen Glass Authors
# SPDX-License-Identifier: Apache-2.0
#
# Live test: the "Start with Windows" menu command. Run by hand on a real
# desktop (not in CI). It writes the LumenGlass value in your Run key
# (HKCU\Software\Microsoft\Windows\CurrentVersion\Run) and puts back what was
# there before when it ends. Quit any running copy of Lumen Glass first.
#
# It starts lumen-glass.exe with a temporary settings folder and runs the
# menu command through WM_COMMAND, then checks that:
#
#   1. turning it on writes the right command, with --config-dir;
#   2. turning it on clears a "disabled" choice made in Task Manager;
#   3. turning it off removes the entry;
#   4. doing it again leaves nothing behind;
#   5. lumen-glass.exe exits with code 0 (in Debug builds: no leaks);
#   6. a normal copy takes over the entry of a copy in another folder, and
#      keeps a "disabled" choice made in Task Manager;
#   7. the entry of a portable copy (--config-dir) stays as it is.
#
# Steps 6 and 7 read your own settings.ini, without touching the shell.
#
# Usage: powershell -ExecutionPolicy Bypass -File tests\live\start_with_windows.ps1 -Dir build\Debug

param([Parameter(Mandatory = $true)][string]$Dir)
$Exe = (Resolve-Path (Join-Path $Dir 'lumen-glass.exe')).Path
$Cfg = Join-Path $env:TEMP 'LumenGlass-startup-test'
New-Item -ItemType Directory -Force $Cfg | Out-Null
$ErrorActionPreference = 'Stop'
Add-Type @'
using System; using System.Runtime.InteropServices;
public static class SW {
 [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindowW(string c, IntPtr n);
 [DllImport("user32.dll")] public static extern IntPtr SendMessageW(IntPtr h, uint m, IntPtr w, IntPtr l); }
'@
$run = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
$approved = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Explorer\StartupApproved\Run'
function Get-Val($key) { (Get-ItemProperty -Path $key -Name LumenGlass -ErrorAction SilentlyContinue).LumenGlass }
$fails = 0; function Check($ok, $what) { if (-not $ok) { $script:fails++; "  FAIL: $what" } }
$savedRun = Get-Val $run; $savedApproved = Get-Val $approved
if ($null -ne $savedRun) { "note: an existing entry will be restored afterwards: $savedRun" }
try {
  $p = Start-Process $Exe -ArgumentList '--config-dir', "`"$Cfg`"", '--no-explorer' -PassThru
  Start-Sleep 3
  $w = [SW]::FindWindowW('LumenGlass.Controller', [IntPtr]::Zero)
  if ($w -eq [IntPtr]::Zero) { throw 'controller window not found (is Lumen Glass already running?)' }
  Remove-ItemProperty -Path $run -Name LumenGlass -ErrorAction SilentlyContinue
  Remove-ItemProperty -Path $approved -Name LumenGlass -ErrorAction SilentlyContinue
  # WM_COMMAND (0x111) with kMenuStartWithWindows (5), as the tray menu runs it.
  $toggle = { [SW]::SendMessageW($w, 0x111, [IntPtr]5, [IntPtr]::Zero) | Out-Null }

  & $toggle
  $v = Get-Val $run; "[1] on: Run = $v"
  Check ($v -eq ('"' + $Exe + '" --config-dir "' + $Cfg + '"')) 'the Run entry is not the expected command'

  if (-not (Test-Path $approved)) { New-Item -Path $approved -Force | Out-Null }
  New-ItemProperty -Path $approved -Name LumenGlass -PropertyType Binary -Value ([byte[]](3,0,0,0,0,0,0,0,0,0,0,0)) -Force | Out-Null
  & $toggle
  "[2] disabled in Task Manager, then turned on: Run = $(Get-Val $run); Task Manager record present: $($null -ne (Get-Val $approved))"
  Check ($null -ne (Get-Val $run)) 'the Run entry is missing'
  Check ($null -eq (Get-Val $approved)) 'the Task Manager "disabled" record was not cleared'

  & $toggle
  "[3] off: Run entry present: $($null -ne (Get-Val $run))"
  Check ($null -eq (Get-Val $run)) 'the Run entry was not removed'

  & $toggle; & $toggle
  "[4] on and off again: Run entry present: $($null -ne (Get-Val $run))"
  Check ($null -eq (Get-Val $run)) 'the Run entry was left behind'

  [SW]::SendMessageW($w, 0x10, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
  $p.WaitForExit(10000) | Out-Null
  "[5] exit code $($p.ExitCode)"
  Check ($p.ExitCode -eq 0) 'the Debug controller did not exit cleanly (4 = leak)'

  $old = '"C:\Old version\lumen-glass.exe"'; $portable = $old + ' --config-dir "C:\Old version"'
  foreach ($case in @(@(6, $old, ('"' + $Exe + '"')), @(7, $portable, $portable))) {
    New-ItemProperty -Path $run -Name LumenGlass -Value $case[1] -Force | Out-Null
    New-ItemProperty -Path $approved -Name LumenGlass -PropertyType Binary -Value ([byte[]](3,0,0,0,0,0,0,0,0,0,0,0)) -Force | Out-Null
    $p = Start-Process $Exe -ArgumentList '--no-explorer' -PassThru
    Start-Sleep 3
    "[$($case[0])] Run was $($case[1]), is $(Get-Val $run)"
    Check ((Get-Val $run) -eq $case[2]) "the Run entry is not $($case[2])"
    $kept = Get-Val $approved
    Check ($null -ne $kept -and $kept[0] -eq 3) 'the Task Manager choice was not kept'
    [SW]::SendMessageW([SW]::FindWindowW('LumenGlass.Controller', [IntPtr]::Zero), 0x10, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
    $p.WaitForExit(10000) | Out-Null
    Check ($p.ExitCode -eq 0) 'the copy did not exit cleanly'
  }
} finally {
  Remove-ItemProperty -Path $run -Name LumenGlass -ErrorAction SilentlyContinue
  Remove-ItemProperty -Path $approved -Name LumenGlass -ErrorAction SilentlyContinue
  if ($null -ne $savedRun) { New-ItemProperty -Path $run -Name LumenGlass -Value $savedRun -Force | Out-Null }
  if ($null -ne $savedApproved) { New-ItemProperty -Path $approved -Name LumenGlass -PropertyType Binary -Value $savedApproved -Force | Out-Null }
}
if ($fails -eq 0) { 'PASSED' } else { "FAILED ($fails)" }
