// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#include "controller/explorer_link.h"

#include <xamlOM.h>

#include <utility>

#include "explorer/protocol.h"

namespace lumen {

namespace {

using InitializeXamlDiagnosticsExFn = HRESULT(WINAPI*)(LPCWSTR endPointName, DWORD pid,
                                                        LPCWSTR wszDllXamlDiagnostics, LPCWSTR wszTAPDllName,
                                                        CLSID tapClsid, LPCWSTR wszInitializationData);

DWORD TaskbarProcessId() {
    HWND tray = FindWindowW(L"Shell_TrayWnd", nullptr);
    DWORD pid = 0;
    if (tray) GetWindowThreadProcessId(tray, &pid);
    return pid;
}

} // namespace

ExplorerLink::ExplorerLink(std::wstring modulePath)
    : modulePath_(std::move(modulePath)), setEnabled_(RegisterWindowMessageW(explorer::kSetEnabledMessage)),
      status_(RegisterWindowMessageW(explorer::kStatusMessage)),
      applied_(RegisterWindowMessageW(explorer::kAppliedMessage)),
      dump_(RegisterWindowMessageW(explorer::kDumpTreeMessage)),
      version_(RegisterWindowMessageW(explorer::kVersionMessage)) {}

HWND ExplorerLink::FindModuleWindow(DWORD explorerPid) const {
    HWND window = nullptr;
    while ((window = FindWindowExW(HWND_MESSAGE, window, explorer::kWindowClass, nullptr)) != nullptr) {
        DWORD pid = 0;
        GetWindowThreadProcessId(window, &pid);
        if (pid == explorerPid) return window;
    }
    return nullptr;
}

bool ExplorerLink::Send(HWND window, UINT message, WPARAM wParam, LRESULT& reply, LPARAM lParam) const {
    DWORD_PTR result = 0;
    if (!message || !SendMessageTimeoutW(window, message, wParam, lParam, SMTO_ABORTIFHUNG | SMTO_ERRORONEXIT, 3000,
                                         &result)) {
        return false;
    }
    reply = static_cast<LRESULT>(result);
    return true;
}

ExplorerLink::Result ExplorerLink::Connect(HWND& window, const wchar_t* initializationData) {
    window = nullptr;
    const DWORD pid = TaskbarProcessId();
    if (!pid) return Result::NoTaskbar;

    if (HWND existing = FindModuleWindow(pid)) {
        LRESULT reply = 0;
        if (!Send(existing, version_, 0, reply)) return Result::NotResponding;
        if (reply != explorer::kReplyOk + explorer::kProtocolVersion) return Result::WrongVersion;
        window = existing;
        return Result::Ok;
    }

    if (GetFileAttributesW(modulePath_.c_str()) == INVALID_FILE_ATTRIBUTES) return Result::ModuleMissing;

    HMODULE xaml = LoadLibraryExW(L"Windows.UI.Xaml.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!xaml) return Result::LoadFailed;
    auto initialize = reinterpret_cast<InitializeXamlDiagnosticsExFn>(
        reinterpret_cast<void*>(GetProcAddress(xaml, "InitializeXamlDiagnosticsEx")));
    HRESULT hr = E_FAIL;
    if (initialize) {
        // Another tool may already hold a connection under the first name.
        for (int i = 1; i <= 8 && FAILED(hr); ++i) {
            const std::wstring endpoint = L"VisualDiagConnection" + std::to_wstring(i);
            hr = initialize(endpoint.c_str(), pid, nullptr, modulePath_.c_str(), explorer::kModuleClsid,
                            initializationData);
        }
    }
    FreeLibrary(xaml);
    if (FAILED(hr)) return Result::LoadFailed;

    // The module creates its window on its own thread; give it a moment.
    for (int i = 0; i < 100; ++i) {
        if ((window = FindModuleWindow(pid)) != nullptr) return Result::Ok;
        Sleep(50);
    }
    return Result::NotResponding;
}

ExplorerLink::Result ExplorerLink::Apply(bool glass, const GlassLook* look) {
    HWND window = nullptr;
    const Result result = Connect(window, L"");
    if (result != Result::Ok) return result;
    LRESULT reply = 0;
    if (look) {
        const GlassLook clean = Sanitize(*look);
        explorer::LookData data{clean.blur, clean.tint, clean.highlight, clean.lightTheme ? 1u : 0u};
        COPYDATASTRUCT copy{};
        copy.dwData = explorer::kLookDataId;
        copy.cbData = sizeof(data);
        copy.lpData = &data;
        if (!Send(window, WM_COPYDATA, 0, reply, reinterpret_cast<LPARAM>(&copy)) || reply != explorer::kReplyOk) {
            return Result::NotResponding;
        }
    }
    // lParam: our process id, so the module restores the taskbar if we are killed.
    if (!Send(window, setEnabled_, glass ? 1 : 0, reply, static_cast<LPARAM>(GetCurrentProcessId())) ||
        reply != explorer::kReplyOk) {
        return Result::NotResponding;
    }
    return Result::Ok;
}

void ExplorerLink::Restore() {
    const DWORD pid = TaskbarProcessId();
    if (!pid) return;
    if (HWND window = FindModuleWindow(pid)) {
        LRESULT reply = 0;
        Send(window, setEnabled_, 0, reply);
    }
}

int ExplorerLink::Count(UINT message) {
    const DWORD pid = TaskbarProcessId();
    HWND window = pid ? FindModuleWindow(pid) : nullptr;
    LRESULT reply = 0;
    if (!window || !Send(window, message, 0, reply) || reply < explorer::kReplyOk) return -1;
    return static_cast<int>(reply - explorer::kReplyOk);
}

int ExplorerLink::TrackedTaskbars() { return Count(status_); }

int ExplorerLink::AppliedTaskbars() { return Count(applied_); }

ExplorerLink::Result ExplorerLink::DumpTree() {
    HWND window = nullptr;
    const DWORD pid = TaskbarProcessId();
    const bool alreadyLoaded = pid && FindModuleWindow(pid);
    // A fresh load writes the dump while the tree is first reported.
    const Result result = Connect(window, alreadyLoaded ? L"" : L"dump");
    if (result != Result::Ok || !alreadyLoaded) return result;
    LRESULT reply = 0;
    return Send(window, dump_, 0, reply) && reply == explorer::kReplyOk ? Result::Ok : Result::NotResponding;
}

const wchar_t* ExplorerLink::Describe(Result result) {
    switch (result) {
    case Result::Ok:
        return L"ok";
    case Result::NoTaskbar:
        return L"the taskbar is not running";
    case Result::ModuleMissing:
        return L"lumen-explorer.dll is missing next to lumen-glass.exe";
    case Result::LoadFailed:
        return L"Windows refused to load the taskbar module";
    case Result::NotResponding:
        return L"the taskbar module is not responding";
    case Result::WrongVersion:
        return L"a taskbar module from another Lumen Glass version is loaded; restart Explorer";
    }
    return L"unknown";
}

std::wstring ExecutablePath() {
    std::wstring path(MAX_PATH, L'\0');
    for (;;) {
        const DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
        if (length == 0) return {};
        if (length < path.size()) {
            path.resize(length);
            return path;
        }
        if (path.size() >= 32768) return {};
        path.resize(path.size() * 2);
    }
}

std::wstring PathNextToExecutable(const wchar_t* fileName) {
    const std::wstring path = ExecutablePath();
    if (path.empty()) return {};
    const size_t slash = path.find_last_of(L"\\/");
    return (slash == std::wstring::npos ? std::wstring() : path.substr(0, slash + 1)) + fileName;
}

} // namespace lumen
