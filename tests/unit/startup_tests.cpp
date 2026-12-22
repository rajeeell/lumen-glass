// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#include <windows.h>
#include <shellapi.h>

#include <string>
#include <vector>

#include "core/startup.h"
#include "test.h"

using namespace lumen;

namespace {

// How Windows will split the command when it starts the program.
std::vector<std::wstring> Split(const std::wstring& command) {
    std::vector<std::wstring> out;
    int argc = 0;
    if (LPWSTR* argv = CommandLineToArgvW(command.c_str(), &argc)) {
        for (int i = 0; i < argc; ++i) out.emplace_back(argv[i]);
        LocalFree(argv);
    }
    return out;
}

} // namespace

TEST(StartupCommandQuotesTheProgram) {
    const std::wstring command = StartupCommand(L"C:\\Program Files\\Lumen Glass\\lumen-glass.exe", L"");
    CHECK(command == L"\"C:\\Program Files\\Lumen Glass\\lumen-glass.exe\"");
    const auto args = Split(command);
    CHECK(args.size() == 1);
    CHECK(args[0] == L"C:\\Program Files\\Lumen Glass\\lumen-glass.exe");
}

TEST(StartupCommandKeepsAPortableSettingsFolder) {
    const auto args = Split(StartupCommand(L"D:\\Tools\\lumen-glass.exe", L"D:\\Tools\\My settings"));
    CHECK(args.size() == 3);
    CHECK(args[1] == L"--config-dir");
    CHECK(args[2] == L"D:\\Tools\\My settings");
}

TEST(StartupCommandSurvivesATrailingBackslash) {
    // "C:\" quoted naively ends in \" which CommandLineToArgvW reads as a quote.
    for (const wchar_t* dir : {L"E:\\", L"C:\\Settings\\", L"C:\\a\\\\"}) {
        const auto args = Split(StartupCommand(L"C:\\lg\\lumen-glass.exe", dir));
        CHECK(args.size() == 3);
        CHECK(args.size() == 3 && args[2] == dir);
    }
}

TEST(StartupCommandIsRecognised) {
    const wchar_t* exe = L"C:\\Program Files\\Lumen Glass\\lumen-glass.exe";
    CHECK(StartupCommandRunsExecutable(StartupCommand(exe, L""), exe));
    CHECK(StartupCommandRunsExecutable(StartupCommand(exe, L"D:\\x"), exe));
    CHECK(StartupCommandRunsExecutable(L"  \"c:\\program files\\lumen glass\\LUMEN-GLASS.EXE\"  ", exe));
    CHECK(StartupCommandRunsExecutable(L"C:\\Program Files\\Lumen Glass\\lumen-glass.exe", exe));
    CHECK(StartupCommandRunsExecutable(L"C:\\lg\\lumen-glass.exe --config-dir x", L"C:\\lg\\lumen-glass.exe"));
}

TEST(OtherCommandsAreNotOurs) {
    const wchar_t* exe = L"C:\\lg\\lumen-glass.exe";
    CHECK(!StartupCommandRunsExecutable(L"\"C:\\old\\lumen-glass.exe\"", exe)); // the program moved
    CHECK(!StartupCommandRunsExecutable(L"\"C:\\lg\\lumen-glass.exe.bak\"", exe));
    CHECK(!StartupCommandRunsExecutable(L"\"C:\\lg\\lumen-glass.exe", exe)); // no closing quote
    CHECK(!StartupCommandRunsExecutable(L"", exe));
    CHECK(!StartupCommandRunsExecutable(L"   ", exe));
    CHECK(!StartupCommandRunsExecutable(L"\"\"", exe));
    CHECK(!StartupCommandRunsExecutable(L"\"C:\\lg\\lumen-glass.exe\"", L""));
}

TEST(AnotherCopyIsRecognised) {
    const wchar_t* exe = L"C:\\Apps\\LumenGlass-0.1.4\\lumen-glass.exe";
    CHECK(StartupCommandRunsAnotherCopy(L"\"C:\\Apps\\LumenGlass-0.1.3\\lumen-glass.exe\"", exe));
    CHECK(StartupCommandRunsAnotherCopy(StartupCommand(L"D:\\My tools\\Lumen-Glass.EXE", L""), exe));
    CHECK(StartupCommandRunsAnotherCopy(L" \"lumen-glass.exe\" ", exe));
    // This copy, a portable copy, other programs and broken entries are not.
    CHECK(!StartupCommandRunsAnotherCopy(StartupCommand(exe, L""), exe));
    CHECK(!StartupCommandRunsAnotherCopy(StartupCommand(L"D:\\x\\lumen-glass.exe", L"D:\\x\\cfg"), exe));
    CHECK(!StartupCommandRunsAnotherCopy(L"\"C:\\x\\other.exe\"", exe));
    CHECK(!StartupCommandRunsAnotherCopy(L"\"C:\\x\\not-lumen-glass.exe\"", exe));
    CHECK(!StartupCommandRunsAnotherCopy(L"C:\\x\\lumen-glass.exe", exe));
    CHECK(!StartupCommandRunsAnotherCopy(L"\"C:\\x\\lumen-glass.exe", exe));
    for (const wchar_t* odd : {L"", L"  ", L"\"", L"\"\"", L"\"\"\""}) CHECK(!StartupCommandRunsAnotherCopy(odd, exe));
    CHECK(!StartupCommandRunsAnotherCopy(L"\"C:\\x\\lumen-glass.exe\"", L""));
}

TEST(TaskManagerChoiceIsRead) {
    CHECK(!StartupDisabledByUser({}));
    CHECK(!StartupDisabledByUser({0x02, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}));
    CHECK(!StartupDisabledByUser({0x06}));
    CHECK(StartupDisabledByUser({0x03, 0, 0, 0, 0x10, 0x20, 0x30, 0x40, 0x50, 0x60, 0x70, 0x01}));
    CHECK(StartupDisabledByUser({0x07}));
}
