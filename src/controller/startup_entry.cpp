// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#include "controller/startup_entry.h"

#include <windows.h>

#include <cstdint>
#include <cwchar>
#include <utility>
#include <vector>

#include "core/startup.h"

namespace lumen {

namespace {

constexpr wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kApprovedKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run";
constexpr wchar_t kValueName[] = L"LumenGlass";
constexpr DWORD kMaxValueBytes = 64 * 1024;

// Reads a registry value of the given type, or returns false.
bool ReadValue(const wchar_t* key, DWORD flags, std::vector<uint8_t>& data) {
    DWORD size = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, key, kValueName, flags, nullptr, nullptr, &size) != ERROR_SUCCESS ||
        size == 0 || size > kMaxValueBytes) {
        return false;
    }
    data.resize(size);
    if (RegGetValueW(HKEY_CURRENT_USER, key, kValueName, flags, nullptr, data.data(), &size) != ERROR_SUCCESS) {
        return false;
    }
    data.resize(size);
    return true;
}

// The command in the Run key, or empty.
std::wstring ReadCommand() {
    std::vector<uint8_t> bytes;
    // Either string type, read as stored; RegGetValueW null-terminates it.
    if (!ReadValue(kRunKey, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND, bytes)) return {};
    const auto* text = reinterpret_cast<const wchar_t*>(bytes.data());
    return std::wstring(text, wcsnlen(text, bytes.size() / sizeof(wchar_t)));
}

bool WriteCommand(const std::wstring& command) {
    const DWORD bytes = static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t));
    return RegSetKeyValueW(HKEY_CURRENT_USER, kRunKey, kValueName, REG_SZ, command.c_str(), bytes) == ERROR_SUCCESS;
}

bool DeleteValue(const wchar_t* key) {
    const LSTATUS status = RegDeleteKeyValueW(HKEY_CURRENT_USER, key, kValueName);
    return status == ERROR_SUCCESS || status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND;
}

} // namespace

StartupEntry::StartupEntry(std::wstring executable, std::wstring configDir)
    : executable_(std::move(executable)), configDir_(std::move(configDir)) {}

bool StartupEntry::Enabled() const {
    if (!StartupCommandRunsExecutable(ReadCommand(), executable_)) return false;
    std::vector<uint8_t> approved;
    if (ReadValue(kApprovedKey, RRF_RT_REG_BINARY, approved) && StartupDisabledByUser(approved)) return false;
    return true;
}

bool StartupEntry::SetEnabled(bool enabled) const {
    if (!enabled) {
        // Task Manager's record goes too, so nothing of ours is left behind.
        const bool removed = DeleteValue(kRunKey);
        DeleteValue(kApprovedKey);
        return removed;
    }
    if (executable_.empty()) return false;
    return WriteCommand(StartupCommand(executable_, configDir_)) && DeleteValue(kApprovedKey);
}

void StartupEntry::Follow() const {
    if (!configDir_.empty() || !StartupCommandRunsAnotherCopy(ReadCommand(), executable_)) return;
    WriteCommand(StartupCommand(executable_, configDir_)); // if it fails, the menu shows it unchecked
}

} // namespace lumen
