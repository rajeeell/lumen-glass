// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// The lens trial (docs/DWM.md): turns the lens kernel on inside DWM and takes
// screenshots of the taskbar, Start and quick settings (with --all, of the
// shell's other surfaces too) before and after. Run it elevated, with Lumen
// Glass running and nothing unsaved open. It restarts DWM twice: once so that
// DWM links its blur shaders again with the lens in place, and once at the
// end to leave DWM as it was.
//
//   lumen_dwm_lens --symbols <folder with dwmcore.pdb> --taps <rows>,<offset>,<weight> [--taps ...]
//                  [--band <texels>] [--bend <texels>] [--radius <texels>] [--inset <texels>]
//                  [--dispersion <0..0.99>] [--debug 1|2] [--all]
//
// --taps names a blur kernel for the lens by its first tap row, as
// lumen_dwm_probe --watch or lumen_dwm_survey prints it: up to four, such as
// the taskbar's (seven rows), the shell acrylic's (nine) and Widgets'.
// lumen-dwm.dll must be in the same folder; the screenshots are written there.
//
// It also measures what DWM spends on the GPU and CPU while the pattern moves
// behind the taskbar and an open Start, without the lens and with it.

#include <windows.h>
#include <pdh.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cwchar>
#include <memory>
#include <optional>
#include <string>
#include <type_traits>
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

// Saves the whole screen as a 24-bit BMP.
bool Screenshot(const std::wstring& path) {
    const int x = GetSystemMetrics(SM_XVIRTUALSCREEN);
    const int y = GetSystemMetrics(SM_YVIRTUALSCREEN);
    const int width = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    const int height = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    HDC screen = GetDC(nullptr);
    HDC memory = CreateCompatibleDC(screen);
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = height; // bottom-up, as BMP files are
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 24;
    info.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP bitmap = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    bool ok = false;
    if (bitmap) {
        HGDIOBJ old = SelectObject(memory, bitmap);
        ok = BitBlt(memory, 0, 0, width, height, screen, x, y, SRCCOPY | CAPTUREBLT) != FALSE;
        GdiFlush();
        SelectObject(memory, old);
        const DWORD stride = ((static_cast<DWORD>(width) * 3 + 3) & ~3u);
        const DWORD imageBytes = stride * static_cast<DWORD>(height);
        BITMAPFILEHEADER file{};
        file.bfType = 0x4D42; // "BM"
        file.bfOffBits = sizeof(file) + sizeof(info.bmiHeader);
        file.bfSize = file.bfOffBits + imageBytes;
        info.bmiHeader.biSizeImage = imageBytes;
        if (ok) {
            UniqueHandle out(CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr));
            DWORD written = 0;
            ok = out.Get() != INVALID_HANDLE_VALUE && WriteFile(out.Get(), &file, sizeof(file), &written, nullptr) &&
                 WriteFile(out.Get(), &info.bmiHeader, sizeof(info.bmiHeader), &written, nullptr) &&
                 WriteFile(out.Get(), bits, imageBytes, &written, nullptr);
        }
        DeleteObject(bitmap);
    }
    DeleteDC(memory);
    ReleaseDC(nullptr, screen);
    return ok;
}

// Makes the pattern the foreground window. Windows hides the taskbar while a
// full-screen window is in front, and the window in front when the tool
// starts may be one; the pattern is a pixel short of full-screen. The tool
// is not in front, so it borrows the foreground thread's input to be let.
void FrontPattern(HWND pattern) {
    if (!pattern) return;
    const DWORD front = GetWindowThreadProcessId(GetForegroundWindow(), nullptr);
    const DWORD own = GetCurrentThreadId();
    const bool attached = front && front != own && AttachThreadInput(own, front, TRUE);
    SetForegroundWindow(pattern);
    if (attached) AttachThreadInput(own, front, FALSE);
    Sleep(1500); // the taskbar comes back
}

