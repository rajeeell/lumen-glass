// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// lumen-glass.exe, the controller. It owns the tray icon and the settings,
// and loads the Explorer module that gives the taskbar glass. It stays
// idle: no polling, no GPU device. It wakes only when a window message
// arrives (the only timer is a short retry while Explorer is starting).

#include <windows.h>
#include <objbase.h>
#include <shellapi.h>
#include <windowsx.h>

#include <cwchar>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "controller/explorer_link.h"
#include "controller/settings_store.h"
#include "controller/startup_entry.h"
#include "controller/tray_icon.h"
#include "core/crash_guard.h"
#include "core/options.h"
#include "resource.h"
#include "version.h"
#include "win/unique_handle.h"

#if defined(_DEBUG) && !defined(__SANITIZE_ADDRESS__)
#define LUMEN_CHECK_LEAKS 1
#include <crtdbg.h>

#include "win/crt_debug.h"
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
constexpr UINT_PTR kTaskbarRetryTimer = 1;
constexpr int kMaxTaskbarRetries = 15;
constexpr wchar_t kExplorerModuleFile[] = L"lumen-explorer.dll";

enum MenuCommand : UINT {
    kMenuOpenSettings = 1,
    kMenuReload,
    kMenuAbout,
    kMenuQuit,
    kMenuStartWithWindows,
    kMenuRetryTaskbar,
};

// Exit codes, also documented in docs/TESTING.md.
enum ExitCode : int {
    kExitOk = 0,
    kExitStartupFailed = 1,
    kExitBadArguments = 2,
    kExitAlreadyRunning = 3,
    kExitLeaked = 4, // Debug builds only: heap memory was still allocated at exit
    kExitCrtError = 5, // Debug builds only: the C runtime found heap corruption or a failed assertion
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

// The Windows build, such as "26300.7019", or empty if it cannot be read.
std::wstring WindowsBuild() {
    constexpr wchar_t kKey[] = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";
    wchar_t build[32]{};
    DWORD size = sizeof(build);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, kKey, L"CurrentBuild", RRF_RT_REG_SZ, nullptr, build, &size) !=
        ERROR_SUCCESS) {
        return {};
    }
    DWORD revision = 0;
    size = sizeof(revision);
    std::wstring text = build;
    if (RegGetValueW(HKEY_LOCAL_MACHINE, kKey, L"UBR", RRF_RT_REG_DWORD, nullptr, &revision, &size) ==
        ERROR_SUCCESS) {
        text += L"." + std::to_wstring(revision);
    }
    return text;
}

// Seconds since 1970, from the system clock.
long long NowSeconds() {
    FILETIME now{};
    GetSystemTimeAsFileTime(&now);
    const unsigned long long ticks =
        (static_cast<unsigned long long>(now.dwHighDateTime) << 32) | now.dwLowDateTime;
    return static_cast<long long>(ticks / 10000000ULL) - 11644473600LL;
}

// Whether the taskbar uses the light theme (Settings > Personalization >
// Colors > "Choose your default Windows mode"). Dark if it cannot be read.
bool TaskbarUsesLightTheme() {
    DWORD value = 0;
    DWORD size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"SystemUsesLightTheme", RRF_RT_REG_DWORD, nullptr, &value, &size) != ERROR_SUCCESS) {
        return false;
    }
    return value != 0;
}

class Controller {
  public:
    // `startup` is null for test instances: only the normal copy of Lumen Glass
    // offers to start with Windows.
    Controller(HINSTANCE instance, std::wstring configDirectory, bool useExplorer,
               std::unique_ptr<StartupEntry> startup)
        : instance_(instance), store_(std::move(configDirectory)),
          tray_(instance, IDI_LUMEN_GLASS, kTrayCallback), startup_(std::move(startup)) {
        if (useExplorer) explorer_ = std::make_unique<ExplorerLink>(PathNextToExecutable(kExplorerModuleFile));
    }

    ~Controller() {
        if (hwnd_) DestroyWindow(hwnd_);
        if (classRegistered_) UnregisterClassW(kWindowClass, instance_);
    }

    Controller(const Controller&) = delete;
    Controller& operator=(const Controller&) = delete;

