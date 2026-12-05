// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#include "controller/tray_icon.h"

#include <commctrl.h>
#include <shellapi.h>

#include <cwchar>

namespace lumen {

namespace {
constexpr UINT kIconId = 1;
} // namespace

TrayIcon::TrayIcon(HINSTANCE instance, int iconResource, UINT callbackMessage)
    : instance_(instance), iconResource_(iconResource), callbackMessage_(callbackMessage) {}

TrayIcon::~TrayIcon() { Hide(); }

NOTIFYICONDATAW TrayIcon::Data(UINT flags) const {
    NOTIFYICONDATAW data{};
    data.cbSize = sizeof(data);
    data.hWnd = owner_;
    data.uID = kIconId;
    data.uFlags = flags;
    data.uCallbackMessage = callbackMessage_;
    data.hIcon = icon_;
    // szTip holds 128 characters including the terminator; longer text is cut.
    wcsncpy_s(data.szTip, tooltip_.c_str(), _TRUNCATE);
    data.uVersion = NOTIFYICON_VERSION_4;
    return data;
}

HICON TrayIcon::LoadImageForDpi() const {
    HICON icon = nullptr;
    // LoadIconMetric picks the right size for the current DPI.
    if (FAILED(LoadIconMetric(instance_, MAKEINTRESOURCEW(iconResource_), LIM_SMALL, &icon))) {
        icon = nullptr;
    }
    return icon;
}

bool TrayIcon::Show(HWND owner, const std::wstring& tooltip) {
    Hide();
    owner_ = owner;
    tooltip_ = tooltip;
    icon_ = LoadImageForDpi();

    NOTIFYICONDATAW data = Data(NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP);
    if (!Shell_NotifyIconW(NIM_ADD, &data)) return false;
    visible_ = true;
    Shell_NotifyIconW(NIM_SETVERSION, &data);
    return true;
}

void TrayIcon::SetTooltip(const std::wstring& tooltip) {
    if (tooltip == tooltip_) return;
    tooltip_ = tooltip;
    if (!visible_) return;
    NOTIFYICONDATAW data = Data(NIF_TIP | NIF_SHOWTIP);
    Shell_NotifyIconW(NIM_MODIFY, &data);
}

void TrayIcon::Notify(const std::wstring& title, const std::wstring& text) {
    if (!visible_) return;
    NOTIFYICONDATAW data = Data(NIF_INFO);
    // szInfoTitle holds 64 characters and szInfo 256, terminators included.
    wcsncpy_s(data.szInfoTitle, title.c_str(), _TRUNCATE);
    wcsncpy_s(data.szInfo, text.c_str(), _TRUNCATE);
    data.dwInfoFlags = NIIF_WARNING;
    Shell_NotifyIconW(NIM_MODIFY, &data);
}

void TrayIcon::ReloadImage() {
    if (!visible_) return;
    HICON old = icon_;
    icon_ = LoadImageForDpi();
    NOTIFYICONDATAW data = Data(NIF_ICON);
    Shell_NotifyIconW(NIM_MODIFY, &data);
    if (old) DestroyIcon(old);
}

void TrayIcon::Hide() {
    if (visible_) {
        NOTIFYICONDATAW data = Data(0);
        Shell_NotifyIconW(NIM_DELETE, &data);
        visible_ = false;
    }
    if (icon_) {
        DestroyIcon(icon_);
        icon_ = nullptr;
    }
}

} // namespace lumen
