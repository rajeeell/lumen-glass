// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// The settings window is made of ordinary Windows controls (check boxes,
// trackbars and buttons), so the keyboard, focus and screen readers work as
// they do everywhere. Only their drawing is our own, through custom draw, to
// look like the switches and sliders of Windows 11 Settings in the dark and
// the light theme alike.

#include "controller/settings_window.h"

#include <windows.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <uxtheme.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <iterator>

#include "core/geometry.h"
#include "version.h"

namespace lumen {

namespace {

constexpr wchar_t kClassName[] = L"LumenGlass.Settings";
constexpr wchar_t kTitle[] = L"Lumen Glass";
// The window opens by itself on the very first start, so it says how to come back.
constexpr wchar_t kHint[] =
    L"You can close this window; the glass stays on. To open it again, click the Lumen Glass icon near the clock "
    L"(it may be behind the ^ arrow). To turn everything off, right-click the icon and choose Quit.";
constexpr UINT_PTR kControlSubclass = 1;

// DWM window attributes that older SDKs do not name.
constexpr DWORD kDwmDarkMode = 20;     // DWMWA_USE_IMMERSIVE_DARK_MODE
constexpr DWORD kDwmCaptionColor = 35; // DWMWA_CAPTION_COLOR
constexpr DWORD kDwmTextColor = 36;    // DWMWA_TEXT_COLOR

// Sizes, in DIPs.
constexpr float kClientWidth = 560;
constexpr float kMargin = 24;
constexpr float kCardPadding = 16;
constexpr float kCardGap = 4;
constexpr float kToggleWidth = 92;
constexpr float kSliderWidth = 160;
constexpr float kValueWidth = 44;
constexpr float kControlHeight = 32;
constexpr float kThumb = 20;

bool AppsUseLightTheme() {
    DWORD value = 1;
    DWORD size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &value, &size) != ERROR_SUCCESS) {
        return true;
    }
    return value != 0;
}

// The accent color as Windows 11 uses it on controls: a lighter shade in the
// dark theme, a darker one in the light theme.
COLORREF AccentColor(bool light) {
    BYTE palette[32] = {};
    DWORD size = sizeof(palette);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Accent",
                     L"AccentPalette", RRF_RT_REG_BINARY, nullptr, palette, &size) == ERROR_SUCCESS &&
        size >= 28) {
        const BYTE* color = palette + (light ? 4 : 1) * 4;
        return RGB(color[0], color[1], color[2]);
    }
    return light ? RGB(0, 95, 184) : RGB(76, 194, 255);
}

COLORREF Mix(COLORREF a, COLORREF b, float t) {
    const auto channel = [t](int x, int y) { return static_cast<BYTE>(std::lround(x + (y - x) * t)); };
    return RGB(channel(GetRValue(a), GetRValue(b)), channel(GetGValue(a), GetGValue(b)),
               channel(GetBValue(a), GetBValue(b)));
}

// The pixels of the bitmap a buffer draws into, to paint smooth shapes into
// directly (core/geometry). Empty if the DC has no 32-bit DIB selected.
struct Canvas {
    uint32_t* pixels = nullptr;
    int width = 0;
    int height = 0;
    int stride = 0; // in pixels
};

Canvas CanvasOf(HDC dc) {
    Canvas canvas;
    DIBSECTION dib{};
    const auto bitmap = static_cast<HBITMAP>(GetCurrentObject(dc, OBJ_BITMAP));
    if (!bitmap || GetObjectW(bitmap, sizeof(dib), &dib) != sizeof(dib) || !dib.dsBm.bmBits ||
        dib.dsBm.bmBitsPixel != 32) {
        return canvas;
    }
    canvas.width = dib.dsBm.bmWidth;
    canvas.height = dib.dsBm.bmHeight;
    canvas.stride = dib.dsBm.bmWidthBytes / 4;
    // Every bitmap drawn into here is a Buffer's, which is top-down. (GetObject
    // does not say which way a DIB section runs, so it cannot be asked.)
    canvas.pixels = static_cast<uint32_t*>(dib.dsBm.bmBits);
    GdiFlush(); // GDI drawing so far must land before we touch the pixels
    return canvas;
}

uint32_t ToRgb(COLORREF c) {
    return (static_cast<uint32_t>(GetRValue(c)) << 16) | (static_cast<uint32_t>(GetGValue(c)) << 8) | GetBValue(c);
}

void FillRound(const Canvas& g, COLORREF color, float x, float y, float w, float h, float r) {
    if (w <= 0 || h <= 0) return;
    PaintRoundedRect(g.pixels, g.width, g.height, g.stride, RectF{x, y, x + w, y + h}, r, 0.0f, ToRgb(color));
}

// A line of `width` inside the rectangle.
void StrokeRound(const Canvas& g, COLORREF color, float width, float x, float y, float w, float h, float r) {
    PaintRoundedRect(g.pixels, g.width, g.height, g.stride, RectF{x, y, x + w, y + h}, r, width, ToRgb(color));
}

