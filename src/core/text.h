// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// Text decoding and INI parsing. Pure code: unit tested in tests/unit.

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace lumen {

// Decodes UTF-8 into UTF-16. Invalid or truncated sequences, overlong forms and
// encoded surrogates become U+FFFD instead of failing.
std::wstring Utf8ToWide(std::string_view utf8);

// Encodes UTF-16 into UTF-8. Unpaired surrogates become U+FFFD.
std::string WideToUtf8(std::wstring_view wide);

// Decodes a text file's bytes: UTF-16LE with a byte order mark, UTF-8 with or
// without a byte order mark. The byte order mark is not part of the result.
std::wstring DecodeTextFile(const std::vector<uint8_t>& bytes);

// Case-insensitive comparison of ASCII letters; other characters compare exactly.
bool EqualsIgnoreCase(std::wstring_view a, std::wstring_view b);

// A parsed INI file. Lines are `[Section]`, `Key = Value`, or comments starting
// with ';' or '#'. Section and key names are case-insensitive; when a key is
// repeated, the last value wins. Values are kept verbatim apart from trimming,
// so they may contain ';', '#' and '='.
class IniDocument {
  public:
    struct Entry {
        std::wstring section;
        std::wstring key;
        std::wstring value;
    };

    static IniDocument Parse(std::wstring_view text);

    std::optional<std::wstring> Get(std::wstring_view section, std::wstring_view key) const;
    const std::vector<Entry>& Entries() const { return entries_; }

  private:
    std::vector<Entry> entries_;
};

// Sets `key` in `section` of an INI text to `value` and keeps everything else:
// comments, other keys, their order and the line endings. Every line that sets
// the key in that section changes. A missing key goes at the end of the
// section, and a missing section at the end of the text.
std::wstring SetIniValue(std::wstring_view text, std::wstring_view section, std::wstring_view key,
                         std::wstring_view value);

} // namespace lumen
