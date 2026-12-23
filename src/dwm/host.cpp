// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// lumen-dwm-host.exe: loads lumen-dwm.dll into dwm.exe and keeps it there
// (see docs/DWM.md). It runs elevated. It copies the module into a folder
// only administrators can change, checks which builds of DWM's DLLs are
// installed, loads and starts the module, and then waits: when DWM ends it
// counts crashes, and loads the module again into the new DWM unless the
// crash guard says stop.
//
//   lumen-dwm-host [--settings <file>]          load the module and keep it loaded
//   lumen-dwm-host --once [--settings <file>]   load it, then exit
//   lumen-dwm-host --stop     ask a running host to stop (needs no elevation)
//   lumen-dwm-host --reload   ask it to read the settings again (needs no elevation)
//   lumen-dwm-host --install --settings <file>   set up the task that starts it, and start it
//   lumen-dwm-host --uninstall [--purge]         stop it and remove the task and its copy (and the folder)
//
// Lumen Glass starts the host through a scheduled task, set up once with
// --install (the one time it asks for administrator rights): the task runs
// a copy of the host in %ProgramData%\LumenGlass with the user's highest
// rights, and the user may start it without a prompt. After each change to
// the lens the host sets an event, so Lumen Glass can have the taskbar make
// its glass again (DWM only takes a new lens into effects it builds anew).
//
// With --settings, the host also turns the lens on or off as that settings
// file says. It reads the file and the displays' scales, finds the lens's
// place in this build of dwmcore.dll from Microsoft's symbols (downloaded
// once per build into %ProgramData%\LumenGlass\symbols) and hands the module
// the plan. DWM takes the lens only into effects it builds while the lens is
// in, so the first time the lens is to bend in a DWM that ran before, the
// host restarts DWM (the screen goes dark for a moment) and catches the new
// one as it starts. Off pauses the lens, which then draws DWM's own blur; so
// does stopping the host. Without --settings, it only loads the module.
//
// It writes what it does to %ProgramData%\LumenGlass\dwm-host.log.

#include <windows.h>
#include <objbase.h>
#include <sddl.h>
#include <shellapi.h>
#include <shellscalingapi.h>

#include <algorithm>
#include <cstring>
#include <cwchar>
#include <optional>
#include <string>
#include <vector>

#include "controller/settings_store.h"
#include "core/crash_guard.h"
#include "core/host_task.h"
#include "core/lens_plan.h"
#include "core/settings.h"
#include "core/text.h"
#include "dwm/injector.h"
#include "dwm/lens_setup.h"
#include "version.h"
#include "win/scheduled_task.h"
#include "win/system_info.h"
#include "win/unique_handle.h"

