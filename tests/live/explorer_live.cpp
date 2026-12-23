// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// Live test for the module, run by hand on a real desktop (not in CI): it
// changes the real taskbar, Start menu or flyouts. It loads lumen-explorer.dll
// into the surface's process (Explorer, or the host of Start, quick settings
// or notifications) if needed, then:
//
//   1. checks the module answers and tracks the right elements: one per
//      taskbar, not the thumbnail popup's; one or two Start or quick settings
//      panels; the notification panels;
//   2. turns the glass on and off, checking (taskbar only, as the other
//      surfaces are closed) that a pixel of the taskbar changes and comes
//      back exactly;
//   3. repeats that many times and fails if the host's private memory,
//      handles, GDI or USER objects grow;
//   4. leaves the surface as Windows draws it.
//
// Usage: lumen_explorer_live [--cycles N] [--surface taskbar|start|quick-settings|notifications|emoji-panel]
// lumen-explorer.dll must be next to this program.

#include <windows.h>
#include <psapi.h>
#include <wtsapi32.h>

#include <cstdio>
#include <cwchar>
#include <string>

#include "controller/explorer_link.h"
#include "win/unique_handle.h"

using namespace lumen;

namespace {

int g_failures = 0;

void Check(bool ok, const char* what) {
    if (ok) return;
    ++g_failures;
    std::printf("FAIL: %s\n", what);
}

struct Sample {
    unsigned long long privateBytes = 0;
    DWORD handles = 0, gdi = 0, user = 0;
};

Sample Measure(HANDLE process) {
    Sample s;
    PROCESS_MEMORY_COUNTERS_EX memory{};
    memory.cb = sizeof(memory);
    if (GetProcessMemoryInfo(process, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof(memory))) {
        s.privateBytes = memory.PrivateUsage;
    }
    GetProcessHandleCount(process, &s.handles);
    s.gdi = GetGuiResources(process, GR_GDIOBJECTS);
    s.user = GetGuiResources(process, GR_USEROBJECTS);
    return s;
}

void Print(const char* label, const Sample& s) {
    std::printf("  %-8s host private %9.1f KB  handles %5lu  GDI %4lu  USER %4lu\n", label,
                s.privateBytes / 1024.0, s.handles, s.gdi, s.user);
}

// Colour of one pixel in the middle of the taskbar, away from icons.
COLORREF TaskbarPixel(HWND tray) {
    RECT r{};
    GetWindowRect(tray, &r);
    HDC screen = GetDC(nullptr);
    const COLORREF c = GetPixel(screen, r.left + (r.right - r.left) * 3 / 4, (r.top + r.bottom) / 2);
    ReleaseDC(nullptr, screen);
    return c;
}

// Waits until the module reports `expected` see-through backgrounds (the
// change is made on Explorer's UI thread after Apply returns), then gives
// DWM a moment to put it on screen. Returns false on timeout.
bool Settle(ExplorerLink& link, int expected) {
    for (int i = 0; i < 100; ++i) {
        if (link.AppliedTargets() == expected) {
            Sleep(150);
            return true;
        }
        Sleep(20);
    }
    return false;
}

// Whether the session is locked. Then the lock screen covers the taskbar,
// and GetPixel may read the lock screen's picture instead.
bool SessionLocked() {
    WTSINFOEXW* info = nullptr;
    DWORD bytes = 0;
    if (!WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE, WTS_CURRENT_SESSION, WTSSessionInfoEx,
                                     reinterpret_cast<LPWSTR*>(&info), &bytes)) {
        return false;
    }
    const bool locked = info->Level == 1 && info->Data.WTSInfoExLevel1.SessionFlags == WTS_SESSIONSTATE_LOCK;
    WTSFreeMemory(info);
    return locked;
}

// GetPixel fails while the display is off, and shows the lock screen while
// the PC is locked: then the test cannot see the taskbar and must not pass.
bool Readable(COLORREF c) { return c != CLR_INVALID && !SessionLocked(); }

