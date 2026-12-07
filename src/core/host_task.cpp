// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#include "core/host_task.h"

#include "core/lens_plan.h"

namespace lumen {

std::wstring HostTaskName(std::wstring_view userSid) {
    return L"Lumen Glass DWM host " + std::wstring(userSid);
}

std::wstring HostTaskArguments(std::wstring_view settingsPath) {
    // A Windows path cannot hold a quote, so quoting is enough.
    return L"--settings \"" + std::wstring(settingsPath) + L"\"";
}

std::wstring XmlEscape(std::wstring_view text) {
    std::wstring escaped;
    escaped.reserve(text.size());
    for (const wchar_t c : text) {
        switch (c) {
        case L'&':
            escaped += L"&amp;";
            break;
        case L'<':
            escaped += L"&lt;";
            break;
        case L'>':
            escaped += L"&gt;";
            break;
        case L'"':
            escaped += L"&quot;";
            break;
        case L'\'':
            escaped += L"&apos;";
            break;
        default:
            escaped += c;
        }
    }
    return escaped;
}

std::wstring HostTaskXml(std::wstring_view userSid, std::wstring_view hostPath, std::wstring_view settingsPath) {
    return L"<Task version=\"1.2\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\">"
           L"<RegistrationInfo><Description>Starts the Lumen Glass DWM host, which puts the glass lens into "
           L"the Desktop Window Manager. Lumen Glass starts it; it has no trigger.</Description>"
           L"</RegistrationInfo>"
           L"<Principals><Principal id=\"User\"><UserId>" +
           XmlEscape(userSid) +
           L"</UserId><LogonType>InteractiveToken</LogonType><RunLevel>HighestAvailable</RunLevel>"
           L"</Principal></Principals>"
           L"<Settings>"
           L"<MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy>"
           L"<DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>"
           L"<StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>"
           L"<AllowHardTerminate>true</AllowHardTerminate>"
           L"<StartWhenAvailable>false</StartWhenAvailable>"
           L"<AllowStartOnDemand>true</AllowStartOnDemand>"
           L"<Enabled>true</Enabled>"
           L"<ExecutionTimeLimit>PT0S</ExecutionTimeLimit>"
           L"<Priority>5</Priority>"
           L"<IdleSettings><StopOnIdleEnd>false</StopOnIdleEnd><RestartOnIdle>false</RestartOnIdle></IdleSettings>"
           L"</Settings>"
           L"<Actions Context=\"User\"><Exec><Command>" +
           XmlEscape(hostPath) + L"</Command><Arguments>" + XmlEscape(HostTaskArguments(settingsPath)) +
           L"</Arguments></Exec></Actions>"
           L"</Task>";
}

bool LensWanted(const Settings& settings) { return !PlanLens(settings, {1.0f}).ranges.empty(); }

} // namespace lumen