void FillCircle(const Canvas& g, COLORREF color, float cx, float cy, float d) {
    PaintRoundedRect(g.pixels, g.width, g.height, g.stride, RectF{cx - d / 2, cy - d / 2, cx + d / 2, cy + d / 2},
                     d / 2, 0.0f, ToRgb(color));
}
void Fill(HDC dc, const RECT& rect, COLORREF color) {
    SetDCBrushColor(dc, color);
    FillRect(dc, &rect, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}

void DrawTextIn(HDC dc, HFONT font, COLORREF color, const wchar_t* text, RECT rect, UINT format) {
    const HGDIOBJ old = SelectObject(dc, font);
    SetTextColor(dc, color);
    SetBkMode(dc, TRANSPARENT);
    DrawTextW(dc, text, -1, &rect, format | DT_NOPREFIX);
    SelectObject(dc, old);
}

int TextHeight(HDC dc, HFONT font, const wchar_t* text, int width) {
    const HGDIOBJ old = SelectObject(dc, font);
    RECT rect{0, 0, std::max(width, 1), 0};
    DrawTextW(dc, text, -1, &rect, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
    SelectObject(dc, old);
    return rect.bottom;
}

int TextWidth(HDC dc, HFONT font, const wchar_t* text) {
    const HGDIOBJ old = SelectObject(dc, font);
    RECT rect{};
    DrawTextW(dc, text, -1, &rect, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, old);
    return rect.right;
}

int CALLBACK OnFontFamily(const LOGFONTW*, const TEXTMETRICW*, DWORD, LPARAM found) {
    *reinterpret_cast<bool*>(found) = true;
    return 0;
}

bool FontInstalled(const wchar_t* face) {
    LOGFONTW font{};
    font.lfCharSet = DEFAULT_CHARSET;
    wcsncpy_s(font.lfFaceName, face, _TRUNCATE);
    bool found = false;
    if (HDC dc = GetDC(nullptr)) {
        EnumFontFamiliesExW(dc, &font, &OnFontFamily, reinterpret_cast<LPARAM>(&found), 0);
        ReleaseDC(nullptr, dc);
    }
    return found;
}

HFONT MakeFont(const wchar_t* face, int pixels, int weight) {
    return CreateFontW(-pixels, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                       CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face);
}

RECT Shifted(RECT rect, int dy) {
    OffsetRect(&rect, 0, dy);
    return rect;
}

// Draws into a bitmap and copies it to the screen in one go, so nothing
// flickers. If the bitmap cannot be made, draws straight to the target.
class Buffer {
  public:
    Buffer(HDC target, int width, int height) : target_(target), width_(width), height_(height) {
        if (width <= 0 || height <= 0) return;
        dc_ = CreateCompatibleDC(target);
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(info.bmiHeader);
        info.bmiHeader.biWidth = width;
        info.bmiHeader.biHeight = -height; // top-down
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr;
        bitmap_ = dc_ ? CreateDIBSection(target, &info, DIB_RGB_COLORS, &bits, nullptr, 0) : nullptr;
        if (!bitmap_) {
            if (dc_) DeleteDC(dc_);
            dc_ = nullptr;
            return;
        }
        old_ = SelectObject(dc_, bitmap_);
    }
    ~Buffer() {
        if (!dc_) return;
        BitBlt(target_, 0, 0, width_, height_, dc_, 0, 0, SRCCOPY);
        SelectObject(dc_, old_);
        DeleteObject(bitmap_);
        DeleteDC(dc_);
    }
    Buffer(const Buffer&) = delete;
    Buffer& operator=(const Buffer&) = delete;

    HDC Get() const { return dc_ ? dc_ : target_; }

  private:
    HDC target_;
    int width_;
    int height_;
    HDC dc_ = nullptr;
    HBITMAP bitmap_ = nullptr;
    HGDIOBJ old_ = nullptr;
};



} // namespace

SettingsWindow::SettingsWindow(HINSTANCE instance, int iconResource, SettingsWindowOwner& owner, bool offersStartup)
    : instance_(instance), iconResource_(iconResource), owner_(owner), offersStartup_(offersStartup) {
    items_ = {
        {kGlass, L"Glass", L"Turns every effect on or off"},
        {0, L"Where"},
        {kTaskbar, L"Taskbar", L"Also Alt+Tab, Task View, menus, window previews and the volume bar"},
        {kStart, L"Start menu"},
        {kFlyouts, L"Quick settings and notifications", L"Also the taskbar's jump lists"},
        {kFileExplorer, L"File Explorer", L"The tabs and address bar of the window you are using"},
        {kEmojiPanel, L"Emoji panel and clipboard history",
         L"Windows runs these with the touch keyboard, so turning this on loads Lumen Glass there too"},
        {0, L"Look"},
        {kBlur, L"Blur", L"How much what is behind the glass is frosted", true, 30},
        {kTint, L"Tint", L"Keeps text on the glass readable", true, 100},
        {kRefraction, L"Refraction",
         L"How far the glass edge bends what is behind it. Windows asks for administrator rights the first time.",
         true, 40},
    };
    if (offersStartup_) {
        items_.push_back({0, L"General"});
        items_.push_back({kStartup, L"Start with Windows", L"Turns the glass on when you sign in"});
    }
}

SettingsWindow::~SettingsWindow() {
    Destroy();
    if (classRegistered_) UnregisterClassW(kClassName, instance_);
}

void SettingsWindow::Show(const Settings& settings, const std::wstring& status) {
    settings_ = settings;
    status_ = status;
    if (!hwnd_) {
        Create(true);
        return;
    }
    SyncControls();
    UpdateEnabled();
    InvalidateRect(hwnd_, nullptr, FALSE);
    if (IsIconic(hwnd_)) ShowWindow(hwnd_, SW_RESTORE);
    SetForegroundWindow(hwnd_);
}

void SettingsWindow::SetSettings(const Settings& settings) {
    settings_ = settings;
    if (!hwnd_) return;
    SyncControls();
    UpdateEnabled();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void SettingsWindow::SetStatus(const std::wstring& status) {
    if (status == status_) return;
    status_ = status;
    if (!hwnd_) return;
    const RECT rect = Shifted(headerStatus_, -scrollY_);
    InvalidateRect(hwnd_, &rect, FALSE);
}

void SettingsWindow::Close() { Destroy(); }

void SettingsWindow::Exercise(const Settings& settings, const std::wstring& status, const wchar_t* snapshot) {
    if (hwnd_) return;
    settings_ = settings;
    status_ = status;
    if (!Create(false)) return;
    RECT client{};
    GetClientRect(hwnd_, &client);
    const int width = std::max<int>(client.right, 1);
    const int height = std::max<int>(client.bottom, 1);
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height; // top-down
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HDC dc = CreateCompatibleDC(nullptr);
    HBITMAP bitmap = dc ? CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0) : nullptr;
    if (dc && bitmap) {
        const HGDIOBJ old = SelectObject(dc, bitmap);
        SendMessageW(hwnd_, WM_PRINTCLIENT, reinterpret_cast<WPARAM>(dc), PRF_CLIENT);
        // Each control draws itself where it sits in the window.
        for (HWND child = GetWindow(hwnd_, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT)) {
            RECT rect{};
            GetWindowRect(child, &rect);
            MapWindowPoints(nullptr, hwnd_, reinterpret_cast<POINT*>(&rect), 2);
            // Controls may leave a clip region behind, which would hide
            // the ones drawn after them.
            const int saved = SaveDC(dc);
            SetViewportOrgEx(dc, rect.left, rect.top, nullptr);
            SendMessageW(child, WM_PRINTCLIENT, reinterpret_cast<WPARAM>(dc), PRF_CLIENT);
            RestoreDC(dc, saved);
        }
        GdiFlush();
        if (snapshot) {
            BITMAPFILEHEADER file{};
            const DWORD size = static_cast<DWORD>(width) * static_cast<DWORD>(height) * 4;
            file.bfType = 0x4D42; // "BM"
            file.bfOffBits = sizeof(file) + sizeof(info.bmiHeader);
            file.bfSize = file.bfOffBits + size;
            HANDLE out = CreateFileW(snapshot, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (out != INVALID_HANDLE_VALUE) {
                DWORD written = 0;
                WriteFile(out, &file, sizeof(file), &written, nullptr);
                WriteFile(out, &info.bmiHeader, sizeof(info.bmiHeader), &written, nullptr);
                WriteFile(out, bits, size, &written, nullptr);
                CloseHandle(out);
            }
        }
        SelectObject(dc, old);
    }
    if (bitmap) DeleteObject(bitmap);
    if (dc) DeleteDC(dc);
    Destroy();
}
bool SettingsWindow::Create(bool visible) {
    if (hwnd_) return true;

    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_BAR_CLASSES | ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&controls);
    if (!classRegistered_) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = &SettingsWindow::WindowProc;
        wc.hInstance = instance_;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = kClassName;
        if (!RegisterClassExW(&wc)) {
            return false;
        }
        classRegistered_ = true;
    }

    // Opens on the display under the mouse pointer (where the tray icon was
    // clicked). Its size follows once the display's scale is known.
    POINT cursor{};
    GetCursorPos(&cursor);
    MONITORINFO monitor{sizeof(monitor)};
    GetMonitorInfoW(MonitorFromPoint(cursor, MONITOR_DEFAULTTOPRIMARY), &monitor);
    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_THICKFRAME | WS_VSCROLL |
                        WS_CLIPCHILDREN;
    if (!CreateWindowExW(WS_EX_CONTROLPARENT, kClassName, kTitle, style, monitor.rcWork.left, monitor.rcWork.top,
                         200, 200, nullptr, nullptr, instance_, this)) {
        return false;
    }
    dpi_ = GetDpiForWindow(hwnd_);
    LoadTheme();
    CreateResources();

    for (Item& item : items_) {
        if (!item.id) continue;
        const auto id = reinterpret_cast<HMENU>(static_cast<INT_PTR>(item.id));
        if (item.slider) {
            item.control = CreateWindowExW(0, TRACKBAR_CLASSW, item.title,
                                           WS_CHILD | WS_VISIBLE | WS_TABSTOP | TBS_HORZ | TBS_NOTICKS, 0, 0, 0, 0,
                                           hwnd_, id, instance_, nullptr);
            if (!item.control) continue;
            SendMessageW(item.control, TBM_SETRANGEMIN, FALSE, 0);
            SendMessageW(item.control, TBM_SETRANGEMAX, FALSE, item.maximum);
            SendMessageW(item.control, TBM_SETLINESIZE, 0, 1);
            SendMessageW(item.control, TBM_SETPAGESIZE, 0, std::max(item.maximum / 10, 1));
        } else {
            item.control = CreateWindowExW(0, WC_BUTTONW, item.title,
                                           WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX, 0, 0, 0, 0, hwnd_,
                                           id, instance_, nullptr);
        }
        if (item.control) {
            SetWindowSubclass(item.control, &SettingsWindow::SliderProc, kControlSubclass,
                              reinterpret_cast<DWORD_PTR>(this));
        }
    }
    resetButton_ = CreateWindowExW(0, WC_BUTTONW, L"Reset to defaults", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                                   0, 0, 0, 0, hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kReset)),
                                   instance_, nullptr);
    openButton_ = CreateWindowExW(0, WC_BUTTONW, L"Open settings file", WS_CHILD | WS_VISIBLE | WS_TABSTOP, 0,
                                  0, 0, 0, hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kOpenFile)),
                                  instance_, nullptr);
    for (HWND button : {resetButton_, openButton_}) {
        if (button) {
            SetWindowSubclass(button, &SettingsWindow::SliderProc, kControlSubclass,
                              reinterpret_cast<DWORD_PTR>(this));
        }
    }

    SyncControls();
    UpdateEnabled();
    ApplyFrameTheme();
    PlaceWindow();
    if (visible) {
        ShowWindow(hwnd_, SW_SHOWNORMAL);
        UpdateWindow(hwnd_);
        SetForegroundWindow(hwnd_);
        if (items_.front().control) SetFocus(items_.front().control);
    }
    return true;
}


