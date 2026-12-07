// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#include "core/text.h"

namespace lumen {

namespace {

constexpr char32_t kReplacement = 0xFFFD;

void AppendCodePoint(std::wstring& out, char32_t cp) {
    if (cp >= 0x10000) {
        cp -= 0x10000;
        out.push_back(static_cast<wchar_t>(0xD800 + (cp >> 10)));
        out.push_back(static_cast<wchar_t>(0xDC00 + (cp & 0x3FF)));
    } else {
        out.push_back(static_cast<wchar_t>(cp));
    }
}

void AppendUtf8(std::string& out, char32_t cp) {
    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

constexpr bool IsSpace(wchar_t c) { return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n'; }

std::wstring_view Trim(std::wstring_view s) {
    while (!s.empty() && IsSpace(s.front())) s.remove_prefix(1);
    while (!s.empty() && IsSpace(s.back())) s.remove_suffix(1);
    return s;
}

constexpr wchar_t ToLowerAscii(wchar_t c) { return (c >= L'A' && c <= L'Z') ? c + (L'a' - L'A') : c; }

} // namespace

std::wstring Utf8ToWide(std::string_view utf8) {
    std::wstring out;
    out.reserve(utf8.size());
    size_t i = 0;
    const size_t n = utf8.size();
    while (i < n) {
        const auto b0 = static_cast<unsigned char>(utf8[i]);
        if (b0 < 0x80) {
            out.push_back(static_cast<wchar_t>(b0));
            ++i;
            continue;
        }
        int length;
        char32_t cp;
        char32_t minimum;
        if ((b0 & 0xE0) == 0xC0) {
            length = 2;
            cp = b0 & 0x1F;
            minimum = 0x80;
        } else if ((b0 & 0xF0) == 0xE0) {
            length = 3;
            cp = b0 & 0x0F;
            minimum = 0x800;
        } else if ((b0 & 0xF8) == 0xF0) {
            length = 4;
            cp = b0 & 0x07;
            minimum = 0x10000;
        } else {
            out.push_back(static_cast<wchar_t>(kReplacement)); // stray continuation or invalid lead byte
            ++i;
            continue;
        }

        int consumed = 1;
        bool valid = true;
        for (; consumed < length; ++consumed) {
            if (i + consumed >= n) {
                valid = false;
                break;
            }
            const auto b = static_cast<unsigned char>(utf8[i + consumed]);
            if ((b & 0xC0) != 0x80) {
                valid = false;
                break;
            }
            cp = (cp << 6) | (b & 0x3F);
        }
        if (valid && (cp < minimum || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))) valid = false;

        if (valid) {
            AppendCodePoint(out, cp);
            i += length;
        } else {
            out.push_back(static_cast<wchar_t>(kReplacement));
            i += consumed; // resynchronize at the first byte that broke the sequence
        }
    }
    return out;
}

std::string WideToUtf8(std::wstring_view wide) {
    std::string out;
    out.reserve(wide.size());
    for (size_t i = 0; i < wide.size(); ++i) {
        const char32_t c = static_cast<char16_t>(wide[i]);
        if (c >= 0xD800 && c <= 0xDBFF) {
            if (i + 1 < wide.size()) {
                const char32_t low = static_cast<char16_t>(wide[i + 1]);
                if (low >= 0xDC00 && low <= 0xDFFF) {
                    AppendUtf8(out, 0x10000 + ((c - 0xD800) << 10) + (low - 0xDC00));
                    ++i;
                    continue;
                }
            }
            AppendUtf8(out, kReplacement);
        } else if (c >= 0xDC00 && c <= 0xDFFF) {
            AppendUtf8(out, kReplacement);
        } else {
            AppendUtf8(out, c);
        }
    }
    return out;
}

std::wstring DecodeTextFile(const std::vector<uint8_t>& bytes) {
    if (bytes.size() >= 2 && bytes[0] == 0xFF && bytes[1] == 0xFE) {
        std::wstring out;
        out.reserve((bytes.size() - 2) / 2);
        for (size_t i = 2; i + 1 < bytes.size(); i += 2) {
            out.push_back(static_cast<wchar_t>(bytes[i] | (bytes[i + 1] << 8)));
        }
        return out;
    }
    size_t start = 0;
    if (bytes.size() >= 3 && bytes[0] == 0xEF && bytes[1] == 0xBB && bytes[2] == 0xBF) start = 3;
    return Utf8ToWide(std::string_view(reinterpret_cast<const char*>(bytes.data()) + start,
                                       bytes.size() - start));
}

bool EqualsIgnoreCase(std::wstring_view a, std::wstring_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (ToLowerAscii(a[i]) != ToLowerAscii(b[i])) return false;
    }
    return true;
}

IniDocument IniDocument::Parse(std::wstring_view text) {
    IniDocument doc;
    if (!text.empty() && text.front() == 0xFEFF) text.remove_prefix(1);

    std::wstring section;
    while (!text.empty()) {
        const size_t end = text.find(L'\n');
        std::wstring_view line = Trim(text.substr(0, end));
        text = end == std::wstring_view::npos ? std::wstring_view{} : text.substr(end + 1);

        if (line.empty() || line.front() == L';' || line.front() == L'#') continue;
        if (line.front() == L'[') {
            const size_t close = line.find(L']');
            if (close != std::wstring_view::npos) section = Trim(line.substr(1, close - 1));
            continue;
        }
        const size_t equals = line.find(L'=');
        if (equals == std::wstring_view::npos) continue;
        const std::wstring_view key = Trim(line.substr(0, equals));
        if (key.empty()) continue;
        doc.entries_.push_back(
            Entry{section, std::wstring(key), std::wstring(Trim(line.substr(equals + 1)))});
    }
    return doc;
}

std::optional<std::wstring> IniDocument::Get(std::wstring_view section, std::wstring_view key) const {
    for (auto it = entries_.rbegin(); it != entries_.rend(); ++it) {
        if (EqualsIgnoreCase(it->section, section) && EqualsIgnoreCase(it->key, key)) return it->value;
    }
    return std::nullopt;
}

std::wstring SetIniValue(std::wstring_view text, std::wstring_view section, std::wstring_view key,
                         std::wstring_view value) {
    const std::wstring_view newline = text.find(L"\r\n") != std::wstring_view::npos ? L"\r\n" : L"\n";
    std::wstring out;
    out.reserve(text.size() + key.size() + value.size() + section.size() + 8);
    if (!text.empty() && text.front() == 0xFEFF) {
        out.push_back(text.front());
        text.remove_prefix(1);
    }

    // The text, line by line, each with its ending ("" on a last line without one).
    struct Line {
        std::wstring_view body;
        std::wstring_view ending;
    };
    std::vector<Line> lines;
    while (!text.empty()) {
        const size_t end = text.find(L'\n');
        Line line{text.substr(0, end), {}};
        if (end != std::wstring_view::npos) {
            if (!line.body.empty() && line.body.back() == L'\r') line.body.remove_suffix(1);
            line.ending = text.substr(line.body.size(), end + 1 - line.body.size());
            text.remove_prefix(end + 1);
        } else {
            text = {};
        }
        lines.push_back(line);
    }

    // Lines before the first header belong to the unnamed section.
    bool inSection = section.empty();
    bool sectionSeen = inSection;
    bool replaced = false;
    size_t insertAfter = static_cast<size_t>(-1); // the last non-blank line of a matching section
    std::vector<std::wstring> bodies(lines.size());
    for (size_t i = 0; i < lines.size(); ++i) {
        const std::wstring_view raw = lines[i].body;
        bodies[i] = std::wstring(raw);
        const std::wstring_view line = Trim(raw);
        if (line.empty()) continue;
        if (line.front() == L'[') {
            const size_t close = line.find(L']');
            if (close != std::wstring_view::npos) {
                inSection = EqualsIgnoreCase(Trim(line.substr(1, close - 1)), section);
                sectionSeen = sectionSeen || inSection;
                if (inSection) insertAfter = i;
                continue;
            }
        }
        if (!inSection) continue;
        insertAfter = i;
        if (line.front() == L';' || line.front() == L'#') continue;
        const size_t equals = raw.find(L'=');
        if (equals == std::wstring_view::npos || !EqualsIgnoreCase(Trim(raw.substr(0, equals)), key)) continue;
        size_t start = equals + 1;
        while (start < raw.size() && (raw[start] == L' ' || raw[start] == L'\t')) ++start;
        bodies[i] = std::wstring(raw.substr(0, start)) + std::wstring(value);
        replaced = true;
    }

    const std::wstring entry = std::wstring(key) + L"=" + std::wstring(value);
    if (!replaced && section.empty() && insertAfter == static_cast<size_t>(-1)) {
        out += entry; // an empty unnamed section: the key goes first
        out += newline;
    }
    for (size_t i = 0; i < lines.size(); ++i) {
        out += bodies[i];
        out += lines[i].ending;
        if (!replaced && i == insertAfter) {
            if (lines[i].ending.empty()) out += newline;
            out += entry;
            out += newline;
        }
    }
    if (!replaced && !sectionSeen) {
        if (!out.empty() && out.back() != L'\n') out += newline;
        if (!lines.empty()) out += newline;
        out += L"[";
        out += section;
        out += L"]";
        out += newline;
        out += entry;
        out += newline;
    }
    return out;
}

} // namespace lumen