namespace lumen::dwm {

namespace {

constexpr wchar_t kInstanceName[] = L"Local\\LumenGlassDwmHost";
constexpr const wchar_t* kStopEventName = kHostStopEvent;
constexpr const wchar_t* kReloadEventName = kHostReloadEvent;
constexpr const wchar_t* kLensEventName = kHostLensEvent;
constexpr DWORD kStopWaitMs = 20'000; // for a running host to stop, when installing
constexpr wchar_t kGuardSection[] = L"DWM";
constexpr LONGLONG kMaxLogBytes = 256 * 1024;
constexpr DWORD kDwmWaitMs = 60'000;    // for a new dwm.exe to appear and load its DLLs
constexpr DWORD kPollMs = 500;          // how often to look for dwm.exe
constexpr DWORD kCatchPollMs = 10;      // and when one has just ended, to catch the next as it starts
constexpr ULONGLONG kRestartGapMs = 5 * 60'000; // the least time between two restarts of DWM for the lens
// The exit code DWM gets when the host restarts it: not a crash.
constexpr UINT kRestartExitCode = 0x4C470001;

// Exit codes, also documented in docs/DWM.md.
enum Exit : int {
    kExitOk = 0,
    kExitError = 1,
    kExitUsage = 2,
    kExitGuardOff = 3,  // the crash guard turned the renderer off
    kExitWrongBuild = 4, // DWM's DLLs are not the builds prepared for: nothing done
    kExitNotElevated = 5,
    kExitAlreadyRunning = 6,
    kExitTaskFailed = 7, // the scheduled task could not be set up, started or removed
};

std::wstring g_folder; // %ProgramData%\LumenGlass, once secured

void Log(const std::wstring& text) {
    if (g_folder.empty()) return;
    const std::wstring path = g_folder + L"\\dwm-host.log";
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data) &&
        ((LONGLONG{data.nFileSizeHigh} << 32) | data.nFileSizeLow) > kMaxLogBytes) {
        MoveFileExW(path.c_str(), (path + L".old").c_str(), MOVEFILE_REPLACE_EXISTING);
    }
    UniqueHandle file(CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS,
                                  FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!file) return;
    SYSTEMTIME now{};
    GetLocalTime(&now);
    wchar_t stamp[32]{};
    swprintf_s(stamp, L"%04u-%02u-%02u %02u:%02u:%02u ", now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute,
               now.wSecond);
    const std::string line = WideToUtf8(stamp + text + L"\r\n");
    DWORD written = 0;
    WriteFile(file.Get(), line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
}

std::wstring GuardPath() { return g_folder + L"\\dwm-safety.ini"; }

CrashGuard LoadGuard() {
    DWORD ignored = 0;
    std::wstring text;
    UniqueHandle file(CreateFileW(GuardPath().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                  FILE_ATTRIBUTE_NORMAL, nullptr));
    LARGE_INTEGER size{};
    if (file && GetFileSizeEx(file.Get(), &size) && size.QuadPart > 0 && size.QuadPart < 64 * 1024) {
        std::string bytes(static_cast<size_t>(size.QuadPart), '\0');
        if (ReadFile(file.Get(), bytes.data(), static_cast<DWORD>(bytes.size()), &ignored, nullptr)) {
            text = Utf8ToWide(bytes);
        }
    }
    return CrashGuardFromIniSection(IniDocument::Parse(text), kGuardSection);
}

void SaveGuard(const CrashGuard& guard) {
    const std::string bytes = WideToUtf8(L"; Written by Lumen Glass: the crash guard of its DWM renderer.\r\n"
                                         L"; Delete this file to reset it.\r\n" +
                                         CrashGuardToIniSection(kGuardSection, guard));
    const std::wstring temporary = GuardPath() + L".new";
    UniqueHandle file(
        CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
    DWORD written = 0;
    const bool ok = file && WriteFile(file.Get(), bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) &&
                    written == bytes.size();
    file.Reset();
    if (!ok || !MoveFileExW(temporary.c_str(), GuardPath().c_str(), MOVEFILE_REPLACE_EXISTING)) {
        Log(L"cannot save the crash guard (error " + std::to_wstring(GetLastError()) + L")");
    }
}

std::wstring OwnFolder() {
    std::vector<wchar_t> path(MAX_PATH);
    for (;;) {
        const DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
        if (length == 0) return {};
        if (length < path.size()) {
            std::wstring text(path.data(), length);
            return text.substr(0, text.find_last_of(L'\\'));
        }
        path.resize(path.size() * 2);
    }
}

// Waits until this session's dwm.exe runs with udwm.dll and dwmcore.dll
// loaded, looking every `pollMs`. Returns its id, or 0 when stopped or after
// kDwmWaitMs.
DWORD WaitForDwm(HANDLE stop, DWORD pollMs) {
    const ULONGLONG deadline = GetTickCount64() + kDwmWaitMs;
    while (GetTickCount64() < deadline) {
        const DWORD pid = FindDwm();
        bool ready = pid != 0;
        for (const wchar_t* name : kExpectedModuleNames) ready = ready && FindRemoteModule(pid, name) != 0;
        if (ready) return pid;
        if (stop && WaitForSingleObject(stop, pollMs) == WAIT_OBJECT_0) return 0;
        if (!stop) Sleep(pollMs);
    }
    return 0;
}

// The stop, reload and lens events: anyone signed in at this PC may set and
// wait for them, so the controller can stop the host, have it read the
// settings again, and learn when the lens changed, without elevation.
UniqueHandle CreateSharedEvent(const wchar_t* name, bool manualReset) {
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    // SYSTEM and Administrators: all; interactive users: set and wait (0x100002).
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
            L"D:(A;;GA;;;SY)(A;;GA;;;BA)(A;;0x100002;;;IU)S:(ML;;NW;;;ME)", SDDL_REVISION_1, &descriptor, nullptr)) {
        return {};
    }
    SECURITY_ATTRIBUTES attributes{sizeof(attributes), descriptor, FALSE};
    UniqueHandle event(CreateEventW(&attributes, manualReset, FALSE, name));
    LocalFree(descriptor);
    return event;
}