void SettingsWindow::Destroy() {
    if (hwnd_) DestroyWindow(hwnd_); // WM_NCDESTROY gives everything back
}

void SettingsWindow::CreateResources() {
    FreeFonts();
    const wchar_t* text = FontInstalled(L"Segoe UI Variable Text") ? L"Segoe UI Variable Text" : L"Segoe UI";
    const wchar_t* display =
        FontInstalled(L"Segoe UI Variable Display") ? L"Segoe UI Variable Display" : L"Segoe UI";
    bodyFont_ = MakeFont(text, Scale(14), FW_NORMAL);
    captionFont_ = MakeFont(text, Scale(12), FW_NORMAL);
    strongFont_ = MakeFont(text, Scale(14), FW_SEMIBOLD);
    titleFont_ = MakeFont(display, Scale(24), FW_SEMIBOLD);

    const auto load = [&](int size) {
        HICON icon = nullptr;
        LoadIconWithScaleDown(instance_, MAKEINTRESOURCEW(iconResource_), size, size, &icon);
        return icon;
    };
    HICON largeIcon = load(GetSystemMetricsForDpi(SM_CXICON, dpi_));
    HICON smallIcon = load(GetSystemMetricsForDpi(SM_CXSMICON, dpi_));
    if (hwnd_) {
        SendMessageW(hwnd_, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(largeIcon));
        SendMessageW(hwnd_, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(smallIcon));
    }
    if (bigIcon_) DestroyIcon(bigIcon_);
    if (smallIcon_) DestroyIcon(smallIcon_);
    if (headerIconImage_) DestroyIcon(headerIconImage_);
    bigIcon_ = largeIcon;
    smallIcon_ = smallIcon;
    headerIconImage_ = load(Scale(32));
}

