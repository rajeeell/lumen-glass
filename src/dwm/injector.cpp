// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#include "dwm/injector.h"

#include <aclapi.h>
#include <sddl.h>
#include <shlobj.h>
#include <tlhelp32.h>

#include <cstring>
#include <cwchar>
#include <vector>

#include "core/pe_identity.h"
#include "win/unique_handle.h"

namespace lumen::dwm {

namespace {

constexpr DWORD kRemoteTimeoutMs = 10'000;
constexpr LONGLONG kMaxModuleBytes = 64LL * 1024 * 1024;

// Owner Administrators; full control for SYSTEM and Administrators, read and
// run for everyone, inherited by everything inside; nothing inherited from
// ProgramData (whose own rules let any user add files).
constexpr wchar_t kFolderSddl[] = L"O:BAD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;0x1200a9;;;WD)";

bool SameText(std::wstring_view a, std::wstring_view b) {
    return CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(), static_cast<int>(b.size()), TRUE) ==
           CSTR_EQUAL;
}

std::wstring Win32Error(DWORD error) { return L"error " + std::to_wstring(error); }

std::vector<uint8_t> ReadWholeFile(const std::wstring& path, DWORD& error) {
    UniqueHandle file(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    LARGE_INTEGER size{};
    if (!file || !GetFileSizeEx(file.Get(), &size) || size.QuadPart <= 0 || size.QuadPart > kMaxModuleBytes) {
        error = file ? ERROR_FILE_TOO_LARGE : GetLastError();
        return {};
    }
    std::vector<uint8_t> bytes(static_cast<size_t>(size.QuadPart));
    DWORD read = 0;
    if (!ReadFile(file.Get(), bytes.data(), static_cast<DWORD>(bytes.size()), &read, nullptr) ||
        read != bytes.size()) {
        error = GetLastError();
        return {};
    }
    return bytes;
}

std::wstring SystemPath(const wchar_t* name) {
    wchar_t folder[MAX_PATH]{};
    const UINT length = GetSystemDirectoryW(folder, MAX_PATH);
    if (!length || length >= MAX_PATH) return {};
    return std::wstring(folder) + L"\\" + name;
}

// Memory in another process, freed when done unless a thread there may still
// be using it.
class RemoteMemory {
  public:
    RemoteMemory(HANDLE process, const void* data, size_t size) : process_(process) {
        address_ = VirtualAllocEx(process, nullptr, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        SIZE_T written = 0;
        if (address_ && !(WriteProcessMemory(process, address_, data, size, &written) && written == size)) {
            Free();
        }
    }
    ~RemoteMemory() {
        if (!leak_) Free();
    }
    RemoteMemory(const RemoteMemory&) = delete;
    RemoteMemory& operator=(const RemoteMemory&) = delete;

    void* Address() const { return address_; }
    void Leak() { leak_ = true; } // a few bytes in DWM beat freeing memory in use

  private:
    void Free() {
        if (address_) VirtualFreeEx(process_, address_, 0, MEM_RELEASE);
        address_ = nullptr;
    }
    HANDLE process_;
    void* address_ = nullptr;
    bool leak_ = false;
};

// Runs `function(argument)` on a new thread in `process` and waits for it.
bool RunRemote(HANDLE process, uintptr_t function, void* argument, DWORD& exitCode, DWORD& error,
               bool& stillRunning) {
    stillRunning = false;
    UniqueHandle thread(CreateRemoteThread(process, nullptr, 0, reinterpret_cast<LPTHREAD_START_ROUTINE>(function),
                                           argument, 0, nullptr));
    if (!thread) {
        error = GetLastError();
        return false;
    }
    if (WaitForSingleObject(thread.Get(), kRemoteTimeoutMs) != WAIT_OBJECT_0) {
        error = WAIT_TIMEOUT;
        stillRunning = true;
        return false;
    }
    if (!GetExitCodeThread(thread.Get(), &exitCode)) {
        error = GetLastError();
        return false;
    }
    return true;
}

uint64_t Fnv1a(const std::vector<uint8_t>& bytes) {
    uint64_t hash = 0xCBF29CE484222325ULL;
    for (const uint8_t b : bytes) hash = (hash ^ b) * 0x100000001B3ULL;
    return hash;
}

std::wstring Hex(uint64_t value) {
    wchar_t text[17]{};
    swprintf_s(text, L"%016llx", static_cast<unsigned long long>(value));
    return text;
}

} // namespace

DWORD FindDwm() {
    DWORD session = 0;
    if (!ProcessIdToSessionId(GetCurrentProcessId(), &session)) return 0;
    UniqueHandle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snapshot) return 0;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL more = Process32FirstW(snapshot.Get(), &entry); more; more = Process32NextW(snapshot.Get(), &entry)) {
        DWORD processSession = 0;
        if (SameText(entry.szExeFile, L"dwm.exe") && ProcessIdToSessionId(entry.th32ProcessID, &processSession) &&
            processSession == session) {
            return entry.th32ProcessID;
        }
    }
    return 0;
}

