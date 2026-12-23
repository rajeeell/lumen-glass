// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#include "controller/unload.h"

#include <windows.h>

#include <algorithm>
#include <cwchar>
#include <iterator>
#include <string>
#include <vector>

#include "core/surface_targets.h"
#include "explorer/protocol.h"
#include "win/unique_handle.h"

namespace lumen {

namespace {

constexpr DWORD kQuitWaitMs = 15'000;
constexpr DWORD kEndWaitMs = 5'000;
constexpr DWORD kShellWaitMs = 8'000; // for Windows to start Explorer again by itself
constexpr DWORD kPollMs = 100;
// Windows starts Explorer again by itself only after an exit code like this
// one; after 1 (Task Manager's "End task") it does not.
constexpr UINT kEndExitCode = 0xFFFFFFFFu;

// The surface whose host this process is, by its executable's name.
bool IsShellHost(HANDLE process, bool& isExplorer) {
    wchar_t path[1024] = {};
    DWORD size = static_cast<DWORD>(std::size(path));
    if (!QueryFullProcessImageNameW(process, 0, path, &size)) return false;
    const wchar_t* slash = std::wcsrchr(path, L'\\');
    const auto surface = SurfaceOfExecutable(slash ? slash + 1 : path);
    isExplorer = surface == Surface::Taskbar;
    return surface.has_value();
}

// The processes in this session that hold the module: each has its window.
std::vector<DWORD> ModuleHosts() {
    std::vector<DWORD> hosts;
    HWND window = nullptr;
    while ((window = FindWindowExW(HWND_MESSAGE, window, explorer::kWindowClass, nullptr)) != nullptr) {
        DWORD pid = 0;
        GetWindowThreadProcessId(window, &pid);
        if (pid && std::find(hosts.begin(), hosts.end(), pid) == hosts.end()) hosts.push_back(pid);
    }
    return hosts;
}

bool Quit(const wchar_t* controllerClass, const wchar_t* controllerTitle, unsigned quitCommand) {
    HWND window = FindWindowW(controllerClass, controllerTitle);
    if (!window) return true;
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    UniqueHandle process(OpenProcess(SYNCHRONIZE, FALSE, pid));
    if (!PostMessageW(window, WM_COMMAND, quitCommand, 0)) return !IsWindow(window);
    if (process) return WaitForSingleObject(process.Get(), kQuitWaitMs) == WAIT_OBJECT_0;
    for (DWORD waited = 0; waited < kQuitWaitMs && IsWindow(window); waited += kPollMs) Sleep(kPollMs);
    return !IsWindow(window);
}

// Without a taskbar the user has no way to do anything, so if Windows does
// not start Explorer again, do it here.
void WaitForTaskbar() {
    for (DWORD waited = 0; waited < kShellWaitMs; waited += kPollMs) {
        if (FindWindowW(L"Shell_TrayWnd", nullptr)) return;
        Sleep(kPollMs);
    }
    wchar_t windows[MAX_PATH] = {};
    const UINT length = GetWindowsDirectoryW(windows, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) return;
    const std::wstring path = std::wstring(windows) + L"\\explorer.exe";
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION started{};
    if (CreateProcessW(path.c_str(), nullptr, nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &started)) {
        CloseHandle(started.hThread);
        CloseHandle(started.hProcess);
    }
}

} // namespace

bool UnloadFromShell(const wchar_t* controllerClass, const wchar_t* controllerTitle, unsigned quitCommand) {
    // First, so that it does not load the module again.
    if (!Quit(controllerClass, controllerTitle, quitCommand)) return false;

    bool ended = true;
    bool explorerEnded = false;
    for (const DWORD pid : ModuleHosts()) {
        UniqueHandle process(
            OpenProcess(PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, pid));
        bool isExplorer = false;
        // Any program can make a window of that class: end only the shell's own.
        if (!process || !IsShellHost(process.Get(), isExplorer)) continue;
        // Fails for a process that is already ending, as Start's may be once
        // Explorer has gone: only whether it ends counts.
        TerminateProcess(process.Get(), kEndExitCode);
        if (WaitForSingleObject(process.Get(), kEndWaitMs) != WAIT_OBJECT_0) {
            ended = false;
            continue;
        }
        explorerEnded = explorerEnded || isExplorer;
    }
    if (explorerEnded) WaitForTaskbar();
    return ended;
}

} // namespace lumen
