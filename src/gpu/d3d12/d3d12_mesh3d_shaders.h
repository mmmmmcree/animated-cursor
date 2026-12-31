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
    float isOutline, hasTex, toonMaterial, alphaCutoff;
    float hasFaceSdf, faceSdfThreshold, faceSdfMirrorU, pad;
};
static_assert(sizeof(Mesh3DFrameCb) == 224, "Mesh3DFrameCb layout mismatch");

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
    float4 gParams1; // isOutline, hasTex, toonMaterial, alphaCutoff
    float4 gFaceSdf; // enabled, threshold, mirrorU, unused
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
    float4 gParams1; // isOutline, hasTex, toonMaterial, alphaCutoff
    float4 gFaceSdf; // enabled, threshold, mirrorU, unused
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
    if (gParams0.w > 0.5 && tex.a * gBaseColor.a < gParams1.w) discard;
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
    float4 gParams1; // isOutline, hasTex, toonMaterial, alphaCutoff
    float4 gFaceSdf; // enabled, threshold, mirrorU, unused
};
Texture2D<float4> gColor : register(t0);
Texture2D<float4> gFaceMask : register(t1);
SamplerState gLinear : register(s0);
struct PSIn {
    float4 pos       : SV_POSITION;
    float3 worldNorm : TEXCOORD0;
    float2 uv        : TEXCOORD1;
};
// Keep IDs and lighting aligned with gpu::ToonMaterial and ToonLighting::shade.
static const int Generic = 0, Skin = 1, Hair = 2, Eye = 3, Cloth = 4, Metal = 5;
float3 shadeToon(float3 base, float3 n, int role, float metallic, float2 uv,
                 float3 light, float3 view, float3 halfDir, float3 rim, float3 cameraUp, float3 modelUp) {
    const float ndl = dot(n, light);
    const float ndh = dot(n, halfDir);
    const float ndv = dot(n, view);
    const float edge = 1.0 - clamp(abs(ndv), 0.0, 1.0);
    const float fresnel = edge * edge * edge;
    const float3 white = float3(1, 1, 1);
    if (role == Skin) {
        // Wide, warm penumbra keeps fine facial features readable.
        float wrap = smoothstep(-0.54, 0.24, ndl);
        if (gFaceSdf.x > 0.5) {
            float2 maskUv = float2(gFaceSdf.z > 0.5 ? 1.0 - uv.x : uv.x, uv.y);
            float mask = gFaceMask.SampleLevel(gLinear, maskUv, 0).r;
            wrap = smoothstep(-0.03, 0.03, mask - lerp(-0.03, 1.03, gFaceSdf.y));
        }
        const float3 shadow = base * float3(0.92, 0.78, 0.80);
        return lerp(shadow, base * 1.02, wrap) + rim * (0.07 * fresnel);
    }
    if (role == Eye) {
        const float glint = smoothstep(0.982, 0.999, ndh);
        return base * (0.92 + 0.12 * smoothstep(-0.30, 0.62, ndl))
             + white * (0.58 * glint) + rim * (0.09 * fresnel);
    }
    if (role == Cloth) {
        const float mid = smoothstep(-0.22, 0.02, ndl);
        const float key = smoothstep(0.48, 0.65, ndl);
        const float3 shadow = base * float3(0.61, 0.64, 0.73);
        return lerp(shadow, base * 0.86, mid) + base * (0.16 * key) + rim * (0.10 * fresnel);
    }
    if (role == Metal || (role == Generic && metallic > 0.35)) {
        // Analytic studio reflection from the camera-space reflection vector.
        const float rx = 2.0 * ndv * dot(n, cross(cameraUp, view));
        const float ry = 2.0 * ndv * dot(n, cameraUp);
        const float sky = smoothstep(-0.19, 0.04, ry);
        // Two softboxes preserve curvature on near-vertical polished surfaces.
        const float panels = (1.0 - smoothstep(0.03, 0.32, abs(abs(rx) - 0.46)))
                           * smoothstep(0.48, 0.82, ndv);
        const float stripLight = smoothstep(0.60, 0.94, ry);
        const float broad = smoothstep(0.50, 0.91, ndh);
        const float strength = max(0.62, metallic);
        const float3 reflected = base * (0.51 + 0.34 * sky + 0.09 * broad)
                             + white * (0.38 * panels + 0.30 * stripLight + 0.08 * broad)
                             + rim * (0.32 * edge * edge);
        return lerp(base, reflected, strength);
    }
    const float cel = smoothstep(-0.08, 0.08, ndl);
    const float3 shadow = base * float3(0.68, 0.70, 0.78);
    const float3 lit = lerp(shadow, base * 1.04, cel);
    if (role == Hair) {
        // Project model up onto the surface for a strand direction even on
        // meshes without tangents. Fade out before the pole becomes singular.
        const float3 t = modelUp - n * dot(modelUp, n);
        const float th = dot(t, halfDir);
        const float tt = dot(t, t);
        const float band = 1.0 - smoothstep(0.002, 0.052, th * th / max(0.01, tt));
        const float shine = band * smoothstep(0.02, 0.16, tt) * smoothstep(0.30, 0.84, ndh);
        return lit + lerp(base, rim, 0.65) * (0.31 * shine) + rim * (0.19 * fresnel);
    }
    const float sheen = smoothstep(0.86, 0.93, ndh) * 0.18;
    return lit + rim * (0.28 * fresnel) + lerp(white, rim, 0.4) * sheen;
}

float4 main(PSIn i, bool isFront : SV_IsFrontFace) : SV_TARGET {
    float4 tex = (gParams1.y > 0.5) ? gColor.SampleLevel(gLinear, i.uv, 0) : float4(1.0, 1.0, 1.0, 1.0);
    if (gParams0.w > 0.5 && tex.a * gBaseColor.a < gParams1.w) discard;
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

    float3 hRaw = L + V;
    float hLen2 = dot(hRaw, hRaw);
    float3 H = (hLen2 > 1e-8) ? (hRaw * rsqrt(hLen2)) : L;
    float3 modelAxis = float3(gModel._m01, gModel._m11, gModel._m21);
    float3 cameraUp = dot(upAxis, upAxis) > 1e-12 ? normalize(upAxis) : float3(0, 1, 0);
    float3 modelUp = dot(modelAxis, modelAxis) > 1e-12 ? normalize(modelAxis) : float3(0, 1, 0);
    float3 lit = shadeToon(albedo, N, (int)gParams1.z, saturate(gParams0.y), i.uv,
                           L, V, H, gRimColor.rgb, cameraUp, modelUp);

    float3 outRgb = min(saturate(lit) * a, float3(a, a, a));
    return float4(outRgb, a);
}
)";

} // namespace ac::gpu::d3d12_detail
