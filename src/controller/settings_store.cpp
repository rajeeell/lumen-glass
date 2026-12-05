// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#include "controller/settings_store.h"

#include <windows.h>
#include <knownfolders.h>
#include <shlobj.h>

#include <cstdint>
#include <utility>
#include <vector>

#include "win/unique_handle.h"

namespace lumen {

namespace {

enum class ReadStatus { Ok, Missing, TooLarge, Failed };

ReadStatus ReadWholeFile(const std::wstring& path, std::vector<uint8_t>& bytes) {
    // Share everything, so an editor saving the file at the same moment is never blocked.
    UniqueHandle file(CreateFileW(path.c_str(), GENERIC_READ,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!file) {
        const DWORD error = GetLastError();
        return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ? ReadStatus::Missing
                                                                              : ReadStatus::Failed;
    }
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file.Get(), &size) || size.QuadPart < 0) return ReadStatus::Failed;
    if (static_cast<unsigned long long>(size.QuadPart) > kMaxSettingsBytes) return ReadStatus::TooLarge;

    bytes.resize(static_cast<size_t>(size.QuadPart));
    size_t total = 0;
    while (total < bytes.size()) {
        DWORD read = 0;
        if (!ReadFile(file.Get(), bytes.data() + total, static_cast<DWORD>(bytes.size() - total), &read,
                      nullptr)) {
            return ReadStatus::Failed;
        }
        if (read == 0) break; // the file shrank while we read it; use what is there
        total += read;
    }
    bytes.resize(total);
    return ReadStatus::Ok;
}

} // namespace

SettingsStore::SettingsStore(std::wstring directory)
    : directory_(std::move(directory)), path_(directory_ + L"\\settings.ini") {}

LoadResult SettingsStore::Load() const {
    std::vector<uint8_t> bytes;
    switch (ReadWholeFile(path_, bytes)) {
    case ReadStatus::Ok:
        return {SettingsFromIni(IniDocument::Parse(DecodeTextFile(bytes))), LoadStatus::Loaded};
    case ReadStatus::Missing:
        return {Settings{}, WriteDefaultFile() ? LoadStatus::CreatedDefault : LoadStatus::Failed};
    case ReadStatus::TooLarge:
        return {Settings{}, LoadStatus::TooLarge};
    case ReadStatus::Failed:
        break;
    }
    return {Settings{}, LoadStatus::Failed};
}

bool SettingsStore::WriteDefaultFile() const {
    const int created = SHCreateDirectoryExW(nullptr, directory_.c_str(), nullptr);
    if (created != ERROR_SUCCESS && created != ERROR_ALREADY_EXISTS && created != ERROR_FILE_EXISTS) {
        return false;
    }
    // CREATE_NEW: never overwrite a file that appeared in the meantime.
    UniqueHandle file(CreateFileW(path_.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                  FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!file) return false;
    const std::string text = WideToUtf8(DefaultSettingsText());
    DWORD written = 0;
    const bool ok = WriteFile(file.Get(), text.data(), static_cast<DWORD>(text.size()), &written, nullptr) &&
                    written == text.size();
    file.Reset();
    if (!ok) DeleteFileW(path_.c_str()); // a half-written file would be worse than none
    return ok;
}

bool ReadTextFile(const std::wstring& path, std::wstring& text) {
    std::vector<uint8_t> bytes;
    if (ReadWholeFile(path, bytes) != ReadStatus::Ok) return false;
    text = DecodeTextFile(bytes);
    return true;
}

bool WriteTextFileAtomically(const std::wstring& path, const std::wstring& text) {
    const size_t slash = path.find_last_of(L'\\');
    if (slash != std::wstring::npos) {
        const std::wstring directory = path.substr(0, slash);
        const int created = SHCreateDirectoryExW(nullptr, directory.c_str(), nullptr);
        if (created != ERROR_SUCCESS && created != ERROR_ALREADY_EXISTS && created != ERROR_FILE_EXISTS) {
            return false;
        }
    }
    const std::wstring temporary = path + L".tmp";
    const std::string utf8 = WideToUtf8(text);
    {
        UniqueHandle file(CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                      FILE_ATTRIBUTE_NORMAL, nullptr));
        if (!file) return false;
        DWORD written = 0;
        const bool ok = WriteFile(file.Get(), utf8.data(), static_cast<DWORD>(utf8.size()), &written, nullptr) &&
                        written == utf8.size() && FlushFileBuffers(file.Get());
        if (!ok) {
            file.Reset();
            DeleteFileW(temporary.c_str());
            return false;
        }
    }
    if (!MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(temporary.c_str());
        return false;
    }
    return true;
}

std::wstring DefaultConfigDirectory() {
    PWSTR appData = nullptr;
    std::wstring result;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, KF_FLAG_DEFAULT, nullptr, &appData))) {
        result = std::wstring(appData) + L"\\LumenGlass";
    }
    CoTaskMemFree(appData);
    return result;
}

std::wstring AbsolutePath(const std::wstring& path) {
    const DWORD needed = GetFullPathNameW(path.c_str(), 0, nullptr, nullptr);
    if (needed == 0) return {};
    std::wstring result(needed, L'\0');
    const DWORD length = GetFullPathNameW(path.c_str(), needed, result.data(), nullptr);
    if (length == 0 || length >= needed) return {};
    result.resize(length);
    while (result.size() > 3 && (result.back() == L'\\' || result.back() == L'/')) result.pop_back();
    return result;
}

} // namespace lumen