void SettingsWindow::FreeFonts() {
    for (HFONT* font : {&bodyFont_, &captionFont_, &strongFont_, &titleFont_}) {
        if (*font) DeleteObject(*font);
        *font = nullptr;
    }
}

void SettingsWindow::LoadTheme() {
    light_ = AppsUseLightTheme();
    if (light_) {
        colors_ = Palette{RGB(243, 243, 243), RGB(251, 251, 251), RGB(229, 229, 229), RGB(27, 27, 27),
                          RGB(96, 96, 96),    RGB(160, 160, 160), 0,                  RGB(255, 255, 255),
                          RGB(133, 133, 133), RGB(138, 138, 138), RGB(255, 255, 255), RGB(214, 214, 214),
                          RGB(251, 251, 251), RGB(246, 246, 246), RGB(240, 240, 240), RGB(214, 214, 214)};
    } else {
        colors_ = Palette{RGB(32, 32, 32),    RGB(43, 43, 43),    RGB(29, 29, 29),    RGB(255, 255, 255),
                          RGB(206, 206, 206), RGB(110, 110, 110), 0,                  RGB(0, 0, 0),
                          RGB(160, 160, 160), RGB(151, 151, 151), RGB(69, 69, 69),    RGB(80, 80, 80),
                          RGB(55, 55, 55),    RGB(62, 62, 62),    RGB(48, 48, 48),    RGB(68, 68, 68)};
    }
    colors_.accent = AccentColor(light_);
}

void SettingsWindow::ApplyFrameTheme() {
    if (!hwnd_) return;
    const BOOL dark = light_ ? FALSE : TRUE;
    DwmSetWindowAttribute(hwnd_, kDwmDarkMode, &dark, sizeof(dark));
    // The title bar takes the window's own color (Windows 11; ignored before).
    DwmSetWindowAttribute(hwnd_, kDwmCaptionColor, &colors_.background, sizeof(COLORREF));
    DwmSetWindowAttribute(hwnd_, kDwmTextColor, &colors_.text, sizeof(COLORREF));
    SetWindowTheme(hwnd_, light_ ? L"Explorer" : L"DarkMode_Explorer", nullptr); // the scroll bar
    SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE |
                                                 SWP_FRAMECHANGED);
}

int SettingsWindow::Scale(float dip) const { return static_cast<int>(std::lround(dip * dpi_ / 96.0f)); }

float* SettingsWindow::SliderValue(int id) {
    switch (id) {
    case kBlur:
        return &settings_.blur;
    case kTint:
        return &settings_.tint;
    case kRefraction:
        return &settings_.refraction;
    }
    return nullptr;
}

bool* SettingsWindow::ToggleValue(int id) {
    switch (id) {
    case kGlass:
        return &settings_.enabled;
    case kTaskbar:
        return &settings_.taskbar;
    case kStart:
        return &settings_.start;
    case kFlyouts:
        return &settings_.flyouts;
    case kFileExplorer:
        return &settings_.fileExplorer;
    case kEmojiPanel:
        return &settings_.emojiPanel;
    }
    return nullptr;
}

SettingsWindow::Item* SettingsWindow::FindItem(int id) {
    for (Item& item : items_) {
        if (item.id == id && id != 0) return &item;
    }
    return nullptr;
}

std::wstring SettingsWindow::ValueText(const Item& item) const {
    const float* value = const_cast<SettingsWindow*>(this)->SliderValue(item.id);
    if (!value) return {};
    const long number = std::lround(*value);
    if (number == 0 && item.id != kTint) return L"Off";
    std::wstring text = std::to_wstring(number);
    if (item.id == kTint) text += L"%";
    return text;
}

void SettingsWindow::SyncControls() {
    for (Item& item : items_) {
        if (!item.control) continue;
        if (item.slider) {
            SendMessageW(item.control, TBM_SETPOS, TRUE, std::lround(*SliderValue(item.id)));
        } else if (item.id == kStartup) {
            Button_SetCheck(item.control, owner_.StartsWithWindows() ? BST_CHECKED : BST_UNCHECKED);
        } else if (const bool* value = ToggleValue(item.id)) {
            Button_SetCheck(item.control, *value ? BST_CHECKED : BST_UNCHECKED);
        }
        InvalidateRect(item.control, nullptr, FALSE);
    }
}

// Everything but the master switch and "Start with Windows" follows the master switch.
void SettingsWindow::UpdateEnabled() {
    for (const Item& item : items_) {
        if (!item.control || item.id == kGlass || item.id == kStartup) continue;
        EnableWindow(item.control, settings_.enabled ? TRUE : FALSE);
    }
}

