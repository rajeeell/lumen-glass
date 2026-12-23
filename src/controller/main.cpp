// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// lumen-glass.exe, the controller. It owns the tray icon and the settings,
// and loads the module that gives the taskbar and the Start menu glass. It
// stays idle: no polling, no GPU device. It wakes only when a window message
// arrives (the only timers are short retries while a shell process starts).

#include <windows.h>
#include <objbase.h>
#include <shellapi.h>
#include <windowsx.h>

#include <cwchar>
#include <iterator>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "controller/dwm_host_link.h"
#include "controller/explorer_link.h"
#include "controller/file_explorer_glass.h"
#include "controller/settings_store.h"
#include "controller/settings_window.h"
#include "controller/startup_entry.h"
#include "controller/tray_icon.h"
#include "controller/unload.h"
#include "core/crash_guard.h"
#include "core/host_task.h"
#include "core/options.h"
#include "resource.h"
#include "version.h"
#include "win/system_info.h"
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
constexpr UINT kHostEnded = WM_APP + 2; // wParam: the surface whose host process ended
constexpr UINT kForegroundChanged = WM_APP + 3; // wParam: the new foreground window's process id; lParam: the window
constexpr UINT kLensChanged = WM_APP + 4;       // the DWM host changed the lens
constexpr UINT kConnected = WM_APP + 5; // wParam: the surface; lParam: how loading the module ended (Result)
constexpr UINT_PTR kRetryTimerBase = 1; // one retry timer per surface: base + surface
constexpr UINT_PTR kHostTimer = 64;     // while the DWM host starts
constexpr UINT_PTR kSaveTimer = 65;     // settings changed in the window, written shortly after
constexpr UINT kSaveDelayMs = 400;
constexpr UINT_PTR kFileExplorerTimer = 66; // while a File Explorer window may still be opening
constexpr UINT kFileExplorerTickMs = 150;
constexpr int kFileExplorerTicks = 20;
constexpr int kMaxRetries = 15;
constexpr wchar_t kExplorerModuleFile[] = L"lumen-explorer.dll";

enum MenuCommand : UINT {
    kMenuOpenSettings = 1,
    kMenuReload,
    kMenuAbout,
    kMenuQuit, // 4: --unload sends it to copies of any version
    kMenuStartWithWindows,
    // "Turn ... glass back on", one per surface: kMenuRetryFirst + the
    // surface's index (6 is the taskbar, which tests rely on).
    kMenuRetryFirst,
    kMenuRetryEnd = kMenuRetryFirst + kSurfaceCount,
    kMenuSettings = kMenuRetryEnd, // opens the settings window; also sent by a second copy
};

// Exit codes, also documented in docs/TESTING.md.
enum ExitCode : int {
    kExitOk = 0,
    kExitStartupFailed = 1,
    kExitBadArguments = 2,
    kExitAlreadyRunning = 3,
    kExitLeaked = 4, // Debug builds only: heap memory was still allocated at exit
    kExitCrtError = 5, // Debug builds only: the C runtime found heap corruption or a failed assertion
    kExitStillLoaded = 6, // --unload: the running copy or a shell process did not end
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

// Whether the taskbar and Start use the light theme (Settings >
// Personalization > Colors > "Choose your default Windows mode"). Dark if it
// cannot be read.
bool ShellUsesLightTheme() {
    DWORD value = 0;
    DWORD size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"SystemUsesLightTheme", RRF_RT_REG_DWORD, nullptr, &value, &size) != ERROR_SUCCESS) {
        return false;
    }
    return value != 0;
}

// Whether Windows shows transparency (Settings > Personalization > Colors >
// Transparency effects). On if it cannot be read.
bool TransparencyIsOn() {
    DWORD value = 0;
    DWORD size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"EnableTransparency", RRF_RT_REG_DWORD, nullptr, &value, &size) != ERROR_SUCCESS) {
        return true;
    }
    return value != 0;
}

bool BatterySaverIsOn() {
    SYSTEM_POWER_STATUS power{};
    return GetSystemPowerStatus(&power) && power.SystemStatusFlag == 1;
}

// How the user sees each surface named, at the start of a sentence and in
// the middle of one.
const wchar_t* SurfaceTitle(Surface surface) {
    switch (surface) {
    case Surface::Taskbar:
        return L"Taskbar";
    case Surface::Start:
        return L"Start";
    case Surface::QuickSettings:
        return L"Quick settings";
    case Surface::Notifications:
        return L"Notification";
    case Surface::EmojiPanel:
        return L"Emoji panel";
    }
    return L"";
}