int Signal(const wchar_t* name) {
    UniqueHandle event(OpenEventW(EVENT_MODIFY_STATE, FALSE, name));
    if (!event) return kExitError; // no host running
    return SetEvent(event.Get()) ? kExitOk : kExitError;
}

// Each display's scale (1.0 at 96 DPI), the primary display's first.
std::vector<float> DisplayScales() {
    std::vector<float> scales;
    EnumDisplayMonitors(
        nullptr, nullptr,
        [](HMONITOR monitor, HDC, RECT*, LPARAM data) -> BOOL {
            auto& list = *reinterpret_cast<std::vector<float>*>(data);
            UINT dpiX = 0;
            UINT dpiY = 0;
            if (FAILED(GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpiX, &dpiY)) || dpiX == 0) return TRUE;
            const float scale = static_cast<float>(dpiX) / 96.0f;
            MONITORINFO info{sizeof(info)};
            const bool primary = GetMonitorInfoW(monitor, &info) && (info.dwFlags & MONITORINFOF_PRIMARY);
            list.insert(primary ? list.begin() : list.end(), scale);
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&scales));
    return scales;
}

// The lens: what the settings file asks for, and where it goes in DWM.
class LensControl {
  public:
    explicit LensControl(std::wstring settingsPath) : settingsPath_(std::move(settingsPath)) {}

    bool Wanted() const { return !settingsPath_.empty(); }

    // Reads the settings and the displays again and makes `handshake` say
    // what the module should do now. Returns false if that is what it said
    // before.
    bool Update(Handshake& handshake) {
        if (!Wanted()) return false;
        std::wstring text;
        if (!ReadTextFile(settingsPath_, text)) Log(L"cannot read " + settingsPath_ + L": the default settings apply");
        const LensPlan plan = PlanLens(SettingsFromIni(IniDocument::Parse(text)), DisplayScales());
        if (!plan.ranges.empty() && !setup_) {
            std::wstring error;
            setup_ = PrepareLens(g_folder + L"\\symbols", error);
            if (!setup_) Log(L"the lens stays off: " + error);
        }
        const Handshake before = handshake;
        if (setup_) {
            ApplyLens(handshake, *setup_, plan);
        } else {
            RemoveLens(handshake);
        }
        LogPlan(handshake);
        return std::memcmp(&before, &handshake, sizeof(handshake)) != 0;
    }

  private:
    static void LogPlan(const Handshake& handshake) {
        const Lens& lens = handshake.lens;
        if (handshake.mode != Mode::Probe) {
            Log(L"lens: off");
            return;
        }
        if (!LensBends(handshake)) {
            Log(L"lens: paused (in DWM, bending nothing)");
            return;
        }
        std::wstring ranges;
        for (const LensKernel& kernel : lens.kernels) {
            if (kernel.to <= 0.0f) continue;
            wchar_t range[48]{};
            swprintf_s(range, L"%ls%.3f to %.3f", ranges.empty() ? L"" : L", ", kernel.from, kernel.to);
            ranges += range;
        }
        wchar_t shape[96]{};
        swprintf_s(shape, L"; band %.1f, bend %.1f, radius %.1f texels, dispersion %.2f", lens.band, lens.bend,
                   lens.radius, lens.dispersion);
        Log(L"lens: on, for blurs of sigma " + ranges + shape);
    }

