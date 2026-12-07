// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#include "core/geometry.h"
#include "test.h"

#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

using namespace lumen;

TEST(IntersectReturnsOverlap) {
    const RectF r = Intersect(RectF{0, 0, 10, 10}, RectF{5, 5, 20, 20});
    CHECK(r.left == 5 && r.top == 5 && r.right == 10 && r.bottom == 10);
}

TEST(IntersectOfDisjointRectsIsEmpty) {
    CHECK(Intersect(RectF{0, 0, 10, 10}, RectF{20, 20, 30, 30}).Empty());
}

TEST(InflateGrowsEverySide) {
    const RectF r = Inflate(RectF{10, 10, 20, 20}, 2, 3);
    CHECK(r.left == 8 && r.top == 7 && r.right == 22 && r.bottom == 23);
}

TEST(RoundedRectDistanceSigns) {
    const RectF rect{0, 0, 100, 40};
    CHECK(RoundedRectDistance(50, 20, rect, 10, nullptr) < 0);
    CHECK(RoundedRectDistance(150, 20, rect, 10, nullptr) > 0);
    CHECK_NEAR(RoundedRectDistance(100, 20, rect, 10, nullptr), 0.0f, 1e-4f);
}

TEST(RoundedRectDistanceRespectsCorners) {
    const RectF rect{0, 0, 100, 40};
    CHECK(RoundedRectDistance(0.5f, 0.5f, rect, 10, nullptr) > 0);
    CHECK(RoundedRectDistance(0.5f, 0.5f, rect, 0, nullptr) < 0);
}

TEST(RoundedRectRadiusIsClampedToHalfTheShortSide) {
    const RectF rect{0, 0, 100, 40};
    // A radius larger than the shape behaves like a pill, not like garbage.
    CHECK_NEAR(RoundedRectDistance(50, 0, rect, 500, nullptr), 0.0f, 1e-4f);
    CHECK(RoundedRectDistance(50, 20, rect, 500, nullptr) < 0);
}

TEST(RoundedRectNormalPointsOutward) {
    const RectF rect{0, 0, 100, 40};
    Vec2 n;
    RoundedRectDistance(98, 20, rect, 10, &n);
    CHECK_NEAR(n.x, 1.0f, 1e-4f);
    CHECK_NEAR(n.y, 0.0f, 1e-4f);
    RoundedRectDistance(50, 1, rect, 10, &n);
    CHECK_NEAR(n.y, -1.0f, 1e-4f);
    RoundedRectDistance(2, 2, rect, 10, &n);
    CHECK(n.x < 0 && n.y < 0);
    CHECK_NEAR(n.x * n.x + n.y * n.y, 1.0f, 1e-4f);
}

TEST(DegenerateRectDoesNotProduceNaN) {
    const RectF empty{5, 5, 5, 5};
    Vec2 n;
    const float d = RoundedRectDistance(5, 5, empty, 3, &n);
    CHECK(std::isfinite(d) && std::isfinite(n.x) && std::isfinite(n.y));
}

TEST(RefractionMapIsNeutralInTheMiddleAndOutside) {
    const int w = 120, h = 60;
    std::vector<uint32_t> map(w * h);
    BuildRefractionMap(map.data(), w, h, w, RectF{10, 10, 110, 50}, 12, 10, 8);
    const Vec2 middle = DecodeRefractionPixel(map[30 * w + 60], 8);
    CHECK_NEAR(middle.x, 0.0f, 0.1f);
    CHECK_NEAR(middle.y, 0.0f, 0.1f);
    const Vec2 outside = DecodeRefractionPixel(map[2 * w + 2], 8);
    CHECK_NEAR(outside.x, 0.0f, 0.1f);
    CHECK_NEAR(outside.y, 0.0f, 0.1f);
    CHECK((map[0] >> 24) == 0xFF);
}

TEST(RefractionMapBendsOutwardAtTheEdge) {
    const int w = 120, h = 60;
    std::vector<uint32_t> map(w * h);
    BuildRefractionMap(map.data(), w, h, w, RectF{10, 10, 110, 50}, 12, 10, 8);
    const Vec2 rightEdge = DecodeRefractionPixel(map[30 * w + 109], 8);
    CHECK(rightEdge.x > 4.0f);
    CHECK_NEAR(rightEdge.y, 0.0f, 0.1f);
    const Vec2 topEdge = DecodeRefractionPixel(map[10 * w + 60], 8);
    CHECK(topEdge.y < -4.0f);
}

TEST(RefractionMapHonoursStride) {
    const int w = 16, h = 8, stride = 20;
    std::vector<uint32_t> map(stride * h, 0x12345678u);
    BuildRefractionMap(map.data(), w, h, stride, RectF{0, 0, 16, 8}, 2, 3, 4);
    for (int y = 0; y < h; ++y) {
        for (int x = w; x < stride; ++x) CHECK(map[y * stride + x] == 0x12345678u); // padding untouched
    }
}

