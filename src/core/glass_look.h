// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// What the glass looks like, as plain data: a list of layers, from the bottom
// up, that the module turns into composition visuals.
// Keeping the recipe here, free of Windows calls, lets it be unit tested.

#pragma once

#include <cstdint>
#include <vector>

#include "core/settings.h"

namespace lumen {

// The look settings that reach the Explorer module.
struct GlassLook {
    float blur = 8.0f;       // frosting, in DIPs (Gaussian standard deviation), 0 to 30
    float tint = 0.2f;       // strength of the dark (or light) tint, 0 to 1
    float highlight = 0.6f;  // strength of the rim and sheen, 0 to 1
    bool lightTheme = false; // Windows' taskbar uses the light theme
    // Flipped by the controller when the lens in DWM changes. DWM fills an
    // effect's constants only when they change, so a backdrop it already
    // draws keeps the old lens; a new backdrop brush makes it build the
    // effect again, with the new one.
    bool lensEpoch = false;

    bool operator==(const GlassLook&) const = default;
};

// Limits every value to its range; NaN and infinity become defaults.
GlassLook Sanitize(GlassLook look);

GlassLook LookFromSettings(const Settings& settings, bool lightTheme);

// What the controller asks the module for: glass on or off, and its look.
struct GlassRequest {
    bool enabled = false;
    GlassLook look;

    bool operator==(const GlassRequest&) const = default;
};

// The request in 32 bits, so it fits in one posted window message: a shell
// process may be suspended, and a posted message waits for it to resume
// where a sent one fails. Blur keeps 0.1 DIP, tint and highlight 0.1%.
uint32_t PackGlassRequest(const GlassRequest& request);
GlassRequest UnpackGlassRequest(uint32_t packed);

struct Rgba {
    uint8_t a = 0, r = 0, g = 0, b = 0;
    bool operator==(const Rgba&) const = default;
};

struct GlassLayer {
    enum class Kind {
        Backdrop, // what is behind the taskbar, blurred and made more vivid
        Solid,    // one colour
        Gradient, // vertical gradient from `color` at the top to `endColor`
    };
    Kind kind = Kind::Solid;
    float top = 0.0f;         // DIPs from the top edge (from the bottom edge if fromBottom)
    bool fromBottom = false;  // place the layer against the bottom edge
    float height = 0.0f;      // DIPs; 0 means the full height
    Rgba color{};             // Solid, and the gradient's start
    Rgba endColor{};          // Gradient: colour at `gradientEnd`
    float gradientEnd = 1.0f; // Gradient: where it reaches endColor, 0 to 1 of the height
    float blur = 0.0f;        // Backdrop
    float saturation = 1.0f;  // Backdrop: 1 = unchanged, above 1 = more vivid
    bool lensEpoch = false;   // Backdrop: GlassLook::lensEpoch; a change makes the brush anew

    bool operator==(const GlassLayer&) const = default;
};

// Layers for one taskbar, bottom first. rasterScale is the display scale
// (1.25 at 125 %); the rim line is one physical pixel thick at any scale.
std::vector<GlassLayer> TaskbarGlassLayers(const GlassLook& look, float rasterScale);

// Layers for a panel that holds text, such as the Start menu: the same glass
// with a stronger tint, so text stays readable, a shorter sheen, and a faint
// rim on the bottom edge too. The module clips it to the panel's corners.
std::vector<GlassLayer> PanelGlassLayers(const GlassLook& look, float rasterScale);

// The tint given to Windows' own acrylic on a surface where nothing can go
// between the acrylic and its content (Alt+Tab, menus, Task View): the same
// strength as a panel's tint layer, with the acrylic's luminosity layer off.
struct AcrylicTint {
    Rgba color;              // opaque: the acrylic's TintColor
    double opacity = 0.0;    // TintOpacity
    double luminosity = 0.0; // TintLuminosityOpacity
    bool operator==(const AcrylicTint&) const = default;
};
AcrylicTint ShellAcrylicTint(const GlassLook& look);

// The light drawn over such a surface and its content: the soft glow under
// the top edge and the rims on the top and bottom edges. No backdrop, tint
// or sheen, which would cover the content.
std::vector<GlassLayer> EdgeLightLayers(const GlassLook& look, float rasterScale);

} // namespace lumen
