// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#include "core/surface_targets.h"
#include "test.h"

using namespace lumen;

TEST(TaskbarBackgroundIsRecognised) {
    CHECK(BackgroundCandidate(L"Windows.UI.Xaml.Shapes.Rectangle", L"BackgroundFill") == Surface::Taskbar);
    CHECK(IsSurfaceRootType(Surface::Taskbar, L"Taskbar.TaskbarFrame"));
}

TEST(StartBackgroundIsRecognised) {
    CHECK(BackgroundCandidate(L"Windows.UI.Xaml.Controls.Border", L"AcrylicBorder") == Surface::Start);
    CHECK(IsSurfaceRootType(Surface::Start, L"StartMenu.StartBlendedFlexFrame"));
}

TEST(QuickSettingsBackgroundsAreRecognised) {
    CHECK(BackgroundCandidate(L"Windows.UI.Xaml.Controls.Grid", L"ControlCenterRegion") == Surface::QuickSettings);
    CHECK(BackgroundCandidate(L"Windows.UI.Xaml.Controls.Grid", L"MediaTransportControlsRegion") ==
          Surface::QuickSettings);
    CHECK(IsSurfaceRootType(Surface::QuickSettings, L"ControlCenter.ControlCenterPage"));
}

TEST(NotificationBackgroundsAreRecognised) {
    CHECK(BackgroundCandidate(L"Windows.UI.Xaml.Controls.Grid", L"NotificationCenterGrid") == Surface::Notifications);
    CHECK(BackgroundCandidate(L"Windows.UI.Xaml.Controls.Grid", L"CalendarCenterGrid") == Surface::Notifications);
    CHECK(BackgroundCandidate(L"Windows.UI.Xaml.Controls.Border", L"ToastBackgroundBorder") ==
          Surface::Notifications);
    // The notification center and the pop-up notifications have separate roots.
    CHECK(IsSurfaceRootType(Surface::Notifications, L"ActionCenter.NotificationCenterPage"));
    CHECK(IsSurfaceRootType(Surface::Notifications, L"ActionCenter.ToastCenterPage"));
}

TEST(OnlyTheTaskbarHidesItsOwnBackground) {
    CHECK(!KeepsWindowsAcrylic(Surface::Taskbar));
    CHECK(KeepsWindowsAcrylic(Surface::Start));
    CHECK(KeepsWindowsAcrylic(Surface::QuickSettings));
    CHECK(KeepsWindowsAcrylic(Surface::Notifications));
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
    CHECK(!IsSurfaceRootType(Surface::Taskbar, L"Windows.UI.Xaml.Controls.Grid"));
    CHECK(!IsSurfaceRootType(Surface::Taskbar, L"taskbar.taskbarframe")); // XAML type names are exact
}

TEST(SurfacesDoNotShareRoots) {
    // An element of one surface must never pass for another's.
    const wchar_t* roots[] = {L"Taskbar.TaskbarFrame", L"StartMenu.StartBlendedFlexFrame",
                              L"ControlCenter.ControlCenterPage", L"ActionCenter.NotificationCenterPage",
                              L"ActionCenter.ToastCenterPage"};
    for (const wchar_t* root : roots) {
        int owners = 0;
        for (const Surface surface : kAllSurfaces) owners += IsSurfaceRootType(surface, root) ? 1 : 0;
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
    CHECK(!SurfaceOfExecutable(L"SearchHost.exe"));
    CHECK(!SurfaceOfExecutable(L""));
}
