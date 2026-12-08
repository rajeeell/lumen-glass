// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#include "core/refraction.h"
#include "test.h"

#include <cmath>
#include <limits>

using namespace lumen;

namespace {

const RectF kShape{0.0f, 0.0f, 200.0f, 100.0f};
constexpr float kRadius = 20.0f;

Lens TestLens() {
    Lens lens;
    lens.strength = 10.0f;
    lens.bevel = 16.0f;
    lens.dispersion = 0.1f;
    lens.light = 0.5f;
    return lens;
}

bool Same(Vec2 a, float x, float y) { return std::fabs(a.x - x) < 1e-4f && std::fabs(a.y - y) < 1e-4f; }

} // namespace

TEST(NoRefractionSettingMeansNoLens) {
    const Lens lens = LensFromSettings(0.0f, 1.0f, 1.0f);
    CHECK(lens.strength == 0.0f && lens.bevel == 0.0f && lens.light == 0.0f);
    const LensSample s = LensAt(1.0f, 50.0f, kShape, kRadius, lens);
    CHECK(Same(s.green, 1.0f, 50.0f) && s.light == 0.0f);
}

TEST(LensFollowsSettingsAndScale) {
    const Lens lens = LensFromSettings(14.0f, 0.6f, 1.5f);
    CHECK(std::fabs(lens.strength - 21.0f) < 1e-4f); // 14 DIPs at 150 %
    CHECK(lens.bevel > lens.strength);
    CHECK(lens.dispersion > 0.0f && lens.dispersion < 0.2f);
    CHECK(lens.light > 0.0f && lens.light < 0.6f);
    // Out-of-range and broken values are limited.
    CHECK(LensFromSettings(1000.0f, 5.0f, 1.0f).strength == 40.0f);
    CHECK(LensFromSettings(std::numeric_limits<float>::quiet_NaN(), 0.5f, 1.0f).strength == 0.0f);
    CHECK(LensFromSettings(10.0f, 0.5f, std::numeric_limits<float>::infinity()).strength == 10.0f);
}

TEST(MiddleAndOutsideAreNotBent) {
    const Lens lens = TestLens();
    for (const Vec2 p : {Vec2{100.0f, 50.0f}, Vec2{60.0f, 40.0f}, Vec2{-5.0f, 50.0f}, Vec2{250.0f, 10.0f}}) {
        const LensSample s = LensAt(p.x, p.y, kShape, kRadius, lens);
        CHECK(Same(s.red, p.x, p.y) && Same(s.green, p.x, p.y) && Same(s.blue, p.x, p.y));
        CHECK(s.light == 0.0f);
    }
}

TEST(EdgesReadFromFurtherOut) {
    const Lens lens = TestLens();
    // Just inside each straight edge, the backdrop is read outward of it.
    CHECK(LensAt(0.5f, 50.0f, kShape, kRadius, lens).green.x < 0.5f);    // left
    CHECK(LensAt(199.5f, 50.0f, kShape, kRadius, lens).green.x > 199.5f); // right
    CHECK(LensAt(100.0f, 0.5f, kShape, kRadius, lens).green.y < 0.5f);   // top
    CHECK(LensAt(100.0f, 99.5f, kShape, kRadius, lens).green.y > 99.5f);  // bottom
    // At a straight edge the shift is straight across it.
    CHECK(LensAt(100.0f, 0.5f, kShape, kRadius, lens).green.x == 100.0f);
    // In a corner it points away from the corner's centre.
    const LensSample corner = LensAt(8.0f, 8.0f, kShape, kRadius, lens);
    CHECK(corner.green.x < 8.0f && corner.green.y < 8.0f);
    CHECK(std::fabs((8.0f - corner.green.x) - (8.0f - corner.green.y)) < 1e-4f); // diagonal
}

