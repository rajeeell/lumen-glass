// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#include "core/surface_targets.h"
#include "test.h"

using namespace lumen;

TEST(TaskbarBackgroundIsRecognised) {
    CHECK(BackgroundCandidate(L"Windows.UI.Xaml.Shapes.Rectangle", L"BackgroundFill") == Part::Taskbar);
    CHECK(IsPartRootType(Part::Taskbar, L"Taskbar.TaskbarFrame"));
}

TEST(StartBackgroundIsRecognised) {
    CHECK(BackgroundCandidate(L"Windows.UI.Xaml.Controls.Border", L"AcrylicBorder") == Part::Start);
    CHECK(IsPartRootType(Part::Start, L"StartMenu.StartBlendedFlexFrame"));
}

TEST(QuickSettingsBackgroundsAreRecognised) {
    CHECK(BackgroundCandidate(L"Windows.UI.Xaml.Controls.Grid", L"ControlCenterRegion") == Part::QuickSettings);
    CHECK(BackgroundCandidate(L"Windows.UI.Xaml.Controls.Grid", L"MediaTransportControlsRegion") ==
          Part::QuickSettings);
    CHECK(IsPartRootType(Part::QuickSettings, L"ControlCenter.ControlCenterPage"));
}

TEST(NotificationBackgroundsAreRecognised) {
    CHECK(BackgroundCandidate(L"Windows.UI.Xaml.Controls.Grid", L"NotificationCenterGrid") == Part::Notifications);
    CHECK(BackgroundCandidate(L"Windows.UI.Xaml.Controls.Grid", L"CalendarCenterGrid") == Part::Notifications);
    CHECK(BackgroundCandidate(L"Windows.UI.Xaml.Controls.Border", L"ToastBackgroundBorder") ==
          Part::Notifications);
    // The notification center and the pop-up notifications have separate roots.
    CHECK(IsPartRootType(Part::Notifications, L"ActionCenter.NotificationCenterPage"));
    CHECK(IsPartRootType(Part::Notifications, L"ActionCenter.ToastCenterPage"));
}

TEST(ExplorersOtherSurfacesAreRecognised) {
    CHECK(BackgroundCandidate(L"Windows.UI.Xaml.Controls.Border", L"BackgroundElement") == Part::AltTab);
    CHECK(IsPartRootType(Part::AltTab, L"WindowsInternal.ComposableShell.Experiences.Switcher.AltTab"));
    CHECK(BackgroundCandidate(L"Windows.UI.Xaml.Controls.Border", L"BackgroundDimmingLayer") == Part::TaskView);
    CHECK(IsPartRootType(Part::TaskView, L"WindowsInternal.ComposableShell.Experiences.Switcher.TaskViewTimeline"));
    // A menu's background has no name: its parent, the presenter, tells.
    CHECK(NeedsParentType(L"Windows.UI.Xaml.Controls.Border", L""));
    CHECK(!NeedsParentType(L"Windows.UI.Xaml.Controls.Border", L"BackgroundElement"));
    CHECK(!NeedsParentType(L"Windows.UI.Xaml.Controls.Grid", L""));
    CHECK(BackgroundCandidate(L"Windows.UI.Xaml.Controls.Border", L"",
                              L"Windows.UI.Xaml.Controls.MenuFlyoutPresenter") == Part::Menu);
    CHECK(!BackgroundCandidate(L"Windows.UI.Xaml.Controls.Border", L""));
    CHECK(BackgroundCandidate(L"Windows.UI.Xaml.Controls.Border", L"", L"Windows.UI.Xaml.Controls.Grid") !=
          Part::Menu);
    CHECK(!BackgroundCandidate(L"Windows.UI.Xaml.Controls.Border", L"Root",
                               L"Windows.UI.Xaml.Controls.MenuFlyoutPresenter"));
    CHECK(IsPartRootType(Part::Menu, L"Windows.UI.Xaml.Controls.MenuFlyoutPresenter"));
    // All in explorer.exe, with the taskbar.
    for (const Part part : {Part::AltTab, Part::TaskView, Part::Menu, Part::TaskbarFlyout}) {
        CHECK(SurfaceOfPart(part) == Surface::Taskbar);
    }
}

