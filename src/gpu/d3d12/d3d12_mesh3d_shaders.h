#pragma once

namespace ac::gpu::d3d12_detail {

// ---------- Constant Buffer Layouts (16-byte aligned; uploaded at 256-byte alignment) ----------

struct alignas(16) Mesh2DCb {
    float viewW, viewH, alpha, desaturate;
    float sharpBilinear, sharpPxX, sharpPxY, globalAlpha;
    float tintR, tintG, tintB, pad;
};
static_assert(sizeof(Mesh2DCb) == 48, "Mesh2DCb layout mismatch");

// Matrix convention:
//   All float[16] matrices use standard glTF column-major memory layout:
//     col 0 = [0..3], col 1 = [4..7], col 2 = [8..11], col 3 (translation) = [12..15].
//   HLSL declares `column_major float4x4` and transforms column vectors via `mul(mat, v)`.
struct alignas(16) Mesh3DFrameCb {
    float viewProj[16];
    float model[16];
    float lightDir[4];
    float rimColor[4];
    float baseColor[4];
    float outlineWidth, metallicHint, globalAlpha, alphaMask;
    float isOutline, hasTex, pad0, pad1;
};
static_assert(sizeof(Mesh3DFrameCb) == 208, "Mesh3DFrameCb layout mismatch");

struct alignas(16) Mesh3DBonesCb {
    float bones[64][16]; // 64 column-major 4x4 skinning matrices (jointGlobal * inverseBind)
};
static_assert(sizeof(Mesh3DBonesCb) == 4096, "Mesh3DBonesCb layout mismatch");

// ---------- 2D Deformable Mesh Shaders (SM 5.0) ----------

inline constexpr const char* kMesh2DVs = R"(
cbuffer Mesh2DCB : register(b0) {
    float4 p0; // viewW, viewH, alpha, desaturate
    float4 p1; // sharpBilinear, sharpPxX, sharpPxY, globalAlpha
    float4 p2; // tintR, tintG, tintB, pad
};
struct VSIn {
    float2 pos : POSITION;
    float2 uv  : TEXCOORD0;
};
struct VSOut {
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};
VSOut main(VSIn i) {
    VSOut o;
    float w = max(1.0, p0.x);
    float h = max(1.0, p0.y);
    o.pos = float4(i.pos.x / w * 2.0 - 1.0, 1.0 - i.pos.y / h * 2.0, 0.0, 1.0);
    o.uv = i.uv;
    return o;
}
)";

inline constexpr const char* kMesh2DPs = R"(
cbuffer Mesh2DCB : register(b0) {
    float4 p0; // viewW, viewH, alpha, desaturate
    float4 p1; // sharpBilinear, sharpPxX, sharpPxY, globalAlpha
    float4 p2; // tintR, tintG, tintB, pad
};
Texture2D<float4> gColor : register(t0);
SamplerState gLinear : register(s0);
struct PSIn {
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};
float4 main(PSIn i) : SV_TARGET {
    float2 sampleUv = i.uv;
    if (p1.x > 0.5) {
        uint tw = 1u, th = 1u;
        gColor.GetDimensions(tw, th);
        float2 sz = float2(max(1u, tw), max(1u, th));
        float2 px = sampleUv * sz - 0.5;
        float2 i0 = floor(px);
        float2 f = clamp((px - i0 - 0.5) * p1.yz + 0.5, 0.0, 1.0);
        sampleUv = (i0 + f + 0.5) / sz;
    }
    float4 col = gColor.SampleLevel(gLinear, sampleUv, 0);
    col.rgb *= p2.rgb;
    if (p0.w > 0.002) {
        float lum = dot(col.rgb, float3(0.30, 0.59, 0.11));
        float stone = min(col.a, lum * 0.85 + col.a * 0.12);
        col.rgb = lerp(col.rgb, float3(stone, stone, stone), saturate(p0.w));
    }
    float ea = saturate(p0.z) * saturate(p1.w);
    float a = saturate(col.a * ea);
    if (a <= 0.002) discard;
    float3 rgb = min(saturate(col.rgb * ea), float3(a, a, a));
    return float4(rgb, a);
}
)";

