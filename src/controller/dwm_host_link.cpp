// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#include "controller/dwm_host_link.h"

#include <shellapi.h>
#include <shlobj.h>

#include <atomic>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include "controller/explorer_link.h"
#include "core/host_task.h"
#include "win/scheduled_task.h"

namespace lumen {

namespace {

constexpr UINT kStartTickMs = 1000;
constexpr int kStartTicks = 120; // how long a starting host may take to be seen (it may download symbols)

std::vector<char> ReadAll(const std::wstring& path) {
    UniqueHandle file(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    LARGE_INTEGER size{};
    if (!file || !GetFileSizeEx(file.Get(), &size) || size.QuadPart <= 0 || size.QuadPart > 64 * 1024 * 1024) {
        return {};
    }
    std::vector<char> bytes(static_cast<size_t>(size.QuadPart));
    DWORD read = 0;
    if (!ReadFile(file.Get(), bytes.data(), static_cast<DWORD>(bytes.size()), &read, nullptr) ||
        read != bytes.size()) {
        return {};
    }
    return bytes;
}

bool SameContents(const std::wstring& a, const std::wstring& b) {
    const auto first = ReadAll(a);
    return !first.empty() && first == ReadAll(b);
}

bool SameText(const std::wstring& a, const std::wstring& b) {
    return CompareStringOrdinal(a.c_str(), static_cast<int>(a.size()), b.c_str(), static_cast<int>(b.size()), TRUE) ==
           CSTR_EQUAL;
}

std::wstring ProgramDataFolder() {
    PWSTR path = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_ProgramData, KF_FLAG_DEFAULT, nullptr, &path))) return {};
    std::wstring folder = std::wstring(path) + L"\\LumenGlass";
    CoTaskMemFree(path);
    return folder;
}

bool HostRunning() { return static_cast<bool>(UniqueHandle(OpenEventW(SYNCHRONIZE, FALSE, kHostStopEvent))); }

void Signal(const wchar_t* name) {
    if (UniqueHandle event{OpenEventW(EVENT_MODIFY_STATE, FALSE, name)}) SetEvent(event.Get());
}

} // namespace

// Shared with the thread that asks. `answered` is set last.
struct DwmHostLink::Prompt {
    std::atomic<bool> answered{false};
    DWORD error = ERROR_SUCCESS;
    UniqueHandle process; // the elevated --install, if the user agreed
};

DwmHostLink::DwmHostLink(std::wstring settingsPath, HWND window, UINT lensMessage, UINT_PTR timer)
    : settingsPath_(std::move(settingsPath)), ownHost_(PathNextToExecutable(kHostExecutable)),
      installedDir_(ProgramDataFolder()), taskName_(HostTaskName(CurrentUserSid())), window_(window),
      lensMessage_(lensMessage), timer_(timer) {}

DwmHostLink::~DwmHostLink() {
    // Waits for a callback that is running to finish.
    if (wait_) UnregisterWaitEx(wait_, INVALID_HANDLE_VALUE);
    if (window_ && IsWindow(window_)) KillTimer(window_, timer_);
}

const wchar_t* DwmHostLink::Describe(Status status) {
    switch (status) {
    case Status::Off:
        return L"off";
    case Status::Starting:
        return L"starting";
    case Status::Running:
        return L"on";
    case Status::Declined:
        return L"off: administrator rights were not given (Reload settings asks again)";
    case Status::Missing:
        return L"off: lumen-dwm-host.exe is missing";
    case Status::Failed:
        return L"off: the DWM host did not start (see its log)";
    }
    return L"";
}

void DwmHostLink::AllowPrompt() {
    mayPrompt_ = true;
    checked_ = false;
}

void DwmHostLink::Update(bool wanted) {
    if (!wanted) {
        // A running host pauses the lens; none is started for nothing.
        if (HostRunning()) {
            Signal(kHostReloadEvent);
            status_ = Status::Running;
        } else if (status_ != Status::Starting) {
            status_ = Status::Off;
        }
        return;
    }
    if (status_ == Status::Starting) {
        // It reads the settings as it starts; it may have read them already.
        if (HostRunning()) Signal(kHostReloadEvent);
        return;
    }
    if (GetFileAttributesW(ownHost_.c_str()) == INVALID_FILE_ATTRIBUTES) {
        status_ = Status::Missing;
        return;
    }
    if (!checked_) {
        upToDate_ = UpToDate();
        checked_ = true;
    }
    if (upToDate_) {
        if (HostRunning()) {
            Signal(kHostReloadEvent);
            status_ = WatchLens() ? Status::Running : Status::Starting;
            if (status_ == Status::Starting) StartTimer();
            return;
        }
        if (SUCCEEDED(RunTask(taskName_))) {
            status_ = Status::Starting;
            StartTimer();
            return;
        }
        upToDate_ = false; // the task is gone or broken: set it up again
    }
    if (!mayPrompt_) {
        if (status_ != Status::Declined) status_ = Status::Failed;
        return;
    }
    mayPrompt_ = false;
    if (Install()) {
        upToDate_ = true;
        status_ = Status::Starting;
        StartTimer();
    }
}

