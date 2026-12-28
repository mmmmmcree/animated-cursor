#include "imgui_sw_renderer.h"

#include "core/math_utils.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace ac::ui {

namespace {

inline uint32_t div255(uint32_t x) {
    return (x + 128u + ((x + 128u) >> 8)) >> 8;
}

inline void unpackImCol32U8(ImU32 c, uint32_t& r, uint32_t& g, uint32_t& b, uint32_t& a) {
    r = c & 0xFFu;
    g = (c >> 8) & 0xFFu;
    b = (c >> 16) & 0xFFu;
    a = (c >> 24) & 0xFFu;
}

inline void unpackImCol32(ImU32 c, float& r, float& g, float& b, float& a) {
    r = (c & 0xFFu) * (1.0f / 255.0f);
    g = ((c >> 8) & 0xFFu) * (1.0f / 255.0f);
    b = ((c >> 16) & 0xFFu) * (1.0f / 255.0f);
    a = ((c >> 24) & 0xFFu) * (1.0f / 255.0f);
}

inline void blendPremul8(uint8_t* dp, uint32_t sr, uint32_t sg, uint32_t sb, uint32_t sa) {
    if (sa == 0u) return;
    if (sa >= 255u) {
        dp[0] = static_cast<uint8_t>(sb);
        dp[1] = static_cast<uint8_t>(sg);
        dp[2] = static_cast<uint8_t>(sr);
        dp[3] = 255u;
        return;
    }
    uint32_t invA = 255u - sa;
    uint32_t db = sb + div255(static_cast<uint32_t>(dp[0]) * invA);
    uint32_t dg = sg + div255(static_cast<uint32_t>(dp[1]) * invA);
    uint32_t dr = sr + div255(static_cast<uint32_t>(dp[2]) * invA);
    uint32_t da = sa + div255(static_cast<uint32_t>(dp[3]) * invA);
    dp[0] = static_cast<uint8_t>(db > 255u ? 255u : db);
    dp[1] = static_cast<uint8_t>(dg > 255u ? 255u : dg);
    dp[2] = static_cast<uint8_t>(dr > 255u ? 255u : dr);
    dp[3] = static_cast<uint8_t>(da > 255u ? 255u : da);
}

struct AlignedQuad {
    float minX = 0.0f, minY = 0.0f, maxX = 0.0f, maxY = 0.0f;
    float uMinX = 0.0f, uMaxX = 0.0f, vMinY = 0.0f, vMaxY = 0.0f;
    ImU32 col = 0;
    bool uniformUv = false;
};

bool tryExtractAlignedQuad(const ImDrawVert* v, AlignedQuad& out) {
    const ImU32 col = v[0].col;
    for (int i = 1; i < 6; ++i) {
        if (v[i].col != col) return false;
    }
    float minX = v[0].pos.x, maxX = v[0].pos.x;
    float minY = v[0].pos.y, maxY = v[0].pos.y;
    for (int i = 1; i < 6; ++i) {
        minX = std::min(minX, v[i].pos.x);
        maxX = std::max(maxX, v[i].pos.x);
        minY = std::min(minY, v[i].pos.y);
        maxY = std::max(maxY, v[i].pos.y);
    }
    const float w = maxX - minX;
    const float h = maxY - minY;
    if (w <= 0.0f || h <= 0.0f) return false;

    float area0 = std::abs((v[1].pos.x - v[0].pos.x) * (v[2].pos.y - v[0].pos.y) -
                           (v[1].pos.y - v[0].pos.y) * (v[2].pos.x - v[0].pos.x)) * 0.5f;
    float area1 = std::abs((v[4].pos.x - v[3].pos.x) * (v[5].pos.y - v[3].pos.y) -
                           (v[4].pos.y - v[3].pos.y) * (v[5].pos.x - v[3].pos.x)) * 0.5f;
    if (std::abs((area0 + area1) - (w * h)) > 1.0f) return false;

    bool hasU0 = false, hasU1 = false, hasV0 = false, hasV1 = false;
    float u0 = 0.0f, u1 = 0.0f, v0 = 0.0f, v1 = 0.0f;
    for (int i = 0; i < 6; ++i) {
        const bool isLeft = std::abs(v[i].pos.x - minX) <= 0.05f;
        const bool isRight = std::abs(v[i].pos.x - maxX) <= 0.05f;
        const bool isTop = std::abs(v[i].pos.y - minY) <= 0.05f;
        const bool isBot = std::abs(v[i].pos.y - maxY) <= 0.05f;
        if ((!isLeft && !isRight) || (!isTop && !isBot)) return false;

        if (isLeft) {
            if (!hasU0) { u0 = v[i].uv.x; hasU0 = true; }
            else if (std::abs(v[i].uv.x - u0) > 1e-5f) return false;
        } else {
            if (!hasU1) { u1 = v[i].uv.x; hasU1 = true; }
            else if (std::abs(v[i].uv.x - u1) > 1e-5f) return false;
        }
        if (isTop) {
            if (!hasV0) { v0 = v[i].uv.y; hasV0 = true; }
            else if (std::abs(v[i].uv.y - v0) > 1e-5f) return false;
        } else {
            if (!hasV1) { v1 = v[i].uv.y; hasV1 = true; }
            else if (std::abs(v[i].uv.y - v1) > 1e-5f) return false;
        }
    }
    if (!hasU0 || !hasU1 || !hasV0 || !hasV1) return false;

    out.minX = minX; out.minY = minY; out.maxX = maxX; out.maxY = maxY;
    out.uMinX = u0; out.uMaxX = u1; out.vMinY = v0; out.vMaxY = v1;
    out.col = col;
    out.uniformUv = (std::abs(u0 - u1) <= 1e-6f && std::abs(v0 - v1) <= 1e-6f);
    return true;
}

inline void drawSolidRect(Canvas2D& target, const AlignedQuad& q, const ImVec4& clip) {
    uint32_t cr, cg, cb, ca;
    unpackImCol32U8(q.col, cr, cg, cb, ca);
    if (ca == 0u) return;

    int x0 = std::max({0, static_cast<int>(std::floor(q.minX)), static_cast<int>(std::floor(clip.x))});
    int y0 = std::max({0, static_cast<int>(std::floor(q.minY)), static_cast<int>(std::floor(clip.y))});
    int x1 = std::min({target.width() - 1, static_cast<int>(std::ceil(q.maxX)) - 1, static_cast<int>(std::ceil(clip.z)) - 1});
    int y1 = std::min({target.height() - 1, static_cast<int>(std::ceil(q.maxY)) - 1, static_cast<int>(std::ceil(clip.w)) - 1});
    if (x0 > x1 || y0 > y1) return;

    const int spanW = x1 - x0 + 1;
    const int tw = target.width();
    uint8_t* base = target.data();

    if (ca == 255u) {
        const uint32_t bgra = (255u << 24) | (cr << 16) | (cg << 8) | cb;
        for (int y = y0; y <= y1; ++y) {
            uint32_t* row32 = reinterpret_cast<uint32_t*>(base + static_cast<size_t>(y) * tw * 4);
            std::fill_n(row32 + x0, spanW, bgra);
        }
        return;
    }

    const uint32_t sr = div255(cr * ca);
    const uint32_t sg = div255(cg * ca);
    const uint32_t sb = div255(cb * ca);
    for (int y = y0; y <= y1; ++y) {
        uint8_t* dp = base + (static_cast<size_t>(y) * tw + x0) * 4;
        for (int x = 0; x < spanW; ++x, dp += 4) {
            blendPremul8(dp, sr, sg, sb, ca);
        }
    }
}

} // namespace

