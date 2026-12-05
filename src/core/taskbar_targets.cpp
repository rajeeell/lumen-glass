// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#include "core/taskbar_targets.h"

namespace lumen {

bool IsTaskbarBackgroundCandidate(std::wstring_view type, std::wstring_view name) {
    return type == L"Windows.UI.Xaml.Shapes.Rectangle" && name == L"BackgroundFill";
}

bool IsTaskbarRootType(std::wstring_view type) { return type == L"Taskbar.TaskbarFrame"; }

} // namespace lumen
