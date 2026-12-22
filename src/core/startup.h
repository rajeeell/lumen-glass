// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// Starting with Windows: the command written to the user's Run key, and
// reading back what is there. Pure code: unit tested in tests/unit.

#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace lumen {

// The command Windows runs at sign-in: the quoted program path, plus
// --config-dir when the settings are not in the default folder (a portable
// copy). Quoted so that CommandLineToArgvW reads paths with spaces, and with
// a trailing backslash, back exactly.
std::wstring StartupCommand(std::wstring_view executable, std::wstring_view configDir);

// Whether a Run key command starts `executable`. The path is compared
// without regard to ASCII case, quoted or not.
bool StartupCommandRunsExecutable(std::wstring_view command, std::wstring_view executable);

// Whether a Run key command starts some other copy of the same program with
// its default settings: the same file name in another folder, and no options
// (a portable copy has --config-dir and stays as it is).
bool StartupCommandRunsAnotherCopy(std::wstring_view command, std::wstring_view executable);

// Task Manager's "Startup apps" page records its choice in a binary value
// whose first byte is even when the app may start and odd when the user
// disabled it. Missing or empty data means Task Manager made no choice.
bool StartupDisabledByUser(const std::vector<uint8_t>& approved);

} // namespace lumen
