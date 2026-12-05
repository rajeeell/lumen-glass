// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <windows.h>

#include <string>

#include "core/glass_look.h"

namespace lumen {

// The controller's side of the Explorer module (src/explorer). Loads the
// module into the explorer.exe that owns the taskbar, then tells it what to do.
class ExplorerLink {
  public:
    enum class Result {
        Ok,
        NoTaskbar,       // Explorer is not running, or has no taskbar yet
        ModuleMissing,   // lumen-explorer.dll is not next to lumen-glass.exe
        LoadFailed,      // XAML diagnostics refused to load the module
        NotResponding,   // the module was loaded but did not answer
        WrongVersion,    // a module from another Lumen Glass build is loaded
    };

    explicit ExplorerLink(std::wstring modulePath);

    // Makes sure the module runs in the current Explorer, loading it if
    // needed, sends the look (if given) and turns the glass on or off. Safe to
    // call again, for example after Explorer restarted.
    Result Apply(bool glass, const GlassLook* look = nullptr);

    // Restores the taskbar if the module is loaded. Never loads it.
    void Restore();

    // Number of taskbar backgrounds the module tracks, or -1 if not connected.
    int TrackedTaskbars();

    // How many of those have glass with the latest look, or -1 if not connected.
    // Changes reach Explorer's UI thread shortly after Apply returns.
    int AppliedTaskbars();

    // Asks the module to write the taskbar's element tree to
    // %TEMP%\LumenGlass\taskbar-tree.txt. Loads the module if needed.
    Result DumpTree();

    static const wchar_t* Describe(Result result);

  private:
    HWND FindModuleWindow(DWORD explorerPid) const;
    Result Connect(HWND& window, const wchar_t* initializationData);
    int Count(UINT message);
    bool Send(HWND window, UINT message, WPARAM wParam, LRESULT& reply, LPARAM lParam = 0) const;

    std::wstring modulePath_;
    UINT setEnabled_;
    UINT status_;
    UINT applied_;
    UINT dump_;
    UINT version_;
};

// Full path of the running executable, or empty if it cannot be read.
std::wstring ExecutablePath();

// Path of a file next to the running executable.
std::wstring PathNextToExecutable(const wchar_t* fileName);

} // namespace lumen
