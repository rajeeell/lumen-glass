// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#include "core/refraction.h"

#include <algorithm>
#include <cmath>

namespace lumen {

namespace {

float Finite(float value, float fallback) { return std::isfinite(value) ? value : fallback; }

// Width of the band that bends, per DIP of shift: a wider band squeezes the
// backdrop more gently.
constexpr float kBevelPerStrength = 1.6f;
constexpr float kMinBevel = 4.0f;       // DIPs
constexpr float kDispersion = 0.08f;    // a faint coloured fringe
constexpr float kLightPerHighlight = 0.55f;

} // namespace

Lens LensFromSettings(float refraction, float highlight, float rasterScale) {
    const float scale = std::isfinite(rasterScale) && rasterScale >= 0.5f && rasterScale <= 8.0f ? rasterScale : 1.0f;
    const float strength = std::clamp(Finite(refraction, 0.0f), 0.0f, 40.0f);
    Lens lens;
    if (strength == 0.0f) return lens;
    lens.strength = strength * scale;
    lens.bevel = std::max(kMinBevel, strength * kBevelPerStrength) * scale;
    lens.dispersion = kDispersion;
    lens.light = std::clamp(Finite(highlight, 0.0f), 0.0f, 1.0f) * kLightPerHighlight;
    return lens;
}

LensSample LensAt(float px, float py, const RectF& shape, float radius, const Lens& lens) {
    LensSample sample;
    sample.red = sample.green = sample.blue = Vec2{px, py};
    float strength = Finite(lens.strength, 0.0f);
    float bevel = Finite(lens.bevel, 0.0f);
    if (!(strength > 0.0f) || !(bevel > 0.0f) || shape.Empty()) return sample;
    // A small glass: a narrower band, and a gentler shift with it.
    const float widest = kMaxBevelShare * std::min(shape.Width(), shape.Height()) * 0.5f;
    if (bevel > widest) {
        strength *= widest / bevel;
        bevel = widest;
    }

    Vec2 n;
    const float d = RoundedRectDistance(px, py, shape, radius, &n);
    if (!(d < 0.0f) || -d >= bevel) return sample;

    // 1 at the edge, 0 at the inner end of the band, eased into the flat
    // middle. The squeeze never folds the backdrop over: moving inward, the
    // depth grows while the shift shrinks, so deeper pixels always read
    // deeper.
    const float t = 1.0f + d / bevel;
    const float shift = t * t * strength;
    const float dispersion = std::clamp(Finite(lens.dispersion, 0.0f), 0.0f, 0.5f);
    auto at = [&](float factor) { return Vec2{px + n.x * shift * factor, py + n.y * shift * factor}; };
    sample.red = at(1.0f - dispersion);
    sample.green = at(1.0f);
    sample.blue = at(1.0f + dispersion);

    // Light comes from above: brightest where the rim faces up, faint where
    // it faces down, and only in the outer part of the band.
    const float facing = 0.35f + 0.65f * std::max(0.0f, -n.y);
    sample.light = std::clamp(Finite(lens.light, 0.0f), 0.0f, 1.0f) * facing * t * t * t;
    return sample;
}

} // namespace lumen