uintptr_t FindRemoteModule(DWORD pid, std::wstring_view nameOrPath) {
    const bool isPath = nameOrPath.find(L'\\') != std::wstring_view::npos;
    for (int attempt = 0; attempt < 5; ++attempt) {
        UniqueHandle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, pid));
        if (!snapshot) {
            // The process's module list was changing; try again.
            if (GetLastError() == ERROR_BAD_LENGTH) continue;
            return 0;
        }
        MODULEENTRY32W entry{};
        entry.dwSize = sizeof(entry);
        for (BOOL more = Module32FirstW(snapshot.Get(), &entry); more; more = Module32NextW(snapshot.Get(), &entry)) {
            if (SameText(isPath ? entry.szExePath : entry.szModule, nameOrPath)) {
                return reinterpret_cast<uintptr_t>(entry.modBaseAddr);
            }
        }
        return 0;
    }
    return 0;
}

bool IsElevated() {
    HANDLE raw = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &raw)) return false;
    UniqueHandle token(raw);
    TOKEN_ELEVATION elevation{};
    DWORD size = 0;
    return GetTokenInformation(token.Get(), TokenElevation, &elevation, sizeof(elevation), &size) &&
           elevation.TokenIsElevated;
}

bool EnableDebugPrivilege() {
    HANDLE raw = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &raw)) return false;
    UniqueHandle token(raw);
    TOKEN_PRIVILEGES privileges{};
    privileges.PrivilegeCount = 1;
    privileges.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    if (!LookupPrivilegeValueW(nullptr, SE_DEBUG_NAME, &privileges.Privileges[0].Luid)) return false;
    // It succeeds even when the privilege is missing; the error says so.
    return AdjustTokenPrivileges(token.Get(), FALSE, &privileges, sizeof(privileges), nullptr, nullptr) &&
           GetLastError() == ERROR_SUCCESS;
}

bool ReadExpectedModules(Handshake& handshake, std::wstring& error) {
    for (int i = 0; i < kExpectedModuleCount; ++i) {
        const wchar_t* name = kExpectedModuleNames[i];
        DWORD readError = 0;
        const auto bytes = ReadWholeFile(SystemPath(name), readError);
        const auto identity = bytes.empty() ? std::nullopt : ReadPdbIdentity(bytes, PeLayout::File);
        if (!identity) {
            error = std::wstring(L"cannot read the build of ") + name +
                    (readError ? L" (" + Win32Error(readError) + L")" : std::wstring());
            return false;
        }
        ExpectedModule& expected = handshake.modules[i];
        wcsncpy_s(expected.name, name, _TRUNCATE);
        std::memcpy(expected.guid, identity->guid.data(), sizeof(expected.guid));
        expected.age = identity->age;
    }
    return true;
}

