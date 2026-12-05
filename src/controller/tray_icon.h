// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <windows.h>
#include <shellapi.h>

#include <string>

namespace lumen {

// The notification-area icon. Explorer can be missing (at sign-in, after a
// crash, on a server without a shell), so every call tolerates failure and the
// owner retries with Show() when Explorer broadcasts "TaskbarCreated".
class TrayIcon {
  public:
    TrayIcon(HINSTANCE instance, int iconResource, UINT callbackMessage);
    ~TrayIcon();

    TrayIcon(const TrayIcon&) = delete;
    TrayIcon& operator=(const TrayIcon&) = delete;

    // Adds the icon, or adds it again after Explorer restarted. Loads the icon
    // for the current DPI. Returns false if the shell refused.
    bool Show(HWND owner, const std::wstring& tooltip);

    // Changes the tooltip. Remembered for the next Show() if hidden.
    void SetTooltip(const std::wstring& tooltip);

    // Shows a warning notification from the icon. Does nothing if hidden.
    void Notify(const std::wstring& title, const std::wstring& text);

    // Loads the icon image again and swaps it in.
    void ReloadImage();

    // Removes the icon and frees its image.
    void Hide();

    bool Visible() const { return visible_; }

  private:
    NOTIFYICONDATAW Data(UINT flags) const;
    HICON LoadImageForDpi() const;

    HINSTANCE instance_;
    int iconResource_;
    UINT callbackMessage_;
    HWND owner_ = nullptr;
    HICON icon_ = nullptr;
    std::wstring tooltip_;
    bool visible_ = false;
};

} // namespace lumen
