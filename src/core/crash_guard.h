// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// The crash guard: if a process the module runs in (Explorer for the
// taskbar, the Start menu's host) keeps crashing while the module is loaded,
// Lumen Glass stops loading it there. One guard per surface. Pure code: unit
// tested in tests/unit. The controller keeps the state in safety.ini.

#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

#include "core/surface_targets.h"
#include "core/text.h"

namespace lumen {

// Two crashes this close together turn the surface's glass off. Explorer can
// crash on its own now and then; twice in a short time is a pattern.
inline constexpr int kCrashLimit = 2;
inline constexpr long long kCrashWindowSeconds = 15 * 60;

struct CrashGuard {
    int crashes = 0;          // host crashes counted while the module was loaded
    long long lastCrash = 0;  // when the last one was counted, in seconds since 1970
    bool off = false;         // the guard turned the surface's glass off
    std::wstring windowsBuild; // when it turned off: the Windows build...
    std::wstring version;      // ...and the Lumen Glass version

    bool operator==(const CrashGuard&) const = default;
};

// Whether a process exit code means a crash: an exception or fail-fast code
// (0x8xxxxxxx and up). Not a normal exit, a restart from Task Manager, or a
// kill (TerminateProcess with -1).
bool IsCrashExitCode(uint32_t exitCode);

enum class ExitVerdict {
    Ignored,   // not a crash
    Counted,   // a crash, counted
    TurnedOff, // the crash that turned the glass off
};

// The host process ended with `exitCode` at `now` while the module was loaded.
ExitVerdict RecordHostExit(CrashGuard& guard, uint32_t exitCode, long long now,
                           std::wstring_view windowsBuild, std::wstring_view version);

// At start-up: an update to Windows or to Lumen Glass may have fixed the
// problem, so a turn-off made on another build or version is forgotten.
// Returns whether the guard changed.
bool ForgetAfterUpdate(CrashGuard& guard, std::wstring_view windowsBuild, std::wstring_view version);

// The guards of every surface, in the order of kAllSurfaces.
using CrashGuards = std::array<CrashGuard, kSurfaceCount>;

// safety.ini, one section per surface: [Explorer] for the taskbar (named
// before the other surfaces had glass), [Start], [QuickSettings] and
// [Notifications]. Reading never fails: anything missing or invalid is a
// default.
CrashGuard CrashGuardFromIni(const IniDocument& ini, Surface surface);
std::wstring CrashGuardsToIni(const CrashGuards& guards);

// One guard as one section of a file of its own, for a part outside the
// shell: the DWM renderer keeps [DWM] in dwm-safety.ini (see docs/DWM.md).
CrashGuard CrashGuardFromIniSection(const IniDocument& ini, std::wstring_view section);
std::wstring CrashGuardToIniSection(std::wstring_view section, const CrashGuard& guard);

} // namespace lumen