    std::wstring settingsPath_;
    std::optional<LensSetup> setup_;
};

// Stops the lens bending in the module in `pid`, when the host ends. The
// lens is paused, not taken out: DWM keeps the lens kernels it was given, and
// the module clears its marks from their constants as DWM draws them, so
// they draw DWM's own blur. They go when DWM restarts.
void PauseLens(DWORD pid, const std::wstring& module, Handshake handshake) {
    if (!LensBends(handshake) || !pid || !FindRemoteModule(pid, module)) return;
    for (LensKernel& kernel : handshake.lens.kernels) kernel = {};
    Log(L"lens paused: " + Describe(LoadAndStart(pid, module, handshake)));
}

int Run(bool once, const std::wstring& settingsPath) {
    if (!IsElevated()) return kExitNotElevated;
    UniqueHandle instance(CreateMutexW(nullptr, FALSE, kInstanceName));
    if (!instance || GetLastError() == ERROR_ALREADY_EXISTS) return kExitAlreadyRunning;

    std::wstring error;
    g_folder = SecureDataFolder(error);
    if (g_folder.empty()) return kExitError;
    Log(std::wstring(L"host ") + LUMEN_VERSION_WSTRING + L" started" + (once ? L" (once)" : L"") +
        L" on Windows " + WindowsBuild());

    const std::wstring build = WindowsBuild();
    CrashGuard guard = LoadGuard();
    if (ForgetAfterUpdate(guard, build, LUMEN_VERSION_WSTRING)) {
        Log(L"Windows or Lumen Glass was updated: the crash guard starts over");
        SaveGuard(guard);
    }
    if (guard.off) {
        Log(L"the crash guard has turned the renderer off; delete dwm-safety.ini to try again");
        return kExitGuardOff;
    }

    Handshake handshake;
    if (!EnableDebugPrivilege()) {
        Log(L"cannot use the debug privilege");
        return kExitError;
    }
    if (!ReadExpectedModules(handshake, error)) {
        Log(error);
        return kExitError;
    }
    const std::wstring module = InstallModule(OwnFolder() + L"\\lumen-dwm.dll", g_folder, error);
    if (module.empty()) {
        Log(error);
        return kExitError;
    }

    UniqueHandle stop = once ? UniqueHandle() : CreateSharedEvent(kStopEventName, true);
    if (!once && !stop) {
        Log(L"cannot create the stop event");
        return kExitError;
    }
    // A stop for an earlier host is not for this one.
    if (stop) ResetEvent(stop.Get());
    LensControl lens(settingsPath);
    UniqueHandle reload = once || !lens.Wanted() ? UniqueHandle() : CreateSharedEvent(kReloadEventName, false);
    UniqueHandle lensEvent = once || !lens.Wanted() ? UniqueHandle() : CreateSharedEvent(kLensEventName, false);
    if (!once && lens.Wanted() && (!reload || !lensEvent)) {
        Log(L"cannot create the reload and lens events");
        return kExitError;
    }
    // Tells the controller the module has (or no longer has) a new lens.
    const auto lensChanged = [&] {
        if (lensEvent) SetEvent(lensEvent.Get());
    };

    // The lens reaches only the effects DWM builds while its kernels are in:
    // DWM keeps the kernel it was given when it built an effect. So when the
    // lens is to bend in a DWM that ran before the module was in, the host
    // restarts DWM, once, and puts the module into the new one as it starts.
    bool caught = false;          // this DWM was caught as it started
    ULONGLONG lastRestart = 0;    // when the host last restarted DWM, if it did
    for (;;) {
        // A DWM that has just ended is replaced within a second or two: look
        // for the new one often, to be in before it builds its effects.
        const DWORD pid = WaitForDwm(stop.Get(), caught ? kCatchPollMs : kPollMs);
        if (!pid) {
            if (stop && WaitForSingleObject(stop.Get(), 0) == WAIT_OBJECT_0) break;
            Log(L"dwm.exe did not start");
            return kExitError;
        }
        // Opened first, so its end is seen even if it ends during the load.
        UniqueHandle dwm(OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_TERMINATE, FALSE, pid));
        bool restarting = false;
        const auto restart = [&](const wchar_t* why) {
            if (!dwm || (lastRestart && GetTickCount64() - lastRestart < kRestartGapMs)) return false;
            Log(std::wstring(L"restarting DWM, ") + why);
            lastRestart = GetTickCount64();
            restarting = TerminateProcess(dwm.Get(), kRestartExitCode) != FALSE;
            if (!restarting) Log(L"cannot restart DWM (error " + std::to_wstring(GetLastError()) + L")");
            return restarting;
        };

        // The displays may have changed with DWM.
        lens.Update(handshake);
        const LoadOutcome outcome = LoadAndStart(pid, module, handshake);
        Log(L"dwm.exe " + std::to_wstring(pid) + L": " + Describe(outcome));
        // A module of an earlier version, paused in this DWM, still watches
        // what this one would: a new DWM has none.
        const bool startAgain = !once && !caught && outcome.failed == LoadStep::None &&
                                outcome.start == static_cast<uint32_t>(StartResult::BadWatch) &&
                                restart(L"because what it holds of an earlier module is in the way");
        if (!outcome.Ok() && !startAgain) {
            return outcome.start == static_cast<uint32_t>(StartResult::WrongBuild) ? kExitWrongBuild : kExitError;
        }
        if (once) return kExitOk;
        lensChanged();
        if (!dwm) {
            Log(L"cannot watch dwm.exe (error " + std::to_wstring(GetLastError()) + L")");
            PauseLens(pid, module, handshake);
            return kExitError;
        }
        // Whether the lens kernels have been in since this DWM started.
        bool inFromStart = caught && handshake.mode == Mode::Probe;
        const auto restartIfNeeded = [&] {
            if (restarting || !LensBends(handshake) || inFromStart) return;
            if (!restart(L"so that the lens reaches what it already draws")) {
                Log(L"the lens shows on what DWM draws anew; DWM was restarted only a moment ago");
            }
        };
        restartIfNeeded();

        // Until DWM ends or the host is told to stop, read the settings again
        // when asked to.
        const HANDLE waits[] = {stop.Get(), dwm.Get(), reload.Get()};
        DWORD woke = 0;
        while ((woke = WaitForMultipleObjects(reload ? 3 : 2, waits, FALSE, INFINITE)) == WAIT_OBJECT_0 + 2) {
            if (!lens.Update(handshake)) continue;
            Log(L"dwm.exe " + std::to_wstring(pid) + L": " + Describe(LoadAndStart(pid, module, handshake)));
            if (handshake.mode != Mode::Probe) inFromStart = false;
            lensChanged();
            restartIfNeeded();
        }
        if (woke == WAIT_OBJECT_0) {
            PauseLens(pid, module, handshake);
            lensChanged();
            break;
        }
        if (woke != WAIT_OBJECT_0 + 1) {
            Log(L"cannot wait (error " + std::to_wstring(GetLastError()) + L")");
            PauseLens(pid, module, handshake);
            return kExitError;
        }
        DWORD exitCode = 0;
        GetExitCodeProcess(dwm.Get(), &exitCode);
        wchar_t code[16]{};
        swprintf_s(code, L"0x%08X", exitCode);
        if (restarting && exitCode == kRestartExitCode) {
            Log(L"dwm.exe ended: restarted by the host");
        } else {
            const ExitVerdict verdict = RecordHostExit(guard, exitCode, NowSeconds(), build, LUMEN_VERSION_WSTRING);
            if (verdict == ExitVerdict::Ignored) {
                Log(std::wstring(L"dwm.exe ended (") + code + L"), not a crash");
            } else {
                SaveGuard(guard);
                Log(std::wstring(L"dwm.exe crashed (") + code + L"), crash " + std::to_wstring(guard.crashes) +
                    L" within 15 minutes");
            }
            if (verdict == ExitVerdict::TurnedOff) {
                Log(L"two DWM crashes close together: the renderer is turned off");
                return kExitGuardOff;
            }
        }
        caught = true;
    }
    Log(L"host stopped");
    return kExitOk;
}

