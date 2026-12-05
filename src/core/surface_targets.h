// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// Which XAML elements of the Windows 11 shell the module changes, and which
// process each one lives in. Pure code: unit tested. See docs/EXPLORER.md for
// how these were found.

#pragma once

#include <optional>
#include <string_view>

namespace lumen {

// A part of the shell that gets glass.
enum class Surface {
    Taskbar, // in explorer.exe
    Start,   // the Start menu, in StartMenuExperienceHost.exe
};

inline constexpr Surface kAllSurfaces[] = {Surface::Taskbar, Surface::Start};

// The surface an element may be the background of. It is still checked to be
// inside that surface (IsSurfaceRootType on an ancestor) before it is changed.
std::optional<Surface> BackgroundCandidate(std::wstring_view type, std::wstring_view name);

// True for the XAML type at the root of the surface.
bool IsSurfaceRootType(Surface surface, std::wstring_view type);

// The executable that hosts the surface, such as L"explorer.exe".
const wchar_t* HostExecutable(Surface surface);

// The surface hosted by an executable (file name only, any case), if any.
std::optional<Surface> SurfaceOfExecutable(std::wstring_view fileName);

// A short English name, for messages and file names: "taskbar", "start".
const wchar_t* SurfaceName(Surface surface);

} // namespace lumen
