# Copyright 2026 The Lumen Glass Authors
# SPDX-License-Identifier: Apache-2.0
#
# Live test: the crash guard. Run by hand on a real desktop (not in CI). It
# ENDS EXPLORER four times, which closes open File Explorer windows. Quit any
# running copy of Lumen Glass first. It starts lumen-glass.exe with its own
# settings folder, then:
#
#   1. kills Explorer the way Task Manager does: not a crash, the glass must
#      come back;
#   2. ends Explorer with an access violation code: counted, the glass must
#      still come back;
#   3. ends it again with a XAML failure code: the guard must turn the glass
#      off and keep the module out of the new Explorer;
#   4. restarts Lumen Glass: the glass must stay off;
#   5. runs "Turn taskbar glass back on": the glass must come back;
#   6. quits Lumen Glass and requires exit code 0 and a restored taskbar.
#
# Ending a process with a crash's exit code (TerminateProcess) is how a crash
# looks to Lumen Glass, without crashing anything for real.
#
# Usage: powershell -ExecutionPolicy Bypass -File tests\live\crash_guard.ps1 -Dir build\Debug

param([Parameter(Mandatory = $true)][string]$Dir)
$ErrorActionPreference = 'Stop'

Add-Type @'
using System; using System.Runtime.InteropServices;
public static class LumenGuard {
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindowW(string c, IntPtr n);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindowExW(IntPtr p, IntPtr a, string c, IntPtr n);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern uint RegisterWindowMessageW(string s);
  [DllImport("user32.dll")] public static extern IntPtr SendMessageTimeoutW(IntPtr h, uint m, IntPtr w, IntPtr l, uint f, uint t, out IntPtr r);
  [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("kernel32.dll")] public static extern IntPtr OpenProcess(uint access, bool inherit, uint pid);
  [DllImport("kernel32.dll")] public static extern bool TerminateProcess(IntPtr h, uint code);
  [DllImport("kernel32.dll")] public static extern bool CloseHandle(IntPtr h);
}
'@

$exe = Join-Path (Resolve-Path $Dir) 'lumen-glass.exe'
if (-not (Test-Path $exe) -or -not (Test-Path (Join-Path $Dir 'lumen-explorer.dll'))) {
    throw "lumen-glass.exe and lumen-explorer.dll must be in $Dir"
}
$config = Join-Path ([IO.Path]::GetTempPath()) ("LumenGlass-guard-test-" + [Guid]::NewGuid())
$safety = Join-Path $config 'safety.ini'
$instance = 'guard-test'
$kReplyOk = 0x4C470000
$appliedMessage = [LumenGuard]::RegisterWindowMessageW('LumenGlass.Explorer.Applied')
$failures = 0

function Check([bool]$ok, [string]$what) {
    if (-not $ok) { $script:failures++; Write-Output "  FAIL: $what" }
}

function Get-TrayPid {
    $tray = [LumenGuard]::FindWindowW('Shell_TrayWnd', [IntPtr]::Zero)
    if ($tray -eq [IntPtr]::Zero) { return 0 }
    $p = [uint32]0
    [LumenGuard]::GetWindowThreadProcessId($tray, [ref]$p) | Out-Null
    $p
}

# Taskbars with glass in the taskbar's Explorer, or -1 if the module is not loaded there.
function Get-Applied {
    $explorerPid = Get-TrayPid
    $w = [IntPtr]::Zero
    while (($w = [LumenGuard]::FindWindowExW([IntPtr](-3), $w, 'LumenGlass.ExplorerModule', [IntPtr]::Zero)) -ne [IntPtr]::Zero) {
        $p = [uint32]0
        [LumenGuard]::GetWindowThreadProcessId($w, [ref]$p) | Out-Null
        if ($p -ne $explorerPid) { continue }
        $reply = [IntPtr]::Zero
        if ([LumenGuard]::SendMessageTimeoutW($w, $appliedMessage, [IntPtr]::Zero, [IntPtr]::Zero, 2, 3000, [ref]$reply) -eq [IntPtr]::Zero) { return -1 }
        return $reply.ToInt64() - $kReplyOk
    }
    -1
}

function Wait-For([scriptblock]$condition, [int]$seconds) {
    $sw = [Diagnostics.Stopwatch]::StartNew()
    while ($sw.Elapsed.TotalSeconds -lt $seconds) {
        if (& $condition) { return [math]::Round($sw.Elapsed.TotalSeconds, 1) }
        Start-Sleep -Milliseconds 250
    }
    -1
}

# Ends the taskbar's Explorer with the given exit code (hex, as text: PowerShell
# reads 0xC0000005 as a negative int) and waits for the new one.
function Stop-Explorer([string]$hexCode) {
    $code = [Convert]::ToUInt32($hexCode, 16)
    $old = Get-TrayPid
    $h = [LumenGuard]::OpenProcess(0x0001, $false, $old) # PROCESS_TERMINATE
    if ($h -eq [IntPtr]::Zero) { throw 'cannot open Explorer' }
    [LumenGuard]::TerminateProcess($h, $code) | Out-Null
    [LumenGuard]::CloseHandle($h) | Out-Null
    $back = Wait-For { $p = Get-TrayPid; $p -ne 0 -and $p -ne $old } 10
    if ($back -lt 0) {
        Start-Process explorer.exe # Windows normally restarts the shell by itself
        $back = Wait-For { $p = Get-TrayPid; $p -ne 0 -and $p -ne $old } 50
    }
    Check ($back -ge 0) 'Explorer did not come back'
}