void DwmHostLink::OnTimer() {
    if (prompt_ && !TakePromptResult()) return;
    if (installer_ && WaitForSingleObject(installer_.Get(), 0) == WAIT_OBJECT_0) {
        DWORD exitCode = 1;
        GetExitCodeProcess(installer_.Get(), &exitCode);
        installer_.Reset();
        if (exitCode != 0) {
            KillTimer(window_, timer_);
            status_ = Status::Failed;
            return;
        }
    }
    if (WatchLens()) {
        KillTimer(window_, timer_);
        status_ = Status::Running;
        // The lens may have reached DWM before the wait did.
        PostMessageW(window_, lensMessage_, 0, 0);
        return;
    }
    if (++ticks_ >= kStartTicks) {
        KillTimer(window_, timer_);
        installer_.Reset();
        status_ = Status::Failed;
    }
}

void DwmHostLink::Stop() {
    if (window_ && IsWindow(window_)) KillTimer(window_, timer_);
    Signal(kHostStopEvent);
    status_ = Status::Off;
}

// The task runs the installed copy with these settings, and that copy is
// this build's host and module.
bool DwmHostLink::UpToDate() const {
    if (installedDir_.empty()) return false;
    std::wstring path;
    std::wstring arguments;
    if (FAILED(TaskAction(taskName_, path, arguments))) return false;
    const std::wstring installedHost = installedDir_ + L"\\" + kHostExecutable;
    return SameText(path, installedHost) && arguments == HostTaskArguments(settingsPath_) &&
           SameContents(ownHost_, installedHost) &&
           SameContents(PathNextToExecutable(kDwmModule), installedDir_ + L"\\" + kDwmModule);
}

// Runs this build's host elevated with --install, which sets up the task and
// starts it. Windows asks the user first, and the call returns only once they
// answered: a thread of its own waits, so that our windows keep working.
// OnTimer picks the answer up. The thread touches only what it shares, so
// quitting need not wait for the user.
bool DwmHostLink::Install() {
    auto prompt = std::make_shared<Prompt>();
    try {
        std::thread([prompt, window = window_, file = ownHost_,
                     parameters = L"--install " + HostTaskArguments(settingsPath_)] {
            const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
            SHELLEXECUTEINFOW info{sizeof(info)};
            info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
            info.hwnd = window;
            info.lpVerb = L"runas";
            info.lpFile = file.c_str();
            info.lpParameters = parameters.c_str();
            info.nShow = SW_HIDE;
            if (ShellExecuteExW(&info)) {
                prompt->process.Reset(info.hProcess);
            } else {
                const DWORD error = GetLastError();
                prompt->error = error ? error : ERROR_GEN_FAILURE;
            }
            if (SUCCEEDED(com)) CoUninitialize();
            prompt->answered = true;
        }).detach();
    } catch (const std::system_error&) {
        status_ = Status::Failed;
        return false;
    }
    prompt_ = std::move(prompt);
    return true;
}

// Whether the user has answered; if so, goes on with what they chose.
bool DwmHostLink::TakePromptResult() {
    if (!prompt_->answered) return false;
    const DWORD error = prompt_->error;
    installer_ = std::move(prompt_->process);
    prompt_.reset();
    ticks_ = 0; // the host's time to start begins now
    if (error != ERROR_SUCCESS) {
        KillTimer(window_, timer_);
        status_ = error == ERROR_CANCELLED ? Status::Declined : Status::Failed;
        return false;
    }
    return true;
}

// Waits for the host's lens event, once the host has made it.
bool DwmHostLink::WatchLens() {
    if (wait_) return true;
    lensEvent_.Reset(OpenEventW(SYNCHRONIZE, FALSE, kHostLensEvent));
    if (!lensEvent_) return false;
    if (!RegisterWaitForSingleObject(&wait_, lensEvent_.Get(), &DwmHostLink::OnLens, this, INFINITE,
                                     WT_EXECUTEDEFAULT)) {
        wait_ = nullptr;
        lensEvent_.Reset();
        return false;
    }
    return true;
}

void DwmHostLink::StartTimer() {
    ticks_ = 0;
    SetTimer(window_, timer_, kStartTickMs, nullptr);
}

void CALLBACK DwmHostLink::OnLens(void* context, BOOLEAN) {
    const auto* self = static_cast<const DwmHostLink*>(context);
    PostMessageW(self->window_, self->lensMessage_, 0, 0);
}

} // namespace lumen
