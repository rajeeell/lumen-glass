// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// What the module needs to know about this build of dwmcore.dll to turn the
// lens on: the two table entries it watches and DWM's shader caches, found
// from Microsoft's symbols (see docs/DWM.md). Used by elevated tools only;
// nothing here runs inside DWM.

#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "core/lens_plan.h"
#include "dwm/handshake.h"

namespace lumen::dwm {

class Symbols;

// The entry of a function table that points at `function`, read from the
// DLL file as built (relative to its base, before relocation). `entries` is
// the table's length.
std::optional<uint32_t> FindSlot(const std::wstring& dll, uint32_t table, uint32_t function, uint32_t entries);

struct LensSetup {
    Watch body;      // KernelLens: CCustomKernelEffect::GetSubgraphShaderLinkingBody
    Watch constants; // KernelConstants: CCustomKernelEffect::FillConstantBuffer
    uint32_t caches = 0; // CCustomKernelEffect::s_rgspCache
};

// Finds the setup in `symbols`, the symbols of `dwmcorePath`.
std::optional<LensSetup> FindLensSetup(const Symbols& symbols, const std::wstring& dwmcorePath, std::wstring& error);

// Finds the setup for System32's dwmcore.dll. Its PDB comes from `cache`
// (in the symbol server's layout), downloaded from Microsoft's symbol
// server the first time each build of dwmcore.dll is seen.
std::optional<LensSetup> PrepareLens(const std::wstring& cache, std::wstring& error);

// Makes `handshake` put the lens in and bend as `plan` says. A plan with no
// ranges pauses it: the lens kernels stay in and draw DWM's blur, so that it
// can bend again later without DWM building its effects anew (see
// docs/DWM.md, "Turning the lens on").
void ApplyLens(Handshake& handshake, const LensSetup& setup, const LensPlan& plan);

// Makes `handshake` take the lens out.
void RemoveLens(Handshake& handshake);

// Whether `handshake` has the lens bend anything.
bool LensBends(const Handshake& handshake);

} // namespace lumen::dwm
