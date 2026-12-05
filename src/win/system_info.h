// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// Small facts about the system, shared by the controller and the DWM host.

#pragma once

#include <windows.h>

#include <string>

namespace lumen {

// The Windows build, such as "26300.7019", or empty if it cannot be read.
inline std::wstring WindowsBuild() {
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
inline long long NowSeconds() {
    FILETIME now{};
    GetSystemTimeAsFileTime(&now);
    const unsigned long long ticks =
        (static_cast<unsigned long long>(now.dwHighDateTime) << 32) | now.dwLowDateTime;
    return static_cast<long long>(ticks / 10000000ULL) - 11644473600LL;
}

} // namespace lumen
