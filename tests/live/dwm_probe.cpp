// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// The probe (docs/DWM.md, stage 2): counts which of dwmcore.dll's virtual
// functions run, and how often, while DWM draws Lumen Glass's glass, or with
// --watch logs what two known functions see: the blur kernels DWM links into
// shaders and the blur strengths it is given. It changes nothing on screen.
// Run it elevated, with Lumen Glass running and nothing unsaved open: it
// opens Start, quick settings and the notification center, closes Lumen
// Glass partway, and restarts DWM at the end.
//
//   lumen_dwm_probe --symbols <folder with dwmcore.pdb> [--watch]
//   lumen_dwm_probe --download [--watch]  (fetch the PDB from Microsoft's symbol server)
//
// lumen-dwm.dll must be in the same folder.

#include <windows.h>

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "dwm/injector.h"
#include "dwm/symbols.h"
#include "win/unique_handle.h"
#include "dwm_tools.h"

using namespace lumen;
using namespace lumen::dwm;
using namespace lumen::dwm::tools;

namespace {

int g_failures = 0;

void Check(bool ok, const std::wstring& what) {
    std::wprintf(L"%ls  %ls\n", ok ? L"PASS" : L"FAIL", what.c_str());
    if (!ok) ++g_failures;
}

struct Table {
    const char* decorated;
    const wchar_t* label;
};

// The function tables probed: the colour matrix effect our glass ends in,
// the effect brush that holds the graph, the compiled kernel effects (blur)
// that hand DWM shader code, and the backdrop brush.
constexpr Table kTables[kMaxProbes] = {
    {"??_7CColorMatrixEffect@@6B@", L"CColorMatrixEffect"},
    {"??_7CEffectBrush@@6BCContent@@@", L"CEffectBrush (CContent)"},
    {"??_7CCustomKernelEffect@@6BICompiledEffect@Composition@UI@Windows@@@", L"CCustomKernelEffect (ICompiledEffect)"},
    {"??_7CBackdropBrush@@6BCContent@@@", L"CBackdropBrush (CContent)"},
};

struct WatchSpec {
    WatchKind kind;
    const char* table;
    const char* function;
    const wchar_t* label;
};

// The functions watched with --watch.
constexpr WatchSpec kWatchSpecs[] = {
    {WatchKind::KernelBody, "??_7CCustomKernelEffect@@6BICompiledEffect@Composition@UI@Windows@@@",
     "?GetSubgraphShaderLinkingBody@CCustomKernelEffect@@UEBA?AUShaderLinkingBody@@I@Z",
     L"CCustomKernelEffect::GetSubgraphShaderLinkingBody"},
    {WatchKind::BlurSetProperty, "??_7CGaussianBlurEffect@@6B@",
     "?SetProperty@CGaussianBlurEffect@@MEAAJIW4DCOMPOSITION_EXPRESSION_TYPE@@PEBX@Z",
     L"CGaussianBlurEffect::SetProperty"},
};

// Opens and closes the shell surfaces that have glass.
void ShowSurfaces() {
    Key({VK_LWIN});
    Sleep(2500);
    Key({VK_ESCAPE});
    Sleep(1500);
    Key({VK_LWIN, 'A'});
    Sleep(2500);
    Key({VK_ESCAPE});
    Sleep(1500);
    Key({VK_LWIN, 'N'});
    Sleep(2500);
    Key({VK_ESCAPE});
    Sleep(1500);
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::wstring symbolFolder;
    bool download = false;
    bool resolveOnly = false; // find the tables and stop: needs no elevation
    bool watch = false;
    for (int i = 1; i < argc; ++i) {
        if (std::wcscmp(argv[i], L"--symbols") == 0 && i + 1 < argc) symbolFolder = argv[++i];
        if (std::wcscmp(argv[i], L"--download") == 0) download = true;
        if (std::wcscmp(argv[i], L"--resolve-only") == 0) resolveOnly = true;
        if (std::wcscmp(argv[i], L"--watch") == 0) watch = true;
    }
    if (symbolFolder.empty() == !download || (resolveOnly && download)) {
        std::wprintf(L"Usage: lumen_dwm_probe --symbols <folder> [--resolve-only] [--watch] | --download [--watch]\n");
        return 2;
    }
    std::wstring error;
    std::wstring folder;
    if (!resolveOnly) {
        Check(IsElevated() && EnableDebugPrivilege(), L"elevated, debug privilege on");
        if (g_failures) return 1;
        folder = SecureDataFolder(error);
        Check(!folder.empty(), L"data folder " + folder + L" " + error);
    }
    const std::wstring dwmcorePath = SystemPath(L"dwmcore.dll");
    if (download) {
        const auto identity = ReadFileIdentity(dwmcorePath);
        const std::wstring cache = folder + L"\\symbols";
        CreateDirectoryW(cache.c_str(), nullptr);
        const ULONGLONG start = GetTickCount64();
        const std::wstring pdb = identity ? DownloadPdb(*identity, cache, error) : std::wstring();
        Check(!pdb.empty(), L"downloaded " + pdb + L" in " + std::to_wstring(GetTickCount64() - start) + L" ms " +
                                error);
        if (pdb.empty()) return 1;
        symbolFolder = pdb.substr(0, pdb.find_last_of(L'\\'));
    }
    const auto symbols = Symbols::Load(dwmcorePath, symbolFolder, error);
    Check(symbols != nullptr, L"dwmcore symbols loaded (" + std::to_wstring(symbols ? symbols->Count() : 0) +
                                  L" names) " + error);
    if (!symbols) return 1;

    Handshake handshake;
    Check(ReadExpectedModules(handshake, error), L"builds read " + error);
    if (watch) {
        int w = 0;
        for (const WatchSpec& spec : kWatchSpecs) {
            const auto table = symbols->Rva(spec.table);
            const auto function = symbols->Rva(spec.function);
            const auto slot = table && function
                                  ? FindSlot(dwmcorePath, *table, *function,
                                             std::min<uint32_t>(symbols->SizeAt(*table) / 8, kSlotsPerProbe))
                                  : std::nullopt;
            Check(slot.has_value(), std::wstring(L"found ") + spec.label + L" in its table, entry " +
                                        std::to_wstring(slot.value_or(0)));
            handshake.watches[w++] = {spec.kind, table.value_or(0), slot.value_or(0), function.value_or(0)};
        }
    } else {
        for (int p = 0; p < kMaxProbes; ++p) {
            const auto rva = symbols->Rva(kTables[p].decorated);
            wchar_t at[16]{};
            swprintf_s(at, L"%X", rva.value_or(0));
            Check(rva.has_value(), std::wstring(L"found ") + kTables[p].label + L" at +" + at + L": " +
                                       (rva ? symbols->NameAt(*rva) : L""));
            handshake.probeTables[p] = rva.value_or(0);
            handshake.probeSlots[p] = rva ? std::min<uint32_t>(symbols->SizeAt(*rva) / 8, kSlotsPerProbe) : 0;
            std::wprintf(L"      %u entries\n", handshake.probeSlots[p]);
        }
    }
    if (g_failures || resolveOnly) return g_failures ? 1 : 0;

    const std::wstring module = InstallModule(OwnFolder() + L"\\lumen-dwm.dll", folder, error);
    Check(!module.empty(), L"module installed " + error);
    const DWORD dwm = FindDwm();
    Check(dwm != 0, L"found dwm.exe");
    Check(FindController() != nullptr, L"Lumen Glass is running (its glass is on screen)");
    if (g_failures) return 1;

    // Where the probe's data is in DWM.
    const uintptr_t probeOffset = ExportOffset(module, kProbeExport);
    const uintptr_t watchOffset = ExportOffset(module, kWatchExport);
    Check(probeOffset != 0 && watchOffset != 0, L"the module exports its probe and watch data");

    handshake.mode = Mode::Probe;
    LoadOutcome outcome = LoadAndStart(dwm, module, handshake);
    Check(outcome.Ok(), L"probe on: " + Describe(outcome));
    if (!outcome.Ok()) return 1;
    const uintptr_t remoteBase = FindRemoteModule(dwm, module);
    const uintptr_t remote = remoteBase + probeOffset;
    const uintptr_t remoteWatch = remoteBase + watchOffset;

    // Three phases: still, the surfaces with our glass, the same without it.
    std::vector<ProbeData> snapshots(4);
    uint32_t marks[4] = {};
    auto mark = [&](int i) {
        ReadRemote(dwm, remote, snapshots[i]);
        long written = 0;
        ReadRemote(dwm, remoteWatch, written);
        marks[i] = static_cast<uint32_t>(written);
    };
    mark(0);
    Sleep(15000);
    mark(1);
    Check(true, L"phase 1: 15 s with nothing happening");
    ShowSurfaces();
    mark(2);
    Check(true, L"phase 2: Start, quick settings and notifications, with our glass");
    if (HWND controller = FindController()) PostMessageW(controller, WM_CLOSE, 0, 0);
    Sleep(4000);
    Check(FindController() == nullptr, L"Lumen Glass closed (its glass removed)");
    ShowSurfaces();
    mark(3);
    Check(true, L"phase 3: the same without our glass");

    auto log = std::make_unique<WatchLog>();
    Check(ReadRemote(dwm, remoteWatch, *log), L"read the watch log");

    handshake.mode = Mode::Unprobe;
    outcome = LoadAndStart(dwm, module, handshake);
    Check(outcome.Ok(), L"probe off: " + Describe(outcome));
    ProbeData after{};
    ReadRemote(dwm, remote, after);
    uint32_t watchesActive = 1;
    ReadRemote(dwm, remoteWatch + offsetof(WatchLog, active), watchesActive);
    Check(after.active == 0 && watchesActive == 0, L"the module reports the tables put back");
    {
        // The tables in DWM's memory hold the original functions again.
        UniqueHandle process(OpenProcess(PROCESS_VM_READ, FALSE, dwm));
        bool restored = true;
        for (int p = 0; p < kMaxProbes; ++p) {
            std::vector<uint64_t> entries(after.slots[p]);
            SIZE_T read = 0;
            ReadProcessMemory(process.Get(), reinterpret_cast<void*>(after.dwmcoreBase + handshake.probeTables[p]),
                              entries.data(), entries.size() * 8, &read);
            for (size_t i = 0; i < entries.size(); ++i) {
                restored = restored && entries[i] == after.original[p * kSlotsPerProbe + i];
            }
        }
        for (const Watch& w : handshake.watches) {
            if (w.kind == WatchKind::None) continue;
            uint64_t entry = 0;
            ReadRemote(dwm, after.dwmcoreBase + w.table + 8 * w.slot, entry);
            restored = restored && entry == after.dwmcoreBase + w.function;
        }
        Check(restored, L"every table entry in DWM is the original again");
    }

    if (watch) {
        PrintWatchLog(*log, {marks[0], marks[1], marks[2], marks[3]}, {L"still", L"glass", L"no glass"});
    } else {
        std::wprintf(L"\n%-6ls %-60ls %12ls %12ls %12ls  %ls\n", L"slot", L"function", L"still", L"glass",
                     L"no glass", L"last this / argument");
        for (int p = 0; p < kMaxProbes; ++p) {
            std::wprintf(L"\n%ls: %u entries\n", kTables[p].label, after.slots[p]);
            for (uint32_t i = 0; i < after.slots[p]; ++i) {
                const int s = p * kSlotsPerProbe + static_cast<int>(i);
                const uint64_t still = snapshots[1].calls[s] - snapshots[0].calls[s];
                const uint64_t glass = snapshots[2].calls[s] - snapshots[1].calls[s];
                const uint64_t none = snapshots[3].calls[s] - snapshots[2].calls[s];
                if (!still && !glass && !none) continue;
                const std::wstring name = symbols->NameAt(static_cast<uint32_t>(after.original[s] - after.dwmcoreBase));
                std::wprintf(L"%-6d %-60.60ls %12llu %12llu %12llu  %llX / %llX\n", static_cast<int>(i), name.c_str(),
                             still, glass, none, after.lastThis[s], after.lastArgument[s]);
            }
        }
    }

    // Leave DWM as it was: restart it without the module.
    std::wprintf(L"\n");
    UniqueHandle process(OpenProcess(PROCESS_TERMINATE, FALSE, dwm));
    Check(process && TerminateProcess(process.Get(), 1), L"restarted DWM to unload the module");
    std::wprintf(L"\n%ls: %d failure(s)\n", g_failures ? L"FAILED" : L"PASSED", g_failures);
    return g_failures ? 1 : 0;
}
