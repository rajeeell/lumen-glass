// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// lumen-dwm.dll: Lumen Glass's renderer inside dwm.exe (see docs/DWM.md).
//
// The module checks that the DLLs loaded in DWM are exactly the builds the
// host prepared for. On request it runs the probe, a development tool that
// counts calls through some of dwmcore.dll's function tables without changing
// what they do and logs what some known functions return, and the lens trial,
// which puts the lens kernel into DWM's blur (see handshake.h). DllMain does
// nothing, so loading it is harmless; the work happens in LumenDwmStart,
// which the host runs on a thread of its own. The module is never unloaded:
// DWM threads may be running its stubs and hooks, so when it is not wanted it
// stays inert.

#include <windows.h>
#include <intrin.h>
#include <psapi.h>
#include <d3dcompiler.h>
#include <d3d11shader.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <span>

#include "core/pe_identity.h"
#include "dwm/handshake.h"
#include "lens_kernel.h" // kLensLibrary, compiled from shaders/lens_kernel.hlsl by the build

using lumen::dwm::ExpectedModule;
using lumen::dwm::Handshake;
using lumen::dwm::kMaxProbes;
using lumen::dwm::kProbeSlots;
using lumen::dwm::kSlotsPerProbe;
using lumen::dwm::Mode;
using lumen::dwm::ProbeData;
using lumen::dwm::StartResult;

using lumen::dwm::kKernelCaches;
using lumen::dwm::kMaxWatches;
using lumen::dwm::kWatchEntries;
using lumen::dwm::Watch;
using lumen::dwm::WatchEntry;
using lumen::dwm::WatchKind;
using lumen::dwm::WatchLog;

// Read by the host; written by the stubs and by the code below.
extern "C" ProbeData g_lumenProbe = {};
extern "C" WatchLog g_lumenWatch = {};