bool SameFolder(const std::wstring& a, const std::wstring& b) {
    return CompareStringOrdinal(a.c_str(), static_cast<int>(a.size()), b.c_str(), static_cast<int>(b.size()), TRUE) ==
           CSTR_EQUAL;
}

// Asks a host that runs in this session to stop, and waits until it has
// (its stop event is gone). Returns false if it is still running.
bool StopRunningHost() {
    {
        UniqueHandle event(OpenEventW(EVENT_MODIFY_STATE, FALSE, kStopEventName));
        if (!event) return true;
        Log(L"asking the running host to stop");
        SetEvent(event.Get());
    }
    for (DWORD waited = 0; waited < kStopWaitMs; waited += 100) {
        Sleep(100);
        if (!UniqueHandle(OpenEventW(SYNCHRONIZE, FALSE, kStopEventName))) return true;
    }
    return false;
}

std::wstring Hresult(HRESULT hr) {
    wchar_t text[16]{};
    swprintf_s(text, L"0x%08X", static_cast<unsigned>(hr));
    return text;
}

// --install: copies the host and the module into the folder only
// administrators can change, sets up the task that starts that copy with
// these settings (replacing an earlier one), and starts it.
int Install(const std::wstring& settingsPath) {
    if (!IsElevated()) return kExitNotElevated;
    std::wstring error;
    g_folder = SecureDataFolder(error);
    if (g_folder.empty()) return kExitError;
    Log(std::wstring(L"setting up host ") + LUMEN_VERSION_WSTRING + L" for " + settingsPath);
    const std::wstring sid = CurrentUserSid();
    if (sid.empty()) {
        Log(L"cannot tell who the user is");
        return kExitError;
    }
    // A running copy holds its files, and runs the old build.
    if (!StopRunningHost()) {
        Log(L"the running host did not stop");
        return kExitError;
    }
    const std::wstring own = OwnFolder();
    if (!SameFolder(own, g_folder)) {
        for (const wchar_t* name : {kHostExecutable, kDwmModule}) {
            if (!CopyFresh(own + L"\\" + name, g_folder + L"\\" + name, error)) {
                Log(error);
                return kExitError;
            }
        }
    }
    const std::wstring task = HostTaskName(sid);
    HRESULT hr = RegisterTaskXml(task, HostTaskXml(sid, g_folder + L"\\" + kHostExecutable, settingsPath));
    if (FAILED(hr)) {
        Log(L"cannot set up the task (" + Hresult(hr) + L")");
        return kExitTaskFailed;
    }
    if (FAILED(hr = RunTask(task))) {
        Log(L"cannot start the task (" + Hresult(hr) + L")");
        return kExitTaskFailed;
    }
    Log(L"task \"" + task + L"\" set up and started");
    return kExitOk;
}

