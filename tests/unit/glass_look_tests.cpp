// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#include "core/glass_look.h"
#include "test.h"

#include <cmath>
#include <limits>
#include <vector>

using namespace lumen;

namespace {

using Kind = GlassLayer::Kind;

int Count(const std::vector<GlassLayer>& layers, Kind kind) {
    int n = 0;
    for (const auto& layer : layers) n += layer.kind == kind ? 1 : 0;
    return n;
}

// The thinnest layer, which is the rim line. A layer with height 0 if there
// is none.
GlassLayer Rim(const std::vector<GlassLayer>& layers) {
    GlassLayer rim;
    for (const auto& layer : layers) {
        if (layer.height > 0.0f && (rim.height == 0.0f || layer.height < rim.height)) rim = layer;
    }
    return rim;
}

} // namespace

TEST(DefaultLookMatchesDefaultSettings) {
    CHECK(LookFromSettings(Settings{}, false) == GlassLook{});
}

TEST(LookFollowsSettings) {
    Settings s;
    s.blur = 12.0f;
    s.tint = 50.0f;
    s.highlight = 25.0f;
    const GlassLook look = LookFromSettings(s, true);
    CHECK(look.blur == 12.0f);
    CHECK(look.tint == 0.5f);
    CHECK(look.highlight == 0.25f);
    CHECK(look.lightTheme);
}

TEST(LookIsSanitized) {
    GlassLook look;
    look.blur = std::numeric_limits<float>::quiet_NaN();
    look.tint = 7.0f;
    look.highlight = -1.0f;
    const GlassLook out = Sanitize(look);
    CHECK(out.blur == GlassLook{}.blur);
    CHECK(out.tint == 1.0f);
    CHECK(out.highlight == 0.0f);
}

TEST(BackdropComesFirstAndFillsTheTaskbar) {
    const auto layers = TaskbarGlassLayers(GlassLook{}, 1.0f);
    CHECK(!layers.empty());
    CHECK(layers.front().kind == Kind::Backdrop);
    CHECK(layers.front().top == 0.0f && layers.front().height == 0.0f);
    CHECK(layers.front().blur == GlassLook{}.blur);
    CHECK(layers.front().saturation > 1.0f);
    CHECK(Count(layers, Kind::Backdrop) == 1);
}

TEST(TintIsDarkInDarkThemeAndLightInLightTheme) {
    GlassLook look;
    look.tint = 0.4f;
    const auto dark = TaskbarGlassLayers(look, 1.0f);
    look.lightTheme = true;
    const auto light = TaskbarGlassLayers(look, 1.0f);
    CHECK(dark.size() > 1 && light.size() > 1);
    CHECK(dark[1].kind == Kind::Solid && dark[1].height == 0.0f);
    CHECK(dark[1].color == (Rgba{102, 0, 0, 0}));
    CHECK(light[1].color == (Rgba{102, 255, 255, 255}));
}

TEST(NoTintAndNoHighlightLeaveOnlyTheBackdrop) {
    GlassLook look;
    look.tint = 0.0f;
    look.highlight = 0.0f;
    const auto layers = TaskbarGlassLayers(look, 1.0f);
    CHECK(layers.size() == 1u);
    CHECK(layers[0].kind == Kind::Backdrop);
}

TEST(NoHighlightMeansNoLightLayers) {
    GlassLook look;
    look.highlight = 0.0f;
    const auto layers = TaskbarGlassLayers(look, 1.0f);
    CHECK(Count(layers, Kind::Gradient) == 0);
    CHECK(Rim(layers).height == 0.0f);
}

TEST(RimIsOnePhysicalPixelAtAnyScale) {
    for (float scale : {1.0f, 1.25f, 1.5f, 2.0f, 3.5f}) {
        const GlassLayer rim = Rim(TaskbarGlassLayers(GlassLook{}, scale));
        CHECK(rim.top == 0.0f);
        CHECK(std::fabs(rim.height * scale - 1.0f) < 1e-5f);
    }
}

TEST(BadScaleIsTreatedAsOne) {
    for (float scale : {0.0f, -2.0f, 100.0f, std::numeric_limits<float>::quiet_NaN(),
                        std::numeric_limits<float>::infinity()}) {
        CHECK(Rim(TaskbarGlassLayers(GlassLook{}, scale)).height == 1.0f);
    }
}

