// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#include "controller/explorer_link.h"

#include <aclapi.h>
#include <sddl.h>
#include <tlhelp32.h>
#include <winternl.h>
#include <xamlOM.h>

#include <cwchar>
#include <iterator>
#include <mutex>
#include <system_error>
#include <utility>
#include <vector>

#include "explorer/protocol.h"
#include "win/unique_handle.h"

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

using QueryProcessFn = NTSTATUS(NTAPI*)(HANDLE, PROCESSINFOCLASS, PVOID, ULONG, PULONG);

QueryProcessFn QueryProcess() {
    const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    return ntdll ? reinterpret_cast<QueryProcessFn>(
                       reinterpret_cast<void*>(GetProcAddress(ntdll, "NtQueryInformationProcess")))
                 : nullptr;
}

// Whether Windows has suspended the process, as it does with an app nobody
// sees. False if it does not tell: trying to load the module then takes
// about two seconds to fail.
bool IsSuspended(DWORD pid) {
    // ProcessBasicInformation, extended (Windows 8 and later): the first
    // field says which form is meant.
    struct ExtendedBasicInformation {
        SIZE_T size;
        PROCESS_BASIC_INFORMATION basic;
        ULONG flags;
    };
    constexpr ULONG kFrozen = 0x10;
    const auto query = QueryProcess();
    UniqueHandle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
    ExtendedBasicInformation info{};
    info.size = sizeof(info);
    return query && process &&
           query(process.Get(), ProcessBasicInformation, &info, sizeof(info), nullptr) >= 0 &&
           (info.flags & kFrozen) != 0;
}

// A process's command line, or empty if Windows does not tell.
std::wstring CommandLineOf(DWORD pid) {
    const auto query = QueryProcess();
    UniqueHandle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
    if (!query || !process) return {};
    // ProcessCommandLineInformation (Windows 8.1 and later): a UNICODE_STRING
    // followed by its text, which it points to.
    constexpr auto kCommandLine = static_cast<PROCESSINFOCLASS>(60);
    ULONG size = 0;
    query(process.Get(), kCommandLine, nullptr, 0, &size);
    if (size < sizeof(UNICODE_STRING) || size > 0x20000) return {};
    std::vector<UNICODE_STRING> buffer(size / sizeof(UNICODE_STRING) + 1);
    if (query(process.Get(), kCommandLine, buffer.data(), size, &size) < 0 || !buffer[0].Buffer) return {};
    return std::wstring(buffer[0].Buffer, buffer[0].Length / sizeof(wchar_t));
}

// The surface's host in our session, by its executable's name, or 0.
DWORD FindHost(Surface surface) {
    const wchar_t* executable = HostExecutable(surface);
    DWORD session = 0;
    if (!ProcessIdToSessionId(GetCurrentProcessId(), &session)) return 0;
    UniqueHandle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snapshot) return 0;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL more = Process32FirstW(snapshot.Get(), &entry); more; more = Process32NextW(snapshot.Get(), &entry)) {
        if (CompareStringOrdinal(entry.szExeFile, -1, executable, -1, TRUE) != CSTR_EQUAL) continue;
        DWORD processSession = 0;
        if (ProcessIdToSessionId(entry.th32ProcessID, &processSession) && processSession == session &&
            CanHostSurface(surface, CommandLineOf(entry.th32ProcessID))) {
            return entry.th32ProcessID;
        }
    }
    return 0;
}

