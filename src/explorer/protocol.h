// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// What the controller and the module agree on. The module runs inside a shell
// process (explorer.exe and the hosts of Start, quick settings and
// notifications); the controller talks to it through a message-only window
// the module creates there.
//
// Windows suspends some of these processes while their surface is closed
// (ShellExperienceHost.exe, like a store app). A suspended process cannot
// answer a sent message, but a posted one waits for it to resume. So what the
// controller needs to work on a closed surface (finding the module and its
// version, turning the glass on and off) never needs an answer; the messages
// that do are for tests and bug reports.

#pragma once

#include <windows.h>

namespace lumen::explorer {

// COM class XAML diagnostics creates inside the shell process.
// {DA426B0D-6636-4029-8907-9B16FEDD6DCF}
inline constexpr CLSID kModuleClsid = {
    0xda426b0d, 0x6636, 0x4029, {0x89, 0x07, 0x9b, 0x16, 0xfe, 0xdd, 0x6d, 0xcf}};

// Class of the module's message-only window.
inline constexpr wchar_t kWindowClass[] = L"LumenGlass.ExplorerModule";

// Version of this protocol. A module from another version is left alone.
// 2: added kAppliedMessage. 3: the glass, and its look.
// 4: the module also gives the Start menu glass, in StartMenuExperienceHost.exe.
// 5: and quick settings (ShellHost.exe) and notifications
//    (ShellExperienceHost.exe); one posted kSetGlassMessage replaces the sent
//    look and on/off messages, and the version is in the window title.
inline constexpr unsigned kProtocolVersion = 5;

// Title of the module's window: says its protocol version without the module
// having to answer (reading another process's window title sends it nothing).
// Modules before version 5 have an empty title.
inline constexpr wchar_t kWindowTitle[] = L"LumenGlass protocol 5";

// Posted, never sent. wParam: a GlassRequest packed by PackGlassRequest
// (core/glass_look.h): glass on with a look, or off, which restores the
// surface exactly. lParam: the controller's process id when on: if that
// process ends without turning the glass off (killed, crashed), the module
// restores the surface by itself. Requests are carried out in order, on the
// surface's UI thread, shortly after (or once the process resumes).
inline constexpr wchar_t kSetGlassMessage[] = L"LumenGlass.Explorer.SetGlass";

// Sent, for tests: returns kReplyOk + the number of background elements the
// module tracks (one per taskbar, the panels of Start or a flyout).
inline constexpr wchar_t kStatusMessage[] = L"LumenGlass.Explorer.Status";

// Sent, for tests: returns kReplyOk + the number of tracked elements that
// have glass showing the latest requested look right now.
inline constexpr wchar_t kAppliedMessage[] = L"LumenGlass.Explorer.Applied";

// Sent: writes the surface's XAML element tree to
// %TEMP%\LumenGlass\<surface>-tree.txt (in a sandboxed process, its own
// temporary folder). For bug reports, and for finding element names on new
// Windows builds.
inline constexpr wchar_t kDumpTreeMessage[] = L"LumenGlass.Explorer.DumpTree";

// Every reply is offset, so 0 (what SendMessage returns for a window that
// ignored the message) never looks like success.
inline constexpr LRESULT kReplyOk = 0x4C470000;

} // namespace lumen::explorer