// The shell's surfaces, each opened with its keys and saved in a screenshot
// of its own, <prefix>-<name>.bmp. --all adds those beyond the taskbar, Start
// and quick settings (see docs/SURFACES.md).
struct Shot {
    const wchar_t* name;
    std::initializer_list<WORD> keys; // none: the taskbar as it is
    bool more;                        // shot only with --all
};
const Shot kShots[] = {
    {L"taskbar", {}, false},
    {L"start", {VK_LWIN}, false},
    {L"quick", {VK_LWIN, 'A'}, false},
    {L"notifications", {VK_LWIN, 'N'}, true},
    {L"search", {VK_LWIN, 'S'}, true},
    {L"volume", {VK_VOLUME_UP}, true}, // then down again
    {L"winx", {VK_LWIN, 'X'}, true},
    {L"jumplist", {VK_LWIN, VK_MENU, '1'}, true},
    {L"previews", {VK_LWIN, 'T'}, true},
    {L"alttab", {VK_TAB}, true}, // with Alt held
    {L"taskview", {VK_LWIN, VK_TAB}, true},
    {L"widgets", {VK_LWIN, 'W'}, true},
};

void ShootSurfaces(const std::wstring& folder, const wchar_t* prefix, HWND pattern, bool all) {
    const std::wstring base = folder + L"\\" + prefix;
    for (const Shot& shot : kShots) {
        if (shot.more && !all) continue;
        FrontPattern(pattern);
        const bool open = shot.keys.size() != 0;
        const bool altTab = std::wcscmp(shot.name, L"alttab") == 0;
        if (altTab) Hold(VK_MENU, true);
        if (open) {
            Key(shot.keys);
            Sleep(2500);
        }
        Check(Screenshot(base + L"-" + shot.name + L".bmp"), std::wstring(prefix) + L": " + shot.name);
        if (std::wcscmp(shot.name, L"volume") == 0) {
            Key({VK_VOLUME_DOWN});
        } else if (open) {
            Key({VK_ESCAPE});
        }
        if (altTab) Hold(VK_MENU, false);
        if (open) Sleep(1500);
    }
}

float NumberAfter(int& i, int argc, wchar_t** argv) { return i + 1 < argc ? std::wcstof(argv[++i], nullptr) : 0.0f; }

// While set, the pattern moves (see MeasureCost): its stripes left and its
// lines down, a few pixels every timer tick.
std::atomic<bool> g_animate{false};
std::atomic<int> g_scroll{0};

// A full-screen pattern of coloured stripes and a grid behind the shell, so
// that bending shows as kinks in straight lines.
LRESULT CALLBACK PatternProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_PAINT) {
        PAINTSTRUCT paint{};
        HDC dc = BeginPaint(window, &paint);
        RECT client{};
        GetClientRect(window, &client);
        FillRect(dc, &client, static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH)));
        const COLORREF colours[] = {RGB(230, 40, 40), RGB(250, 180, 0), RGB(40, 170, 60),
                                    RGB(20, 120, 230), RGB(140, 50, 200), RGB(20, 20, 20)};
        const int scroll = g_scroll.load();
        const int period = 48 * static_cast<int>(std::size(colours));
        for (int x = -(scroll % period), i = 0; x < client.right; x += 48, ++i) {
            HBRUSH brush = CreateSolidBrush(colours[i % std::size(colours)]);
            RECT stripe{x, 0, x + 24, client.bottom};
            FillRect(dc, &stripe, brush);
            DeleteObject(brush);
        }
        for (int y = scroll % 32; y < client.bottom; y += 32) {
            RECT line{0, y, client.right, y + 3};
            FillRect(dc, &line, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
        }
        EndPaint(window, &paint);
        return 0;
    }
    if (message == WM_TIMER) {
        if (g_animate) {
            g_scroll += 3;
            InvalidateRect(window, nullptr, FALSE);
        }
        return 0;
    }
    if (message == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

// Puts the pattern above every ordinary window without activating it: in the
// topmost band and straight back out, which leaves it first below that band
// (and so below the taskbar).
void RaisePattern(HWND window) {
    const UINT flags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE;
    SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, flags);
    SetWindowPos(window, HWND_NOTOPMOST, 0, 0, 0, 0, flags);
}

