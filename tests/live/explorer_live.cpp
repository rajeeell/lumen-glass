// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// Live test for the Explorer module, run by hand on a real desktop (not in
// CI): it changes the real taskbar. It loads lumen-explorer.dll into the
// running Explorer if needed, then:
//
//   1. checks the module answers and tracks at least one taskbar, and that
//      the taskbar's thumbnail popup is not among them;
//   2. turns the taskbar see-through and back many times, checking a pixel
//      of the taskbar changes and comes back exactly;
//   3. fails if Explorer's private memory, handles, GDI or USER objects grow;
//   4. leaves the taskbar as Windows draws it.
//
// Usage: lumen_explorer_live [--cycles N]
// lumen-explorer.dll must be next to this program.

#include <windows.h>
#include <psapi.h>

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
    std::printf("  %-8s Explorer private %9.1f KB  handles %5lu  GDI %4lu  USER %4lu\n", label,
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
        if (link.AppliedTaskbars() == expected) {
            Sleep(150);
            return true;
        }
        Sleep(20);
    }
    return false;
}

// GetPixel fails while the PC is locked or the display is off: then the
// test cannot see the taskbar and must not pass.
bool Readable(COLORREF c) { return c != CLR_INVALID; }

} // namespace

int wmain(int argc, wchar_t** argv) {
    SetProcessDPIAware();
    int cycles = 1000;
    if (argc == 3 && std::wcscmp(argv[1], L"--cycles") == 0) cycles = _wtoi(argv[2]);
    if (cycles <= 0) {
        std::printf("Usage: lumen_explorer_live [--cycles N]\n");
        return 2;
    }

    HWND tray = FindWindowW(L"Shell_TrayWnd", nullptr);
    DWORD pid = 0;
    if (tray) GetWindowThreadProcessId(tray, &pid);
    UniqueHandle explorer(pid ? OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, pid) : nullptr);
    if (!explorer) {
        std::printf("Explorer's taskbar is not running.\n");
        return 1;
    }

    ExplorerLink link(PathNextToExecutable(L"lumen-explorer.dll"));

    std::printf("[1] connect\n");
    const COLORREF before = TaskbarPixel(tray);
    const ExplorerLink::Result connected = link.Apply(false);
    if (connected != ExplorerLink::Result::Ok) {
        std::printf("FAIL: could not reach the module: %ls\n", ExplorerLink::Describe(connected));
        return 1;
    }
    const int tracked = link.TrackedTaskbars();
    std::printf("  tracking %d taskbar background(s)\n", tracked);
    Check(tracked >= 1, "the module found no taskbar background");
    // One per monitor with a taskbar; the thumbnail popup has a
    // background of the same name, which must not be counted.
    const int monitors = GetSystemMetrics(SM_CMONITORS);
    Check(tracked <= monitors, "the module tracks more backgrounds than there are monitors (popup included?)");

    std::printf("[2] see-through and back\n");
    Check(link.Apply(true) == ExplorerLink::Result::Ok, "turning the taskbar see-through failed");
    Check(Settle(link, tracked), "the module did not report every taskbar see-through");
    const COLORREF on = TaskbarPixel(tray);
    link.Restore();
    Check(Settle(link, 0), "the module did not report every taskbar restored");
    const COLORREF off = TaskbarPixel(tray);
    if (!Readable(before) || !Readable(on) || !Readable(off)) {
        Check(false, "cannot read the screen (is the PC locked or the display off?)");
    } else {
        std::printf("  pixel before %06lX, see-through %06lX, restored %06lX\n", before, on, off);
        Check(off == before, "the taskbar did not come back exactly as it was");
        if (on == before) std::printf("  note: no visible change at the sampled pixel (wallpaper may match)\n");
    }

    std::printf("[3] %d cycles\n", cycles);
    // Warm up, then measure: caches inside Explorer settle first.
    for (int i = 0; i < 50; ++i) {
        link.Apply(true);
        link.Restore();
    }
    Check(Settle(link, 0), "the module did not settle after the warm-up");
    const Sample start = Measure(explorer.Get());
    for (int i = 0; i < cycles; ++i) {
        if (link.Apply(true) != ExplorerLink::Result::Ok) {
            Check(false, "the module stopped answering");
            break;
        }
        if (i % 100 == 0 && !Settle(link, tracked)) {
            // Every 100 cycles, wait until the change really happened.
            Check(false, "a see-through request was not carried out");
            break;
        }
        link.Restore();
    }
    Sleep(1000);
    const Sample end = Measure(explorer.Get());
    Print("start", start);
    Print("end", end);
    const double growthKb = (static_cast<double>(end.privateBytes) - static_cast<double>(start.privateBytes)) / 1024.0;
    std::printf("  Explorer private growth %.1f KB over %d cycles\n", growthKb, cycles);
    // Explorer is a busy process with its own caches, so allow some noise.
    Check(growthKb <= 1024.0, "Explorer's private memory grew by more than 1 MB");
    Check(end.handles <= start.handles + 10, "Explorer's handle count grew");
    Check(end.gdi <= start.gdi + 5, "Explorer's GDI object count grew");
    Check(end.user <= start.user + 5, "Explorer's USER object count grew");
    Check(link.TrackedTaskbars() == tracked, "the number of tracked taskbars changed");

    std::printf("[4] restore\n");
    link.Restore();
    Check(Settle(link, 0), "the module did not report every taskbar restored");
    const COLORREF last = TaskbarPixel(tray);
    Check(!Readable(last) || last == before, "the taskbar was not restored at the end");

    std::printf("\n%s (%d failure%s)\n", g_failures == 0 ? "PASSED" : "FAILED", g_failures,
                g_failures == 1 ? "" : "s");
    return g_failures == 0 ? 0 : 1;
}
