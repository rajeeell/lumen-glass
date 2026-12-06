// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// Which build of a program file (an .exe or .dll) something is, read from the
// file itself. The DWM renderer uses it to make sure the DLLs loaded in DWM
// are exactly the builds whose symbols it resolved (see docs/DWM.md). Pure
// code: it only reads bytes, and is unit tested.

#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>

namespace lumen {

// The identity of a build's symbol file (PDB), which the linker writes into
// the program file's CodeView debug record. Two files with the same identity
// are the same build, and Microsoft's symbol server keeps the matching PDB
// under it.
struct PdbIdentity {
    std::array<uint8_t, 16> guid{}; // as stored in the file
    uint32_t age = 0;
    std::string pdbName; // file name only, such as "udwm.pdb"

    bool operator==(const PdbIdentity&) const = default;
};

enum class PeLayout {
    File,  // the bytes of the file on disk
    Image, // as Windows loads it: each section at its relative virtual address
};

// The identity in a PE file or loaded image, or nothing if there is none or
// the bytes are not a well-formed PE. Never reads outside `bytes`.
std::optional<PdbIdentity> ReadPdbIdentity(std::span<const uint8_t> bytes, PeLayout layout);

// The symbol server's key for it: the GUID and the age in upper-case hex,
// such as "2B752D6738FC97029057134E7D10489C1".
std::wstring SymbolKey(const PdbIdentity& identity);

// Where the symbol server keeps the PDB, relative to its root, such as
// "udwm.pdb/2B752D6738FC97029057134E7D10489C1/udwm.pdb". Also the layout of a
// local cache (with backslashes when `separator` is one). Empty if the PDB's
// name is not a plain file name ending in ".pdb", so that a name read from a
// file can never point anywhere else.
std::wstring SymbolPath(const PdbIdentity& identity, wchar_t separator);

} // namespace lumen
