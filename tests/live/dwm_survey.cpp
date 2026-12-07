// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// The surface survey (docs/SURFACES.md): opens the shell's surfaces one at a
// time and records, for each, the windows that appear (their class, the
// process that owns them and whether it runs XAML) and the blur kernels DWM
// draws while it is open (their rows and first tap row, from the constants
// DWM uploads every frame). It tells which surfaces the Explorer module can
// reach and which blur signatures the lens would have to know. It changes
// nothing on screen. Run it elevated, with nothing unsaved open; with Lumen
// Glass running or not, as the question needs. It restarts DWM at the end.
//
//   lumen_dwm_survey --symbols <folder with dwmcore.pdb>
//
// lumen-dwm.dll must be in the same folder. The volume pop-up is shown by
// turning the volume up one step and back down.

#include <windows.h>
#include <psapi.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <vector>

#include "dwm/injector.h"
#include "dwm/symbols.h"
#include "dwm_tools.h"
#include "win/unique_handle.h"

using namespace lumen;
using namespace lumen::dwm;
using namespace lumen::dwm::tools;

namespace {

int g_failures = 0;

void Check(bool ok, const std::wstring& what) {
    std::wprintf(L"%ls  %ls\n", ok ? L"PASS" : L"FAIL", what.c_str());
    if (!ok) ++g_failures;
}

// A small window of the survey's own, for a classic (Win32) context menu.
constexpr UINT kShowMenu = WM_APP + 1;
constexpr UINT kCloseMenu = WM_APP + 2;

LRESULT CALLBACK MenuOwnerProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == kShowMenu) {
        HMENU menu = CreatePopupMenu();
        AppendMenuW(menu, MF_STRING, 1, L"Lumen Glass survey");
        AppendMenuW(menu, MF_STRING, 2, L"A classic menu");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, 3, L"Closes by itself");
        SetForegroundWindow(window);
        TrackPopupMenu(menu, TPM_LEFTALIGN | TPM_TOPALIGN, GetSystemMetrics(SM_CXSCREEN) / 2,
                       GetSystemMetrics(SM_CYSCREEN) / 3, 0, window, nullptr);
        DestroyMenu(menu);
        return 0;
    }
    if (message == kCloseMenu) {
        EndMenu();
        return 0;
    }
    if (message == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

DWORD WINAPI MenuOwnerThread(void*) {
    WNDCLASSW type{};
    type.lpfnWndProc = MenuOwnerProc;
    type.hInstance = GetModuleHandleW(nullptr);
    type.lpszClassName = L"LumenGlass.SurveyMenuOwner";
    RegisterClassW(&type);
    HWND window = CreateWindowExW(WS_EX_TOOLWINDOW, type.lpszClassName, L"Survey", WS_POPUP, 0, 0, 1, 1, nullptr,
                                  nullptr, type.hInstance, nullptr);
    if (!window) return 1;
    ShowWindow(window, SW_SHOWNOACTIVATE);
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) DispatchMessageW(&message);
    return 0;
}

struct Surface {
    const wchar_t* name;
    std::function<void()> open;
    std::function<void()> close;
};

// A visible top-level window: its class and the program that owns it.
struct WindowInfo {
    std::wstring className;
    std::wstring program;
    bool xaml = false;    // the process has a XAML framework loaded
    bool webView = false; // the process hosts WebView2
};

