// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// lumen-glass.exe, the controller. It owns the tray icon and the settings and
// stays idle: no timers, no polling, no GPU device. It wakes only when a
// window message arrives.

#include <windows.h>
#include <objbase.h>
#include <shellapi.h>
#include <windowsx.h>

#include <string>
#include <utility>
#include <vector>

#include "controller/settings_store.h"
#include "controller/tray_icon.h"
#include "core/options.h"
#include "resource.h"
#include "version.h"
#include "win/unique_handle.h"

#if defined(_DEBUG) && !defined(__SANITIZE_ADDRESS__)
#define LUMEN_CHECK_LEAKS 1
#include <crtdbg.h>
#endif

namespace lumen {

namespace {

constexpr wchar_t kWindowClass[] = L"LumenGlass.Controller";
constexpr wchar_t kProductName[] = L"Lumen Glass";
constexpr wchar_t kProjectUrl[] = L"https://github.com/rajeeell/lumen-glass";

// Sent by tests/soak to run the code paths that allocate: settings reload,
// menu building and icon loading. Returns how many times it has run.
constexpr wchar_t kExerciseMessage[] = L"LumenGlass.Exercise";

constexpr UINT kTrayCallback = WM_APP + 1;

enum MenuCommand : UINT {
    kMenuOpenSettings = 1,
    kMenuReload,
    kMenuAbout,
    kMenuQuit,
};

// Exit codes, also documented in docs/TESTING.md.
enum ExitCode : int {
    kExitOk = 0,
    kExitStartupFailed = 1,
    kExitBadArguments = 2,
    kExitAlreadyRunning = 3,
    kExitLeaked = 4, // Debug builds only: heap memory was still allocated at exit
};

// Shows a message on the console that started us, or in a message box when
// there is no console (started from Explorer).
void Report(const std::wstring& text, bool isError) {
    if (AttachConsole(ATTACH_PARENT_PROCESS)) {
        UniqueHandle out(CreateFileW(L"CONOUT$", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                     OPEN_EXISTING, 0, nullptr));
        if (out) {
            const std::wstring line = L"\n" + text + L"\n";
            DWORD written = 0;
            WriteConsoleW(out.Get(), line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
            out.Reset();
            FreeConsole();
            return;
        }
        FreeConsole();
    }
    MessageBoxW(nullptr, text.c_str(), kProductName, MB_OK | (isError ? MB_ICONERROR : MB_ICONINFORMATION));
}

class Controller {
  public:
    Controller(HINSTANCE instance, std::wstring configDirectory)
        : instance_(instance), store_(std::move(configDirectory)),
          tray_(instance, IDI_LUMEN_GLASS, kTrayCallback) {}

    ~Controller() {
        if (hwnd_) DestroyWindow(hwnd_);
        if (classRegistered_) UnregisterClassW(kWindowClass, instance_);
    }

    Controller(const Controller&) = delete;
    Controller& operator=(const Controller&) = delete;

    bool Create() {
        taskbarCreated_ = RegisterWindowMessageW(L"TaskbarCreated");
        exerciseMessage_ = RegisterWindowMessageW(kExerciseMessage);

        // Settings first, so the file exists by the time anyone can see our window.
        ReloadSettings();

        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = &Controller::WindowProc;
        wc.hInstance = instance_;
        wc.lpszClassName = kWindowClass;
        if (!RegisterClassExW(&wc)) return false;
        classRegistered_ = true;

        // A hidden top-level window, not a message-only one: only top-level
        // windows receive the "TaskbarCreated" broadcast.
        if (!CreateWindowExW(WS_EX_TOOLWINDOW, kWindowClass, kProductName, WS_POPUP, 0, 0, 0, 0, nullptr,
                             nullptr, instance_, this)) {
            return false;
        }
        // When elevated, let Explorer (which is not) still reach us.
        if (taskbarCreated_) ChangeWindowMessageFilterEx(hwnd_, taskbarCreated_, MSGFLT_ALLOW, nullptr);

        tray_.Show(hwnd_, Tooltip()); // may fail if Explorer is not running yet; retried on TaskbarCreated
        return true;
    }

  private:
    static LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
        if (message == WM_NCCREATE) {
            auto* self = static_cast<Controller*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
            self->hwnd_ = hwnd;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        auto* self = reinterpret_cast<Controller*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (!self) return DefWindowProcW(hwnd, message, wParam, lParam);
        const LRESULT result = self->HandleMessage(message, wParam, lParam);
        if (message == WM_NCDESTROY) {
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            self->hwnd_ = nullptr;
        }
        return result;
    }

    LRESULT HandleMessage(UINT message, WPARAM wParam, LPARAM lParam) {
        if (message == taskbarCreated_ && taskbarCreated_ != 0) {
            tray_.Show(hwnd_, Tooltip()); // Explorer (re)started: the old icon is gone
            return 0;
        }
        if (message == exerciseMessage_ && exerciseMessage_ != 0) {
            ReloadSettings();
            if (HMENU menu = BuildMenu()) DestroyMenu(menu);
            tray_.ReloadImage();
            return static_cast<LRESULT>(++exerciseCount_);
        }

        switch (message) {
        case kTrayCallback:
            // NOTIFYICON_VERSION_4: the event is in LOWORD(lParam) and the
            // anchor point, in screen coordinates, is in wParam.
            switch (LOWORD(lParam)) {
            case WM_CONTEXTMENU:
            case NIN_SELECT:
            case NIN_KEYSELECT:
                ShowMenu(POINT{GET_X_LPARAM(wParam), GET_Y_LPARAM(wParam)});
                break;
            }
            return 0;
        case WM_CLOSE:
            DestroyWindow(hwnd_);
            return 0;
        case WM_DESTROY:
            tray_.Hide();
            PostQuitMessage(kExitOk);
            return 0;
        }
        return DefWindowProcW(hwnd_, message, wParam, lParam);
    }

    void ReloadSettings() {
        const LoadResult result = store_.Load();
        settings_ = result.settings;
        status_ = result.status;
        tray_.SetTooltip(Tooltip());
    }

    std::wstring Tooltip() const {
        std::wstring text = std::wstring(kProductName) + L" " LUMEN_VERSION_WSTRING L"\n";
        switch (status_) {
        case LoadStatus::TooLarge:
        case LoadStatus::Failed:
            return text + L"Settings file could not be read, using defaults";
        case LoadStatus::Loaded:
        case LoadStatus::CreatedDefault:
            break;
        }
        return text + (settings_.enabled ? L"On" : L"Off (turned off in settings)");
    }

    HMENU BuildMenu() const {
        HMENU menu = CreatePopupMenu();
        if (!menu) return nullptr;
        AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L"Lumen Glass " LUMEN_VERSION_WSTRING);
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, kMenuOpenSettings, L"Open settings file");
        AppendMenuW(menu, MF_STRING, kMenuReload, L"Reload settings");
        AppendMenuW(menu, MF_STRING, kMenuAbout, L"About Lumen Glass");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, kMenuQuit, L"Quit");
        return menu;
    }

