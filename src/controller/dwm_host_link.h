// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <windows.h>

#include <memory>
#include <string>

#include "win/unique_handle.h"

namespace lumen {

// The controller's side of the DWM host (src/dwm/host.cpp), which puts the
// lens into DWM. The host runs elevated; the controller does not. It starts
// the host through a scheduled task (core/host_task.h), setting the task up
// first when there is none or it runs another build: the one time Windows
// asks for administrator rights. It has a running host read the settings
// again, stops it on quit, and tells the controller's window each time the
// lens changed.
class DwmHostLink {
  public:
    enum class Status {
        Off,      // the lens is not wanted and no host runs
        Starting, // being set up or started
        Running,
        Declined, // administrator rights were refused; asked again after AllowPrompt
        Missing,  // lumen-dwm-host.exe is not next to lumen-glass.exe
        Failed,   // the host could not be set up or started; see its log
    };

    // `window` gets `lensMessage` each time the host changed the lens, and
    // WM_TIMER `timer` while the host starts.
    DwmHostLink(std::wstring settingsPath, HWND window, UINT lensMessage, UINT_PTR timer);
    ~DwmHostLink();

    DwmHostLink(const DwmHostLink&) = delete;
    DwmHostLink& operator=(const DwmHostLink&) = delete;

    // Brings the host in line with the settings. Wanted: starts it (setting
    // it up first if needed, at most once until AllowPrompt), or has a
    // running host read the settings again. Not wanted: a running host
    // reads them again, and pauses the lens.
    void Update(bool wanted);

    // Lets the next Update ask for administrator rights again, and check
    // the installed host again.
    void AllowPrompt();

    // For WM_TIMER `timer`: follows a host that is starting.
    void OnTimer();

    // Stops a running host, which pauses the lens. On quit.
    void Stop();

    Status status() const { return status_; }

    static const wchar_t* Describe(Status status);

  private:
    struct Prompt;

    bool UpToDate() const;
    bool Install();
    bool TakePromptResult();
    bool WatchLens();
    void StartTimer();
    static void CALLBACK OnLens(void* context, BOOLEAN);

    std::wstring settingsPath_;
    std::wstring ownHost_;      // lumen-dwm-host.exe next to lumen-glass.exe
    std::wstring installedDir_; // %ProgramData%\LumenGlass
    std::wstring taskName_;
    HWND window_;
    UINT lensMessage_;
    UINT_PTR timer_;
    Status status_ = Status::Off;
    bool checked_ = false;  // whether upToDate_ was worked out this run
    bool upToDate_ = false; // the task runs this build's host with these settings
    bool mayPrompt_ = true;
    int ticks_ = 0;           // timer ticks while starting
    std::shared_ptr<Prompt> prompt_; // Windows' question for administrator rights, while it is open
    UniqueHandle installer_;  // the elevated --install, while it runs
    UniqueHandle lensEvent_;  // the host's lens event, once found
    HANDLE wait_ = nullptr;   // a thread-pool wait on it
};

} // namespace lumen