TEST(HighlightScalesTheLight) {
    GlassLook weak;
    weak.highlight = 0.2f;
    GlassLook strong;
    strong.highlight = 1.0f;
    CHECK(Rim(TaskbarGlassLayers(weak, 1.0f)).color.a < Rim(TaskbarGlassLayers(strong, 1.0f)).color.a);
    // Light layers are white and fade out downwards.
    for (const auto& layer : TaskbarGlassLayers(strong, 1.0f)) {
        if (layer.kind != Kind::Gradient) continue;
        CHECK(layer.color.r == 255 && layer.color.g == 255 && layer.color.b == 255);
        CHECK(layer.endColor.a == 0);
        CHECK(layer.gradientEnd > 0.0f && layer.gradientEnd <= 1.0f);
    }
}

TEST(OutOfRangeLooksStillGiveSaneLayers) {
    GlassLook look;
    look.blur = 1e9f;
    look.tint = 1e9f;
    look.highlight = 1e9f;
    for (const auto& layer : TaskbarGlassLayers(look, 1.0f)) {
        CHECK(layer.blur >= 0.0f && layer.blur <= 30.0f);
        CHECK(layer.height >= 0.0f && layer.top >= 0.0f);
    }
}

TEST(PanelBackdropComesFirstAndFillsThePanel) {
    GlassLook look;
    look.blur = 12.0f;
    const auto layers = PanelGlassLayers(look, 1.0f);
    CHECK(!layers.empty());
    CHECK(layers[0].kind == Kind::Backdrop);
    CHECK(layers[0].height == 0.0f && layers[0].top == 0.0f);
    CHECK(layers[0].blur == 12.0f);
    CHECK(Count(layers, Kind::Backdrop) == 1);
}

TEST(PanelsAreTintedMoreThanTheTaskbar) {
    // Panels hold text, so their tint is stronger at every setting.
    for (const float tint : {0.0f, 0.2f, 0.5f, 0.9f}) {
        GlassLook look;
        look.tint = tint;
        const auto panel = PanelGlassLayers(look, 1.0f);
        CHECK(panel[1].kind == Kind::Solid && panel[1].height == 0.0f);
        CHECK(panel[1].color.a > 0);
        const auto taskbar = TaskbarGlassLayers(look, 1.0f);
        if (tint > 0.0f) CHECK(panel[1].color.a > taskbar[1].color.a);
    }
    GlassLook full;
    full.tint = 1.0f;
    CHECK(PanelGlassLayers(full, 1.0f)[1].color.a == 255);
    full.lightTheme = true;
    CHECK(PanelGlassLayers(full, 1.0f)[1].color.r == 255);
}

TEST(PanelsHaveARimOnTheBottomEdgeToo) {
    for (const float scale : {1.0f, 1.25f, 1.5f, 2.0f}) {
        const auto layers = PanelGlassLayers(GlassLook{}, scale);
        int top = 0, bottom = 0;
        uint8_t topAlpha = 0, bottomAlpha = 0;
        for (const auto& layer : layers) {
            if (layer.kind != Kind::Solid || layer.height == 0.0f) continue;
            CHECK(std::fabs(layer.height * scale - 1.0f) < 1e-5f); // one physical pixel
            if (layer.fromBottom) {
                ++bottom;
                bottomAlpha = layer.color.a;
            } else {
                ++top;
                topAlpha = layer.color.a;
            }
        }
        CHECK(top == 1 && bottom == 1);
        CHECK(bottomAlpha > 0 && bottomAlpha < topAlpha); // light comes from above
    }
}

TEST(PanelsWithoutHighlightAreJustFrostedAndTinted) {
    GlassLook look;
    look.highlight = 0.0f;
    const auto layers = PanelGlassLayers(look, 1.0f);
    CHECK(layers.size() == 2);
    CHECK(layers[0].kind == Kind::Backdrop && layers[1].kind == Kind::Solid);
}

TEST(OutOfRangePanelLooksStillGiveSaneLayers) {
    GlassLook look;
    look.blur = -1e9f;
    look.tint = std::numeric_limits<float>::infinity();
    look.highlight = std::numeric_limits<float>::quiet_NaN();
    for (const float scale : {0.0f, -1.0f, 100.0f, std::numeric_limits<float>::quiet_NaN()}) {
        for (const auto& layer : PanelGlassLayers(look, scale)) {
            CHECK(layer.blur >= 0.0f && layer.blur <= 30.0f);
            CHECK((layer.height >= 0.0f && layer.height <= 1.0f) || layer.height == 6.0f);
            CHECK(std::isfinite(layer.top) && layer.top >= 0.0f);
        }
    }
}

