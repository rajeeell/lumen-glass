// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// The lens kernels (docs/DWM.md, "The lens, as built"): stand-ins for
// dwmcore.dll's SymmetricKernelX4 to X8 and SymmetricKernelMax library
// functions.
// The build compiles them with fxc /T lib_4_0 into a header that
// lumen-dwm.dll carries.
//
// The body DWM asks a kernel for names a function, and DWM calls that name
// with a suffix for how the blur reads past its source's edge: none (the
// sampler's own addressing), MM (mirrored) or CC (clamped). The last two take
// the source's rectangle as a third argument. So the library exports all
// three of each, with exactly DWM's signatures, or DWM cannot link the shader
// and draws nothing in its place.
//
// DWM links one shader per tap count and layout and shares it between every
// blur of that shape, so each function must be exactly DWM's blur for every
// kernel but ours. Ours are marked, where DWM leaves room in the tap rows:
//
//   g_tapInfos[i].xy  tap offset in texels; .z  weight (DWM's, both mirrored taps)
//
//   X4 to X8, as many rows; the fourth components are unused (zero), and
//   the first four carry the lens, two values packed in one where needed:
//   g_tapInfos[0].w   kLensMarker on our kernels
//   g_tapInfos[1].w   Pair(band, bend): the edge band, in texels (how far in
//                     from the edge the lens bends), and the bend, in texels,
//                     at the very edge
//   g_tapInfos[2].w   Pair(corner radius, inset), in texels; the inset is
//                     from the source's edge to the glass's
//   g_tapInfos[3].w   the dispersion, plus 2 to show the mapping instead
//                     (see below)
//
//   Pair(a, b) is round(16 a) * 4096 + round(16 b), each 0 to 255.9 in
//   steps of 1/16: an integer below 2^24, which a float holds exactly.
//
//   Max, any number of rows (as an integer in g_tapInfos[0].w); all 128 rows
//   are uploaded and the rows past the count are unused:
//   g_tapInfos[127]   kLensMarker, band, bend, corner radius
//   g_tapInfos[126].x inset; .y  1 to show the mapping instead; .z  dispersion
//
// The dispersion bends red this much less than the lens and blue this much
// more (0 to 0.99), so the band shows a faint fringe.
//
// The glass is the source rectangle (MM, CC), or the whole texture (no
// suffix), less the inset.

Texture2D texture0 : register(t0);
SamplerState sampler0 : register(s0);
cbuffer Constants : register(b0) { float4 g_tapInfos[128]; };

static const float kLensMarker = 7477.0;

// The band is at most this share of half the glass's shorter side, and the
// bend narrows with it, so on a small glass only the rim bends
// (kMaxBevelShare in core/refraction.h).
static const float kMaxBandShare = 0.5;

static const int kSamplerAddressing = 0; // no suffix
static const int kMirror = 1;            // MM
static const int kClamp = 2;             // CC

// The kernel: its rows for X4 to X8, or kMax (the count in row 0).
static const int kMax = 0;

struct LensShape {
    bool marked;
    float band;
    float bend;
    float radius;
    float inset;
    bool mapping;
    float dispersion;
};

// The two values of a Pair (see above).
float2 Unpair(float packed) {
    const float high = floor(packed / 4096.0);
    return float2(high, packed - high * 4096.0) / 16.0;
}

LensShape ReadShape(int kernel) {
    LensShape shape;
    if (kernel != kMax) {
        shape.marked = g_tapInfos[0].w == kLensMarker;
        const float2 bandBend = Unpair(g_tapInfos[1].w);
        const float2 radiusInset = Unpair(g_tapInfos[2].w);
        shape.band = bandBend.x;
        shape.bend = bandBend.y;
        shape.radius = radiusInset.x;
        shape.inset = radiusInset.y;
        shape.mapping = g_tapInfos[3].w >= 2.0;
        shape.dispersion = g_tapInfos[3].w - (shape.mapping ? 2.0 : 0.0);
    } else {
        shape.marked = g_tapInfos[127].x == kLensMarker;
        shape.band = g_tapInfos[127].y;
        shape.bend = g_tapInfos[127].z;
        shape.radius = g_tapInfos[127].w;
        shape.inset = g_tapInfos[126].x;
        shape.mapping = g_tapInfos[126].y == 1.0;
        shape.dispersion = g_tapInfos[126].z;
    }
    shape.dispersion = clamp(shape.dispersion, 0.0, 0.99);
    return shape;
}

