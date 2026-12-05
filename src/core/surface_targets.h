// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// Which XAML elements of the Windows 11 shell the module changes, and which
// process each one lives in. Pure code: unit tested. See docs/EXPLORER.md for
// how these were found.

#pragma once

#include <cstddef>
#include <iterator>
#include <optional>
#include <string_view>

namespace lumen {

// A part of the shell that gets glass. Each lives in its own process.
enum class Surface {
    Taskbar,       // in explorer.exe
    Start,         // the Start menu, in StartMenuExperienceHost.exe
    QuickSettings, // quick settings and its media card, in ShellHost.exe
    Notifications, // the notification center, calendar and pop-up
                   // notifications, in ShellExperienceHost.exe
};

inline constexpr Surface kAllSurfaces[] = {Surface::Taskbar, Surface::Start, Surface::QuickSettings,
                                           Surface::Notifications};
inline constexpr size_t kSurfaceCount = std::size(kAllSurfaces);

// The surface an element may be the background of. It is still checked to be
// inside that surface (IsSurfaceRootType on an ancestor) before it is changed.
std::optional<Surface> BackgroundCandidate(std::wstring_view type, std::wstring_view name);

// True for the XAML type at the root of the surface (or of one of its parts).
bool IsSurfaceRootType(Surface surface, std::wstring_view type);

// The executable that hosts the surface, such as L"explorer.exe".
const wchar_t* HostExecutable(Surface surface);

// The surface hosted by an executable (file name only, any case), if any.
std::optional<Surface> SurfaceOfExecutable(std::wstring_view fileName);

// A short English name, for messages and file names: "taskbar", "start",
// "quick-settings", "notifications".
const wchar_t* SurfaceName(Surface surface);

// How the glass replaces the surface's own background:
//   false (the taskbar): Windows' tinted layer is hidden and the glass shows
//         what is behind the window itself;
//   true (the panels): only Windows' own acrylic brush can see behind the
//         window, so it is kept with its tint turned off and the glass is
//         drawn over it.
bool KeepsWindowsAcrylic(Surface surface);

// Whether the surface's process runs sandboxed (an AppContainer): it can
// only read the module, and wait on our process, if we allow app packages to.
bool HostIsSandboxed(Surface surface);

} // namespace lumen
