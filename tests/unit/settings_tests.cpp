// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#include "core/settings.h"
#include "test.h"

#include <cmath>
#include <cstdint>
#include <limits>
#include <random>
#include <vector>

using namespace lumen;

TEST(DefaultSettingsFileParsesToDefaults) {
    CHECK(SettingsFromIni(IniDocument::Parse(DefaultSettingsText())) == Settings{});
}

TEST(TheEmojiPanelIsOffUntilTurnedOn) {
    // Its process also runs the touch keyboard: never load there unasked.
    CHECK(!Settings{}.emojiPanel);
    CHECK(!SettingsFromIni(IniDocument::Parse(L"[Surfaces]\nTaskbar=1\n")).emojiPanel); // a file from 0.1.2
}

TEST(EmptyFileGivesDefaults) { CHECK(SettingsFromIni(IniDocument::Parse(L"")) == Settings{}); }

TEST(SettingsAreRead) {
    const Settings s = SettingsFromIni(IniDocument::Parse(L"[General]\nEnabled=off\n"
                                                          L"[Surfaces]\nTaskbar=no\nStart=0\n"
                                                          L"Flyouts=FALSE\nFileExplorer=0\nEmojiPanel=1\n"
                                                          L"[Glass]\nBlur=3.5\nTint=35\nRefraction=20\n"));
    CHECK(!s.enabled && !s.taskbar && !s.start && !s.flyouts && !s.fileExplorer && s.emojiPanel);
    CHECK(s.blur == 3.5f);
    CHECK(s.tint == 35.0f);
    CHECK(s.refraction == 20.0f);
}

TEST(InvalidValuesKeepDefaults) {
    const Settings s = SettingsFromIni(IniDocument::Parse(
        L"[Surfaces]\nTaskbar=maybe\n[Glass]\nBlur=lots\nRefraction=12px\n"));
    CHECK(s.taskbar == Settings{}.taskbar);
    CHECK(s.blur == Settings{}.blur);
    CHECK(s.refraction == Settings{}.refraction);
}

TEST(OutOfRangeValuesAreClamped) {
    const Settings s =
        SettingsFromIni(IniDocument::Parse(L"[Glass]\nBlur=-4\nTint=150\nRefraction=1e9\n"));
    CHECK(s.blur == 0.0f);
    CHECK(s.refraction == 40.0f);
    CHECK(s.tint == 100.0f);
}

TEST(NonFiniteValuesBecomeDefaults) {
    Settings s;
    s.blur = std::numeric_limits<float>::quiet_NaN();
    s.refraction = std::numeric_limits<float>::infinity();
    s.tint = -std::numeric_limits<float>::infinity();
    const Settings out = Sanitize(s);
    CHECK(out.blur == Settings{}.blur);
    CHECK(out.refraction == Settings{}.refraction);
    CHECK(out.tint == Settings{}.tint);
    CHECK(SettingsFromIni(IniDocument::Parse(L"[Glass]\nBlur=nan\n")).blur == Settings{}.blur);
}

TEST(ParseBoolAcceptsCommonSpellings) {
    for (const wchar_t* yes : {L"1", L"true", L"TRUE", L"Yes", L"on"}) CHECK(ParseBool(yes, false));
    for (const wchar_t* no : {L"0", L"false", L"No", L"OFF"}) CHECK(!ParseBool(no, true));
    CHECK(ParseBool(L"", true));
    CHECK(!ParseBool(L"2", false));
}

TEST(ParseFloatRequiresWholeText) {
    CHECK(ParseFloat(L"12.5", 0) == 12.5f);
    CHECK(ParseFloat(L"12.5x", 1) == 1.0f);
    CHECK(ParseFloat(L"", 1) == 1.0f);
    CHECK(ParseFloat(std::wstring(100, L'1'), 1) == 1.0f); // absurdly long input is rejected
}

