// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// What lumen-dwm-host.exe hands lumen-dwm.dll when it starts the module
// inside dwm.exe (see docs/DWM.md). The host writes a Handshake into DWM's
// memory and runs the module's LumenDwmStart export on a new thread with its
// address; the thread's exit code is a StartResult. Both sides are built from
// this header, and its version must match exactly.

#pragma once

#include <cstdint>

namespace lumen::dwm {

inline constexpr uint32_t kHandshakeMagic = 0x57444C4C; // "LLDW"
inline constexpr uint32_t kHandshakeVersion = 1;
inline constexpr char kStartExport[] = "LumenDwmStart";

// A DLL of DWM's that the module works with, and the build of it that the
// host prepared for. udwm.dll and dwmcore.dll, in that order.
struct ExpectedModule {
    wchar_t name[32] = {};
    uint8_t guid[16] = {};
    uint32_t age = 0;
};
inline constexpr int kExpectedModuleCount = 2;
inline constexpr const wchar_t* kExpectedModuleNames[kExpectedModuleCount] = {L"udwm.dll", L"dwmcore.dll"};

struct Handshake {
    uint32_t magic = kHandshakeMagic;
    uint32_t version = kHandshakeVersion;
    uint32_t size = sizeof(Handshake);
    uint32_t reserved = 0;
    ExpectedModule modules[kExpectedModuleCount];
};

enum class StartResult : uint32_t {
    Ok = 0x4C470000,  // running; in this stage it changes nothing
    BadHandshake,     // not a handshake this module understands
    WrongBuild,       // a DLL in DWM is not the build the host prepared for: the module stays inert
    MissingModule,    // a DLL is not loaded in DWM
};

} // namespace lumen::dwm
