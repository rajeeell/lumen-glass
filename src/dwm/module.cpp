// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// lumen-dwm.dll: Lumen Glass's renderer inside dwm.exe (see docs/DWM.md).
//
// The module checks that the DLLs loaded in DWM are exactly the builds the
// host prepared for. It draws nothing yet; on request it runs the probe, a
// development tool that counts calls through some of dwmcore.dll's function
// tables without changing what they do (see handshake.h). DllMain does
// nothing, so loading it is harmless; the work happens in LumenDwmStart,
// which the host runs on a thread of its own. The module is never unloaded:
// DWM threads may be running its stubs, so when it is not wanted it stays
// inert.

#include <windows.h>
#include <psapi.h>

#include <atomic>
#include <cstring>
#include <span>

#include "core/pe_identity.h"
#include "dwm/handshake.h"

using lumen::dwm::ExpectedModule;
using lumen::dwm::Handshake;
using lumen::dwm::kMaxProbes;
using lumen::dwm::kProbeSlots;
using lumen::dwm::kSlotsPerProbe;
using lumen::dwm::Mode;
using lumen::dwm::ProbeData;
using lumen::dwm::StartResult;

// Read by the host; written by the stubs and by the code below.
extern "C" ProbeData g_lumenProbe = {};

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

// Puts every probed entry back. Stubs stay valid: a call already in one
// still finds its original.
void Unprobe() {
    for (int i = 0; i < g_patchCount; ++i) {
        const Patch& patch = g_patches[i];
        const auto stub = reinterpret_cast<uint64_t>(kStubs[patch.slot]);
        if (*patch.entry == stub) WriteEntry(patch.entry, g_lumenProbe.original[patch.slot]);
    }
    g_patchCount = 0;
    g_lumenProbe.active = 0;
}

StartResult Probe(const Handshake& handshake) {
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
