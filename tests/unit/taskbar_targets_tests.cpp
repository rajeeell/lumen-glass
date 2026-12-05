// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#include "core/taskbar_targets.h"
#include "test.h"

using namespace lumen;

TEST(TaskbarBackgroundIsRecognised) {
    CHECK(IsTaskbarBackgroundCandidate(L"Windows.UI.Xaml.Shapes.Rectangle", L"BackgroundFill"));
    CHECK(IsTaskbarRootType(L"Taskbar.TaskbarFrame"));
}

TEST(OtherElementsAreLeftAlone) {
    CHECK(!IsTaskbarBackgroundCandidate(L"Windows.UI.Xaml.Shapes.Rectangle", L"BackgroundStroke"));
    CHECK(!IsTaskbarBackgroundCandidate(L"Windows.UI.Xaml.Controls.Grid", L"BackgroundFill"));
    CHECK(!IsTaskbarBackgroundCandidate(L"", L""));
    CHECK(!IsTaskbarRootType(L"Windows.UI.Xaml.Controls.Grid"));
    CHECK(!IsTaskbarRootType(L"taskbar.taskbarframe")); // XAML type names are exact
}
