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
constexpr std::wstring_view kMenuPresenter = L"Windows.UI.Xaml.Controls.MenuFlyoutPresenter";

} // namespace

std::vector<Part> BackgroundCandidates(std::wstring_view type, std::wstring_view name, std::wstring_view parentType) {
    // The taskbar's tinted background layer. The window previews draw theirs
    // with the same control.
    if (type == L"Windows.UI.Xaml.Shapes.Rectangle" && name == L"BackgroundFill") {
        return {Part::Taskbar, Part::TaskbarFlyout};
    }
    if (const auto part = BackgroundCandidate(type, name, parentType)) return {*part};
    return {};
}

std::optional<Part> BackgroundCandidate(std::wstring_view type, std::wstring_view name, std::wstring_view parentType) {
    // The taskbar's tinted background layer (or a taskbar flyout's).
    if (type == L"Windows.UI.Xaml.Shapes.Rectangle" && name == L"BackgroundFill") return Part::Taskbar;
    // The Start menu's acrylic, behind the menu and behind its side panel.
    if (type == kBorder && name == L"AcrylicBorder") return Part::Start;
    // Quick settings: the toggles and sliders, and the media card above them.
    if (type == kGrid && (name == L"ControlCenterRegion" || name == L"MediaTransportControlsRegion")) {
        return Part::QuickSettings;
    }
    // The notification list and the calendar, and each pop-up notification.
    if (type == kGrid && (name == L"NotificationCenterGrid" || name == L"CalendarCenterGrid")) {
        return Part::Notifications;
    }
    if (type == kBorder && name == L"ToastBackgroundBorder") return Part::Notifications;
    // Alt+Tab's rounded panel, which holds the windows' thumbnails.
    if (type == kBorder && name == L"BackgroundElement") return Part::AltTab;
    // Task View's backdrop, under the thumbnails and the desktops bar.
    if (type == kBorder && name == L"BackgroundDimmingLayer") return Part::TaskView;
    // A menu's acrylic: the unnamed Border at the root of the presenter's template.
    if (type == kBorder && name.empty() && parentType == kMenuPresenter) return Part::Menu;
    // The rounded acrylic of a folder in Start, next to the folder's content.
    if (type == kBorder && name.empty() && parentType == kGrid) return Part::StartFolder;
    // A jump list's rounded acrylic, under its list of items.
    if (type == kBorder && name == L"JumpListRestyledAcrylic") return Part::JumpList;
    // The rounded bar that shows the volume, the brightness and other hardware
    // keys; its content changes with the key.
    if (type == kGrid && name == L"ConfirmatorMainGrid") return Part::HardwareBar;
    // The whole emoji panel: its title bar and, over a transparent web view,
    // the emoji, GIFs and clipboard history.
    if (type == kGrid && name == L"SuggestionUIGrid") return Part::EmojiPanel;
    return std::nullopt;
}

bool NeedsParentType(std::wstring_view type, std::wstring_view name) { return type == kBorder && name.empty(); }

int MaxRootDepth(Part part) {
    // FolderModal > Grid > Border: the apps inside have unnamed Borders too.
    return part == Part::StartFolder ? 1 : 64;
}

bool IsPartRootType(Part part, std::wstring_view type) {
    switch (part) {
    case Part::Taskbar:
        return type == L"Taskbar.TaskbarFrame";
    case Part::Start:
        return type == L"StartMenu.StartBlendedFlexFrame";
    case Part::StartFolder:
        return type == L"StartMenu.FolderModal";
    case Part::QuickSettings:
        return type == L"ControlCenter.ControlCenterPage";
    case Part::Notifications:
        return type == L"ActionCenter.NotificationCenterPage" || type == L"ActionCenter.ToastCenterPage";
    case Part::AltTab:
        return type == L"WindowsInternal.ComposableShell.Experiences.Switcher.AltTab";
    case Part::TaskView:
        return type == L"WindowsInternal.ComposableShell.Experiences.Switcher.TaskViewTimeline";
    case Part::Menu:
        return type == kMenuPresenter;
    case Part::TaskbarFlyout:
        return type == L"Taskbar.FlyoutFrame";
    case Part::JumpList:
        return type == L"JumpViewUI.TaskbarJumpListFrame";
    case Part::HardwareBar:
        // Element dumps show only its base type, UserControl.
        return type == L"HWConfirmatorUI.ConfirmatorHostControl" || type == L"Windows.UI.Xaml.Controls.UserControl";
    case Part::EmojiPanel:
        return type ==
               L"WindowsInternal.ComposableShell.Experiences.TextInputUndocked.InputApp.ExpressiveSuggestionUIPage";
    }
    return false;
}

Surface SurfaceOfPart(Part part) {
    switch (part) {
    case Part::Start:
    case Part::StartFolder:
        return Surface::Start;
    case Part::QuickSettings:
        return Surface::QuickSettings;
    case Part::Notifications:
    case Part::JumpList:
        return Surface::Notifications;
    case Part::EmojiPanel:
        return Surface::EmojiPanel;
    case Part::HardwareBar:
    case Part::Taskbar:
    case Part::AltTab:
    case Part::TaskView:
    case Part::Menu:
    case Part::TaskbarFlyout:
        break;
    }
    return Surface::Taskbar;
}

Background BackgroundOf(Part part) {
    switch (part) {
    case Part::Taskbar:
        return Background::Hidden;
    case Part::Start:
    case Part::QuickSettings:
    case Part::Notifications:
        return Background::UnderContent;
    case Part::AltTab:
    case Part::Menu:
    case Part::TaskbarFlyout:
    case Part::JumpList:
    case Part::TaskView:
    case Part::HardwareBar:
    case Part::EmojiPanel:
    case Part::StartFolder:
        return Background::TintOnly;
    }
    return Background::Hidden;
}

const wchar_t* PartName(Part part) {
    switch (part) {
    case Part::Taskbar:
        return L"taskbar";
    case Part::Start:
        return L"start";
    case Part::QuickSettings:
        return L"quick-settings";
    case Part::Notifications:
        return L"notifications";
    case Part::AltTab:
        return L"alt-tab";
    case Part::TaskView:
        return L"task-view";
    case Part::Menu:
        return L"menu";
    case Part::TaskbarFlyout:
        return L"taskbar-flyout";
    case Part::JumpList:
        return L"jump-list";
    case Part::HardwareBar:
        return L"hardware-bar";
    case Part::EmojiPanel:
        return L"emoji-panel";
    case Part::StartFolder:
        return L"start-folder";
    }
    return L"";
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
    case Surface::EmojiPanel:
        return L"TextInputHost.exe";
    }
    return L"";
}

bool CanHostSurface(Surface surface, std::wstring_view commandLine) {
    if (surface != Surface::QuickSettings) return true;
    constexpr std::wstring_view kComponent = L" loadcomponent";
    for (size_t i = 0; i + kComponent.size() <= commandLine.size(); ++i) {
        if (EqualsIgnoringCase(commandLine.substr(i, kComponent.size()), kComponent)) return false;
    }
    return true;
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
    case Surface::EmojiPanel:
        return L"emoji-panel";
    }
    return L"";
}


bool HostIsSandboxed(Surface surface) { return surface == Surface::Notifications; }

} // namespace lumen