void ImguiSwRenderer::init(ImGuiIO& io) {
    io.BackendRendererName = "AnimatedCursor_ImguiSwRenderer";
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
}

void ImguiSwRenderer::shutdown() {
    textures_.clear();
}

void ImguiSwRenderer::registerPreviewTexture(ImTextureID id, const Canvas2D* canvas) {
    if (!canvas || canvas->width() <= 0 || canvas->height() <= 0) {
        textures_.erase(id);
        return;
    }
    TexView tv{};
    tv.width = canvas->width();
    tv.height = canvas->height();
    tv.pixels = canvas->data();
    tv.isPremultipliedBgra = true;
    tv.isAlpha8 = false;
    textures_[id] = tv;
}

void ImguiSwRenderer::syncTextures(ImDrawData* drawData) {
    if (!drawData || !drawData->Textures) return;
    for (ImTextureData* tex : *drawData->Textures) {
        if (tex->Status == ImTextureStatus_Destroyed) continue;
        if (tex->Status == ImTextureStatus_OK) {
            ImTextureID curId = tex->GetTexID();
            if (curId != ImTextureID_Invalid && textures_.find(curId) != textures_.end()) {
                continue;
            }
            if (!tex->Pixels || tex->Width <= 0 || tex->Height <= 0) continue;
            // Defensively re-register missing texture after backend switch (e.g. D3D12 -> CPU fallback).
            TexView tv{};
            tv.width = tex->Width;
            tv.height = tex->Height;
            tv.pixels = tex->Pixels;
            tv.isPremultipliedBgra = false;
            tv.isAlpha8 = (tex->Format == ImTextureFormat_Alpha8);
            ImTextureID swId = static_cast<ImTextureID>(1000u + static_cast<uint64_t>(tex->UniqueID));
            tex->SetTexID(swId);
            textures_[swId] = tv;
            continue;
        }
        if (tex->Status == ImTextureStatus_WantCreate || tex->Status == ImTextureStatus_WantUpdates) {
            ImTextureID id = tex->GetTexID();
            if (id == ImTextureID_Invalid) {
                id = static_cast<ImTextureID>(1000u + static_cast<uint64_t>(tex->UniqueID));
                tex->SetTexID(id);
            }
            TexView tv{};
            tv.width = tex->Width;
            tv.height = tex->Height;
            tv.pixels = tex->Pixels;
            tv.isPremultipliedBgra = false;
            tv.isAlpha8 = (tex->Format == ImTextureFormat_Alpha8);
            textures_[id] = tv;
            tex->SetStatus(ImTextureStatus_OK);
        } else if (tex->Status == ImTextureStatus_WantDestroy) {
            ImTextureID id = tex->GetTexID();
            textures_.erase(id);
            tex->SetTexID(ImTextureID_Invalid);
            tex->SetStatus(ImTextureStatus_Destroyed);
        }
    }
}

