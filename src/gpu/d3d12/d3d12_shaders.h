#pragma once

namespace ac::gpu::d3d12_detail {

// ---------- Shared Constant Buffer Layouts (256-byte aligned in upload heap) ----------

struct alignas(16) ShadowCb {
    float viewW, viewH, centerX, centerY;
    float invRx, invRy, r, g;
    float b, a, globalAlpha, pad;
};

struct alignas(16) ParticleCb {
    float viewW, viewH, centerX, centerY;
    float radius, rotCos, rotSin, shape; // 0=smoke, 1=sparkle4, 2=ring, 3=circle
    float r, g, b, a;
    float globalAlpha, pad0, pad1, pad2;
};

struct alignas(16) VolumetricCb {
    float invA, invB, invC, invD;
    float invTx, invTy, dstLeft, dstTop;
    float invDstW, invDstH, dstW, dstH;
    float centerLocalX, srcW, srcH, alpha;
    float desaturate, sharpBilinear, sharpPxX, sharpPxY;
    float headYawRad, bodyYawRad, headPitchRad, bodyPitchRad;
    float neckV, parallaxStrength, shadeStrength, rimStrength;
    float groundAo, flipSignX, rimR, rimG;
    float rimB, useRowWarp, globalAlpha, viewW;
    float viewH, bodyMode, bodyWidthPad, pad2;
    float rowWarps[32][4]; // x=dxLocal, y=invScaleX
};

struct alignas(16) BlitUiCb {
    float scaleX, scaleY, offsetX, offsetY;
    float mode, globalAlpha, pad0, pad1; // 0=straight RGBA, 1=Alpha8, 2=premultiplied BGRA
};

// ---------- Compact HLSL SM 5.0 Shaders ----------

inline constexpr const char* kFullscreenVs = R"(
struct VSOut {
    float4 pos : SV_POSITION;
    float2 px  : TEXCOORD0;
};
cbuffer ViewCB : register(b0) {
    float4 viewInfo;
};
VSOut main(uint id : SV_VertexID) {
    float2 uv = float2((id << 1) & 2, id & 2);
    VSOut o;
    o.pos = float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0);
    o.px = float2(uv.x * viewInfo.x, uv.y * viewInfo.y);
    return o;
}
)";

inline constexpr const char* kShadowPs = R"(
cbuffer ShadowCB : register(b0) {
    float4 c0; // viewW, viewH, centerX, centerY
    float4 c1; // invRx, invRy, r, g
    float4 c2; // b, a, globalAlpha, pad
};
struct PSIn {
    float4 pos : SV_POSITION;
    float2 px  : TEXCOORD0;
};
float4 main(PSIn i) : SV_TARGET {
    float2 n = float2((i.pos.x - c0.z) * c1.x, (i.pos.y - c0.w) * c1.y);
    float r2 = dot(n, n);
    if (r2 >= 1.0) discard;
    float fall = 1.0 - r2;
    float a = c2.y * fall * fall * c2.z;
    if (a <= 0.002) discard;
    return float4(c1.z * a, c1.w * a, c2.x * a, a);
}
)";

inline constexpr const char* kParticlePs = R"(
cbuffer ParticleCB : register(b0) {
    float4 c0; // viewW, viewH, centerX, centerY
    float4 c1; // radius, rotCos, rotSin, shape
    float4 c2; // r, g, b, a
    float4 c3; // globalAlpha, pad...
};
struct PSIn {
    float4 pos : SV_POSITION;
    float2 px  : TEXCOORD0;
};
float4 main(PSIn i) : SV_TARGET {
    float2 d = i.pos.xy - c0.zw;
    float2 r = float2(d.x * c1.y + d.y * c1.z, -d.x * c1.z + d.y * c1.y);
    float rad = max(1.0, c1.x);
    float shape = c1.w;
    float cov = 0.0;
    if (shape < 0.5) {
        float dist = length(r) / rad;
        if (dist >= 1.0) discard;
        float f = 1.0 - dist * dist;
        cov = f * f;
    } else if (shape < 1.5) {
        float2 ar = abs(r) / rad;
        float star = pow(max(0.0, ar.x), 0.45) + pow(max(0.0, ar.y), 0.45);
        cov = saturate((1.0 - star) * 3.5);
    } else if (shape < 2.5) {
        float dist = abs(length(r) - rad);
        cov = saturate(1.5 - dist);
    } else {
        float dist = length(r) - rad;
        cov = saturate(0.5 - dist);
    }
    float a = c2.w * cov * c3.x;
    if (a <= 0.002) discard;
    return float4(c2.x * a, c2.y * a, c2.z * a, a);
}
)";

