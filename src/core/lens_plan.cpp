// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#include "core/lens_plan.h"

#include <algorithm>
#include <cmath>

namespace lumen {

namespace {

// DWM blurs at half resolution: a texel is two pixels.
float Texels(float dips, float scale) { return dips * scale / 2.0f; }

void Add(std::vector<SigmaRange>& ranges, SigmaRange range) {
    if (range.to <= 0.0f || ranges.size() >= kMaxSigmaRanges) return;
    if (std::find(ranges.begin(), ranges.end(), range) == ranges.end()) ranges.push_back(range);
}

} // namespace

LensPlan PlanLens(const Settings& raw, const std::vector<float>& rawScales) {
    const Settings settings = Sanitize(raw);
    LensPlan plan;
    const bool taskbar = settings.taskbar && settings.blur > 0.0f;
    const bool shell = settings.start || settings.flyouts;
    if (!settings.enabled || settings.refraction <= 0.0f || (!taskbar && !shell)) return plan;

    std::vector<float> scales;
    for (float scale : rawScales) {
        if (std::isfinite(scale) && scale >= 0.5f && scale <= 5.0f) scales.push_back(scale);
    }
    if (scales.empty()) scales.push_back(1.0f);

    // Each display's own pair of ranges, primary first, so that when there
    // are more displays than room the primary's are kept.
    for (float scale : scales) {
        if (taskbar) {
            const float sigma = Texels(settings.blur, scale);
            Add(plan.ranges, {sigma * (1.0f - kOwnBlurSlack), sigma * (1.0f + kOwnBlurSlack)});
        }
        if (shell) Add(plan.ranges, {Texels(kShellBlurFrom, scale), Texels(kShellBlurTo, scale)});
    }

    const float primary = scales.front();
    plan.bend = Texels(settings.refraction, primary);
    plan.band = plan.bend * 1.5f;
    plan.radius = Texels(kCornerRadius, primary);
    plan.dispersion = kDispersion;
    return plan;
}

} // namespace lumen