void ImguiSwRenderer::sampleTex(const TexView& tex, float u, float v, float& outR, float& outG, float& outB, float& outA) const {
    if (!tex.pixels || tex.width <= 0 || tex.height <= 0) {
        outR = outG = outB = outA = 1.0f;
        return;
    }
    float fx = clampf(u, 0.0f, 1.0f) * static_cast<float>(tex.width) - 0.5f;
    float fy = clampf(v, 0.0f, 1.0f) * static_cast<float>(tex.height) - 0.5f;
    int x0 = std::clamp(static_cast<int>(std::floor(fx)), 0, tex.width - 1);
    int y0 = std::clamp(static_cast<int>(std::floor(fy)), 0, tex.height - 1);
    int x1 = std::min(x0 + 1, tex.width - 1);
    int y1 = std::min(y0 + 1, tex.height - 1);
    float tx = clampf(fx - static_cast<float>(x0), 0.0f, 1.0f);
    float ty = clampf(fy - static_cast<float>(y0), 0.0f, 1.0f);

    auto fetch = [&](int x, int y, float& r, float& g, float& b, float& a) {
        if (tex.isAlpha8) {
            r = g = b = 1.0f;
            a = tex.pixels[static_cast<size_t>(y) * tex.width + x] * (1.0f / 255.0f);
        } else if (tex.isPremultipliedBgra) {
            const uint8_t* p = tex.pixels + (static_cast<size_t>(y) * tex.width + x) * 4;
            b = p[0] * (1.0f / 255.0f);
            g = p[1] * (1.0f / 255.0f);
            r = p[2] * (1.0f / 255.0f);
            a = p[3] * (1.0f / 255.0f);
        } else {
            const uint8_t* p = tex.pixels + (static_cast<size_t>(y) * tex.width + x) * 4;
            r = p[0] * (1.0f / 255.0f);
            g = p[1] * (1.0f / 255.0f);
            b = p[2] * (1.0f / 255.0f);
            a = p[3] * (1.0f / 255.0f);
        }
    };

    float r00, g00, b00, a00, r10, g10, b10, a10;
    float r01, g01, b01, a01, r11, g11, b11, a11;
    fetch(x0, y0, r00, g00, b00, a00);
    fetch(x1, y0, r10, g10, b10, a10);
    fetch(x0, y1, r01, g01, b01, a01);
    fetch(x1, y1, r11, g11, b11, a11);

    float w00 = (1.0f - tx) * (1.0f - ty);
    float w10 = tx * (1.0f - ty);
    float w01 = (1.0f - tx) * ty;
    float w11 = tx * ty;
    outR = r00 * w00 + r10 * w10 + r01 * w01 + r11 * w11;
    outG = g00 * w00 + g10 * w10 + g01 * w01 + g11 * w11;
    outB = b00 * w00 + b10 * w10 + b01 * w01 + b11 * w11;
    outA = a00 * w00 + a10 * w10 + a01 * w01 + a11 * w11;
}