// A coordinate read through the source rectangle (min.xy, max.xy), as DWM's
// MM and CC functions read it.
float2 Address(float2 uv, float4 rect, int mode) {
    if (mode == kMirror) {
        const float2 size = rect.zw - rect.xy;
        const float2 period = size + size;
        const float2 t = (uv - rect.xy) / period;
        const float2 f = frac(abs(t));
        const float2 wrapped = period * (t >= -t ? f : -f);
        return rect.zw - abs(abs(wrapped) - size);
    }
    if (mode == kClamp) return min(max(uv, rect.xy), rect.zw);
    return uv;
}

float4 Taps(int i, float2 uv, float2 texel, float4 rect, int mode) {
    const float2 offset = g_tapInfos[i].xy * texel;
    const float4 pair = texture0.Sample(sampler0, Address(uv + offset, rect, mode)) +
                        texture0.Sample(sampler0, Address(uv - offset, rect, mode));
    return pair * g_tapInfos[i].z;
}

float4 Blur(float2 uv, float2 texel, float4 rect, int mode, int kernel) {
    float4 sum = 0;
    if (kernel != kMax) {
        [unroll] for (int i = 0; i < kernel; ++i) sum += Taps(i, uv, texel, rect, mode);
    } else {
        const int count = asint(g_tapInfos[0].w);
        [loop] for (int i = 0; i < count; ++i) sum += Taps(i, uv, texel, rect, mode);
    }
    return sum;
}

// Signed distance from a rounded rectangle centred on the origin: negative
// inside.
float RoundedRectDistance(float2 p, float2 halfSize, float radius) {
    const float2 q = abs(p) - halfSize + radius;
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - radius;
}

// The lens at one point of the glass.
struct LensPoint {
    float2 shift;  // where the lens moves the coordinate, in texture coordinates
    float2 normal; // the edge's outward direction nearest the point
    float inside;  // how far in from the edge, in texels (negative outside)
    float t;       // 1 at the edge to 0 at the band's inner end
};

// Inside the band the backdrop is pulled from further out, as through a
// thick convex rim, strongest at the edge and gone at the band's inner end.
// The bend follows a rounder shape than the glass, with corners at least as
// round as the band is wide: around a tighter corner the direction would
// turn at once along the corner's diagonal and leave a crease there. In the
// glass's corner outside that rounder shape the bend is at its strongest.
// On a small glass the band and the bend narrow together (kMaxBandShare).
LensPoint LensAt(float2 uv0, float2 texel, float4 rect, LensShape shape) {
    const float2 size = max(rect.zw - rect.xy, texel) / texel; // the glass's size in texels
    const float2 halfSize = max(size * 0.5 - shape.inset, 1.0);
    const float smallest = min(halfSize.x, halfSize.y);
    const float fullBand = max(shape.band, 1.0);
    const float band = max(min(fullBand, smallest * kMaxBandShare), 1.0);
    const float bend = shape.bend * band / fullBand;
    const float radius = min(shape.radius, smallest);
    const float round = min(max(radius, band), smallest);
    const float2 p = (uv0 - (rect.xy + rect.zw) * 0.5) / texel; // texels from the centre

    LensPoint at;
    at.inside = -RoundedRectDistance(p, halfSize, radius);
    const float2 e = float2(0.5, 0.0);
    const float2 gradient = float2(
        RoundedRectDistance(p + e.xy, halfSize, round) - RoundedRectDistance(p - e.xy, halfSize, round),
        RoundedRectDistance(p + e.yx, halfSize, round) - RoundedRectDistance(p - e.yx, halfSize, round));
    at.normal = gradient / max(length(gradient), 1e-4);
    const float rounded = max(-RoundedRectDistance(p, halfSize, round), 0.0);
    at.t = saturate(1.0 - rounded / band) * (at.inside > 0.0 ? 1.0 : 0.0);
    at.shift = at.normal * (bend * at.t * at.t) * texel;
    return at;
}