TEST(StartsFoldersAreRecognised) {
    CHECK(BackgroundCandidate(L"Windows.UI.Xaml.Controls.Border", L"", L"Windows.UI.Xaml.Controls.Grid") ==
          Part::StartFolder);
    CHECK(!BackgroundCandidate(L"Windows.UI.Xaml.Controls.Border", L"FolderHintPlate",
                               L"Windows.UI.Xaml.Controls.Grid"));
    CHECK(!BackgroundCandidate(L"Windows.UI.Xaml.Controls.Border", L"",
                               L"Windows.UI.Xaml.Controls.ContentPresenter"));
    CHECK(IsPartRootType(Part::StartFolder, L"StartMenu.FolderModal"));
    CHECK(!IsPartRootType(Part::StartFolder, L"StartMenu.StartBlendedFlexFrame"));
    CHECK(SurfaceOfPart(Part::StartFolder) == Surface::Start);
    CHECK(BackgroundOf(Part::StartFolder) == Background::TintOnly);
    // Unnamed Borders are everywhere: only the one right under the folder counts.
    CHECK(MaxRootDepth(Part::StartFolder) == 1);
    for (const Part part : kAllParts) CHECK(part == Part::StartFolder || MaxRootDepth(part) == 64);
}

TEST(TheTaskbarAndItsFlyoutsShareABackgroundName) {
    // A window preview draws its background with the taskbar's own control:
    // the ancestors tell which it is, the taskbar first.
    const auto parts = BackgroundCandidates(L"Windows.UI.Xaml.Shapes.Rectangle", L"BackgroundFill");
    CHECK(parts.size() == 2 && parts[0] == Part::Taskbar && parts[1] == Part::TaskbarFlyout);
    CHECK(IsPartRootType(Part::TaskbarFlyout, L"Taskbar.FlyoutFrame"));
    CHECK(!IsPartRootType(Part::TaskbarFlyout, L"Taskbar.TaskbarFrame"));
    CHECK(BackgroundOf(Part::TaskbarFlyout) == Background::TintOnly);
    // Every other background has one candidate, the same as BackgroundCandidate.
    CHECK(BackgroundCandidates(L"Windows.UI.Xaml.Controls.Border", L"AcrylicBorder").size() == 1);
    CHECK(BackgroundCandidates(L"Windows.UI.Xaml.Controls.Border", L"",
                               L"Windows.UI.Xaml.Controls.MenuFlyoutPresenter")[0] == Part::Menu);
    CHECK(BackgroundCandidates(L"Windows.UI.Xaml.Controls.Grid", L"Nothing").empty());
}

TEST(JumpListsAreFoundInTheNotificationsHost) {
    CHECK(BackgroundCandidate(L"Windows.UI.Xaml.Controls.Border", L"JumpListRestyledAcrylic") == Part::JumpList);
    CHECK(!BackgroundCandidate(L"Windows.UI.Xaml.Controls.Grid", L"JumpListRestyledAcrylic"));
    // Its other acrylic is collapsed, and has no rounded corners.
    CHECK(!BackgroundCandidate(L"Windows.UI.Xaml.Controls.Border", L"SystemItemsAcrylic"));
    CHECK(IsPartRootType(Part::JumpList, L"JumpViewUI.TaskbarJumpListFrame"));
    CHECK(!IsPartRootType(Part::Notifications, L"JumpViewUI.TaskbarJumpListFrame"));
    CHECK(SurfaceOfPart(Part::JumpList) == Surface::Notifications);
    CHECK(BackgroundOf(Part::JumpList) == Background::TintOnly);
    CHECK(std::wstring_view(PartName(Part::JumpList)) == L"jump-list");
}