    bool Create() {
        taskbarCreated_ = RegisterWindowMessageW(L"TaskbarCreated");
        exerciseMessage_ = RegisterWindowMessageW(kExerciseMessage);

        LoadCrashGuard();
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
        ApplyTaskbar();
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
            // Explorer (re)started: the old icon and the old module are gone.
            tray_.Show(hwnd_, Tooltip());
            CheckExplorerExit();
            taskbarRetries_ = 0;
            ApplyTaskbar();
            return 0;
        }
        if (message == exerciseMessage_ && exerciseMessage_ != 0) {
            ReloadSettings();
            lightTheme_ = TaskbarUsesLightTheme();
            if (HMENU menu = BuildMenu()) DestroyMenu(menu);
            tray_.ReloadImage();
            // Reads (never writes) the startup entry, so the soak test covers that code.
            StartupEntry(ExecutablePath(), std::wstring()).Enabled();
            std::wstring guardText;
            if (ReadTextFile(GuardPath(), guardText)) CrashGuardFromIni(IniDocument::Parse(guardText));
            return static_cast<LRESULT>(++exerciseCount_);
        }

        if (message == WM_SETTINGCHANGE && lParam &&
            std::wcscmp(reinterpret_cast<const wchar_t*>(lParam), L"ImmersiveColorSet") == 0) {
            // Light or dark mode may have changed; the glass tint follows it.
            const bool light = TaskbarUsesLightTheme();
            if (light != lightTheme_) {
                lightTheme_ = light;
                taskbarRetries_ = 0;
                ApplyTaskbar();
            }
            return 0;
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
        case WM_COMMAND:
            // The menu runs its commands directly; this lets tests run them too.
            if (HIWORD(wParam) == 0 && lParam == 0) RunCommand(LOWORD(wParam));
            return 0;
        case WM_TIMER:
            if (wParam == kTaskbarRetryTimer) {
                KillTimer(hwnd_, kTaskbarRetryTimer);
                ApplyTaskbar();
            }
            return 0;
        case WM_CLOSE:
            DestroyWindow(hwnd_);
            return 0;
        case WM_DESTROY:
            KillTimer(hwnd_, kTaskbarRetryTimer);
            if (explorer_) explorer_->Restore(); // leave the taskbar as Windows draws it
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
        if (hwnd_) {
            taskbarRetries_ = 0;
            ApplyTaskbar();
        }
        tray_.SetTooltip(Tooltip());
    }

    // Brings the taskbar in line with the settings. Explorer may still be
    // starting (after sign-in or a restart), so failures are retried a few
    // times, two seconds apart. Nothing runs once it worked or gave up.
    void ApplyTaskbar() {
        if (!explorer_ || !hwnd_) return;
        // The crash guard keeps the module out of Explorer once it turned off.
        if (settings_.enabled && settings_.taskbar && !guard_.off) {
            const GlassLook look = LookFromSettings(settings_, lightTheme_);
            taskbarResult_ = explorer_->Apply(true, &look);
            if (taskbarResult_ == ExplorerLink::Result::Ok) WatchExplorer();
        } else {
            explorer_->Restore();
            watchedExplorer_.Reset(); // an idle module is not watched
            taskbarResult_ = ExplorerLink::Result::Ok;
        }
        const bool transient = taskbarResult_ == ExplorerLink::Result::NoTaskbar ||
                               taskbarResult_ == ExplorerLink::Result::LoadFailed ||
                               taskbarResult_ == ExplorerLink::Result::NotResponding;
        if (transient && taskbarRetries_ < kMaxTaskbarRetries) {
            ++taskbarRetries_;
            SetTimer(hwnd_, kTaskbarRetryTimer, 2000, nullptr);
        }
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
        if (!settings_.enabled) return text + L"Off (turned off in settings)";
        if (explorer_ && settings_.taskbar && guard_.off) {
            return text + L"Taskbar glass off: Explorer crashed twice";
        }
        if (explorer_ && settings_.taskbar && taskbarResult_ != ExplorerLink::Result::Ok) {
            return text + L"Taskbar: " + ExplorerLink::Describe(taskbarResult_);
        }
        return text + L"On";
    }