TEST(ShiftFadesInwardWithoutFolding) {
    const Lens lens = TestLens();
    float previousShift = 1e9f;
    float previousRead = -1e9f;
    for (float y = 0.25f; y < 30.0f; y += 0.25f) {
        const float read = LensAt(100.0f, y, kShape, kRadius, lens).green.y;
        const float shift = y - read;
        CHECK(shift >= 0.0f && shift <= lens.strength + 1e-4f);
        CHECK(shift <= previousShift + 1e-5f); // never grows inward
        CHECK(read > previousRead);            // deeper pixels read deeper
        previousShift = shift;
        previousRead = read;
    }
    CHECK(previousShift == 0.0f); // past the band: flat
}

TEST(SmallGlassBendsOnlyItsRim) {
    const Lens lens = TestLens(); // a band of 16, shift 10
    // 24 tall: the band may take a quarter of that, 6, and the shift
    // narrows with it to 10 * 6 / 16.
    const RectF small{0.0f, 0.0f, 200.0f, 24.0f};
    const float edge = 0.0f + 1e-3f;
    CHECK(std::fabs((edge - LensAt(100.0f, edge, small, 4.0f, lens).green.y) - 10.0f * 6.0f / 16.0f) < 0.01f);
    CHECK(Same(LensAt(100.0f, 6.5f, small, 4.0f, lens).green, 100.0f, 6.5f));  // past the band
    CHECK(Same(LensAt(100.0f, 12.0f, small, 4.0f, lens).green, 100.0f, 12.0f)); // the middle
    // Still never folds.
    float previousRead = -1e9f;
    for (float y = 0.25f; y < 12.0f; y += 0.25f) {
        const float read = LensAt(100.0f, y, small, 4.0f, lens).green.y;
        CHECK(read > previousRead);
        previousRead = read;
    }
    // A glass big enough keeps the full band.
    CHECK(LensAt(100.0f, 15.0f, kShape, kRadius, lens).green.y < 15.0f);
}

TEST(BlueBendsMostAndRedLeast) {
    const Lens lens = TestLens();
    const LensSample s = LensAt(100.0f, 1.0f, kShape, kRadius, lens);
    CHECK(s.blue.y < s.green.y && s.green.y < s.red.y);
    Lens plain = lens;
    plain.dispersion = 0.0f;
    const LensSample p = LensAt(100.0f, 1.0f, kShape, kRadius, plain);
    CHECK(Same(p.red, p.green.x, p.green.y) && Same(p.blue, p.green.x, p.green.y));
}

TEST(LightIsStrongestOnTheTopEdge) {
    const Lens lens = TestLens();
    const float top = LensAt(100.0f, 0.5f, kShape, kRadius, lens).light;
    const float side = LensAt(0.5f, 50.0f, kShape, kRadius, lens).light;
    const float bottom = LensAt(100.0f, 99.5f, kShape, kRadius, lens).light;
    CHECK(top > side && side > 0.0f);
    CHECK(std::fabs(side - bottom) < 1e-5f); // facing down gets only the base light
    CHECK(top <= lens.light);
    // It fades inward too.
    CHECK(LensAt(100.0f, 8.0f, kShape, kRadius, lens).light < top);
}

TEST(BrokenLensesAndShapesAreHarmless) {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    Lens lens = TestLens();
    lens.strength = nan;
    CHECK(Same(LensAt(1.0f, 1.0f, kShape, kRadius, lens).green, 1.0f, 1.0f));
    lens = TestLens();
    lens.bevel = -3.0f;
    CHECK(Same(LensAt(1.0f, 1.0f, kShape, kRadius, lens).green, 1.0f, 1.0f));
    lens = TestLens();
    lens.dispersion = nan;
    lens.light = nan;
    const LensSample s = LensAt(100.0f, 1.0f, kShape, kRadius, lens);
    CHECK(std::isfinite(s.red.y) && std::isfinite(s.blue.y) && s.light == 0.0f);
    CHECK(Same(LensAt(1.0f, 1.0f, RectF{}, kRadius, TestLens()).green, 1.0f, 1.0f));
    CHECK(std::isfinite(LensAt(1.0f, 1.0f, kShape, nan, TestLens()).green.x));
}
