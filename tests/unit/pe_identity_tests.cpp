// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#include "core/pe_identity.h"
#include "test.h"

#include <windows.h>
#include <psapi.h>

#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using namespace lumen;

namespace {

// udwm.dll 10.0.26100.9949: its identity, as the symbol server knows it.
constexpr uint8_t kGuid[16] = {0x67, 0x2D, 0x75, 0x2B, 0xFC, 0x38, 0x02, 0x97,
                               0x90, 0x57, 0x13, 0x4E, 0x7D, 0x10, 0x48, 0x9C};

void Put16(std::vector<uint8_t>& b, size_t at, uint16_t v) { std::memcpy(&b[at], &v, 2); }
void Put32(std::vector<uint8_t>& b, size_t at, uint32_t v) { std::memcpy(&b[at], &v, 4); }

constexpr size_t kOptional = 0x98;   // optional header
constexpr size_t kDirectories = kOptional + 112;
constexpr uint32_t kSectionRva = 0x2000;
constexpr uint32_t kSectionRaw = 0x400;
constexpr uint32_t kCodeViewRva = 0x2040;
constexpr uint32_t kCodeViewRaw = 0x440;

// A minimal 64-bit PE with one section holding a debug directory and a
// CodeView record naming `pdbPath`.
std::vector<uint8_t> MakePe(PeLayout layout, const char* pdbPath = "D:\\build\\udwm.pdb") {
    std::vector<uint8_t> b(layout == PeLayout::File ? 0x600 : 0x2200, 0);
    Put16(b, 0, 0x5A4D);
    Put32(b, 0x3C, 0x80);
    Put32(b, 0x80, 0x4550);
    Put16(b, 0x84, 0x8664); // machine: x64
    Put16(b, 0x86, 1);      // one section
    Put16(b, 0x94, 0xF0);   // size of the optional header
    Put16(b, kOptional, 0x20B);
    Put32(b, kOptional + 108, 16);
    Put32(b, kDirectories + 6 * 8, kSectionRva);
    Put32(b, kDirectories + 6 * 8 + 4, 28);
    const size_t section = kOptional + 0xF0;
    std::memcpy(&b[section], ".rdata", 6);
    Put32(b, section + 8, 0x200);
    Put32(b, section + 12, kSectionRva);
    Put32(b, section + 16, 0x200);
    Put32(b, section + 20, kSectionRaw);

    const size_t pathSize = std::strlen(pdbPath) + 1;
    const size_t debug = layout == PeLayout::File ? kSectionRaw : kSectionRva;
    Put32(b, debug + 12, 2); // CodeView
    Put32(b, debug + 16, static_cast<uint32_t>(24 + pathSize));
    Put32(b, debug + 20, kCodeViewRva);
    Put32(b, debug + 24, kCodeViewRaw);
    const size_t cv = layout == PeLayout::File ? kCodeViewRaw : kCodeViewRva;
    Put32(b, cv, 0x53445352);
    std::memcpy(&b[cv + 4], kGuid, 16);
    Put32(b, cv + 20, 1);
    std::memcpy(&b[cv + 24], pdbPath, pathSize);
    return b;
}

std::vector<uint8_t> ReadFileBytes(const std::wstring& path) {
    std::ifstream in(path, std::ios::binary);
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(in), {});
}

} // namespace

TEST(ReadsTheIdentityFromFilesAndImages) {
    for (const PeLayout layout : {PeLayout::File, PeLayout::Image}) {
        const auto identity = ReadPdbIdentity(MakePe(layout), layout);
        CHECK(identity.has_value());
        if (!identity) continue;
        CHECK(std::memcmp(identity->guid.data(), kGuid, 16) == 0);
        CHECK(identity->age == 1);
        CHECK(identity->pdbName == "udwm.pdb"); // the folder is dropped
        CHECK(SymbolKey(*identity) == L"2B752D6738FC97029057134E7D10489C1");
    }
}

TEST(SymbolKeyWritesTheAgeWithoutLeadingZeros) {
    PdbIdentity identity;
    identity.age = 0x1A;
    CHECK(SymbolKey(identity) == L"000000000000000000000000000000001A");
    identity.age = 0;
    CHECK(SymbolKey(identity) == L"000000000000000000000000000000000");
}