    HMENU BuildMenu() const {
        HMENU menu = CreatePopupMenu();
        if (!menu) return nullptr;
        AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L"Lumen Glass " LUMEN_VERSION_WSTRING);
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        if (explorer_ && guard_.off) {
            AppendMenuW(menu, MF_STRING, kMenuRetryTaskbar, L"Turn taskbar glass back on");
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        }
        AppendMenuW(menu, MF_STRING, kMenuOpenSettings, L"Open settings file");
        AppendMenuW(menu, MF_STRING, kMenuReload, L"Reload settings");
        if (startup_) {
            const UINT checked = startup_->Enabled() ? MF_CHECKED : MF_UNCHECKED;
            AppendMenuW(menu, MF_STRING | checked, kMenuStartWithWindows, L"Start with Windows");
        }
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
        case kMenuStartWithWindows:
            ToggleStartWithWindows();
            break;
        case kMenuRetryTaskbar:
            RetryTaskbar();
            break;
        }
    }

    // --- Crash guard (core/crash_guard) -----------------------------------

    std::wstring GuardPath() const { return store_.Directory() + L"\\safety.ini"; }

    void LoadCrashGuard() {
        std::wstring text;
        guard_ = ReadTextFile(GuardPath(), text) ? CrashGuardFromIni(IniDocument::Parse(text)) : CrashGuard{};
        if (ForgetAfterUpdate(guard_, WindowsBuild(), LUMEN_VERSION_WSTRING)) SaveCrashGuard();
    }

    void SaveCrashGuard() const {
        WriteTextFileAtomically(GuardPath(), CrashGuardToIni(guard_)); // on failure it lasts this session
    }

    // Keeps a handle to the Explorer the module runs in, to read how it ended.
    // Nothing waits on it: it is checked when the taskbar comes back.
    void WatchExplorer() {
        HWND tray = FindWindowW(L"Shell_TrayWnd", nullptr);
        DWORD pid = 0;
        if (tray) GetWindowThreadProcessId(tray, &pid);
        if (!pid || (watchedExplorer_ && pid == watchedPid_)) return;
        watchedExplorer_.Reset(OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
        watchedPid_ = watchedExplorer_ ? pid : 0;
    }

    // The taskbar was created again. If the Explorer that had the module has
    // ended, counts a crash; two close together turn the taskbar glass off.
    void CheckExplorerExit() {
        if (!watchedExplorer_ || WaitForSingleObject(watchedExplorer_.Get(), 0) != WAIT_OBJECT_0) return;
        DWORD exitCode = 0;
        const bool known = GetExitCodeProcess(watchedExplorer_.Get(), &exitCode) != FALSE;
        watchedExplorer_.Reset();
        watchedPid_ = 0;
        if (!known) return;
        const ExitVerdict verdict = RecordExplorerExit(guard_, exitCode, NowSeconds(), WindowsBuild(),
                                                       LUMEN_VERSION_WSTRING);
        if (verdict == ExitVerdict::Ignored) return;
        SaveCrashGuard();
        if (verdict == ExitVerdict::TurnedOff) {
            tray_.Notify(L"Taskbar glass turned off",
                         L"Explorer stopped unexpectedly twice while Lumen Glass was running, so the taskbar "
                         L"is back to normal. To try again, choose \"Turn taskbar glass back on\" in the menu.");
        }
    }

    void RetryTaskbar() {
        guard_ = CrashGuard{};
        SaveCrashGuard();
        taskbarRetries_ = 0;
        ApplyTaskbar();
    }

    void ToggleStartWithWindows() {
        if (!startup_) return;
        if (!startup_->SetEnabled(!startup_->Enabled())) {
            MessageBoxW(hwnd_, L"Lumen Glass could not change whether it starts with Windows.", kProductName,
                        MB_OK | MB_ICONWARNING);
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
    std::unique_ptr<ExplorerLink> explorer_; // null with --no-explorer
    std::unique_ptr<StartupEntry> startup_;  // null for test instances
    ExplorerLink::Result taskbarResult_ = ExplorerLink::Result::Ok;
    int taskbarRetries_ = 0;
    bool lightTheme_ = TaskbarUsesLightTheme();
    CrashGuard guard_;
    UniqueHandle watchedExplorer_; // the Explorer the module was loaded into
    DWORD watchedPid_ = 0;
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
    if (parsed.value.dumpTaskbar) {
        ExplorerLink link(PathNextToExecutable(kExplorerModuleFile));
        const ExplorerLink::Result result = link.DumpTree();
        wchar_t temp[MAX_PATH + 1]{};
        GetTempPathW(MAX_PATH + 1, temp);
        if (result == ExplorerLink::Result::Ok) {
            Report(std::wstring(L"The taskbar's element tree is being written to ") + temp +
                       L"LumenGlass\\taskbar-tree.txt",
                   false);
            return kExitOk;
        }
        Report(std::wstring(L"Could not dump the taskbar: ") + ExplorerLink::Describe(result), true);
        return kExitStartupFailed;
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
        // Only the normal copy offers to start with Windows; a portable copy
        // starts with its own settings folder.
        std::unique_ptr<StartupEntry> startup;
        if (parsed.value.instance == L"default") {
            startup = std::make_unique<StartupEntry>(ExecutablePath(),
                                                     parsed.value.configDir.empty() ? std::wstring() : directory);
        }
        Controller controller(instance, directory, !parsed.value.noExplorer, std::move(startup));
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
    lumen::ExitOnCrtErrors(lumen::kExitCrtError);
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