const wchar_t* SurfaceInSentence(Surface surface) {
    switch (surface) {
    case Surface::Taskbar:
        return L"taskbar";
    case Surface::Start:
        return L"Start";
    case Surface::QuickSettings:
        return L"quick settings";
    case Surface::Notifications:
        return L"notification";
    case Surface::EmojiPanel:
        return L"emoji panel";
    }
    return L"";
}

// What ended unexpectedly when a surface's host crashed.
const wchar_t* HostInSentence(Surface surface) {
    switch (surface) {
    case Surface::Taskbar:
        return L"Explorer";
    case Surface::Start:
        return L"The Start menu";
    case Surface::QuickSettings:
        return L"Quick settings";
    case Surface::Notifications:
        return L"The notification center";
    case Surface::EmojiPanel:
        return L"The emoji panel";
    }
    return L"";
}

std::wstring RetryLabel(Surface surface) {
    return std::wstring(L"Turn ") + SurfaceInSentence(surface) + L" glass back on";
}

// Where OnForeground reports to. There is one controller window per process.
HWND g_foregroundNotify = nullptr;

// WinEvent callback, on our thread, while the foreground hook is installed.
void CALLBACK OnForeground(HWINEVENTHOOK, DWORD, HWND window, LONG object, LONG, DWORD, DWORD) {
    if (object != OBJID_WINDOW || !window || !g_foregroundNotify) return;
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    if (pid) PostMessageW(g_foregroundNotify, kForegroundChanged, pid, reinterpret_cast<LPARAM>(window));
}

// Whether a process runs the executable with this file name.
bool ProcessHasExecutable(DWORD pid, const wchar_t* executable) {
    UniqueHandle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
    if (!process) return false;
    wchar_t path[MAX_PATH] = {};
    DWORD size = static_cast<DWORD>(std::size(path));
    if (!QueryFullProcessImageNameW(process.Get(), 0, path, &size)) return false;
    const wchar_t* slash = std::wcsrchr(path, L'\\');
    return CompareStringOrdinal(slash ? slash + 1 : path, -1, executable, -1, TRUE) == CSTR_EQUAL;
}

// One surface that gets glass: its link to the module, retries and crash guard.
struct SurfaceState {
    Surface surface = Surface::Taskbar;
    std::unique_ptr<ExplorerLink> link; // null with --no-explorer
    ExplorerLink::Result result = ExplorerLink::Result::Ok;
    int retries = 0;
    CrashGuard guard;
    UniqueHandle host;     // the process the module was loaded into, to read how it ended
    DWORD hostPid = 0;
    HANDLE wait = nullptr; // Start: a thread-pool wait for that process to end
    HWND notify = nullptr; // where the wait posts kHostEnded
};

// Whether the DWM host must read the settings again: it uses only these.
bool SameLensSettings(const Settings& a, const Settings& b) {
    return a.enabled == b.enabled && a.taskbar == b.taskbar && a.start == b.start && a.flyouts == b.flyouts &&
           a.emojiPanel == b.emojiPanel &&
           a.blur == b.blur && a.refraction == b.refraction;
}

class Controller final : private SettingsWindowOwner {
  public:
    // `startup` is null for test instances: only the normal copy of Lumen Glass
    // offers to start with Windows.
    Controller(HINSTANCE instance, std::wstring configDirectory, bool useShell,
               std::unique_ptr<StartupEntry> startup)
        : instance_(instance), useShell_(useShell), store_(std::move(configDirectory)),
          tray_(instance, IDI_LUMEN_GLASS, kTrayCallback), startup_(std::move(startup)) {
        for (const Surface surface : kAllSurfaces) {
            SurfaceState& state = State(surface);
            state.surface = surface;
            if (useShell) {
                state.link = std::make_unique<ExplorerLink>(PathNextToExecutable(kExplorerModuleFile), surface);
            }
        }
    }

    ~Controller() {
        settingsWindow_.reset();
        for (SurfaceState& state : surfaces_) StopWatching(state);
        StopForegroundHook();
        StopPowerNotice();
        if (hwnd_) DestroyWindow(hwnd_);
        if (classRegistered_) UnregisterClassW(kWindowClass, instance_);
    }

    Controller(const Controller&) = delete;
    Controller& operator=(const Controller&) = delete;