    void ShowMenu(POINT anchor) {
        HMENU menu = BuildMenu();
        if (!menu) return;
        // Without these two calls the menu would not close when clicking elsewhere.
        SetForegroundWindow(hwnd_);
        const UINT align = GetSystemMetrics(SM_MENUDROPALIGNMENT) ? TPM_RIGHTALIGN : TPM_LEFTALIGN;
        const UINT command = static_cast<UINT>(TrackPopupMenuEx(
            menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON | TPM_BOTTOMALIGN | align, anchor.x, anchor.y,
            hwnd_, nullptr));
        PostMessageW(hwnd_, WM_NULL, 0, 0);
        DestroyMenu(menu);
        if (command != 0) RunCommand(command);
    }

    void RunCommand(UINT command) {
        switch (command) {
        case kMenuOpenSettings:
            OpenSettingsFile();
            break;
        case kMenuReload:
            ReloadSettings();
            break;
        case kMenuAbout:
            ShowAbout();
            break;
        case kMenuQuit:
            DestroyWindow(hwnd_);
            break;
        }
    }

    void OpenSettingsFile() {
        ReloadSettings(); // writes the default file if it was deleted
        const std::wstring& path = store_.FilePath();
        const auto opened = reinterpret_cast<INT_PTR>(
            ShellExecuteW(hwnd_, nullptr, path.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
        if (opened > 32) return;
        // No program is registered for .ini files: fall back to Notepad.
        const std::wstring quoted = L"\"" + path + L"\"";
        ShellExecuteW(hwnd_, nullptr, L"notepad.exe", quoted.c_str(), nullptr, SW_SHOWNORMAL);
    }

    void ShowAbout() {
        if (aboutOpen_) return;
        aboutOpen_ = true;
        const std::wstring text = std::wstring(kProductName) + L" " LUMEN_VERSION_WSTRING
                                  L"\nLiquid-glass transparency for Windows.\n\n" +
                                  kProjectUrl +
                                  L"\n\nCopyright 2026 The Lumen Glass Authors.\n"
                                  L"Licensed under the Apache License, Version 2.0.";
        MessageBoxW(hwnd_, text.c_str(), L"About Lumen Glass", MB_OK | MB_ICONINFORMATION);
        aboutOpen_ = false;
    }

    HINSTANCE instance_;
    HWND hwnd_ = nullptr;
    bool classRegistered_ = false;
    SettingsStore store_;
    Settings settings_;
    LoadStatus status_ = LoadStatus::Failed;
    TrayIcon tray_;
    UINT taskbarCreated_ = 0;
    UINT exerciseMessage_ = 0;
    unsigned long long exerciseCount_ = 0;
    bool aboutOpen_ = false;
};

int Run(HINSTANCE instance) {
    std::vector<std::wstring> args;
    int argc = 0;
    if (LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc)) {
        for (int i = 1; i < argc; ++i) args.emplace_back(argv[i]);
        LocalFree(argv);
    }
    const CommandLineResult parsed = ParseCommandLine(args);
    if (!parsed.error.empty()) {
        Report(parsed.error + L"\n\n" + std::wstring(CommandLineHelp()), true);
        return kExitBadArguments;
    }
    if (parsed.value.showHelp) {
        Report(std::wstring(CommandLineHelp()), false);
        return kExitOk;
    }

    const std::wstring directory = parsed.value.configDir.empty() ? DefaultConfigDirectory()
                                                                  : AbsolutePath(parsed.value.configDir);
    if (directory.empty()) {
        Report(L"Lumen Glass could not work out where its settings folder is.", true);
        return kExitStartupFailed;
    }

    // One controller per instance name and user session.
    const std::wstring mutexName = L"Local\\LumenGlass.Controller." + parsed.value.instance;
    UniqueHandle mutex(CreateMutexW(nullptr, FALSE, mutexName.c_str()));
    if (!mutex) return kExitStartupFailed;
    if (GetLastError() == ERROR_ALREADY_EXISTS) return kExitAlreadyRunning;

    // ShellExecute (Open settings file) expects COM on the calling thread.
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);

