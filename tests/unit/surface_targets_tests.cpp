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

TEST(OtherElementsAreLeftAlone) {
    CHECK(!BackgroundCandidate(L"Windows.UI.Xaml.Shapes.Rectangle", L"BackgroundStroke"));
    CHECK(!BackgroundCandidate(L"Windows.UI.Xaml.Controls.Grid", L"BackgroundFill"));
    CHECK(!BackgroundCandidate(L"Windows.UI.Xaml.Controls.Border", L"AcrylicOverlay"));
    CHECK(!BackgroundCandidate(L"Windows.UI.Xaml.Controls.Grid", L"AcrylicBorder"));
    CHECK(!BackgroundCandidate(L"", L""));
    CHECK(!IsSurfaceRootType(Surface::Taskbar, L"Windows.UI.Xaml.Controls.Grid"));
    CHECK(!IsSurfaceRootType(Surface::Taskbar, L"taskbar.taskbarframe")); // XAML type names are exact
}

TEST(SurfacesDoNotShareRoots) {
    // A Start element must never pass for a taskbar one, and the other way round.
    CHECK(!IsSurfaceRootType(Surface::Taskbar, L"StartMenu.StartBlendedFlexFrame"));
    CHECK(!IsSurfaceRootType(Surface::Start, L"Taskbar.TaskbarFrame"));
}

TEST(HostExecutablesMapBothWays) {
    for (const Surface surface : kAllSurfaces) {
        CHECK(SurfaceOfExecutable(HostExecutable(surface)) == surface);
        CHECK(std::wstring_view(SurfaceName(surface)).size() > 0);
    }
    CHECK(SurfaceOfExecutable(L"EXPLORER.EXE") == Surface::Taskbar);
    CHECK(SurfaceOfExecutable(L"startmenuexperiencehost.exe") == Surface::Start);
    CHECK(!SurfaceOfExecutable(L"explorer"));
    CHECK(!SurfaceOfExecutable(L"SearchHost.exe"));
    CHECK(!SurfaceOfExecutable(L""));
}