// Feeds random bytes through the whole settings pipeline. Whatever the file
// holds, the result must be a usable configuration. The seed is fixed so a
// failure always reproduces.
TEST(RandomFilesAlwaysGiveUsableSettings) {
    std::mt19937 rng(20261205);
    const std::string alphabet = "[]=;#\r\n \t01.eE+-GlassBlurTintRefractionSurfacesTaskbar\xC3\xA9\xFF";
    for (int round = 0; round < 2000; ++round) {
        std::vector<uint8_t> bytes(rng() % 512);
        const bool structured = round % 2 == 0; // half random bytes, half INI-like noise
        for (auto& b : bytes) {
            b = structured ? static_cast<uint8_t>(alphabet[rng() % alphabet.size()])
                           : static_cast<uint8_t>(rng());
        }
        if (round % 7 == 0 && bytes.size() >= 2) { bytes[0] = 0xFF; bytes[1] = 0xFE; } // UTF-16 BOM
        const Settings s = SettingsFromIni(IniDocument::Parse(DecodeTextFile(bytes)));
        CHECK(std::isfinite(s.blur) && s.blur >= 0.0f && s.blur <= 30.0f);
        CHECK(std::isfinite(s.refraction) && s.refraction >= 0.0f && s.refraction <= 40.0f);
        CHECK(std::isfinite(s.tint) && s.tint >= 0.0f && s.tint <= 100.0f);
    }
}

TEST(SettingNumbersAreWrittenShort) {
    CHECK(FormatSettingNumber(8.0f) == L"8");
    CHECK(FormatSettingNumber(3.5f) == L"3.5");
    CHECK(FormatSettingNumber(0.25f) == L"0.25");
    CHECK(FormatSettingNumber(0.0f) == L"0");
    CHECK(FormatSettingNumber(-0.0f) == L"0");
    CHECK(FormatSettingNumber(100.0f) == L"100");
    CHECK(FormatSettingNumber(std::numeric_limits<float>::quiet_NaN()) == L"0");
}

TEST(WrittenSettingsReadBack) {
    Settings s;
    s.enabled = false;
    s.start = false;
    s.fileExplorer = false;
    s.blur = 12.5f;
    s.tint = 0.0f;
    s.refraction = 7.0f;
    for (const wchar_t* text : {L"", L"[Glass]\nBlur=1\n", L"junk\n[Other]\nKey=1\n"}) {
        CHECK(SettingsFromIni(IniDocument::Parse(SettingsToIniText(text, s))) == s);
    }
    CHECK(SettingsFromIni(IniDocument::Parse(SettingsToIniText(L"", Settings{}))) == Settings{});
}

TEST(WritingSettingsKeepsTheUsersFile) {
    const std::wstring text = L"; my notes\r\n[Glass]\r\n; softer\r\nBlur = 4\r\nCustom=keep\r\n";
    Settings s;
    s.blur = 6.0f;
    const std::wstring out = SettingsToIniText(text, s);
    CHECK(out.find(L"; my notes\r\n[Glass]\r\n; softer\r\nBlur = 6\r\nCustom=keep\r\n") == 0);
    CHECK(out.find(L"\r\n[Surfaces]\r\n") != std::wstring::npos);
}

TEST(WritingTheDefaultsChangesNothingInTheDefaultFile) {
    CHECK(SettingsToIniText(DefaultSettingsText(), Settings{}) == DefaultSettingsText());
    CHECK(SettingsToIniText(L"", Settings{}) == DefaultSettingsText());
}

TEST(SettingsOfOlderVersionsAreHarmless) {
    // 0.1.0's edge light and its unused app windows switch: ignored, and kept
    // in the file like any other key we do not know.
    const std::wstring text = L"[Surfaces]\r\nWindows=0\r\n[Glass]\r\nHighlight=60\r\n";
    CHECK(SettingsFromIni(IniDocument::Parse(text)) == Settings{});
    const std::wstring out = SettingsToIniText(text, Settings{});
    CHECK(out.find(L"Windows=0") != std::wstring::npos && out.find(L"Highlight=60") != std::wstring::npos);
}
