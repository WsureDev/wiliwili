#pragma once

namespace wiliwili::video {

// These programs only see libmpv's pictures. NanoVG and danmaku are drawn after the final blit.
constexpr char videoShaders[] = R"hlsl(
Texture2D<float4> older : register(t0);
Texture2D<float4> newer : register(t1);
Texture2D<int2> forwardFlow : register(t2);
Texture2D<int2> backwardFlow : register(t3);
Texture2D<uint> cut : register(t4);
SamplerState linearClamp : register(s0);

struct Vertex {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

Vertex fullscreen(uint id : SV_VertexID) {
    Vertex v;
    v.uv = float2((id << 1) & 2, id & 2);
    v.position = float4(v.uv * float2(2, -2) + float2(-1, 1), 0, 1);
    return v;
}

float4 present(Vertex v) : SV_Target {
    uint w, h;
    older.GetDimensions(w, h);
    return float4(older.Load(int3(v.uv * float2(w, h), 0)).rgb, 1);
}

// This pass runs on the final SDR picture, never on optical-flow inputs or the UI.
cbuffer Detail : register(b4) {
    float strength;
    float outerWeight;
};

float luma(float3 rgb) {
    return dot(rgb, float3(0.2126, 0.7152, 0.0722));
}

float4 crossLuma(int2 p, int2 end, int r) {
    int2 lo = max(p - r, 0), hi = min(p + r, end);
    return float4(luma(older.Load(int3(lo.x, p.y, 0)).rgb),
                  luma(older.Load(int3(hi.x, p.y, 0)).rgb),
                  luma(older.Load(int3(p.x, lo.y, 0)).rgb),
                  luma(older.Load(int3(p.x, hi.y, 0)).rgb));
}

float4 sharpen(Vertex v) : SV_Target {
    uint w, h;
    older.GetDimensions(w, h);
    int2 p = int2(v.uv * float2(w, h)), end = int2(w, h) - 1;
    float3 rgb = older.Load(int3(p, 0)).rgb;
    float y = luma(rgb);
    float4 inner = crossLuma(p, end, 1);
    float4 outer = crossLuma(p, end, 2);
    float4 low = min(inner, outer), high = max(inner, outer);
    float floorY = min(y, min(min(low.x, low.y), min(low.z, low.w)));
    float ceilY = max(y, max(max(high.x, high.y), max(high.z, high.w)));
    float span = ceilY - floorY;
    // Ignore small fluctuations in flat compressed regions, and taper on hard text edges.
    float mask = smoothstep(6.0/255.0, 23.0/255.0, span) * (1.0 - 0.65 * smoothstep(0.28, 0.72, span));
    float detail = y - dot(lerp(inner, outer, outerWeight), float4(0.25, 0.25, 0.25, 0.25));
    float offset = strength * mask * clamp(1.65 * detail, -16.0/255.0, 16.0/255.0);
    // Stay inside the local luma envelope and the common RGB headroom. No new extrema,
    // no coloured fringes, and no sampling the black background outside a small player.
    float down = min(y - floorY, min(rgb.r, min(rgb.g, rgb.b)));
    float up = min(ceilY - y, 1.0 - max(rgb.r, max(rgb.g, rgb.b)));
    // Quantize once. Rounding each channel separately at half a code value can tint edges.
    float shift = clamp(round(offset * 255.0), -floor(down * 255.0 + 0.0001), floor(up * 255.0 + 0.0001));
    return float4(rgb + shift / 255.0, 1);
}

float distanceRGB(float3 a, float3 b) {
    return dot(abs(a - b), float3(0.25, 0.60, 0.15));
}

#ifdef CHECK_CUT
// A small, GPU-only reduction prevents a blended flash on a hard cut.
RWTexture2D<uint> isCut : register(u0);
groupshared float change[256];

[numthreads(16, 16, 1)]
void checkCut(uint3 tid : SV_GroupThreadID, uint idx : SV_GroupIndex) {
    uint w, h;
    older.GetDimensions(w, h);
    int3 p = int3((tid.xy * 2 + 1) * uint2(w, h) / 32, 0);
    float3 a = older.Load(p).rgb;
    float error = distanceRGB(a, newer.Load(p).rgb);
    // A pan over text or other high-contrast detail can look like a cut at fixed coordinates.
    // Accept the motion-compensated sample only when the reverse vector points back to p.
    float2 f = float2(forwardFlow.Load(int3(p.xy >> 2, 0))) / 32.0;
    int2 q = p.xy + int2(round(f));
    if (all(q >= 0) && all(q < int2(w, h))) {
        float2 b = float2(backwardFlow.Load(int3(q >> 2, 0))) / 32.0;
        if (length(f + b) <= 1.5 + 0.1 * length(f)) {
            error = min(error, distanceRGB(a, newer.Load(int3(q, 0)).rgb));
        }
    }
    change[idx] = error;
    GroupMemoryBarrierWithGroupSync();
    [unroll] for (uint stride = 128; stride > 0; stride >>= 1) {
        if (idx < stride) change[idx] += change[idx + stride];
        GroupMemoryBarrierWithGroupSync();
    }
    if (idx == 0) isCut[uint2(0, 0)] = (change[0] > 0.23 * 256.0) ? 1 : 0;
}
#else
// NV_OF_FLOW_VECTOR is S10.5, one signed pair per 4x4 input block.
// Integer textures do not support linear filtering; interpolate between block centres here.
float2 motion(Texture2D<int2> field, float2 p, int2 limit) {
    float2 g = clamp(p * 0.25 - 0.5, float2(0, 0), float2(limit));
    int2 a = int2(g);
    int2 b = min(a + 1, limit);
    float2 f = frac(g);
    float2 row0 = lerp(float2(field.Load(int3(a, 0))), float2(field.Load(int3(b.x, a.y, 0))), f.x);
    float2 row1 = lerp(float2(field.Load(int3(a.x, b.y, 0))), float2(field.Load(int3(b, 0))), f.x);
    return lerp(row0, row1, f.y) * (1.0 / 32.0);
}

cbuffer MotionTime : register(b5) {
    float phase;
};

float4 interpolateFrame(Vertex v) : SV_Target {
    float2 p = v.position.xy;
    float3 a0 = older.Load(int3(p, 0)).rgb;
    if (cut.Load(int3(0, 0, 0)) != 0) return float4(a0, 1);
    float3 original = phase <= 0.5 ? a0 : newer.Load(int3(p, 0)).rgb;

    uint w, h;
    older.GetDimensions(w, h);
    float2 size = float2(w, h);
    int2 limit = (int2(w, h) - 1) >> 2;
    // Refine the two inverse warps at their candidate source locations.
    float2 f = motion(forwardFlow, p, limit);
    float2 b = motion(backwardFlow, p, limit);
    f = motion(forwardFlow, p - phase * f, limit);
    b = motion(backwardFlow, p - (1.0 - phase) * b, limit);
    float2 aPos = p - f * phase;
    float2 bPos = p - b * (1.0 - phase);
    if (any(min(aPos, bPos) < 0.5) || any(max(aPos, bPos) > size - 0.5)) return float4(original, 1);

    float3 a = older.SampleLevel(linearClamp, aPos / size, 0).rgb;
    float3 c = newer.SampleLevel(linearClamp, bPos / size, 0).rgb;
    // Reject inconsistent forward/backward vectors and newly occluded pixels.
    float disagreement = length(f + b) / (1.5 + 0.10 * (length(f) + length(b)));
    float reject = max(smoothstep(0.45, 1.4, disagreement), smoothstep(0.09, 0.26, distanceRGB(a, c)));
    return float4(lerp(lerp(a, c, phase), original, reject), 1);
}
#endif
)hlsl";

}  // namespace wiliwili::video