    int exitCode = kExitStartupFailed;
    {
        Controller controller(instance, directory);
        if (controller.Create()) {
            MSG msg;
            BOOL got;
            while ((got = GetMessageW(&msg, nullptr, 0, 0)) > 0) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            exitCode = got == 0 ? static_cast<int>(msg.wParam) : kExitStartupFailed;
        }
    }

    if (SUCCEEDED(com)) CoUninitialize();
    return exitCode;
}

} // namespace

} // namespace lumen

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    // Hardening: load DLLs only from System32 (plus side-by-side assemblies),
    // and stop at once if the heap is ever corrupted.
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    HeapSetInformation(nullptr, HeapEnableTerminationOnCorruption, nullptr, 0);

#ifdef LUMEN_CHECK_LEAKS
    _CrtMemState start{};
    _CrtMemCheckpoint(&start);
#endif

    int exitCode = lumen::Run(instance);

#ifdef LUMEN_CHECK_LEAKS
    _CrtMemState end{};
    _CrtMemState diff{};
    _CrtMemCheckpoint(&end);
    if (_CrtMemDifference(&diff, &start, &end) && diff.lCounts[_NORMAL_BLOCK] > 0) {
        OutputDebugStringW(L"Lumen Glass: heap memory leaked, see the dump below\n");
        _CrtMemDumpAllObjectsSince(&start);
        if (exitCode == lumen::kExitOk) exitCode = lumen::kExitLeaked;
    }
#endif
    return exitCode;
}