// Adds `access` for ALL APPLICATION PACKAGES (S-1-15-2-1) to an object's
// DACL, keeping every other entry. Sandboxed (AppContainer) processes such as
// ShellExperienceHost.exe are denied what this group is not allowed.
bool AllowAppPackages(const wchar_t* path, HANDLE handle, SE_OBJECT_TYPE type, DWORD access) {
    PSID packages = nullptr;
    if (!ConvertStringSidToSidW(L"S-1-15-2-1", &packages)) return false;
    PACL dacl = nullptr;
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    DWORD error = path ? GetNamedSecurityInfoW(path, type, DACL_SECURITY_INFORMATION, nullptr, nullptr, &dacl,
                                               nullptr, &descriptor)
                       : GetSecurityInfo(handle, type, DACL_SECURITY_INFORMATION, nullptr, nullptr, &dacl, nullptr,
                                         &descriptor);
    PACL updated = nullptr;
    if (error == ERROR_SUCCESS) {
        EXPLICIT_ACCESS_W entry{};
        entry.grfAccessPermissions = access;
        entry.grfAccessMode = GRANT_ACCESS;
        entry.grfInheritance = NO_INHERITANCE;
        entry.Trustee.TrusteeForm = TRUSTEE_IS_SID;
        entry.Trustee.TrusteeType = TRUSTEE_IS_WELL_KNOWN_GROUP;
        entry.Trustee.ptstrName = static_cast<LPWSTR>(packages);
        error = SetEntriesInAclW(1, &entry, dacl, &updated);
    }
    if (error == ERROR_SUCCESS) {
        error = path ? SetNamedSecurityInfoW(const_cast<wchar_t*>(path), type, DACL_SECURITY_INFORMATION, nullptr,
                                             nullptr, updated, nullptr)
                     : SetSecurityInfo(handle, type, DACL_SECURITY_INFORMATION, nullptr, nullptr, updated, nullptr);
    }
    if (updated) LocalFree(updated);
    if (descriptor) LocalFree(descriptor);
    LocalFree(packages);
    return error == ERROR_SUCCESS;
}

} // namespace

void ExplorerLink::PrepareSandboxedHost() {
    if (sandboxPrepared_) return;
    // The module file must be readable for the sandboxed host to load it.
    // Our own process must allow waiting on it, so the module can restore the
    // shell if we end without saying so (it watches us with a wait).
    const bool file = AllowAppPackages(modulePath_.c_str(), nullptr, SE_FILE_OBJECT,
                                       FILE_GENERIC_READ | FILE_GENERIC_EXECUTE);
    const bool process = AllowAppPackages(nullptr, GetCurrentProcess(), SE_KERNEL_OBJECT, SYNCHRONIZE);
    sandboxPrepared_ = file && process;
}

DWORD ExplorerLink::HostProcessId() const {
    // The taskbar's window names the right Explorer (there may be other
    // explorer.exe processes for folder windows).
    if (surface_ == Surface::Taskbar) return TaskbarProcessId();
    // Looking through every process takes some 20 ms, and a slider asks many
    // times a second. As long as the last host has the module's window, it runs.
    const DWORD last = lastHost_;
    if (last && FindModuleWindow(last)) return last;
    const DWORD host = FindHost(surface_);
    lastHost_ = host;
    return host;
}

ExplorerLink::ExplorerLink(std::wstring modulePath, Surface surface)
    : modulePath_(std::move(modulePath)), surface_(surface),
      setGlass_(RegisterWindowMessageW(explorer::kSetGlassMessage)),
      status_(RegisterWindowMessageW(explorer::kStatusMessage)),
      applied_(RegisterWindowMessageW(explorer::kAppliedMessage)),
      dump_(RegisterWindowMessageW(explorer::kDumpTreeMessage)) {}

ExplorerLink::~ExplorerLink() {
    if (worker_.joinable()) worker_.join();
}

void ExplorerLink::NotifyWhenConnected(HWND window, UINT message, WPARAM id) {
    notify_ = window;
    notifyMessage_ = message;
    notifyId_ = id;
}

