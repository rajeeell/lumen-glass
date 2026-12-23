// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <windows.h>

#include <atomic>
#include <string>
#include <thread>

#include "core/glass_look.h"
#include "core/surface_targets.h"

namespace lumen {

// The controller's side of the module (src/explorer) for one surface. Loads
// the module into the process that hosts the surface (explorer.exe for the
// taskbar, StartMenuExperienceHost.exe for Start, and so on), then tells it
// what to do. What it tells the module is posted, so it also reaches a host
// that Windows has suspended while its surface is closed.
class ExplorerLink {
  public:
    enum class Result {
        Ok,
        NoHost,          // the surface's process is not running yet
        ModuleMissing,   // lumen-explorer.dll is not next to lumen-glass.exe
        LoadFailed,      // XAML diagnostics refused to load the module
        NotResponding,   // the module was loaded but did not answer
        WrongVersion,    // a module from another Lumen Glass build is loaded
        Asleep,          // Windows suspended the host while its surface is closed: nothing can load now
        Connecting,      // the module is being loaded in the background (NotifyWhenConnected)
    };

    ExplorerLink(std::wstring modulePath, Surface surface);
    ~ExplorerLink(); // waits for a load in the background

    ExplorerLink(const ExplorerLink&) = delete;
    ExplorerLink& operator=(const ExplorerLink&) = delete;

    // From now on Apply loads the module in the background, which can take
    // seconds: it returns Connecting, and `window` gets `message` with `id`
    // and the Result once that is over. If Ok, call Apply again. Without
    // this, Apply waits.
    void NotifyWhenConnected(HWND window, UINT message, WPARAM id);

    Surface surface() const { return surface_; }

    // The process id of the surface's host in this session, or 0.
    DWORD HostProcessId() const;

    // Makes sure the module runs in the current host, loading it if needed,
    // and asks it to turn the glass on or off, with the given look (or the
    // last one given). Safe to call again, for example after the host
    // restarted. The module carries the request out shortly after, or once a
    // suspended host resumes.
    Result Apply(bool glass, const GlassLook* look = nullptr);

    // Restores the surface if the module is loaded. Never loads it.
    void Restore();

    // Number of background elements the module tracks (one per taskbar, the
    // panels of Start or a flyout), or -1 if not connected. Needs an answer,
    // so -1 while the host is suspended.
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
    Result ConnectInBackground();
    int Count(UINT message);
    void PrepareSandboxedHost();
    bool Send(HWND window, UINT message, WPARAM wParam, LRESULT& reply, LPARAM lParam = 0) const;
    bool Post(HWND window, bool glass) const;

    std::wstring modulePath_;
    Surface surface_;
    UINT setGlass_;
    UINT status_;
    UINT applied_;
    UINT dump_;
    GlassLook look_;
    mutable std::atomic<DWORD> lastHost_{0}; // the last host found; not used for the taskbar
    bool sandboxPrepared_ = false;
    HWND notify_ = nullptr;
    UINT notifyMessage_ = 0;
    WPARAM notifyId_ = 0;
    std::atomic<bool> connecting_{false};
    std::thread worker_; // runs Connect; at most one at a time
};

// Full path of the running executable, or empty if it cannot be read.
std::wstring ExecutablePath();

// Path of a file next to the running executable.
std::wstring PathNextToExecutable(const wchar_t* fileName);

} // namespace lumen
