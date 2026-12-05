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

constexpr std::wstring_view kBorder = L"Windows.UI.Xaml.Controls.Border";
constexpr std::wstring_view kGrid = L"Windows.UI.Xaml.Controls.Grid";

} // namespace

std::optional<Surface> BackgroundCandidate(std::wstring_view type, std::wstring_view name) {
    // The taskbar's tinted background layer.
    if (type == L"Windows.UI.Xaml.Shapes.Rectangle" && name == L"BackgroundFill") return Surface::Taskbar;
    // The Start menu's acrylic, behind the menu and behind its side panel.
    if (type == kBorder && name == L"AcrylicBorder") return Surface::Start;
    // Quick settings: the toggles and sliders, and the media card above them.
    if (type == kGrid && (name == L"ControlCenterRegion" || name == L"MediaTransportControlsRegion")) {
        return Surface::QuickSettings;
    }
    // The notification list and the calendar, and each pop-up notification.
    if (type == kGrid && (name == L"NotificationCenterGrid" || name == L"CalendarCenterGrid")) {
        return Surface::Notifications;
    }
    if (type == kBorder && name == L"ToastBackgroundBorder") return Surface::Notifications;
    return std::nullopt;
}

bool IsSurfaceRootType(Surface surface, std::wstring_view type) {
    switch (surface) {
    case Surface::Taskbar:
        return type == L"Taskbar.TaskbarFrame";
    case Surface::Start:
        return type == L"StartMenu.StartBlendedFlexFrame";
    case Surface::QuickSettings:
        return type == L"ControlCenter.ControlCenterPage";
    case Surface::Notifications:
        return type == L"ActionCenter.NotificationCenterPage" || type == L"ActionCenter.ToastCenterPage";
    }
    return false;
}

const wchar_t* HostExecutable(Surface surface) {
    switch (surface) {
    case Surface::Taskbar:
        return L"explorer.exe";
    case Surface::Start:
        return L"StartMenuExperienceHost.exe";
    case Surface::QuickSettings:
        return L"ShellHost.exe";
    case Surface::Notifications:
        return L"ShellExperienceHost.exe";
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
    case Surface::QuickSettings:
        return L"quick-settings";
    case Surface::Notifications:
        return L"notifications";
    }
    return L"";
}

bool KeepsWindowsAcrylic(Surface surface) { return surface != Surface::Taskbar; }

bool HostIsSandboxed(Surface surface) { return surface == Surface::Notifications; }

} // namespace lumen
