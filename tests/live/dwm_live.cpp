// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// Live test of the DWM host and module (docs/DWM.md, stage 1). It loads code
// into the real dwm.exe and restarts DWM three times, which blanks the screen
// for a moment each time, so it is not part of ctest or CI. Run it by hand,
// elevated, with nothing unsaved open (see docs/TESTING.md):
//
//   lumen_dwm_live [--soak-seconds N]
//
// lumen-dwm-host.exe and lumen-dwm.dll must be in the same folder.

#include <windows.h>
#include <aclapi.h>
#include <psapi.h>
#include <sddl.h>
#include <tlhelp32.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cwchar>
#include <string>
#include <vector>

#include "core/crash_guard.h"
#include "core/text.h"
#include "dwm/injector.h"
#include "win/unique_handle.h"

using namespace lumen;
using namespace lumen::dwm;

namespace {

int g_failures = 0;

void Check(bool ok, const std::wstring& what) {
    std::wprintf(L"%ls  %ls\n", ok ? L"PASS" : L"FAIL", what.c_str());
    if (!ok) ++g_failures;
}

void Note(const std::wstring& text) { std::wprintf(L"      %ls\n", text.c_str()); }

std::wstring OwnFolder() {
    wchar_t path[MAX_PATH]{};
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    std::wstring text = path;
    return text.substr(0, text.find_last_of(L'\\'));
}

std::wstring DataFolder() {
    wchar_t programData[MAX_PATH]{};
    GetEnvironmentVariableW(L"ProgramData", programData, MAX_PATH);
    return std::wstring(programData) + L"\\LumenGlass";
}

struct Usage {
    double privateMb = 0;
    DWORD handles = 0;
};

Usage Measure(DWORD pid) {
    Usage usage;
    UniqueHandle process(OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, pid));
    PROCESS_MEMORY_COUNTERS_EX counters{};
    if (process && GetProcessMemoryInfo(process.Get(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
                                        sizeof(counters))) {
        usage.privateMb = counters.PrivateUsage / (1024.0 * 1024.0);
    }
    if (process) GetProcessHandleCount(process.Get(), &usage.handles);
    return usage;
}

// Copies of our module loaded in `pid`, and the path of the last one.
int LumenModules(DWORD pid, std::wstring* path = nullptr) {
    UniqueHandle snapshot;
    for (int attempt = 0; attempt < 5 && !snapshot; ++attempt) {
        snapshot.Reset(CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, pid));
    }
    if (!snapshot) return -1;
    MODULEENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    int count = 0;
    for (BOOL more = Module32FirstW(snapshot.Get(), &entry); more; more = Module32NextW(snapshot.Get(), &entry)) {
        if (_wcsnicmp(entry.szModule, L"lumen-dwm-", 10) == 0) {
            ++count;
            if (path) *path = entry.szExePath;
        }
    }
    return count;
}

int RunHost(const std::wstring& arguments, DWORD timeoutMs = 60'000) {
    std::wstring command = L"\"" + OwnFolder() + L"\\lumen-dwm-host.exe\" " + arguments;
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION info{};
    if (!CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &info)) {
        return -1;
    }
    UniqueHandle process(info.hProcess);
    CloseHandle(info.hThread);
    if (WaitForSingleObject(process.Get(), timeoutMs) != WAIT_OBJECT_0) return -2;
    DWORD code = 0;
    GetExitCodeProcess(process.Get(), &code);
    return static_cast<int>(code);
}

UniqueHandle StartHost() {
    std::wstring command = L"\"" + OwnFolder() + L"\\lumen-dwm-host.exe\"";
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION info{};
    if (!CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &info)) {
        return {};
    }
    CloseHandle(info.hThread);
    return UniqueHandle(info.hProcess);
}

bool KillDwm(DWORD pid, UINT exitCode) {
    UniqueHandle process(OpenProcess(PROCESS_TERMINATE, FALSE, pid));
    return process && TerminateProcess(process.Get(), exitCode);
}

// Waits for a dwm.exe other than `old`; 0 if none comes.
DWORD WaitForNewDwm(DWORD old, DWORD timeoutMs = 30'000) {
    const ULONGLONG deadline = GetTickCount64() + timeoutMs;
    while (GetTickCount64() < deadline) {
        const DWORD pid = FindDwm();
        if (pid && pid != old) return pid;
        Sleep(250);
    }
    return 0;
}

bool WaitForModules(DWORD pid, int count, DWORD timeoutMs = 30'000) {
    const ULONGLONG deadline = GetTickCount64() + timeoutMs;
    while (GetTickCount64() < deadline) {
        if (LumenModules(pid) == count) return true;
        Sleep(250);
    }
    return false;
}

