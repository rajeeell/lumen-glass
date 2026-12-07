// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#include "core/geometry.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace lumen {

RectF Intersect(const RectF& a, const RectF& b) {
    RectF r{std::max(a.left, b.left), std::max(a.top, b.top), std::min(a.right, b.right),
            std::min(a.bottom, b.bottom)};
    if (r.Empty()) return RectF{};
    return r;
}

RectF Inflate(const RectF& rect, float dx, float dy) {
    return RectF{rect.left - dx, rect.top - dy, rect.right + dx, rect.bottom + dy};
}

float RoundedRectCoverage(float px, float py, const RectF& rect, float radius, float lineWidth) {
    if (rect.Empty()) return 0.0f;
    const float d = RoundedRectDistance(px, py, rect, radius, nullptr);
    const float inside = std::clamp(0.5f - d, 0.0f, 1.0f);
    if (lineWidth <= 0.0f) return inside;
    return std::max(inside - std::clamp(0.5f - (d + lineWidth), 0.0f, 1.0f), 0.0f);
}

void PaintRoundedRect(uint32_t* pixels, int width, int height, int stridePixels, const RectF& rect, float radius,
                      float lineWidth, uint32_t rgb) {
    if (!pixels || width <= 0 || height <= 0 || rect.Empty()) return;
    const int x0 = std::max(static_cast<int>(std::floor(rect.left)) - 1, 0);
    const int y0 = std::max(static_cast<int>(std::floor(rect.top)) - 1, 0);
    const int x1 = std::min(static_cast<int>(std::ceil(rect.right)) + 1, width);
    const int y1 = std::min(static_cast<int>(std::ceil(rect.bottom)) + 1, height);
    const float sr = static_cast<float>((rgb >> 16) & 0xFF);
    const float sg = static_cast<float>((rgb >> 8) & 0xFF);
    const float sb = static_cast<float>(rgb & 0xFF);
    for (int y = y0; y < y1; ++y) {
        uint32_t* row = pixels + static_cast<ptrdiff_t>(y) * stridePixels;
        for (int x = x0; x < x1; ++x) {
            const float a = RoundedRectCoverage(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f, rect,
                                                radius, lineWidth);
            if (a <= 0.0f) continue;
            const uint32_t d = row[x];
            const auto blend = [a](float source, uint32_t target) {
                const float t = static_cast<float>(target);
                return static_cast<uint32_t>(std::lround(t + (source - t) * a));
            };
            row[x] = (blend(sr, (d >> 16) & 0xFF) << 16) | (blend(sg, (d >> 8) & 0xFF) << 8) | blend(sb, d & 0xFF);
        }
    }
}

float RoundedRectDistance(float px, float py, const RectF& rect, float radius, Vec2* normal) {
    const float halfW = rect.Width() * 0.5f;
    const float halfH = rect.Height() * 0.5f;
    radius = std::clamp(radius, 0.0f, std::max(0.0f, std::min(halfW, halfH)));

    const float x = px - rect.CenterX();
    const float y = py - rect.CenterY();
    const float sx = x < 0.0f ? -1.0f : 1.0f;
    const float sy = y < 0.0f ? -1.0f : 1.0f;

    // Distance to a box shrunk by the radius, then grown back by the radius.
    const float qx = std::abs(x) - (halfW - radius);
    const float qy = std::abs(y) - (halfH - radius);

    float distance;
    Vec2 n;
    if (qx > 0.0f && qy > 0.0f) {
        // In a corner region: the closest point is on the corner arc.
        const float len = std::sqrt(qx * qx + qy * qy);
        distance = len - radius;
        n = len > 0.0f ? Vec2{sx * qx / len, sy * qy / len} : Vec2{sx, 0.0f};
    } else if (qx > qy) {
        distance = qx - radius;
        n = Vec2{sx, 0.0f};
    } else {
        distance = qy - radius;
        n = Vec2{0.0f, sy};
    }

    if (normal) *normal = n;
    return distance;
}

namespace {

uint32_t EncodeChannel(float offset, float maxOffset) {
    const float v = 0.5f + offset / (2.0f * maxOffset);
    return static_cast<uint32_t>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f));
}

} // namespace

void BuildRefractionMap(uint32_t* pixels, int width, int height, int stridePixels,
                        const RectF& shape, float radius, float bevel, float maxOffset) {
    if (!pixels || width <= 0 || height <= 0 || stridePixels < width) return;
    const uint32_t neutral = 0xFF808080u;
    const bool flat = !(maxOffset > 0.0f) || !(bevel > 0.0f);
    for (int y = 0; y < height; ++y) {
        uint32_t* row = pixels + static_cast<ptrdiff_t>(y) * stridePixels;
        for (int x = 0; x < width; ++x) {
            if (flat) {
                row[x] = neutral;
                continue;
            }
            Vec2 n;
            const float d = RoundedRectDistance(x + 0.5f, y + 0.5f, shape, radius, &n);
            float dx = 0.0f;
            float dy = 0.0f;
            if (d < 0.0f && -d < bevel) {
                // 1 at the edge, 0 at the inner end of the bevel, eased so the
                // bend fades smoothly into the flat middle of the glass.
                const float t = 1.0f + d / bevel;
                const float magnitude = t * t * maxOffset;
                dx = n.x * magnitude;
                dy = n.y * magnitude;
            }
            row[x] = 0xFF000000u | (EncodeChannel(dx, maxOffset) << 16) |
                     (EncodeChannel(dy, maxOffset) << 8) | 128u;
        }
    }
}

Vec2 DecodeRefractionPixel(uint32_t pixel, float maxOffset) {
    const float r = static_cast<float>((pixel >> 16) & 0xFFu) / 255.0f;
    const float g = static_cast<float>((pixel >> 8) & 0xFFu) / 255.0f;
    return Vec2{(r - 0.5f) * 2.0f * maxOffset, (g - 0.5f) * 2.0f * maxOffset};
}

float Approach(float current, float target, float dtSeconds, float rate) {
    if (!(dtSeconds > 0.0f) || !(rate > 0.0f)) return current;
    const float next = current + (target - current) * (1.0f - std::exp(-rate * dtSeconds));
    if (std::abs(target - next) < 0.002f) return target;
    return next;
}

} // namespace lumen
