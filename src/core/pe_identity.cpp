// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// The PE format is documented by Microsoft ("PE Format", learn.microsoft.com).
// Offsets below are from it; the structures are read field by field, so no
// Windows header is needed and nothing is read out of bounds.

#include "core/pe_identity.h"

#include <algorithm>
#include <cstring>
#include <vector>

namespace lumen {

namespace {

constexpr uint16_t kDosMagic = 0x5A4D;      // "MZ"
constexpr uint32_t kPeSignature = 0x4550;   // "PE\0\0"
constexpr uint16_t kPe32Magic = 0x10B;
constexpr uint16_t kPe32PlusMagic = 0x20B;
constexpr uint32_t kDebugDirectory = 6;     // index among the data directories
constexpr uint32_t kDebugEntrySize = 28;    // IMAGE_DEBUG_DIRECTORY
constexpr uint32_t kCodeViewType = 2;       // IMAGE_DEBUG_TYPE_CODEVIEW
constexpr uint32_t kRsdsSignature = 0x53445352; // "RSDS"
constexpr uint32_t kSectionHeaderSize = 40;
constexpr uint32_t kMaxSections = 96;       // the loader's own limit
constexpr uint32_t kMaxDebugEntries = 32;
constexpr uint32_t kMaxCodeViewSize = 4096;

template <typename T>
bool ReadAt(std::span<const uint8_t> bytes, uint64_t offset, T& out) {
    if (offset > bytes.size() || sizeof(T) > bytes.size() - offset) return false;
    std::memcpy(&out, bytes.data() + offset, sizeof(T));
    return true;
}

struct Section {
    uint32_t virtualAddress = 0;
    uint32_t rawSize = 0;
    uint32_t rawOffset = 0;
};

class PeReader {
  public:
    PeReader(std::span<const uint8_t> bytes, PeLayout layout) : bytes_(bytes), layout_(layout) {}

    std::optional<PdbIdentity> Identity() {
        uint16_t dosMagic = 0;
        uint32_t peOffset = 0;
        uint32_t signature = 0;
        if (!ReadAt(bytes_, 0, dosMagic) || dosMagic != kDosMagic || !ReadAt(bytes_, 0x3C, peOffset) ||
            !ReadAt(bytes_, peOffset, signature) || signature != kPeSignature) {
            return std::nullopt;
        }
        const uint64_t fileHeader = uint64_t{peOffset} + 4;
        uint16_t sectionCount = 0;
        uint16_t optionalSize = 0;
        uint16_t magic = 0;
        if (!ReadAt(bytes_, fileHeader + 2, sectionCount) || !ReadAt(bytes_, fileHeader + 16, optionalSize)) {
            return std::nullopt;
        }
        const uint64_t optional = fileHeader + 20;
        if (!ReadAt(bytes_, optional, magic)) return std::nullopt;
        uint64_t directories = 0;
        uint32_t directoryCount = 0;
        if (magic == kPe32PlusMagic) {
            directories = optional + 112;
            if (!ReadAt(bytes_, optional + 108, directoryCount)) return std::nullopt;
        } else if (magic == kPe32Magic) {
            directories = optional + 96;
            if (!ReadAt(bytes_, optional + 92, directoryCount)) return std::nullopt;
        } else {
            return std::nullopt;
        }
        if (directoryCount <= kDebugDirectory) return std::nullopt;
        if (directories + uint64_t{directoryCount} * 8 > optional + optionalSize) return std::nullopt;

        if (sectionCount > kMaxSections) return std::nullopt;
        const uint64_t sectionTable = optional + optionalSize;
        for (uint32_t i = 0; i < sectionCount; ++i) {
            const uint64_t at = sectionTable + uint64_t{i} * kSectionHeaderSize;
            Section s;
            if (!ReadAt(bytes_, at + 12, s.virtualAddress) || !ReadAt(bytes_, at + 16, s.rawSize) ||
                !ReadAt(bytes_, at + 20, s.rawOffset)) {
                return std::nullopt;
            }
            sections_.push_back(s);
        }

        uint32_t debugRva = 0;
        uint32_t debugSize = 0;
        if (!ReadAt(bytes_, directories + kDebugDirectory * 8, debugRva) ||
            !ReadAt(bytes_, directories + kDebugDirectory * 8 + 4, debugSize) || debugRva == 0) {
            return std::nullopt;
        }
        const std::optional<uint64_t> debug = Locate(debugRva, debugSize);
        if (!debug) return std::nullopt;
        const uint32_t entries = debugSize / kDebugEntrySize;
        for (uint32_t i = 0; i < entries && i < kMaxDebugEntries; ++i) {
            const uint64_t entry = *debug + uint64_t{i} * kDebugEntrySize;
            uint32_t type = 0;
            uint32_t dataSize = 0;
            uint32_t dataRva = 0;
            uint32_t dataOffset = 0;
            if (!ReadAt(bytes_, entry + 12, type) || !ReadAt(bytes_, entry + 16, dataSize) ||
                !ReadAt(bytes_, entry + 20, dataRva) || !ReadAt(bytes_, entry + 24, dataOffset)) {
                return std::nullopt;
            }
            if (type != kCodeViewType || dataSize < 25 || dataSize > kMaxCodeViewSize) continue;
            // In the file the record is found by its file offset; in a loaded
            // image by its address (it may not be loaded at all).
            const uint64_t at = layout_ == PeLayout::File ? dataOffset : dataRva;
            if (at == 0 || at > bytes_.size() || dataSize > bytes_.size() - at) continue;
            if (auto identity = CodeView(bytes_.subspan(static_cast<size_t>(at), dataSize))) return identity;
        }
        return std::nullopt;
    }

