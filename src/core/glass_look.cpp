// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#include "core/glass_look.h"

#include <algorithm>
#include <cmath>

namespace lumen {

namespace {

float ClampOr(float value, float lo, float hi, float fallback) {
    if (!std::isfinite(value)) return fallback;
    return std::clamp(value, lo, hi);
}

uint8_t Alpha(float fraction) {
    return static_cast<uint8_t>(std::lround(std::clamp(fraction, 0.0f, 1.0f) * 255.0f));
}

// How vivid the colours behind the glass become.
constexpr float kSaturation = 1.5f;

// Strength of each light effect at highlight = 1.
constexpr float kRimAlpha = 0.92f;   // the bright line along the top edge
constexpr float kGlowAlpha = 0.45f;  // the soft glow just under it
constexpr float kSheenAlpha = 0.22f; // the broad sheen over the top half
constexpr float kGlowHeight = 6.0f;  // DIPs
constexpr float kSheenEnd = 0.6f;    // of the height

} // namespace

GlassLook Sanitize(GlassLook look) {
    const GlassLook defaults;
    look.blur = ClampOr(look.blur, 0.0f, 30.0f, defaults.blur);
    look.tint = ClampOr(look.tint, 0.0f, 1.0f, defaults.tint);
    look.highlight = ClampOr(look.highlight, 0.0f, 1.0f, defaults.highlight);
    return look;
}

GlassLook LookFromSettings(const Settings& settings, bool lightTheme) {
    GlassLook look;
    look.blur = settings.blur;
    look.tint = settings.tint / 100.0f;
    look.highlight = settings.highlight / 100.0f;
    look.lightTheme = lightTheme;
    return Sanitize(look);
}

std::vector<GlassLayer> TaskbarGlassLayers(const GlassLook& input, float rasterScale) {
    const GlassLook look = Sanitize(input);
    if (!std::isfinite(rasterScale) || rasterScale < 0.5f || rasterScale > 8.0f) rasterScale = 1.0f;

    std::vector<GlassLayer> layers;

    GlassLayer backdrop;
    backdrop.kind = GlassLayer::Kind::Backdrop;
    backdrop.blur = look.blur;
    backdrop.saturation = kSaturation;
    layers.push_back(backdrop);

    // Tint: darkens the glass in the dark theme and lightens it in the light
    // theme, so the taskbar's icons and text stay readable on any background.
    if (look.tint > 0.0f) {
        GlassLayer tint;
        tint.kind = GlassLayer::Kind::Solid;
        const uint8_t level = look.lightTheme ? 255 : 0;
        tint.color = {Alpha(look.tint), level, level, level};
        layers.push_back(tint);
    }

    // Light catching the glass: a broad sheen, a soft glow under the top
    // edge, and a thin bright rim on the edge itself.
    if (look.highlight > 0.0f) {
        GlassLayer sheen;
        sheen.kind = GlassLayer::Kind::Gradient;
        sheen.color = {Alpha(kSheenAlpha * look.highlight), 255, 255, 255};
        sheen.endColor = {0, 255, 255, 255};
        sheen.gradientEnd = kSheenEnd;
        layers.push_back(sheen);

        GlassLayer glow;
        glow.kind = GlassLayer::Kind::Gradient;
        glow.height = kGlowHeight;
        glow.color = {Alpha(kGlowAlpha * look.highlight), 255, 255, 255};
        glow.endColor = {0, 255, 255, 255};
        layers.push_back(glow);

        GlassLayer rim;
        rim.kind = GlassLayer::Kind::Solid;
        rim.height = 1.0f / rasterScale;
        rim.color = {Alpha(kRimAlpha * look.highlight), 255, 255, 255};
        layers.push_back(rim);
    }
    return layers;
}

} // namespace lumen