// Deletes a file or an empty folder, now or, when it is in use (DWM keeps the
// module it loaded until it restarts), when Windows next starts.
bool Remove(const std::wstring& path, bool folder) {
    if (folder ? RemoveDirectoryW(path.c_str()) : DeleteFileW(path.c_str())) return true;
    return MoveFileExW(path.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT) != FALSE;
}

// Deletes a folder and what is in it. A link is removed, not followed.
bool RemoveTree(const std::wstring& folder) {
    bool removed = true;
    WIN32_FIND_DATAW entry{};
    const HANDLE find = FindFirstFileW((folder + L"\\*").c_str(), &entry);
    if (find != INVALID_HANDLE_VALUE) {
        do {
            const std::wstring name = entry.cFileName;
            if (name == L"." || name == L"..") continue;
            const std::wstring path = folder + L"\\" + name;
            const bool directory = (entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            const bool link = (entry.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
            removed = (directory && !link ? RemoveTree(path) : Remove(path, directory)) && removed;
        } while (FindNextFileW(find, &entry));
        FindClose(find);
    }
    return Remove(folder, true) && removed;
}

// --uninstall: stops the host, and removes the task and the copies Install
// made. The log, the crash guard and the symbols stay, unless `purge`: then
// the whole folder goes (it is ours, and only administrators can change it).
int Uninstall(bool purge) {
    if (!IsElevated()) return kExitNotElevated;
    std::wstring error;
    g_folder = SecureDataFolder(error);
    if (g_folder.empty()) return kExitError;
    const std::wstring sid = CurrentUserSid();
    if (sid.empty()) return kExitError;
    if (!StopRunningHost()) Log(L"the running host did not stop");
    const HRESULT hr = DeleteTask(HostTaskName(sid));
    if (FAILED(hr)) {
        Log(L"cannot remove the task (" + Hresult(hr) + L")");
        return kExitTaskFailed;
    }
    for (const wchar_t* name : {kHostExecutable, kDwmModule}) {
        const std::wstring path = g_folder + L"\\" + name;
        // The host that just stopped may hold its file a moment longer. Wait
        // for it: left for Windows' next start, the deletion would also hit
        // the file of a copy installed again before then.
        DWORD failure = ERROR_SUCCESS;
        for (DWORD waited = 0; !DeleteFileW(path.c_str()); waited += 100) {
            failure = GetLastError();
            if (failure == ERROR_FILE_NOT_FOUND || waited >= kStopWaitMs) break;
            Sleep(100);
            failure = ERROR_SUCCESS;
        }
        if (failure != ERROR_SUCCESS && failure != ERROR_FILE_NOT_FOUND) {
            Log(L"cannot delete " + path + L" (error " + std::to_wstring(failure) + L")");
        }
    }
    Log(L"host removed");
    if (purge && !RemoveTree(g_folder)) return kExitError;
    return kExitOk;
}

} // namespace

} // namespace lumen::dwm

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    // Displays' real scales, not 1.0 for all.
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return lumen::dwm::kExitUsage;
    const std::vector<std::wstring> args(argv + 1, argv + argc);
    LocalFree(argv);

    if (args.size() == 1 && args[0] == L"--stop") return lumen::dwm::Signal(lumen::dwm::kStopEventName);
    if (args.size() == 1 && args[0] == L"--reload") return lumen::dwm::Signal(lumen::dwm::kReloadEventName);
    const bool purge = args.size() == 2 && args[1] == L"--purge";
    if ((args.size() == 1 || purge) && args[0] == L"--uninstall") {
        const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        const int result = lumen::dwm::Uninstall(purge);
        if (SUCCEEDED(com)) CoUninitialize();
        return result;
    }
    if (args.size() == 3 && args[0] == L"--install" && args[1] == L"--settings" && !args[2].empty()) {
        const std::wstring settings = lumen::AbsolutePath(args[2]);
        if (settings.empty()) return lumen::dwm::kExitUsage;
        const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        const int result = lumen::dwm::Install(settings);
        if (SUCCEEDED(com)) CoUninitialize();
        return result;
    }
    bool once = false;
    std::wstring settings;
    for (size_t i = 0; i < args.size(); ++i) {
        if (args[i] == L"--once" && !once) {
            once = true;
        } else if (args[i] == L"--settings" && settings.empty() && i + 1 < args.size() && !args[i + 1].empty()) {
            settings = lumen::AbsolutePath(args[++i]);
            if (settings.empty()) return lumen::dwm::kExitUsage;
        } else {
            return lumen::dwm::kExitUsage;
        }
    }
    return lumen::dwm::Run(once, settings);
}
