// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// What lumen-dwm-host.exe hands lumen-dwm.dll when it starts the module
// inside dwm.exe (see docs/DWM.md). The host writes a Handshake into DWM's
// memory and runs the module's LumenDwmStart export on a new thread with its
// address; the thread's exit code is a StartResult. Both sides are built from
// this header, and its version must match exactly.

#pragma once

#include <cstddef>
#include <cstdint>

namespace lumen::dwm {

inline constexpr uint32_t kHandshakeMagic = 0x57444C4C; // "LLDW"
inline constexpr uint32_t kHandshakeVersion = 2;
inline constexpr char kStartExport[] = "LumenDwmStart";
inline constexpr char kProbeExport[] = "LumenDwmProbe";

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
    Probe = 1,   // also count calls through the listed tables (see below)
    Unprobe = 2, // put the tables back as they were
};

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
};

enum class StartResult : uint32_t {
    Ok = 0x4C470000,  // running
    BadHandshake,     // not a handshake this module understands
    WrongBuild,       // a DLL in DWM is not the build the host prepared for: the module stays inert
    MissingModule,    // a DLL is not loaded in DWM
    Unsupported,      // dwmcore.dll is built in a way the probe cannot work with: nothing changed
    BadTable,         // a probe table is not a function table in dwmcore.dll: nothing changed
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