void SettingsWindow::Layout() {
    if (!hwnd_ || !bodyFont_) return;
    RECT client{};
    GetClientRect(hwnd_, &client);
    HDC dc = GetDC(hwnd_);
    if (!dc) return;

    // First where everything goes in the scrolled content...
    const int left = Scale(kMargin);
    const int right = std::max<int>(client.right - Scale(kMargin), left + Scale(200));
    int y = Scale(20);
    headerIcon_ = {left, y + Scale(6), left + Scale(32), y + Scale(38)};
    headerTitle_ = {left + Scale(46), y, right, y + Scale(32)};
    headerStatus_ = {left + Scale(46), y + Scale(30), right, y + Scale(48)};
    y += Scale(60);
    hint_ = {left, y, right, y + TextHeight(dc, captionFont_, kHint, right - left)};
    y = hint_.bottom + Scale(14);
    bool afterCard = false;
    for (Item& item : items_) {
        if (!item.id) {
            y += Scale(14);
            item.titleRect = {left, y, right, y + Scale(20)};
            y += Scale(26);
            afterCard = false;
            continue;
        }
        if (afterCard) y += Scale(kCardGap);
        const int controlWidth = Scale(item.slider ? kSliderWidth + 8 + kValueWidth : kToggleWidth);
        const int textLeft = left + Scale(kCardPadding);
        const int textRight = right - Scale(kCardPadding) - controlWidth - Scale(kCardPadding);
        const int titleHeight = TextHeight(dc, bodyFont_, item.title, textRight - textLeft);
        const int subtitleHeight = item.subtitle ? TextHeight(dc, captionFont_, item.subtitle, textRight - textLeft) : 0;
        const int textHeight = titleHeight + (subtitleHeight ? Scale(2) + subtitleHeight : 0);
        const int height = std::max(Scale(item.subtitle ? 60.0f : 48.0f), textHeight + Scale(22));
        item.card = {left, y, right, y + height};
        const int textTop = y + (height - textHeight) / 2;
        item.titleRect = {textLeft, textTop, textRight, textTop + titleHeight};
        item.subtitleRect = {textLeft, textTop + titleHeight + Scale(2), textRight, textTop + textHeight};
        const int controlRight = right - Scale(kCardPadding);
        const int controlTop = y + (height - Scale(kControlHeight)) / 2;
        item.valueRect = {controlRight - Scale(kValueWidth), controlTop, controlRight,
                          controlTop + Scale(kControlHeight)};
        y += height;
        afterCard = true;
    }
    y += Scale(20);
    const int buttonsTop = y;
    const int resetWidth = TextWidth(dc, bodyFont_, L"Reset to defaults") + Scale(32);
    const int openWidth = TextWidth(dc, bodyFont_, L"Open settings file") + Scale(32);
    y += Scale(32) + Scale(20);
    contentHeight_ = y;
    ReleaseDC(hwnd_, dc);

    // ...then the scroll position, and the controls where it puts them.
    const int page = std::max<int>(client.bottom, 1);
    scrollY_ = std::clamp(scrollY_, 0, std::max(contentHeight_ - page, 0));
    const int dy = -scrollY_;
    HDWP defer = BeginDeferWindowPos(static_cast<int>(items_.size()) + 2);
    const auto place = [&](HWND control, int x, int top, int width, int height) {
        if (!control) return;
        const UINT flags = SWP_NOZORDER | SWP_NOACTIVATE;
        if (defer) {
            defer = DeferWindowPos(defer, control, nullptr, x, top + dy, width, height, flags);
        } else {
            SetWindowPos(control, nullptr, x, top + dy, width, height, flags);
        }
    };
    for (const Item& item : items_) {
        if (!item.control) continue;
        const int controlTop = item.valueRect.top;
        const int controlRight = item.valueRect.right;
        if (item.slider) {
            place(item.control, controlRight - Scale(kValueWidth + 8 + kSliderWidth), controlTop, Scale(kSliderWidth),
                  Scale(kControlHeight));
        } else {
            place(item.control, controlRight - Scale(kToggleWidth), controlTop, Scale(kToggleWidth),
                  Scale(kControlHeight));
        }
    }
    place(resetButton_, left, buttonsTop, resetWidth, Scale(32));
    place(openButton_, right - openWidth, buttonsTop, openWidth, Scale(32));
    if (defer) EndDeferWindowPos(defer);

    SCROLLINFO scroll{sizeof(scroll), SIF_RANGE | SIF_PAGE | SIF_POS, 0, contentHeight_ - 1,
                      static_cast<UINT>(page), scrollY_, 0};
    SetScrollInfo(hwnd_, SB_VERT, &scroll, TRUE);
}

