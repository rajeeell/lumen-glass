// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// The scheduled task that starts the DWM host (see docs/DWM.md, "How Lumen
// Glass starts the host"). The host must run elevated; a task that runs it
// with the user's highest rights can be started by that user without a
// prompt, so the controller asks for administrator rights once, to set the
// task up, and not each time it starts. Pure: unit tested in tests/unit.

#pragma once

#include <string>
#include <string_view>

#include "core/settings.h"

namespace lumen {

// The host's own files, as installed into %ProgramData%\LumenGlass (a folder
// only administrators can change) and found next to lumen-glass.exe.
inline constexpr wchar_t kHostExecutable[] = L"lumen-dwm-host.exe";
inline constexpr wchar_t kDwmModule[] = L"lumen-dwm.dll";

// Events of a running host, in the signed-in session; anyone signed in may
// set and wait for them. Stop (manual reset): the host pauses the lens and
// ends. Reload: it reads the settings again. Lens: set by the host each time
// it told the module about the lens (the controller then has the taskbar
// make its glass again, so DWM builds its effect with the new lens).
inline constexpr wchar_t kHostStopEvent[] = L"Local\\LumenGlassDwmHostStop";
inline constexpr wchar_t kHostReloadEvent[] = L"Local\\LumenGlassDwmHostReload";
inline constexpr wchar_t kHostLensEvent[] = L"Local\\LumenGlassDwmHostLens";

// The task's name for one user (their SID as text): one task per user who
// set it up.
std::wstring HostTaskName(std::wstring_view userSid);

// The host's arguments in the task: --settings and the quoted path.
std::wstring HostTaskArguments(std::wstring_view settingsPath);

// The task's definition: runs `hostPath` with HostTaskArguments, as the user
// `userSid` signed in at the PC with their highest rights, when started (it
// has no trigger), with no time limit, on battery too, one copy at a time.
std::wstring HostTaskXml(std::wstring_view userSid, std::wstring_view hostPath, std::wstring_view settingsPath);

// Text with &, <, >, " and ' written as XML entities.
std::wstring XmlEscape(std::wstring_view text);

// Whether these settings ask for the lens in DWM, on any display: the glass
// on, Refraction above 0 and a surface the lens reaches on.
bool LensWanted(const Settings& settings);

} // namespace lumen
