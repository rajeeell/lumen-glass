// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#include "dwm/symbols.h"

#include <windows.h>
#include <dbghelp.h>
#include <winhttp.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <map>
#include <mutex>
#include <vector>

#include "win/unique_handle.h"

namespace lumen::dwm {

namespace {

constexpr LONGLONG kMaxPdbBytes = 256LL * 1024 * 1024;
constexpr wchar_t kSymbolServer[] = L"msdl.microsoft.com";
constexpr wchar_t kSymbolRoot[] = L"/download/symbols/";

// dbghelp is not thread-safe, and each session needs a handle of its own.
std::mutex g_dbghelp;
std::atomic<uintptr_t> g_nextSession{0x4C470000};

bool Exists(const std::wstring& path) {
    const DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}

std::wstring ErrorText(const wchar_t* what, DWORD error) {
    return std::wstring(what) + L" (error " + std::to_wstring(error) + L")";
}

struct InternetHandle {
    HINTERNET handle = nullptr;
    ~InternetHandle() {
        if (handle) WinHttpCloseHandle(handle);
    }
};

} // namespace

std::optional<PdbIdentity> ReadFileIdentity(const std::wstring& dllPath) {
    UniqueHandle file(CreateFileW(dllPath.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    LARGE_INTEGER size{};
    if (!file || !GetFileSizeEx(file.Get(), &size) || size.QuadPart <= 0 || size.QuadPart > 128LL * 1024 * 1024) {
        return std::nullopt;
    }
    std::vector<uint8_t> bytes(static_cast<size_t>(size.QuadPart));
    DWORD read = 0;
    if (!ReadFile(file.Get(), bytes.data(), static_cast<DWORD>(bytes.size()), &read, nullptr) ||
        read != bytes.size()) {
        return std::nullopt;
    }
    return ReadPdbIdentity(bytes, PeLayout::File);
}

std::wstring CachedPdb(const PdbIdentity& identity, const std::wstring& cache) {
    const std::wstring relative = SymbolPath(identity, L'\\');
    if (relative.empty()) return {};
    const std::wstring path = cache + L"\\" + relative;
    return Exists(path) ? path : std::wstring();
}

std::wstring DownloadPdb(const PdbIdentity& identity, const std::wstring& cache, std::wstring& error) {
    const std::wstring relative = SymbolPath(identity, L'\\');
    if (relative.empty()) {
        error = L"the DLL names an unusual PDB";
        return {};
    }
    const std::wstring path = cache + L"\\" + relative;
    if (Exists(path)) return path;

    // cache\name.pdb\KEY\ (two folders).
    const std::wstring keyFolder = path.substr(0, path.find_last_of(L'\\'));
    const std::wstring nameFolder = keyFolder.substr(0, keyFolder.find_last_of(L'\\'));
    for (const std::wstring& folder : {nameFolder, keyFolder}) {
        if (!CreateDirectoryW(folder.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) {
            error = ErrorText(L"cannot create the symbol cache", GetLastError());
            return {};
        }
    }

    InternetHandle session{WinHttpOpen(L"LumenGlass", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                                       WINHTTP_NO_PROXY_BYPASS, 0)};
    InternetHandle connection{session.handle ? WinHttpConnect(session.handle, kSymbolServer,
                                                              INTERNET_DEFAULT_HTTPS_PORT, 0)
                                             : nullptr};
    const std::wstring object = kSymbolRoot + SymbolPath(identity, L'/');
    InternetHandle request{connection.handle ? WinHttpOpenRequest(connection.handle, L"GET", object.c_str(), nullptr,
                                                                  WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                                                  WINHTTP_FLAG_SECURE)
                                             : nullptr};
    if (!request.handle || !WinHttpSendRequest(request.handle, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                                               WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(request.handle, nullptr)) {
        error = ErrorText(L"cannot reach the symbol server", GetLastError());
        return {};
    }
    DWORD status = 0;
    DWORD statusSize = sizeof(status);
    WinHttpQueryHeaders(request.handle, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize, WINHTTP_NO_HEADER_INDEX);
    if (status != 200) {
        error = L"the symbol server answered " + std::to_wstring(status);
        return {};
    }

    const std::wstring temporary = path + L".download";
    UniqueHandle file(
        CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!file) {
        error = ErrorText(L"cannot write the symbol cache", GetLastError());
        return {};
    }
    std::vector<uint8_t> buffer(256 * 1024);
    LONGLONG total = 0;
    bool ok = true;
    for (;;) {
        DWORD read = 0;
        if (!WinHttpReadData(request.handle, buffer.data(), static_cast<DWORD>(buffer.size()), &read)) {
            error = ErrorText(L"the download broke off", GetLastError());
            ok = false;
            break;
        }
        if (read == 0) break;
        total += read;
        DWORD written = 0;
        if (total > kMaxPdbBytes || !WriteFile(file.Get(), buffer.data(), read, &written, nullptr) ||
            written != read) {
            error = total > kMaxPdbBytes ? L"the PDB is larger than expected" : L"cannot write the PDB";
            ok = false;
            break;
        }
    }
    file.Reset();
    if (!ok || !MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        if (ok) error = ErrorText(L"cannot keep the PDB", GetLastError());
        DeleteFileW(temporary.c_str());
        return {};
    }
    return path;
}

struct Symbols::Data {
    std::map<std::string, uint32_t, std::less<>> byName; // decorated name -> address
    std::vector<std::pair<uint32_t, std::wstring>> byAddress; // sorted, readable names
};

Symbols::Symbols(std::unique_ptr<Data> data) : data_(std::move(data)) {}
Symbols::~Symbols() = default;

std::unique_ptr<Symbols> Symbols::Load(const std::wstring& dllPath, const std::wstring& pdbFolder,
                                       std::wstring& error) {
    const auto identity = ReadFileIdentity(dllPath);
    if (!identity) {
        error = L"cannot read the build of " + dllPath;
        return nullptr;
    }
    std::lock_guard lock(g_dbghelp);
    const auto session = reinterpret_cast<HANDLE>(g_nextSession.fetch_add(4));
    SymSetOptions(SYMOPT_PUBLICS_ONLY | SYMOPT_FAIL_CRITICAL_ERRORS | SYMOPT_NO_PROMPTS | SYMOPT_EXACT_SYMBOLS);
    if (!SymInitializeW(session, pdbFolder.c_str(), FALSE)) {
        error = ErrorText(L"dbghelp did not start", GetLastError());
        return nullptr;
    }
    auto data = std::make_unique<Data>();
    constexpr DWORD64 kBase = 0x10000000;
    IMAGEHLP_MODULEW64 module{};
    module.SizeOfStruct = sizeof(module);
    const bool loaded = SymLoadModuleExW(session, nullptr, dllPath.c_str(), nullptr, kBase, 0, nullptr, 0) != 0 &&
                        SymGetModuleInfoW64(session, kBase, &module);
    // SYMOPT_EXACT_SYMBOLS makes dbghelp refuse a PDB of another build; check
    // the identity too, so that nothing else is ever used.
    if (!loaded || module.SymType != SymPdb || std::memcmp(&module.PdbSig70, identity->guid.data(), 16) != 0 ||
        module.PdbAge != identity->age) {
        error = L"no matching PDB for " + dllPath + L" in " + pdbFolder;
        SymCleanup(session);
        return nullptr;
    }
    struct Context {
        Data* data;
    } context{data.get()};
    SymEnumSymbolsW(
        session, kBase, L"*",
        [](PSYMBOL_INFOW symbol, ULONG, PVOID user) -> BOOL {
            auto* d = static_cast<Context*>(user)->data;
            const auto rva = static_cast<uint32_t>(symbol->Address - kBase);
            // NameLen may count the closing zero.
            const std::wstring decorated(symbol->Name, wcsnlen(symbol->Name, symbol->NameLen));
            wchar_t readable[512];
            if (!UnDecorateSymbolNameW(symbol->Name, readable, 512, UNDNAME_NAME_ONLY)) {
                wcsncpy_s(readable, symbol->Name, _TRUNCATE);
            }
            // Decorated names are plain ASCII.
            std::string narrow;
            narrow.reserve(decorated.size());
            for (const wchar_t c : decorated) narrow.push_back(c < 0x80 ? static_cast<char>(c) : '?');
            d->byName.emplace(std::move(narrow), rva);
            d->byAddress.emplace_back(rva, readable);
            return TRUE;
        },
        &context);
    SymCleanup(session);
    std::sort(data->byAddress.begin(), data->byAddress.end());
    if (data->byName.empty()) {
        error = L"the PDB has no symbols";
        return nullptr;
    }
    return std::unique_ptr<Symbols>(new Symbols(std::move(data)));
}

std::optional<uint32_t> Symbols::Rva(std::string_view decoratedName) const {
    const auto found = data_->byName.find(decoratedName);
    if (found == data_->byName.end()) return std::nullopt;
    return found->second;
}

std::wstring Symbols::NameAt(uint32_t rva) const {
    const auto& list = data_->byAddress;
    auto next = std::upper_bound(list.begin(), list.end(), rva,
                                 [](uint32_t value, const auto& entry) { return value < entry.first; });
    if (next == list.begin()) return L"?";
    const auto& [start, name] = *(next - 1);
    if (rva == start) return name;
    wchar_t offset[16];
    swprintf_s(offset, L"+0x%X", rva - start);
    return name + offset;
}

uint32_t Symbols::SizeAt(uint32_t rva) const {
    const auto& list = data_->byAddress;
    const auto next = std::upper_bound(list.begin(), list.end(), rva,
                                       [](uint32_t value, const auto& entry) { return value < entry.first; });
    return next == list.end() ? 0 : next->first - rva;
}

size_t Symbols::Count() const { return data_->byName.size(); }

} // namespace lumen::dwm