TEST(SymbolPathsAreSafe) {
    auto identity = ReadPdbIdentity(MakePe(PeLayout::File), PeLayout::File);
    CHECK(identity.has_value());
    if (!identity) return;
    CHECK(SymbolPath(*identity, L'/') == L"udwm.pdb/2B752D6738FC97029057134E7D10489C1/udwm.pdb");
    CHECK(SymbolPath(*identity, L'\\') == L"udwm.pdb\\2B752D6738FC97029057134E7D10489C1\\udwm.pdb");
    identity->pdbName = "uDWM.PDB";
    CHECK(!SymbolPath(*identity, L'/').empty());
    for (const char* bad : {"..", "../x.pdb", "a b.pdb", "x.pdb.exe", ".pdb", "x:y.pdb", "..x.pdb", "a%2f.pdb"}) {
        identity->pdbName = bad;
        CHECK(SymbolPath(*identity, L'/').empty());
    }
}

TEST(TheWrongLayoutFindsNothing) {
    // A file read as if loaded points at bytes that are not there.
    CHECK(!ReadPdbIdentity(MakePe(PeLayout::File), PeLayout::Image).has_value());
}

TEST(MalformedFilesAreRejected) {
    auto bad = [](auto change) {
        auto b = MakePe(PeLayout::File);
        change(b);
        return !ReadPdbIdentity(b, PeLayout::File).has_value();
    };
    CHECK(bad([](auto& b) { b[0] = 'X'; }));                        // not MZ
    CHECK(bad([](auto& b) { Put32(b, 0x3C, 0xFFFFFFF0u); }));         // header far outside
    CHECK(bad([](auto& b) { Put32(b, 0x80, 0); }));                   // not PE
    CHECK(bad([](auto& b) { Put16(b, kOptional, 0x999); }));          // unknown optional header
    CHECK(bad([](auto& b) { Put32(b, kOptional + 108, 3); }));        // no debug directory
    CHECK(bad([](auto& b) { Put32(b, kDirectories + 48, 0x9000); })); // debug directory outside
    CHECK(bad([](auto& b) { Put32(b, kSectionRaw + 12, 4); }));       // not CodeView
    CHECK(bad([](auto& b) { Put32(b, kSectionRaw + 24, 0x5F0); }));   // record past the end
    CHECK(bad([](auto& b) { Put32(b, kCodeViewRaw, 0x3031424E); }));  // "NB10", an old format
    CHECK(bad([](auto& b) { std::memset(&b[kCodeViewRaw + 24], 'a', 0x600 - kCodeViewRaw - 24); })); // no end
    CHECK(bad([](auto& b) { Put16(b, 0x86, 0xFFFF); }));              // absurd section count
    // A path that is only a folder, or holds control characters.
    CHECK(!ReadPdbIdentity(MakePe(PeLayout::File, "C:\\x\\"), PeLayout::File).has_value());
    CHECK(!ReadPdbIdentity(MakePe(PeLayout::File, "a\x01.pdb"), PeLayout::File).has_value());
}

TEST(CutOrDamagedBytesAreHarmless) {
    for (const PeLayout layout : {PeLayout::File, PeLayout::Image}) {
        const auto whole = MakePe(layout);
        const auto expected = ReadPdbIdentity(whole, layout);
        for (size_t size = 0; size < whole.size(); size += 7) {
            const auto identity = ReadPdbIdentity(std::span(whole).first(size), layout);
            CHECK(!identity || identity == expected);
        }
        // Every header and record byte set to each extreme in turn.
        for (size_t at = 0; at < 0x480 && at < whole.size(); ++at) {
            for (const uint8_t value : {uint8_t{0x00}, uint8_t{0xFF}}) {
                auto damaged = whole;
                damaged[at] = value;
                (void)ReadPdbIdentity(damaged, layout);
            }
        }
    }
}

TEST(ASystemDllReadsTheSameOnDiskAndLoaded) {
    // kernel32.dll is loaded in every process; Microsoft builds have the record.
    const HMODULE kernel32 = GetModuleHandleW(L"kernel32.dll");
    MODULEINFO info{};
    CHECK(kernel32 && GetModuleInformation(GetCurrentProcess(), kernel32, &info, sizeof(info)));
    if (!kernel32 || !info.SizeOfImage) return;
    const auto loaded = ReadPdbIdentity(
        std::span(static_cast<const uint8_t*>(info.lpBaseOfDll), info.SizeOfImage), PeLayout::Image);

    wchar_t system[MAX_PATH]{};
    GetSystemDirectoryW(system, MAX_PATH);
    const auto file = ReadFileBytes(std::wstring(system) + L"\\kernel32.dll");
    const auto onDisk = ReadPdbIdentity(file, PeLayout::File);

    CHECK(loaded.has_value() && onDisk.has_value());
    CHECK(loaded == onDisk);
    if (loaded) CHECK(loaded->pdbName == "kernel32.pdb");
}