inline constexpr const char* kVolumetricVs = R"(
cbuffer VolCB : register(b0) {
    float4 v0; float4 v1; float4 v2; float4 v3;
    float4 v4; float4 v5; float4 v6; float4 v7;
    float4 v8; float4 v9;
    float4 rowWarps[32];
};
struct VSOut {
    float4 pos : SV_POSITION;
};
VSOut main(uint id : SV_VertexID) {
    float2 uv = float2((id << 1) & 2, id & 2);
    VSOut o;
    o.pos = float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0);
    return o;
}
)";

inline constexpr const char* kVolumetricPs = R"(
cbuffer VolCB : register(b0) {
    float4 v0; // invA, invB, invC, invD
    float4 v1; // invTx, invTy, dstLeft, dstTop
    float4 v2; // invDstW, invDstH, dstW, dstH
    float4 v3; // centerLocalX, srcW, srcH, alpha
    float4 v4; // desaturate, sharpBilinear, sharpPxX, sharpPxY
    float4 v5; // headYawRad, bodyYawRad, headPitchRad, bodyPitchRad
    float4 v6; // neckV, parallaxStrength, shadeStrength, rimStrength
    float4 v7; // groundAo, flipSignX, rimR, rimG
    float4 v8; // rimB, useRowWarp, globalAlpha, viewW
    float4 v9; // viewH, bodyMode, bodyWidthPad, pad2
    float4 rowWarps[32]; // x=dxLocal, y=invScaleX
};
Texture2D<float4> gColor : register(t0);
Texture2D<float4> gSurf  : register(t1);
SamplerState gLinear : register(s0);
SamplerState gPoint  : register(s1);

static const float kPi = 3.14159265;

float warpBodyV(float vIn, float bodyMode) {
    const float srcNeck = 0.54;
    const float srcKnee = 0.81;
    bool isMini = (bodyMode >= 1.5);
    float dstNeck = isMini ? 0.69 : 0.63;
    float dstKnee = isMini ? 0.89 : 0.86;

    float sHead = vIn * (srcNeck / dstNeck);
    float sTorso = srcNeck + (vIn - dstNeck) * ((srcKnee - srcNeck) / (dstKnee - dstNeck));
    float sLeg = srcKnee + (vIn - dstKnee) * ((1.0 - srcKnee) / (1.0 - dstKnee));

    float b1 = smoothstep(dstNeck - 0.055, dstNeck + 0.055, vIn);
    float b2 = smoothstep(dstKnee - 0.045, dstKnee + 0.045, vIn);
    return clamp(lerp(lerp(sHead, sTorso, b1), sLeg, b2), 0.0, 0.9999);
}

void warpBodyCoords(float uIn, float vIn, float uPivot, float bodyMode, float bodyWidthPad,
                    out float outU, out float outV) {
    bool isMini = (bodyMode >= 1.5);
    float dstNeck = isMini ? 0.69 : 0.63;
    float dstKnee = isMini ? 0.89 : 0.86;
    float headSx = isMini ? 1.26 : 1.16;
    float torsoSx = isMini ? 0.95 : 1.00;
    float legSx = isMini ? 0.92 : 0.96;
    float cheekBoost = isMini ? 0.045 : 0.032;

    float sv = warpBodyV(vIn, bodyMode);
    float wNeck = smoothstep(dstNeck - 0.07, dstNeck + 0.07, vIn);
    float wKnee = smoothstep(dstKnee - 0.05, dstKnee + 0.05, vIn);
    float cheek = sin(clamp((sv - 0.34) / 0.20, 0.0, 1.0) * kPi) * cheekBoost;
    float rowBodySx = lerp(lerp(headSx + cheek, torsoSx, wNeck), legSx, wKnee);
    outU = uPivot + (uIn - uPivot) * (bodyWidthPad / max(0.4, rowBodySx));
    outV = sv;
}

