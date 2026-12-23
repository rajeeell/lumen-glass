# Copyright 2026 The Lumen Glass Authors
# SPDX-License-Identifier: Apache-2.0
#
# Live test: does Lumen Glass come back after Explorer restarts?
# Run by hand on a real desktop (not in CI). It RESTARTS EXPLORER several
# times, which closes open File Explorer windows.
#
#   1. restarts Explorer with Lumen Glass not running, and checks the fresh
#      Explorer has no module;
#   2. starts lumen-glass.exe and measures what loading the module costs
#      Explorer;
#   3. restarts Explorer while Lumen Glass runs, and checks the module is
#      loaded into the new Explorer and the taskbar is see-through again;
#   4. quits Lumen Glass and checks it exits with code 0 and the taskbar is
#      restored.
#
# The module reports how many taskbars it has made see-through; that is the
# main check. When the screen can be read (the PC is not locked), a taskbar
# pixel is checked too.
#
# Usage: powershell -ExecutionPolicy Bypass -File tests\live\explorer_restart.ps1 -Dir build\Release [-Restarts 3]

param(
    [Parameter(Mandatory = $true)][string]$Dir,
    [int]$Restarts = 3
)
$ErrorActionPreference = 'Stop'

Add-Type @'
using System; using System.Runtime.InteropServices;
public static class LumenLive {
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindowW(string c, IntPtr n);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindowExW(IntPtr p, IntPtr a, string c, IntPtr n);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern IntPtr GetDC(IntPtr h);
  [DllImport("user32.dll")] public static extern int ReleaseDC(IntPtr h, IntPtr dc);
  [DllImport("gdi32.dll")] public static extern uint GetPixel(IntPtr dc, int x, int y);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern uint RegisterWindowMessageW(string s);
  [DllImport("user32.dll")] public static extern IntPtr SendMessageTimeoutW(IntPtr h, uint m, IntPtr w, IntPtr l, uint f, uint t, out IntPtr r);
  [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
}
'@
[LumenLive]::SetProcessDPIAware() | Out-Null

$exe = Join-Path (Resolve-Path $Dir) 'lumen-glass.exe'
if (-not (Test-Path $exe) -or -not (Test-Path (Join-Path $Dir 'lumen-explorer.dll'))) {
    throw "lumen-glass.exe and lumen-explorer.dll must be in $Dir"
}
$config = Join-Path ([IO.Path]::GetTempPath()) ("LumenGlass-restart-test-" + [Guid]::NewGuid())
$instance = 'restart-test'

$HWND_MESSAGE = [IntPtr](-3)
$kReplyOk = 0x4C470000
$statusMessage = [LumenLive]::RegisterWindowMessageW('LumenGlass.Explorer.Status')
$appliedMessage = [LumenLive]::RegisterWindowMessageW('LumenGlass.Explorer.Applied')
$failures = 0

function Check([bool]$ok, [string]$what) {
    if (-not $ok) { $script:failures++; Write-Output "  FAIL: $what" }
}

function Get-Tray { [LumenLive]::FindWindowW('Shell_TrayWnd', [IntPtr]::Zero) }

function Get-TrayPid {
    $tray = Get-Tray
    if ($tray -eq [IntPtr]::Zero) { return 0 }
    $p = [uint32]0
    [LumenLive]::GetWindowThreadProcessId($tray, [ref]$p) | Out-Null
    $p
}

# Colour of a taskbar pixel as hex, or $null if the screen cannot be read
# (the PC is locked or the display is off). While the PC is locked the lock
# screen covers the taskbar, and LogonUI runs.
function Get-TaskbarPixel {
    if (Get-Process LogonUI -ErrorAction SilentlyContinue) { return $null }
    $r = New-Object LumenLive+RECT
    if (-not [LumenLive]::GetWindowRect((Get-Tray), [ref]$r)) { return $null }
    $dc = [LumenLive]::GetDC([IntPtr]::Zero)
    $c = [LumenLive]::GetPixel($dc, [int]($r.L + ($r.R - $r.L) * 3 / 4), [int](($r.T + $r.B) / 2))
    [LumenLive]::ReleaseDC([IntPtr]::Zero, $dc) | Out-Null
    if ($c -eq [uint32]::MaxValue) { return $null }
    '{0:X6}' -f $c
}

function Get-ModuleWindow([uint32]$explorerPid) {
    $w = [IntPtr]::Zero
    while (($w = [LumenLive]::FindWindowExW($HWND_MESSAGE, $w, 'LumenGlass.ExplorerModule', [IntPtr]::Zero)) -ne [IntPtr]::Zero) {
        $p = [uint32]0
        [LumenLive]::GetWindowThreadProcessId($w, [ref]$p) | Out-Null
        if ($p -eq $explorerPid) { return $w }
    }
    [IntPtr]::Zero
}

# Sends a counting message to the module in the taskbar's Explorer; -1 if
# there is no module or it does not answer.
function Get-ModuleCount([uint32]$message) {
    $w = Get-ModuleWindow (Get-TrayPid)
    if ($w -eq [IntPtr]::Zero) { return -1 }
    $reply = [IntPtr]::Zero
    if ([LumenLive]::SendMessageTimeoutW($w, $message, [IntPtr]::Zero, [IntPtr]::Zero, 2, 3000, [ref]$reply) -eq [IntPtr]::Zero) { return -1 }
    $value = $reply.ToInt64() - $kReplyOk
    if ($value -lt 0) { return -1 }
    $value
}

function Get-Tracked { Get-ModuleCount $statusMessage }
function Get-Applied { Get-ModuleCount $appliedMessage }

function Get-ExplorerUsage {
    $p = Get-Process -Id (Get-TrayPid)
    $p.Refresh()
    [pscustomobject]@{ PrivateMB = $p.PrivateMemorySize64 / 1MB; Handles = $p.HandleCount }
}

# Waits up to $seconds for $condition; returns the seconds it took, or -1.
function Wait-For([scriptblock]$condition, [int]$seconds) {
    $sw = [Diagnostics.Stopwatch]::StartNew()
    while ($sw.Elapsed.TotalSeconds -lt $seconds) {
        if (& $condition) { return [math]::Round($sw.Elapsed.TotalSeconds, 1) }
        Start-Sleep -Milliseconds 250
    }
    -1
}

function Restart-Explorer {
    $old = Get-TrayPid
    Stop-Process -Id $old -Force
    $restarted = Wait-For { $p = Get-TrayPid; $p -ne 0 -and $p -ne $old } 10
    if ($restarted -lt 0) {
        # Windows normally restarts the shell by itself; start it if not.
        Start-Process explorer.exe
        $restarted = Wait-For { $p = Get-TrayPid; $p -ne 0 -and $p -ne $old } 50
    }
    Check ($restarted -ge 0) 'Explorer did not come back'
    Write-Output "  Explorer $old -> $(Get-TrayPid)"
}

$controller = $null
try {
    if ([LumenLive]::FindWindowW('LumenGlass.Controller', [IntPtr]::Zero) -ne [IntPtr]::Zero) {
        throw 'Quit Lumen Glass before running this test.'
    }

    Write-Output '[1] restart Explorer with Lumen Glass not running'
    Restart-Explorer
    Start-Sleep 20 # let the new Explorer finish starting
    Check ((Get-Tracked) -eq -1) 'a fresh Explorer already has the module'
    $before = Get-ExplorerUsage
    $basePixel = Get-TaskbarPixel
    if ($null -eq $basePixel) { Write-Output '  note: the screen cannot be read (PC locked?); checking through the module only' }

    Write-Output '[2] start Lumen Glass'
    $controller = Start-Process $exe -ArgumentList '--config-dir', "`"$config`"", '--instance', $instance -PassThru
    $t = Wait-For { $n = Get-Tracked; $n -ge 1 -and (Get-Applied) -eq $n } 20
    Check ($t -ge 0) 'the taskbar was not made see-through'
    Start-Sleep 5
    $after = Get-ExplorerUsage
    Write-Output ('  see-through after {0} s; tracking {1}; loading the module cost Explorer {2:N1} MB and {3} handles' -f `
        $t, (Get-Tracked), ($after.PrivateMB - $before.PrivateMB), ($after.Handles - $before.Handles))
    Check (($after.PrivateMB - $before.PrivateMB) -le 16) 'loading the module cost Explorer more than 16 MB'
    $onPixel = Get-TaskbarPixel
    if ($null -ne $basePixel -and $null -ne $onPixel) {
        Write-Output "  taskbar pixel $basePixel -> $onPixel"
        if ($onPixel -eq $basePixel) { Write-Output '  note: no visible change at the sampled pixel (wallpaper may match)' }
    }

