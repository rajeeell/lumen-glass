// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// The refraction recipe: where each pixel of the glass reads the backdrop
// from, per colour channel, and how much edge light it gets. Plain code with
// no Windows calls, so it can be unit tested and previewed on a picture; the
// DWM renderer's shader does the same arithmetic (see docs/DWM.md).

#pragma once

#include "core/geometry.h"

namespace lumen {

// The lens, in pixels.
struct Lens {
    float strength = 0.0f;   // how far the backdrop shifts at the very edge
    float bevel = 0.0f;      // width of the band along the edge that bends
    float dispersion = 0.0f; // red bends this much less, blue this much more (0.1 = 10%)
    float light = 0.0f;      // strength of the edge light, 0 to 1
};

// The band is at most this share of half the glass's shorter side, so on a
// small glass (a jump list, a menu) only the rim bends, not all of it. The
// shift shrinks with the band, which keeps the squeeze's shape. The DWM
// shader (lens_kernel.hlsl) uses the same share.
inline constexpr float kMaxBevelShare = 0.5f;

// The lens for the Refraction setting (DIPs, 0 to 40) at a display scale
// (1.25 at 125 %) and Highlight (0 to 1). Refraction 0 gives no bending.
Lens LensFromSettings(float refraction, float highlight, float rasterScale);

struct LensSample {
    Vec2 red;    // where to read the backdrop's red channel, in pixels
    Vec2 green;  // ... green
    Vec2 blue;   // ... blue
    float light = 0.0f; // white added on top, 0 to 1
};

// For the pixel whose centre is (px, py) in a glass shaped as `shape` with
// corner `radius`: where to read the backdrop, and the edge light. In the
// middle of the glass, and outside it, the backdrop is read where the pixel
// is and there is no light. Near the edge it is read further out, along the
// outward normal, as light bends through the rim of thick glass. On a glass
// too small for the band, band and shift narrow together (kMaxBevelShare).
LensSample LensAt(float px, float py, const RectF& shape, float radius, const Lens& lens);

} // namespace lumen