DWORD WINAPI PatternThread(void*) {
    WNDCLASSW type{};
    type.lpfnWndProc = PatternProc;
    type.hInstance = GetModuleHandleW(nullptr);
    type.lpszClassName = L"LumenGlass.LensPattern";
    type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&type);
    // One pixel short of the screen: an active window that
    // covers it all counts as full-screen, and Windows hides the taskbar. It
    // is made active only to shoot the taskbar (FrontPattern).
    HWND window = CreateWindowExW(WS_EX_TOOLWINDOW, type.lpszClassName, L"Lens pattern", WS_POPUP,
                                  GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN),
                                  GetSystemMetrics(SM_CXVIRTUALSCREEN), GetSystemMetrics(SM_CYVIRTUALSCREEN) - 1,
                                  nullptr, nullptr, type.hInstance, nullptr);
    if (!window) return 1;
    ShowWindow(window, SW_SHOWNOACTIVATE);
    RaisePattern(window);
    SetTimer(window, 1, 15, nullptr); // moves the pattern only while g_animate is set
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) DispatchMessageW(&message);
    return 0;
}

// What DWM spent while the pattern moved behind the taskbar and an open
// Start, so that DWM blurred anew every frame: its time on the GPU's 3D
// engines, from their running time and, as a check on that, the average of
// their utilization; and its CPU time. Each is a percentage of the time
// measured (of one engine, of one core). Negative if it could not be read.
struct Cost {
    double gpu = -1;
    double utilization = -1;
    double cpu = -1;
};

// Sums a GPU Engine counter over the 3D engines of one process: instances
// pid_<pid>_..._engtype_3D, and High Priority 3D, which DWM draws on.
template <typename Item, typename Read>
bool SumEngines(PDH_HCOUNTER counter, DWORD pid, Read read, double& sum) {
    const std::wstring prefix = L"pid_" + std::to_wstring(pid) + L"_";
    DWORD size = 0;
    DWORD count = 0;
    read(counter, &size, &count, static_cast<Item*>(nullptr));
    if (size == 0) return false;
    std::vector<BYTE> buffer(size);
    auto* items = reinterpret_cast<Item*>(buffer.data());
    if (read(counter, &size, &count, items) != ERROR_SUCCESS) return false;
    sum = 0;
    for (DWORD i = 0; i < count; ++i) {
        const std::wstring name = items[i].szName;
        if (name.rfind(prefix, 0) != 0 || name.find(L"3D", name.find(L"engtype_")) == std::wstring::npos) continue;
        if constexpr (std::is_same_v<Item, PDH_RAW_COUNTER_ITEM_W>) {
            sum += static_cast<double>(items[i].RawValue.FirstValue);
        } else {
            sum += items[i].FmtValue.doubleValue;
        }
    }
    return true;
}

