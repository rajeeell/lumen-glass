// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// Loading lumen-dwm.dll into dwm.exe and starting it: the parts of
// lumen-dwm-host.exe that its live test uses too. Everything here needs an
// elevated process (see docs/DWM.md).

#pragma once

#include <windows.h>

#include <cstdint>
#include <string>
#include <string_view>

#include "dwm/handshake.h"

namespace lumen::dwm {

// dwm.exe in this session, or 0.
DWORD FindDwm();

// The base address of a DLL loaded in process `pid`, or 0. `nameOrPath` is a
// file name ("udwm.dll") or, if it has a backslash, a full path.
uintptr_t FindRemoteModule(DWORD pid, std::wstring_view nameOrPath);

// Whether this process runs elevated (as administrator).
bool IsElevated();

// Turns on SeDebugPrivilege, which administrators have but do not use by
// default. dwm.exe runs as a user of its own, so opening it needs it.
bool EnableDebugPrivilege();

// Fills the handshake's expected builds from udwm.dll and dwmcore.dll in
// System32.
bool ReadExpectedModules(Handshake& handshake, std::wstring& error);

// %ProgramData%\LumenGlass, made (or made again) owned by Administrators and
// writable only by them and SYSTEM, so that nobody else can change code that
// is loaded into DWM. Everyone may read it. Empty on failure.
std::wstring SecureDataFolder(std::wstring& error);

// Copies the module `source` into `folder` under a name that changes with its
// content, and removes older copies that are not in use. Returns the copy's
// path, or empty.
// Copies source to 	arget as a new file, replacing any file there (it
// fails if that one is in use).
bool CopyFresh(const std::wstring& source, const std::wstring& target, std::wstring& error);

std::wstring InstallModule(const std::wstring& source, const std::wstring& folder, std::wstring& error);

enum class LoadStep {
    None,   // nothing failed
    Open,   // opening dwm.exe
    Memory, // writing into DWM's memory
    Load,   // loading the module (LoadLibraryW in DWM)
    Export, // finding LumenDwmStart
    Start,  // running LumenDwmStart
};

struct LoadOutcome {
    LoadStep failed = LoadStep::None;
    DWORD error = 0;        // the failed step's Win32 error, if any
    uint32_t start = 0;     // LumenDwmStart's StartResult, once it ran
    bool loadedNow = false; // this call loaded the module; it was not there yet

    bool Ok() const { return failed == LoadStep::None && start == static_cast<uint32_t>(StartResult::Ok); }
};

// Loads `modulePath` into process `pid` unless it is there already, then runs
// its LumenDwmStart with `handshake` and waits for the result.
LoadOutcome LoadAndStart(DWORD pid, const std::wstring& modulePath, const Handshake& handshake);

// A sentence for the log.
std::wstring Describe(const LoadOutcome& outcome);

} // namespace lumen::dwm
