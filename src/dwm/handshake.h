// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// What lumen-dwm-host.exe hands lumen-dwm.dll when it starts the module
// inside dwm.exe (see docs/DWM.md). The host writes a Handshake into DWM's
// memory and runs the module's LumenDwmStart export on a new thread with its
// address; the thread's exit code is a StartResult. Both sides are built from
// this header, and its version must match exactly.

#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>

namespace lumen::dwm {

inline constexpr uint32_t kHandshakeMagic = 0x57444C4C; // "LLDW"
inline constexpr uint32_t kHandshakeVersion = 8;
inline constexpr char kStartExport[] = "LumenDwmStart";
inline constexpr char kProbeExport[] = "LumenDwmProbe";
inline constexpr char kWatchExport[] = "LumenDwmWatch";

// A DLL of DWM's that the module works with, and the build of it that the
// host prepared for. udwm.dll and dwmcore.dll, in that order.
struct ExpectedModule {
    wchar_t name[32] = {};
    uint8_t guid[16] = {};
    uint32_t age = 0;
};
inline constexpr int kExpectedModuleCount = 2;
inline constexpr const wchar_t* kExpectedModuleNames[kExpectedModuleCount] = {L"udwm.dll", L"dwmcore.dll"};
inline constexpr int kDwmcore = 1;

enum class Mode : uint32_t {
    Check = 0,   // check the builds; change nothing
    Probe = 1,   // also count calls through the listed tables, and watch the listed functions (see below)
    Unprobe = 2, // put the tables back as they were
};

// Watching, the probe's other half: single table entries pointed at a
// function of the module's that calls the original and then logs what it
// returned. Each kind is one function of dwmcore.dll that the module knows.
enum class WatchKind : uint32_t {
    None = 0,
    KernelBody = 1,      // CCustomKernelEffect::GetSubgraphShaderLinkingBody (ICompiledEffect table)
    BlurSetProperty = 2, // CGaussianBlurEffect::SetProperty
    // GetSubgraphShaderLinkingBody again, and it also hands DWM the lens
    // kernel in place of SymmetricKernelX7 (see Lens).
    KernelLens = 3,
    // CCustomKernelEffect::FillConstantBuffer (IEffectInstance table): marks
    // our kernels in the constants DWM uploads for them, where the lens
    // kernel reads the lens (see Lens).
    KernelConstants = 4,
    // Not a table entry of dwmcore.dll's: with KernelLens, the module also
    // logs DWM's calls into the HLSL linker (d3dcompiler_47.dll), what each
    // returned and the linker's error text (see WatchLog::linkText).
    Link = 5,
};
inline constexpr int kMaxWatches = 4;
inline constexpr int kWatchKinds = 6; // None and the five kinds

struct Watch {
    WatchKind kind = WatchKind::None;
    uint32_t table = 0;    // table address in dwmcore.dll, relative to its base
    uint32_t slot = 0;     // entry in it
    uint32_t function = 0; // where the entry must point now, relative to dwmcore.dll's base
};

// Blur kernels the lens bends, known by their strength: the Gaussian's
// standard deviation, in texels of the half-resolution texture DWM blurs,
// from `from` to `to`. The module reads it from a kernel's first two tap
// rows (see SigmaOfRows). Only kernels of four to eight rows (DWM's
// SymmetricKernelX4 to X8) or nine to 126 (SymmetricKernelMax) carry the
// lens; to 0 is no range. With no range at all the lens is paused: its
// kernels still stand in for DWM's, and draw DWM's blur.
struct LensKernel {
    float from = 0;
    float to = 0;
};
inline constexpr int kLensKernels = 8;

// The standard deviation, in texels, of the Gaussian whose taps DWM put in
// these rows, or 0 if they are not such taps. DWM halves the middle texel's
// weight and pairs texels 0 and 1, 2 and 3, and so on, into one row each, at
// the pair's weighted middle. So row 1's offset is 2 + w3 / (w2 + w3), where
// w2 / w3 = exp(5 / (2 sigma^2)), whatever the number of rows; row 0's offset
// must then be w1 / (w0 / 2 + w1), which checks that the rows are a
// Gaussian's. `row0` and `row1` are offsets along the pass's axis.
inline float SigmaOfRows(float row0, float row1) {
    const double r = static_cast<double>(row1) - 2.0;
    if (!(r > 0.0 && r < 0.5)) return 0.0f;
    const double ratio = r / (1.0 - r); // w3 / w2
    const double sigma2 = -5.0 / (2.0 * std::log(ratio));
    const double w1 = std::exp(-1.0 / (2.0 * sigma2));
    const double expected = w1 / (0.5 + w1);
    if (std::fabs(expected - row0) > 1e-4) return 0.0f;
    return static_cast<float>(std::sqrt(sigma2));
}

// The rows' fourth components of a 4- to 8-row kernel (and the debug
// mapping) carry the lens two values to a float: round(16 a) * 4096 +
// round(16 b), each 0 to 255.9 (lens_kernel.hlsl unpacks it).
inline float PairOf(float a, float b) {
    const auto step = [](float v) {
        const double q = std::floor(static_cast<double>(v) * 16.0 + 0.5);
        return q < 0.0 ? 0.0 : (q > 4095.0 ? 4095.0 : q);
    };
    return static_cast<float>(step(a) * 4096.0 + step(b));
}
inline constexpr uint32_t kLensMaxRows = 126; // rows 126 and 127 carry the lens in a Max kernel

// The lens, for WatchKind::KernelLens. The shape is in texels of the texture
// the kernel reads (see lens_kernel.hlsl).
struct Lens {
    LensKernel kernels[kLensKernels];
    float band = 0;
    float bend = 0;
    float radius = 0;
    float inset = 0;
    float debug = 0; // 1: our kernels show the mapping instead (see lens_kernel.hlsl)
    float dispersion = 0; // how far apart red and blue bend, as a share of the bend, 0 to 0.99
    // CCustomKernelEffect::s_rgspCache, relative to dwmcore.dll's base: DWM's
    // linked blur shaders, one cache per tap count up to eight and one for the
    // rest. If DWM linked a lens kernel's shapes before the module was in, the
    // module retires what those caches hold, once, so DWM links the lens
    // kernels instead.
    uint32_t caches = 0;
};
inline constexpr uint32_t kKernelCaches = 9; // s_rgspCache's length: up to eight taps, and the rest

// The probe, a development tool for finding the code that draws our glass:
// every entry of a C++ virtual function table in dwmcore.dll is pointed at a
// stub of the module's that counts the call, notes its first two arguments
// and jumps on to the original function. Nothing else changes.
inline constexpr int kMaxProbes = 4;
inline constexpr int kSlotsPerProbe = 64;
inline constexpr int kProbeSlots = kMaxProbes * kSlotsPerProbe;

struct Handshake {
    uint32_t magic = kHandshakeMagic;
    uint32_t version = kHandshakeVersion;
    uint32_t size = sizeof(Handshake);
    Mode mode = Mode::Check;
    ExpectedModule modules[kExpectedModuleCount];
    uint32_t probeTables[kMaxProbes] = {}; // table addresses in dwmcore.dll, relative to its base; 0 = none
    // Each table's length in entries, from the symbols (at most kSlotsPerProbe).
    // dwmcore.dll is built without type information, so its tables sit back to
    // back and their ends cannot be seen in memory.
    uint32_t probeSlots[kMaxProbes] = {};
    Watch watches[kMaxWatches];
    Lens lens;
};

enum class StartResult : uint32_t {
    Ok = 0x4C470000,  // running
    BadHandshake,     // not a handshake this module understands
    WrongBuild,       // a DLL in DWM is not the build the host prepared for: the module stays inert
    MissingModule,    // a DLL is not loaded in DWM
    Unsupported,      // dwmcore.dll is built in a way the probe cannot work with: nothing changed
    BadTable,         // a probe table is not a function table in dwmcore.dll: nothing changed
    BadWatch,         // a watched entry is not where, or not what, the host said: nothing changed
};

// One logged call of a watched function.
struct WatchEntry {
    WatchKind kind;
    // KernelBody, KernelLens: the subgraph, plus kLensReplaced and kLensMarked;
    // BlurSetProperty: the property; Link: the call's HRESULT
    uint32_t argument;
    uint64_t object;    // the object the function ran on
    uint32_t caller;    // return address, relative to dwmcore.dll's base (0 if outside it)
    uint32_t count;     // KernelBody: rows in the kernel's tap table; BlurSetProperty: the value's type;
                        // Link: which call (1 Link, 2 UseLibrary, 3 CallFunction, 4 CreateModuleInstance,
                        // 5 CreateInstance)
    float values[8];    // KernelBody: the first two rows; BlurSetProperty: the value's first four floats
    char name[24];      // KernelBody: the HLSL function the body names; Link: the function, namespace or target
};
static_assert(sizeof(WatchEntry) == 80);
inline constexpr uint32_t kLensReplaced = 0x10000; // the body now names the lens kernel
inline constexpr uint32_t kLensMarked = 0x20000;   // and this kernel is ours: the lens is on
// KernelLens also notes the body's argument count (bits 24 to 27) and shader
// profile (bits 20 to 23).

// What watching has seen, exported by the module as LumenDwmWatch: a ring of
// the latest calls. `written` counts every call logged; entry i is at
// entries[i % kWatchEntries].
inline constexpr uint32_t kWatchEntries = 4096;
inline constexpr uint32_t kCacheRetired = 0x80000000;
struct WatchLog {
    volatile long written;
    uint32_t active;  // watches in place now
    uint32_t retired; // KernelLens: linked shaders retired from the lens kernels' caches, plus kCacheRetired once done
    // Why the last Probe refused its watches (0: it did not): 1 unknown kind,
    // 2 a kind twice, 3 two kinds on one entry, 4 an entry not as the host
    // said, 5 an entry in a probed table, 6 no cache table, 7 a range of
    // strengths for the lens that is not one, 8 the cache table not in
    // writable data (bits 8 to 19: its protection, 20 to 27: its type's high
    // bits).
    uint32_t refused;
    uint64_t calls[kWatchKinds]; // by kind
    WatchEntry entries[kWatchEntries];
    uint32_t linkFailures; // Link: failed linker calls
    char linkText[2048];   // Link: the error text of the last that gave one
};

// What the probe has seen, exported by the module as LumenDwmProbe. The
// stubs (src/dwm/probe_stubs.asm) write the first three arrays by offset, so
// the layout is fixed.
struct ProbeData {
    uint64_t calls[kProbeSlots];
    uint64_t lastThis[kProbeSlots];     // first argument (rcx) of the last call
    uint64_t lastArgument[kProbeSlots]; // second argument (rdx)
    uint64_t original[kProbeSlots];     // where each stub jumps on to
    uint64_t dwmcoreBase;
    uint32_t slots[kMaxProbes]; // entries probed in each table
    uint32_t active;            // tables are pointed at the stubs now
    uint32_t reserved;
};
static_assert(offsetof(ProbeData, calls) == 0);
static_assert(offsetof(ProbeData, lastThis) == 2048);
static_assert(offsetof(ProbeData, lastArgument) == 4096);
static_assert(offsetof(ProbeData, original) == 6144);

} // namespace lumen::dwm