// The glass under the lens: the blur at the bent coordinate, with red and
// blue bent a little apart (the dispersion).
float4 Glass(float2 uv0, float2 texel, float4 rect, int mode, int kernel, LensShape shape) {
    const LensPoint at = LensAt(uv0, texel, rect, shape);
    float4 color = Blur(uv0 + at.shift, texel, rect, mode, kernel);
    [branch] if (shape.dispersion > 0.0 && at.t > 0.0) {
        color.r = Blur(uv0 + at.shift * (1.0 - shape.dispersion), texel, rect, mode, kernel).r;
        color.b = Blur(uv0 + at.shift * (1.0 + shape.dispersion), texel, rect, mode, kernel).b;
    }
    return color;
}

// Exactly DWM's blur unless marked. Marked, the vertical pass, which DWM
// draws second from the horizontal pass's result, draws the lens.
float4 Kernel(float2 uv0, float4 samplerDataExt, float4 rect, int mode, int kernel) {
    const float2 texel = samplerDataExt.zw;
    const LensShape shape = ReadShape(kernel);
    const bool vertical = g_tapInfos[0].x == 0.0;
    float4 blurred;
    [branch] if (shape.marked && vertical && !shape.mapping) {
        blurred = Glass(uv0, texel, rect, mode, kernel, shape);
    } else {
        blurred = Blur(uv0, texel, rect, mode, kernel);
    }
    // The mapping, in the horizontal pass: red and green run from 0 to 1
    // across the glass, blue repeats every 32 texels across it.
    const float2 rectSize = max(rect.zw - rect.xy, texel);
    const float4 map = float4(saturate((uv0 - rect.xy) / rectSize), frac((uv0.x - rect.x) / texel.x / 32.0), 1.0);
    return shape.marked && shape.mapping && !vertical ? map : blurred;
}

static const float4 kWholeTexture = float4(0.0, 0.0, 1.0, 1.0);

// The three functions of one kernel kind, named as DWM names its own.
#define LENS_KERNEL(NAME, KERNEL)                                                                                   \
    export float4 NAME(float2 uv0, float4 samplerDataExt) {                                                        \
        return Kernel(uv0, samplerDataExt, kWholeTexture, kSamplerAddressing, KERNEL);                             \
    }                                                                                                               \
    export float4 NAME##MM(float2 uv0, float4 samplerDataExt, float4 samplerData) {                               \
        return Kernel(uv0, samplerDataExt, samplerData, kMirror, KERNEL);                                          \
    }                                                                                                               \
    export float4 NAME##CC(float2 uv0, float4 samplerDataExt, float4 samplerData) {                               \
        return Kernel(uv0, samplerDataExt, samplerData, kClamp, KERNEL);                                           \
    }

LENS_KERNEL(LumenKernelX4, 4)
LENS_KERNEL(LumenKernelX5, 5)
LENS_KERNEL(LumenKernelX6, 6)
LENS_KERNEL(LumenKernelX7, 7)
LENS_KERNEL(LumenKernelX8, 8)

export float4 LumenKernelMax(float2 uv0, float4 samplerDataExt) {
    return Kernel(uv0, samplerDataExt, kWholeTexture, kSamplerAddressing, kMax);
}

export float4 LumenKernelMaxMM(float2 uv0, float4 samplerDataExt, float4 samplerData) {
    return Kernel(uv0, samplerDataExt, samplerData, kMirror, kMax);
}

export float4 LumenKernelMaxCC(float2 uv0, float4 samplerDataExt, float4 samplerData) {
    return Kernel(uv0, samplerDataExt, samplerData, kClamp, kMax);
}