    Write-Output "[3] restart Explorer $Restarts times while Lumen Glass runs"
    $controller.Refresh()
    $controllerStart = [pscustomobject]@{ PrivateMB = $controller.PrivateMemorySize64 / 1MB; Handles = $controller.HandleCount }
    for ($i = 1; $i -le $Restarts; $i++) {
        Restart-Explorer
        $t = Wait-For { $n = Get-Tracked; $n -ge 1 -and (Get-Applied) -eq $n } 45
        $controller.Refresh()
        Write-Output ('  round {0}: see-through again after {1} s; Lumen Glass {2:N2} MB, {3} handles' -f `
            $i, $t, ($controller.PrivateMemorySize64 / 1MB), $controller.HandleCount)
        Check ($t -ge 0) "round ${i}: the taskbar was not made see-through in the new Explorer"
        Check (-not $controller.HasExited) "round ${i}: Lumen Glass exited"
        if ($controller.HasExited) { break }
    }
    if (-not $controller.HasExited) {
        Check (($controller.PrivateMemorySize64 / 1MB) - $controllerStart.PrivateMB -le 1) 'Lumen Glass grew by more than 1 MB'
        # It loads the module on a thread of its own, whose handles go shortly after; a leak stays.
        $settled = Wait-For { $controller.Refresh(); $controller.HandleCount -le $controllerStart.Handles + 5 } 30
        Write-Output "  at rest: $($controller.HandleCount) handles, $($controllerStart.Handles) before"
        Check ($settled -ge 0) "Lumen Glass's handle count grew"
    }

    Write-Output '[4] quit Lumen Glass'
    $window = [LumenLive]::FindWindowW('LumenGlass.Controller', [IntPtr]::Zero)
    [LumenLive]::PostMessageW($window, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null # WM_CLOSE
    $exited = $controller.WaitForExit(10000)
    Check $exited 'Lumen Glass did not exit'
    if ($exited) {
        Write-Output "  exit code $($controller.ExitCode)"
        Check ($controller.ExitCode -eq 0) 'Lumen Glass did not exit with code 0 (4 means a Debug build leaked)'
    }
    Check ((Wait-For { (Get-Applied) -eq 0 } 5) -ge 0) 'the taskbar was not restored'
} finally {
    if ($controller -and -not $controller.HasExited) { Stop-Process -Id $controller.Id -Force }
    if (Test-Path $config) { [IO.Directory]::Delete($config, $true) }
}

Write-Output ''
if ($failures -eq 0) { Write-Output 'PASSED (0 failures)'; exit 0 }
Write-Output "FAILED ($failures failure$(if ($failures -ne 1) { 's' }))"
exit 1
