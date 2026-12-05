// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#include "core/options.h"

namespace lumen {

bool IsValidInstanceName(std::wstring_view name) {
    if (name.empty() || name.size() > 32) return false;
    for (wchar_t c : name) {
        const bool ok = (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') ||
                        (c >= L'0' && c <= L'9') || c == L'.' || c == L'-' || c == L'_';
        if (!ok) return false;
    }
    return true;
}

CommandLineResult ParseCommandLine(const std::vector<std::wstring>& args) {
    CommandLineResult result;
    for (size_t i = 0; i < args.size(); ++i) {
        const std::wstring& arg = args[i];
        // Reads the value after an option. A missing value, or another option in
        // its place, is an error rather than something to guess about.
        auto takeValue = [&](std::wstring& out) {
            if (i + 1 >= args.size() || args[i + 1].empty() || args[i + 1].starts_with(L"--")) {
                result.error = arg + L" needs a value.";
                return false;
            }
            out = args[++i];
            return true;
        };

        if (arg == L"--help" || arg == L"-h" || arg == L"/?") {
            result.value.showHelp = true;
        } else if (arg == L"--dump-start") {
            result.value.dumpStart = true;
        } else if (arg == L"--dump-taskbar") {
            result.value.dumpTaskbar = true;
        } else if (arg == L"--no-explorer") {
            result.value.noExplorer = true;
        } else if (arg == L"--config-dir") {
            if (!takeValue(result.value.configDir)) return result;
        } else if (arg == L"--instance") {
            if (!takeValue(result.value.instance)) return result;
            if (!IsValidInstanceName(result.value.instance)) {
                result.error = L"--instance must be 1 to 32 letters, digits, '.', '-' or '_'.";
                return result;
            }
        } else {
            result.error = L"Unknown argument: " + arg;
            return result;
        }
    }
    return result;
}

std::wstring_view CommandLineHelp() {
    return L"Usage: lumen-glass [--config-dir <folder>] [--instance <name>] [--no-explorer]\n"
           L"       lumen-glass --dump-taskbar | --dump-start\n"
           L"\n"
           L"  --config-dir <folder>  Where settings.ini lives. Default: %APPDATA%\\LumenGlass\n"
           L"  --instance <name>      Run a separate copy, used by the tests. Default: default\n"
           L"  --no-explorer          Leave the taskbar and Start alone (used by the tests)\n"
           L"  --dump-taskbar         Write the taskbar's element tree to\n"
           L"                         %TEMP%\\LumenGlass\\taskbar-tree.txt, then exit\n"
           L"  --dump-start           Write the Start menu's element tree to\n"
           L"                         %TEMP%\\LumenGlass\\start-tree.txt, then exit\n"
           L"  --help                 Show this text";
}

} // namespace lumen
