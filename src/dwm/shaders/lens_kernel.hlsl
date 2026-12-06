// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// The lens kernel (docs/DWM.md, "How DWM builds the blur"): a stand-in for
// dwmcore.dll's SymmetricKernelX7 library functions. The build compiles it
// with fxc /T lib_4_0 into a header that lumen-dwm.dll carries.
//
// The body DWM asks the kernel for names a function, and DWM calls that name
// with a suffix for how the blur reads past its source's edge: none (the
// sampler's own addressing), MM (mirrored) or CC (clamped). The last two take
// the source's rectangle as a third argument. So the library exports all
// three, each with exactly DWM's signature, or DWM cannot link the shader and
// draws nothing in its place.
//
// DWM links one shader per tap count and layout and shares it between every
// blur of that shape, so each function must be exactly DWM's blur for every
// kernel but ours. Ours are marked: DWM leaves the fourth component of each
// tap row unused (zero), and the module writes the lens there.
//
//   g_tapInfos[i].xy  tap offset in texels; .z  weight (DWM's, both mirrored taps)
//   g_tapInfos[0].w   kLensMarker on our kernels
//   g_tapInfos[1].w   edge band, in texels: how far in from the edge the lens bends
//   g_tapInfos[2].w   bend, in texels, at the very edge
//   g_tapInfos[3].w   corner radius, in texels
//   g_tapInfos[4].w   inset, in texels, from the source's edge to the glass's
//   g_tapInfos[5].w   1 to show the mapping instead (see below)
//
// The glass is the source rectangle (MM, CC), or the whole texture (no
// suffix), less the inset.

Texture2D texture0 : register(t0);
SamplerState sampler0 : register(s0);
cbuffer Constants : register(b0) { float4 g_tapInfos[128]; };

static const float kLensMarker = 7477.0;
static const int kTaps = 7;

static const int kSamplerAddressing = 0; // no suffix
static const int kMirror = 1;            // MM
static const int kClamp = 2;             // CC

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

float4 Tap(float2 uv, float4 rect, int mode) { return texture0.Sample(sampler0, Address(uv, rect, mode)); }

float4 Blur(float2 uv, float2 texel, float4 rect, int mode) {
    float4 sum = 0;
    [unroll] for (int i = 0; i < kTaps; ++i) {
        const float2 offset = g_tapInfos[i].xy * texel;
        sum += (Tap(uv + offset, rect, mode) + Tap(uv - offset, rect, mode)) * g_tapInfos[i].z;
    }
    return sum;
}

// Signed distance from a rounded rectangle centred on the origin: negative
// inside.
float RoundedRectDistance(float2 p, float2 halfSize, float radius) {
    const float2 q = abs(p) - halfSize + radius;
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - radius;
}

// Where the lens moves a coordinate to: inside the band the backdrop is
// pulled from further out, as through a thick convex rim, strongest at the
// edge and gone at the band's inner end.
float2 Lens(float2 uv0, float2 texel, float4 rect) {
    const float band = max(g_tapInfos[1].w, 1.0);
    const float bend = g_tapInfos[2].w;
    const float inset = g_tapInfos[4].w;
    const float2 size = max(rect.zw - rect.xy, texel) / texel; // the glass's size in texels
    const float2 halfSize = max(size * 0.5 - inset, 1.0);
    const float radius = min(g_tapInfos[3].w, min(halfSize.x, halfSize.y));
    const float2 p = (uv0 - (rect.xy + rect.zw) * 0.5) / texel; // texels from the centre

    const float inside = -RoundedRectDistance(p, halfSize, radius);
    const float2 e = float2(0.5, 0.0);
    const float2 gradient = float2(
        RoundedRectDistance(p + e.xy, halfSize, radius) - RoundedRectDistance(p - e.xy, halfSize, radius),
        RoundedRectDistance(p + e.yx, halfSize, radius) - RoundedRectDistance(p - e.yx, halfSize, radius));
    const float2 normal = gradient / max(length(gradient), 1e-4);
    const float t = saturate(1.0 - inside / band) * (inside > 0.0 ? 1.0 : 0.0);
    return uv0 + normal * (bend * t * t) * texel;
}

// One blur, always: DWM may link for shader model 2 (ps_4_0_level_9_3),
// which flattens branches, so only the coordinate depends on the lens.
float4 Kernel(float2 uv0, float4 samplerDataExt, float4 rect, int mode) {
    const float2 texel = samplerDataExt.zw;
    const bool marked = g_tapInfos[0].w == kLensMarker;
    const bool vertical = g_tapInfos[0].x == 0.0;
    const bool mapping = g_tapInfos[5].w == 1.0;
    // The lens bends once, in the vertical pass, so it is not applied twice.
    const float2 uv = marked && vertical && !mapping ? Lens(uv0, texel, rect) : uv0;
    const float4 blurred = Blur(uv, texel, rect, mode);
    // The mapping, in the horizontal pass: red and green run from 0 to 1
    // across the glass, blue repeats every 32 texels across it.
    const float2 rectSize = max(rect.zw - rect.xy, texel);
    const float4 map = float4(saturate((uv0 - rect.xy) / rectSize), frac((uv0.x - rect.x) / texel.x / 32.0), 1.0);
    return marked && mapping && !vertical ? map : blurred;
}

export float4 LumenKernelX7(float2 uv0, float4 samplerDataExt) {
    return Kernel(uv0, samplerDataExt, float4(0.0, 0.0, 1.0, 1.0), kSamplerAddressing);
}

export float4 LumenKernelX7MM(float2 uv0, float4 samplerDataExt, float4 samplerData) {
    return Kernel(uv0, samplerDataExt, samplerData, kMirror);
}

export float4 LumenKernelX7CC(float2 uv0, float4 samplerDataExt, float4 samplerData) {
    return Kernel(uv0, samplerDataExt, samplerData, kClamp);
}