void ImguiSwRenderer::drawTriangle(
    Canvas2D& target,
    const ImDrawVert& v0,
    const ImDrawVert& v1,
    const ImDrawVert& v2,
    const ImVec4& clip,
    const TexView* tex,
    bool isWhiteTex) {
    float area = (v1.pos.x - v0.pos.x) * (v2.pos.y - v0.pos.y) -
                 (v1.pos.y - v0.pos.y) * (v2.pos.x - v0.pos.x);
    if (std::abs(area) < 1e-4f) return;

    int x0 = std::max(static_cast<int>(std::floor(std::min({v0.pos.x, v1.pos.x, v2.pos.x}))),
                      static_cast<int>(std::floor(clip.x)));
    int y0 = std::max(static_cast<int>(std::floor(std::min({v0.pos.y, v1.pos.y, v2.pos.y}))),
                      static_cast<int>(std::floor(clip.y)));
    int x1 = std::min(static_cast<int>(std::ceil(std::max({v0.pos.x, v1.pos.x, v2.pos.x}))) - 1,
                      static_cast<int>(std::ceil(clip.z)) - 1);
    int y1 = std::min(static_cast<int>(std::ceil(std::max({v0.pos.y, v1.pos.y, v2.pos.y}))) - 1,
                      static_cast<int>(std::ceil(clip.w)) - 1);

    x0 = std::max(0, x0);
    y0 = std::max(0, y0);
    x1 = std::min(target.width() - 1, x1);
    y1 = std::min(target.height() - 1, y1);
    if (x0 > x1 || y0 > y1) return;

    const float invArea = 1.0f / area;
    const float dw0_dx = (v1.pos.y - v2.pos.y) * invArea;
    const float dw0_dy = (v2.pos.x - v1.pos.x) * invArea;
    const float dw1_dx = (v2.pos.y - v0.pos.y) * invArea;
    const float dw1_dy = (v0.pos.x - v2.pos.x) * invArea;

    const float px0 = static_cast<float>(x0) + 0.5f;
    const float py0 = static_cast<float>(y0) + 0.5f;
    float rowW0 = ((v1.pos.x - px0) * (v2.pos.y - py0) - (v1.pos.y - py0) * (v2.pos.x - px0)) * invArea;
    float rowW1 = ((v2.pos.x - px0) * (v0.pos.y - py0) - (v2.pos.y - py0) * (v0.pos.x - px0)) * invArea;

    const bool solidFlat = isWhiteTex && (v0.col == v1.col && v1.col == v2.col);
    uint8_t* base = target.data();
    const int tw = target.width();

    if (solidFlat) {
        uint32_t cr, cg, cb, ca;
        unpackImCol32U8(v0.col, cr, cg, cb, ca);
        if (ca == 0u) return;
        const uint32_t sr = div255(cr * ca);
        const uint32_t sg = div255(cg * ca);
        const uint32_t sb = div255(cb * ca);
        for (int y = y0; y <= y1; ++y) {
            float w0 = rowW0;
            float w1 = rowW1;
            uint8_t* dp = base + (static_cast<size_t>(y) * tw + x0) * 4;
            for (int x = x0; x <= x1; ++x, w0 += dw0_dx, w1 += dw1_dx, dp += 4) {
                float w2 = 1.0f - w0 - w1;
                if (w0 < -1e-4f || w1 < -1e-4f || w2 < -1e-4f) continue;
                blendPremul8(dp, sr, sg, sb, ca);
            }
            rowW0 += dw0_dy;
            rowW1 += dw1_dy;
        }
        return;
    }

    float r0, g0, b0, a0, r1, g1, b1, a1, r2, g2, b2, a2;
    unpackImCol32(v0.col, r0, g0, b0, a0);
    unpackImCol32(v1.col, r1, g1, b1, a1);
    unpackImCol32(v2.col, r2, g2, b2, a2);

    for (int y = y0; y <= y1; ++y) {
        float w0 = rowW0;
        float w1 = rowW1;
        uint8_t* dp = base + (static_cast<size_t>(y) * tw + x0) * 4;
        for (int x = x0; x <= x1; ++x, w0 += dw0_dx, w1 += dw1_dx, dp += 4) {
            float w2 = 1.0f - w0 - w1;
            if (w0 < -1e-4f || w1 < -1e-4f || w2 < -1e-4f) continue;

            float cr = r0 * w0 + r1 * w1 + r2 * w2;
            float cg = g0 * w0 + g1 * w1 + g2 * w2;
            float cb = b0 * w0 + b1 * w1 + b2 * w2;
            float ca = a0 * w0 + a1 * w1 + a2 * w2;

            float sr, sg, sb, sa;
            if (tex && !isWhiteTex) {
                float u = v0.uv.x * w0 + v1.uv.x * w1 + v2.uv.x * w2;
                float v = v0.uv.y * w0 + v1.uv.y * w1 + v2.uv.y * w2;
                float tr, tg, tb, ta;
                sampleTex(*tex, u, v, tr, tg, tb, ta);
                if (tex->isPremultipliedBgra) {
                    sr = tr * cr * ca;
                    sg = tg * cg * ca;
                    sb = tb * cb * ca;
                    sa = ta * ca;
                } else {
                    sa = ta * ca;
                    sr = tr * cr * sa;
                    sg = tg * cg * sa;
                    sb = tb * cb * sa;
                }
            } else {
                sa = ca;
                sr = cr * ca;
                sg = cg * ca;
                sb = cb * ca;
            }
            blendPremul8(
                dp,
                static_cast<uint32_t>(clampf(sr, 0.0f, 1.0f) * 255.0f + 0.5f),
                static_cast<uint32_t>(clampf(sg, 0.0f, 1.0f) * 255.0f + 0.5f),
                static_cast<uint32_t>(clampf(sb, 0.0f, 1.0f) * 255.0f + 0.5f),
                static_cast<uint32_t>(clampf(sa, 0.0f, 1.0f) * 255.0f + 0.5f));
        }
        rowW0 += dw0_dy;
        rowW1 += dw1_dy;
    }
}