TEST(GlassRequestsSurviveTheMessage) {
    GlassRequest request;
    request.enabled = true;
    request.look.blur = 12.3f;
    request.look.tint = 0.456f;
    request.look.highlight = 0.789f;
    request.look.lightTheme = true;
    request.look.lensEpoch = true;
    const GlassRequest back = UnpackGlassRequest(PackGlassRequest(request));
    CHECK(back.enabled && back.look.lightTheme && back.look.lensEpoch);
    CHECK(std::fabs(back.look.blur - 12.3f) < 0.051f);
    CHECK(std::fabs(back.look.tint - 0.456f) < 0.0006f);
    CHECK(std::fabs(back.look.highlight - 0.789f) < 0.0006f);

    // Off, dark, and every value at the ends of its range.
    GlassRequest ends;
    ends.look.blur = 30.0f;
    ends.look.tint = 1.0f;
    ends.look.highlight = 0.0f;
    CHECK(UnpackGlassRequest(PackGlassRequest(ends)) == ends);
    ends.look.blur = 0.0f;
    ends.look.tint = 0.0f;
    ends.look.highlight = 1.0f;
    CHECK(UnpackGlassRequest(PackGlassRequest(ends)) == ends);
    CHECK(UnpackGlassRequest(PackGlassRequest(GlassRequest{})) == GlassRequest{});
}

TEST(GlassRequestsAreSanitized) {
    // Out-of-range values are limited before packing...
    GlassRequest wild;
    wild.look.blur = 1000.0f;
    wild.look.tint = -5.0f;
    wild.look.highlight = std::numeric_limits<float>::quiet_NaN();
    const GlassRequest back = UnpackGlassRequest(PackGlassRequest(wild));
    CHECK(back.look == Sanitize(wild.look)); // blur 30, tint 0, highlight back to its default
    // ...and any 32 bits from another process unpack to a valid look.
    for (uint32_t bits : {0xFFFFFFFFu, 0x7FFFFFFFu, 0x1FFu, 0x12345678u}) {
        const GlassLook look = UnpackGlassRequest(bits).look;
        CHECK(look == Sanitize(look));
    }
}

TEST(TheLensEpochChangesOnlyTheBackdrop) {
    // A new lens epoch makes the module build the backdrop brush again (so
    // DWM takes the new lens); every other layer stays as it is.
    GlassLook look;
    GlassLook flipped = look;
    flipped.lensEpoch = true;
    for (const bool panel : {false, true}) {
        const auto before = panel ? PanelGlassLayers(look, 1.25f) : TaskbarGlassLayers(look, 1.25f);
        const auto after = panel ? PanelGlassLayers(flipped, 1.25f) : TaskbarGlassLayers(flipped, 1.25f);
        CHECK(before.size() == after.size());
        for (size_t i = 0; i < before.size() && i < after.size(); ++i) {
            if (before[i].kind == Kind::Backdrop) {
                CHECK(!before[i].lensEpoch && after[i].lensEpoch);
                GlassLayer same = after[i];
                same.lensEpoch = false;
                CHECK(same == before[i]);
            } else {
                CHECK(before[i] == after[i]);
            }
        }
    }
}

TEST(ShellAcrylicTakesThePanelTint) {
    GlassLook look; // tint 0.2
    const AcrylicTint dark = ShellAcrylicTint(look);
    CHECK(dark.color == (Rgba{255, 0, 0, 0}));
    CHECK(std::fabs(dark.opacity - 0.4) < 1e-6); // 0.2 + 0.8 * 0.25, as the panels' tint layer
    CHECK(dark.luminosity == 0.0);
    // The same strength as the panel's tint layer.
    const auto panel = PanelGlassLayers(look, 1.0f);
    CHECK(panel.size() > 1 && std::abs(static_cast<int>(panel[1].color.a) -
                                       static_cast<int>(std::lround(dark.opacity * 255.0))) <= 1);
    look.lightTheme = true;
    CHECK(ShellAcrylicTint(look).color == (Rgba{255, 255, 255, 255}));
    look.tint = 1.0f;
    CHECK(ShellAcrylicTint(look).opacity == 1.0);
    look.tint = std::numeric_limits<float>::quiet_NaN(); // sanitized to the default
    CHECK(std::fabs(ShellAcrylicTint(look).opacity - 0.4) < 1e-6);
}

TEST(EdgeLightCoversNoContent) {
    GlassLook look;
    const auto layers = EdgeLightLayers(look, 1.25f);
    CHECK(layers.size() == 3);
    for (const GlassLayer& layer : layers) {
        CHECK(layer.kind != Kind::Backdrop);
        // Only thin bands along the edges, never the full height.
        CHECK(layer.height > 0.0f && layer.height <= 6.0f);
        CHECK(layer.color.r == 255 && layer.color.g == 255 && layer.color.b == 255);
    }
    CHECK(Count(layers, Kind::Gradient) == 1);
    look.highlight = 0.0f;
    CHECK(EdgeLightLayers(look, 1.25f).empty());
}
