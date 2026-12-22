// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <windows.h>

namespace lumen {

// Glass on the tabs and address bar of File Explorer's windows. File Explorer
// leaves that area to a material Windows draws behind the window (a kind of
// Mica); this asks Windows for its acrylic there instead, which shows what is
// behind the window, frosted. Nothing is loaded into File Explorer, and
// Windows turns the acrylic grey while the window is not the active one.
class FileExplorerGlass {
  public:
    FileExplorerGlass() = default;
    ~FileExplorerGlass() { Set(false); }

    FileExplorerGlass(const FileExplorerGlass&) = delete;
    FileExplorerGlass& operator=(const FileExplorerGlass&) = delete;

    // On: gives every open File Explorer window glass. Off: gives them back
    // the material they had.
    void Set(bool on);

    // Whether glass is on and this is a File Explorer window. A window sets
    // its own material while it opens, some time after it came to the front,
    // so the caller then calls Refresh a few times.
    bool Covers(HWND window) const;

    // While on, gives glass to every File Explorer window that has none.
    void Refresh() const;

    bool On() const { return on_; }

  private:
    void Give(HWND window) const;
    void TakeBack(HWND window) const;

    bool on_ = false;
    // File Explorer's own material, the same for all its windows, as last read.
    // The first value is what it uses on Windows 11 (DWMSBT_TABBEDWINDOW), for
    // windows a copy of Lumen Glass that was killed left with glass.
    mutable int original_ = 4;
};

} // namespace lumen