std::wstring ProgramOf(DWORD pid, bool& xaml, bool& webView) {
    UniqueHandle process(OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, pid));
    if (!process) return L"?";
    wchar_t path[MAX_PATH] = {};
    DWORD size = MAX_PATH;
    QueryFullProcessImageNameW(process.Get(), 0, path, &size);
    std::vector<HMODULE> modules(1024);
    DWORD needed = 0;
    if (EnumProcessModulesEx(process.Get(), modules.data(), static_cast<DWORD>(modules.size() * sizeof(HMODULE)),
                             &needed, LIST_MODULES_ALL)) {
        modules.resize(std::min<size_t>(modules.size(), needed / sizeof(HMODULE)));
        for (HMODULE m : modules) {
            wchar_t name[MAX_PATH] = {};
            GetModuleBaseNameW(process.Get(), m, name, MAX_PATH);
            if (_wcsicmp(name, L"Windows.UI.Xaml.dll") == 0 || _wcsicmp(name, L"Microsoft.UI.Xaml.dll") == 0) {
                xaml = true;
            }
            if (_wcsicmp(name, L"EmbeddedBrowserWebView.dll") == 0 || _wcsicmp(name, L"WebView2Loader.dll") == 0) {
                webView = true;
            }
        }
    }
    const std::wstring full = path;
    return full.substr(full.find_last_of(L'\\') + 1);
}

std::map<HWND, WindowInfo> VisibleWindows() {
    std::map<HWND, WindowInfo> windows;
    EnumWindows(
        [](HWND window, LPARAM list) -> BOOL {
            if (!IsWindowVisible(window)) return TRUE;
            auto& found = *reinterpret_cast<std::map<HWND, WindowInfo>*>(list);
            WindowInfo info;
            wchar_t name[256] = {};
            GetClassNameW(window, name, 256);
            info.className = name;
            DWORD pid = 0;
            GetWindowThreadProcessId(window, &pid);
            info.program = ProgramOf(pid, info.xaml, info.webView);
            found[window] = info;
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&windows));
    return windows;
}

// A blur kernel as DWM draws it: rows and first tap row (offset along its
// axis, weight). A kernel of more than eight rows uploads all 128 and keeps
// its row count in row 0's fourth component. Its strength (sigma, see
// SigmaOfRows) is what the lens is given.
struct Signature {
    uint32_t rows;
    long long offset; // in ten-thousandths of a texel
    long long weight; // in ten-thousandths
    long long sigma;  // in thousandths of a texel; 0 if not a Gaussian's
    bool operator<(const Signature& other) const {
        return std::tie(rows, offset, weight) < std::tie(other.rows, other.offset, other.weight);
    }
};

std::optional<Signature> SignatureOf(const WatchEntry& entry) {
    if (entry.kind != WatchKind::KernelConstants) return std::nullopt;
    const float* row0 = entry.values;
    if (row0[0] != 0.0f && row0[1] != 0.0f) return std::nullopt;
    uint32_t rows = entry.count;
    if (rows == 128) std::memcpy(&rows, &row0[3], sizeof(rows));
    const float sigma = SigmaOfRows(row0[0] + row0[1], row0[4] + row0[5]);
    return Signature{rows, std::llround((row0[0] + row0[1]) * 10000.0), std::llround(row0[2] * 10000.0),
                     std::llround(sigma * 1000.0)};
}

