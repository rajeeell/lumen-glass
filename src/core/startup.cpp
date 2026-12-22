// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#include "core/startup.h"

#include "core/text.h"

namespace lumen {

namespace {

// Quotes one argument the way CommandLineToArgvW reads it back. Windows
// paths never contain '"', so only backslashes before the closing quote need
// doubling ("C:\" would otherwise end in an escaped quote).
std::wstring Quote(std::wstring_view argument) {
    std::wstring out = L"\"";
    out += argument;
    size_t trailing = 0;
    while (trailing < argument.size() && argument[argument.size() - 1 - trailing] == L'\\') ++trailing;
    out.append(trailing, L'\\');
    out += L'"';
    return out;
}

std::wstring_view Trim(std::wstring_view text) {
    while (!text.empty() && (text.front() == L' ' || text.front() == L'\t')) text.remove_prefix(1);
    while (!text.empty() && (text.back() == L' ' || text.back() == L'\t')) text.remove_suffix(1);
    return text;
}

} // namespace

std::wstring StartupCommand(std::wstring_view executable, std::wstring_view configDir) {
    std::wstring command = Quote(executable);
    if (!configDir.empty()) {
        command += L" --config-dir ";
        command += Quote(configDir);
    }
    return command;
}

bool StartupCommandRunsExecutable(std::wstring_view command, std::wstring_view executable) {
    command = Trim(command);
    if (executable.empty() || command.empty()) return false;
    std::wstring_view program;
    if (command.front() == L'"') {
        const size_t close = command.find(L'"', 1);
        if (close == std::wstring_view::npos) return false;
        program = command.substr(1, close - 1);
    } else {
        // Unquoted: the program ends at the first space, unless the whole
        // command is the path (Windows also starts unquoted paths with spaces).
        if (EqualsIgnoreCase(command, executable)) return true;
        program = command.substr(0, command.find(L' '));
    }
    return EqualsIgnoreCase(program, executable);
}

bool StartupCommandRunsAnotherCopy(std::wstring_view command, std::wstring_view executable) {
    command = Trim(command);
    if (executable.empty() || StartupCommandRunsExecutable(command, executable)) return false;
    // We always write a quoted path; anything else is not from us.
    if (command.size() < 3 || command.front() != L'"' || command.find(L'"', 1) != command.size() - 1) return false;
    const auto fileName = [](std::wstring_view path) { return path.substr(path.find_last_of(L"\\/") + 1); };
    return EqualsIgnoreCase(fileName(command.substr(1, command.size() - 2)), fileName(executable));
}

bool StartupDisabledByUser(const std::vector<uint8_t>& approved) {
    return !approved.empty() && (approved[0] & 1) != 0;
}

} // namespace lumen
