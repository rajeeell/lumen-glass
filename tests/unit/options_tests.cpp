// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#include "core/options.h"
#include "test.h"

using namespace lumen;

TEST(NoArgumentsGiveDefaults) {
    const auto r = ParseCommandLine({});
    CHECK(r.error.empty());
    CHECK(r.value.configDir.empty());
    CHECK(r.value.instance == L"default");
    CHECK(!r.value.showHelp);
}

TEST(OptionsAreRead) {
    const auto r = ParseCommandLine({L"--config-dir", L"C:\\Temp\\lg", L"--instance", L"soak-12"});
    CHECK(r.error.empty());
    CHECK(r.value.configDir == L"C:\\Temp\\lg");
    CHECK(r.value.instance == L"soak-12");
}

TEST(HelpIsRecognised) {
    for (const wchar_t* flag : {L"--help", L"-h", L"/?"}) CHECK(ParseCommandLine({flag}).value.showHelp);
}

TEST(MissingValuesAreErrors) {
    CHECK(!ParseCommandLine({L"--config-dir"}).error.empty());
    CHECK(!ParseCommandLine({L"--instance"}).error.empty());
    CHECK(!ParseCommandLine({L"--config-dir", L""}).error.empty());
    CHECK(!ParseCommandLine({L"--config-dir", L"--instance", L"x"}).error.empty());
}

TEST(UnknownArgumentsAreErrors) {
    const auto r = ParseCommandLine({L"--bogus"});
    CHECK(r.error.find(L"--bogus") != std::wstring::npos);
}

TEST(InstanceNamesAreRestricted) {
    CHECK(IsValidInstanceName(L"default"));
    CHECK(IsValidInstanceName(L"Soak_1.2-a"));
    CHECK(!IsValidInstanceName(L""));
    CHECK(!IsValidInstanceName(L"a\\b"));     // would escape the kernel namespace
    CHECK(!IsValidInstanceName(L"two words"));
    CHECK(!IsValidInstanceName(std::wstring(33, L'a')));
    CHECK(!IsValidInstanceName(L"caf\u00E9"));
    CHECK(!ParseCommandLine({L"--instance", L"Global\\x"}).error.empty());
}

TEST(ToolOptionsAreRead) {
    CHECK(ParseCommandLine({L"--dump-taskbar"}).value.dump == Surface::Taskbar);
    CHECK(ParseCommandLine({L"--dump-start"}).value.dump == Surface::Start);
    CHECK(ParseCommandLine({L"--dump-quick-settings"}).value.dump == Surface::QuickSettings);
    CHECK(ParseCommandLine({L"--dump-notifications"}).value.dump == Surface::Notifications);
    CHECK(ParseCommandLine({L"--dump-emoji-panel"}).value.dump == Surface::EmojiPanel);
    CHECK(!ParseCommandLine({L"--dump-flyouts"}).error.empty());
    CHECK(!ParseCommandLine({L"--dump-"}).error.empty());
    CHECK(ParseCommandLine({L"--no-explorer"}).value.noExplorer);
    const auto r = ParseCommandLine({});
    CHECK(!r.value.dump && !r.value.noExplorer);
    CHECK(!r.value.openSettings && !r.value.unload);
}

TEST(InstallerOptionsAreRead) {
    const auto open = ParseCommandLine({L"--open-settings"});
    CHECK(open.error.empty() && open.value.openSettings && !open.value.unload);
    const auto unload = ParseCommandLine({L"--unload"});
    CHECK(unload.error.empty() && unload.value.unload && !unload.value.openSettings);
    CHECK(!ParseCommandLine({L"--unload=now"}).error.empty());
}
