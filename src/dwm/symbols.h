// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// DWM's symbols: function and table names with their addresses, read from
// Microsoft's PDB files outside DWM (see docs/DWM.md). Used by elevated tools
// only; nothing here runs inside DWM.

#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "core/pe_identity.h"

namespace lumen::dwm {

// The build identity of a DLL file on disk.
std::optional<PdbIdentity> ReadFileIdentity(const std::wstring& dllPath);

// Downloads the PDB for `identity` from Microsoft's public symbol server into
// `cache` (in the symbol server's own layout), unless it is there already.
// Only the file name and identity are sent. Returns the PDB's path, or empty.
std::wstring DownloadPdb(const PdbIdentity& identity, const std::wstring& cache, std::wstring& error);

// Where the PDB for `identity` is in `cache`, if it is there.
std::wstring CachedPdb(const PdbIdentity& identity, const std::wstring& cache);

// All public symbols of one DLL, from a PDB that must match it exactly.
class Symbols {
  public:
    // `pdbFolder` holds the PDB directly. Fails unless the PDB is the one for
    // the DLL's build.
    static std::unique_ptr<Symbols> Load(const std::wstring& dllPath, const std::wstring& pdbFolder,
                                         std::wstring& error);
    ~Symbols();
    Symbols(const Symbols&) = delete;
    Symbols& operator=(const Symbols&) = delete;

    // The address, relative to the DLL's base, of a symbol by its decorated
    // name (such as "??_7CColorMatrixEffect@@6B@"). Nothing if missing.
    std::optional<uint32_t> Rva(std::string_view decoratedName) const;

    // A readable name for the symbol that `rva` falls in, with the offset
    // into it, such as "CEffectBrush::Release" or "CFoo::Bar+0x12".
    std::wstring NameAt(uint32_t rva) const;

    // Bytes from `rva` to the next symbol: the size of a table or function.
    uint32_t SizeAt(uint32_t rva) const;

    size_t Count() const;

  private:
    struct Data;
    explicit Symbols(std::unique_ptr<Data> data);
    std::unique_ptr<Data> data_;
};

} // namespace lumen::dwm
