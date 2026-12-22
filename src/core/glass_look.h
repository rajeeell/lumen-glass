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
// where a sent one fails. Blur keeps 0.1 DIP, tint 0.1%.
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
    };
    Kind kind = Kind::Solid;
    Rgba color{};             // Solid
    float blur = 0.0f;        // Backdrop
    float saturation = 1.0f;  // Backdrop: 1 = unchanged, above 1 = more vivid
    bool lensEpoch = false;   // Backdrop: GlassLook::lensEpoch; a change makes the brush anew

    bool operator==(const GlassLayer&) const = default;
};

// Layers for one taskbar, bottom first.
std::vector<GlassLayer> TaskbarGlassLayers(const GlassLook& look);

// Layers for a panel that holds text, such as the Start menu: the same glass
// with a stronger tint, so text stays readable. The module clips it to the
// panel's corners.
std::vector<GlassLayer> PanelGlassLayers(const GlassLook& look);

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

} // namespace lumen