std::wstring Describe(const Signature& s) {
    wchar_t text[96];
    std::swprintf(text, std::size(text), L"%u,%.4f,%.4f sigma %.3f", s.rows, s.offset / 1e4, s.weight / 1e4,
                  s.sigma / 1e3);
    return text;
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::wstring symbolFolder;
    for (int i = 1; i < argc; ++i) {
        if (std::wcscmp(argv[i], L"--symbols") == 0 && i + 1 < argc) symbolFolder = argv[++i];
    }
    if (symbolFolder.empty()) {
        std::wprintf(L"Usage: lumen_dwm_survey --symbols <folder>\n");
        return 2;
    }
    std::wstring error;
    Check(IsElevated() && EnableDebugPrivilege(), L"elevated, debug privilege on");
    if (g_failures) return 1;
    const std::wstring folder = SecureDataFolder(error);
    Check(!folder.empty(), L"data folder " + folder + L" " + error);
    const std::wstring dwmcorePath = SystemPath(L"dwmcore.dll");
    const auto symbols = Symbols::Load(dwmcorePath, symbolFolder, error);
    Check(symbols != nullptr, L"dwmcore symbols loaded " + error);
    if (!symbols) return 1;

    // Three watches: the bodies DWM links, the blur strengths it sets, and
    // the constants of every kernel it draws.
    Handshake handshake;
    Check(ReadExpectedModules(handshake, error), L"builds read " + error);
    struct Spec {
        WatchKind kind;
        const char* table;
        const char* function;
    };
    const Spec specs[] = {
        {WatchKind::KernelBody, "??_7CCustomKernelEffect@@6BICompiledEffect@Composition@UI@Windows@@@",
         "?GetSubgraphShaderLinkingBody@CCustomKernelEffect@@UEBA?AUShaderLinkingBody@@I@Z"},
        {WatchKind::BlurSetProperty, "??_7CGaussianBlurEffect@@6B@",
         "?SetProperty@CGaussianBlurEffect@@MEAAJIW4DCOMPOSITION_EXPRESSION_TYPE@@PEBX@Z"},
        {WatchKind::KernelConstants,
         "??_7CCustomKernelEffect@@6B?$CMILRefCountBaseT@UIEffectInstance@Composition@UI@Windows@@VCMilObjectDeleter@@@@@",
         "?FillConstantBuffer@CCustomKernelEffect@@UEBAXIIPEAX@Z"},
    };
    int w = 0;
    for (const Spec& spec : specs) {
        const auto table = symbols->Rva(spec.table);
        const auto function = symbols->Rva(spec.function);
        const auto slot = table && function ? FindSlot(dwmcorePath, *table, *function,
                                                       std::min<uint32_t>(symbols->SizeAt(*table) / 8, kSlotsPerProbe))
                                            : std::nullopt;
        Check(slot.has_value(), L"found " + std::wstring(spec.function, spec.function + std::strlen(spec.function)) +
                                    L", entry " + std::to_wstring(slot.value_or(0)));
        handshake.watches[w++] = {spec.kind, table.value_or(0), slot.value_or(0), function.value_or(0)};
    }
    handshake.mode = Mode::Probe;

    const std::wstring module = InstallModule(OwnFolder() + L"\\lumen-dwm.dll", folder, error);
    Check(!module.empty(), L"module installed " + error);
    const uintptr_t watchOffset = ExportOffset(module, kWatchExport);
    Check(watchOffset != 0, L"the module exports its watch data");
    const DWORD dwm = FindDwm();
    Check(dwm != 0, L"found dwm.exe");
    if (g_failures) return 1;
    std::wprintf(L"Lumen Glass is %ls\n", FindController() ? L"running" : L"not running");

    UniqueHandle menuThread(CreateThread(nullptr, 0, MenuOwnerThread, nullptr, 0, nullptr));
    Sleep(500);
    const HWND menuOwner = FindWindowW(L"LumenGlass.SurveyMenuOwner", nullptr);

    const LoadOutcome outcome = LoadAndStart(dwm, module, handshake);
    Check(outcome.Ok(), L"watches on: " + Describe(outcome));
    if (!outcome.Ok()) return 1;
    const uintptr_t remoteWatch = FindRemoteModule(dwm, module) + watchOffset;

    const std::vector<Surface> surfaces = {
        {L"nothing open", [] {}, [] {}},
        {L"Start", [] { Key({VK_LWIN}); }, [] { Key({VK_ESCAPE}); }},
        {L"quick settings", [] { Key({VK_LWIN, 'A'}); }, [] { Key({VK_ESCAPE}); }},
        {L"notification center", [] { Key({VK_LWIN, 'N'}); }, [] { Key({VK_ESCAPE}); }},
        {L"Search", [] { Key({VK_LWIN, 'S'}); }, [] { Key({VK_ESCAPE}); }},
        {L"Widgets", [] { Key({VK_LWIN, 'W'}); }, [] { Key({VK_ESCAPE}); }},
        {L"volume pop-up", [] { Key({VK_VOLUME_UP}); Sleep(300); Key({VK_VOLUME_DOWN}); }, [] {}},
        {L"window previews (Win+T)", [] { Key({VK_LWIN, 'T'}); }, [] { Key({VK_ESCAPE}); }},
        {L"jump list (Win+Alt+1)", [] { Key({VK_LWIN, VK_MENU, '1'}); }, [] { Key({VK_ESCAPE}); }},
        {L"Alt+Tab", [] { Hold(VK_MENU, true); Key({VK_TAB}); },
         [] { Key({VK_ESCAPE}); Hold(VK_MENU, false); }},
        {L"Task View", [] { Key({VK_LWIN, VK_TAB}); }, [] { Key({VK_ESCAPE}); }},
        {L"Win+X menu", [] { Key({VK_LWIN, 'X'}); }, [] { Key({VK_ESCAPE}); }},
        {L"classic context menu", [menuOwner] { if (menuOwner) PostMessageW(menuOwner, kShowMenu, 0, 0); },
         [menuOwner] { if (menuOwner) PostMessageW(menuOwner, kCloseMenu, 0, 0); }},
    };

    // Signature -> the surfaces it was drawn for, and how often.
    std::map<Signature, std::map<std::wstring, int>> seen;
    auto log = std::make_unique<WatchLog>();
    for (const Surface& surface : surfaces) {
        const auto before = VisibleWindows();
        long start = 0;
        ReadRemote(dwm, remoteWatch, start);
        surface.open();
        Sleep(2500);
        const auto during = VisibleWindows();
        surface.close();
        Sleep(1500);
        Check(ReadRemote(dwm, remoteWatch, *log), std::wstring(L"surface: ") + surface.name);

        for (const auto& [window, info] : during) {
            if (before.count(window)) continue;
            std::wprintf(L"      new window %-40ls %-34ls%ls%ls\n", info.className.c_str(), info.program.c_str(),
                         info.xaml ? L" XAML" : L"", info.webView ? L" WebView2" : L"");
        }
        const long end = log->written;
        if (end - start > static_cast<long>(kWatchEntries)) {
            std::wprintf(L"      (%ld calls logged: the ring kept the last %u)\n", end - start, kWatchEntries);
        }
        std::map<Signature, int> kernels;
        std::set<std::wstring> blurs;
        for (long i = std::max(start, end - static_cast<long>(kWatchEntries)); i < end; ++i) {
            const WatchEntry& e = log->entries[i % kWatchEntries];
            if (const auto signature = SignatureOf(e)) ++kernels[*signature];
            if (e.kind == WatchKind::BlurSetProperty && e.argument == 0) {
                wchar_t text[32];
                std::swprintf(text, std::size(text), L"%.2f", e.values[0]);
                blurs.insert(text);
            }
        }
        for (const auto& [signature, count] : kernels) {
            std::wprintf(L"      kernel %-42ls drawn %d times\n", Describe(signature).c_str(), count);
            seen[signature][surface.name] += count;
        }
        std::wstring strengths;
        for (const std::wstring& b : blurs) strengths += L" " + b;
        if (!strengths.empty()) std::wprintf(L"      blur strengths set:%ls\n", strengths.c_str());
    }

    std::wprintf(L"\nKernels by surface (rows,offset,weight: surfaces)\n");
    for (const auto& [signature, where] : seen) {
        std::wstring list;
        for (const auto& [name, count] : where) list += (list.empty() ? L"" : L", ") + name;
        std::wprintf(L"  %-42ls %ls\n", Describe(signature).c_str(), list.c_str());
    }

    handshake.mode = Mode::Unprobe;
    Check(LoadAndStart(dwm, module, handshake).Ok(), L"watches off");
    if (menuOwner) PostMessageW(menuOwner, WM_CLOSE, 0, 0);
    std::wprintf(L"\n");
    UniqueHandle process(OpenProcess(PROCESS_TERMINATE, FALSE, dwm));
    Check(process && TerminateProcess(process.Get(), 1), L"restarted DWM to unload the module");
    std::wprintf(L"\n%ls: %d failure(s)\n", g_failures ? L"FAILED" : L"PASSED", g_failures);
    return g_failures ? 1 : 0;
}
