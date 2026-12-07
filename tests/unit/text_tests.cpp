// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#include "core/text.h"
#include "test.h"

#include <string>
#include <vector>

using namespace lumen;

TEST(Utf8DecodesAscii) { CHECK(Utf8ToWide("Taskbar=1") == L"Taskbar=1"); }

TEST(Utf8DecodesMultibyte) {
    CHECK(Utf8ToWide("caf\xC3\xA9") == L"caf\u00E9");             // 2 bytes
    CHECK(Utf8ToWide("\xE2\x82\xAC") == L"\u20AC");                  // 3 bytes
    CHECK(Utf8ToWide("\xF0\x9F\x98\x80") == std::wstring{0xD83D, 0xDE00}); // 4 bytes -> surrogate pair
}

TEST(Utf8ReplacesInvalidSequences) {
    CHECK(Utf8ToWide("\x80") == L"\uFFFD");              // stray continuation byte
    CHECK(Utf8ToWide("\xC3") == L"\uFFFD");              // truncated at end
    CHECK(Utf8ToWide("\xC3" "A") == L"\uFFFDA");         // broken sequence resyncs
    CHECK(Utf8ToWide("\xC0\xAF") == L"\uFFFD");          // overlong '/'
    CHECK(Utf8ToWide("\xED\xA0\x80") == L"\uFFFD");      // encoded surrogate
    CHECK(Utf8ToWide("\xF4\x90\x80\x80") == L"\uFFFD");  // above U+10FFFF
    CHECK(Utf8ToWide("\xFF" "ok") == L"\uFFFDok");       // invalid lead byte
}

TEST(Utf8RoundTrips) {
    const std::wstring text = L"C:\\Users\\J\u00F6rg\\\u20AC \U0001F600";
    CHECK(Utf8ToWide(WideToUtf8(text)) == text);
}

TEST(WideToUtf8ReplacesUnpairedSurrogates) {
    CHECK(WideToUtf8(std::wstring{0xD800}) == "\xEF\xBF\xBD");
    CHECK(WideToUtf8(std::wstring{0xDC00, L'a'}) == "\xEF\xBF\xBD" "a");
}

TEST(DecodeTextFileHandlesEncodings) {
    const std::vector<uint8_t> utf8Bom{0xEF, 0xBB, 0xBF, 'a', '=', '1'};
    CHECK(DecodeTextFile(utf8Bom) == L"a=1");
    const std::vector<uint8_t> utf16{0xFF, 0xFE, 'a', 0, '=', 0, '1', 0};
    CHECK(DecodeTextFile(utf16) == L"a=1");
    const std::vector<uint8_t> plain{'a', '=', '1'};
    CHECK(DecodeTextFile(plain) == L"a=1");
    CHECK(DecodeTextFile({}).empty());
    const std::vector<uint8_t> oddUtf16{0xFF, 0xFE, 'a', 0, 'b'}; // trailing half character is dropped
    CHECK(DecodeTextFile(oddUtf16) == L"a");
}

TEST(EqualsIgnoreCaseOnlyFoldsAscii) {
    CHECK(EqualsIgnoreCase(L"Taskbar", L"TASKBAR"));
    CHECK(!EqualsIgnoreCase(L"Taskbar", L"Taskbars"));
    CHECK(!EqualsIgnoreCase(L"\u00E9", L"\u00C9"));
}

TEST(IniParsesSectionsKeysAndComments) {
    const auto ini = IniDocument::Parse(L"; comment\r\n"
                                        L"# another\n"
                                        L"top=level\n"
                                        L"[ Glass ]\n"
                                        L"  Blur =  12  \r\n"
                                        L"junk line\n"
                                        L"=no key\n"
                                        L"[Surfaces]\n"
                                        L"Taskbar=0\n");
    CHECK(ini.Get(L"", L"top") == L"level");
    CHECK(ini.Get(L"glass", L"BLUR") == L"12");
    CHECK(ini.Get(L"Surfaces", L"Taskbar") == L"0");
    CHECK(!ini.Get(L"Glass", L"Taskbar").has_value());
    CHECK(ini.Entries().size() == 3);
}