float4 sampleSprite(float2 uv) {
    float2 sampleUv = uv;
    if (v4.y > 0.5) {
        float2 sz = v3.yz;
        float2 p = sampleUv * sz - 0.5;
        float2 i0 = floor(p);
        float2 f = p - i0;
        f = clamp((f - 0.5) * v4.zw + 0.5, 0.0, 1.0);
        sampleUv = (i0 + f + 0.5) / sz;
    }
    return gColor.SampleLevel(gLinear, sampleUv, 0);
}

float3 invRotLight(float3 l, float cosY, float sinY, float cosP, float sinP, float flipX) {
    float tx = l.x * cosY - l.z * sinY;
    float tz = l.x * sinY + l.z * cosY;
    float oy = l.y * cosP + tz * sinP;
    float oz = -l.y * sinP + tz * cosP;
    return float3(tx * flipX, oy, oz);
}

float4 main(float4 svPos : SV_POSITION) : SV_TARGET {
    float2 lp = float2(v0.x * svPos.x + v0.z * svPos.y + v1.x,
                       v0.y * svPos.x + v0.w * svPos.y + v1.y);
    float u = (lp.x - v1.z) * v2.x;
    float v = (lp.y - v1.w) * v2.y;
    if (v < 0.0 || v >= 1.0) discard;

    float bu = u;
    float bv = v;
    if (v9.y > 0.5) {
        float uPivot = clamp(-v1.z * v2.x, 0.25, 0.75);
        warpBodyCoords(u, v, uPivot, v9.y, v9.z, bu, bv);
        if (bu < 0.0 || bu >= 1.0) discard;
    }

    float su = bu;
    if (v8.y > 0.5) {
        int wi = clamp(int(bv * 32.0), 0, 31);
        float2 rw = rowWarps[wi].xy;
        float lx = v1.z + bu * v2.z - rw.x;
        su = ((v3.x + (lx - v3.x) * rw.y) - v1.z) * v2.x;
    }
    if (su < 0.0 || su >= 1.0) discard;

    float vRow = saturate(bv);
    float headW = 1.0 - smoothstep(v6.x - 0.11, v6.x + 0.11, vRow);
    float footAnchor = 1.0 - smoothstep(0.84, 0.98, vRow);
    float rowYaw = clamp(lerp(v5.y, v5.x, headW) * footAnchor, -0.75, 0.75);
    float rowPitch = clamp(lerp(v5.w, v5.z, headW) * footAnchor, -0.45, 0.45);
    float cosY = cos(rowYaw);
    float sinY = sin(rowYaw);
    float cosP = cos(rowPitch);
    float sinP = sin(rowPitch);
    float flipX = (v7.y >= 0.0) ? 1.0 : -1.0;

    float rowPU = clamp(sinY * 0.185 * v6.y, -0.155, 0.155) * flipX;
    float rowPV = clamp(sinP * 0.115 * v6.y, -0.100, 0.100);

    float u0 = su;
    float v0 = bv;
    float depth = gSurf.SampleLevel(gLinear, float2(u0, v0), 0).a;
    float sv = v0;
    if (depth > 0.0) {
        su = clamp(u0 - depth * rowPU, 0.0005, 0.9995);
        sv = clamp(v0 + depth * rowPV, 0.0005, 0.9995);
    }

    float4 col = sampleSprite(float2(su, sv));
    if (depth > 0.0 && col.a < 0.92) {
        float4 baseCol = sampleSprite(float2(u0, v0));
        col = col + baseCol * (1.0 - col.a);
    }
    if (col.a <= 0.002) discard;

    float3 surf = gSurf.SampleLevel(gPoint, float2(su, sv), 0).rgb;
    float3 N = float3(surf.r * 2.0 - 1.0, surf.g * 2.0 - 1.0, surf.b);
    float3 keyDir = normalize(float3(-0.46, -0.58, 0.67));
    float3 Lk = invRotLight(keyDir, cosY, sinY, cosP, sinP, flipX);
    float rimSide = clamp(rowYaw * 2.4, -1.0, 1.0);
    float3 rimDir = normalize(float3(0.55 * rimSide - 0.25, -0.52, 0.42));
    float3 Lr = invRotLight(rimDir, cosY, sinY, cosP, sinP, flipX);
    float3 V = invRotLight(float3(0.0, 0.0, 1.0), cosY, sinY, cosP, sinP, flipX);

    float rowAo = 1.0 - 0.055 * v7.x * smoothstep(0.88, 0.99, vRow);
    float ndotl = dot(N, Lk);
    float shadeDelta = clamp((ndotl - 0.44) * 0.26 * v6.z, -0.12, 0.13);
    float lightMul = clamp((1.0 + shadeDelta) * rowAo, 0.74, 1.23);

    float ndotv = saturate(dot(N, V));
    float fres = 1.0 - ndotv;
    float rimDot = dot(N, Lr);
    float rimTerm = (rimDot > 0.0) ? min(0.265, fres * fres * rimDot * 0.22 * v6.w) : 0.0;

    float3 rimCol = float3(v7.z, v7.w, v8.x);
    col.rgb = min(float3(col.a, col.a, col.a), col.rgb * lightMul + rimCol * (rimTerm * col.a));

    if (v4.x > 0.002) {
        float lum = dot(col.rgb, float3(0.30, 0.59, 0.11));
        float stone = min(col.a, lum * 0.85 + col.a * 0.12);
        col.rgb = lerp(col.rgb, float3(stone, stone, stone), saturate(v4.x));
    }

    float ea = saturate(v3.w) * saturate(v8.z);
    return col * ea;
}
)";