std::wstring SecureDataFolder(std::wstring& error) {
    PWSTR programData = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_ProgramData, KF_FLAG_DEFAULT, nullptr, &programData))) {
        error = L"cannot find ProgramData";
        return {};
    }
    std::wstring folder = std::wstring(programData) + L"\\LumenGlass";
    CoTaskMemFree(programData);

    if (!CreateDirectoryW(folder.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) {
        error = L"cannot create " + folder + L" (" + Win32Error(GetLastError()) + L")";
        return {};
    }
    // A link would send our files somewhere else.
    const DWORD attributes = GetFileAttributesW(folder.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY) ||
        (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
        error = folder + L" is not a plain folder";
        return {};
    }

    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(kFolderSddl, SDDL_REVISION_1, &descriptor, nullptr)) {
        error = L"cannot build the folder's permissions (" + Win32Error(GetLastError()) + L")";
        return {};
    }
    PSID owner = nullptr;
    PACL dacl = nullptr;
    BOOL present = FALSE;
    BOOL defaulted = FALSE;
    DWORD result = ERROR_INVALID_SECURITY_DESCR;
    if (GetSecurityDescriptorOwner(descriptor, &owner, &defaulted) &&
        GetSecurityDescriptorDacl(descriptor, &present, &dacl, &defaulted) && owner && present) {
        // Also applies the rules to anything already inside.
        result = SetNamedSecurityInfoW(folder.data(), SE_FILE_OBJECT,
                                       OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION |
                                           PROTECTED_DACL_SECURITY_INFORMATION,
                                       owner, nullptr, dacl, nullptr);
    }
    LocalFree(descriptor);
    if (result != ERROR_SUCCESS) {
        error = L"cannot secure " + folder + L" (" + Win32Error(result) + L")";
        return {};
    }
    return folder;
}

// Writes `bytes` to a new file at `path`, which must not exist: made fresh,
// nothing left under that name (such as a link to another file) is used.
static bool WriteFresh(const std::wstring& path, const std::vector<uint8_t>& bytes, std::wstring& error) {
    UniqueHandle file(CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
    DWORD written = 0;
    const bool ok =
        file && WriteFile(file.Get(), bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) &&
        written == bytes.size();
    const DWORD writeError = GetLastError();
    file.Reset();
    if (!ok) {
        DeleteFileW(path.c_str());
        error = L"cannot write " + path + L" (" + Win32Error(writeError) + L")";
    }
    return ok;
}

bool CopyFresh(const std::wstring& source, const std::wstring& target, std::wstring& error) {
    DWORD readError = 0;
    const auto bytes = ReadWholeFile(source, readError);
    if (bytes.empty()) {
        error = L"cannot read " + source + L" (" + Win32Error(readError) + L")";
        return false;
    }
    if (!DeleteFileW(target.c_str()) && GetLastError() != ERROR_FILE_NOT_FOUND) {
        error = L"cannot replace " + target + L" (" + Win32Error(GetLastError()) + L")";
        return false;
    }
    return WriteFresh(target, bytes, error);
}

std::wstring InstallModule(const std::wstring& source, const std::wstring& folder, std::wstring& error) {
    DWORD readError = 0;
    const auto bytes = ReadWholeFile(source, readError);
    if (bytes.empty()) {
        error = L"cannot read " + source + L" (" + Win32Error(readError) + L")";
        return {};
    }
    const std::wstring name = L"lumen-dwm-" + Hex(Fnv1a(bytes)) + L".dll";
    const std::wstring path = folder + L"\\" + name;

    if (DeleteFileW(path.c_str()) || GetLastError() == ERROR_FILE_NOT_FOUND) {
        if (!WriteFresh(path, bytes, error)) return {};
    } else {
        // In use, by DWM: keep it if it is a plain file with exactly these bytes.
        UniqueHandle file(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                                      OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
        BY_HANDLE_FILE_INFORMATION info{};
        DWORD ignored = 0;
        if (!file || !GetFileInformationByHandle(file.Get(), &info) ||
            (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) || info.nNumberOfLinks != 1 ||
            ReadWholeFile(path, ignored) != bytes) {
            error = path + L" is in use and is not this module";
            return {};
        }
    }

    // Older copies: those not loaded anywhere can go.
    WIN32_FIND_DATAW found{};
    HANDLE search = FindFirstFileW((folder + L"\\lumen-dwm-*.dll").c_str(), &found);
    if (search != INVALID_HANDLE_VALUE) {
        do {
            if (!SameText(found.cFileName, name)) DeleteFileW((folder + L"\\" + found.cFileName).c_str());
        } while (FindNextFileW(search, &found));
        FindClose(search);
    }
    return path;
}

LoadOutcome LoadAndStart(DWORD pid, const std::wstring& modulePath, const Handshake& handshake) {
    LoadOutcome outcome;
    const auto fail = [&](LoadStep step, DWORD error) {
        outcome.failed = step;
        outcome.error = error;
        return outcome;
    };

    UniqueHandle process(OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION | PROCESS_VM_OPERATION |
                                         PROCESS_VM_WRITE | PROCESS_VM_READ | SYNCHRONIZE,
                                     FALSE, pid));
    if (!process) return fail(LoadStep::Open, GetLastError());

    uintptr_t base = FindRemoteModule(pid, modulePath);
    if (!base) {
        // LoadLibraryW, run in DWM: system DLLs such as kernel32.dll are at the
        // same address in every process until Windows restarts.
        const auto loadLibrary =
            reinterpret_cast<uintptr_t>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "LoadLibraryW"));
        RemoteMemory path(process.Get(), modulePath.c_str(), (modulePath.size() + 1) * sizeof(wchar_t));
        if (!loadLibrary || !path.Address()) return fail(LoadStep::Memory, GetLastError());
        DWORD loaded = 0;
        DWORD error = 0;
        bool stillRunning = false;
        if (!RunRemote(process.Get(), loadLibrary, path.Address(), loaded, error, stillRunning)) {
            if (stillRunning) path.Leak();
            return fail(LoadStep::Load, error);
        }
        base = FindRemoteModule(pid, modulePath);
        if (!loaded || !base) return fail(LoadStep::Load, ERROR_MOD_NOT_FOUND);
        outcome.loadedNow = true;
    }

    // Where LumenDwmStart is in the module, from a copy loaded here. Its
    // DllMain does nothing, so loading it here is harmless.
    const HMODULE local = LoadLibraryExW(modulePath.c_str(), nullptr, 0);
    if (!local) return fail(LoadStep::Export, GetLastError());
    const auto start = reinterpret_cast<uintptr_t>(GetProcAddress(local, kStartExport));
    const uintptr_t offset = start ? start - reinterpret_cast<uintptr_t>(local) : 0;
    FreeLibrary(local);
    if (!offset) return fail(LoadStep::Export, ERROR_PROC_NOT_FOUND);

    RemoteMemory block(process.Get(), &handshake, sizeof(handshake));
    if (!block.Address()) return fail(LoadStep::Memory, GetLastError());
    DWORD result = 0;
    DWORD error = 0;
    bool stillRunning = false;
    if (!RunRemote(process.Get(), base + offset, block.Address(), result, error, stillRunning)) {
        if (stillRunning) block.Leak();
        return fail(LoadStep::Start, error);
    }
    outcome.start = result;
    return outcome;
}

