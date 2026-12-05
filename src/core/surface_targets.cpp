// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#include "core/surface_targets.h"

#include <cwctype>

namespace lumen {

namespace {

bool EqualsIgnoringCase(std::wstring_view a, std::wstring_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::towlower(a[i]) != std::towlower(b[i])) return false;
    }
    return true;
}

} // namespace

std::optional<Surface> BackgroundCandidate(std::wstring_view type, std::wstring_view name) {
    // The taskbar's tinted background layer.
    if (type == L"Windows.UI.Xaml.Shapes.Rectangle" && name == L"BackgroundFill") return Surface::Taskbar;
    // The Start menu's acrylic, behind the menu and behind its side panel.
    if (type == L"Windows.UI.Xaml.Controls.Border" && name == L"AcrylicBorder") return Surface::Start;
    return std::nullopt;
}

bool IsSurfaceRootType(Surface surface, std::wstring_view type) {
    switch (surface) {
    case Surface::Taskbar:
        return type == L"Taskbar.TaskbarFrame";
    case Surface::Start:
        return type == L"StartMenu.StartBlendedFlexFrame";
    }
    return false;
}

const wchar_t* HostExecutable(Surface surface) {
    switch (surface) {
    case Surface::Taskbar:
        return L"explorer.exe";
    case Surface::Start:
        return L"StartMenuExperienceHost.exe";
    }
    return L"";
}

std::optional<Surface> SurfaceOfExecutable(std::wstring_view fileName) {
    for (const Surface surface : kAllSurfaces) {
        if (EqualsIgnoringCase(fileName, HostExecutable(surface))) return surface;
    }
    return std::nullopt;
}

const wchar_t* SurfaceName(Surface surface) {
    switch (surface) {
    case Surface::Taskbar:
        return L"taskbar";
    case Surface::Start:
        return L"start";
    }
    return L"";
}

} // namespace lumen