# The taskbar's guard: the [Explorer] section of safety.ini ([Start] is Start's).
function Get-Guard {
    $g = @{ Crashes = '0'; Off = '0' }
    if (Test-Path $safety) {
        $section = ''
        foreach ($line in Get-Content $safety) {
            if ($line -match '^\[(.+)\]$') { $section = $Matches[1] }
            elseif ($section -eq 'Explorer' -and $line -match '^(\w+)=(.*)$') { $g[$Matches[1]] = $Matches[2] }
        }
    }
    $g
}

function Start-Controller {
    $script:controller = Start-Process $exe -ArgumentList '--config-dir', "`"$config`"", '--instance', $instance -PassThru
}

function Send-Command([int]$command) {
    $w = [LumenGuard]::FindWindowW('LumenGlass.Controller', [IntPtr]::Zero)
    [LumenGuard]::PostMessageW($w, 0x0111, [IntPtr]$command, [IntPtr]::Zero) | Out-Null # WM_COMMAND
}

$controller = $null
try {
    if ([LumenGuard]::FindWindowW('LumenGlass.Controller', [IntPtr]::Zero) -ne [IntPtr]::Zero) {
        throw 'Quit Lumen Glass before running this test.'
    }
    Start-Controller
    Check ((Wait-For { (Get-Applied) -ge 1 } 20) -ge 0) 'the taskbar did not get glass'

    Write-Output '[1] Explorer killed (not a crash)'
    Stop-Explorer FFFFFFFF
    $t = Wait-For { (Get-Applied) -ge 1 } 45
    Write-Output "  glass back after $t s; crashes counted: $((Get-Guard).Crashes)"
    Check ($t -ge 0) 'the glass did not come back'
    Check ((Get-Guard).Crashes -eq '0') 'a kill was counted as a crash'

    Write-Output '[2] Explorer crashed (access violation)'
    Stop-Explorer C0000005
    $t = Wait-For { (Get-Applied) -ge 1 } 45
    $g = Get-Guard
    Write-Output "  glass back after $t s; crashes counted: $($g.Crashes), off: $($g.Off)"
    Check ($t -ge 0) 'the glass did not come back after one crash'
    Check ($g.Crashes -eq '1' -and $g.Off -eq '0') 'the first crash was not counted as one'

    Write-Output '[3] Explorer crashed again (XAML failure)'
    Stop-Explorer C000027B
    Start-Sleep 20 # long enough for the module to have been loaded, had it been
    $g = Get-Guard
    Write-Output "  module in the new Explorer: $((Get-Applied) -ge 0); crashes counted: $($g.Crashes), off: $($g.Off)"
    Check ((Get-Applied) -eq -1) 'the module was loaded into Explorer after two crashes'
    Check ($g.Off -eq '1') 'the guard did not turn the glass off'

    Write-Output '[4] restart Lumen Glass'
    Send-Command 4 # kMenuQuit
    Check ($controller.WaitForExit(10000) -and $controller.ExitCode -eq 0) 'Lumen Glass did not exit with code 0'
    Start-Controller
    Start-Sleep 10
    Check ((Get-Applied) -eq -1) 'the glass came back after restarting Lumen Glass'
    Write-Output "  still off: $((Get-Applied) -eq -1)"

    Write-Output '[5] Turn taskbar glass back on'
    Send-Command 6 # kMenuRetryTaskbar
    $t = Wait-For { (Get-Applied) -ge 1 } 20
    $g = Get-Guard
    Write-Output "  glass back after $t s; crashes counted: $($g.Crashes), off: $($g.Off)"
    Check ($t -ge 0) 'the glass did not come back'
    Check ($g.Off -eq '0' -and $g.Crashes -eq '0') 'the guard was not reset'

    Write-Output '[6] quit Lumen Glass'
    Send-Command 4
    $exited = $controller.WaitForExit(10000)
    Check ($exited -and $controller.ExitCode -eq 0) 'Lumen Glass did not exit with code 0 (4 means a Debug build leaked)'
    Write-Output "  exit code $(if ($exited) { $controller.ExitCode } else { 'none' })"
    Check ((Wait-For { (Get-Applied) -eq 0 } 5) -ge 0) 'the taskbar was not restored'
} finally {
    if ($controller -and -not $controller.HasExited) { Stop-Process -Id $controller.Id -Force }
    if (Test-Path $config) { [IO.Directory]::Delete($config, $true) }
}

Write-Output ''
if ($failures -eq 0) { Write-Output 'PASSED (0 failures)'; exit 0 }
Write-Output "FAILED ($failures failure$(if ($failures -ne 1) { 's' }))"
exit 1
