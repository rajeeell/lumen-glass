// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// Pure geometry for the glass effect. Nothing in this file may call the
// Windows API, so it can be unit tested without a desktop session.

#pragma once

#include <cstdint>

namespace lumen {

struct Vec2 {
    float x = 0.0f;
    float y = 0.0f;
};

struct RectF {
    float left = 0.0f;
    float top = 0.0f;
    float right = 0.0f;
    float bottom = 0.0f;

    constexpr float Width() const { return right - left; }
    constexpr float Height() const { return bottom - top; }
    constexpr float CenterX() const { return (left + right) * 0.5f; }
    constexpr float CenterY() const { return (top + bottom) * 0.5f; }
    constexpr bool Empty() const { return right <= left || bottom <= top; }
};

RectF Intersect(const RectF& a, const RectF& b);
RectF Inflate(const RectF& rect, float dx, float dy);

// Signed distance from (px, py) to the outline of a rounded rectangle:
// negative inside, positive outside. If normal is not null it receives the
// outward unit normal of the closest part of the outline.
float RoundedRectDistance(float px, float py, const RectF& rect, float radius, Vec2* normal);

// Fills a 32-bit BGRA image (0xAARRGGBB per pixel) with a displacement map
// that bends the background near the edge of a rounded rectangle, like light
// passing through the rim of thick glass.
//
// Red encodes the X offset and green the Y offset; 0.5 means no offset, so a
// consumer computes offset = (channel - 0.5) * 2 * maxOffset. Pixels within
// `bevel` of the edge sample from up to `maxOffset` pixels further outward.
void BuildRefractionMap(uint32_t* pixels, int width, int height, int stridePixels,
                        const RectF& shape, float radius, float bevel, float maxOffset);

// Decodes one pixel of a refraction map back into an offset in pixels.
Vec2 DecodeRefractionPixel(uint32_t pixel, float maxOffset);

// Frame-rate independent exponential approach of current toward target.
// Snaps to target once the difference is too small to see.
float Approach(float current, float target, float dtSeconds, float rate);

} // namespace lumen
