#include "imgui_sw_renderer.h"

#include "core/math_utils.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace ac::ui {

namespace {

inline void unpackImCol32(ImU32 c, float& r, float& g, float& b, float& a) {
    r = (c & 0xFFu) * (1.0f / 255.0f);
    g = ((c >> 8) & 0xFFu) * (1.0f / 255.0f);
    b = ((c >> 16) & 0xFFu) * (1.0f / 255.0f);
    a = ((c >> 24) & 0xFFu) * (1.0f / 255.0f);
}

inline void blendPremul(uint8_t* dp, float sr, float sg, float sb, float sa) {
    if (sa <= 0.001f) return;
    sa = std::min(1.0f, sa);
    float invA = 1.0f - sa;
    float db = dp[0] * (1.0f / 255.0f);
    float dg = dp[1] * (1.0f / 255.0f);
    float dr = dp[2] * (1.0f / 255.0f);
    float da = dp[3] * (1.0f / 255.0f);
    dp[0] = static_cast<uint8_t>(clampf(sb + db * invA, 0.0f, 1.0f) * 255.0f + 0.5f);
    dp[1] = static_cast<uint8_t>(clampf(sg + dg * invA, 0.0f, 1.0f) * 255.0f + 0.5f);
    dp[2] = static_cast<uint8_t>(clampf(sr + dr * invA, 0.0f, 1.0f) * 255.0f + 0.5f);
    dp[3] = static_cast<uint8_t>(clampf(sa + da * invA, 0.0f, 1.0f) * 255.0f + 0.5f);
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
        if (tex->Status == ImTextureStatus_OK || tex->Status == ImTextureStatus_Destroyed) continue;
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
    float fx = clampf(u, 0.0f, 1.0f) * (tex.width - 1);
    float fy = clampf(v, 0.0f, 1.0f) * (tex.height - 1);
    int x0 = std::clamp(static_cast<int>(fx), 0, tex.width - 1);
    int y0 = std::clamp(static_cast<int>(fy), 0, tex.height - 1);
    int x1 = std::min(x0 + 1, tex.width - 1);
    int y1 = std::min(y0 + 1, tex.height - 1);
    float tx = fx - x0;
    float ty = fy - y0;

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
            // ImTextureFormat_RGBA32: straight RGBA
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

    float invArea = 1.0f / area;
    float r0, g0, b0, a0, r1, g1, b1, a1, r2, g2, b2, a2;
    unpackImCol32(v0.col, r0, g0, b0, a0);
    unpackImCol32(v1.col, r1, g1, b1, a1);
    unpackImCol32(v2.col, r2, g2, b2, a2);

    const bool solidFlat = isWhiteTex && (v0.col == v1.col && v1.col == v2.col);
    uint8_t* base = target.data();
    const int tw = target.width();

    for (int y = y0; y <= y1; ++y) {
        float py = static_cast<float>(y) + 0.5f;
        uint8_t* row = base + static_cast<size_t>(y) * tw * 4;
        for (int x = x0; x <= x1; ++x) {
            float px = static_cast<float>(x) + 0.5f;
            float w0 = ((v1.pos.x - px) * (v2.pos.y - py) - (v1.pos.y - py) * (v2.pos.x - px)) * invArea;
            float w1 = ((v2.pos.x - px) * (v0.pos.y - py) - (v2.pos.y - py) * (v0.pos.x - px)) * invArea;
            float w2 = 1.0f - w0 - w1;
            if (w0 < -1e-4f || w1 < -1e-4f || w2 < -1e-4f) continue;

            if (solidFlat) {
                blendPremul(row + x * 4, r0 * a0, g0 * a0, b0 * a0, a0);
                continue;
            }

            float cr = r0 * w0 + r1 * w1 + r2 * w2;
            float cg = g0 * w0 + g1 * w1 + g2 * w2;
            float cb = b0 * w0 + b1 * w1 + b2 * w2;
            float ca = a0 * w0 + a1 * w1 + a2 * w2;

            if (tex && !isWhiteTex) {
                float u = v0.uv.x * w0 + v1.uv.x * w1 + v2.uv.x * w2;
                float v = v0.uv.y * w0 + v1.uv.y * w1 + v2.uv.y * w2;
                float tr, tg, tb, ta;
                sampleTex(*tex, u, v, tr, tg, tb, ta);
                if (tex->isPremultipliedBgra) {
                    // External Canvas2D preview is already premultiplied BGRA.
                    blendPremul(row + x * 4, tr * cr * ca, tg * cg * ca, tb * cb * ca, ta * ca);
                } else {
                    float a = ta * ca;
                    blendPremul(row + x * 4, tr * cr * a, tg * cg * a, tb * cb * a, a);
                }
            } else {
                blendPremul(row + x * 4, cr * ca, cg * ca, cb * ca, ca);
            }
        }
    }
}

void ImguiSwRenderer::render(ImDrawData* drawData, Canvas2D& target, uint32_t clearColorBgra) {
    if (!drawData || target.width() <= 0 || target.height() <= 0) return;
    syncTextures(drawData);

    // Clear with solid BGRA background color
    uint8_t* px = target.data();
    size_t count = static_cast<size_t>(target.width()) * target.height();
    uint8_t cb = static_cast<uint8_t>(clearColorBgra & 0xFF);
    uint8_t cg = static_cast<uint8_t>((clearColorBgra >> 8) & 0xFF);
    uint8_t cr = static_cast<uint8_t>((clearColorBgra >> 16) & 0xFF);
    uint8_t ca = static_cast<uint8_t>((clearColorBgra >> 24) & 0xFF);
    for (size_t i = 0; i < count; ++i) {
        px[i * 4 + 0] = cb;
        px[i * 4 + 1] = cg;
        px[i * 4 + 2] = cr;
        px[i * 4 + 3] = ca;
    }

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

            // Fast detection for solid non-textured geometry (UV points at atlas white pixel).
            for (unsigned int ei = 0; ei + 2 < cmd.ElemCount; ei += 3) {
                const ImDrawVert& a = vtx[cmd.VtxOffset + idx[cmd.IdxOffset + ei + 0]];
                const ImDrawVert& b = vtx[cmd.VtxOffset + idx[cmd.IdxOffset + ei + 1]];
                const ImDrawVert& c = vtx[cmd.VtxOffset + idx[cmd.IdxOffset + ei + 2]];
                bool whiteUv = (a.uv.x == b.uv.x && b.uv.x == c.uv.x && a.uv.y == b.uv.y && b.uv.y == c.uv.y);
                drawTriangle(target, a, b, c, clip, tv, whiteUv && (!tv || !tv->isPremultipliedBgra));
            }
        }
    }
}

} // namespace ac::ui
