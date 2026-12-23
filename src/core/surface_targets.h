// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// Which XAML elements of the Windows 11 shell the module changes, and which
// process each one lives in. Pure code: unit tested. See docs/EXPLORER.md for
// how these were found.

#pragma once

#include <cstddef>
#include <iterator>
#include <optional>
#include <string_view>
#include <vector>

namespace lumen {

// A part of the shell that gets glass. Each lives in its own process.
enum class Surface {
    Taskbar,       // in explorer.exe
    Start,         // the Start menu, in StartMenuExperienceHost.exe
    QuickSettings, // quick settings and its media card, in ShellHost.exe
    Notifications, // the notification center, calendar, pop-up notifications
                   // and the taskbar's jump lists, in ShellExperienceHost.exe
    EmojiPanel,    // the emoji panel (Win+.) and clipboard history (Win+V), in TextInputHost.exe
};

inline constexpr Surface kAllSurfaces[] = {Surface::Taskbar, Surface::Start, Surface::QuickSettings,
                                           Surface::Notifications, Surface::EmojiPanel};
inline constexpr size_t kSurfaceCount = std::size(kAllSurfaces);

// A background the module changes. Each belongs to a surface (the process it
// lives in); explorer.exe has several, which follow the taskbar's setting.
enum class Part {
    Taskbar,       // the taskbar's tinted layer
    Start,         // Start's two panels
    QuickSettings, // quick settings and its media card
    Notifications, // the notification center, the calendar and pop-up notifications
    AltTab,        // the Alt+Tab switcher, in explorer.exe
    TaskView,      // Task View's full-screen backdrop, in explorer.exe
    Menu,          // XAML menus in explorer.exe: the Win+X menu, the taskbar's menus
    TaskbarFlyout, // the taskbar's window previews (and its other flyouts drawn the same way)
    JumpList,      // the taskbar's jump lists, in ShellExperienceHost.exe
    HardwareBar,   // the volume, brightness, mute and airplane mode pop-up, in explorer.exe
    EmojiPanel,    // the emoji panel and clipboard history, in TextInputHost.exe
    StartFolder,   // the pop-up of a folder of pinned apps, over Start's own panel
};

inline constexpr Part kAllParts[] = {Part::Taskbar, Part::Start,    Part::QuickSettings, Part::Notifications,
                                     Part::AltTab,  Part::TaskView, Part::Menu,          Part::TaskbarFlyout,
                                     Part::JumpList, Part::HardwareBar, Part::EmojiPanel, Part::StartFolder};

// How the glass takes the place of a part's own background.
enum class Background {
    // Windows' tinted layer is hidden and the glass shows what is behind the
    // window itself (the taskbar).
    Hidden,
    // Only Windows' own acrylic brush can see behind the window, so it is
    // kept with its tint turned off and the whole glass is drawn over it,
    // under the content (Start, quick settings, notifications).
    UnderContent,
    // The acrylic holds the content itself or fills the screen, so nothing
    // can go between them: the acrylic takes the glass's tint, and nothing
    // of ours is drawn (Alt+Tab, Task View, menus, previews, jump lists,
    // the volume bar, the emoji panel, Start's folders).
    TintOnly,
};

// The parts an element may be the background of, from its XAML type, name and
// its parent's type (some have no name), most likely first. The first part
// with its root among the element's ancestors (IsPartRootType) is the one;
// none means the element is left alone. The taskbar and its flyouts share a
// background control, so one name can mean either.
std::vector<Part> BackgroundCandidates(std::wstring_view type, std::wstring_view name,
                                       std::wstring_view parentType = {});

// The first of BackgroundCandidates, if any.
std::optional<Part> BackgroundCandidate(std::wstring_view type, std::wstring_view name,
                                        std::wstring_view parentType = {});

// Whether BackgroundCandidate needs the parent's type to decide: the module
// looks it up only then.
bool NeedsParentType(std::wstring_view type, std::wstring_view name);

// How many ancestors above an element's parent may be looked at for the
// part's root. Most backgrounds are named, so any distance will do; one
// without a name counts only where it is known to be.
int MaxRootDepth(Part part);

// True for the XAML type at the root of the part (or of one of its pieces).
bool IsPartRootType(Part part, std::wstring_view type);

Surface SurfaceOfPart(Part part);
Background BackgroundOf(Part part);

// A short English name, for messages: "taskbar", "alt-tab", "menu".
const wchar_t* PartName(Part part);

// The executable that hosts the surface, such as L"explorer.exe".
const wchar_t* HostExecutable(Surface surface);

// Whether a process running HostExecutable(surface) with this command line can
// be the surface's host. Windows runs several ShellHost.exe: the one started
// plainly has quick settings; "ShellHost.exe loadComponent <name> ..." hosts
// something else, such as a part of Search.
bool CanHostSurface(Surface surface, std::wstring_view commandLine);

// The surface hosted by an executable (file name only, any case), if any.
std::optional<Surface> SurfaceOfExecutable(std::wstring_view fileName);

// A short English name, for messages and file names: "taskbar", "start",
// "quick-settings", "notifications", "emoji-panel".
const wchar_t* SurfaceName(Surface surface);


// Whether the surface's process runs sandboxed (an AppContainer): it can
// only read the module, and wait on our process, if we allow app packages to.
bool HostIsSandboxed(Surface surface);

} // namespace lumen