Cost MeasureCost(DWORD dwm, HWND pattern, int seconds) {
    Cost cost;
    PDH_HQUERY query = nullptr;
    if (PdhOpenQueryW(nullptr, 0, &query) != ERROR_SUCCESS) return cost;
    PDH_HCOUNTER running = nullptr;
    PDH_HCOUNTER utilization = nullptr;
    const bool counters = PdhAddEnglishCounterW(query, L"\\GPU Engine(*)\\Running Time", 0, &running) == ERROR_SUCCESS &&
                          PdhAddEnglishCounterW(query, L"\\GPU Engine(*)\\Utilization Percentage", 0, &utilization) ==
                              ERROR_SUCCESS;
    UniqueHandle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, dwm));
    const auto cpuTime = [&]() -> double {
        FILETIME created{}, exited{}, kernel{}, user{};
        if (!process || !GetProcessTimes(process.Get(), &created, &exited, &kernel, &user)) return -1;
        const auto ticks = [](FILETIME t) { return (static_cast<ULONGLONG>(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
        return static_cast<double>(ticks(kernel) + ticks(user));
    };
    const auto readRaw = [](PDH_HCOUNTER c, DWORD* size, DWORD* count, PDH_RAW_COUNTER_ITEM_W* items) {
        return PdhGetRawCounterArrayW(c, size, count, items);
    };
    const auto readFormatted = [](PDH_HCOUNTER c, DWORD* size, DWORD* count, PDH_FMT_COUNTERVALUE_ITEM_W* items) {
        return PdhGetFormattedCounterArrayW(c, PDH_FMT_DOUBLE, size, count, items);
    };

    FrontPattern(pattern);
    Key({VK_LWIN});
    Sleep(2500);
    g_animate = true;
    Sleep(1000);
    double runningBefore = 0;
    double runningAfter = 0;
    double utilizationSum = 0;
    int utilizationSamples = 0;
    PdhCollectQueryData(query);
    const bool first = counters && SumEngines<PDH_RAW_COUNTER_ITEM_W>(running, dwm, readRaw, runningBefore);
    const double cpuBefore = cpuTime();
    const ULONGLONG start = GetTickCount64();
    for (int i = 0; i < seconds; ++i) {
        Sleep(1000);
        PdhCollectQueryData(query);
        double sample = 0;
        if (counters && SumEngines<PDH_FMT_COUNTERVALUE_ITEM_W>(utilization, dwm, readFormatted, sample)) {
            utilizationSum += sample;
            ++utilizationSamples;
        }
    }
    const bool last = counters && SumEngines<PDH_RAW_COUNTER_ITEM_W>(running, dwm, readRaw, runningAfter);
    const double cpuAfter = cpuTime();
    const double elapsed = static_cast<double>(GetTickCount64() - start) * 10000.0; // in 100 ns
    g_animate = false;
    Key({VK_ESCAPE});
    Sleep(1500);
    PdhCloseQuery(query);
    // Running Time counts in 100 ns, as FILETIME does.
    if (first && last && elapsed > 0) cost.gpu = 100.0 * (runningAfter - runningBefore) / elapsed;
    if (utilizationSamples > 0) cost.utilization = utilizationSum / utilizationSamples;
    if (cpuBefore >= 0 && cpuAfter >= 0 && elapsed > 0) cost.cpu = 100.0 * (cpuAfter - cpuBefore) / elapsed;
    return cost;
}

std::wstring Describe(const Cost& cost) {
    wchar_t text[160];
    std::swprintf(text, std::size(text), L"GPU %.2f%% (utilization %.2f%%), CPU %.2f%%", cost.gpu, cost.utilization,
                  cost.cpu);
    return text;
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    // In physical pixels: scaled for DPI, the pattern a pixel short of the
    // screen can round up to all of it, which Windows takes for full-screen.
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    std::wstring symbolFolder;
    Lens lens;
    lens.band = 16.0f;
    lens.bend = 10.0f;
    lens.radius = 8.0f;
    lens.dispersion = 0.3f;
    int kernels = 0;
    bool all = false;
    for (int i = 1; i < argc; ++i) {
        if (std::wcscmp(argv[i], L"--symbols") == 0 && i + 1 < argc) symbolFolder = argv[++i];
        if (std::wcscmp(argv[i], L"--taps") == 0 && i + 1 < argc && kernels < kLensKernels) {
            LensKernel& kernel = lens.kernels[kernels++];
            swscanf_s(argv[++i], L"%u,%f,%f", &kernel.rows, &kernel.offset, &kernel.weight);
        }
        if (std::wcscmp(argv[i], L"--band") == 0) lens.band = NumberAfter(i, argc, argv);
        if (std::wcscmp(argv[i], L"--bend") == 0) lens.bend = NumberAfter(i, argc, argv);
        if (std::wcscmp(argv[i], L"--radius") == 0) lens.radius = NumberAfter(i, argc, argv);
        if (std::wcscmp(argv[i], L"--inset") == 0) lens.inset = NumberAfter(i, argc, argv);
        if (std::wcscmp(argv[i], L"--dispersion") == 0) lens.dispersion = NumberAfter(i, argc, argv);
        if (std::wcscmp(argv[i], L"--debug") == 0) lens.debug = NumberAfter(i, argc, argv);
        if (std::wcscmp(argv[i], L"--all") == 0) all = true;
    }
    if (symbolFolder.empty() || kernels == 0) {
        std::wprintf(L"Usage: lumen_dwm_lens --symbols <folder> --taps <rows>,<offset>,<weight> [--taps ...]"
                     L" [--band n] [--bend n] [--radius n] [--inset n] [--dispersion n] [--debug 1|2] [--all]\n");
        return 2;
    }
    for (const LensKernel& kernel : lens.kernels) {
        if (!kernel.rows) continue;
        std::wprintf(L"lens kernel: %u rows, first row %.4f / %.4f\n", kernel.rows, kernel.offset, kernel.weight);
    }
    std::wprintf(L"lens: band %.1f, bend %.1f, radius %.1f, inset %.1f texels, dispersion %.2f%ls\n",
                 lens.band, lens.bend, lens.radius, lens.inset, lens.dispersion,
                 lens.debug == 1 ? L"; showing the mapping" : lens.debug == 2 ? L"; taps spread four times" : L"");
    // Screenshots: <shot>-before-*.bmp, then <shot>-*.bmp with the lens on.
    const std::wstring prefix = lens.debug == 1 ? L"debug" : lens.debug == 2 ? L"spread" : L"lens";

    std::wstring error;
    Check(IsElevated() && EnableDebugPrivilege(), L"elevated, debug privilege on");
    if (g_failures) return 1;
    const std::wstring folder = SecureDataFolder(error);
    Check(!folder.empty(), L"data folder " + folder + L" " + error);
    const std::wstring dwmcorePath = SystemPath(L"dwmcore.dll");
    const auto symbols = Symbols::Load(dwmcorePath, symbolFolder, error);
    Check(symbols != nullptr, L"dwmcore symbols loaded " + error);
    if (!symbols) return 1;

    Handshake handshake;
    Check(ReadExpectedModules(handshake, error), L"builds read " + error);
    const auto table = symbols->Rva("??_7CCustomKernelEffect@@6BICompiledEffect@Composition@UI@Windows@@@");
    const auto function = symbols->Rva("?GetSubgraphShaderLinkingBody@CCustomKernelEffect@@UEBA?AUShaderLinkingBody@@I@Z");
    const auto slot = table && function ? FindSlot(dwmcorePath, *table, *function,
                                                   std::min<uint32_t>(symbols->SizeAt(*table) / 8, kSlotsPerProbe))
                                        : std::nullopt;
    Check(slot.has_value(), L"found CCustomKernelEffect::GetSubgraphShaderLinkingBody, entry " +
                                std::to_wstring(slot.value_or(0)));
    // The lens kernels stand in for DWM's seven-tap and Max kernels only; with
    // other taps (development checks such as --debug 2) the constants alone
    // change.
    bool swapsKernel = false;
    for (const LensKernel& kernel : lens.kernels) {
        swapsKernel |= kernel.rows == 7 || (kernel.rows >= 9 && kernel.rows <= kLensMaxRows);
    }
    if (swapsKernel) {
        handshake.watches[0] = {WatchKind::KernelLens, table.value_or(0), slot.value_or(0), function.value_or(0)};
    }
    const auto instanceTable = symbols->Rva(
        "??_7CCustomKernelEffect@@6B?$CMILRefCountBaseT@UIEffectInstance@Composition@UI@Windows@@VCMilObjectDeleter@@@@@");
    const auto fill = symbols->Rva("?FillConstantBuffer@CCustomKernelEffect@@UEBAXIIPEAX@Z");
    const auto fillSlot =
        instanceTable && fill
            ? FindSlot(dwmcorePath, *instanceTable, *fill,
                       std::min<uint32_t>(symbols->SizeAt(*instanceTable) / 8, kSlotsPerProbe))
            : std::nullopt;
    Check(fillSlot.has_value(),
          L"found CCustomKernelEffect::FillConstantBuffer, entry " + std::to_wstring(fillSlot.value_or(0)));
    handshake.watches[1] = {WatchKind::KernelConstants, instanceTable.value_or(0), fillSlot.value_or(0),
                            fill.value_or(0)};
    const auto caches = symbols->Rva(
        "?s_rgspCache@CCustomKernelEffect@@0PAV?$unique_ptr@VCShaderCache@@U?$default_delete@VCShaderCache@@@std@@@std@@A");
    Check(caches.has_value(), L"found CCustomKernelEffect::s_rgspCache");
    lens.caches = caches.value_or(0);
    handshake.lens = lens;
    handshake.mode = Mode::Probe;

    const std::wstring own = OwnFolder();
    const std::wstring module = InstallModule(own + L"\\lumen-dwm.dll", folder, error);
    Check(!module.empty(), L"module installed " + error);
    const uintptr_t watchOffset = ExportOffset(module, kWatchExport);
    Check(watchOffset != 0, L"the module exports its watch data");
    Check(FindController() != nullptr, L"Lumen Glass is running (its glass is on screen)");
    if (g_failures) return 1;

    UniqueHandle patternThread(CreateThread(nullptr, 0, PatternThread, nullptr, 0, nullptr));
    Sleep(1500);
    const HWND pattern = FindWindowW(L"LumenGlass.LensPattern", nullptr);
    Check(pattern != nullptr, L"test pattern on screen");
    ShootSurfaces(own, (prefix + L"-before").c_str(), pattern, all);
    // What DWM spends without the lens, and further down with it, the same
    // way: the measurement is skipped for the development checks.
    const bool measure = lens.debug == 0.0f;
    Cost before;
    if (measure) {
        before = MeasureCost(FindDwm(), pattern, 10);
        Check(before.gpu >= 0 && before.cpu >= 0, L"cost without the lens: " + Describe(before));
    }

    // Restart DWM and put the lens in before DWM links its blur shaders again.
    const DWORD old = FindDwm();
    {
        UniqueHandle process(OpenProcess(PROCESS_TERMINATE, FALSE, old));
        Check(process && TerminateProcess(process.Get(), 1), L"restarted DWM");
    }
    DWORD dwm = 0;
    const ULONGLONG start = GetTickCount64();
    while (GetTickCount64() - start < 30000) {
        const DWORD pid = FindDwm();
        if (pid && pid != old && FindRemoteModule(pid, L"dwmcore.dll")) {
            dwm = pid;
            break;
        }
        Sleep(10);
    }
    Check(dwm != 0, L"new DWM up in " + std::to_wstring(GetTickCount64() - start) + L" ms");
    if (!dwm) return 1;
    const LoadOutcome outcome = LoadAndStart(dwm, module, handshake);
    Check(outcome.Ok(), L"lens on: " + Describe(outcome) + L", " + std::to_wstring(GetTickCount64() - start) +
                            L" ms after the restart");
    const uintptr_t remoteWatch = FindRemoteModule(dwm, module) + watchOffset;
    if (!outcome.Ok()) {
        // The module stays in, inert: it says which check refused.
        uint32_t head[4] = {};
        ReadRemote(dwm, remoteWatch, head);
        const uintptr_t dwmcore = FindRemoteModule(dwm, L"dwmcore.dll");
        MEMORY_BASIC_INFORMATION info{};
        UniqueHandle process(OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, dwm));
        if (process) VirtualQueryEx(process.Get(), reinterpret_cast<void*>(dwmcore + lens.caches), &info, sizeof(info));
        std::wprintf(L"refused: reason 0x%X; cache table at +%X: protect 0x%lX, type 0x%lX, region +%llX size %llX\n",
                     head[3], lens.caches, info.Protect, info.Type,
                     static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(info.BaseAddress) - dwmcore),
                     static_cast<unsigned long long>(info.RegionSize));
        return 1;
    }

    Sleep(8000);
    if (pattern) {
        RaisePattern(pattern);
        Sleep(500);
    }
    long settled = 0;
    ReadRemote(dwm, remoteWatch, settled);
    ShootSurfaces(own, prefix.c_str(), pattern, all);
    long shot = 0;
    ReadRemote(dwm, remoteWatch, shot);

    auto log = std::make_unique<WatchLog>();
    Check(ReadRemote(dwm, remoteWatch, *log), L"read the watch log");
    PrintWatchLog(*log, {0, static_cast<uint32_t>(settled), static_cast<uint32_t>(shot)},
                  {L"after the restart", L"taskbar, Start, quick settings"});
    std::wprintf(L"\nwatches active: %u\n", log->active);
    if (log->linkText[0]) std::wprintf(L"last linker error:\n%.2048hs\n", log->linkText);
    // Constants are as many rows as the kernel has, up to eight; a kernel of
    // more uploads all 128. The first row tells kernels of as many rows apart.
    for (const LensKernel& kernel : lens.kernels) {
        if (!kernel.rows) continue;
        const uint32_t uploaded = kernel.rows <= 8 ? kernel.rows : 128;
        uint32_t marked = 0;
        for (uint32_t i = 0; i < std::min<uint32_t>(static_cast<uint32_t>(log->written), kWatchEntries); ++i) {
            const WatchEntry& e = log->entries[i];
            const float offset = e.values[0] + e.values[1];
            if (e.kind == WatchKind::KernelConstants && (e.argument & kLensMarked) && e.count == uploaded &&
                std::fabs(offset - kernel.offset) < 1e-3f && std::fabs(e.values[2] - kernel.weight) < 1e-3f) {
                ++marked;
            }
        }
        wchar_t name[64];
        std::swprintf(name, std::size(name), L"%u,%.4f,%.4f", kernel.rows, kernel.offset, kernel.weight);
        Check(marked > 0, L"the lens went into the constants of blur kernel " + std::wstring(name) + L" " +
                              std::to_wstring(marked) + L" times");
    }
    if (swapsKernel) Check((log->retired & kCacheRetired) != 0, L"retired " + std::to_wstring(log->retired & ~kCacheRetired) +
                                                   L" shaders DWM linked before the lens was in");
    // After the log is read: ten seconds of frames would fill its ring.
    if (measure) {
        const Cost with = MeasureCost(dwm, pattern, 10);
        Check(with.gpu >= 0 && with.cpu >= 0, L"cost with the lens: " + Describe(with));
        std::wprintf(L"the lens's cost: GPU %+.2f points, CPU %+.2f points\n", with.gpu - before.gpu,
                     with.cpu - before.cpu);
    }

    handshake.mode = Mode::Unprobe;
    Check(LoadAndStart(dwm, module, handshake).Ok(), L"lens hook off");
    std::wprintf(L"\n");
    UniqueHandle process(OpenProcess(PROCESS_TERMINATE, FALSE, dwm));
    Check(process && TerminateProcess(process.Get(), 1), L"restarted DWM to unload the module");
    if (pattern) PostMessageW(pattern, WM_CLOSE, 0, 0);
    WaitForSingleObject(patternThread.Get(), 5000);
    std::wprintf(L"\n%ls: %d failure(s)\n", g_failures ? L"FAILED" : L"PASSED", g_failures);
    return g_failures ? 1 : 0;
}