TEST(RefractionMapRejectsBadInput) {
    std::vector<uint32_t> map(4, 7u);
    BuildRefractionMap(map.data(), 2, 2, 1, RectF{0, 0, 2, 2}, 1, 1, 1); // stride < width
    BuildRefractionMap(nullptr, 2, 2, 2, RectF{0, 0, 2, 2}, 1, 1, 1);
    BuildRefractionMap(map.data(), -1, 2, 2, RectF{0, 0, 2, 2}, 1, 1, 1);
    for (uint32_t pixel : map) CHECK(pixel == 7u);
}

TEST(RefractionMapWithZeroOrNaNOffsetIsNeutral) {
    std::vector<uint32_t> map(16 * 16);
    BuildRefractionMap(map.data(), 16, 16, 16, RectF{0, 0, 16, 16}, 4, 4, 0);
    for (uint32_t pixel : map) CHECK(pixel == 0xFF808080u);
    BuildRefractionMap(map.data(), 16, 16, 16, RectF{0, 0, 16, 16}, 4,
                       std::numeric_limits<float>::quiet_NaN(), 4);
    for (uint32_t pixel : map) CHECK(pixel == 0xFF808080u);
}

TEST(ApproachConvergesAndSnaps) {
    float value = 1.0f;
    for (int i = 0; i < 120; ++i) value = Approach(value, 1.5f, 1.0f / 60.0f, 16.0f);
    CHECK(value == 1.5f);
    CHECK(Approach(1.0f, 1.0f, 0.016f, 16.0f) == 1.0f);
}

TEST(ApproachIgnoresInvalidTime) {
    CHECK(Approach(1.0f, 2.0f, 0.0f, 16.0f) == 1.0f);
    CHECK(Approach(1.0f, 2.0f, -1.0f, 16.0f) == 1.0f);
    CHECK(Approach(1.0f, 2.0f, std::numeric_limits<float>::quiet_NaN(), 16.0f) == 1.0f);
}

TEST(CoverageIsFullInsideAndNoneOutside) {
    const RectF r{10, 10, 30, 20};
    CHECK(RoundedRectCoverage(20.5f, 15.5f, r, 4) == 1.0f);
    CHECK(RoundedRectCoverage(40.5f, 15.5f, r, 4) == 0.0f);
    // A pixel centred on the edge is half covered.
    CHECK(std::abs(RoundedRectCoverage(10.0f, 15.0f, r, 4) - 0.5f) < 1e-4f);
    // The corner is cut by the radius.
    CHECK(RoundedRectCoverage(10.5f, 10.5f, r, 4) == 0.0f);
    CHECK(RoundedRectCoverage(10.5f, 10.5f, r, 0) == 1.0f);
}

TEST(OutlineCoversOnlyTheRim) {
    const RectF r{0, 0, 40, 20};
    CHECK(RoundedRectCoverage(20.5f, 10.5f, r, 4, 2) == 0.0f); // the middle
    CHECK(RoundedRectCoverage(20.5f, 0.5f, r, 4, 2) == 1.0f);  // on the line
    CHECK(RoundedRectCoverage(20.5f, -3.5f, r, 4, 2) == 0.0f); // outside
}

TEST(PaintingBlendsAndStaysInTheBuffer) {
    constexpr int w = 8;
    constexpr int h = 6;
    std::vector<uint32_t> pixels(w * h, 0x00000000u);
    // A shape larger than the buffer: every pixel inside it, nothing outside written.
    PaintRoundedRect(pixels.data(), w, h, w, RectF{-10, -10, 50, 50}, 0, 0, 0x00FF8040u);
    for (const uint32_t p : pixels) CHECK(p == 0x00FF8040u);
    // Half coverage blends halfway.
    std::vector<uint32_t> blank(w * h, 0x00000000u);
    PaintRoundedRect(blank.data(), w, h, w, RectF{0, 0, 3.5f, 6}, 0, 0, 0x00FFFFFFu);
    CHECK(blank[2] == 0x00FFFFFFu);
    CHECK(blank[3] == 0x00808080u);
    CHECK(blank[4] == 0x00000000u);
    // Off the buffer altogether: nothing happens, nothing crashes.
    PaintRoundedRect(blank.data(), w, h, w, RectF{100, 100, 120, 120}, 4, 0, 0x00FFFFFFu);
    PaintRoundedRect(nullptr, w, h, w, RectF{0, 0, 4, 4}, 0, 0, 0x00FFFFFFu);
    CHECK(blank[4] == 0x00000000u);
}

TEST(CirclesAreRoundedRectsOfHalfTheirSize) {
    const RectF circle{0, 0, 20, 20};
    CHECK(RoundedRectCoverage(10.0f, 10.0f, circle, 10) == 1.0f);
    CHECK(RoundedRectCoverage(1.0f, 1.0f, circle, 10) == 0.0f);
    CHECK(RoundedRectCoverage(10.0f, 0.5f, circle, 10) == 1.0f);
}