// ---------- 3D Skinned Mesh Anime Cel Toon Shaders (SM 5.0) ----------

inline constexpr const char* kMesh3DVs = R"(
cbuffer FrameCB : register(b0) {
    column_major float4x4 gViewProj;
    column_major float4x4 gModel;
    float4 gLightDir;
    float4 gRimColor;
    float4 gBaseColor;
    float4 gParams0; // outlineWidth, metallicHint, globalAlpha, alphaMask
    float4 gParams1; // isOutline, hasTex, pad0, pad1
};
cbuffer BonesCB : register(b1) {
    column_major float4x4 gBones[64];
};
struct VSIn {
    float3 pos     : POSITION;
    float3 norm    : NORMAL;
    float2 uv      : TEXCOORD0;
    uint4  joints  : BLENDINDICES;
    float4 weights : BLENDWEIGHT;
};
struct VSOut {
    float4 pos       : SV_POSITION;
    float3 worldNorm : TEXCOORD0;
    float2 uv        : TEXCOORD1;
};
VSOut main(VSIn i) {
    float wSum = i.weights.x + i.weights.y + i.weights.z + i.weights.w;
    float4 localPos;
    float3 localNorm;
    if (wSum > 1e-5) {
        uint4 j = min(i.joints, uint4(63u, 63u, 63u, 63u));
        float4 w = i.weights / wSum;
        float4x4 skin = gBones[j.x] * w.x +
                        gBones[j.y] * w.y +
                        gBones[j.z] * w.z +
                        gBones[j.w] * w.w;
        localPos = mul(skin, float4(i.pos, 1.0));
        localNorm = mul((float3x3)skin, i.norm);
    } else {
        localPos = float4(i.pos, 1.0);
        localNorm = i.norm;
    }

    float4 worldPos = mul(gModel, localPos);
    float3 wn = mul((float3x3)gModel, localNorm);
    float wnLen2 = dot(wn, wn);
    wn = (wnLen2 > 1e-8) ? (wn * rsqrt(wnLen2)) : float3(0.0, 1.0, 0.0);

    if (gParams1.x > 0.5) {
        worldPos.xyz += wn * gParams0.x;
    }

    VSOut o;
    o.pos = mul(gViewProj, worldPos);
    o.worldNorm = wn;
    o.uv = i.uv;
    return o;
}
)";

inline constexpr const char* kMesh3DOutlinePs = R"(
cbuffer FrameCB : register(b0) {
    column_major float4x4 gViewProj;
    column_major float4x4 gModel;
    float4 gLightDir;
    float4 gRimColor;
    float4 gBaseColor;
    float4 gParams0; // outlineWidth, metallicHint, globalAlpha, alphaMask
    float4 gParams1; // isOutline, hasTex, pad0, pad1
};
Texture2D<float4> gColor : register(t0);
SamplerState gLinear : register(s0);
struct PSIn {
    float4 pos       : SV_POSITION;
    float3 worldNorm : TEXCOORD0;
    float2 uv        : TEXCOORD1;
};
float4 main(PSIn i) : SV_TARGET {
    float4 tex = (gParams1.y > 0.5) ? gColor.SampleLevel(gLinear, i.uv, 0) : float4(1.0, 1.0, 1.0, 1.0);
    if (gParams0.w > 0.5 && tex.a * gBaseColor.a < 0.45) discard;
    float a = saturate(tex.a * gBaseColor.a * gParams0.z);
    if (a <= 0.002) discard;

    float3 texStraight = (tex.a > 1e-4) ? saturate(tex.rgb / tex.a) : float3(1.0, 1.0, 1.0);
    float3 baseTint = texStraight * gBaseColor.rgb;
    float3 ink = saturate(lerp(float3(0.10, 0.08, 0.13), baseTint * 0.28, 0.45));
    return float4(ink * a, a);
}
)";

