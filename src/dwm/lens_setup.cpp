// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#include "dwm/lens_setup.h"

#include <windows.h>

#include <algorithm>
#include <cstring>

#include "dwm/symbols.h"

namespace lumen::dwm {

namespace {

constexpr char kBodyTable[] = "??_7CCustomKernelEffect@@6BICompiledEffect@Composition@UI@Windows@@@";
constexpr char kBody[] = "?GetSubgraphShaderLinkingBody@CCustomKernelEffect@@UEBA?AUShaderLinkingBody@@I@Z";
constexpr char kConstantsTable[] = "??_7CCustomKernelEffect@@6B?$CMILRefCountBaseT@UIEffectInstance@Composition@UI@"
                                   "Windows@@VCMilObjectDeleter@@@@@";
constexpr char kConstants[] = "?FillConstantBuffer@CCustomKernelEffect@@UEBAXIIPEAX@Z";
constexpr char kCaches[] = "?s_rgspCache@CCustomKernelEffect@@0PAV?$unique_ptr@VCShaderCache@@U?$default_delete@"
                           "VCShaderCache@@@std@@@std@@A";

std::wstring SystemPath(const wchar_t* name) {
    wchar_t folder[MAX_PATH]{};
    const UINT length = GetSystemDirectoryW(folder, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) return {};
    return std::wstring(folder) + L"\\" + name;
}

// The watch of `function` in `table`, both by symbol name.
std::optional<Watch> FindWatch(WatchKind kind, const Symbols& symbols, const std::wstring& dll, const char* table,
                               const char* function) {
    const auto tableRva = symbols.Rva(table);
    const auto functionRva = symbols.Rva(function);
    if (!tableRva || !functionRva) return std::nullopt;
    const uint32_t entries = std::min<uint32_t>(symbols.SizeAt(*tableRva) / 8, kSlotsPerProbe);
    const auto slot = FindSlot(dll, *tableRva, *functionRva, entries);
    if (!slot) return std::nullopt;
    return Watch{kind, *tableRva, *slot, *functionRva};
}

} // namespace

std::optional<uint32_t> FindSlot(const std::wstring& dll, uint32_t table, uint32_t function, uint32_t entries) {
    const HMODULE mapped = LoadLibraryExW(dll.c_str(), nullptr, LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    if (!mapped) return std::nullopt;
    const auto* base = reinterpret_cast<const uint8_t*>(reinterpret_cast<uintptr_t>(mapped) & ~uintptr_t{3});
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    std::optional<uint32_t> slot;
    for (uint32_t i = 0; i < entries && !slot && uint64_t{table} + 8 * (i + 1) <= nt->OptionalHeader.SizeOfImage;
         ++i) {
        uint64_t value = 0;
        std::memcpy(&value, base + table + 8 * i, sizeof(value));
        if (value - nt->OptionalHeader.ImageBase == function) slot = i;
    }
    FreeLibrary(mapped);
    return slot;
}

std::optional<LensSetup> FindLensSetup(const Symbols& symbols, const std::wstring& dwmcorePath, std::wstring& error) {
    LensSetup setup;
    const auto body = FindWatch(WatchKind::KernelLens, symbols, dwmcorePath, kBodyTable, kBody);
    const auto constants = FindWatch(WatchKind::KernelConstants, symbols, dwmcorePath, kConstantsTable, kConstants);
    const auto caches = symbols.Rva(kCaches);
    if (!body || !constants || !caches) {
        error = std::wstring(L"this dwmcore.dll lacks ") +
                (!body ? L"GetSubgraphShaderLinkingBody's entry" : !constants ? L"FillConstantBuffer's entry"
                                                                              : L"the shader caches");
        return std::nullopt;
    }
    setup.body = *body;
    setup.constants = *constants;
    setup.caches = *caches;
    return setup;
}

std::optional<LensSetup> PrepareLens(const std::wstring& cache, std::wstring& error) {
    const std::wstring dwmcore = SystemPath(L"dwmcore.dll");
    const auto identity = ReadFileIdentity(dwmcore);
    if (!identity) {
        error = L"cannot read dwmcore.dll's build";
        return std::nullopt;
    }
    if (!CreateDirectoryW(cache.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) {
        error = L"cannot create " + cache;
        return std::nullopt;
    }
    const std::wstring pdb = DownloadPdb(*identity, cache, error);
    if (pdb.empty()) return std::nullopt;
    const auto symbols = Symbols::Load(dwmcore, pdb.substr(0, pdb.find_last_of(L'\\')), error);
    if (!symbols) return std::nullopt;
    return FindLensSetup(*symbols, dwmcore, error);
}

void ApplyLens(Handshake& handshake, const LensSetup& setup, const LensPlan& plan) {
    for (Watch& watch : handshake.watches) watch = {};
    handshake.lens = {};
    handshake.mode = Mode::Probe;
    handshake.watches[0] = setup.body;
    handshake.watches[1] = setup.constants;
    Lens& lens = handshake.lens;
    const size_t count = std::min<size_t>(plan.ranges.size(), kLensKernels);
    for (size_t i = 0; i < count; ++i) lens.kernels[i] = {plan.ranges[i].from, plan.ranges[i].to};
    lens.band = plan.band;
    lens.bend = plan.bend;
    lens.radius = plan.radius;
    lens.dispersion = plan.dispersion;
    lens.caches = setup.caches;
}

void RemoveLens(Handshake& handshake) {
    for (Watch& watch : handshake.watches) watch = {};
    handshake.lens = {};
    handshake.mode = Mode::Unprobe;
}

bool LensBends(const Handshake& handshake) {
    if (handshake.mode != Mode::Probe) return false;
    for (const LensKernel& kernel : handshake.lens.kernels) {
        if (kernel.to > 0.0f) return true;
    }
    return false;
}

} // namespace lumen::dwm
