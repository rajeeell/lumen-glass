// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// Command-line options of lumen-glass.exe. Pure code: unit tested in tests/unit.

#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/surface_targets.h"

namespace lumen {

struct CommandLine {
    std::wstring configDir;            // empty means %APPDATA%\LumenGlass
    std::wstring instance = L"default"; // lets tests run beside a real copy
    bool showHelp = false;
    std::optional<Surface> dump; // --dump-<surface name>: write its element tree to a file, then exit
    bool noExplorer = false;     // never load the module (used by the soak test)
    bool openSettings = false;   // show the settings window at once (the Start menu's shortcut)
    bool unload = false;         // quit the running copy, free the module's file, then exit (the installer)
};

struct CommandLineResult {
    CommandLine value;
    std::wstring error; // empty when the arguments were valid
};

// Parses the arguments that follow the program name.
CommandLineResult ParseCommandLine(const std::vector<std::wstring>& args);

// Instance names are 1 to 32 characters from A-Z, a-z, 0-9, '.', '-' and '_',
// because they become part of a kernel object name.
bool IsValidInstanceName(std::wstring_view name);

// The text shown for --help and after a bad argument.
std::wstring_view CommandLineHelp();

} // namespace lumen