CrashGuard ReadGuard() {
    std::string bytes;
    UniqueHandle file(CreateFileW((DataFolder() + L"\\dwm-safety.ini").c_str(), GENERIC_READ,
                                  FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr));
    if (file) {
        char buffer[4096];
        DWORD read = 0;
        if (ReadFile(file.Get(), buffer, sizeof(buffer), &read, nullptr)) bytes.assign(buffer, read);
    }
    return CrashGuardFromIniSection(IniDocument::Parse(Utf8ToWide(bytes)), L"DWM");
}

std::wstring FolderSecurity() {
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (GetNamedSecurityInfoW(DataFolder().c_str(), SE_FILE_OBJECT,
                              OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION, nullptr, nullptr, nullptr,
                              nullptr, &descriptor) != ERROR_SUCCESS) {
        return {};
    }
    LPWSTR text = nullptr;
    std::wstring result;
    if (ConvertSecurityDescriptorToStringSecurityDescriptorW(
            descriptor, SDDL_REVISION_1, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION, &text, nullptr)) {
        result = text;
        LocalFree(text);
    }
    LocalFree(descriptor);
    return result;
}

std::wstring Mb(double value) {
    wchar_t text[32]{};
    swprintf_s(text, L"%.1f MB", value);
    return text;
}

// Keeps DWM drawing: a window that moves in a circle.
class Mover {
  public:
    Mover() {
        WNDCLASSW windowClass{};
        windowClass.lpfnWndProc = DefWindowProcW;
        windowClass.hInstance = GetModuleHandleW(nullptr);
        windowClass.lpszClassName = L"LumenDwmLiveMover";
        windowClass.hbrBackground = static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH));
        RegisterClassW(&windowClass);
        window_ = CreateWindowExW(0, windowClass.lpszClassName, L"Lumen Glass DWM test", WS_OVERLAPPEDWINDOW,
                                  200, 200, 480, 320, nullptr, nullptr, windowClass.hInstance, nullptr);
        ShowWindow(window_, SW_SHOWNOACTIVATE);
    }
    ~Mover() { DestroyWindow(window_); }
    Mover(const Mover&) = delete;
    Mover& operator=(const Mover&) = delete;

    void Step() {
        angle_ += 0.05;
        SetWindowPos(window_, nullptr, 400 + static_cast<int>(200 * std::cos(angle_)),
                     300 + static_cast<int>(150 * std::sin(angle_)), 0, 0,
                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
    }

  private:
    HWND window_ = nullptr;
    double angle_ = 0;
};

} // namespace

