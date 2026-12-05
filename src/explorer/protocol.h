// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// What the controller and the Explorer module agree on. The module runs inside
// explorer.exe; the controller talks to it through window messages sent to a
// message-only window the module creates.

#pragma once

#include <windows.h>

namespace lumen::explorer {

// COM class XAML diagnostics creates inside explorer.exe.
// {DA426B0D-6636-4029-8907-9B16FEDD6DCF}
inline constexpr CLSID kModuleClsid = {
    0xda426b0d, 0x6636, 0x4029, {0x89, 0x07, 0x9b, 0x16, 0xfe, 0xdd, 0x6d, 0xcf}};

// Class of the module's message-only window inside explorer.exe.
inline constexpr wchar_t kWindowClass[] = L"LumenGlass.ExplorerModule";

// wParam 1 makes the taskbar background see-through, 0 restores it exactly.
// lParam is the controller's process id: if that process ends without
// restoring (killed, crashed), the module restores the taskbar by itself.
// Returns kReplyOk.
inline constexpr wchar_t kSetEnabledMessage[] = L"LumenGlass.Explorer.SetEnabled";

// Returns kReplyOk + the number of taskbar background elements the module
// currently tracks (one per taskbar, so one per monitor showing a taskbar).
inline constexpr wchar_t kStatusMessage[] = L"LumenGlass.Explorer.Status";

// Returns kReplyOk + the number of tracked taskbar backgrounds that are
// see-through right now. The change is made on Explorer's UI thread after
// kSetEnabledMessage returns, so callers that need it wait for this count.
inline constexpr wchar_t kAppliedMessage[] = L"LumenGlass.Explorer.Applied";

// Writes the taskbar's XAML element tree to %TEMP%\LumenGlass\taskbar-tree.txt.
// For bug reports, and for finding element names on new Windows builds.
inline constexpr wchar_t kDumpTreeMessage[] = L"LumenGlass.Explorer.DumpTree";

// Every reply is offset, so 0 (what SendMessage returns for a window that
// ignored the message) never looks like success.
inline constexpr LRESULT kReplyOk = 0x4C470000;

// Version of this protocol. A module from another version is left alone.
// 2: added kAppliedMessage.
inline constexpr unsigned kProtocolVersion = 2;
inline constexpr wchar_t kVersionMessage[] = L"LumenGlass.Explorer.Version"; // returns kReplyOk + version

} // namespace lumen::explorer
