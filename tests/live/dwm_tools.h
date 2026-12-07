// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// Helpers shared by the DWM development tools (dwm_probe.cpp, dwm_lens.cpp).

#pragma once

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <vector>

#include "dwm/handshake.h"
#include "win/unique_handle.h"

namespace lumen::dwm::tools {

inline std::wstring OwnFolder() {
    wchar_t path[MAX_PATH]{};
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    std::wstring text = path;
    return text.substr(0, text.find_last_of(L'\\'));
}

inline std::wstring SystemPath(const wchar_t* name) {
    wchar_t folder[MAX_PATH]{};
    GetSystemDirectoryW(folder, MAX_PATH);
    return std::wstring(folder) + L"\\" + name;
}

// The entry of a function table that points at `function`, read from the
// DLL file as built (relative to its base, before relocation).
inline std::optional<uint32_t> FindSlot(const std::wstring& dll, uint32_t table, uint32_t function, uint32_t entries) {
    const HMODULE mapped = LoadLibraryExW(dll.c_str(), nullptr, LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    if (!mapped) return std::nullopt;
    const auto* base = reinterpret_cast<const uint8_t*>(reinterpret_cast<uintptr_t>(mapped) & ~uintptr_t{3});
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    std::optional<uint32_t> slot;
    for (uint32_t i = 0; i < entries && !slot && table + 8 * (i + 1) <= nt->OptionalHeader.SizeOfImage; ++i) {
        uint64_t value = 0;
        std::memcpy(&value, base + table + 8 * i, sizeof(value));
        if (value - nt->OptionalHeader.ImageBase == function) slot = i;
    }
    FreeLibrary(mapped);
    return slot;
}

template <typename T>
bool ReadRemote(DWORD pid, uintptr_t address, T& data) {
    UniqueHandle process(OpenProcess(PROCESS_VM_READ, FALSE, pid));
    SIZE_T read = 0;
    return process && ReadProcessMemory(process.Get(), reinterpret_cast<void*>(address), &data, sizeof(data), &read) &&
           read == sizeof(data);
}

// Where an exported variable is in a DLL, relative to its base.
inline uintptr_t ExportOffset(const std::wstring& module, const char* name) {
    const HMODULE local = LoadLibraryExW(module.c_str(), nullptr, 0);
    const auto exported = local ? reinterpret_cast<uintptr_t>(GetProcAddress(local, name)) : 0;
    const uintptr_t offset = exported ? exported - reinterpret_cast<uintptr_t>(local) : 0;
    if (local) FreeLibrary(local);
    return offset;
}

// Presses the keys together, then lets go in reverse order.
inline void Key(std::initializer_list<WORD> keys) {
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

// Holds a key down, or lets it go: half of Key, for a key held across steps.
inline void Hold(WORD key, bool down) {
    INPUT input{};
    input.type = INPUT_KEYBOARD;
    input.ki.wVk = key;
    input.ki.dwFlags = down ? 0 : KEYEVENTF_KEYUP;
    SendInput(1, &input, sizeof(input));
}

inline HWND FindController() { return FindWindowW(L"LumenGlass.Controller", nullptr); }

// The watch log, summarised by phase: identical calls are counted together.
// Phase i covers log entries marks[i] to marks[i + 1].
inline void PrintWatchLog(const WatchLog& log, const std::vector<uint32_t>& marks,
                          const std::vector<const wchar_t*>& phases) {
    std::wprintf(L"\nWatched calls: %llu kernel bodies, %llu blur properties, %llu lens bodies, %llu kernel constants"
                 L", %llu linker calls (%u failed) (%ld logged, ring of %u)\n",
                 log.calls[static_cast<int>(WatchKind::KernelBody)],
                 log.calls[static_cast<int>(WatchKind::BlurSetProperty)],
                 log.calls[static_cast<int>(WatchKind::KernelLens)], log.calls[static_cast<int>(WatchKind::KernelConstants)],
                 log.calls[static_cast<int>(WatchKind::Link)], log.linkFailures,
                 log.written, kWatchEntries);
    const uint32_t first = log.written > static_cast<long>(kWatchEntries) ? log.written - kWatchEntries : 0;
    for (size_t phase = 0; phase < phases.size() && phase + 1 < marks.size(); ++phase) {
        // kind, argument, count, name, values (rounded) -> calls, objects, callers
        using Row = std::tuple<int, uint32_t, uint32_t, std::string, std::vector<long long>>;
        std::map<Row, std::tuple<int, std::set<uint64_t>, std::set<uint32_t>>> rows;
        for (uint32_t i = std::max(marks[phase], first); i < marks[phase + 1]; ++i) {
            const WatchEntry& e = log.entries[i % kWatchEntries];
            std::vector<long long> values;
            for (float v : e.values) values.push_back(std::isfinite(v) ? std::llround(v * 10000.0) : 0);
            Row row{static_cast<int>(e.kind), e.argument, e.count, std::string(e.name, strnlen(e.name, sizeof(e.name))),
                    values};
            auto& [calls, objects, callers] = rows[row];
            ++calls;
            objects.insert(e.object);
            callers.insert(e.caller);
        }
        std::wprintf(L"\n-- %ls (log %u..%u)\n", phases[phase], marks[phase], marks[phase + 1]);
        for (const auto& [row, seen] : rows) {
            const auto& [kind, argument, count, name, values] = row;
            const auto& [calls, objects, callers] = seen;
            std::wstring callerText;
            for (uint32_t c : callers) {
                wchar_t at[16];
                swprintf_s(at, L" +%X", c);
                callerText += at;
            }
            if (kind == static_cast<int>(WatchKind::Link)) {
                static const wchar_t* const kCalls[] = {L"?", L"Link", L"UseLibrary", L"CallFunction",
                                                        L"CreateModuleInstance", L"CreateInstance"};
                std::wprintf(L"  link  %-20ls %-24hs hr %08X  x%d on %zu objects, from%ls\n", kCalls[count < 6 ? count : 0],
                             name.c_str(), argument, calls, objects.size(), callerText.c_str());
                continue;
            }
            if (kind == static_cast<int>(WatchKind::BlurSetProperty)) {
                std::wprintf(L"  blur  property %u type %u  value %10.4f %10.4f %10.4f %10.4f  x%d on %zu objects,"
                             L" from%ls\n",
                             argument, count, values[0] / 1e4, values[1] / 1e4, values[2] / 1e4, values[3] / 1e4,
                             calls, objects.size(), callerText.c_str());
                continue;
            }
            const wchar_t* lens = (argument & kLensMarked) ? L"LENS" : (argument & kLensReplaced) ? L"swap" : L"    ";
            std::wprintf(L"  body %ls %-20hs args %u profile %u rows %3u  row0 %8.4f %8.4f %8.4f %8.4f"
                         L"  row1 %8.4f %8.4f %8.4f %8.4f  x%d on %zu objects, from%ls\n",
                         lens, name.c_str(), (argument >> 24) & 0xF, (argument >> 20) & 0xF, count, values[0] / 1e4, values[1] / 1e4, values[2] / 1e4, values[3] / 1e4,
                         values[4] / 1e4, values[5] / 1e4, values[6] / 1e4, values[7] / 1e4, calls, objects.size(),
                         callerText.c_str());
        }
    }
}

} // namespace lumen::dwm::tools
