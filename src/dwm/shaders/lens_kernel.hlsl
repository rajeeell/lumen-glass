// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// Prototype, not built or used yet (docs/DWM.md, "How DWM builds the blur").
// Compiles with: fxc /T lib_4_0 lens_kernel.hlsl
//
// A drop-in for dwmcore's SymmetricKernelXn library function.
// Same signature and bindings: float4 f(float2 uv0, float4 samplerDataExt),
// texture0/sampler0 at slot 0, cbuffer Constants { float4 g_tapInfos[N]; }.
// Rows 0..N-3 are DWM's blur taps (xy = offset in texels, z = weight);
// the last two rows carry the lens: row N-2 = glass rect in uv (min, max),
// row N-1 = corner radius px, edge band px, bend px, tap count.

Texture2D texture0 : register(t0);
SamplerState sampler0 : register(s0);
cbuffer Constants : register(b0) { float4 g_tapInfos[8]; };

float RoundedRectDistance(float2 p, float2 halfSize, float radius) {
    float2 q = abs(p) - halfSize + radius;
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - radius;
}

export float4 LumenLensKernel8(float2 uv0, float4 samplerDataExt) {
    const float2 texel = samplerDataExt.zw;
    const float4 rect = g_tapInfos[6];
    const float4 lens = g_tapInfos[7];
    const float2 pixelScale = 1.0 / texel;

    // Position relative to the glass centre, in pixels.
    const float2 centre = (rect.xy + rect.zw) * 0.5;
    const float2 halfSize = (rect.zw - rect.xy) * 0.5 * pixelScale;
    const float2 p = (uv0 - centre) * pixelScale;
    const float d = -RoundedRectDistance(p, halfSize, lens.x); // > 0 inside

    // Inside the edge band the backdrop is pulled from further in, as a
    // thick convex rim would: strongest at the edge, gone at the band's end.
    float2 uv = uv0;
    if (d > 0.0 && d < lens.y) {
        const float2 e = float2(1.0, 0.0);
        const float2 n = normalize(float2(
            RoundedRectDistance(p + e.xy, halfSize, lens.x) - RoundedRectDistance(p - e.xy, halfSize, lens.x),
            RoundedRectDistance(p + e.yx, halfSize, lens.x) - RoundedRectDistance(p - e.yx, halfSize, lens.x)) + 1e-6);
        const float t = 1.0 - d / lens.y;
        uv -= n * (lens.z * t * t) * texel;
    }

    // DWM's own blur around the bent position.
    float4 sum = 0;
    const int taps = (int)lens.w;
    [unroll] for (int i = 0; i < 6; ++i) {
        if (i < taps) {
            const float2 o = g_tapInfos[i].xy * texel;
            sum += (texture0.Sample(sampler0, uv + o) + texture0.Sample(sampler0, uv - o)) * g_tapInfos[i].z;
        }
    }
    return sum;
}