// Time of the last keyboard or mouse input. Explorer does a lot of its own
// work while someone uses the PC (opening windows, menus, taskbar buttons),
// which swamps what the module costs.
DWORD LastInput() {
    LASTINPUTINFO info{};
    info.cbSize = sizeof(info);
    return GetLastInputInfo(&info) ? info.dwTime : 0;
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    // Unbuffered, so what was printed survives a crash when output goes to a file.
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    SetProcessDPIAware();
    int cycles = 1000;
    Surface surface = Surface::Taskbar;
    bool usage = false;
    for (int i = 1; i < argc; ++i) {
        if (std::wcscmp(argv[i], L"--cycles") == 0 && i + 1 < argc) {
            cycles = _wtoi(argv[++i]);
        } else if (std::wcscmp(argv[i], L"--surface") == 0 && i + 1 < argc) {
            ++i;
            bool known = false;
            for (const Surface s : kAllSurfaces) {
                if (std::wcscmp(argv[i], SurfaceName(s)) == 0) {
                    surface = s;
                    known = true;
                }
            }
            usage = usage || !known;
        } else {
            usage = true;
        }
    }
    if (usage || cycles <= 0) {
        std::printf("Usage: lumen_explorer_live [--cycles N] [--surface taskbar|start|quick-settings|notifications|emoji-panel]\n");
        return 2;
    }
    const bool taskbar = surface == Surface::Taskbar;
    std::printf("surface: %ls\n", SurfaceName(surface));

    ExplorerLink link(PathNextToExecutable(L"lumen-explorer.dll"), surface);
    HWND tray = FindWindowW(L"Shell_TrayWnd", nullptr);
    const DWORD pid = link.HostProcessId();
    UniqueHandle host(pid ? OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, pid) : nullptr);
    if (!host || (taskbar && !tray)) {
        std::printf("The %ls is not running.\n", SurfaceName(surface));
        return 1;
    }

    std::printf("[1] connect\n");
    const COLORREF before = taskbar ? TaskbarPixel(tray) : 0;
    const ExplorerLink::Result connected = link.Apply(false);
    if (connected != ExplorerLink::Result::Ok) {
        std::printf("FAIL: could not reach the module: %ls\n", ExplorerLink::Describe(connected));
        return 1;
    }
    const int tracked = link.TrackedTargets();
    std::printf("  tracking %d background(s)\n", tracked);
    Check(tracked >= 1, "the module found no background");
    if (taskbar) {
        // One per monitor with a taskbar; the thumbnail popup has a
        // background of the same name, which must not be counted.
        const int monitors = GetSystemMetrics(SM_CMONITORS);
        Check(tracked <= monitors, "the module tracks more backgrounds than there are monitors (popup included?)");
    } else if (surface == Surface::Start) {
        // The menu, its side panel and, once a folder was opened, the folder's.
        Check(tracked <= 3, "the module tracks more than Start's three panels");
    } else if (surface == Surface::QuickSettings) {
        // The toggles and the media card.
        Check(tracked <= 2, "the module tracks more than the surface's two panels");
    } else {
        // The notification list, the calendar, and the few pop-up
        // notifications Windows keeps ready.
        Check(tracked <= 8, "the module tracks more notification panels than Windows keeps");
    }

    std::printf("[2] glass on and off\n");
    Check(link.Apply(true) == ExplorerLink::Result::Ok, "turning the glass on failed");
    Check(Settle(link, tracked), "the module did not report glass on every background");
    const COLORREF on = taskbar ? TaskbarPixel(tray) : 0;
    link.Restore();
    Check(Settle(link, 0), "the module did not report every background restored");
    const COLORREF off = taskbar ? TaskbarPixel(tray) : 0;
    if (!taskbar) {
        std::printf("  (%ls is closed: no pixel check; see docs/TESTING.md for checking it by eye)\n",
                    SurfaceName(surface));
    } else if (!Readable(before) || !Readable(on) || !Readable(off)) {
        Check(false, "cannot read the screen (is the PC locked or the display off?)");
    } else {
        std::printf("  pixel before %06lX, see-through %06lX, restored %06lX\n", before, on, off);
        Check(off == before, "the taskbar did not come back exactly as it was");
        if (on == before) std::printf("  note: no visible change at the sampled pixel (wallpaper may match)\n");
    }

    std::printf("[3] %d cycles\n", cycles);
    // Each cycle turns the glass on with one look, switches to another while
    // it is on (which rebuilds the glass), and turns it off.
    GlassLook looks[2];
    looks[1].blur = 20.0f;
    looks[1].tint = 0.5f;
    auto cycle = [&](int i) {
        if (link.Apply(true, &looks[i % 2]) != ExplorerLink::Result::Ok) return false;
        return link.Apply(true, &looks[(i + 1) % 2]) == ExplorerLink::Result::Ok;
    };
    // Warm up, then measure: caches inside Explorer settle first.
    for (int i = 0; i < 50; ++i) {
        cycle(i);
        link.Restore();
    }
    Check(Settle(link, 0), "the module did not settle after the warm-up");
    const DWORD inputBefore = LastInput();
    const Sample start = Measure(host.Get());
    for (int i = 0; i < cycles; ++i) {
        if (!cycle(i)) {
            Check(false, "the module stopped answering");
            break;
        }
        if (i % 100 == 0 && !Settle(link, tracked)) {
            // Every 100 cycles, wait until the change really happened.
            Check(false, "a glass request was not carried out");
            break;
        }
        link.Restore();
    }
    Sleep(1000);
    const Sample end = Measure(host.Get());
    const bool touched = LastInput() != inputBefore;
    Print("start", start);
    Print("end", end);
    const double growthKb = (static_cast<double>(end.privateBytes) - static_cast<double>(start.privateBytes)) / 1024.0;
    std::printf("  host private growth %.1f KB over %d cycles\n", growthKb, cycles);
    bool inconclusive = false;
    if (touched) {
        // Not a pass: nothing was shown about the module's memory.
        inconclusive = true;
        std::printf("  the keyboard or mouse was used during the cycles, so these counts include the shell's\n"
                    "  own work; growth not checked. Run again without touching the PC.\n");
    } else {
        // The shell is busy, with its own caches, so allow some noise.
        Check(growthKb <= 1024.0, "the host's private memory grew by more than 1 MB");
        Check(end.handles <= start.handles + 10, "the host's handle count grew");
        Check(end.gdi <= start.gdi + 5, "the host's GDI object count grew");
        Check(end.user <= start.user + 5, "the host's USER object count grew");
    }
    Check(link.TrackedTargets() == tracked, "the number of tracked backgrounds changed");

    std::printf("[4] restore\n");
    link.Restore();
    Check(Settle(link, 0), "the module did not report every background restored");
    const COLORREF last = taskbar ? TaskbarPixel(tray) : 0;
    Check(!taskbar || !Readable(last) || last == before, "the taskbar was not restored at the end");

    if (g_failures == 0 && inconclusive) {
        std::printf("\nINCONCLUSIVE (no failures, but memory and objects were not checked)\n");
        return 3;
    }
    std::printf("\n%s (%d failure%s)\n", g_failures == 0 ? "PASSED" : "FAILED", g_failures,
                g_failures == 1 ? "" : "s");
    return g_failures == 0 ? 0 : 1;
}
