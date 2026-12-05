// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <windows.h>

#include <string>

#include "core/glass_look.h"
#include "core/surface_targets.h"

namespace lumen {

// The controller's side of the module (src/explorer) for one surface. Loads
// the module into the process that hosts the surface (explorer.exe for the
// taskbar, StartMenuExperienceHost.exe for Start), then tells it what to do.
class ExplorerLink {
  public:
    enum class Result {
        Ok,
        NoHost,          // the surface's process is not running yet
        ModuleMissing,   // lumen-explorer.dll is not next to lumen-glass.exe
        LoadFailed,      // XAML diagnostics refused to load the module
        NotResponding,   // the module was loaded but did not answer
        WrongVersion,    // a module from another Lumen Glass build is loaded
    };

    ExplorerLink(std::wstring modulePath, Surface surface);

    Surface surface() const { return surface_; }

    // The process id of the surface's host in this session, or 0.
    DWORD HostProcessId() const;

    // Makes sure the module runs in the current host, loading it if needed,
    // sends the look (if given) and turns the glass on or off. Safe to call
    // again, for example after the host restarted.
    Result Apply(bool glass, const GlassLook* look = nullptr);

    // Restores the surface if the module is loaded. Never loads it.
    void Restore();

    // Number of background elements the module tracks (one per taskbar, two
    // for Start), or -1 if not connected.
    int TrackedTargets();

    // How many of those have glass with the latest look, or -1 if not
    // connected. Changes reach the host's UI thread shortly after Apply returns.
    int AppliedTargets();

    // Asks the module to write the surface's element tree to
    // %TEMP%\LumenGlass\<surface>-tree.txt. Loads the module if needed.
    Result DumpTree();

    static const wchar_t* Describe(Result result);

  private:
    HWND FindModuleWindow(DWORD hostPid) const;
    Result Connect(HWND& window, const wchar_t* initializationData);
    int Count(UINT message);
    bool Send(HWND window, UINT message, WPARAM wParam, LRESULT& reply, LPARAM lParam = 0) const;

    std::wstring modulePath_;
    Surface surface_;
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
