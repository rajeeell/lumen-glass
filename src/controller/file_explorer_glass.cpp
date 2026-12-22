// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#include "controller/file_explorer_glass.h"

#include <dwmapi.h>

#include <cwchar>
#include <iterator>

namespace lumen {

namespace {

constexpr wchar_t kWindowClass[] = L"CabinetWClass";

// DWMWA_SYSTEMBACKDROP_TYPE and its values. Windows before 11 22H2 refuses
// it, and then nothing changes.
constexpr DWORD kBackdropType = 38;
constexpr int kAcrylic = 3; // DWMSBT_TRANSIENTWINDOW

bool IsFileExplorer(HWND window) {
    wchar_t name[32] = {};
    return GetClassNameW(window, name, static_cast<int>(std::size(name))) > 0 && std::wcscmp(name, kWindowClass) == 0;
}

bool ReadBackdrop(HWND window, int& type) {
    return SUCCEEDED(DwmGetWindowAttribute(window, kBackdropType, &type, sizeof(type)));
}

void SetBackdrop(HWND window, int type) { DwmSetWindowAttribute(window, kBackdropType, &type, sizeof(type)); }

// Calls `action` for every File Explorer window.
template <typename Action> void ForEachWindow(Action action) {
    HWND window = nullptr;
    while ((window = FindWindowExW(nullptr, window, kWindowClass, nullptr)) != nullptr) action(window);
}

} // namespace

void FileExplorerGlass::Set(bool on) {
    if (!on && on_) ForEachWindow([this](HWND window) { TakeBack(window); });
    on_ = on;
    Refresh();
}

bool FileExplorerGlass::Covers(HWND window) const { return on_ && IsFileExplorer(window); }

void FileExplorerGlass::Refresh() const {
    if (on_) ForEachWindow([this](HWND window) { Give(window); });
}

void FileExplorerGlass::Give(HWND window) const {
    int type = 0;
    if (!ReadBackdrop(window, type) || type == kAcrylic) return;
    original_ = type;
    SetBackdrop(window, kAcrylic);
}

void FileExplorerGlass::TakeBack(HWND window) const {
    int type = 0;
    if (ReadBackdrop(window, type) && type == kAcrylic) SetBackdrop(window, original_);
}

} // namespace lumen
