// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// lumen-dwm.dll: Lumen Glass's renderer inside dwm.exe (see docs/DWM.md).
//
// Stage 1: the module checks that the DLLs loaded in DWM are exactly the
// builds the host prepared for, and changes nothing. DllMain does nothing, so
// loading it is harmless; the work happens in LumenDwmStart, which the host
// runs on a thread of its own. The module is never unloaded: DWM threads may
// one day be running its code, so when it is not wanted it stays inert.

#include <windows.h>
#include <psapi.h>

#include <atomic>
#include <cstring>
#include <span>

#include "core/pe_identity.h"
#include "dwm/handshake.h"

namespace {

using lumen::dwm::ExpectedModule;
using lumen::dwm::Handshake;
using lumen::dwm::StartResult;

// Whether the module may act. Nothing reads it yet; later stages check it
// before changing anything.
std::atomic<bool> g_running{false};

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
        handshake->version != lumen::dwm::kHandshakeVersion || handshake->size != sizeof(Handshake)) {
        return static_cast<DWORD>(StartResult::BadHandshake);
    }
    for (const ExpectedModule& expected : handshake->modules) {
        const StartResult result = Check(expected);
        if (result != StartResult::Ok) {
            g_running.store(false);
            return static_cast<DWORD>(result);
        }
    }
    g_running.store(true);
    return static_cast<DWORD>(StartResult::Ok);
}