HWND ExplorerLink::FindModuleWindow(DWORD hostPid) const {
    HWND window = nullptr;
    while ((window = FindWindowExW(HWND_MESSAGE, window, explorer::kWindowClass, nullptr)) != nullptr) {
        DWORD pid = 0;
        GetWindowThreadProcessId(window, &pid);
        if (pid == hostPid) return window;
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
    const DWORD pid = HostProcessId();
    if (!pid) return Result::NoHost;

    if (HWND existing = FindModuleWindow(pid)) {
        // Reading another process's window title asks nothing of it, so this
        // works while the host is suspended.
        wchar_t title[64] = {};
        GetWindowTextW(existing, title, static_cast<int>(std::size(title)));
        if (std::wcscmp(title, explorer::kWindowTitle) != 0) return Result::WrongVersion;
        window = existing;
        return Result::Ok;
    }

    if (GetFileAttributesW(modulePath_.c_str()) == INVALID_FILE_ATTRIBUTES) return Result::ModuleMissing;
    if (HostIsSandboxed(surface_)) PrepareSandboxedHost();

    HMODULE xaml = LoadLibraryExW(L"Windows.UI.Xaml.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!xaml) return Result::LoadFailed;
    auto initialize = reinterpret_cast<InitializeXamlDiagnosticsExFn>(
        reinterpret_cast<void*>(GetProcAddress(xaml, "InitializeXamlDiagnosticsEx")));
    HRESULT hr = E_FAIL;
    if (initialize) {
        // One at a time: the links load in the background, and all of them
        // use these names.
        static std::mutex naming;
        std::lock_guard lock(naming);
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
    if (look) look_ = Sanitize(*look);
    if (notify_) {
        if (connecting_) return Result::Connecting;
        const DWORD pid = HostProcessId();
        if (!pid) return Result::NoHost;
        if (!FindModuleWindow(pid)) return IsSuspended(pid) ? Result::Asleep : ConnectInBackground();
    }
    HWND window = nullptr;
    const Result result = Connect(window, L"");
    if (result != Result::Ok) return result;
    return Post(window, glass) ? Result::Ok : Result::NotResponding;
}

ExplorerLink::Result ExplorerLink::ConnectInBackground() {
    if (worker_.joinable()) worker_.join(); // it is done: connecting_ is false
    connecting_ = true;
    try {
        worker_ = std::thread([this] {
            const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            HWND window = nullptr;
            const Result result = Connect(window, L"");
            if (SUCCEEDED(com)) CoUninitialize();
            connecting_ = false;
            PostMessageW(notify_, notifyMessage_, notifyId_, static_cast<LPARAM>(result));
        });
    } catch (const std::system_error&) {
        connecting_ = false;
        return Result::LoadFailed;
    }
    return Result::Connecting;
}

void ExplorerLink::Restore() {
    const DWORD pid = HostProcessId();
    if (!pid) return;
    if (HWND window = FindModuleWindow(pid)) Post(window, false);
}

bool ExplorerLink::Post(HWND window, bool glass) const {
    GlassRequest request;
    request.enabled = glass;
    request.look = look_;
    // lParam: our process id, so the module restores the surface if we are killed.
    return setGlass_ && PostMessageW(window, setGlass_, PackGlassRequest(request),
                                     static_cast<LPARAM>(GetCurrentProcessId()));
}

int ExplorerLink::Count(UINT message) {
    const DWORD pid = HostProcessId();
    HWND window = pid ? FindModuleWindow(pid) : nullptr;
    LRESULT reply = 0;
    if (!window || !Send(window, message, 0, reply) || reply < explorer::kReplyOk) return -1;
    return static_cast<int>(reply - explorer::kReplyOk);
}

int ExplorerLink::TrackedTargets() { return Count(status_); }

int ExplorerLink::AppliedTargets() { return Count(applied_); }

ExplorerLink::Result ExplorerLink::DumpTree() {
    HWND window = nullptr;
    const DWORD pid = HostProcessId();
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
    case Result::NoHost:
        return L"not running yet";
    case Result::ModuleMissing:
        return L"lumen-explorer.dll is missing next to lumen-glass.exe";
    case Result::LoadFailed:
        return L"Windows refused to load the module";
    case Result::NotResponding:
        return L"the module is not responding";
    case Result::WrongVersion:
        return L"a module from another Lumen Glass version is loaded; restart Explorer, or sign out and in";
    case Result::Asleep:
        return L"asleep until it opens";
    case Result::Connecting:
        return L"starting";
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
