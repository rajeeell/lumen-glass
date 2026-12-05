// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <string>

#include "core/text.h"

namespace lumen {

// User settings, stored in settings.ini. See docs/CONFIGURATION.md.
struct Settings {
    bool enabled = true; // master switch

    // Which surfaces get glass.
    bool taskbar = true;
    bool start = true;
    bool flyouts = true; // quick settings, notification center, context menus
    bool windows = true; // app window title bars and frames

    // Look of the glass, in DIPs.
    float blur = 8.0f;       // frosting (Gaussian standard deviation), 0 to 30
    float tint = 20.0f;       // darkening (or lightening, in the light theme), 0 to 100 %
    float highlight = 60.0f;  // brightness of the rim and sheen, 0 to 100 %
    float refraction = 14.0f; // how far the edge bends the background, 0 to 40 (not used yet)

    bool operator==(const Settings&) const = default;
};

// Limits every value to its supported range; NaN and infinity become defaults.
Settings Sanitize(Settings settings);

// Reads settings from an INI document. Missing or invalid values keep their
// defaults, so a broken file can never produce an unusable configuration.
Settings SettingsFromIni(const IniDocument& ini);

// The commented settings file written on first run.
std::wstring DefaultSettingsText();

// Parses "1/0", "true/false", "yes/no", "on/off" (any case).
bool ParseBool(std::wstring_view text, bool fallback);

// Parses a decimal number. The whole text must be a number, else fallback.
float ParseFloat(std::wstring_view text, float fallback);

} // namespace lumen
