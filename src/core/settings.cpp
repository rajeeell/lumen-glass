// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#include "core/settings.h"

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <iterator>

namespace lumen {

namespace {

float ClampOr(float value, float lo, float hi, float fallback) {
    if (!std::isfinite(value)) return fallback;
    return std::clamp(value, lo, hi);
}

} // namespace

bool ParseBool(std::wstring_view text, bool fallback) {
    for (const wchar_t* yes : {L"1", L"true", L"yes", L"on"}) {
        if (EqualsIgnoreCase(text, yes)) return true;
    }
    for (const wchar_t* no : {L"0", L"false", L"no", L"off"}) {
        if (EqualsIgnoreCase(text, no)) return false;
    }
    return fallback;
}

float ParseFloat(std::wstring_view text, float fallback) {
    if (text.empty() || text.size() > 64) return fallback;
    const std::wstring copy(text);
    wchar_t* end = nullptr;
    const float value = std::wcstof(copy.c_str(), &end);
    if (end != copy.c_str() + copy.size()) return fallback;
    return value;
}

Settings Sanitize(Settings s) {
    const Settings defaults;
    s.blur = ClampOr(s.blur, 0.0f, 30.0f, defaults.blur);
    s.tint = ClampOr(s.tint, 0.0f, 100.0f, defaults.tint);
    s.refraction = ClampOr(s.refraction, 0.0f, 40.0f, defaults.refraction);
    return s;
}

Settings SettingsFromIni(const IniDocument& ini) {
    Settings s;
    const auto readBool = [&](const wchar_t* section, const wchar_t* key, bool& value) {
        if (auto text = ini.Get(section, key)) value = ParseBool(*text, value);
    };
    const auto readFloat = [&](const wchar_t* section, const wchar_t* key, float& value) {
        if (auto text = ini.Get(section, key)) value = ParseFloat(*text, value);
    };
    readBool(L"General", L"Enabled", s.enabled);
    readBool(L"Surfaces", L"Taskbar", s.taskbar);
    readBool(L"Surfaces", L"Start", s.start);
    readBool(L"Surfaces", L"Flyouts", s.flyouts);
    readBool(L"Surfaces", L"FileExplorer", s.fileExplorer);
    readBool(L"Surfaces", L"EmojiPanel", s.emojiPanel);
    readFloat(L"Glass", L"Blur", s.blur);
    readFloat(L"Glass", L"Tint", s.tint);
    readFloat(L"Glass", L"Refraction", s.refraction);
    return Sanitize(s);
}

std::wstring FormatSettingNumber(float value) {
    if (!std::isfinite(value)) return L"0";
    wchar_t text[64] = {};
    std::swprintf(text, std::size(text), L"%.3f", static_cast<double>(value));
    std::wstring result(text);
    while (result.back() == L'0') result.pop_back();
    if (result.back() == L'.') result.pop_back();
    if (result == L"-0") result = L"0";
    return result;
}

std::wstring SettingsToIniText(std::wstring_view text, const Settings& settings) {
    bool blank = true;
    for (const wchar_t c : text) blank = blank && (c == L' ' || c == L'\t' || c == L'\r' || c == L'\n' || c == 0xFEFF);
    std::wstring out = blank ? DefaultSettingsText() : std::wstring(text);
    const auto setBool = [&](const wchar_t* section, const wchar_t* key, bool value) {
        out = SetIniValue(out, section, key, value ? L"1" : L"0");
    };
    const auto setNumber = [&](const wchar_t* section, const wchar_t* key, float value) {
        out = SetIniValue(out, section, key, FormatSettingNumber(value));
    };
    setBool(L"General", L"Enabled", settings.enabled);
    setBool(L"Surfaces", L"Taskbar", settings.taskbar);
    setBool(L"Surfaces", L"Start", settings.start);
    setBool(L"Surfaces", L"Flyouts", settings.flyouts);
    setBool(L"Surfaces", L"FileExplorer", settings.fileExplorer);
    setBool(L"Surfaces", L"EmojiPanel", settings.emojiPanel);
    setNumber(L"Glass", L"Blur", settings.blur);
    setNumber(L"Glass", L"Tint", settings.tint);
    setNumber(L"Glass", L"Refraction", settings.refraction);
    return out;
}

std::wstring DefaultSettingsText() {
    return L"; Lumen Glass settings.\r\n"
           L"; Click the tray icon to change these in the settings window, or edit this\r\n"
           L"; file and choose \"Reload settings\" from the tray icon's menu.\r\n"
           L"; Documentation: https://github.com/rajeeell/lumen-glass/blob/main/docs/CONFIGURATION.md\r\n"
           L"\r\n"
           L"[General]\r\n"
           L"; Master switch: 0 turns every effect off.\r\n"
           L"Enabled=1\r\n"
           L"\r\n"
           L"[Surfaces]\r\n"
           L"; 1 gives the surface glass, 0 leaves it as Windows draws it.\r\n"
           L"Taskbar=1\r\n"
           L"Start=1\r\n"
           L"; Quick settings, notification center and context menus.\r\n"
           L"Flyouts=1\r\n"
           L"; The tabs and address bar of File Explorer.\r\n"
           L"FileExplorer=1\r\n"
           L"; The emoji panel and clipboard history. Off by default: Windows runs them in\r\n"
           L"; the same process as the touch keyboard, and this loads Lumen Glass into it.\r\n"
           L"EmojiPanel=0\r\n"
           L"\r\n"
           L"[Glass]\r\n"
           L"; Frosting of what is behind the glass (0 to 30).\r\n"
           L"Blur=8\r\n"
           L"; Darkens the glass (lightens it in the light theme) so icons stay readable (0 to 100).\r\n"
           L"Tint=20\r\n"
           L"; How far the glass edge bends what is behind it, in DIPs (0 to 40; 0 turns it off).\r\n"
           L"Refraction=24\r\n";
}

} // namespace lumen