// The stubs, from probe_stubs.asm. Taking their addresses here also marks
// them as valid targets for Control Flow Guard, which DWM's calls check.
#define LUMEN_STUB(n) extern "C" void lumen_stub_##n();
#define LUMEN_STUB16(h)                                                                                         \
    LUMEN_STUB(h##0) LUMEN_STUB(h##1) LUMEN_STUB(h##2) LUMEN_STUB(h##3) LUMEN_STUB(h##4) LUMEN_STUB(h##5)       \
    LUMEN_STUB(h##6) LUMEN_STUB(h##7) LUMEN_STUB(h##8) LUMEN_STUB(h##9) LUMEN_STUB(h##A) LUMEN_STUB(h##B)       \
    LUMEN_STUB(h##C) LUMEN_STUB(h##D) LUMEN_STUB(h##E) LUMEN_STUB(h##F)
LUMEN_STUB16(0) LUMEN_STUB16(1) LUMEN_STUB16(2) LUMEN_STUB16(3) LUMEN_STUB16(4) LUMEN_STUB16(5) LUMEN_STUB16(6)
LUMEN_STUB16(7) LUMEN_STUB16(8) LUMEN_STUB16(9) LUMEN_STUB16(A) LUMEN_STUB16(B) LUMEN_STUB16(C) LUMEN_STUB16(D)
LUMEN_STUB16(E) LUMEN_STUB16(F)
#undef LUMEN_STUB
#define LUMEN_STUB(n) &lumen_stub_##n,

namespace {

void (*const kStubs[kProbeSlots])() = {
    LUMEN_STUB16(0) LUMEN_STUB16(1) LUMEN_STUB16(2) LUMEN_STUB16(3) LUMEN_STUB16(4) LUMEN_STUB16(5)
    LUMEN_STUB16(6) LUMEN_STUB16(7) LUMEN_STUB16(8) LUMEN_STUB16(9) LUMEN_STUB16(A) LUMEN_STUB16(B)
    LUMEN_STUB16(C) LUMEN_STUB16(D) LUMEN_STUB16(E) LUMEN_STUB16(F)};

// Whether the module may act. Nothing reads it yet; later stages check it
// before changing anything.
std::atomic<bool> g_running{false};

SRWLOCK g_lock = SRWLOCK_INIT;

// Table entries the probe changed, to put back.
struct Patch {
    uint64_t* entry = nullptr;
    int slot = 0;
};
Patch g_patches[kProbeSlots];
int g_patchCount = 0;

StartResult Check(const ExpectedModule& expected) {
    wchar_t name[std::size(ExpectedModule{}.name) + 1] = {};
    std::memcpy(name, expected.name, sizeof(expected.name));
    const HMODULE module = GetModuleHandleW(name);
    MODULEINFO info{};
    if (!module || !GetModuleInformation(GetCurrentProcess(), module, &info, sizeof(info))) {
        return StartResult::MissingModule;
    }
    const auto identity = lumen::ReadPdbIdentity(
        std::span(static_cast<const uint8_t*>(info.lpBaseOfDll), info.SizeOfImage), lumen::PeLayout::Image);
    if (!identity || std::memcmp(identity->guid.data(), expected.guid, sizeof(expected.guid)) != 0 ||
        identity->age != expected.age) {
        return StartResult::WrongBuild;
    }
    return StartResult::Ok;
}

struct Image {
    uintptr_t base = 0;
    uintptr_t size = 0;
};

// Memory of `image` with exactly this protection, from `address` on for
// `bytes` bytes.
bool HasProtection(const Image& image, uintptr_t address, size_t bytes, DWORD protection) {
    if (address < image.base || address >= image.base + image.size || bytes > image.base + image.size - address) {
        return false;
    }
    MEMORY_BASIC_INFORMATION info{};
    if (!VirtualQuery(reinterpret_cast<void*>(address), &info, sizeof(info))) return false;
    const auto regionEnd = reinterpret_cast<uintptr_t>(info.BaseAddress) + info.RegionSize;
    return info.State == MEM_COMMIT && info.Type == MEM_IMAGE &&
           reinterpret_cast<uintptr_t>(info.AllocationBase) == image.base && info.Protect == protection &&
           address + bytes <= regionEnd;
}

bool IsCode(const Image& image, uint64_t address) {
    return HasProtection(image, static_cast<uintptr_t>(address), 1, PAGE_EXECUTE_READ);
}

// eXtended Flow Guard checks a type hash in front of each call target. The
// stubs have none, so the probe must not run on a build that uses it.
bool UsesXfg(const Image& image) {
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(image.base);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(image.base + dos->e_lfanew);
    const auto& directory = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_LOAD_CONFIG];
    if (!directory.VirtualAddress) return false;
    const auto* config = reinterpret_cast<const IMAGE_LOAD_CONFIG_DIRECTORY64*>(image.base + directory.VirtualAddress);
    if (config->Size < offsetof(IMAGE_LOAD_CONFIG_DIRECTORY64, GuardFlags) + sizeof(config->GuardFlags)) return false;
    constexpr DWORD kXfgEnabled = 0x00800000; // IMAGE_GUARD_XFG_ENABLED
    return (config->GuardFlags & kXfgEnabled) != 0;
}

void WriteEntry(uint64_t* entry, uint64_t value) {
    DWORD old = 0;
    if (!VirtualProtect(entry, sizeof(*entry), PAGE_READWRITE, &old)) return;
    InterlockedExchange64(reinterpret_cast<volatile LONG64*>(entry), static_cast<LONG64>(value));
    VirtualProtect(entry, sizeof(*entry), old, &old);
}

// --- Watching -------------------------------------------------------------

// The functions watched, set before any entry points at a hook and never
// cleared, so a call already in a hook still finds its original.
using KernelBodyFn = void* (*)(const void* self, void* body, unsigned subgraph);
using SetPropertyFn = long (*)(void* self, unsigned property, int type, const void* value);
KernelBodyFn g_kernelBody = nullptr;
SetPropertyFn g_blurSetProperty = nullptr;

struct WatchPatch {
    uint64_t* entry = nullptr;
    uint64_t original = 0;
    uint64_t hook = 0;
};
WatchPatch g_watchPatches[kMaxWatches];
int g_watchPatchCount = 0;

// Copies memory DWM handed us without trusting its size.
bool SafeCopy(void* to, const void* from, size_t bytes) {
    __try {
        std::memcpy(to, from, bytes);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

WatchEntry& NextEntry(WatchKind kind, uint64_t object, void* returnAddress) {
    const auto index = static_cast<uint32_t>(InterlockedIncrement(&g_lumenWatch.written) - 1);
    InterlockedIncrement64(reinterpret_cast<volatile LONG64*>(&g_lumenWatch.calls[static_cast<int>(kind)]));
    WatchEntry& entry = g_lumenWatch.entries[index % kWatchEntries];
    entry = {};
    entry.kind = kind;
    entry.object = object;
    const auto caller = reinterpret_cast<uint64_t>(returnAddress) - g_lumenProbe.dwmcoreBase;
    entry.caller = caller < 0x10000000 ? static_cast<uint32_t>(caller) : 0;
    return entry;
}

// The kernel's constant rows (16 bytes each: offset x, y, weight, unused),
// from CCustomKernelEffect's ICompiledEffect interface. In this build they
// are a vector right after that interface's table pointer.
float* KernelRows(const void* self, uint32_t& count) {
    uint64_t rows[2] = {};
    count = 0;
    if (!SafeCopy(rows, static_cast<const uint8_t*>(self) + 8, sizeof(rows)) || rows[1] < rows[0] ||
        rows[1] - rows[0] >= 0x10000 || (rows[1] - rows[0]) % 16) {
        return nullptr;
    }
    count = static_cast<uint32_t>((rows[1] - rows[0]) / 16);
    return reinterpret_cast<float*>(rows[0]);
}

// Up to size - 1 characters of a string DWM handed us.
void CopyName(const char* name, char* text, size_t size) {
    std::memset(text, 0, size);
    for (size_t i = 0; name && i + 1 < size && SafeCopy(&text[i], name + i, 1) && text[i]; ++i) {
    }
}

void LogKernel(WatchKind kind, const void* self, const void* body, uint32_t argument, void* returnAddress) {
    WatchEntry& entry = NextEntry(kind, reinterpret_cast<uint64_t>(self), returnAddress);
    entry.argument = argument;
    const float* rows = KernelRows(self, entry.count);
    if (rows) SafeCopy(entry.values, rows, (entry.count >= 2 ? 8 : entry.count * 4) * sizeof(float));
    const char* name = nullptr;
    if (SafeCopy(&name, static_cast<const uint8_t*>(body) + 0x20, sizeof(name))) {
        CopyName(name, entry.name, sizeof(entry.name));
    }
}

// CCustomKernelEffect::GetSubgraphShaderLinkingBody, called on the effect's
// ICompiledEffect interface.
void* KernelBodyHook(const void* self, void* body, unsigned subgraph) {
    void* result = g_kernelBody(self, body, subgraph);
    LogKernel(WatchKind::KernelBody, self, body, subgraph, _ReturnAddress());
    return result;
}

// --- The lens -------------------------------------------------------------

// The DWM kernels the lens kernels stand in for, and the marker they look for
// (as in lens_kernel.hlsl). A kernel of n rows up to eight is Xn; one of more
// is Max, which keeps its row count in row 0's fourth component.
struct Stand {
    const char* replaced;
    const char* lens;
    uint32_t cache; // its slot in s_rgspCache
};
constexpr Stand kStands[] = {
    {"SymmetricKernelX4", "LumenKernelX4", 4}, {"SymmetricKernelX5", "LumenKernelX5", 5},
    {"SymmetricKernelX6", "LumenKernelX6", 6}, {"SymmetricKernelX7", "LumenKernelX7", 7},
    {"SymmetricKernelX8", "LumenKernelX8", 8}, {"SymmetricKernelMax", "LumenKernelMax", 0},
};
constexpr uint32_t kFewRowsFrom = 4; // fewer rows have too little room for the lens
constexpr uint32_t kFewRowsTo = 8;
constexpr uint32_t kMaxRowsFrom = 9;
constexpr uint32_t kMaxRows = 128; // the rows a Max kernel uploads
constexpr float kLensMarker = 7477.0f;

using lumen::dwm::kLensKernels;
using lumen::dwm::kLensMaxRows;

bool IsFew(uint32_t rows) { return rows >= kFewRowsFrom && rows <= kFewRowsTo; }
bool IsMax(uint32_t rows) { return rows >= kMaxRowsFrom && rows <= kLensMaxRows; }

lumen::dwm::Lens g_lens{};

// CShaderCache in this build: a CMap of linked shaders, keys (16 bytes each,
// the shader's layout packed into bits) and values side by side, and their
// count. DWM looks a shader up by key alone, so a kernel body handed over
// after its shape was first linked is never linked at all.
struct ShaderMap {
    uint64_t* keys;
    void** values;
    int32_t count;
};
// s_rgspCache (set by Probe); whether the lens kernels' caches have been
// retired since the lens last came on; and whether the lens kernels are
// handed out now (a KernelLens watch is in).
ShaderMap* const* g_caches = nullptr;
volatile long g_cacheRetired = 0;
volatile bool g_swapping = false;

// A retired key's second half: a 32-bit value, then padding, which retiring
// sets to this mark so that a later pass leaves the key alone. Inverting it
// again would make it DWM's key once more.
constexpr uint64_t kRetiredMark = 0x4C454E5300000000ull; // "LENS"
constexpr uint64_t kMarkBits = 0xFFFFFFFF00000000ull;

// Retires the linked shaders the lens kernels' caches hold by inverting their
// keys, which no layout packs to: DWM finds none and links again, with the
// lens kernels. The shaders stay in the maps, which still own them, so
// nothing in use is freed. Runs once each time the lens comes on, in a hook,
// on the thread that uses the caches: the first of GetSubgraphShaderLinkingBody
// (DWM links a new shape) and FillConstantBuffer (DWM draws a kernel). DWM
// may have linked every shape before the lens came on, and then only the
// second is ever called. Which kinds the lens's kernels will be is not known
// ahead (it follows from their strength), so it retires every kind it stands
// in for.
void RetireLinkedShaders() {
    if (!g_swapping || !g_caches || InterlockedCompareExchange(&g_cacheRetired, 1, 0) != 0) return;
    uint32_t retired = 0;
    for (const Stand& stand : kStands) {
        __try {
            ShaderMap* map = g_caches[stand.cache];
            if (map && map->count > 0 && map->count < 4096 && map->keys) {
                for (int32_t i = 0; i < map->count; ++i) {
                    uint64_t& second = map->keys[2 * i + 1];
                    if ((second & kMarkBits) == kRetiredMark) continue;
                    map->keys[2 * i] = ~map->keys[2 * i];
                    second = ((second ^ 0xFFFFFFFFull) & ~kMarkBits) | kRetiredMark;
                    ++retired;
                }
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }
    g_lumenWatch.retired = retired | lumen::dwm::kCacheRetired;
}

// ShaderLinkingBody in this build (48 bytes): argument count and arguments,
// the HLSL library's size and address, the function's name, the constant
// buffer's size, and the shader profile at byte 0x2E.
struct Body {
    uint64_t arguments;
    const void* argumentList;
    uint64_t librarySize;
    const void* library;
    const char* function;
    uint32_t constantBytes;
    uint16_t flags;
    uint8_t profile;
    uint8_t reserved;
};
static_assert(sizeof(Body) == 48 && offsetof(Body, profile) == 0x2E);

// Whether a kernel (its ICompiledEffect interface) is one the lens bends: a
// kind the lens stands in for, of a strength in one of the lens's ranges.
// Gives its row count. DWM never changes the rows after it makes the kernel.
bool IsOurs(const void* self, uint32_t& count) {
    const float* rows = KernelRows(self, count);
    float first[8] = {};
    if (!rows || (!IsFew(count) && !IsMax(count)) || !SafeCopy(first, rows, sizeof(first))) return false;
    // One of x and y is 0: a pass is horizontal or vertical.
    if ((first[0] != 0.0f && first[1] != 0.0f) || (first[4] != 0.0f && first[5] != 0.0f)) return false;
    const float sigma = lumen::dwm::SigmaOfRows(first[0] + first[1], first[4] + first[5]);
    if (sigma <= 0.0f) return false;
    for (const lumen::dwm::LensKernel& kernel : g_lens.kernels) {
        if (kernel.to > 0.0f && sigma >= kernel.from && sigma <= kernel.to) return true;
    }
    return false;
}

// Writes the lens into the constants DWM uploads for one of our kernels of
// `count` rows, where the lens kernel looks for it: the first four rows'
// unused fourth components (X4 to X8), or the last two of the 128 rows (Max).
bool WriteLens(uint32_t count, float* rows, unsigned size) {
    __try {
        // Development check, independent of the lens kernel: spreads the taps
        // four times as far, which any shader reading these rows shows.
        if (g_lens.debug == 2.0f) {
            if (size < count * 16) return false;
            for (uint32_t i = 0; i < count; ++i) {
                rows[i * 4 + 0] *= 4.0f;
                rows[i * 4 + 1] *= 4.0f;
            }
            return true;
        }
        const float dispersion = std::clamp(g_lens.dispersion, 0.0f, 0.99f);
        if (IsFew(count) && size >= count * 16) {
            const float values[4] = {kLensMarker, lumen::dwm::PairOf(g_lens.band, g_lens.bend),
                                     lumen::dwm::PairOf(g_lens.radius, g_lens.inset),
                                     dispersion + (g_lens.debug == 1.0f ? 2.0f : 0.0f)};
            for (int i = 0; i < 4; ++i) rows[i * 4 + 3] = values[i];
            return true;
        }
        if (IsMax(count) && size >= kMaxRows * 16) {
            const float last[4] = {kLensMarker, g_lens.band, g_lens.bend, g_lens.radius};
            const float before[4] = {g_lens.inset, g_lens.debug, dispersion, 0.0f};
            std::memcpy(&rows[127 * 4], last, sizeof(last));
            std::memcpy(&rows[126 * 4], before, sizeof(before));
            return true;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return false;
}

// Clears the lens's mark from the constants of a kernel that is not ours
// (now). DWM fills only the rows it uses, into constants it keeps: a mark
// written while a kernel was ours, or while the lens was on, would stay and
// keep the lens on.
void Unmark(uint32_t count, float* rows, unsigned size) {
    __try {
        if (IsFew(count) && size >= count * 16 && rows[3] == kLensMarker) rows[3] = 0.0f;
        if (IsMax(count) && size >= kMaxRows * 16 && rows[127 * 4] == kLensMarker) rows[127 * 4] = 0.0f;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

// CCustomKernelEffect::FillConstantBuffer, called on the effect itself (its
// IEffectInstance interface): copies the tap rows into the constants DWM
// uploads, every frame DWM draws the kernel, so the lens goes in here.
using FillConstantsFn = void (*)(const void* self, unsigned subgraph, unsigned size, void* data);
FillConstantsFn g_fillConstants = nullptr;
constexpr size_t kCompiledEffectOffset = 0x10; // the ICompiledEffect interface, from the effect

void KernelConstantsHook(const void* self, unsigned subgraph, unsigned size, void* data) {
    RetireLinkedShaders();
    g_fillConstants(self, subgraph, size, data);
    uint32_t count = 0;
    const bool ours = IsOurs(static_cast<const uint8_t*>(self) + kCompiledEffectOffset, count);
    uint32_t flags = 0;
    if (data && ours && WriteLens(count, static_cast<float*>(data), size)) flags |= lumen::dwm::kLensMarked;
    if (data && !ours) Unmark(count, static_cast<float*>(data), size);
    WatchEntry& entry = NextEntry(WatchKind::KernelConstants, reinterpret_cast<uint64_t>(self), _ReturnAddress());
    entry.argument = subgraph | flags;
    entry.count = size / 16;
    if (data) SafeCopy(entry.values, data, (size >= 32 ? 8 : size / 4) * sizeof(float));
    std::memcpy(entry.name, "constants", sizeof("constants"));
}

// The lens kernel that stands in for a DWM kernel function, if any.
const Stand* StandFor(const char* name) {
    for (const Stand& stand : kStands) {
        if (std::strcmp(name, stand.replaced) == 0) return &stand;
    }
    return nullptr;
}

// GetSubgraphShaderLinkingBody again: every plain kernel of the kinds the
// lens stands in for gets the lens kernel, which is DWM's blur unless
// marked, because DWM shares one linked shader between all kernels of a
// shape. Ours are marked by KernelConstantsHook; this only notes which they
// are.
void* KernelLensHook(const void* self, void* body, unsigned subgraph) {
    void* result = g_kernelBody(self, body, subgraph);
    Body copy{};
    char name[32] = {};
    uint32_t flags = 0;
    if (SafeCopy(&copy, body, sizeof(copy))) {
        CopyName(copy.function, name, sizeof(name));
        flags |= (static_cast<uint32_t>(copy.arguments & 0xF) << 24) | (static_cast<uint32_t>(copy.profile & 0xF) << 20);
        // The name alone says which library and function: the lens kernels
        // take the same arguments as DWM's, whatever the body's list holds.
        if (const Stand* stand = StandFor(name)) {
            RetireLinkedShaders();
            copy.librarySize = sizeof(kLensLibrary);
            copy.library = kLensLibrary;
            copy.function = stand->lens;
            std::memcpy(body, &copy, sizeof(copy));
            flags |= lumen::dwm::kLensReplaced;
            uint32_t count = 0;
            if (IsOurs(self, count)) flags |= lumen::dwm::kLensMarked;
        }
    }
    LogKernel(WatchKind::KernelLens, self, body, subgraph | flags, _ReturnAddress());
    return result;
}

// --- The linker ------------------------------------------------------------

// DWM links its shaders with d3dcompiler_47.dll's function linking graph and
// linker. Their function tables are shared by every object of a kind, so the
// module makes one of each, finds the tables, and points the calls DWM makes
// at hooks that log what they returned. Calls are rare: DWM links a shader
// once for each shape it has not seen.
using LinkFn = HRESULT(STDMETHODCALLTYPE*)(ID3D11Linker*, ID3D11ModuleInstance*, LPCSTR, LPCSTR, UINT, ID3DBlob**,
                                           ID3DBlob**);
using UseLibraryFn = HRESULT(STDMETHODCALLTYPE*)(ID3D11Linker*, ID3D11ModuleInstance*);
using CallFunctionFn = HRESULT(STDMETHODCALLTYPE*)(ID3D11FunctionLinkingGraph*, LPCSTR, ID3D11Module*, LPCSTR,
                                                   ID3D11LinkingNode**);
using CreateModuleInstanceFn = HRESULT(STDMETHODCALLTYPE*)(ID3D11FunctionLinkingGraph*, ID3D11ModuleInstance**,
                                                           ID3DBlob**);
using CreateInstanceFn = HRESULT(STDMETHODCALLTYPE*)(ID3D11Module*, LPCSTR, ID3D11ModuleInstance**);
LinkFn g_link = nullptr;
UseLibraryFn g_useLibrary = nullptr;
CallFunctionFn g_callFunction = nullptr;
CreateModuleInstanceFn g_createModuleInstance = nullptr;
CreateInstanceFn g_createInstance = nullptr;

// Which linker call an entry logs (WatchEntry::count).
enum LinkCall : uint32_t { kLink = 1, kUseLibrary = 2, kCallFunction = 3, kCreateModuleInstance = 4, kCreateInstance = 5 };

void LogLink(LinkCall call, const void* self, HRESULT result, const char* name, ID3DBlob* errors, void* caller) {
    WatchEntry& entry = NextEntry(WatchKind::Link, reinterpret_cast<uint64_t>(self), caller);
    entry.argument = static_cast<uint32_t>(result);
    entry.count = call;
    CopyName(name, entry.name, sizeof(entry.name));
    if (FAILED(result)) InterlockedIncrement(reinterpret_cast<volatile long*>(&g_lumenWatch.linkFailures));
    if (errors && errors->GetBufferSize()) {
        const size_t bytes = errors->GetBufferSize() < sizeof(g_lumenWatch.linkText) - 1
                                 ? errors->GetBufferSize()
                                 : sizeof(g_lumenWatch.linkText) - 1;
        SafeCopy(g_lumenWatch.linkText, errors->GetBufferPointer(), bytes);
        g_lumenWatch.linkText[bytes] = 0;
    }
}

HRESULT STDMETHODCALLTYPE LinkHook(ID3D11Linker* self, ID3D11ModuleInstance* entry, LPCSTR entryName, LPCSTR target,
                                   UINT flags, ID3DBlob** shader, ID3DBlob** errors) {
    ID3DBlob* ownErrors = nullptr;
    ID3DBlob** errorsOut = errors ? errors : &ownErrors;
    const HRESULT result = g_link(self, entry, entryName, target, flags, shader, errorsOut);
    LogLink(kLink, self, result, target, *errorsOut, _ReturnAddress());
    if (ownErrors) ownErrors->Release();
    return result;
}

HRESULT STDMETHODCALLTYPE UseLibraryHook(ID3D11Linker* self, ID3D11ModuleInstance* library) {
    const HRESULT result = g_useLibrary(self, library);
    LogLink(kUseLibrary, self, result, "", nullptr, _ReturnAddress());
    return result;
}

HRESULT STDMETHODCALLTYPE CallFunctionHook(ID3D11FunctionLinkingGraph* self, LPCSTR space, ID3D11Module* module,
                                           LPCSTR function, ID3D11LinkingNode** node) {
    const HRESULT result = g_callFunction(self, space, module, function, node);
    ID3DBlob* errors = nullptr;
    if (FAILED(result)) self->GetLastError(&errors);
    LogLink(kCallFunction, self, result, function, errors, _ReturnAddress());
    if (errors) errors->Release();
    return result;
}

HRESULT STDMETHODCALLTYPE CreateModuleInstanceHook(ID3D11FunctionLinkingGraph* self, ID3D11ModuleInstance** instance,
                                                   ID3DBlob** errors) {
    ID3DBlob* ownErrors = nullptr;
    ID3DBlob** errorsOut = errors ? errors : &ownErrors;
    const HRESULT result = g_createModuleInstance(self, instance, errorsOut);
    LogLink(kCreateModuleInstance, self, result, "", *errorsOut, _ReturnAddress());
    if (ownErrors) ownErrors->Release();
    return result;
}

HRESULT STDMETHODCALLTYPE CreateInstanceHook(ID3D11Module* self, LPCSTR space, ID3D11ModuleInstance** instance) {
    const HRESULT result = g_createInstance(self, space, instance);
    LogLink(kCreateInstance, self, result, space, nullptr, _ReturnAddress());
    return result;
}

struct LinkPatch {
    uint64_t* entry = nullptr;
    uint64_t original = 0;
    uint64_t hook = 0;
};
LinkPatch g_linkPatches[5];
int g_linkPatchCount = 0;

void PatchTable(const void* object, int slot, uint64_t hook, uint64_t& original) {
    auto* entry = *reinterpret_cast<uint64_t* const*>(object) + slot;
    if (*entry == hook) return;
    original = *entry;
    std::atomic_thread_fence(std::memory_order_seq_cst);
    g_linkPatches[g_linkPatchCount++] = {entry, original, hook};
    WriteEntry(entry, hook);
}

// Points the linker's tables at the hooks; false if d3dcompiler_47.dll is
// not there or will not make the objects.
bool WatchLinker() {
    const HMODULE compiler = GetModuleHandleW(L"d3dcompiler_47.dll");
    if (!compiler || g_linkPatchCount) return false;
    using CreateLinkerFn = HRESULT(WINAPI*)(ID3D11Linker**);
    using CreateGraphFn = HRESULT(WINAPI*)(UINT, ID3D11FunctionLinkingGraph**);
    using LoadModuleFn = HRESULT(WINAPI*)(LPCVOID, SIZE_T, ID3D11Module**);
    const auto createLinker = reinterpret_cast<CreateLinkerFn>(GetProcAddress(compiler, "D3DCreateLinker"));
    const auto createGraph = reinterpret_cast<CreateGraphFn>(GetProcAddress(compiler, "D3DCreateFunctionLinkingGraph"));
    const auto loadModule = reinterpret_cast<LoadModuleFn>(GetProcAddress(compiler, "D3DLoadModule"));
    if (!createLinker || !createGraph || !loadModule) return false;
    ID3D11Linker* linker = nullptr;
    ID3D11FunctionLinkingGraph* graph = nullptr;
    ID3D11Module* module = nullptr;
    if (SUCCEEDED(createLinker(&linker)) && SUCCEEDED(createGraph(0, &graph)) &&
        SUCCEEDED(loadModule(kLensLibrary, sizeof(kLensLibrary), &module))) {
        uint64_t original = 0;
        PatchTable(linker, 3, reinterpret_cast<uint64_t>(&LinkHook), original);
        g_link = reinterpret_cast<LinkFn>(original);
        PatchTable(linker, 4, reinterpret_cast<uint64_t>(&UseLibraryHook), original);
        g_useLibrary = reinterpret_cast<UseLibraryFn>(original);
        PatchTable(graph, 3, reinterpret_cast<uint64_t>(&CreateModuleInstanceHook), original);
        g_createModuleInstance = reinterpret_cast<CreateModuleInstanceFn>(original);
        PatchTable(graph, 6, reinterpret_cast<uint64_t>(&CallFunctionHook), original);
        g_callFunction = reinterpret_cast<CallFunctionFn>(original);
        PatchTable(module, 3, reinterpret_cast<uint64_t>(&CreateInstanceHook), original);
        g_createInstance = reinterpret_cast<CreateInstanceFn>(original);
    }
    if (module) module->Release();
    if (graph) graph->Release();
    if (linker) linker->Release();
    return g_linkPatchCount == 5;
}

void UnwatchLinker() {
    for (int i = 0; i < g_linkPatchCount; ++i) {
        const LinkPatch& patch = g_linkPatches[i];
        if (*patch.entry == patch.hook) WriteEntry(patch.entry, patch.original);
    }
    g_linkPatchCount = 0;
}

// CGaussianBlurEffect::SetProperty: logs the property and its value.
long BlurSetPropertyHook(void* self, unsigned property, int type, const void* value) {
    WatchEntry& entry = NextEntry(WatchKind::BlurSetProperty, reinterpret_cast<uint64_t>(self), _ReturnAddress());
    entry.argument = property;
    entry.count = static_cast<uint32_t>(type);
    if (value) SafeCopy(entry.values, value, 4 * sizeof(float));
    return g_blurSetProperty(self, property, type, value);
}

uint64_t HookFor(WatchKind kind) {
    switch (kind) {
    case WatchKind::KernelBody: return reinterpret_cast<uint64_t>(&KernelBodyHook);
    case WatchKind::BlurSetProperty: return reinterpret_cast<uint64_t>(&BlurSetPropertyHook);
    case WatchKind::KernelLens: return reinterpret_cast<uint64_t>(&KernelLensHook);
    case WatchKind::KernelConstants: return reinterpret_cast<uint64_t>(&KernelConstantsHook);
    default: return 0;
    }
}

void Unwatch() {
    for (int i = 0; i < g_watchPatchCount; ++i) {
        const WatchPatch& patch = g_watchPatches[i];
        if (*patch.entry == patch.hook) WriteEntry(patch.entry, patch.original);
    }
    g_watchPatchCount = 0;
    g_swapping = false;
    UnwatchLinker();
    g_lumenWatch.active = 0;
}

// Puts every probed and watched entry back. Stubs and hooks stay valid: a
// call already in one still finds its original.
void Unprobe() {
    for (int i = 0; i < g_patchCount; ++i) {
        const Patch& patch = g_patches[i];
        const auto stub = reinterpret_cast<uint64_t>(kStubs[patch.slot]);
        if (*patch.entry == stub) WriteEntry(patch.entry, g_lumenProbe.original[patch.slot]);
    }
    g_patchCount = 0;
    g_lumenProbe.active = 0;
    Unwatch();
}

// Which check refused the watches, for the tools: see WatchLog::refused.
StartResult BadWatch(uint32_t reason) {
    g_lumenWatch.refused = reason;
    return StartResult::BadWatch;
}

StartResult Probe(const Handshake& handshake) {
    g_lumenWatch.refused = 0;
    const HMODULE dwmcore = GetModuleHandleW(L"dwmcore.dll");
    MODULEINFO info{};
    if (!dwmcore || !GetModuleInformation(GetCurrentProcess(), dwmcore, &info, sizeof(info))) {
        return StartResult::MissingModule;
    }
    const Image image{reinterpret_cast<uintptr_t>(info.lpBaseOfDll), info.SizeOfImage};
    if (UsesXfg(image)) return StartResult::Unsupported;

    // Check every table before changing anything.
    uint32_t counts[kMaxProbes] = {};
    for (int p = 0; p < kMaxProbes; ++p) {
        const uint32_t rva = handshake.probeTables[p];
        if (!rva) continue;
        for (int q = 0; q < p; ++q) {
            if (handshake.probeTables[q] == rva) return StartResult::BadTable;
        }
        auto* table = reinterpret_cast<const uint64_t*>(image.base + rva);
        const uint32_t limit = handshake.probeSlots[p] < kSlotsPerProbe ? handshake.probeSlots[p] : kSlotsPerProbe;
        while (counts[p] < limit &&
               HasProtection(image, reinterpret_cast<uintptr_t>(table + counts[p]), sizeof(uint64_t),
                             PAGE_READONLY) &&
               IsCode(image, table[counts[p]])) {
            ++counts[p];
        }
        if (counts[p] == 0 || counts[p] != limit) return StartResult::BadTable;
    }
    // And every watch: a known kind, at most one of each, on an entry that
    // points where the host said and is not in a probed table.
    uint64_t* watchEntries[kMaxWatches] = {};
    for (int w = 0; w < kMaxWatches; ++w) {
        const Watch& watch = handshake.watches[w];
        if (watch.kind == WatchKind::None) continue;
        if (!HookFor(watch.kind)) return BadWatch(1);
        for (int v = 0; v < w; ++v) {
            if (handshake.watches[v].kind == watch.kind) return BadWatch(2);
        }
        auto* entry = reinterpret_cast<uint64_t*>(image.base + watch.table) + watch.slot;
        for (int v = 0; v < w; ++v) {
            if (watchEntries[v] == entry) return BadWatch(3); // two kinds on one entry
        }
        // An entry this module watches already points at its hook: what
        // counts is the original it holds.
        uint64_t current = 0;
        if (watch.table && watch.slot < kSlotsPerProbe &&
            HasProtection(image, reinterpret_cast<uintptr_t>(entry), sizeof(uint64_t), PAGE_READONLY)) {
            current = *entry;
            for (int i = 0; i < g_watchPatchCount; ++i) {
                if (g_watchPatches[i].entry == entry && g_watchPatches[i].hook == current) {
                    current = g_watchPatches[i].original;
                }
            }
        }
        if (current != image.base + watch.function || !IsCode(image, current)) return BadWatch(4);
        for (int p = 0; p < kMaxProbes; ++p) {
            const uintptr_t start = image.base + handshake.probeTables[p];
            const auto at = reinterpret_cast<uintptr_t>(entry);
            if (handshake.probeTables[p] && at >= start && at < start + counts[p] * sizeof(uint64_t)) {
                return BadWatch(5);
            }
        }
        watchEntries[w] = entry;
    }
    // The lens retires its kernels' caches' shaders: s_rgspCache must be in
    // dwmcore.dll's writable data. Each range of strengths is a real one.
    // With none, the lens is paused: its kernels stand in, none is bent.
    ShaderMap* const* lensCaches = nullptr;
    for (const Watch& watch : handshake.watches) {
        if (watch.kind != WatchKind::KernelLens) continue;
        const uintptr_t caches = image.base + handshake.lens.caches;
        const size_t bytes = kKernelCaches * sizeof(void*);
        if (!handshake.lens.caches) return BadWatch(6);
        for (const lumen::dwm::LensKernel& kernel : handshake.lens.kernels) {
            if (kernel.to <= 0.0f) continue;
            if (!(kernel.from > 0.0f && kernel.from <= kernel.to && kernel.to <= 256.0f)) return BadWatch(7);
        }
        if (!HasProtection(image, caches, bytes, PAGE_READWRITE) &&
            !HasProtection(image, caches, bytes, PAGE_WRITECOPY)) {
            MEMORY_BASIC_INFORMATION page{};
            VirtualQuery(reinterpret_cast<void*>(caches), &page, sizeof(page));
            return BadWatch(8 | (page.Protect & 0xFFF) << 8 | (page.Type >> 16 & 0xFF) << 20);
        }
        lensCaches = reinterpret_cast<ShaderMap* const*>(caches);
    }

    const bool wasSwapping = g_swapping;
    Unprobe();
    g_lumenProbe.dwmcoreBase = image.base;
    for (int p = 0; p < kMaxProbes; ++p) {
        g_lumenProbe.slots[p] = counts[p];
        auto* table = reinterpret_cast<uint64_t*>(image.base + handshake.probeTables[p]);
        for (uint32_t i = 0; i < counts[p]; ++i) {
            const int slot = p * kSlotsPerProbe + static_cast<int>(i);
            g_lumenProbe.calls[slot] = 0;
            g_lumenProbe.lastThis[slot] = 0;
            g_lumenProbe.lastArgument[slot] = 0;
            g_lumenProbe.original[slot] = table[i];
        }
    }
    // The stubs read the originals; they must be in place before any entry
    // points at a stub.
    std::atomic_thread_fence(std::memory_order_seq_cst);
    for (int p = 0; p < kMaxProbes; ++p) {
        auto* table = reinterpret_cast<uint64_t*>(image.base + handshake.probeTables[p]);
        for (uint32_t i = 0; i < counts[p]; ++i) {
            const int slot = p * kSlotsPerProbe + static_cast<int>(i);
            WriteEntry(&table[i], reinterpret_cast<uint64_t>(kStubs[slot]));
            g_patches[g_patchCount++] = {&table[i], slot};
        }
    }
    g_lumenProbe.active = 1;

    // The hooks read their originals; set them first. They stay set, so a
    // call already in a hook still finds its original.
    g_lens = handshake.lens;
    // When the lens comes on (it was off), the hooks retire what the caches
    // hold, once: shapes DWM linked while it was off are plain.
    g_caches = lensCaches;
    if (lensCaches && !wasSwapping) InterlockedExchange(&g_cacheRetired, 0);
    for (int w = 0; w < kMaxWatches; ++w) {
        if (!watchEntries[w]) continue;
        const uint64_t original = *watchEntries[w];
        const WatchKind kind = handshake.watches[w].kind;
        if (kind == WatchKind::KernelBody || kind == WatchKind::KernelLens) {
            g_kernelBody = reinterpret_cast<KernelBodyFn>(original);
        }
        if (kind == WatchKind::BlurSetProperty) {
            g_blurSetProperty = reinterpret_cast<SetPropertyFn>(original);
        }
        if (kind == WatchKind::KernelConstants) {
            g_fillConstants = reinterpret_cast<FillConstantsFn>(original);
        }
    }
    std::atomic_thread_fence(std::memory_order_seq_cst);
    for (int w = 0; w < kMaxWatches; ++w) {
        if (!watchEntries[w]) continue;
        const uint64_t hook = HookFor(handshake.watches[w].kind);
        g_watchPatches[g_watchPatchCount++] = {watchEntries[w], *watchEntries[w], hook};
        WriteEntry(watchEntries[w], hook);
    }
    g_swapping = lensCaches != nullptr;
    g_lumenWatch.linkFailures = 0;
    g_lumenWatch.linkText[0] = 0;
    const bool linker = lensCaches && WatchLinker();
    g_lumenWatch.active = static_cast<uint32_t>(g_watchPatchCount + (linker ? 1 : 0));
    return StartResult::Ok;
}

} // namespace

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) DisableThreadLibraryCalls(module);
    return TRUE;
}

// Runs on a thread the host creates in DWM. `parameter` is a Handshake the
// host wrote into DWM's memory; it stays valid until this returns.
extern "C" DWORD WINAPI LumenDwmStart(void* parameter) {
    const auto* handshake = static_cast<const Handshake*>(parameter);
    if (!handshake || handshake->magic != lumen::dwm::kHandshakeMagic ||
        handshake->version != lumen::dwm::kHandshakeVersion || handshake->size != sizeof(Handshake) ||
        handshake->mode > Mode::Unprobe) {
        return static_cast<DWORD>(StartResult::BadHandshake);
    }
    AcquireSRWLockExclusive(&g_lock);
    StartResult result = StartResult::Ok;
    for (const ExpectedModule& expected : handshake->modules) {
        result = Check(expected);
        if (result != StartResult::Ok) break;
    }
    if (result != StartResult::Ok) {
        // Not the builds prepared for: change nothing, and undo the probe.
        Unprobe();
        g_running.store(false);
    } else {
        g_running.store(true);
        if (handshake->mode == Mode::Probe) result = Probe(*handshake);
        if (handshake->mode == Mode::Unprobe) Unprobe();
    }
    ReleaseSRWLockExclusive(&g_lock);
    return static_cast<DWORD>(result);
}