    bool Create(bool openSettings) {
        taskbarCreated_ = RegisterWindowMessageW(L"TaskbarCreated");
        exerciseMessage_ = RegisterWindowMessageW(kExerciseMessage);

        LoadCrashGuards();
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
        // windows receive the "TaskbarCreated" broadcast. Only the normal copy's
        // has the product's name, which a second copy looks for.
        if (!CreateWindowExW(WS_EX_TOOLWINDOW, kWindowClass, startup_ ? kProductName : L"Lumen Glass (test copy)",
                             WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, instance_, this)) {
            return false;
        }
        settingsWindow_ = std::make_unique<SettingsWindow>(instance_, IDI_LUMEN_GLASS,
                                                           static_cast<SettingsWindowOwner&>(*this),
                                                           startup_ != nullptr);
        // When elevated, let Explorer (which is not) still reach us.
        if (taskbarCreated_) ChangeWindowMessageFilterEx(hwnd_, taskbarCreated_, MSGFLT_ALLOW, nullptr);
        for (SurfaceState& state : surfaces_) {
            state.notify = hwnd_;
            if (state.link) state.link->NotifyWhenConnected(hwnd_, kConnected, static_cast<WPARAM>(state.surface));
        }
        // Says when battery saver turns on or off, and once right away.
        powerNotice_ = RegisterPowerSettingNotification(hwnd_, &GUID_POWER_SAVING_STATUS, DEVICE_NOTIFY_WINDOW_HANDLE);
        // Only the normal copy runs the DWM host: there is one per user.
        if (useShell_ && startup_) {
            host_ = std::make_unique<DwmHostLink>(store_.FilePath(), hwnd_, kLensChanged, kHostTimer);
        }

        // A new version in its own folder takes over from the old one.
        if (startup_) startup_->Follow();

        tray_.Show(hwnd_, Tooltip()); // may fail if Explorer is not running yet; retried on TaskbarCreated
        ApplyAll();
        // The very first start: show where everything is, before Windows asks
        // for administrator rights for the refraction.
        if (openSettings || (startup_ && status_ == LoadStatus::CreatedDefault)) OpenSettingsWindow();
        UpdateHost();
        return true;
    }

    // Lets the settings window take Tab, the arrow keys and Esc. For the message loop.
    bool HandleDialogMessage(MSG& msg) {
        HWND window = settingsWindow_ ? settingsWindow_->Window() : nullptr;
        return window && IsDialogMessageW(window, &msg);
    }