TEST(TheVolumeBarFollowsTheTaskbar) {
    // Names seen on build 26300.
    CHECK(BackgroundCandidate(L"Windows.UI.Xaml.Controls.Grid", L"ConfirmatorMainGrid") == Part::HardwareBar);
    CHECK(!BackgroundCandidate(L"Windows.UI.Xaml.Controls.Canvas", L"ConfirmatorFrameCanvas"));
    CHECK(!BackgroundCandidate(L"Windows.UI.Xaml.Controls.Grid", L"VolumeConfirmator"));
    CHECK(IsPartRootType(Part::HardwareBar, L"HWConfirmatorUI.ConfirmatorHostControl"));
    CHECK(IsPartRootType(Part::HardwareBar, L"Windows.UI.Xaml.Controls.UserControl"));
    CHECK(SurfaceOfPart(Part::HardwareBar) == Surface::Taskbar); // explorer.exe draws it
    CHECK(BackgroundOf(Part::HardwareBar) == Background::TintOnly);
}

TEST(TheEmojiPanelIsFoundInItsOwnHost) {
    const wchar_t* page =
        L"WindowsInternal.ComposableShell.Experiences.TextInputUndocked.InputApp.ExpressiveSuggestionUIPage";
    CHECK(BackgroundCandidate(L"Windows.UI.Xaml.Controls.Grid", L"SuggestionUIGrid") == Part::EmojiPanel);
    CHECK(!BackgroundCandidate(L"Windows.UI.Xaml.Controls.Grid", L"SuggestionUIContainerGrid"));
    // The touch keyboard's own pieces, in the same process, are left alone.
    CHECK(!BackgroundCandidate(L"Windows.UI.Xaml.Controls.Border", L"EntryPointBase"));
    CHECK(!BackgroundCandidate(L"Windows.UI.Xaml.Controls.Grid", L"ParentControl"));
    CHECK(!IsPartRootType(Part::EmojiPanel, L"WindowsInternal.ComposableShell.Experiences.TextInputUndocked.InputApp."
                                            L"InputPanelPage"));
    CHECK(IsPartRootType(Part::EmojiPanel, page));
    CHECK(SurfaceOfPart(Part::EmojiPanel) == Surface::EmojiPanel);
    CHECK(BackgroundOf(Part::EmojiPanel) == Background::TintOnly);
}

TEST(EachPartHasItsProcessAndItsWayOfGlass) {
    CHECK(SurfaceOfPart(Part::Taskbar) == Surface::Taskbar);
    CHECK(SurfaceOfPart(Part::Start) == Surface::Start);
    CHECK(SurfaceOfPart(Part::QuickSettings) == Surface::QuickSettings);
    CHECK(SurfaceOfPart(Part::Notifications) == Surface::Notifications);
    CHECK(BackgroundOf(Part::Taskbar) == Background::Hidden);
    CHECK(BackgroundOf(Part::Start) == Background::UnderContent);
    CHECK(BackgroundOf(Part::QuickSettings) == Background::UnderContent);
    CHECK(BackgroundOf(Part::Notifications) == Background::UnderContent);
    CHECK(BackgroundOf(Part::AltTab) == Background::TintOnly);
    CHECK(BackgroundOf(Part::Menu) == Background::TintOnly);
    CHECK(BackgroundOf(Part::TaskView) == Background::TintOnly);
    for (const Part a : kAllParts) {
        for (const Part b : kAllParts) CHECK((std::wstring_view(PartName(a)) == PartName(b)) == (a == b));
    }
}

TEST(OnlyTheNotificationHostIsSandboxed) {
    for (const Surface surface : kAllSurfaces) {
        CHECK(HostIsSandboxed(surface) == (surface == Surface::Notifications));
    }
}