  private:
    // Where `size` bytes at relative virtual address `rva` are in `bytes_`.
    std::optional<uint64_t> Locate(uint32_t rva, uint32_t size) const {
        if (layout_ == PeLayout::Image) {
            if (rva > bytes_.size() || size > bytes_.size() - rva) return std::nullopt;
            return rva;
        }
        for (const Section& s : sections_) {
            if (rva < s.virtualAddress) continue;
            const uint64_t into = uint64_t{rva} - s.virtualAddress;
            if (into + size > s.rawSize) continue;
            const uint64_t at = uint64_t{s.rawOffset} + into;
            if (at > bytes_.size() || size > bytes_.size() - at) return std::nullopt;
            return at;
        }
        return std::nullopt;
    }

    // "RSDS", the GUID, the age, then the PDB's path ending in a zero.
    static std::optional<PdbIdentity> CodeView(std::span<const uint8_t> record) {
        uint32_t signature = 0;
        if (!ReadAt(record, 0, signature) || signature != kRsdsSignature) return std::nullopt;
        PdbIdentity identity;
        std::memcpy(identity.guid.data(), record.data() + 4, 16);
        ReadAt(record, 20, identity.age);
        const auto path = record.subspan(24);
        const auto end = std::find(path.begin(), path.end(), uint8_t{0});
        if (end == path.end()) return std::nullopt;
        std::string name(path.begin(), end);
        if (const size_t slash = name.find_last_of("\\/"); slash != std::string::npos) name.erase(0, slash + 1);
        if (name.empty()) return std::nullopt;
        for (const char c : name) {
            if (static_cast<unsigned char>(c) < 0x20 || static_cast<unsigned char>(c) > 0x7E) return std::nullopt;
        }
        identity.pdbName = std::move(name);
        return identity;
    }

    std::span<const uint8_t> bytes_;
    PeLayout layout_;
    std::vector<Section> sections_;
};

void AppendHex(std::wstring& out, uint64_t value, int digits) {
    constexpr wchar_t kDigits[] = L"0123456789ABCDEF";
    for (int i = digits - 1; i >= 0; --i) out.push_back(kDigits[(value >> (i * 4)) & 0xF]);
}

} // namespace

std::optional<PdbIdentity> ReadPdbIdentity(std::span<const uint8_t> bytes, PeLayout layout) {
    return PeReader(bytes, layout).Identity();
}

std::wstring SymbolKey(const PdbIdentity& identity) {
    const auto& g = identity.guid;
    // A GUID's first three fields are stored little-endian, the rest as bytes.
    const uint32_t data1 = g[0] | (g[1] << 8) | (g[2] << 16) | (uint32_t{g[3]} << 24);
    const uint32_t data2 = g[4] | (g[5] << 8);
    const uint32_t data3 = g[6] | (g[7] << 8);
    std::wstring key;
    AppendHex(key, data1, 8);
    AppendHex(key, data2, 4);
    AppendHex(key, data3, 4);
    for (size_t i = 8; i < 16; ++i) AppendHex(key, g[i], 2);
    // The age is written without leading zeros.
    int digits = 1;
    while (digits < 8 && (identity.age >> (digits * 4)) != 0) ++digits;
    AppendHex(key, identity.age, digits);
    return key;
}

std::wstring SymbolPath(const PdbIdentity& identity, wchar_t separator) {
    const std::string& name = identity.pdbName;
    if (name.size() < 5 || name.size() > 64) return {};
    for (const char c : name) {
        const bool plain = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                           c == '_' || c == '-' || c == '.';
        if (!plain) return {};
    }
    if (name.front() == '.' || name.find("..") != std::string::npos) return {};
    std::string extension = name.substr(name.size() - 4);
    for (char& c : extension) c = static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    if (extension != ".pdb") return {};
    const std::wstring wide(name.begin(), name.end());
    return wide + separator + SymbolKey(identity) + separator + wide;
}

} // namespace lumen