void SettingsWindow::PlaceWindow() {
    const DWORD style = static_cast<DWORD>(GetWindowLongPtrW(hwnd_, GWL_STYLE));
    const DWORD exStyle = static_cast<DWORD>(GetWindowLongPtrW(hwnd_, GWL_EXSTYLE));
    RECT frame{0, 0, Scale(kClientWidth), Scale(400)};
    AdjustWindowRectExForDpi(&frame, style, FALSE, exStyle, dpi_);
    // Sized to the final width first, so the text wraps as it will.
    SetWindowPos(hwnd_, nullptr, 0, 0, frame.right - frame.left, frame.bottom - frame.top,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    Layout();

    MONITORINFO monitor{sizeof(monitor)};
    GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &monitor);
    const RECT& work = monitor.rcWork;
    RECT wanted{0, 0, Scale(kClientWidth), contentHeight_};
    AdjustWindowRectExForDpi(&wanted, style, FALSE, exStyle, dpi_);
    const int width = wanted.right - wanted.left;
    const int height = std::min<int>(wanted.bottom - wanted.top, work.bottom - work.top - Scale(48));
    SetWindowPos(hwnd_, nullptr, work.left + (work.right - work.left - width) / 2,
                 work.top + (work.bottom - work.top - height) / 2, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
}

void SettingsWindow::ScrollTo(int y) {
    RECT client{};
    GetClientRect(hwnd_, &client);
    y = std::clamp(y, 0, std::max<int>(contentHeight_ - client.bottom, 0));
    if (y == scrollY_) return;
    scrollY_ = y;
    Layout();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

bool SettingsWindow::ShowsFocus(HWND control) const {
    return GetFocus() == control && !(SendMessageW(control, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS);
}

void SettingsWindow::Paint(HDC target) {
    RECT client{};
    GetClientRect(hwnd_, &client);
    Buffer buffer(target, client.right, client.bottom);
    HDC dc = buffer.Get();
    Fill(dc, client, colors_.background);
    const int dy = -scrollY_;
    {
        const Canvas g = CanvasOf(dc);
        const float radius = static_cast<float>(Scale(6));
        for (const Item& item : items_) {
            if (!item.id) continue;
            const RECT card = Shifted(item.card, dy);
            const auto x = static_cast<float>(card.left);
            const auto top = static_cast<float>(card.top);
            const auto w = static_cast<float>(card.right - card.left);
            const auto h = static_cast<float>(card.bottom - card.top);
            FillRound(g, colors_.card, x, top, w, h, radius);
            StrokeRound(g, colors_.cardBorder, 1.0f, x, top, w, h, radius);
        }
    }
    if (headerIconImage_) {
        DrawIconEx(dc, headerIcon_.left, headerIcon_.top + dy, headerIconImage_, Scale(32), Scale(32), 0, nullptr,
                   DI_NORMAL);
    }
    DrawTextIn(dc, titleFont_, colors_.text, kTitle, Shifted(headerTitle_, dy), DT_SINGLELINE | DT_VCENTER);
    const std::wstring status = L"Version " LUMEN_VERSION_WSTRING + (status_.empty() ? L"" : L"  \x00B7  " + status_);
    DrawTextIn(dc, captionFont_, colors_.secondary, status.c_str(), Shifted(headerStatus_, dy),
               DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    DrawTextIn(dc, captionFont_, colors_.secondary, kHint, Shifted(hint_, dy), DT_WORDBREAK);
    for (const Item& item : items_) {
        if (!item.id) {
            DrawTextIn(dc, strongFont_, colors_.text, item.title, Shifted(item.titleRect, dy),
                       DT_SINGLELINE | DT_VCENTER);
            continue;
        }
        const bool enabled = !item.control || IsWindowEnabled(item.control);
        DrawTextIn(dc, bodyFont_, enabled ? colors_.text : colors_.disabled, item.title,
                   Shifted(item.titleRect, dy), DT_WORDBREAK);
        if (item.subtitle) {
            DrawTextIn(dc, captionFont_, enabled ? colors_.secondary : colors_.disabled, item.subtitle,
                       Shifted(item.subtitleRect, dy), DT_WORDBREAK);
        }
        if (item.slider) {
            DrawTextIn(dc, bodyFont_, enabled ? colors_.text : colors_.disabled, ValueText(item).c_str(),
                       Shifted(item.valueRect, dy), DT_SINGLELINE | DT_VCENTER | DT_RIGHT);
        }
    }
}

LRESULT SettingsWindow::CustomDraw(NMCUSTOMDRAW& draw) {
    if (draw.dwDrawStage != CDDS_PREPAINT) return CDRF_DODEFAULT;
    HWND control = draw.hdr.hwndFrom;
    RECT rect{};
    GetClientRect(control, &rect);
    Buffer buffer(draw.hdc, rect.right, rect.bottom);
    const int id = static_cast<int>(draw.hdr.idFrom);
    const Item* item = FindItem(id);
    if (item && item->slider) {
        DrawSlider(buffer.Get(), rect, control);
    } else if (item) {
        DrawToggle(buffer.Get(), rect, control, draw.uItemState);
    } else {
        DrawButton(buffer.Get(), rect, control, draw.uItemState);
    }
    return CDRF_SKIPDEFAULT;
}

void SettingsWindow::DrawToggle(HDC dc, const RECT& rect, HWND control, UINT state) {
    Fill(dc, rect, colors_.card);
    const bool on = Button_GetCheck(control) == BST_CHECKED;
    const bool enabled = IsWindowEnabled(control) != FALSE;
    const bool hot = (state & CDIS_HOT) != 0;
    const bool pressed = (state & CDIS_SELECTED) != 0;
    const auto w = static_cast<float>(Scale(40));
    const auto h = static_cast<float>(Scale(20));
    const float x = static_cast<float>(rect.right - Scale(4)) - w;
    const float y = (static_cast<float>(rect.bottom) - h) / 2;
    {
        const Canvas g = CanvasOf(dc);
        COLORREF knob = 0;
        if (on) {
            const COLORREF fill = enabled ? (hot ? Mix(colors_.accent, colors_.card, 0.1f) : colors_.accent)
                                          : colors_.disabled;
            FillRound(g, fill, x, y, w, h, h / 2);
            knob = enabled ? colors_.onAccent : colors_.card;
        } else {
            const COLORREF line = enabled ? colors_.stroke : colors_.disabled;
            if (hot && enabled) FillRound(g, Mix(colors_.card, colors_.text, 0.06f), x, y, w, h, h / 2);
            StrokeRound(g, line, static_cast<float>(std::max(Scale(1), 1)), x, y, w, h, h / 2);
            knob = line;
        }
        const auto d = static_cast<float>(Scale(pressed ? 15.0f : hot ? 14.0f : 12.0f));
        const float cx = on ? x + w - h / 2 : x + h / 2;
        FillCircle(g, knob, cx, y + h / 2, d);
        if (ShowsFocus(control)) {
            const auto inset = static_cast<float>(Scale(3));
            StrokeRound(g, colors_.text, static_cast<float>(Scale(2)), x - inset, y - inset, w + 2 * inset,
                        h + 2 * inset, h / 2 + inset);
        }
    }
    const RECT label{0, 0, static_cast<LONG>(x) - Scale(12), rect.bottom};
    DrawTextIn(dc, bodyFont_, enabled ? colors_.text : colors_.disabled, on ? L"On" : L"Off", label,
               DT_SINGLELINE | DT_VCENTER | DT_RIGHT);
}

void SettingsWindow::DrawButton(HDC dc, const RECT& rect, HWND control, UINT state) {
    Fill(dc, rect, colors_.background);
    const bool hot = (state & CDIS_HOT) != 0;
    const bool pressed = (state & CDIS_SELECTED) != 0;
    const auto w = static_cast<float>(rect.right);
    const auto h = static_cast<float>(rect.bottom);
    const auto radius = static_cast<float>(Scale(4));
    {
        const Canvas g = CanvasOf(dc);
        FillRound(g, pressed ? colors_.buttonPressed : hot ? colors_.buttonHover : colors_.button, 0, 0, w, h,
                  radius);
        if (ShowsFocus(control)) {
            StrokeRound(g, colors_.text, static_cast<float>(Scale(2)), 0, 0, w, h, radius);
        } else {
            StrokeRound(g, colors_.buttonBorder, 1.0f, 0, 0, w, h, radius);
        }
    }
    wchar_t text[64] = {};
    GetWindowTextW(control, text, static_cast<int>(std::size(text)));
    DrawTextIn(dc, bodyFont_, pressed ? colors_.secondary : colors_.text, text, rect,
               DT_SINGLELINE | DT_VCENTER | DT_CENTER);
}

void SettingsWindow::DrawSlider(HDC dc, const RECT& rect, HWND control) {
    Fill(dc, rect, colors_.card);
    const bool enabled = IsWindowEnabled(control) != FALSE;
    const bool pressed = GetCapture() == control;
    const auto low = static_cast<int>(SendMessageW(control, TBM_GETRANGEMIN, 0, 0));
    const auto high = static_cast<int>(SendMessageW(control, TBM_GETRANGEMAX, 0, 0));
    const auto position = static_cast<int>(SendMessageW(control, TBM_GETPOS, 0, 0));
    const auto thumb = static_cast<float>(Scale(kThumb));
    const float left = thumb / 2 + 1;
    const float right = static_cast<float>(rect.right) - thumb / 2 - 1;
    const float cy = static_cast<float>(rect.bottom) / 2;
    const float t = high > low ? static_cast<float>(position - low) / static_cast<float>(high - low) : 0.0f;
    const float cx = left + t * (right - left);
    const auto rail = static_cast<float>(Scale(4));
    const COLORREF accent = enabled ? colors_.accent : colors_.disabled;

    const Canvas g = CanvasOf(dc);
    FillRound(g, enabled ? colors_.rail : Mix(colors_.card, colors_.disabled, 0.5f), left, cy - rail / 2,
              right - left, rail, rail / 2);
    FillRound(g, accent, left, cy - rail / 2, cx - left, rail, rail / 2);
    FillCircle(g, colors_.thumbBorder, cx, cy, thumb);
    FillCircle(g, colors_.thumb, cx, cy, thumb - 2);
    FillCircle(g, accent, cx, cy, static_cast<float>(Scale(pressed ? 10.0f : 12.0f)));
    if (ShowsFocus(control)) {
        StrokeRound(g, colors_.text, static_cast<float>(Scale(2)), 0, 0, static_cast<float>(rect.right),
                    static_cast<float>(rect.bottom), static_cast<float>(Scale(4)));
    }
}

void SettingsWindow::OnCommand(int id, int code) {
    if (id == IDCANCEL) { // Esc
        Close();
        return;
    }
    if (code != BN_CLICKED) return;
    switch (id) {
    case kReset: {
        settings_ = Settings{};
        SyncControls();
        UpdateEnabled();
        InvalidateRect(hwnd_, nullptr, FALSE);
        owner_.SettingsEdited(settings_);
        return;
    }
    case kOpenFile:
        owner_.OpenSettingsFile();
        return;
    case kStartup: {
        HWND control = FindItem(kStartup)->control;
        const bool wanted = Button_GetCheck(control) == BST_CHECKED;
        if (!owner_.SetStartsWithWindows(wanted)) {
            Button_SetCheck(control, wanted ? BST_UNCHECKED : BST_CHECKED);
            MessageBoxW(hwnd_, L"Lumen Glass could not change whether it starts with Windows.", kTitle,
                        MB_OK | MB_ICONWARNING);
        }
        return;
    }
    }
    bool* value = ToggleValue(id);
    Item* item = FindItem(id);
    if (!value || !item || !item->control) return;
    *value = Button_GetCheck(item->control) == BST_CHECKED;
    if (id == kGlass) {
        UpdateEnabled();
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
    owner_.SettingsEdited(settings_);
}

void SettingsWindow::OnSlider(HWND control) {
    const int id = GetDlgCtrlID(control);
    float* value = SliderValue(id);
    const Item* item = FindItem(id);
    if (!value || !item) return;
    const auto position = static_cast<int>(SendMessageW(control, TBM_GETPOS, 0, 0));
    InvalidateRect(control, nullptr, FALSE);
    if (std::lround(*value) == position) return;
    *value = static_cast<float>(position);
    const RECT rect = Shifted(item->valueRect, -scrollY_);
    InvalidateRect(hwnd_, &rect, FALSE);
    owner_.SettingsEdited(settings_);
}

LRESULT CALLBACK SettingsWindow::WindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_NCCREATE) {
        auto* self = static_cast<SettingsWindow*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<SettingsWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!self) return DefWindowProcW(hwnd, message, wParam, lParam);
    return self->HandleMessage(message, wParam, lParam);
}

LRESULT SettingsWindow::HandleMessage(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_PAINT: {
        PAINTSTRUCT paint;
        if (HDC dc = BeginPaint(hwnd_, &paint)) {
            Paint(dc);
            EndPaint(hwnd_, &paint);
        }
        return 0;
    }
    case WM_PRINTCLIENT:
        Paint(reinterpret_cast<HDC>(wParam));
        return 0;
    case WM_ERASEBKGND:
        return 1; // WM_PAINT covers everything
    case WM_NOTIFY: {
        auto* header = reinterpret_cast<NMHDR*>(lParam);
        if (header->code == NM_CUSTOMDRAW) return CustomDraw(*reinterpret_cast<NMCUSTOMDRAW*>(lParam));
        break;
    }
    case WM_CTLCOLORBTN:
    case WM_CTLCOLORSTATIC:
        SetDCBrushColor(reinterpret_cast<HDC>(wParam), colors_.card);
        return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
    case WM_COMMAND:
        OnCommand(LOWORD(wParam), HIWORD(wParam));
        return 0;
    case WM_HSCROLL:
        if (lParam) OnSlider(reinterpret_cast<HWND>(lParam));
        return 0;
    case WM_VSCROLL: {
        SCROLLINFO scroll{sizeof(scroll), SIF_ALL};
        GetScrollInfo(hwnd_, SB_VERT, &scroll);
        int y = scrollY_;
        switch (LOWORD(wParam)) {
        case SB_LINEUP:
            y -= Scale(40);
            break;
        case SB_LINEDOWN:
            y += Scale(40);
            break;
        case SB_PAGEUP:
            y -= static_cast<int>(scroll.nPage);
            break;
        case SB_PAGEDOWN:
            y += static_cast<int>(scroll.nPage);
            break;
        case SB_THUMBTRACK:
        case SB_THUMBPOSITION:
            y = scroll.nTrackPos;
            break;
        case SB_TOP:
            y = 0;
            break;
        case SB_BOTTOM:
            y = contentHeight_;
            break;
        }
        ScrollTo(y);
        return 0;
    }
    case WM_MOUSEWHEEL:
        ScrollTo(scrollY_ - GET_WHEEL_DELTA_WPARAM(wParam) * Scale(48) / WHEEL_DELTA);
        return 0;
    case WM_SIZE:
        Layout();
        InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    case WM_GETMINMAXINFO: {
        if (!contentHeight_) break;
        auto* info = reinterpret_cast<MINMAXINFO*>(lParam);
        const DWORD style = static_cast<DWORD>(GetWindowLongPtrW(hwnd_, GWL_STYLE));
        const DWORD exStyle = static_cast<DWORD>(GetWindowLongPtrW(hwnd_, GWL_EXSTYLE));
        RECT frame{0, 0, Scale(kClientWidth), contentHeight_};
        AdjustWindowRectExForDpi(&frame, style, FALSE, exStyle, dpi_);
        info->ptMinTrackSize.x = info->ptMaxTrackSize.x = frame.right - frame.left;
        info->ptMaxTrackSize.y = std::max<LONG>(frame.bottom - frame.top, Scale(240));
        info->ptMinTrackSize.y = std::min<LONG>(Scale(240), info->ptMaxTrackSize.y);
        return 0;
    }
    case WM_DPICHANGED: {
        dpi_ = HIWORD(wParam);
        CreateResources();
        const auto* suggested = reinterpret_cast<const RECT*>(lParam);
        SetWindowPos(hwnd_, nullptr, suggested->left, suggested->top, suggested->right - suggested->left,
                     suggested->bottom - suggested->top, SWP_NOZORDER | SWP_NOACTIVATE);
        Layout();
        RedrawWindow(hwnd_, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
        return 0;
    }
    case WM_SETTINGCHANGE:
        if (!lParam || std::wcscmp(reinterpret_cast<const wchar_t*>(lParam), L"ImmersiveColorSet") != 0) break;
        [[fallthrough]];
    case WM_DWMCOLORIZATIONCOLORCHANGED:
    case WM_SYSCOLORCHANGE:
        // Light or dark mode, or the accent color, changed.
        LoadTheme();
        ApplyFrameTheme();
        RedrawWindow(hwnd_, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(wParam) == WA_INACTIVE) {
            HWND focus = GetFocus();
            if (focus && IsChild(hwnd_, focus)) lastFocus_ = focus;
        } else {
            HWND focus = lastFocus_ && IsWindow(lastFocus_) && IsWindowEnabled(lastFocus_) ? lastFocus_
                                                                                          : items_.front().control;
            if (focus) SetFocus(focus);
        }
        return 0;
    case WM_NCDESTROY: {
        // Give back everything the window used: the controller is small again.
        FreeFonts();
        for (HICON* icon : {&bigIcon_, &smallIcon_, &headerIconImage_}) {
            if (*icon) DestroyIcon(*icon);
            *icon = nullptr;
        }
        for (Item& item : items_) item.control = nullptr;
        resetButton_ = openButton_ = lastFocus_ = nullptr;
        contentHeight_ = scrollY_ = 0;
        SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
        const LRESULT result = DefWindowProcW(hwnd_, message, wParam, lParam);
        hwnd_ = nullptr;
        return result;
    }
    }
    return DefWindowProcW(hwnd_, message, wParam, lParam);
}

// Every control: keeps the focused one in view. Sliders also: a click moves
// the thumb to where it is (as in Windows 11) and dragging follows the mouse,
// and the mouse wheel scrolls the window instead of changing the value.
LRESULT CALLBACK SettingsWindow::SliderProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR id,
                                            DWORD_PTR data) {
    auto* self = reinterpret_cast<SettingsWindow*>(data);
    switch (message) {
    case WM_NCDESTROY:
        RemoveWindowSubclass(hwnd, &SettingsWindow::SliderProc, id);
        break;
    case WM_SETFOCUS: {
        self->lastFocus_ = hwnd;
        RECT rect{};
        GetWindowRect(hwnd, &rect);
        MapWindowPoints(nullptr, self->hwnd_, reinterpret_cast<POINT*>(&rect), 2);
        RECT client{};
        GetClientRect(self->hwnd_, &client);
        if (rect.top < self->Scale(12)) {
            self->ScrollTo(self->scrollY_ + rect.top - self->Scale(12));
        } else if (rect.bottom > client.bottom - self->Scale(12)) {
            self->ScrollTo(self->scrollY_ + rect.bottom - client.bottom + self->Scale(12));
        }
        break;
    }
    }
    const Item* item = self->FindItem(GetDlgCtrlID(hwnd));
    if (!item || !item->slider) return DefSubclassProc(hwnd, message, wParam, lParam);

    const auto drag = [&](int x) {
        RECT rect{};
        GetClientRect(hwnd, &rect);
        const float thumb = static_cast<float>(self->Scale(kThumb));
        const float left = thumb / 2 + 1;
        const float span = std::max(static_cast<float>(rect.right) - thumb - 2, 1.0f);
        const float t = std::clamp((static_cast<float>(x) - left) / span, 0.0f, 1.0f);
        const auto low = static_cast<int>(SendMessageW(hwnd, TBM_GETRANGEMIN, 0, 0));
        const auto high = static_cast<int>(SendMessageW(hwnd, TBM_GETRANGEMAX, 0, 0));
        SendMessageW(hwnd, TBM_SETPOS, TRUE, low + std::lround(t * static_cast<float>(high - low)));
        self->OnSlider(hwnd);
    };
    switch (message) {
    case WM_MOUSEWHEEL:
        return SendMessageW(self->hwnd_, message, wParam, lParam);
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
        SetFocus(hwnd);
        SetCapture(hwnd);
        drag(GET_X_LPARAM(lParam));
        return 0;
    case WM_MOUSEMOVE:
        if (GetCapture() == hwnd) drag(GET_X_LPARAM(lParam));
        return 0;
    case WM_LBUTTONUP:
        if (GetCapture() == hwnd) ReleaseCapture();
        return 0;
    case WM_CAPTURECHANGED:
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    return DefSubclassProc(hwnd, message, wParam, lParam);
}

} // namespace lumen