inline constexpr const char* kUiVs = R"(
cbuffer UiCB : register(b0) {
    float4 s; // scaleX, scaleY, offsetX, offsetY
    float4 m; // mode, globalAlpha, pad, pad
};
struct VSIn {
    float2 pos : POSITION;
    float2 uv  : TEXCOORD0;
    float4 col : COLOR0;
};
struct VSOut {
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
    float4 col : COLOR0;
};
VSOut main(VSIn i) {
    VSOut o;
    o.pos = float4(i.pos.x * s.x + s.z, i.pos.y * s.y + s.w, 0.0, 1.0);
    o.uv = i.uv;
    o.col = i.col;
    return o;
}
)";

inline constexpr const char* kUiPs = R"(
cbuffer UiCB : register(b0) {
    float4 s;
    float4 m; // mode: 0=straight RGBA, 1=Alpha8, 2=premultiplied BGRA
};
Texture2D<float4> gTex : register(t0);
SamplerState gLinear : register(s0);
struct PSIn {
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
    float4 col : COLOR0;
};
float4 main(PSIn i) : SV_TARGET {
    float4 t = gTex.SampleLevel(gLinear, i.uv, 0);
    float4 c = i.col;
    if (m.x < 0.5) {
        float4 o = t * c;
        o.a *= m.y;
        o.rgb *= o.a;
        return o;
    } else if (m.x < 1.5) {
        float a = c.a * t.r * m.y;
        return float4(c.rgb * a, a);
    } else {
        float a = t.a * c.a * m.y;
        float3 rgb = t.rgb * c.rgb * (c.a * m.y);
        return float4(min(rgb, float3(a, a, a)), a);
    }
}
)";

} // namespace ac::gpu::d3d12_detail