TEST(IniLastDuplicateWins) {
    const auto ini = IniDocument::Parse(L"[A]\nk=1\n[B]\nk=2\n[a]\nK=3\n");
    CHECK(ini.Get(L"A", L"k") == L"3");
    CHECK(ini.Get(L"B", L"k") == L"2");
}

TEST(IniKeepsSpecialCharactersInValues) {
    const auto ini = IniDocument::Parse(L"[P]\nPath=C:\\a;b#c=d\n");
    CHECK(ini.Get(L"P", L"Path") == L"C:\\a;b#c=d");
}

TEST(IniHandlesByteOrderMarkAndEmptyInput) {
    CHECK(IniDocument::Parse(L"\uFEFF[S]\nk=v").Get(L"S", L"k") == L"v");
    CHECK(IniDocument::Parse(L"").Entries().empty());
    CHECK(IniDocument::Parse(L"[unterminated\nk=v").Get(L"", L"k") == L"v");
}

TEST(SetIniValueChangesTheValueAndKeepsTheLine) {
    const std::wstring text = L"; note\r\n[Glass]\r\nBlur = 8\r\nTint=20\r\n";
    CHECK(SetIniValue(text, L"glass", L"BLUR", L"5") == L"; note\r\n[Glass]\r\nBlur = 5\r\nTint=20\r\n");
}

TEST(SetIniValueChangesOnlyItsSection) {
    const std::wstring text = L"[A]\nKey=1\n[B]\nKey=2\n";
    CHECK(SetIniValue(text, L"B", L"Key", L"9") == L"[A]\nKey=1\n[B]\nKey=9\n");
}

TEST(SetIniValueChangesEveryRepeat) {
    const std::wstring text = L"[A]\nKey=1\n[B]\n[a]\nkey=2\n";
    CHECK(SetIniValue(text, L"A", L"Key", L"3") == L"[A]\nKey=3\n[B]\n[a]\nkey=3\n");
}

TEST(SetIniValueLeavesCommentsAlone) {
    const std::wstring text = L"[A]\n; Key=old\n# Key=older\n";
    CHECK(SetIniValue(text, L"A", L"Key", L"1") == L"[A]\n; Key=old\n# Key=older\nKey=1\n");
}

TEST(SetIniValueAddsAMissingKeyAtTheEndOfItsSection) {
    const std::wstring text = L"[A]\nOne=1\n\n[B]\nTwo=2\n";
    CHECK(SetIniValue(text, L"A", L"Three", L"3") == L"[A]\nOne=1\nThree=3\n\n[B]\nTwo=2\n");
    CHECK(SetIniValue(L"[A]", L"A", L"Key", L"1") == L"[A]\nKey=1\n");
}

TEST(SetIniValueAddsAMissingSection) {
    CHECK(SetIniValue(L"[A]\r\nOne=1", L"B", L"Two", L"2") == L"[A]\r\nOne=1\r\n\r\n[B]\r\nTwo=2\r\n");
    CHECK(SetIniValue(L"", L"B", L"Two", L"2") == L"[B]\nTwo=2\n");
}

TEST(SetIniValueKeepsTheByteOrderMark) {
    const std::wstring text = L"\xFEFF[A]\nKey=1\n";
    CHECK(SetIniValue(text, L"A", L"Key", L"2") == L"\xFEFF[A]\nKey=2\n");
}

TEST(SetIniValueAgreesWithTheParser) {
    // Whatever the text, the parser then reads the new value.
    const wchar_t* texts[] = {L"", L"[A]", L"Key=0\n[A]\nKey=1", L"[a]\r\n  key =  5  \r\n[A]\r\n",
                              L"[A\nKey=1\n", L";[A]\nKey=1\n", L"\n\n[B]\nKey=1\n[A]\n\n\n"};
    for (const wchar_t* text : texts) {
        const IniDocument ini = IniDocument::Parse(SetIniValue(text, L"A", L"Key", L"new"));
        CHECK(ini.Get(L"A", L"Key") == std::optional<std::wstring>(L"new"));
    }
}