int wmain(int argc, wchar_t** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    int soakSeconds = 180;
    for (int i = 1; i + 1 < argc; ++i) {
        if (std::wcscmp(argv[i], L"--soak-seconds") == 0) soakSeconds = _wtoi(argv[i + 1]);
    }

    Check(IsElevated(), L"runs elevated");
    Check(EnableDebugPrivilege(), L"debug privilege on");
    if (g_failures) return 1;

    DWORD dwm = FindDwm();
    Check(dwm != 0, L"found dwm.exe (" + std::to_wstring(dwm) + L")");
    if (!dwm) return 1;
    if (LumenModules(dwm) != 0) Note(L"a module from an earlier run is already loaded in this DWM");

    // DWM's own noise, before anything is loaded.
    double low = 1e9, high = 0;
    for (int i = 0; i < 6; ++i) {
        const Usage u = Measure(dwm);
        low = std::min(low, u.privateMb);
        high = std::max(high, u.privateMb);
        Sleep(5000);
    }
    const Usage before = Measure(dwm);
    Note(L"DWM before: " + Mb(before.privateMb) + L" private (" + Mb(low) + L" to " + Mb(high) + L" over 30 s), " +
         std::to_wstring(before.handles) + L" handles");

    // --stop with no host running.
    Check(RunHost(L"--stop") == 1, L"--stop with no host says so");

    // Load once.
    const ULONGLONG loadStart = GetTickCount64();
    const int once = RunHost(L"--once");
    Check(once == 0, L"host --once succeeds (exit " + std::to_wstring(once) + L", " +
                         std::to_wstring(GetTickCount64() - loadStart) + L" ms)");
    std::wstring modulePath;
    const int copies = LumenModules(dwm, &modulePath);
    Check(copies == 1, L"one copy of the module is loaded in DWM: " + modulePath);
    const Usage loaded = Measure(dwm);
    Note(L"DWM with the module: " + Mb(loaded.privateMb) + L" private (" + Mb(loaded.privateMb - before.privateMb) +
         L"), " + std::to_wstring(loaded.handles) + L" handles");

    const std::wstring security = FolderSecurity();
    Check(security.rfind(L"O:BAD:P", 0) == 0, L"data folder owned by Administrators, own rules: " + security);
    Check(security.find(L";;;BU)") == std::wstring::npos && security.find(L";;;AU)") == std::wstring::npos,
          L"data folder grants users nothing beyond Everyone's read");

    // Again: no second copy.
    Check(RunHost(L"--once") == 0 && LumenModules(dwm) == 1, L"a second --once starts it again, still one copy");

    // The module's checks.
    Handshake handshake;
    std::wstring error;
    Check(ReadExpectedModules(handshake, error), L"read the builds of udwm.dll and dwmcore.dll " + error);
    Check(LoadAndStart(dwm, modulePath, handshake).Ok(), L"start with the right builds: Ok");
    Handshake wrong = handshake;
    wrong.modules[1].guid[5] ^= 0x5A;
    LoadOutcome outcome = LoadAndStart(dwm, modulePath, wrong);
    Check(outcome.start == static_cast<uint32_t>(StartResult::WrongBuild), L"another build: " + Describe(outcome));
    Handshake old = handshake;
    old.version = kHandshakeVersion + 1;
    outcome = LoadAndStart(dwm, modulePath, old);
    Check(outcome.start == static_cast<uint32_t>(StartResult::BadHandshake),
          L"another handshake version: " + Describe(outcome));
    Handshake missing = handshake;
    wcscpy_s(missing.modules[0].name, L"nothere.dll");
    outcome = LoadAndStart(dwm, modulePath, missing);
    Check(outcome.start == static_cast<uint32_t>(StartResult::MissingModule),
          L"a DLL DWM does not have: " + Describe(outcome));
    Check(LoadAndStart(dwm, modulePath, handshake).Ok() && LumenModules(dwm) == 1, L"and right again: Ok");

    // Soak: DWM drawing all the time with the module loaded.
    {
        Mover mover;
        const Usage start = Measure(dwm);
        Usage last = start;
        double peak = start.privateMb;
        const ULONGLONG end = GetTickCount64() + soakSeconds * 1000ULL;
        ULONGLONG nextSample = GetTickCount64() + 30'000;
        while (GetTickCount64() < end) {
            mover.Step();
            Sleep(16);
            if (GetTickCount64() >= nextSample) {
                last = Measure(dwm);
                peak = std::max(peak, last.privateMb);
                Note(L"soak: " + Mb(last.privateMb) + L", " + std::to_wstring(last.handles) + L" handles");
                nextSample += 30'000;
            }
        }
        last = Measure(dwm);
        Note(L"soak " + std::to_wstring(soakSeconds) + L" s: " + Mb(start.privateMb) + L" -> " + Mb(last.privateMb) +
             L" (peak " + Mb(peak) + L"), handles " + std::to_wstring(start.handles) + L" -> " +
             std::to_wstring(last.handles));
        Check(last.handles <= start.handles + 50, L"DWM's handles stay level while it draws");
        Check(LumenModules(dwm) == 1, L"module still loaded after the soak");
    }

    // The watching host: DWM restarts.
    UniqueHandle host = StartHost();
    Check(static_cast<bool>(host), L"host started");
    Sleep(3000);
    Check(WaitForSingleObject(host.Get(), 0) == WAIT_TIMEOUT, L"host keeps running");
    Check(RunHost(L"--once") == 6, L"a second host refuses to run alongside");

    Check(KillDwm(dwm, 1), L"ended DWM normally (exit 1)");
    DWORD next = WaitForNewDwm(dwm);
    Check(next != 0, L"Windows started a new dwm.exe (" + std::to_wstring(next) + L")");
    Check(next && WaitForModules(next, 1), L"the host loaded the module into it");
    Check(ReadGuard().crashes == 0, L"not counted as a crash");

    dwm = next;
    Sleep(3000);
    Check(KillDwm(dwm, 0xC0000005), L"ended DWM as a crash would (0xC0000005)");
    next = WaitForNewDwm(dwm);
    Check(next != 0, L"Windows started a new dwm.exe (" + std::to_wstring(next) + L")");
    Check(next && WaitForModules(next, 1), L"the host loaded the module again after one crash");
    const CrashGuard guard = ReadGuard();
    Check(guard.crashes == 1 && !guard.off, L"one crash counted, renderer still on");

    Check(RunHost(L"--stop") == 0, L"--stop reaches the host");
    Check(WaitForSingleObject(host.Get(), 10'000) == WAIT_OBJECT_0, L"host stops");
    DWORD hostExit = 99;
    GetExitCodeProcess(host.Get(), &hostExit);
    Check(hostExit == 0, L"host exit code 0 (" + std::to_wstring(hostExit) + L")");

    // Leave things as they were: no crash record, and a DWM without the module.
    DeleteFileW((DataFolder() + L"\\dwm-safety.ini").c_str());
    dwm = next;
    Sleep(3000);
    Check(KillDwm(dwm, 1), L"restarted DWM to unload the module");
    next = WaitForNewDwm(dwm);
    Sleep(3000);
    Check(next && LumenModules(next) == 0, L"the new DWM runs without it");
    if (next) {
        Sleep(5000);
        const Usage after = Measure(next);
        Note(L"fresh DWM: " + Mb(after.privateMb) + L" private, " + std::to_wstring(after.handles) + L" handles");
    }

    std::wprintf(L"\n%ls: %d failure(s)\n", g_failures ? L"FAILED" : L"PASSED", g_failures);
    return g_failures ? 1 : 0;
}
