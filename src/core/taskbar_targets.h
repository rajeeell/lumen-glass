// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// Which XAML elements of the Windows 11 taskbar the Explorer module changes.
// Pure code: unit tested. See docs/EXPLORER.md for how these were found.

#pragma once

#include <string_view>

namespace lumen {

// True for an element that may be a taskbar's background (still checked to be
// inside a taskbar before it is changed).
bool IsTaskbarBackgroundCandidate(std::wstring_view type, std::wstring_view name);

// True for the XAML type at the root of one taskbar.
bool IsTaskbarRootType(std::wstring_view type);

} // namespace lumen
