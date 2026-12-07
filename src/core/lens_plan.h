// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// What the lens in DWM should bend, and how, from the user's settings and
// the displays' scales (see docs/DWM.md, "Which kernels"). Pure: the DWM
// host turns the plan into the module's handshake.

#pragma once

#include <vector>

#include "core/settings.h"

namespace lumen {

// A range of blur strengths: the Gaussian's standard deviation, in texels of
// the half-resolution texture DWM blurs.
struct SigmaRange {
    float from = 0.0f;
    float to = 0.0f;
    bool operator==(const SigmaRange&) const = default;
};

struct LensPlan {
    std::vector<SigmaRange> ranges; // empty: no lens
    // The shape, in texels (see lens_kernel.hlsl).
    float band = 0.0f;
    float bend = 0.0f;
    float radius = 0.0f;
    float dispersion = 0.0f;
};

// The most ranges the module takes (kLensKernels).
inline constexpr size_t kMaxSigmaRanges = 8;

// The shell's acrylic (Start, the flyouts, Search, Alt+Tab and the rest) and
// Widgets' blur, in DIPs: measured at 6.897 and 6.667 texels at 125%, about
// 11.0 and 10.7 DIPs. The range leaves room on both sides.
inline constexpr float kShellBlurFrom = 10.4f;
inline constexpr float kShellBlurTo = 11.4f;

// The taskbar's glass is the Explorer module's blur of `settings.blur` DIPs;
// a range of 2% each way covers rounding.
inline constexpr float kOwnBlurSlack = 0.02f;

// Windows 11's corner radius for flyouts and Start, in DIPs.
inline constexpr float kCornerRadius = 8.0f;

// How far apart red and blue bend, as a share of the bend.
inline constexpr float kDispersion = 0.3f;

// The plan for these settings and these displays (each display's scale:
// 1.0 at 96 DPI, 1.25 at 120). The shape follows the first scale (the
// primary display's). No lens if the glass is off, Refraction is 0, or no
// surface that the lens reaches is on.
LensPlan PlanLens(const Settings& settings, const std::vector<float>& scales);

} // namespace lumen
