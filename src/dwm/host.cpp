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
//   lumen-dwm-host           load the module and keep it loaded
//   lumen-dwm-host --once    load it, then exit
//   lumen-dwm-host --stop    ask a running host to stop (needs no elevation)
//
// It writes what it does to %ProgramData%\LumenGlass\dwm-host.log.

#include <windows.h>
#include <sddl.h>
#include <shellapi.h>

#include <cwchar>
#include <string>
#include <vector>

#include "core/crash_guard.h"
#include "core/text.h"
#include "dwm/injector.h"
#include "version.h"
#include "win/system_info.h"
#include "win/unique_handle.h"

namespace lumen::dwm {

namespace {

constexpr wchar_t kInstanceName[] = L"Local\\LumenGlassDwmHost";
constexpr wchar_t kStopEventName[] = L"Local\\LumenGlassDwmHostStop";
constexpr wchar_t kGuardSection[] = L"DWM";
constexpr LONGLONG kMaxLogBytes = 256 * 1024;
constexpr DWORD kDwmWaitMs = 60'000;    // for a new dwm.exe to appear and load its DLLs
constexpr DWORD kSettleMs = 2'000;      // for a new DWM to finish starting

// Exit codes, also documented in docs/DWM.md.
enum Exit : int {
    kExitOk = 0,
    kExitError = 1,
    kExitUsage = 2,
    kExitGuardOff = 3,  // the crash guard turned the renderer off
    kExitWrongBuild = 4, // DWM's DLLs are not the builds prepared for: nothing done
    kExitNotElevated = 5,
    kExitAlreadyRunning = 6,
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
// loaded. Returns its id, or 0 when stopped or after kDwmWaitMs.
DWORD WaitForDwm(HANDLE stop) {
    const ULONGLONG deadline = GetTickCount64() + kDwmWaitMs;
    while (GetTickCount64() < deadline) {
        const DWORD pid = FindDwm();
        bool ready = pid != 0;
        for (const wchar_t* name : kExpectedModuleNames) ready = ready && FindRemoteModule(pid, name) != 0;
        if (ready) return pid;
        if (stop && WaitForSingleObject(stop, 500) == WAIT_OBJECT_0) return 0;
        if (!stop) Sleep(500);
    }
    return 0;
}

// The stop event: anyone signed in at this PC may set it, so the controller
// can stop the host without elevation.
UniqueHandle CreateStopEvent() {
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    // SYSTEM and Administrators: all; interactive users: set and wait (0x100002).
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
            L"D:(A;;GA;;;SY)(A;;GA;;;BA)(A;;0x100002;;;IU)S:(ML;;NW;;;ME)", SDDL_REVISION_1, &descriptor, nullptr)) {
        return {};
    }
    SECURITY_ATTRIBUTES attributes{sizeof(attributes), descriptor, FALSE};
    UniqueHandle event(CreateEventW(&attributes, TRUE, FALSE, kStopEventName));
    LocalFree(descriptor);
    return event;
}

int Stop() {
    UniqueHandle event(OpenEventW(EVENT_MODIFY_STATE, FALSE, kStopEventName));
    if (!event) return kExitError; // no host running
    return SetEvent(event.Get()) ? kExitOk : kExitError;
}

int Run(bool once) {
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

    UniqueHandle stop = once ? UniqueHandle() : CreateStopEvent();
    if (!once && !stop) {
        Log(L"cannot create the stop event");
        return kExitError;
    }

    for (;;) {
        const DWORD pid = WaitForDwm(stop.Get());
        if (!pid) {
            if (stop && WaitForSingleObject(stop.Get(), 0) == WAIT_OBJECT_0) break;
            Log(L"dwm.exe did not start");
            return kExitError;
        }
        // Opened first, so its end is seen even if it ends during the load.
        UniqueHandle dwm(OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
        const LoadOutcome outcome = LoadAndStart(pid, module, handshake);
        Log(L"dwm.exe " + std::to_wstring(pid) + L": " + Describe(outcome));
        if (!outcome.Ok()) {
            return outcome.start == static_cast<uint32_t>(StartResult::WrongBuild) ? kExitWrongBuild : kExitError;
        }
        if (once) return kExitOk;
        if (!dwm) {
            Log(L"cannot watch dwm.exe (error " + std::to_wstring(GetLastError()) + L")");
            return kExitError;
        }

        const HANDLE waits[] = {stop.Get(), dwm.Get()};
        if (WaitForMultipleObjects(2, waits, FALSE, INFINITE) == WAIT_OBJECT_0) break;
        DWORD exitCode = 0;
        GetExitCodeProcess(dwm.Get(), &exitCode);
        const ExitVerdict verdict = RecordHostExit(guard, exitCode, NowSeconds(), build, LUMEN_VERSION_WSTRING);
        wchar_t code[16]{};
        swprintf_s(code, L"0x%08X", exitCode);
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
        // Give the new DWM time to start before loading into it.
        if (WaitForSingleObject(stop.Get(), kSettleMs) == WAIT_OBJECT_0) break;
    }
    Log(L"host stopped");
    return kExitOk;
}

} // namespace

} // namespace lumen::dwm

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return lumen::dwm::kExitUsage;
    const std::wstring option = argc > 1 ? argv[1] : L"";
    LocalFree(argv);
    if (argc > 2) return lumen::dwm::kExitUsage;
    if (option.empty()) return lumen::dwm::Run(false);
    if (option == L"--once") return lumen::dwm::Run(true);
    if (option == L"--stop") return lumen::dwm::Stop();
    return lumen::dwm::kExitUsage;
}