inline constexpr const char* kMesh3DToonPs = R"(
cbuffer FrameCB : register(b0) {
    column_major float4x4 gViewProj;
    column_major float4x4 gModel;
    float4 gLightDir;
    float4 gRimColor;
    float4 gBaseColor;
    float4 gParams0; // outlineWidth, metallicHint, globalAlpha, alphaMask
    float4 gParams1; // isOutline, hasTex, pad0, pad1
};
Texture2D<float4> gColor : register(t0);
SamplerState gLinear : register(s0);
struct PSIn {
    float4 pos       : SV_POSITION;
    float3 worldNorm : TEXCOORD0;
    float2 uv        : TEXCOORD1;
};
float4 main(PSIn i, bool isFront : SV_IsFrontFace) : SV_TARGET {
    float4 tex = (gParams1.y > 0.5) ? gColor.SampleLevel(gLinear, i.uv, 0) : float4(1.0, 1.0, 1.0, 1.0);
    if (gParams0.w > 0.5 && tex.a * gBaseColor.a < 0.45) discard;
    float a = saturate(tex.a * gBaseColor.a * gParams0.z);
    if (a <= 0.002) discard;

    // gColor stores premultiplied BGRA8888; unpremultiply before lighting then re-multiply.
    float3 texStraight = (tex.a > 1e-4) ? saturate(tex.rgb / tex.a) : float3(0.0, 0.0, 0.0);
    float3 albedo = texStraight * gBaseColor.rgb;

    float wnLen2 = dot(i.worldNorm, i.worldNorm);
    float3 N = (wnLen2 > 1e-8) ? (i.worldNorm * rsqrt(wnLen2)) : float3(0.0, 1.0, 0.0);
    if (!isFront) N = -N;

    float lLen2 = dot(gLightDir.xyz, gLightDir.xyz);
    float3 L = (lLen2 > 1e-8) ? (gLightDir.xyz * rsqrt(lLen2)) : normalize(float3(0.35, 0.72, 0.60));

    // Recover camera-facing axis from the right-handed viewProj right (row 0) and up (row 1) rows.
    float3 rightAxis = float3(gViewProj._m00, gViewProj._m01, gViewProj._m02);
    float3 upAxis = float3(gViewProj._m10, gViewProj._m11, gViewProj._m12);
    float3 vRaw = cross(rightAxis, upAxis);
    float vLen2 = dot(vRaw, vRaw);
    float3 V = (vLen2 > 1e-8) ? (vRaw * rsqrt(vLen2)) : float3(0.0, 0.0, 1.0);

    float ndl = dot(N, L);
    float cel = smoothstep(-0.08, 0.08, ndl);
    float3 shadeTint = lerp(float3(0.68, 0.70, 0.78), float3(1.04, 1.04, 1.04), cel);
    float3 lit = albedo * shadeTint;

    float rim = pow(1.0 - saturate(abs(dot(N, V))), 3.0) * 0.28;
    lit += gRimColor.rgb * rim;

    float3 hRaw = L + V;
    float hLen2 = dot(hRaw, hRaw);
    float3 H = (hLen2 > 1e-8) ? (hRaw * rsqrt(hLen2)) : L;
    float ndh = saturate(dot(N, H));

    float metallic = saturate(gParams0.y);
    if (metallic > 0.35) {
        float metalBand = smoothstep(0.72, 0.80, ndh) * 0.65 + smoothstep(0.42, 0.52, ndh) * 0.22;
        float metalRim = pow(1.0 - saturate(abs(dot(N, V))), 2.2) * 0.35;
        lit = lerp(lit, lit * float3(0.90, 0.94, 1.02) + float3(0.18, 0.20, 0.24), metallic * 0.55);
        lit += float3(1.0, 1.0, 1.0) * (metalBand * metallic) + gRimColor.rgb * metalRim;
    } else {
        float sheen = smoothstep(0.86, 0.93, ndh) * 0.18;
        lit += lerp(float3(1.0, 1.0, 1.0), gRimColor.rgb, 0.4) * sheen;
    }

    float3 outRgb = min(saturate(lit) * a, float3(a, a, a));
    return float4(outRgb, a);
}
)";

} // namespace ac::gpu::d3d12_detail
