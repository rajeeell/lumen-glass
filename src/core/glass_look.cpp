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

// Panels hold text, so their tint is stronger: this much of what the tint
// setting leaves clear is tinted too.
constexpr float kPanelExtraTint = 0.25f;
constexpr float kPanelSheenAlpha = 0.14f;
constexpr float kPanelSheenEnd = 0.3f;
constexpr float kPanelBottomRimAlpha = 0.3f;

float SafeScale(float rasterScale) {
    return std::isfinite(rasterScale) && rasterScale >= 0.5f && rasterScale <= 8.0f ? rasterScale : 1.0f;
}

GlassLayer Backdrop(const GlassLook& look) {
    GlassLayer backdrop;
    backdrop.kind = GlassLayer::Kind::Backdrop;
    backdrop.blur = look.blur;
    backdrop.saturation = kSaturation;
    backdrop.lensEpoch = look.lensEpoch;
    return backdrop;
}

// Darkens the glass in the dark theme and lightens it in the light theme, so
// icons and text stay readable on any background.
GlassLayer Tint(const GlassLook& look, float strength) {
    GlassLayer tint;
    tint.kind = GlassLayer::Kind::Solid;
    const uint8_t level = look.lightTheme ? 255 : 0;
    tint.color = {Alpha(strength), level, level, level};
    return tint;
}

// White fading out downwards. height 0 means the full height.
GlassLayer WhiteFade(float alpha, float height, float gradientEnd) {
    GlassLayer layer;
    layer.kind = GlassLayer::Kind::Gradient;
    layer.height = height;
    layer.color = {Alpha(alpha), 255, 255, 255};
    layer.endColor = {0, 255, 255, 255};
    layer.gradientEnd = gradientEnd;
    return layer;
}

// A white line one physical pixel thick along the top or bottom edge.
GlassLayer Line(float alpha, float rasterScale, bool fromBottom) {
    GlassLayer line;
    line.kind = GlassLayer::Kind::Solid;
    line.height = 1.0f / rasterScale;
    line.fromBottom = fromBottom;
    line.color = {Alpha(alpha), 255, 255, 255};
    return line;
}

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

// Bits: 0-8 blur in tenths (0-300), 9-18 tint in thousandths (0-1000),
// 19-28 highlight in thousandths, 29 light theme, 30 lens epoch, 31 glass on.
// (Modules before bit 30 ignore it.)
uint32_t PackGlassRequest(const GlassRequest& request) {
    const GlassLook look = Sanitize(request.look);
    const auto blur = static_cast<uint32_t>(std::lround(look.blur * 10.0f));
    const auto tint = static_cast<uint32_t>(std::lround(look.tint * 1000.0f));
    const auto highlight = static_cast<uint32_t>(std::lround(look.highlight * 1000.0f));
    return (blur & 0x1FFu) | ((tint & 0x3FFu) << 9) | ((highlight & 0x3FFu) << 19) |
           (look.lightTheme ? 1u << 29 : 0u) | (look.lensEpoch ? 1u << 30 : 0u) | (request.enabled ? 1u << 31 : 0u);
}

GlassRequest UnpackGlassRequest(uint32_t packed) {
    GlassRequest request;
    request.enabled = (packed >> 31) != 0;
    request.look.blur = static_cast<float>(packed & 0x1FFu) / 10.0f;
    request.look.tint = static_cast<float>((packed >> 9) & 0x3FFu) / 1000.0f;
    request.look.highlight = static_cast<float>((packed >> 19) & 0x3FFu) / 1000.0f;
    request.look.lightTheme = ((packed >> 29) & 1u) != 0;
    request.look.lensEpoch = ((packed >> 30) & 1u) != 0;
    request.look = Sanitize(request.look); // bits from another process are not trusted
    return request;
}

std::vector<GlassLayer> TaskbarGlassLayers(const GlassLook& input, float rasterScale) {
    const GlassLook look = Sanitize(input);
    rasterScale = SafeScale(rasterScale);

    std::vector<GlassLayer> layers;
    layers.push_back(Backdrop(look));
    if (look.tint > 0.0f) layers.push_back(Tint(look, look.tint));

    // Light catching the glass: a broad sheen, a soft glow under the top
    // edge, and a thin bright rim on the edge itself.
    if (look.highlight > 0.0f) {
        layers.push_back(WhiteFade(kSheenAlpha * look.highlight, 0.0f, kSheenEnd));
        layers.push_back(WhiteFade(kGlowAlpha * look.highlight, kGlowHeight, 1.0f));
        layers.push_back(Line(kRimAlpha * look.highlight, rasterScale, false));
    }
    return layers;
}

std::vector<GlassLayer> PanelGlassLayers(const GlassLook& input, float rasterScale) {
    const GlassLook look = Sanitize(input);
    rasterScale = SafeScale(rasterScale);

    std::vector<GlassLayer> layers;
    layers.push_back(Backdrop(look));
    layers.push_back(Tint(look, look.tint + (1.0f - look.tint) * kPanelExtraTint));
    if (look.highlight > 0.0f) {
        layers.push_back(WhiteFade(kPanelSheenAlpha * look.highlight, 0.0f, kPanelSheenEnd));
        layers.push_back(WhiteFade(kGlowAlpha * look.highlight, kGlowHeight, 1.0f));
        layers.push_back(Line(kRimAlpha * look.highlight, rasterScale, false));
        layers.push_back(Line(kPanelBottomRimAlpha * look.highlight, rasterScale, true));
    }
    return layers;
}

AcrylicTint ShellAcrylicTint(const GlassLook& input) {
    const GlassLook look = Sanitize(input);
    AcrylicTint tint;
    const uint8_t level = look.lightTheme ? 255 : 0;
    tint.color = {255, level, level, level};
    tint.opacity = look.tint + (1.0f - look.tint) * kPanelExtraTint;
    tint.luminosity = 0.0;
    return tint;
}

std::vector<GlassLayer> EdgeLightLayers(const GlassLook& input, float rasterScale) {
    const GlassLook look = Sanitize(input);
    rasterScale = SafeScale(rasterScale);
    std::vector<GlassLayer> layers;
    if (look.highlight > 0.0f) {
        layers.push_back(WhiteFade(kGlowAlpha * look.highlight, kGlowHeight, 1.0f));
        layers.push_back(Line(kRimAlpha * look.highlight, rasterScale, false));
        layers.push_back(Line(kPanelBottomRimAlpha * look.highlight, rasterScale, true));
    }
    return layers;
}

} // namespace lumen