std::wstring Describe(const LoadOutcome& outcome) {
    const std::wstring error = L" (" + Win32Error(outcome.error) + L")";
    switch (outcome.failed) {
    case LoadStep::Open:
        return L"cannot open dwm.exe" + error;
    case LoadStep::Memory:
        return L"cannot write into DWM's memory" + error;
    case LoadStep::Load:
        return L"DWM did not load the module" + error;
    case LoadStep::Export:
        return L"the module has no start function" + error;
    case LoadStep::Start:
        return L"the module's start did not finish" + error;
    case LoadStep::None:
        break;
    }
    const std::wstring how = outcome.loadedNow ? L"loaded into DWM and " : L"already in DWM, ";
    switch (static_cast<StartResult>(outcome.start)) {
    case StartResult::Ok:
        return how + L"started";
    case StartResult::BadHandshake:
        return how + L"refused the handshake (a different version)";
    case StartResult::WrongBuild:
        return how + L"stays off: DWM's DLLs are not the builds prepared for (Windows updated? restart)";
    case StartResult::MissingModule:
        return how + L"stays off: a DLL it needs is not loaded in DWM";
    case StartResult::Unsupported:
        return how + L"cannot probe: dwmcore.dll uses eXtended Flow Guard";
    case StartResult::BadTable:
        return how + L"cannot probe: a table is not a function table in dwmcore.dll";
    case StartResult::BadWatch:
        return how + L"cannot watch: an entry is not the function the symbols name";
    }
    return how + L"returned " + std::to_wstring(outcome.start);
}

} // namespace lumen::dwm
