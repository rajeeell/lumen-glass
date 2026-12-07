// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#include "core/host_task.h"
#include "test.h"

#include <string>

using namespace lumen;

namespace {

bool Has(const std::wstring& text, const std::wstring& part) { return text.find(part) != std::wstring::npos; }

} // namespace

TEST(HostTaskNamesArePerUser) {
    CHECK(HostTaskName(L"S-1-5-21-1-2-3-1001") == L"Lumen Glass DWM host S-1-5-21-1-2-3-1001");
    CHECK(HostTaskName(L"S-1-5-21-1-2-3-1001") != HostTaskName(L"S-1-5-21-1-2-3-1002"));
}

TEST(HostTaskArgumentsQuoteThePath) {
    CHECK(HostTaskArguments(L"C:\\Users\\A B\\AppData\\Roaming\\LumenGlass\\settings.ini") ==
          L"--settings \"C:\\Users\\A B\\AppData\\Roaming\\LumenGlass\\settings.ini\"");
}

TEST(XmlIsEscaped) {
    CHECK(XmlEscape(L"plain") == L"plain");
    CHECK(XmlEscape(L"a&b<c>d\"e'f") == L"a&amp;b&lt;c&gt;d&quot;e&apos;f");
    CHECK(XmlEscape(L"") == L"");
}

TEST(HostTaskRunsTheHostElevatedWithoutATrigger) {
    const std::wstring xml = HostTaskXml(L"S-1-5-21-1-2-3-1001", L"C:\\ProgramData\\LumenGlass\\lumen-dwm-host.exe",
                                         L"C:\\Users\\R&D\\settings.ini");
    CHECK(Has(xml, L"<UserId>S-1-5-21-1-2-3-1001</UserId>"));
    CHECK(Has(xml, L"<LogonType>InteractiveToken</LogonType>"));
    CHECK(Has(xml, L"<RunLevel>HighestAvailable</RunLevel>"));
    CHECK(Has(xml, L"<Command>C:\\ProgramData\\LumenGlass\\lumen-dwm-host.exe</Command>"));
    // The path is escaped inside the quoted argument.
    CHECK(Has(xml, L"<Arguments>--settings &quot;C:\\Users\\R&amp;D\\settings.ini&quot;</Arguments>"));
    CHECK(Has(xml, L"<ExecutionTimeLimit>PT0S</ExecutionTimeLimit>"));
    CHECK(Has(xml, L"<DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>"));
    CHECK(Has(xml, L"<StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>"));
    CHECK(Has(xml, L"<MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy>"));
    CHECK(!Has(xml, L"<Triggers>"));
    CHECK(xml.rfind(L"<Task ", 0) == 0 && xml.size() > 7 && xml.substr(xml.size() - 7) == L"</Task>");
}

TEST(TheLensIsWantedOnlyWhenItWouldBend) {
    Settings settings;
    CHECK(LensWanted(settings)); // defaults: glass on, Refraction 24
    settings.refraction = 0.0f;
    CHECK(!LensWanted(settings));
    settings = Settings{};
    settings.enabled = false;
    CHECK(!LensWanted(settings));
    settings = Settings{};
    settings.taskbar = false;
    settings.start = false;
    settings.flyouts = false;
    CHECK(!LensWanted(settings));
    settings.start = true; // the shell's acrylic alone is enough
    CHECK(LensWanted(settings));
}