  private:
    SurfaceState& State(Surface surface) { return surfaces_[static_cast<size_t>(surface)]; }
    const SurfaceState& State(Surface surface) const { return surfaces_[static_cast<size_t>(surface)]; }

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
            SurfaceState& taskbar = State(Surface::Taskbar);
            CheckHostExit(taskbar);
            taskbar.retries = 0;
            Apply(taskbar);
            return 0;
        }
        if (message == exerciseMessage_ && exerciseMessage_ != 0) {
            ReloadSettings();
            lightTheme_ = ShellUsesLightTheme();
            transparency_ = TransparencyIsOn();
            if (HMENU menu = BuildMenu()) DestroyMenu(menu);
            tray_.ReloadImage();
            // The settings window, every tenth time: making it is slow, and
            // Windows' own font and drawing caches grow for the first few
            // thousand windows a process makes before they level off.
            if (settingsWindow_ && exerciseCount_ % 10 == 0) settingsWindow_->Exercise(settings_, StatusLine());
            (void)SettingsToIniText(DefaultSettingsText(), settings_);
            // Reads (never writes) the startup entry, so the soak test covers that code.
            StartupEntry(ExecutablePath(), std::wstring()).Enabled();
            std::wstring guardText;
            if (ReadTextFile(GuardPath(), guardText)) {
                const IniDocument ini = IniDocument::Parse(guardText);
                for (const Surface surface : kAllSurfaces) CrashGuardFromIni(ini, surface);
            }
            return static_cast<LRESULT>(++exerciseCount_);
        }

        if (message == WM_SETTINGCHANGE && lParam &&
            std::wcscmp(reinterpret_cast<const wchar_t*>(lParam), L"ImmersiveColorSet") == 0) {
            // Light or dark mode may have changed (the glass tint follows
            // it), or Windows' transparency was turned off or on.
            const bool light = ShellUsesLightTheme();
            const bool transparency = TransparencyIsOn();
            if (light != lightTheme_ || transparency != transparency_) {
                lightTheme_ = light;
                transparency_ = transparency;
                ApplyAll();
            }
            return 0;
        }

        switch (message) {
        case kTrayCallback:
            // NOTIFYICON_VERSION_4: the event is in LOWORD(lParam) and the
            // anchor point, in screen coordinates, is in wParam.
            switch (LOWORD(lParam)) {
            case WM_CONTEXTMENU:
                ShowMenu(POINT{GET_X_LPARAM(wParam), GET_Y_LPARAM(wParam)});
                break;
            case NIN_SELECT:
            case NIN_KEYSELECT:
                OpenSettingsWindow();
                break;
            }
            return 0;
        case kHostEnded:
            // A host we loaded the module into ended (only Start is watched
            // this way; Explorer announces its return with TaskbarCreated).
            if (wParam < std::size(surfaces_)) {
                SurfaceState& state = surfaces_[wParam];
                CheckHostExit(state);
                state.retries = 0;
                Apply(state); // the new host may still be starting: retried
            }
            return 0;
        case kConnected:
            if (wParam < std::size(surfaces_)) {
                SurfaceState& state = surfaces_[wParam];
                const auto result = static_cast<ExplorerLink::Result>(lParam);
                if (result == ExplorerLink::Result::Ok || !Wanted(state)) Apply(state);
                else Settle(state, result);
            }
            return 0;
        case kLensChanged:
            // The new lens reaches only effects DWM builds anew: have the
            // glass make its backdrop again.
            lensEpoch_ = !lensEpoch_;
            ApplyAll();
            return 0;
        case WM_DISPLAYCHANGE:
            // The lens follows each display's scale.
            if (host_) host_->Update(LensWanted(settings_));
            return 0;
        case kForegroundChanged:
            if (fileExplorer_.Covers(reinterpret_cast<HWND>(lParam))) {
                fileExplorer_.Refresh();
                fileExplorerTicks_ = kFileExplorerTicks;
                SetTimer(hwnd_, kFileExplorerTimer, kFileExplorerTickMs, nullptr);
            }
            // A sandboxed surface may be out of reach. If the window is that
            // surface's host's, the surface just opened and its host is
            // awake: try again now.
            for (SurfaceState& state : surfaces_) {
                if (!NeedsForegroundHook(state)) continue;
                if (ProcessHasExecutable(static_cast<DWORD>(wParam), HostExecutable(state.surface))) {
                    KillTimer(hwnd_, RetryTimer(state));
                    state.retries = 0;
                    Apply(state);
                } else if (state.surface == Surface::EmojiPanel && state.retries >= kMaxRetries) {
                    // Its host may start long after sign-in, and its window
                    // never comes to the front: look once per new window.
                    Apply(state);
                }
            }
            return 0;
        case WM_POWERBROADCAST: {
            const auto* setting = reinterpret_cast<const POWERBROADCAST_SETTING*>(lParam);
            if (wParam != PBT_POWERSETTINGCHANGE || !setting ||
                !IsEqualGUID(setting->PowerSetting, GUID_POWER_SAVING_STATUS)) {
                return TRUE;
            }
            const bool saver = BatterySaverIsOn();
            if (saver != batterySaver_) {
                batterySaver_ = saver;
                ApplyAll();
            }
            return TRUE;
        }
        case WM_COMMAND:
            // The menu runs its commands directly; this lets tests run them too.
            if (HIWORD(wParam) == 0 && lParam == 0) RunCommand(LOWORD(wParam));
            return 0;
        case WM_TIMER:
            if (wParam == kHostTimer && host_) {
                host_->OnTimer();
                ShowStatus();
            } else if (wParam == kSaveTimer) {
                SaveSettings();
            } else if (wParam == kFileExplorerTimer) {
                fileExplorer_.Refresh();
                if (--fileExplorerTicks_ <= 0) KillTimer(hwnd_, kFileExplorerTimer);
            } else if (wParam >= kRetryTimerBase && wParam < kRetryTimerBase + std::size(surfaces_)) {
                KillTimer(hwnd_, wParam);
                Apply(surfaces_[wParam - kRetryTimerBase]);
            }
            return 0;
        case WM_CLOSE:
            DestroyWindow(hwnd_);
            return 0;
        case WM_DESTROY:
            SaveSettings(); // a change made in the window just before quitting
            if (settingsWindow_) settingsWindow_->Close();
            for (SurfaceState& state : surfaces_) {
                KillTimer(hwnd_, RetryTimer(state));
                StopWatching(state);
                if (state.link) state.link->Restore(); // leave the shell as Windows draws it
            }
            fileExplorer_.Set(false);
            StopForegroundHook();
            StopPowerNotice();
            if (host_) host_->Stop(); // the host pauses the lens: DWM draws its own blur again
            tray_.Hide();
            PostQuitMessage(kExitOk);
            return 0;
        }
        return DefWindowProcW(hwnd_, message, wParam, lParam);
    }

    static UINT_PTR RetryTimer(const SurfaceState& state) {
        return kRetryTimerBase + static_cast<UINT_PTR>(state.surface);
    }

    void ReloadSettings() {
        const LoadResult result = store_.Load();
        settings_ = result.settings;
        status_ = result.status;
        saveFailed_ = false;
        if (hwnd_) {
            ApplyAll();
            UpdateHost();
        }
        if (settingsWindow_) settingsWindow_->SetSettings(settings_);
        ShowStatus();
    }

    // Starts the DWM host or has it read the settings again; it sets the
    // lens event once it has, and the glass is then made again (kLensChanged).
    void UpdateHost() {
        hostSettings_ = settings_;
        if (!host_) return;
        host_->Update(LensWanted(settings_));
        ShowStatus();
    }

    // --- Settings window ---------------------------------------------------

    void OpenSettingsWindow() {
        if (settingsWindow_) settingsWindow_->Show(settings_, StatusLine());
    }

    // The glass follows at once; the file is written once the slider rests.
    void SettingsEdited(const Settings& settings) override {
        settings_ = Sanitize(settings);
        ApplyAll();
        if (hwnd_) SetTimer(hwnd_, kSaveTimer, kSaveDelayMs, nullptr);
    }

    // Writes a pending change from the settings window, keeping the rest of
    // the file as the user wrote it. The DWM host reads the file, so it is
    // told only afterwards, and only when something it uses changed.
    void SaveSettings() {
        if (!hwnd_ || !KillTimer(hwnd_, kSaveTimer)) return; // nothing pending
        std::wstring text;
        if (!ReadTextFile(store_.FilePath(), text)) text.clear();
        const std::wstring updated = SettingsToIniText(text, settings_);
        saveFailed_ = updated != text && !WriteTextFileAtomically(store_.FilePath(), updated);
        if (!saveFailed_) status_ = LoadStatus::Loaded;
        if (!SameLensSettings(hostSettings_, settings_)) UpdateHost();
        ShowStatus();
    }

    bool StartsWithWindows() const override { return startup_ && startup_->Enabled(); }

    bool SetStartsWithWindows(bool enabled) override {
        return startup_ && (startup_->Enabled() == enabled || startup_->SetEnabled(enabled));
    }

    void OpenSettingsFile() override {
        SaveSettings();
        ReloadSettings(); // writes the default file if it was deleted
        const std::wstring& path = store_.FilePath();
        const auto opened = reinterpret_cast<INT_PTR>(
            ShellExecuteW(hwnd_, nullptr, path.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
        if (opened > 32) return;
        // No program is registered for .ini files: fall back to Notepad.
        const std::wstring quoted = L"\"" + path + L"\"";
        ShellExecuteW(hwnd_, nullptr, L"notepad.exe", quoted.c_str(), nullptr, SW_SHOWNORMAL);
    }

    // The tooltip goes to the tray icon, and all but its first line (the
    // product and version) under the settings window's title.
    void ShowStatus() {
        tray_.SetTooltip(Tooltip());
        if (settingsWindow_) settingsWindow_->SetStatus(StatusLine());
    }

    std::wstring StatusLine() const {
        std::wstring text = Tooltip();
        const size_t newline = text.find(L'\n');
        text = newline == std::wstring::npos ? std::wstring() : text.substr(newline + 1);
        for (size_t at = text.find(L'\n'); at != std::wstring::npos; at = text.find(L'\n', at)) {
            text.replace(at, 1, L"; ");
        }
        return text;
    }

    bool SurfaceSetting(Surface surface) const {
        switch (surface) {
        case Surface::Taskbar:
            return settings_.taskbar;
        case Surface::Start:
            return settings_.start;
        case Surface::QuickSettings:
        case Surface::Notifications:
            return settings_.flyouts;
        case Surface::EmojiPanel:
            return settings_.emojiPanel;
        }
        return false;
    }

    // Glass steps aside when Windows drops its own transparency.
    bool Paused() const { return batterySaver_ || !transparency_; }

    // The crash guard keeps the module out of a surface once it turned off.
    bool Wanted(const SurfaceState& state) const {
        return settings_.enabled && !Paused() && SurfaceSetting(state.surface) && !state.guard.off;
    }

    void ApplyAll() {
        for (SurfaceState& state : surfaces_) {
            state.retries = 0;
            Apply(state);
        }
        // Test copies (--no-explorer) leave the user's windows alone.
        fileExplorer_.Set(useShell_ && settings_.enabled && settings_.fileExplorer && !Paused());
        UpdateForegroundHook();
        ShowStatus();
    }

    // Brings one surface in line with the settings. Its process may still be
    // starting (after sign-in or a restart), so failures are retried a few
    // times, two seconds apart. Nothing runs once it worked or gave up.
    void Apply(SurfaceState& state) {
        if (!state.link || !hwnd_) return;
        if (Wanted(state)) {
            GlassLook look = LookFromSettings(settings_, lightTheme_);
            look.lensEpoch = lensEpoch_;
            const ExplorerLink::Result result = state.link->Apply(true, &look);
            if (result == ExplorerLink::Result::Ok) Watch(state);
            Settle(state, result);
        } else {
            state.link->Restore();
            StopWatching(state); // an idle module is not watched
            Settle(state, ExplorerLink::Result::Ok);
        }
    }

    // Takes in how reaching a surface went, and tries again later if that may help.
    void Settle(SurfaceState& state, ExplorerLink::Result result) {
        state.result = result;
        const bool transient = state.result == ExplorerLink::Result::NoHost ||
                               state.result == ExplorerLink::Result::Asleep ||
                               state.result == ExplorerLink::Result::LoadFailed ||
                               state.result == ExplorerLink::Result::NotResponding;
        if (transient && state.retries < kMaxRetries) {
            ++state.retries;
            SetTimer(hwnd_, RetryTimer(state), 2000, nullptr);
        }
        UpdateForegroundHook();
        ShowStatus();
    }

    // Windows suspends a sandboxed host (the notification center's) while
    // its surface is closed, and a suspended host cannot take the module. The
    // emoji panel's host may not be running yet.
    bool NeedsForegroundHook(const SurfaceState& state) const {
        return state.link && (HostIsSandboxed(state.surface) || state.surface == Surface::EmojiPanel) && Wanted(state) &&
               state.result != ExplorerLink::Result::Ok;
    }

    // Watches which window comes to the front (see kForegroundChanged) while
    // such a surface is wanted but out of reach, or File Explorer's windows
    // have glass, which new ones need too. The hook exists only then.
    void UpdateForegroundHook() {
        bool needed = fileExplorer_.On();
        for (const SurfaceState& state : surfaces_) needed = needed || NeedsForegroundHook(state);
        if (needed && !foregroundHook_ && hwnd_) {
            g_foregroundNotify = hwnd_;
            foregroundHook_ = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr,
                                              &OnForeground, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        } else if (!needed) {
            StopForegroundHook();
        }
    }

    void StopForegroundHook() {
        if (foregroundHook_) UnhookWinEvent(foregroundHook_);
        foregroundHook_ = nullptr;
        g_foregroundNotify = nullptr;
    }

    void StopPowerNotice() {
        if (powerNotice_) UnregisterPowerSettingNotification(powerNotice_);
        powerNotice_ = nullptr;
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
        if (batterySaver_) return text + L"Paused while battery saver is on";
        if (!transparency_) return text + L"Paused: Windows' transparency effects are off";
        std::vector<std::wstring> problems;
        if (saveFailed_) problems.push_back(L"Settings could not be saved");
        for (const SurfaceState& state : surfaces_) {
            if (!state.link || !SurfaceSetting(state.surface)) continue;
            const std::wstring title = SurfaceTitle(state.surface);
            if (state.guard.off) {
                problems.push_back(title + L" glass off: it crashed twice");
            } else if (state.result != ExplorerLink::Result::Ok && state.result != ExplorerLink::Result::Asleep &&
                       state.result != ExplorerLink::Result::Connecting) {
                problems.push_back(title + L": " + ExplorerLink::Describe(state.result));
            }
        }
        if (host_ && LensWanted(settings_)) {
            const DwmHostLink::Status host = host_->status();
            if (host != DwmHostLink::Status::Running && host != DwmHostLink::Status::Starting) {
                problems.push_back(std::wstring(L"Refraction ") + DwmHostLink::Describe(host));
            }
        }
        if (problems.empty()) return text + L"On";
        for (size_t i = 0; i < problems.size(); ++i) text += (i ? L"\n" : L"") + problems[i];
        return text; // the tray cuts it at 127 characters
    }

    HMENU BuildMenu() const {
        HMENU menu = CreatePopupMenu();
        if (!menu) return nullptr;
        AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L"Lumen Glass " LUMEN_VERSION_WSTRING);
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, kMenuSettings, L"Settings");
        SetMenuDefaultItem(menu, kMenuSettings, FALSE);
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        bool retries = false;
        for (const SurfaceState& state : surfaces_) {
            if (!state.link || !state.guard.off) continue;
            AppendMenuW(menu, MF_STRING, kMenuRetryFirst + static_cast<UINT>(state.surface),
                        RetryLabel(state.surface).c_str());
            retries = true;
        }
        if (retries) AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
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
        if (command >= kMenuRetryFirst && command < kMenuRetryEnd) {
            Retry(surfaces_[command - kMenuRetryFirst]);
            return;
        }
        switch (command) {
        case kMenuSettings:
            OpenSettingsWindow();
            break;
        case kMenuOpenSettings:
            OpenSettingsFile();
            break;
        case kMenuReload:
            if (host_) host_->AllowPrompt(); // asks for administrator rights again if they were refused
            SaveSettings();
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
        }
    }

    // --- Crash guard (core/crash_guard) -----------------------------------

    std::wstring GuardPath() const { return store_.Directory() + L"\\safety.ini"; }

    void LoadCrashGuards() {
        std::wstring text;
        const IniDocument ini = IniDocument::Parse(ReadTextFile(GuardPath(), text) ? text : std::wstring());
        bool changed = false;
        for (SurfaceState& state : surfaces_) {
            state.guard = CrashGuardFromIni(ini, state.surface);
            changed = ForgetAfterUpdate(state.guard, WindowsBuild(), LUMEN_VERSION_WSTRING) || changed;
        }
        if (changed) SaveCrashGuards();
    }

    void SaveCrashGuards() const {
        // On failure the state lasts this session.
        CrashGuards guards;
        for (size_t i = 0; i < kSurfaceCount; ++i) guards[i] = surfaces_[i].guard;
        WriteTextFileAtomically(GuardPath(), CrashGuardsToIni(guards));
    }

    static void CALLBACK OnHostEnded(void* context, BOOLEAN) {
        const auto* state = static_cast<const SurfaceState*>(context);
        PostMessageW(state->notify, kHostEnded, static_cast<WPARAM>(state->surface), 0);
    }

    // Keeps a handle to the process the module runs in, to read how it ended.
    // Explorer is checked when the taskbar comes back (TaskbarCreated). The
    // Start menu's host has no such signal, so a thread-pool wait, which costs
    // nothing until it fires, says when it ends.
    void Watch(SurfaceState& state) {
        const DWORD pid = state.link->HostProcessId();
        if (!pid || (state.host && pid == state.hostPid)) return;
        StopWatching(state);
        state.host.Reset(OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
        if (!state.host) return;
        state.hostPid = pid;
        if (state.surface != Surface::Taskbar &&
            !RegisterWaitForSingleObject(&state.wait, state.host.Get(), &Controller::OnHostEnded, &state, INFINITE,
                                         WT_EXECUTEONLYONCE)) {
            state.wait = nullptr;
        }
    }

    static void StopWatching(SurfaceState& state) {
        // INVALID_HANDLE_VALUE: waits for a running callback, so it never sees freed state.
        if (state.wait) UnregisterWaitEx(state.wait, INVALID_HANDLE_VALUE);
        state.wait = nullptr;
        state.host.Reset();
        state.hostPid = 0;
    }

    // The surface's host may have ended. If it crashed, counts it; two close
    // together turn that surface's glass off.
    void CheckHostExit(SurfaceState& state) {
        if (!state.host || WaitForSingleObject(state.host.Get(), 0) != WAIT_OBJECT_0) return;
        DWORD exitCode = 0;
        const bool known = GetExitCodeProcess(state.host.Get(), &exitCode) != FALSE;
        StopWatching(state);
        if (!known) return;
        const ExitVerdict verdict = RecordHostExit(state.guard, exitCode, NowSeconds(), WindowsBuild(),
                                                   LUMEN_VERSION_WSTRING);
        if (verdict == ExitVerdict::Ignored) return;
        SaveCrashGuards();
        if (verdict != ExitVerdict::TurnedOff) return;
        // For example: "Explorer stopped unexpectedly twice while Lumen Glass was
        // running, so the taskbar glass is off. To try again, choose "Turn
        // taskbar glass back on" in the menu."
        const std::wstring title = std::wstring(SurfaceTitle(state.surface)) + L" glass turned off";
        const std::wstring text = std::wstring(HostInSentence(state.surface)) +
                                  L" stopped unexpectedly twice while Lumen Glass was running, so the " +
                                  SurfaceInSentence(state.surface) + L" glass is off. To try again, choose \"" +
                                  RetryLabel(state.surface) + L"\" in the menu.";
        tray_.Notify(title.c_str(), text.c_str());
    }

    void Retry(SurfaceState& state) {
        state.guard = CrashGuard{};
        SaveCrashGuards();
        state.retries = 0;
        Apply(state);
    }

    void ToggleStartWithWindows() {
        if (!startup_) return;
        if (!startup_->SetEnabled(!startup_->Enabled())) {
            MessageBoxW(hwnd_, L"Lumen Glass could not change whether it starts with Windows.", kProductName,
                        MB_OK | MB_ICONWARNING);
        }
        if (settingsWindow_) settingsWindow_->SetSettings(settings_); // shows the new state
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
    bool useShell_;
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
    std::unique_ptr<StartupEntry> startup_; // null for test instances
    bool lightTheme_ = ShellUsesLightTheme();
    bool transparency_ = TransparencyIsOn();
    bool batterySaver_ = BatterySaverIsOn();
    HPOWERNOTIFY powerNotice_ = nullptr;
    FileExplorerGlass fileExplorer_;
    int fileExplorerTicks_ = 0; // left of kFileExplorerTimer
    SurfaceState surfaces_[std::size(kAllSurfaces)]; // indexed by Surface
    std::unique_ptr<DwmHostLink> host_;              // the normal copy's, once the window exists
    bool lensEpoch_ = false;                         // flipped each time the lens in DWM changes
    HWINEVENTHOOK foregroundHook_ = nullptr;         // see UpdateForegroundHook
    std::unique_ptr<SettingsWindow> settingsWindow_; // the window itself exists only while open
    Settings hostSettings_;                          // the settings the DWM host last read
    bool saveFailed_ = false;                        // the window's last change could not be written
};

// --dump-<part>.
int DumpTree(Surface surface) {
    ExplorerLink link(PathNextToExecutable(kExplorerModuleFile), surface);
    const ExplorerLink::Result result = link.DumpTree();
    const std::wstring name = SurfaceName(surface);
    if (result == ExplorerLink::Result::Ok) {
        wchar_t temp[MAX_PATH + 1]{};
        GetTempPathW(MAX_PATH + 1, temp);
        Report(std::wstring(L"The element tree is being written to ") + temp + L"LumenGlass\\" + name +
                   L"-tree.txt",
               false);
        return kExitOk;
    }
    Report(L"Could not dump the " + name + L" tree: " + ExplorerLink::Describe(result), true);
    return kExitStartupFailed;
}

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
    if (parsed.value.dump) return DumpTree(*parsed.value.dump);
    if (parsed.value.unload) {
        return UnloadFromShell(kWindowClass, kProductName, kMenuQuit) ? kExitOk : kExitStillLoaded;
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
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        // Started again while running (a shortcut, the Start menu): show the
        // settings of the copy that runs.
        if (parsed.value.instance == L"default") {
            if (HWND running = FindWindowW(kWindowClass, kProductName)) {
                DWORD pid = 0;
                GetWindowThreadProcessId(running, &pid);
                AllowSetForegroundWindow(pid);
                PostMessageW(running, WM_COMMAND, kMenuSettings, 0);
            }
        }
        return kExitAlreadyRunning;
    }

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
        if (controller.Create(parsed.value.openSettings)) {
            MSG msg;
            BOOL got;
            while ((got = GetMessageW(&msg, nullptr, 0, 0)) > 0) {
                if (controller.HandleDialogMessage(msg)) continue;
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
