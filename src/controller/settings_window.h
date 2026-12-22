// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// The settings window: switches for each surface and sliders for the look of
// the glass. Every change takes effect at once. The window exists only while
// it is open, and gives back everything it used when it closes, so the
// controller stays as small and idle as before once it is closed.

#pragma once

#include <windows.h>
#include <commctrl.h>

#include <string>
#include <vector>

#include "core/settings.h"

namespace lumen {

// What the settings window asks of the controller.
class SettingsWindowOwner {
  public:
    // The user changed a setting. Called for every step of a slider.
    virtual void SettingsEdited(const Settings& settings) = 0;
    virtual bool StartsWithWindows() const = 0;
    // Returns false if it could not be changed.
    virtual bool SetStartsWithWindows(bool enabled) = 0;
    virtual void OpenSettingsFile() = 0;

  protected:
    ~SettingsWindowOwner() = default;
};

class SettingsWindow {
  public:
    // `offersStartup`: whether to show "Start with Windows" (only the normal
    // copy of Lumen Glass does).
    SettingsWindow(HINSTANCE instance, int iconResource, SettingsWindowOwner& owner, bool offersStartup);
    ~SettingsWindow();

    SettingsWindow(const SettingsWindow&) = delete;
    SettingsWindow& operator=(const SettingsWindow&) = delete;

    // Opens the window, or brings it to the front.
    void Show(const Settings& settings, const std::wstring& status);

    // Shows settings that changed elsewhere (the file was reloaded).
    void SetSettings(const Settings& settings);

    // The line under the title, such as "On" or what went wrong.
    void SetStatus(const std::wstring& status);

    void Close();

    HWND Window() const { return hwnd_; }

    // For the soak test: makes the window without showing it, draws it once
    // and closes it again. Does nothing while the window is open. With
    // `snapshot`, also saves what it drew there as a .bmp file.
    void Exercise(const Settings& settings, const std::wstring& status, const wchar_t* snapshot = nullptr);

    // Control identifiers, also used by tests through WM_COMMAND.
    enum ControlId : int {
        kGlass = 100,
        kTaskbar,
        kStart,
        kFlyouts,
        kFileExplorer,
        kEmojiPanel,
        kBlur,
        kTint,
        kRefraction,
        kStartup,
        kReset,
        kOpenFile,
    };

  private:
    struct Palette {
        COLORREF background, card, cardBorder, text, secondary, disabled;
        COLORREF accent, onAccent, stroke, rail, thumb, thumbBorder;
        COLORREF button, buttonHover, buttonPressed, buttonBorder;
    };

    // One line of the window: a section heading or a card with a control.
    struct Item {
        int id = 0;                       // 0 for a heading
        const wchar_t* title = L"";
        const wchar_t* subtitle = nullptr;
        bool slider = false;
        int maximum = 0;
        HWND control = nullptr;
        RECT card{};                      // in content coordinates (not scrolled)
        RECT titleRect{};
        RECT subtitleRect{};
        RECT valueRect{};
    };

    bool Create(bool visible);
    void Destroy();
    void CreateResources();
    void FreeFonts();
    void LoadTheme();
    void ApplyFrameTheme();
    void Layout();
    void PlaceWindow();
    void SyncControls();
    void UpdateEnabled();
    void ScrollTo(int y);
    int Scale(float dip) const;
    std::wstring ValueText(const Item& item) const;
    float* SliderValue(int id);
    bool* ToggleValue(int id);
    Item* FindItem(int id);

    void Paint(HDC hdc);
    LRESULT CustomDraw(NMCUSTOMDRAW& draw);
    void DrawToggle(HDC hdc, const RECT& rect, HWND control, UINT state);
    void DrawButton(HDC hdc, const RECT& rect, HWND control, UINT state);
    void DrawSlider(HDC hdc, const RECT& rect, HWND control);
    bool ShowsFocus(HWND control) const;

    void OnCommand(int id, int code);
    void OnSlider(HWND control);
    LRESULT HandleMessage(UINT message, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK SliderProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR id,
                                       DWORD_PTR data);

    HINSTANCE instance_;
    int iconResource_;
    SettingsWindowOwner& owner_;
    bool offersStartup_;
    bool classRegistered_ = false;
    HWND hwnd_ = nullptr;
    UINT dpi_ = 96;
    bool light_ = false;
    Palette colors_{};
    Settings settings_;
    std::wstring status_;
    std::vector<Item> items_;
    HWND resetButton_ = nullptr;
    HWND openButton_ = nullptr;
    RECT headerIcon_{}, headerTitle_{}, headerStatus_{}, hint_{};
    int contentHeight_ = 0;
    int scrollY_ = 0;
    HWND lastFocus_ = nullptr;
    HFONT bodyFont_ = nullptr;
    HFONT captionFont_ = nullptr;
    HFONT strongFont_ = nullptr;
    HFONT titleFont_ = nullptr;
    HICON bigIcon_ = nullptr;
    HICON smallIcon_ = nullptr;
    HICON headerIconImage_ = nullptr;
};

} // namespace lumen