TEST(OtherElementsAreLeftAlone) {
    // Same names on the wrong element type, and the flyouts' other acrylic
    // (the scroll bar tracks) are not backgrounds.
    CHECK(!BackgroundCandidate(L"Windows.UI.Xaml.Controls.Border", L"ControlCenterRegion"));
    CHECK(!BackgroundCandidate(L"Windows.UI.Xaml.Controls.Grid", L"ToastBackgroundBorder"));
    CHECK(!BackgroundCandidate(L"Windows.UI.Xaml.Shapes.Rectangle", L"VerticalTrackRect"));
    CHECK(!BackgroundCandidate(L"Windows.UI.Xaml.Controls.Grid", L"MediaTransportControlsRoot"));
    CHECK(!BackgroundCandidate(L"Windows.UI.Xaml.Shapes.Rectangle", L"BackgroundStroke"));
    CHECK(!BackgroundCandidate(L"Windows.UI.Xaml.Controls.Grid", L"BackgroundFill"));
    CHECK(!BackgroundCandidate(L"Windows.UI.Xaml.Controls.Border", L"AcrylicOverlay"));
    CHECK(!BackgroundCandidate(L"Windows.UI.Xaml.Controls.Grid", L"AcrylicBorder"));
    CHECK(!BackgroundCandidate(L"", L""));
    CHECK(!IsPartRootType(Part::Taskbar, L"Windows.UI.Xaml.Controls.Grid"));
    CHECK(!IsPartRootType(Part::Taskbar, L"taskbar.taskbarframe")); // XAML type names are exact
}

TEST(PartsDoNotShareRoots) {
    // An element of one part must never pass for another's.
    const wchar_t* roots[] = {L"Taskbar.TaskbarFrame",
                              L"StartMenu.StartBlendedFlexFrame",
                              L"StartMenu.FolderModal",
                              L"ControlCenter.ControlCenterPage",
                              L"ActionCenter.NotificationCenterPage",
                              L"ActionCenter.ToastCenterPage",
                              L"WindowsInternal.ComposableShell.Experiences.Switcher.AltTab",
                              L"WindowsInternal.ComposableShell.Experiences.Switcher.TaskViewTimeline",
                              L"Windows.UI.Xaml.Controls.MenuFlyoutPresenter",
                              L"Taskbar.FlyoutFrame"};
    for (const wchar_t* root : roots) {
        int owners = 0;
        for (const Part part : kAllParts) owners += IsPartRootType(part, root) ? 1 : 0;
        CHECK(owners == 1);
    }
}

TEST(SurfaceNamesAreDistinct) {
    for (const Surface a : kAllSurfaces) {
        for (const Surface b : kAllSurfaces) {
            CHECK((std::wstring_view(SurfaceName(a)) == SurfaceName(b)) == (a == b));
        }
    }
}

TEST(QuickSettingsIsNotInAComponentHost) {
    // Seen on build 26300: Windows runs both at once.
    CHECK(CanHostSurface(Surface::QuickSettings, L"C:\\Windows\\system32\\shellhost.exe"));
    CHECK(!CanHostSurface(Surface::QuickSettings, L"C:\\Windows\\system32\\shellhost.exe loadComponent "
                                                  L"SystemComposerControl --valueSet AAAA="));
    CHECK(!CanHostSurface(Surface::QuickSettings, L"shellhost.exe LOADCOMPONENT X"));
    CHECK(CanHostSurface(Surface::QuickSettings, L"")); // unknown: try it
    CHECK(CanHostSurface(Surface::Start, L"x.exe loadComponent Y"));
}

TEST(HostExecutablesMapBothWays) {
    for (const Surface surface : kAllSurfaces) {
        CHECK(SurfaceOfExecutable(HostExecutable(surface)) == surface);
        CHECK(std::wstring_view(SurfaceName(surface)).size() > 0);
    }
    CHECK(SurfaceOfExecutable(L"EXPLORER.EXE") == Surface::Taskbar);
    CHECK(SurfaceOfExecutable(L"startmenuexperiencehost.exe") == Surface::Start);
    CHECK(!SurfaceOfExecutable(L"explorer"));
    CHECK(SurfaceOfExecutable(L"shellhost.exe") == Surface::QuickSettings);
    CHECK(SurfaceOfExecutable(L"ShellExperienceHost.exe") == Surface::Notifications);
    CHECK(SurfaceOfExecutable(L"TextInputHost.exe") == Surface::EmojiPanel);
    CHECK(!SurfaceOfExecutable(L"SearchHost.exe"));
    CHECK(!SurfaceOfExecutable(L""));
}
