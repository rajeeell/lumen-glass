// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// The probe (docs/DWM.md, stage 2): counts which of dwmcore.dll's virtual
// functions run, and how often, while DWM draws Lumen Glass's glass. It
// changes nothing on screen. Run it elevated, with Lumen Glass running and
// nothing unsaved open: it opens Start, quick settings and the notification
// center, closes Lumen Glass partway, and restarts DWM at the end.
//
//   lumen_dwm_probe --symbols <folder with dwmcore.pdb>
//   lumen_dwm_probe --download   (fetch the PDB from Microsoft's symbol server)
//
// lumen-dwm.dll must be in the same folder.

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <cwchar>
#include <string>
#include <vector>

#include "dwm/injector.h"
#include "dwm/symbols.h"
#include "win/unique_handle.h"

using namespace lumen;
using namespace lumen::dwm;

namespace {

int g_failures = 0;

void Check(bool ok, const std::wstring& what) {
    std::wprintf(L"%ls  %ls\n", ok ? L"PASS" : L"FAIL", what.c_str());
    if (!ok) ++g_failures;
}

std::wstring OwnFolder() {
    wchar_t path[MAX_PATH]{};
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    std::wstring text = path;
    return text.substr(0, text.find_last_of(L'\\'));
}

std::wstring SystemPath(const wchar_t* name) {
    wchar_t folder[MAX_PATH]{};
    GetSystemDirectoryW(folder, MAX_PATH);
    return std::wstring(folder) + L"\\" + name;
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

bool ReadProbe(DWORD pid, uintptr_t address, ProbeData& data) {
    UniqueHandle process(OpenProcess(PROCESS_VM_READ, FALSE, pid));
    SIZE_T read = 0;
    return process && ReadProcessMemory(process.Get(), reinterpret_cast<void*>(address), &data, sizeof(data), &read) &&
           read == sizeof(data);
}

void Key(std::initializer_list<WORD> keys) {
    std::vector<INPUT> inputs;
    for (WORD key : keys) {
        INPUT input{};
        input.type = INPUT_KEYBOARD;
        input.ki.wVk = key;
        inputs.push_back(input);
    }
    for (auto it = keys.end(); it != keys.begin();) {
        INPUT input{};
        input.type = INPUT_KEYBOARD;
        input.ki.wVk = *--it;
        input.ki.dwFlags = KEYEVENTF_KEYUP;
        inputs.push_back(input);
    }
    SendInput(static_cast<UINT>(inputs.size()), inputs.data(), sizeof(INPUT));
}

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

HWND FindController() { return FindWindowW(L"LumenGlass.Controller", nullptr); }

} // namespace

int wmain(int argc, wchar_t** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::wstring symbolFolder;
    bool download = false;
    bool resolveOnly = false; // find the tables and stop: needs no elevation
    for (int i = 1; i < argc; ++i) {
        if (std::wcscmp(argv[i], L"--symbols") == 0 && i + 1 < argc) symbolFolder = argv[++i];
        if (std::wcscmp(argv[i], L"--download") == 0) download = true;
        if (std::wcscmp(argv[i], L"--resolve-only") == 0) resolveOnly = true;
    }
    if (symbolFolder.empty() == !download || (resolveOnly && download)) {
        std::wprintf(L"Usage: lumen_dwm_probe --symbols <folder> [--resolve-only] | --download\n");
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
    if (g_failures || resolveOnly) return g_failures ? 1 : 0;

    const std::wstring module = InstallModule(OwnFolder() + L"\\lumen-dwm.dll", folder, error);
    Check(!module.empty(), L"module installed " + error);
    const DWORD dwm = FindDwm();
    Check(dwm != 0, L"found dwm.exe");
    Check(FindController() != nullptr, L"Lumen Glass is running (its glass is on screen)");
    if (g_failures) return 1;

    // Where the probe's data is in DWM.
    const HMODULE local = LoadLibraryExW(module.c_str(), nullptr, 0);
    const auto exported = local ? reinterpret_cast<uintptr_t>(GetProcAddress(local, kProbeExport)) : 0;
    const uintptr_t offset = exported ? exported - reinterpret_cast<uintptr_t>(local) : 0;
    if (local) FreeLibrary(local);
    Check(offset != 0, L"the module exports its probe data");

    handshake.mode = Mode::Probe;
    LoadOutcome outcome = LoadAndStart(dwm, module, handshake);
    Check(outcome.Ok(), L"probe on: " + Describe(outcome));
    if (!outcome.Ok()) return 1;
    const uintptr_t remote = FindRemoteModule(dwm, module) + offset;

    // Three phases: still, the surfaces with our glass, the same without it.
    std::vector<ProbeData> snapshots(4);
    ReadProbe(dwm, remote, snapshots[0]);
    Sleep(15000);
    Check(ReadProbe(dwm, remote, snapshots[1]), L"phase 1: 15 s with nothing happening");
    ShowSurfaces();
    Check(ReadProbe(dwm, remote, snapshots[2]), L"phase 2: Start, quick settings and notifications, with our glass");
    if (HWND controller = FindController()) PostMessageW(controller, WM_CLOSE, 0, 0);
    Sleep(4000);
    Check(FindController() == nullptr, L"Lumen Glass closed (its glass removed)");
    ShowSurfaces();
    Check(ReadProbe(dwm, remote, snapshots[3]), L"phase 3: the same without our glass");

    handshake.mode = Mode::Unprobe;
    outcome = LoadAndStart(dwm, module, handshake);
    Check(outcome.Ok(), L"probe off: " + Describe(outcome));
    ProbeData after{};
    ReadProbe(dwm, remote, after);
    Check(after.active == 0, L"the module reports the tables put back");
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
        Check(restored, L"every table entry in DWM is the original again");
    }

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

    // Leave DWM as it was: restart it without the module.
    std::wprintf(L"\n");
    UniqueHandle process(OpenProcess(PROCESS_TERMINATE, FALSE, dwm));
    Check(process && TerminateProcess(process.Get(), 1), L"restarted DWM to unload the module");
    std::wprintf(L"\n%ls: %d failure(s)\n", g_failures ? L"FAILED" : L"PASSED", g_failures);
    return g_failures ? 1 : 0;
}
