// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <string>

#include "core/settings.h"

namespace lumen {

enum class LoadStatus {
    Loaded,         // read and parsed (invalid values were replaced by defaults)
    CreatedDefault, // the file was missing, so the default file was written
    TooLarge,       // over kMaxSettingsBytes; defaults are used
    Failed,         // could not be read or created; defaults are used
};

struct LoadResult {
    Settings settings;
    LoadStatus status = LoadStatus::Failed;
};

// A settings file is a few hundred bytes. Anything over this is not one.
inline constexpr unsigned long long kMaxSettingsBytes = 1024 * 1024;

// Reads settings.ini from one folder. Loading never fails outright: when the
// file cannot be used, the result holds defaults and says why.
class SettingsStore {
  public:
    explicit SettingsStore(std::wstring directory);

    const std::wstring& Directory() const { return directory_; }
    const std::wstring& FilePath() const { return path_; }

    // Reads the file, writing the commented default file first if it is missing.
    LoadResult Load() const;

  private:
    bool WriteDefaultFile() const;

    std::wstring directory_;
    std::wstring path_;
};

// Reads a small text file next to the settings (UTF-8 or UTF-16, at most
// kMaxSettingsBytes). Returns false if it is missing or cannot be read.
bool ReadTextFile(const std::wstring& path, std::wstring& text);

// Writes a text file as UTF-8, creating its folder if needed. The text goes to
// a temporary file first, which then replaces the old one, so a crash or power
// cut never leaves a half-written file.
bool WriteTextFileAtomically(const std::wstring& path, const std::wstring& text);

// %APPDATA%\LumenGlass, or empty if Windows cannot say where %APPDATA% is.
std::wstring DefaultConfigDirectory();

// Turns a relative path into an absolute one. Returns empty on failure.
std::wstring AbsolutePath(const std::wstring& path);

} // namespace lumen
