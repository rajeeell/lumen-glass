// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <string>

namespace lumen {

// Lumen Glass's entry in the current user's Run key
// (HKCU\Software\Microsoft\Windows\CurrentVersion\Run), which Windows reads
// at sign-in. Off unless the user turns it on; needs no administrator rights.
class StartupEntry {
  public:
    // `configDir` is empty when the settings are in the default folder.
    StartupEntry(std::wstring executable, std::wstring configDir);

    // True when the entry starts this copy of lumen-glass.exe and Task
    // Manager's "Startup apps" page has not disabled it.
    bool Enabled() const;

    // Writes or removes the entry. Turning it on also clears a "disabled"
    // choice made in Task Manager, since the user just asked for it.
    bool SetEnabled(bool enabled) const;

    // If the entry starts another copy of the program (an older version in its
    // own folder), makes it start this one. A choice made in Task Manager
    // stays. Does nothing without an entry, or for a portable copy.
    void Follow() const;

  private:
    std::wstring executable_;
    std::wstring configDir_;
};

} // namespace lumen