void ImguiSwRenderer::render(ImDrawData* drawData, Canvas2D& target, uint32_t clearColorBgra) {
    if (!drawData || target.width() <= 0 || target.height() <= 0) return;
    syncTextures(drawData);

    const int tw = target.width();
    const int th = target.height();
    uint8_t* base = target.data();
    const size_t count = static_cast<size_t>(tw) * th;
    std::fill_n(reinterpret_cast<uint32_t*>(base), count, clearColorBgra);

    auto drawTexturedQuad = [&](const AlignedQuad& q, const ImVec4& clip, const TexView& tv) {
        if (!tv.pixels || tv.width <= 0 || tv.height <= 0) return;
        uint32_t cr, cg, cb, ca;
        unpackImCol32U8(q.col, cr, cg, cb, ca);
        if (ca == 0u) return;

        int x0 = std::max({0, static_cast<int>(std::floor(q.minX)), static_cast<int>(std::floor(clip.x))});
        int y0 = std::max({0, static_cast<int>(std::floor(q.minY)), static_cast<int>(std::floor(clip.y))});
        int x1 = std::min({tw - 1, static_cast<int>(std::ceil(q.maxX)) - 1, static_cast<int>(std::ceil(clip.z)) - 1});
        int y1 = std::min({th - 1, static_cast<int>(std::ceil(q.maxY)) - 1, static_cast<int>(std::ceil(clip.w)) - 1});
        if (x0 > x1 || y0 > y1) return;

        const float w = q.maxX - q.minX;
        const float h = q.maxY - q.minY;
        const float texWf = static_cast<float>(tv.width);
        const float texHf = static_cast<float>(tv.height);
        const float duDx = (q.uMaxX - q.uMinX) * texWf / w;
        const float dvDy = (q.vMaxY - q.vMinY) * texHf / h;
        const float fxStart = q.uMinX * texWf - 0.5f + (static_cast<float>(x0) + 0.5f - q.minX) * duDx;
        const float fyStart = q.vMinY * texHf - 0.5f + (static_cast<float>(y0) + 0.5f - q.minY) * dvDy;

        const bool exact1to1 = (std::abs(std::abs(duDx) - 1.0f) < 0.02f &&
                                std::abs(std::abs(dvDy) - 1.0f) < 0.02f);
        const bool whiteMul = (q.col == 0xFFFFFFFFu);

        const int32_t duFix = static_cast<int32_t>(std::lround(duDx * 65536.0f));
        const int32_t dvFix = static_cast<int32_t>(std::lround(dvDy * 65536.0f));
        const int32_t fxFix0 = static_cast<int32_t>(std::lround(fxStart * 65536.0f));
        int32_t fyFix = static_cast<int32_t>(std::lround(fyStart * 65536.0f));
        const int maxTx = tv.width - 1;
        const int maxTy = tv.height - 1;
        const int spanW = x1 - x0 + 1;

        if (exact1to1) {
            for (int y = y0; y <= y1; ++y, fyFix += dvFix) {
                int ty = (fyFix + 32768) >> 16;
                ty = (ty < 0) ? 0 : (ty > maxTy ? maxTy : ty);
                uint8_t* dp = base + (static_cast<size_t>(y) * tw + x0) * 4;
                int32_t fxFix = fxFix0;
                if (tv.isAlpha8) {
                    const uint8_t* srcRow = tv.pixels + static_cast<size_t>(ty) * tv.width;
                    for (int x = 0; x < spanW; ++x, fxFix += duFix, dp += 4) {
                        int tx = (fxFix + 32768) >> 16;
                        tx = (tx < 0) ? 0 : (tx > maxTx ? maxTx : tx);
                        uint32_t ta = srcRow[tx];
                        if (ta == 0u) continue;
                        uint32_t effA = div255(ta * ca);
                        blendPremul8(dp, div255(cr * effA), div255(cg * effA), div255(cb * effA), effA);
                    }
                } else if (tv.isPremultipliedBgra) {
                    const uint8_t* srcRow = tv.pixels + static_cast<size_t>(ty) * tv.width * 4;
                    if (whiteMul) {
                        for (int x = 0; x < spanW; ++x, fxFix += duFix, dp += 4) {
                            int tx = (fxFix + 32768) >> 16;
                            tx = (tx < 0) ? 0 : (tx > maxTx ? maxTx : tx);
                            const uint8_t* sp = srcRow + tx * 4;
                            blendPremul8(dp, sp[2], sp[1], sp[0], sp[3]);
                        }
                    } else {
                        for (int x = 0; x < spanW; ++x, fxFix += duFix, dp += 4) {
                            int tx = (fxFix + 32768) >> 16;
                            tx = (tx < 0) ? 0 : (tx > maxTx ? maxTx : tx);
                            const uint8_t* sp = srcRow + tx * 4;
                            uint32_t ta = sp[3];
                            if (ta == 0u) continue;
                            blendPremul8(dp,
                                         div255(div255(static_cast<uint32_t>(sp[2]) * cr) * ca),
                                         div255(div255(static_cast<uint32_t>(sp[1]) * cg) * ca),
                                         div255(div255(static_cast<uint32_t>(sp[0]) * cb) * ca),
                                         div255(ta * ca));
                        }
                    }
                } else {
                    const uint8_t* srcRow = tv.pixels + static_cast<size_t>(ty) * tv.width * 4;
                    for (int x = 0; x < spanW; ++x, fxFix += duFix, dp += 4) {
                        int tx = (fxFix + 32768) >> 16;
                        tx = (tx < 0) ? 0 : (tx > maxTx ? maxTx : tx);
                        const uint8_t* sp = srcRow + tx * 4;
                        uint32_t ta = sp[3];
                        if (ta == 0u) continue;
                        uint32_t effA = div255(ta * ca);
                        blendPremul8(dp,
                                     div255(div255(static_cast<uint32_t>(sp[0]) * cr) * effA),
                                     div255(div255(static_cast<uint32_t>(sp[1]) * cg) * effA),
                                     div255(div255(static_cast<uint32_t>(sp[2]) * cb) * effA),
                                     effA);
                    }
                }
            }
            return;
        }

        // Scaled bilinear fixed-point quad path
        for (int y = y0; y <= y1; ++y, fyFix += dvFix) {
            int32_t fyc = fyFix < 0 ? 0 : (fyFix > (maxTy << 16) ? (maxTy << 16) : fyFix);
            int ty0 = fyc >> 16;
            int ty1 = ty0 < maxTy ? (ty0 + 1) : maxTy;
            uint32_t wy1 = static_cast<uint32_t>((fyc >> 8) & 0xFF);
            uint32_t wy0 = 256u - wy1;
            uint8_t* dp = base + (static_cast<size_t>(y) * tw + x0) * 4;
            int32_t fxFix = fxFix0;

            for (int x = 0; x < spanW; ++x, fxFix += duFix, dp += 4) {
                int32_t fxc = fxFix < 0 ? 0 : (fxFix > (maxTx << 16) ? (maxTx << 16) : fxFix);
                int tx0 = fxc >> 16;
                int tx1 = tx0 < maxTx ? (tx0 + 1) : maxTx;
                uint32_t wx1 = static_cast<uint32_t>((fxc >> 8) & 0xFF);
                uint32_t wx0 = 256u - wx1;
                uint32_t w00 = wx0 * wy0;
                uint32_t w10 = wx1 * wy0;
                uint32_t w01 = wx0 * wy1;
                uint32_t w11 = wx1 * wy1;

                if (tv.isAlpha8) {
                    const uint8_t* r0 = tv.pixels + static_cast<size_t>(ty0) * tv.width;
                    const uint8_t* r1 = tv.pixels + static_cast<size_t>(ty1) * tv.width;
                    uint32_t ta = (r0[tx0] * w00 + r0[tx1] * w10 + r1[tx0] * w01 + r1[tx1] * w11) >> 16;
                    if (ta == 0u) continue;
                    uint32_t effA = div255(ta * ca);
                    blendPremul8(dp, div255(cr * effA), div255(cg * effA), div255(cb * effA), effA);
                } else {
                    const uint8_t* p00 = tv.pixels + (static_cast<size_t>(ty0) * tv.width + tx0) * 4;
                    const uint8_t* p10 = tv.pixels + (static_cast<size_t>(ty0) * tv.width + tx1) * 4;
                    const uint8_t* p01 = tv.pixels + (static_cast<size_t>(ty1) * tv.width + tx0) * 4;
                    const uint8_t* p11 = tv.pixels + (static_cast<size_t>(ty1) * tv.width + tx1) * 4;
                    uint32_t ta = (p00[3] * w00 + p10[3] * w10 + p01[3] * w01 + p11[3] * w11) >> 16;
                    if (ta == 0u) continue;
                    uint32_t t0 = (p00[0] * w00 + p10[0] * w10 + p01[0] * w01 + p11[0] * w11) >> 16;
                    uint32_t t1 = (p00[1] * w00 + p10[1] * w10 + p01[1] * w01 + p11[1] * w11) >> 16;
                    uint32_t t2 = (p00[2] * w00 + p10[2] * w10 + p01[2] * w01 + p11[2] * w11) >> 16;
                    if (tv.isPremultipliedBgra) {
                        if (whiteMul) {
                            blendPremul8(dp, t2, t1, t0, ta);
                        } else {
                            blendPremul8(dp,
                                         div255(div255(t2 * cr) * ca),
                                         div255(div255(t1 * cg) * ca),
                                         div255(div255(t0 * cb) * ca),
                                         div255(ta * ca));
                        }
                    } else {
                        uint32_t effA = div255(ta * ca);
                        blendPremul8(dp,
                                     div255(div255(t0 * cr) * effA),
                                     div255(div255(t1 * cg) * effA),
                                     div255(div255(t2 * cb) * effA),
                                     effA);
                    }
                }
            }
        }
    };

    ImVec2 clipOff = drawData->DisplayPos;
    for (int n = 0; n < drawData->CmdLists.Size; ++n) {
        const ImDrawList* list = drawData->CmdLists[n];
        const ImDrawVert* vtx = list->VtxBuffer.Data;
        const ImDrawIdx* idx = list->IdxBuffer.Data;

        for (int ci = 0; ci < list->CmdBuffer.Size; ++ci) {
            const ImDrawCmd& cmd = list->CmdBuffer[ci];
            if (cmd.UserCallback) {
                cmd.UserCallback(list, &cmd);
                continue;
            }
            ImVec4 clip(
                cmd.ClipRect.x - clipOff.x,
                cmd.ClipRect.y - clipOff.y,
                cmd.ClipRect.z - clipOff.x,
                cmd.ClipRect.w - clipOff.y);
            if (clip.z <= clip.x || clip.w <= clip.y) continue;

            ImTextureID texId = cmd.GetTexID();
            auto it = textures_.find(texId);
            const TexView* tv = (it != textures_.end()) ? &it->second : nullptr;

            unsigned int ei = 0;
            while (ei + 2 < cmd.ElemCount) {
                if (ei + 5 < cmd.ElemCount) {
                    const ImDrawVert qv[6] = {
                        vtx[cmd.VtxOffset + idx[cmd.IdxOffset + ei + 0]],
                        vtx[cmd.VtxOffset + idx[cmd.IdxOffset + ei + 1]],
                        vtx[cmd.VtxOffset + idx[cmd.IdxOffset + ei + 2]],
                        vtx[cmd.VtxOffset + idx[cmd.IdxOffset + ei + 3]],
                        vtx[cmd.VtxOffset + idx[cmd.IdxOffset + ei + 4]],
                        vtx[cmd.VtxOffset + idx[cmd.IdxOffset + ei + 5]],
                    };
                    AlignedQuad q{};
                    if (tryExtractAlignedQuad(qv, q)) {
                        if (q.uniformUv && (!tv || !tv->isPremultipliedBgra)) {
                            drawSolidRect(target, q, clip);
                            ei += 6;
                            continue;
                        }
                        if (tv && !q.uniformUv) {
                            drawTexturedQuad(q, clip, *tv);
                            ei += 6;
                            continue;
                        }
                    }
                }
                const ImDrawVert& a = vtx[cmd.VtxOffset + idx[cmd.IdxOffset + ei + 0]];
                const ImDrawVert& b = vtx[cmd.VtxOffset + idx[cmd.IdxOffset + ei + 1]];
                const ImDrawVert& c = vtx[cmd.VtxOffset + idx[cmd.IdxOffset + ei + 2]];
                bool whiteUv = (a.uv.x == b.uv.x && b.uv.x == c.uv.x && a.uv.y == b.uv.y && b.uv.y == c.uv.y);
                drawTriangle(target, a, b, c, clip, tv, whiteUv && (!tv || !tv->isPremultipliedBgra));
                ei += 3;
            }
        }
    }
}

} // namespace ac::ui
