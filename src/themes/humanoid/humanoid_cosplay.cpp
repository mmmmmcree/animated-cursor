#include "humanoid_cosplay_internal.h"

#include "core/math_utils.h"
#include "platform/platform.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <initializer_list>
#include <queue>

namespace ac {

namespace cosplay_internal {

void copyPixel(uint8_t* dst, const uint8_t* src) {
    std::memcpy(dst, src, 4);
}

void compositeOver(uint8_t* dst, const uint8_t* src) {
    const uint32_t sa = src[3];
    if (sa == 0u) return;
    if (sa == 255u) {
        copyPixel(dst, src);
        return;
    }
    const uint32_t invA = 255u - sa;
    auto blend = [&](int c) -> uint8_t {
        uint32_t v = static_cast<uint32_t>(src[c]) + ((static_cast<uint32_t>(dst[c]) * invA + 127u) / 255u);
        return static_cast<uint8_t>(v > 255u ? 255u : v);
    };
    dst[0] = blend(0);
    dst[1] = blend(1);
    dst[2] = blend(2);
    dst[3] = blend(3);
}

WardrobeRule ruleForCharacter(std::string_view id) {
    if (id == "deepseek") return {HeadwearKind::IronBasin,   OutfitMaskKind::ColorHairBfs,  true,  true,  false, 0.0f,  0.0f};
    if (id == "claude")   return {HeadwearKind::SideDaisy,   OutfitMaskKind::ColorHairBfs,  false, true,  true,  0.50f, -0.36f};
    if (id == "gemini")   return {HeadwearKind::CatEarsStar, OutfitMaskKind::ColorHairBfs,  true,  false, false, 0.0f,  0.0f};
    if (id == "codex")    return {HeadwearKind::DragonHorns, OutfitMaskKind::CodexEnvelope, true,  true,  false, 0.0f,  0.0f};
    return                       {HeadwearKind::HornCones,   OutfitMaskKind::ColorHairBfs,  false, false, false, 0.0f,  0.0f};
}

} // namespace cosplay_internal

namespace {

using namespace cosplay_internal;

struct Rgb {
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;
    float a = 0.0f;
    float maxC() const { return std::max({r, g, b}); }
    float minC() const { return std::min({r, g, b}); }
    float sat() const {
        float mx = maxC();
        return (mx > 1e-4f) ? (mx - minC()) / mx : 0.0f;
    }
    float luma() const { return 0.299f * r + 0.587f * g + 0.114f * b; }
};

inline Rgb unpackUnpremul(const uint8_t* p) {
    float a = static_cast<float>(p[3]) * (1.0f / 255.0f);
    if (a <= 1e-4f) return {};
    float invA = 1.0f / a;
    return {
        clampf(static_cast<float>(p[2]) * (1.0f / 255.0f) * invA, 0.0f, 1.0f),
        clampf(static_cast<float>(p[1]) * (1.0f / 255.0f) * invA, 0.0f, 1.0f),
        clampf(static_cast<float>(p[0]) * (1.0f / 255.0f) * invA, 0.0f, 1.0f),
        a
    };
}

inline void writePremulOpaque(uint8_t* dst, float r, float g, float b) {
    dst[0] = static_cast<uint8_t>(clampf(b, 0.0f, 1.0f) * 255.0f + 0.5f);
    dst[1] = static_cast<uint8_t>(clampf(g, 0.0f, 1.0f) * 255.0f + 0.5f);
    dst[2] = static_cast<uint8_t>(clampf(r, 0.0f, 1.0f) * 255.0f + 0.5f);
    dst[3] = 255u;
}

inline bool isSkinPixel(const Rgb& c) {
    if (c.a < 0.25f) return false;
    return c.r >= 0.72f && c.g >= 0.56f && c.b >= 0.44f &&
           c.r >= c.g + 0.01f && c.g >= c.b - 0.01f &&
           (c.r - c.b) >= 0.03f && (c.r - c.b) <= 0.34f &&
           c.sat() <= 0.42f;
}

bool isHairColorFor(std::string_view id, const Rgb& c) {
    if (c.a < 0.2f) return false;
    const float l = c.luma();
    if (id == "deepseek") {
        // Medium/cyan blue hair (strictly brighter than dark navy maid dress which has luma < 0.23).
        return c.b > c.r + 0.09f && c.g > c.r + 0.02f && l > 0.26f && l < 0.88f && c.sat() > 0.18f;
    }
    if (id == "claude") {
        // Rich caramel/amber orange hair (strictly more saturated than cream dress & skin).
        return c.r > c.g + 0.14f && c.g > c.b + 0.07f && c.r > 0.45f && c.sat() > 0.42f;
    }
    if (id == "gemini") {
        // Pastel blue-violet-lavender-pink hair (strictly brighter than dark indigo idol dress).
        const bool purpleBlue = (c.b > c.g + 0.05f && l > 0.36f && c.sat() > 0.14f);
        const bool pinkTip = (c.r > 0.65f && c.b > 0.56f && c.g < c.r - 0.08f && l > 0.42f);
        return purpleBlue || pinkTip;
    }
    if (id == "codex") {
        return l > 0.68f && c.sat() < 0.22f;
    }
    if (id == "anya") {
        // Pastel sakura pink hair bob (distinguishes from dark charcoal Eden uniform).
        return c.r > c.g + 0.10f && c.r > c.b + 0.02f && l > 0.36f && c.sat() > 0.14f;
    }
    return false;
}

bool isDarkOutlineColor(const Rgb& c) {
    return c.a >= 0.25f && c.luma() < 0.34f && c.sat() < 0.45f;
}

bool isTightHaloPixel(const Rgb& c) {
    if (c.a < 0.1f) return true;
    return c.luma() >= 0.92f && c.sat() <= 0.07f;
}

bool isOuterStrokePixel(const Rgb& c) {
    if (c.a < 0.1f) return true;
    return c.luma() >= 0.68f && c.sat() <= 0.12f;
}

// Per-character anatomical inner torso/skirt envelope (in multiples of faceW from neckX).
// Pixels strictly inside coreHalf(t) are ALWAYS protected as outfit so color BFS can never punch
// holes in dresses (e.g. Claude's skirt daisies, DeepSeek's navy bodice, Gemini's indigo idol dress).
float outfitCoreHalfWidth(std::string_view id, float t, float faceW) {
    t = clampf(t, 0.0f, 1.0f);
    if (id == "deepseek") {
        // Compact navy maid dress + sleeves + flared apron hem + boots
        if (t < 0.18f) return lerpf(0.32f, 0.42f, t / 0.18f) * faceW;
        if (t < 0.56f) return lerpf(0.42f, 0.52f, (t - 0.18f) / 0.38f) * faceW;
        if (t < 0.80f) return lerpf(0.52f, 0.62f, (t - 0.56f) / 0.24f) * faceW;
        return 0.42f * faceW;
    }
    if (id == "claude") {
        // Victorian cream dress: shoulders -> puffy sleeves -> wide bell skirt -> laced boots
        if (t < 0.18f) return lerpf(0.32f, 0.44f, t / 0.18f) * faceW;
        if (t < 0.52f) return lerpf(0.44f, 0.56f, (t - 0.18f) / 0.34f) * faceW;
        if (t < 0.80f) return lerpf(0.56f, 0.66f, (t - 0.52f) / 0.28f) * faceW;
        return 0.42f * faceW;
    }
    if (id == "gemini") {
        // Star-idol dress with flared sleeves & trailing skirt ribbons + boots
        if (t < 0.18f) return lerpf(0.32f, 0.46f, t / 0.18f) * faceW;
        if (t < 0.56f) return lerpf(0.46f, 0.58f, (t - 0.18f) / 0.38f) * faceW;
        if (t < 0.82f) return lerpf(0.58f, 0.56f, (t - 0.56f) / 0.26f) * faceW;
        return 0.42f * faceW;
    }
    if (id == "anya") {
        // Eden Academy uniform with flared sleeves
        if (t < 0.20f) return lerpf(0.34f, 0.46f, t / 0.20f) * faceW;
        if (t < 0.72f) return lerpf(0.46f, 0.64f, (t - 0.20f) / 0.52f) * faceW;
        return 0.46f * faceW;
    }
    // Codex default
    if (t < 0.18f) return lerpf(0.36f, 0.52f, t / 0.18f) * faceW;
    if (t < 0.56f) return lerpf(0.52f, 0.70f, (t - 0.18f) / 0.38f) * faceW;
    if (t < 0.84f) return lerpf(0.70f, 0.82f, (t - 0.56f) / 0.28f) * faceW;
    return 0.46f * faceW;
}

std::vector<uint8_t> computeExteriorMask(const std::vector<uint8_t>& pbgra, int w, int h,
                                          uint8_t alphaThreshold) {
    const size_t n = static_cast<size_t>(w) * static_cast<size_t>(h);
    std::vector<uint8_t> exterior(n, 0u);
    if (w <= 0 || h <= 0 || pbgra.size() != n * 4u) return exterior;
    std::queue<int> q;
    auto pushIfBg = [&](int x, int y) {
        if (x < 0 || x >= w || y < 0 || y >= h) return;
        const int idx = y * w + x;
        if (exterior[idx] || pbgra[static_cast<size_t>(idx) * 4 + 3] >= alphaThreshold) return;
        exterior[idx] = 1u;
        q.push(idx);
    };
    for (int x = 0; x < w; ++x) {
        pushIfBg(x, 0);
        pushIfBg(x, h - 1);
    }
    for (int y = 0; y < h; ++y) {
        pushIfBg(0, y);
        pushIfBg(w - 1, y);
    }
    while (!q.empty()) {
        const int cur = q.front();
        q.pop();
        const int x = cur % w;
        const int y = cur / w;
        pushIfBg(x - 1, y);
        pushIfBg(x + 1, y);
        pushIfBg(x, y - 1);
        pushIfBg(x, y + 1);
    }
    return exterior;
}

bool hasStickerHaloPerimeter(const RgbaImage& raw) {
    if (!raw.valid()) return false;
    const int w = raw.width;
    const int h = raw.height;
    const size_t n = static_cast<size_t>(w) * static_cast<size_t>(h);
    const std::vector<uint8_t> exterior = computeExteriorMask(raw.pbgra, w, h, 24u);

    std::vector<uint8_t> layer(n, 0u);
    auto isHaloLike = [&](int idx) -> bool {
        const Rgb c = unpackUnpremul(raw.pbgra.data() + static_cast<size_t>(idx) * 4);
        return c.luma() >= 0.72f && c.sat() <= 0.14f;
    };

    int total = 0;
    int haloCount = 0;
    constexpr int dxs[4] = {-1, 1, 0, 0};
    constexpr int dys[4] = {0, 0, -1, 1};
    // Outermost 1px opaque perimeter touching exterior transparency or canvas border.
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const int idx = y * w + x;
            if (raw.pbgra[static_cast<size_t>(idx) * 4 + 3] < 24u) continue;
            bool touchesExt = (x == 0 || x == w - 1 || y == 0 || y == h - 1);
            for (int k = 0; k < 4 && !touchesExt; ++k) {
                if (exterior[(y + dys[k]) * w + (x + dxs[k])]) touchesExt = true;
            }
            if (!touchesExt) continue;
            layer[idx] = 1u;
            ++total;
            if (isHaloLike(idx)) ++haloCount;
        }
    }
    // Second opaque perimeter pixel inward.
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const int idx = y * w + x;
            if (layer[idx] || raw.pbgra[static_cast<size_t>(idx) * 4 + 3] < 24u) continue;
            bool touchesL1 = false;
            for (int k = 0; k < 4 && !touchesL1; ++k) {
                const int nx = x + dxs[k];
                const int ny = y + dys[k];
                if (nx >= 0 && nx < w && ny >= 0 && ny < h && layer[ny * w + nx] == 1u) {
                    touchesL1 = true;
                }
            }
            if (!touchesL1) continue;
            layer[idx] = 2u;
            ++total;
            if (isHaloLike(idx)) ++haloCount;
        }
    }
    return total >= 20 && (static_cast<double>(haloCount) / static_cast<double>(total)) > 0.65;
}

void filterExteriorComponents(std::vector<uint8_t>& mask,
                              const std::vector<uint8_t>& exterior,
                              int w, int h, size_t minArea, int extRadius = 1) {
    const size_t n = static_cast<size_t>(w) * static_cast<size_t>(h);
    std::vector<uint8_t> visited(n, 0u);
    std::vector<uint8_t> kept(n, 0u);
    std::vector<int> comp;
    std::queue<int> q;
    for (int i = 0; i < w * h; ++i) {
        if (!mask[i] || visited[i]) continue;
        comp.clear();
        visited[i] = 1u;
        q.push(i);
        bool touchesExt = false;
        while (!q.empty()) {
            const int cur = q.front();
            q.pop();
            comp.push_back(cur);
            const int x = cur % w;
            const int y = cur / w;
            if (!touchesExt) {
                if (x < extRadius || x >= w - extRadius || y < extRadius || y >= h - extRadius) {
                    touchesExt = true;
                } else {
                    for (int dy = -extRadius; dy <= extRadius && !touchesExt; ++dy) {
                        for (int dx = -extRadius; dx <= extRadius; ++dx) {
                            if (exterior[(y + dy) * w + (x + dx)]) {
                                touchesExt = true;
                                break;
                            }
                        }
                    }
                }
            }
            constexpr int dxs[4] = {-1, 1, 0, 0};
            constexpr int dys[4] = {0, 0, -1, 1};
            for (int k = 0; k < 4; ++k) {
                const int nx = x + dxs[k];
                const int ny = y + dys[k];
                if (nx < 0 || nx >= w || ny < 0 || ny >= h) continue;
                const int ni = ny * w + nx;
                if (mask[ni] && !visited[ni]) {
                    visited[ni] = 1u;
                    q.push(ni);
                }
            }
        }
        if (touchesExt && comp.size() >= minArea) {
            for (int idx : comp) kept[idx] = 1u;
        }
    }
    mask.swap(kept);
}

Rgb fallbackHairColor(std::string_view id) {
    if (id == "deepseek") return {0.35f, 0.62f, 0.88f, 1.0f};
    if (id == "claude")   return {0.82f, 0.45f, 0.20f, 1.0f};
    if (id == "gemini")   return {0.66f, 0.62f, 0.88f, 1.0f};
    if (id == "codex")    return {0.90f, 0.90f, 0.94f, 1.0f};
    return                       {0.92f, 0.64f, 0.74f, 1.0f};
}

float chinCurveAt(const SpriteAnatomy& an, float x);

void applyDeepSeekCrownFallback(RgbaImage& headFace,
                                const SpriteAnatomy& an,
                                const RgbaImage& crownFallback,
                                bool isPixel) {
    if (!headFace.valid() || !crownFallback.valid()) return;
    const RgbaImage fbClean = (!isPixel && hasStickerHaloPerimeter(crownFallback))
        ? stripStickerHalo(crownFallback) : crownFallback;
    if (!fbClean.valid()) return;
    const SpriteAnatomy fbAn = analyzeSpriteAnatomy(fbClean, "deepseek");
    const int fw = fbClean.width;
    const int fh = fbClean.height;
    const int maxCrownY = std::min(fh - 1, static_cast<int>(std::floor(fbAn.faceTopY + fbAn.faceW * 0.08f)));
    if (maxCrownY < 0) return;

    // Copy ALL opaque pixels in the upper crown so blue hair, pale highlights, ahoge, and the
    // solid white maid headband are all preserved (stripping white created a hollow crescent).
    RgbaImage crownOnly;
    crownOnly.allocate(fw, fh);
    for (int y = 0; y <= maxCrownY; ++y) {
        for (int x = 0; x < fw; ++x) {
            const int idx = y * fw + x;
            const uint8_t* sp = fbClean.pbgra.data() + static_cast<size_t>(idx) * 4;
            if (sp[3] < 24u) continue;
            copyPixel(crownOnly.pbgra.data() + static_cast<size_t>(idx) * 4, sp);
        }
    }

    RgbaImage combined;
    combined.allocate(headFace.width, headFace.height);
    const float sc = clampf(an.faceW / std::max(16.0f, fbAn.faceW), 0.70f, 1.40f);
    blitTransformed(combined, crownOnly, fbAn.faceCenterX, fbAn.faceTopY,
                    an.faceCenterX, an.faceTopY, sc, sc, isPixel);
    const size_t n = static_cast<size_t>(headFace.width) * headFace.height;
    for (size_t i = 0; i < n; ++i) {
        // Discard the old rim, including isolated light pixels outside the hair silhouette.
        const float dy = an.faceTopY - static_cast<float>(i / headFace.width);
        const float dx = std::abs(static_cast<float>(i % headFace.width) - an.faceCenterX);
        const float side = smoothstep(0.47f, 0.62f, dx / an.faceW);
        if (dy <= an.faceW * lerpf(0.40f, 0.13f, side)) {
            compositeOver(combined.pbgra.data() + i * 4, headFace.pbgra.data() + i * 4);
        }
    }
    headFace = std::move(combined);
}

void inpaintRemovedHeadwear(RgbaImage& headFace,
                            const std::vector<uint8_t>& hwMask,
                            const SpriteAnatomy& an,
                            std::string_view characterId) {
    if (!headFace.valid()) return;
    const int w = headFace.width;
    const int h = headFace.height;
    const size_t n = static_cast<size_t>(w) * static_cast<size_t>(h);
    if (hwMask.size() != n) return;

    auto isInpaintHair = [&](const Rgb& c) -> bool {
        if (characterId == "codex") {
            return c.luma() > 0.70f && c.sat() < 0.24f;
        }
        return isHairColorFor(characterId, c);
    };

    std::vector<uint8_t> filled(n, 0u);
    double hairSumR = 0.0, hairSumG = 0.0, hairSumB = 0.0;
    int hairCount = 0;
    for (size_t i = 0; i < n; ++i) {
        if (headFace.pbgra[i * 4 + 3] < 200u) continue;
        filled[i] = 1u;
        const Rgb c = unpackUnpremul(headFace.pbgra.data() + i * 4);
        if (!isSkinPixel(c) && isInpaintHair(c)) {
            hairSumR += c.r;
            hairSumG += c.g;
            hairSumB += c.b;
            ++hairCount;
        }
    }
    const Rgb meanHair = (hairCount > 0)
        ? Rgb{static_cast<float>(hairSumR / hairCount),
              static_cast<float>(hairSumG / hairCount),
              static_cast<float>(hairSumB / hairCount), 1.0f}
        : fallbackHairColor(characterId);

    // Rounded scalp/head silhouette ellipse plus opposite-ray enclosure test so protruding ears/horns/
    // basin tops vanish cleanly while headwear overlapping the head/hair dome is filled seamlessly.
    const float faceW = std::max(16.0f, an.faceW);
    const float cx = an.faceCenterX;
    const float cy = an.faceTopY + faceW * 0.16f;
    const float invRx = 1.0f / std::max(8.0f, faceW * 0.84f);
    const float invRy = 1.0f / std::max(8.0f, faceW * 0.64f);
    const float minScalpY = an.scalpTopY - 1.0f;
    const int maxRay = std::max(4, static_cast<int>(std::ceil(faceW * 0.35f)));

    auto hasOpaqueOnRay = [&](int x, int y, int dx, int dy) -> bool {
        for (int step = 1; step <= maxRay; ++step) {
            const int nx = x + dx * step;
            const int ny = y + dy * step;
            if (nx < 0 || nx >= w || ny < 0 || ny >= h) return false;
            if (filled[ny * w + nx]) return true;
        }
        return false;
    };

    std::vector<int> fillPixels;
    for (int y = 0; y < h; ++y) {
        const float fy = static_cast<float>(y);
        if (fy < minScalpY) continue;
        for (int x = 0; x < w; ++x) {
            const int idx = y * w + x;
            if (!hwMask[idx] || filled[idx]) continue;
            const float fx = static_cast<float>(x);
            if (fy >= chinCurveAt(an, fx)) continue;
            const float ex = (fx - cx) * invRx;
            const float ey = (fy - cy) * invRy;
            const bool insideEllipse = (ex * ex + ey * ey <= 1.0f);
            const bool enclosed = insideEllipse ||
                (hasOpaqueOnRay(x, y, -1, 0) && hasOpaqueOnRay(x, y, 1, 0)) ||
                (hasOpaqueOnRay(x, y, 0, -1) && hasOpaqueOnRay(x, y, 0, 1));
            if (enclosed) {
                fillPixels.push_back(idx);
            }
        }
    }
    if (fillPixels.empty()) return;

    // 1. Symmetric mirror-clone pass for asymmetric side headwear on roughly symmetric poses:
    //    pull intact opaque hair from across faceCenterX before falling back to BFS inpainting.
    const std::vector<uint8_t> origFilled = filled;
    std::vector<int> remainingPixels;
    remainingPixels.reserve(fillPixels.size());
    for (int idx : fillPixels) {
        const int x = idx % w;
        const int y = idx / w;
        const int mx = static_cast<int>(std::lround(2.0f * an.faceCenterX - static_cast<float>(x)));
        if (mx >= 0 && mx < w) {
            const int mIdx = y * w + mx;
            if (origFilled[mIdx]) {
                const uint8_t* mp = headFace.pbgra.data() + static_cast<size_t>(mIdx) * 4;
                const Rgb mc = unpackUnpremul(mp);
                if (!isSkinPixel(mc) && isInpaintHair(mc)) {
                    copyPixel(headFace.pbgra.data() + static_cast<size_t>(idx) * 4, mp);
                    filled[idx] = 1u;
                    continue;
                }
            }
        }
        remainingPixels.push_back(idx);
    }

    // 2. Hair-prioritized onion-peel BFS inpainting from opaque/mirrored headFace inward.
    struct WaveWrite {
        int idx;
        float r, g, b;
    };
    std::vector<int> pending = remainingPixels;
    while (!pending.empty()) {
        std::vector<WaveWrite> writes;
        std::vector<int> nextPending;
        for (int idx : pending) {
            const int x = idx % w;
            const int y = idx / w;
            float sumR = 0.0f, sumG = 0.0f, sumB = 0.0f, sumW = 0.0f;
            for (int dy = -1; dy <= 1; ++dy) {
                const int ny = y + dy;
                if (ny < 0 || ny >= h) continue;
                for (int dx = -1; dx <= 1; ++dx) {
                    if (dx == 0 && dy == 0) continue;
                    const int nx = x + dx;
                    if (nx < 0 || nx >= w) continue;
                    const int ni = ny * w + nx;
                    if (!filled[ni]) continue;
                    const Rgb c = unpackUnpremul(headFace.pbgra.data() + static_cast<size_t>(ni) * 4);
                    float wt = 1.0f;
                    if (isSkinPixel(c) || isDarkOutlineColor(c)) {
                        wt = 0.25f;
                    } else if (isInpaintHair(c)) {
                        wt = 4.0f;
                    }
                    sumR += c.r * wt;
                    sumG += c.g * wt;
                    sumB += c.b * wt;
                    sumW += wt;
                }
            }
            if (sumW > 0.0f) {
                const float invW = 1.0f / sumW;
                writes.push_back({idx, sumR * invW, sumG * invW, sumB * invW});
            } else {
                nextPending.push_back(idx);
            }
        }
        if (writes.empty()) {
            for (int idx : pending) {
                writePremulOpaque(headFace.pbgra.data() + static_cast<size_t>(idx) * 4,
                                  meanHair.r, meanHair.g, meanHair.b);
                filled[idx] = 1u;
            }
            break;
        }
        for (const auto& ww : writes) {
            writePremulOpaque(headFace.pbgra.data() + static_cast<size_t>(ww.idx) * 4, ww.r, ww.g, ww.b);
            filled[ww.idx] = 1u;
        }
        pending.swap(nextPending);
    }

    // 3. Three Jacobi harmonic smoothing passes strictly over BFS-filled pixels (preserving sharp mirrored hair).
    if (!remainingPixels.empty()) {
        std::vector<uint8_t> buf = headFace.pbgra;
        for (int pass = 0; pass < 3; ++pass) {
            for (int idx : remainingPixels) {
                const int x = idx % w;
                const int y = idx / w;
                float sumR = 0.0f, sumG = 0.0f, sumB = 0.0f;
                int cnt = 0;
                constexpr int dxs[4] = {-1, 1, 0, 0};
                constexpr int dys[4] = {0, 0, -1, 1};
                for (int k = 0; k < 4; ++k) {
                    const int nx = x + dxs[k];
                    const int ny = y + dys[k];
                    if (nx < 0 || nx >= w || ny < 0 || ny >= h) continue;
                    const int ni = ny * w + nx;
                    if (!filled[ni]) continue;
                    const Rgb c = unpackUnpremul(headFace.pbgra.data() + static_cast<size_t>(ni) * 4);
                    sumR += c.r;
                    sumG += c.g;
                    sumB += c.b;
                    ++cnt;
                }
                if (cnt > 0) {
                    const float inv = 1.0f / static_cast<float>(cnt);
                    writePremulOpaque(buf.data() + static_cast<size_t>(idx) * 4, sumR * inv, sumG * inv, sumB * inv);
                }
            }
            for (int idx : remainingPixels) {
                copyPixel(headFace.pbgra.data() + static_cast<size_t>(idx) * 4,
                          buf.data() + static_cast<size_t>(idx) * 4);
            }
        }
    }

    // 4. Soft dark ink contour on newly exposed top-scalp edge pixels of fillMask (within 1-2px of sky).
    const std::vector<uint8_t> exterior = computeExteriorMask(headFace.pbgra, w, h, 24u);
    constexpr float kInkR = 0.22f;
    constexpr float kInkG = 0.20f;
    constexpr float kInkB = 0.28f;
    for (int idx : fillPixels) {
        const int x = idx % w;
        const int y = idx / w;
        if (static_cast<float>(y) > an.faceTopY) continue;
        const bool exposed1 = (y == 0) || (exterior[(y - 1) * w + x] != 0u);
        const bool exposed2 = !exposed1 && ((y == 1) || (exterior[(y - 2) * w + x] != 0u));
        if (!exposed1 && !exposed2) continue;
        const float blend = exposed1 ? 0.72f : 0.30f;
        uint8_t* px = headFace.pbgra.data() + static_cast<size_t>(idx) * 4;
        const Rgb c = unpackUnpremul(px);
        writePremulOpaque(px,
                          lerpf(c.r, kInkR, blend),
                          lerpf(c.g, kInkG, blend),
                          lerpf(c.b, kInkB, blend));
    }
}

} // namespace

namespace cosplay_internal {

void sealInteriorHeadHoles(RgbaImage& img, const SpriteAnatomy& bAn, float ox, float oy) {
    if (!img.valid()) return;
    const int w = img.width;
    const int h = img.height;
    const size_t n = static_cast<size_t>(w) * static_cast<size_t>(h);
    const std::vector<uint8_t> exterior = computeExteriorMask(img.pbgra, w, h, 32u);

    const int y0 = std::clamp(static_cast<int>(std::floor(oy + bAn.scalpTopY - 2.0f)), 0, h - 1);
    const int y1 = std::clamp(static_cast<int>(std::ceil(oy + bAn.chinY + bAn.faceW * 0.45f)), 0, h - 1);
    const int x0 = std::clamp(static_cast<int>(std::floor(ox + bAn.faceMinX - bAn.faceW * 0.40f)), 0, w - 1);
    const int x1 = std::clamp(static_cast<int>(std::ceil(ox + bAn.faceMaxX + bAn.faceW * 0.40f)), 0, w - 1);
    if (x0 > x1 || y0 > y1) return;

    std::vector<int> pending;
    std::vector<uint8_t> vis(n, 0u);
    std::vector<int> comp;
    std::queue<int> cq;
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            const int idx = y * w + x;
            if (vis[idx] || exterior[idx] || img.pbgra[static_cast<size_t>(idx) * 4 + 3] >= 32u) continue;
            comp.clear();
            vis[idx] = 1u;
            cq.push(idx);
            while (!cq.empty()) {
                const int c = cq.front();
                cq.pop();
                comp.push_back(c);
                const int cx = c % w;
                const int cy = c / w;
                constexpr int dxs[4] = {-1, 1, 0, 0};
                constexpr int dys[4] = {0, 0, -1, 1};
                for (int k = 0; k < 4; ++k) {
                    const int nx = cx + dxs[k];
                    const int ny = cy + dys[k];
                    if (nx < 0 || nx >= w || ny < 0 || ny >= h) continue;
                    const int ni = ny * w + nx;
                    if (!vis[ni] && !exterior[ni] && img.pbgra[static_cast<size_t>(ni) * 4 + 3] < 32u) {
                        vis[ni] = 1u;
                        cq.push(ni);
                    }
                }
            }
            if (comp.size() <= static_cast<size_t>(std::max(600, (bAn.contentW * bAn.contentH) / 30))) {
                pending.insert(pending.end(), comp.begin(), comp.end());
            }
        }
    }
    if (pending.empty()) return;

    std::vector<uint8_t> solid(n, 0u);
    for (size_t i = 0; i < n; ++i) {
        if (img.pbgra[i * 4 + 3] >= 24u) solid[i] = 1u;
    }

    struct WaveWrite {
        int idx;
        float r, g, b;
    };
    while (!pending.empty()) {
        std::vector<WaveWrite> writes;
        std::vector<int> nextPending;
        for (int idx : pending) {
            const int x = idx % w;
            const int y = idx / w;
            float sumR = 0.0f, sumG = 0.0f, sumB = 0.0f, sumW = 0.0f;
            for (int dy = -1; dy <= 1; ++dy) {
                const int ny = y + dy;
                if (ny < 0 || ny >= h) continue;
                for (int dx = -1; dx <= 1; ++dx) {
                    if (dx == 0 && dy == 0) continue;
                    const int nx = x + dx;
                    if (nx < 0 || nx >= w) continue;
                    const int ni = ny * w + nx;
                    if (!solid[ni]) continue;
                    const Rgb c = unpackUnpremul(img.pbgra.data() + static_cast<size_t>(ni) * 4);
                    const float wt = (c.a > 0.0f) ? c.a : 1.0f;
                    sumR += c.r * wt;
                    sumG += c.g * wt;
                    sumB += c.b * wt;
                    sumW += wt;
                }
            }
            if (sumW > 0.0f) {
                const float invW = 1.0f / sumW;
                writes.push_back({idx, sumR * invW, sumG * invW, sumB * invW});
            } else {
                nextPending.push_back(idx);
            }
        }
        if (writes.empty()) break;
        for (const auto& ww : writes) {
            writePremulOpaque(img.pbgra.data() + static_cast<size_t>(ww.idx) * 4, ww.r, ww.g, ww.b);
            solid[ww.idx] = 1u;
        }
        pending.swap(nextPending);
    }
}

} // namespace cosplay_internal

namespace {

void fillEnclosedHoles(std::vector<uint8_t>& mask, int w, int h) {
    std::vector<uint8_t> exterior(static_cast<size_t>(w) * h, 0u);
    std::queue<int> q;
    auto pushIfBg = [&](int x, int y) {
        if (x < 0 || x >= w || y < 0 || y >= h) return;
        int idx = y * w + x;
        if (exterior[idx] || mask[idx]) return;
        exterior[idx] = 1u;
        q.push(idx);
    };
    for (int x = 0; x < w; ++x) {
        pushIfBg(x, 0);
        pushIfBg(x, h - 1);
    }
    for (int y = 0; y < h; ++y) {
        pushIfBg(0, y);
        pushIfBg(w - 1, y);
    }
    while (!q.empty()) {
        int cur = q.front();
        q.pop();
        int x = cur % w;
        int y = cur / w;
        pushIfBg(x - 1, y);
        pushIfBg(x + 1, y);
        pushIfBg(x, y - 1);
        pushIfBg(x, y + 1);
    }
    for (size_t i = 0; i < mask.size(); ++i) {
        if (!exterior[i]) mask[i] = 1u;
    }
}

void dilateMask(std::vector<uint8_t>& mask, const std::vector<uint8_t>& opaque, int w, int h, int radius) {
    if (radius <= 0) return;
    std::vector<uint8_t> next = mask;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            int idx = y * w + x;
            if (mask[idx] || !opaque[idx]) continue;
            bool adj = false;
            for (int dy = -radius; dy <= radius && !adj; ++dy) {
                int ny = y + dy;
                if (ny < 0 || ny >= h) continue;
                for (int dx = -radius; dx <= radius; ++dx) {
                    int nx = x + dx;
                    if (nx < 0 || nx >= w) continue;
                    if (mask[ny * w + nx]) { adj = true; break; }
                }
            }
            if (adj) next[idx] = 1u;
        }
    }
    mask.swap(next);
}

void keepLargestComponent(std::vector<uint8_t>& mask, int w, int h, int minSize) {
    std::vector<uint8_t> vis(mask.size(), 0u);
    std::vector<int> bestComp;
    std::vector<int> comp;
    std::queue<int> q;
    for (int i = 0; i < w * h; ++i) {
        if (!mask[i] || vis[i]) continue;
        comp.clear();
        vis[i] = 1u;
        q.push(i);
        while (!q.empty()) {
            int cur = q.front();
            q.pop();
            comp.push_back(cur);
            int x = cur % w;
            int y = cur / w;
            constexpr int dxs[4] = {-1, 1, 0, 0};
            constexpr int dys[4] = {0, 0, -1, 1};
            for (int k = 0; k < 4; ++k) {
                int nx = x + dxs[k];
                int ny = y + dys[k];
                if (nx < 0 || nx >= w || ny < 0 || ny >= h) continue;
                int ni = ny * w + nx;
                if (mask[ni] && !vis[ni]) {
                    vis[ni] = 1u;
                    q.push(ni);
                }
            }
        }
        if (comp.size() > bestComp.size()) bestComp.swap(comp);
    }
    mask.assign(mask.size(), 0u);
    if (static_cast<int>(bestComp.size()) >= minSize) {
        for (int idx : bestComp) mask[idx] = 1u;
    }
}

void extractMasked(const RgbaImage& src, const std::vector<uint8_t>& mask, RgbaImage& dst) {
    dst.allocate(src.width, src.height);
    const size_t n = static_cast<size_t>(src.width) * src.height;
    for (size_t i = 0; i < n; ++i) {
        if (mask[i]) {
            copyPixel(dst.pbgra.data() + i * 4, src.pbgra.data() + i * 4);
        }
    }
}

void sampleBilinearPremul(const RgbaImage& img, float fx, float fy, uint8_t out[4]) {
    if (fx < -0.5f || fy < -0.5f || fx > img.width - 0.5f || fy > img.height - 0.5f) {
        out[0] = out[1] = out[2] = out[3] = 0;
        return;
    }
    int x0 = std::clamp(static_cast<int>(std::floor(fx)), 0, img.width - 1);
    int y0 = std::clamp(static_cast<int>(std::floor(fy)), 0, img.height - 1);
    int x1 = std::min(x0 + 1, img.width - 1);
    int y1 = std::min(y0 + 1, img.height - 1);
    float tx = clampf(fx - static_cast<float>(x0), 0.0f, 1.0f);
    float ty = clampf(fy - static_cast<float>(y0), 0.0f, 1.0f);
    const uint8_t* p00 = img.pbgra.data() + (static_cast<size_t>(y0) * img.width + x0) * 4;
    const uint8_t* p10 = img.pbgra.data() + (static_cast<size_t>(y0) * img.width + x1) * 4;
    const uint8_t* p01 = img.pbgra.data() + (static_cast<size_t>(y1) * img.width + x0) * 4;
    const uint8_t* p11 = img.pbgra.data() + (static_cast<size_t>(y1) * img.width + x1) * 4;
    float w00 = (1.0f - tx) * (1.0f - ty);
    float w10 = tx * (1.0f - ty);
    float w01 = (1.0f - tx) * ty;
    float w11 = tx * ty;
    for (int c = 0; c < 4; ++c) {
        float v = p00[c] * w00 + p10[c] * w10 + p01[c] * w01 + p11[c] * w11;
        out[c] = static_cast<uint8_t>(clampf(v, 0.0f, 255.0f) + 0.5f);
    }
}

} // namespace

namespace cosplay_internal {

void blitTransformed(RgbaImage& dst, const RgbaImage& src,
                     float srcAnchorX, float srcAnchorY,
                     float dstAnchorX, float dstAnchorY,
                     float scaleX, float scaleY, bool nearest) {
    if (!dst.valid() || !src.valid() || scaleX <= 1e-3f || scaleY <= 1e-3f) return;
    const float invSx = 1.0f / scaleX;
    const float invSy = 1.0f / scaleY;
    for (int y = 0; y < dst.height; ++y) {
        float sy = srcAnchorY + (static_cast<float>(y) + 0.5f - dstAnchorY) * invSy - 0.5f;
        if (sy < -0.5f || sy > src.height - 0.5f) continue;
        for (int x = 0; x < dst.width; ++x) {
            float sx = srcAnchorX + (static_cast<float>(x) + 0.5f - dstAnchorX) * invSx - 0.5f;
            if (sx < -0.5f || sx > src.width - 0.5f) continue;
            uint8_t sp[4]{};
            if (nearest) {
                int ix = static_cast<int>(std::lround(sx));
                int iy = static_cast<int>(std::lround(sy));
                if (ix < 0 || ix >= src.width || iy < 0 || iy >= src.height) continue;
                std::memcpy(sp, src.pbgra.data() + (static_cast<size_t>(iy) * src.width + ix) * 4, 4);
            } else {
                sampleBilinearPremul(src, sx, sy, sp);
            }
            if (sp[3] > 0) {
                compositeOver(dst.pbgra.data() + (static_cast<size_t>(y) * dst.width + x) * 4, sp);
            }
        }
    }
}

} // namespace cosplay_internal

namespace {

std::vector<uint8_t> buildHeadwearMask(const RgbaImage& clean,
                                       const SpriteAnatomy& an,
                                       std::string_view id) {
    const int w = clean.width;
    const int h = clean.height;
    const size_t n = static_cast<size_t>(w) * h;
    std::vector<uint8_t> mask(n, 0u);
    std::vector<uint8_t> opaque(n, 0u);
    for (size_t i = 0; i < n; ++i) {
        if (clean.pbgra[i * 4 + 3] >= 24) opaque[i] = 1u;
    }

    const WardrobeRule rule = ruleForCharacter(id);
    const float crownTop = static_cast<float>(an.minY);
    const float faceTop = an.faceTopY;
    const float faceCx = an.faceCenterX;
    const float faceW = std::max(16.0f, an.faceW);

    switch (rule.headwear) {
    case HeadwearKind::IronBasin: {
        const float maxY = faceTop - an.contentH * 0.01f;
        const float minX = faceCx - faceW * 1.15f;
        const float maxX = faceCx + faceW * 1.12f;
        for (int y = an.minY; y <= std::min(h - 1, static_cast<int>(std::ceil(maxY))); ++y) {
            for (int x = std::max(0, static_cast<int>(std::floor(minX))); x <= std::min(w - 1, static_cast<int>(std::ceil(maxX))); ++x) {
                int idx = y * w + x;
                if (!opaque[idx]) continue;
                Rgb c = unpackUnpremul(clean.pbgra.data() + idx * 4);
                // Metallic silver basin body + rim (low saturation, neutral grey including bright specular highlights)
                if (c.sat() < 0.24f && c.luma() > 0.22f && c.luma() < 0.98f) {
                    mask[idx] = 1u;
                } else if (isDarkOutlineColor(c) && y <= static_cast<int>(maxY - an.contentH * 0.02f)) {
                    mask[idx] = 1u;
                }
            }
        }
        // Exclude tiny disjoint specks (e.g. hair highlights) before hole fill so whale emblem stays enclosed!
        keepLargestComponent(mask, w, h, std::max(120, static_cast<int>(an.contentW * an.contentH * 0.015f)));
        fillEnclosedHoles(mask, w, h);
        // Include thin dark metallic rim right along the basin perimeter
        dilateMask(mask, opaque, w, h, 1);
        // Remove any blue hair or white maid-headband frills dangling below the basin rim.
        const float fringeCutY = maxY - an.contentH * 0.04f;
        for (int y = static_cast<int>(std::max(0.0f, fringeCutY)); y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                int idx = y * w + x;
                if (!mask[idx]) continue;
                Rgb c = unpackUnpremul(clean.pbgra.data() + idx * 4);
                const bool blueHair = isHairColorFor("deepseek", c);
                const bool rightFrill = (static_cast<float>(x) > faceCx + faceW * 0.26f &&
                                         c.luma() > 0.78f && static_cast<float>(y) > faceTop - faceW * 0.44f);
                if (blueHair || rightFrill) mask[idx] = 0u;
            }
        }
        keepLargestComponent(mask, w, h, std::max(80, static_cast<int>(an.contentW * an.contentH * 0.01f)));
        break;
    }
    case HeadwearKind::SideDaisy: {
        // Upper-right temple: orange daisy + black bow ribbon + dangling ivory/gold tassels.
        const int x0 = std::max(0, static_cast<int>(std::floor(faceCx + faceW * 0.10f)));
        const int x1 = std::min(w - 1, an.maxX);
        const int y0 = std::max(0, an.minY);
        const int y1 = std::min(h - 1, static_cast<int>(std::ceil(an.chinY - an.contentH * 0.005f)));
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) {
                int idx = y * w + x;
                if (!opaque[idx]) continue;
                Rgb c = unpackUnpremul(clean.pbgra.data() + idx * 4);
                const float relX = (static_cast<float>(x) - faceCx) / faceW;
                const float relY = (static_cast<float>(y) - faceTop) / faceW;
                const bool blackRibbon = (c.luma() < 0.30f && c.sat() < 0.38f && relX > 0.32f && relY > -0.45f && relY < 0.50f);
                const bool creamTassel = (c.luma() > 0.70f && c.sat() < 0.36f && relX > 0.40f && relY > -0.10f && relY < 0.60f);
                const float dx = relX - 0.50f;
                const float dy = relY + 0.38f;
                const bool daisyDisk = (dx * dx + dy * dy <= 0.32f * 0.32f);
                if (blackRibbon || creamTassel || daisyDisk) {
                    mask[idx] = 1u;
                }
            }
        }
        fillEnclosedHoles(mask, w, h);
        break;
    }
    case HeadwearKind::CatEarsStar: {
        // Twin cat ears rising from the rounded scalp dome + right-side 4-point star crystal clip.
        const float earCutY = an.scalpTopY + faceW * 0.28f;
        for (int y = an.minY; y <= std::min(h - 1, static_cast<int>(std::ceil(an.chinY))); ++y) {
            for (int x = an.minX; x <= an.maxX; ++x) {
                int idx = y * w + x;
                if (!opaque[idx]) continue;
                const float relX = (static_cast<float>(x) - faceCx) / faceW;
                const float relY = (static_cast<float>(y) - faceTop) / faceW;
                const bool inEarSpan = (std::abs(relX) >= 0.16f && std::abs(relX) <= 0.96f);
                if (inEarSpan && static_cast<float>(y) <= earCutY) {
                    // Above scalp line take full ear; slightly below keep ear silhouette sides (skip center bangs).
                    if (static_cast<float>(y) <= an.scalpTopY + faceW * 0.08f || std::abs(relX) >= 0.34f) {
                        mask[idx] = 1u;
                        continue;
                    }
                }
                const bool rightStar = (relX > 0.42f && relX < 0.95f && relY > -0.52f && relY < 0.26f);
                if (rightStar) {
                    Rgb c = unpackUnpremul(clean.pbgra.data() + idx * 4);
                    // Tight star crystal clip colors (cyan facet, gold trim, pure white core, bright pink glint)
                    // so pastel lavender hair/buns remain strictly intact.
                    const bool cyanFacet = (c.g > c.r + 0.04f && c.b > 0.76f);
                    const bool goldTrim = (c.r > 0.70f && c.g > 0.52f && c.b < 0.48f);
                    const bool whiteCore = (c.luma() > 0.88f && c.sat() < 0.12f);
                    const bool pinkFacet = (c.luma() > 0.70f && c.sat() > 0.32f && c.r > c.g + 0.10f);
                    if (cyanFacet || goldTrim || whiteCore || pinkFacet) {
                        mask[idx] = 1u;
                    }
                }
            }
        }
        fillEnclosedHoles(mask, w, h);
        break;
    }
    case HeadwearKind::DragonHorns: {
        // Segmented white curved dragon horns strictly above scalp dome curve + tight right rosette tassel.
        for (int y = an.minY; y <= std::min(h - 1, static_cast<int>(std::ceil(an.chinY))); ++y) {
            for (int x = an.minX; x <= an.maxX; ++x) {
                int idx = y * w + x;
                if (!opaque[idx]) continue;
                const float relX = (static_cast<float>(x) - faceCx) / faceW;
                const float relY = (static_cast<float>(y) - faceTop) / faceW;
                const bool inHornSpan = (std::abs(relX) >= 0.16f && std::abs(relX) <= 0.94f);
                const float domeCurveY = an.scalpTopY + faceW * (0.28f * relX * relX);
                if (inHornSpan && static_cast<float>(y) <= domeCurveY) {
                    mask[idx] = 1u;
                    continue;
                }
                const bool rightKnot = (relX > 0.56f && relX < 0.96f && relY > -0.32f && relY < 0.28f);
                if (rightKnot) {
                    Rgb c = unpackUnpremul(clean.pbgra.data() + idx * 4);
                    if (!isSkinPixel(c)) mask[idx] = 1u;
                }
            }
        }
        fillEnclosedHoles(mask, w, h);
        break;
    }
    case HeadwearKind::HornCones: {
        // Anya: twin dark charcoal/black conical hair clips with gold trim on upper crown corners.
        // Stay above brows/eyes even on shock.png; allow a 4px rim margin when checking exterior contact
        // because soft anti-aliased outlines separate the dark cone fill from pure transparency.
        const float maxY = std::max(faceTop - faceW * 0.08f, crownTop + an.contentH * 0.25f);
        if (maxY >= crownTop) {
            const int y0 = std::max(0, static_cast<int>(crownTop));
            const int y1 = std::min(h - 1, static_cast<int>(std::ceil(maxY)));
            for (int y = y0; y <= y1; ++y) {
                for (int x = an.minX; x <= an.maxX; ++x) {
                    int idx = y * w + x;
                    if (!opaque[idx]) continue;
                    const float relX = (static_cast<float>(x) - faceCx) / faceW;
                    if (std::abs(relX) < 0.24f || std::abs(relX) > 1.05f) continue;
                    Rgb c = unpackUnpremul(clean.pbgra.data() + idx * 4);
                    const bool darkCone = (c.luma() < 0.38f && c.r < 0.50f);
                    const bool goldTrim = (c.r > 0.68f && c.g > 0.52f && c.b < 0.48f);
                    if (darkCone || goldTrim) mask[idx] = 1u;
                }
            }
            const std::vector<uint8_t> exterior = computeExteriorMask(clean.pbgra, w, h, 24u);
            filterExteriorComponents(mask, exterior, w, h, 30u, 4);
            dilateMask(mask, opaque, w, h, 1);
        }
        break;
    }
    }
    return mask;
}

float chinCurveAt(const SpriteAnatomy& an, float x) {
    const float half = std::max(10.0f, an.faceW * 0.56f);
    const float nx = clampf((x - an.faceCenterX) / half, -1.0f, 1.0f);
    // Slightly higher on the sides (under cheeks/ears) and lowest right at center chin!
    return an.chinY + an.contentH * 0.008f - (nx * nx) * an.contentH * 0.035f;
}

bool readFileBytes(const std::filesystem::path& path, std::vector<uint8_t>& outBytes) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs.is_open()) return false;
    std::streamsize sz = ifs.tellg();
    if (sz <= 0 || sz > 16 * 1024 * 1024) return false;
    outBytes.resize(static_cast<size_t>(sz));
    ifs.seekg(0, std::ios::beg);
    return static_cast<bool>(ifs.read(reinterpret_cast<char*>(outBytes.data()), sz));
}

} // namespace

namespace cosplay_internal {

bool loadImageFromPath(const std::filesystem::path& fp, const PngDecodeFn& pngDecoder, RgbaImage& outImg) {
    outImg = {};
    if (!pngDecoder) return false;
    std::error_code ec;
    if (!std::filesystem::exists(fp, ec) || !std::filesystem::is_regular_file(fp, ec)) return false;
    std::vector<uint8_t> bytes;
    if (!readFileBytes(fp, bytes)) return false;
    int w = 0, h = 0;
    std::vector<uint8_t> pbgra;
    if (!pngDecoder(bytes.data(), bytes.size(), w, h, pbgra) || w <= 0 || h <= 0) return false;
    outImg.width = w;
    outImg.height = h;
    outImg.pbgra = std::move(pbgra);
    return true;
}

HumanoidMipSprite buildMipSpriteFromImage(RgbaImage img) {
    HumanoidMipSprite out{};
    if (!img.valid()) return out;
    if (!computeStableHumanoidPivot(img.pbgra.data(), img.width, img.height, out.pivotX, out.pivotY, out.contentH)) {
        return out;
    }
    out.surface.buildFromPbgra(img.width, img.height, img.pbgra.data());
    out.mips.build(img.width, img.height, std::move(img.pbgra));
    out.colorTexId = allocHumanoidSpriteTexId();
    out.surfaceTexId = allocHumanoidSpriteTexId();
    return out;
}

std::vector<const char*> candidateFilenamesForPose(HumanoidPose pose, int runFrameIdx) {
    switch (pose) {
    case HumanoidPose::Idle:     return {"idle.png"};
    case HumanoidPose::Run: {
        static const char* kRunNames[6] = {"run_0.png", "run_1.png", "run_2.png", "run_3.png", "run_4.png", "run_5.png"};
        const int idx = std::clamp(runFrameIdx, 0, static_cast<int>(std::size(kRunNames)) - 1);
        return {kRunNames[idx], "run_0.png", "run.png", "idle.png"};
    }
    case HumanoidPose::Pounce:   return {"pounce.png", "run_0.png", "action.png", "idle.png"};
    case HumanoidPose::Action:   return {"action.png", "idle.png"};
    case HumanoidPose::Sleep:    return {"sleep.png", "idle.png"};
    case HumanoidPose::Smug:     return {"smug.png", "action.png", "idle.png"};
    case HumanoidPose::HoldProp: return {"peanut.png", "hold.png", "action.png", "idle.png"};
    case HumanoidPose::Shock:    return {"shock.png", "action.png", "idle.png"};
    case HumanoidPose::Peek:     return {"peek.png", "action.png", "idle.png"};
    default:                     return {"idle.png"};
    }
}

RgbaImage imageFromMipSprite(const HumanoidMipSprite& spr) {
    RgbaImage img{};
    if (!spr.valid()) return img;
    const auto& lvl = spr.mips.levels[0];
    img.width = lvl.width;
    img.height = lvl.height;
    img.pbgra = lvl.pbgra;
    return img;
}

} // namespace cosplay_internal

bool RgbaImage::hasOpaquePixels(uint8_t threshold) const {
    if (!valid()) return false;
    const size_t n = static_cast<size_t>(width) * height;
    for (size_t i = 0; i < n; ++i) {
        if (pbgra[i * 4 + 3] >= threshold) return true;
    }
    return false;
}

namespace cosplay_internal {

AppendageKind appendageKindForId(std::string_view id) {
    if (id == "deepseek") return AppendageKind::WhaleTail;
    if (id == "codex")    return AppendageKind::DragonWingsTail;
    if (id == "gemini")   return AppendageKind::CatTail;
    return AppendageKind::None;
}

} // namespace cosplay_internal

ComponentAnchor computeNearestAnchor(const std::vector<uint8_t>& mask, int w, int h,
                                     float targetX, float targetY, size_t topK = 12) {
    struct Entry { float d2; float x; float y; };
    std::vector<Entry> pts;
    for (int y = 0; y < h; ++y) {
        const size_t row = static_cast<size_t>(y) * w;
        for (int x = 0; x < w; ++x) {
            if (!mask[row + x]) continue;
            const float px = static_cast<float>(x) + 0.5f;
            const float py = static_cast<float>(y) + 0.5f;
            const float dx = px - targetX;
            const float dy = py - targetY;
            pts.push_back({dx * dx + dy * dy, px, py});
        }
    }
    if (pts.empty()) return {};
    const size_t k = std::min(topK, pts.size());
    std::partial_sort(pts.begin(), pts.begin() + static_cast<std::ptrdiff_t>(k), pts.end(),
                      [](const Entry& a, const Entry& b) { return a.d2 < b.d2; });
    float sx = 0.0f, sy = 0.0f;
    for (size_t i = 0; i < k; ++i) {
        sx += pts[i].x;
        sy += pts[i].y;
    }
    return {sx / static_cast<float>(k), sy / static_cast<float>(k), true};
}

// The eight supplied 256px stickers share navy outlines across the tail,
// sleeves and shoes. Trace the actual overlap in their source coordinates.
// Other resolutions and custom poses still use the colour classifier.
static bool traceWhaleTail(const RgbaImage& clean, const std::vector<uint8_t>& opaque,
                           std::vector<uint8_t>& mask) {
    const int w = clean.width, h = clean.height;
    if (h != 256) return false;
    auto trace = [&](std::initializer_list<Vec2> points) {
        for (int y = 150; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                if (!opaque[y * w + x]) continue;
                Vec2 a = *(points.end() - 1);
                bool inside = false;
                for (Vec2 b : points) {
                    if ((a.y > y) != (b.y > y) && x < a.x + (b.x - a.x) * (y - a.y) / (b.y - a.y))
                        inside = !inside;
                    a = b;
                }
                if (!inside) continue;
                const auto c = unpackUnpremul(clean.pbgra.data() + (y * w + x) * 4);
                if (c.g < c.r + 0.12f) mask[y * w + x] = 1;
            }
        }
        return true;
    };
    switch (w) {
    case 213: // idle
        return trace({{118,213},{129,210},{145,196},{148,201},{155,205},{163,205},{167,201},
                      {160,198},{156,191},{158,170},{177,184},{213,171},{213,232},{119,232}});
    case 228: // holding rice
        return trace({{137,211},{149,205},{156,197},{164,202},{175,204},{185,198},{176,195},
                      {178,179},{188,174},{228,151},{228,230},{139,230}});
    case 193: case 191: // extended stride
        return trace({{0,173},{31,173},{40,157},{49,173},{45,183},{56,186},{68,183},{76,197},
                      {85,206},{69,213},{0,205}});
    case 187: case 199: // passing stride
        return trace({{0,174},{31,174},{40,158},{48,175},{45,186},{56,188},{66,185},{74,199},
                      {83,208},{66,213},{0,205}});
    case 234: // airborne
        return trace({{0,172},{37,177},{54,161},{59,180},{49,192},{60,195},{73,192},{81,209},
                      {92,218},{76,220},{0,205}});
    case 202: // asleep
        return trace({{129,188},{157,193},{183,205},{202,223},{202,256},{128,256},{128,234},
                      {136,219},{144,204}});
    default: return false;
    }
}

void extractAppendageMasks(const RgbaImage& clean, const std::vector<uint8_t>& opaque,
                           const SpriteAnatomy& an, std::string_view id,
                           std::vector<uint8_t>& outfitMask,
                           std::vector<uint8_t>& backHairMask,
                           std::vector<uint8_t>& tailMask,
                           std::vector<uint8_t>& leftWingMask,
                           std::vector<uint8_t>& rightWingMask) {
    const int w = clean.width;
    const int h = clean.height;
    const size_t n = static_cast<size_t>(w) * static_cast<size_t>(h);
    tailMask.assign(n, 0u);
    leftWingMask.assign(n, 0u);
    rightWingMask.assign(n, 0u);
    const float bodyH = std::max(24.0f, an.bodyH);
    const float faceW = std::max(16.0f, an.faceW);

    if (id == "deepseek" && traceWhaleTail(clean, opaque, tailMask)) {
        keepLargestComponent(tailMask, w, h, 80);
        // White border trapped between the fluke and hair is no longer enclosed when hidden.
        std::queue<int> fringe;
        for (int i = 0; i < w * h; ++i) if (tailMask[i]) fringe.push(i);
        while (!fringe.empty()) {
            const int i = fringe.front();
            fringe.pop();
            for (const int j : {i - w, i + w, i - 1, i + 1}) {
                if (j < 0 || j >= w * h || std::abs(j % w - i % w) > 1 || !opaque[j] || tailMask[j]) continue;
                if (!isTightHaloPixel(unpackUnpremul(clean.pbgra.data() + j * 4))) continue;
                tailMask[j] = 1;
                fringe.push(j);
            }
        }
        // Keep isolated slivers of the sticker outline with the fluke.
        std::vector<uint8_t> body = opaque;
        for (size_t i = 0; i < n; ++i) if (tailMask[i]) body[i] = 0;
        keepLargestComponent(body, w, h, 80);
        for (int i = 150 * w; i < w * h; ++i) {
            if (opaque[i] && !body[i]) tailMask[i] = 1;
        }
        // Keep the far shoe and hem attached to the body during hair motion.
        for (int y = static_cast<int>(an.neckY + an.faceW * 0.74f); y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const int i = y * w + x;
                if (backHairMask[i] && !tailMask[i]) {
                    backHairMask[i] = 0;
                    outfitMask[i] = 1;
                }
            }
        }
    } else if (id == "deepseek") {
        // Grow from outer dark-navy whale tail & pale blue belly; select the component extending farthest
        // downward/outward so shoulder hair curls never steal the tail mask.
        std::queue<int> q;
        for (int y = 0; y < h; ++y) {
            const float t = (static_cast<float>(y) - an.neckY) / bodyH;
            if (t < 0.38f) continue;
            const float coreHalf = outfitCoreHalfWidth(id, t, faceW);
            for (int x = 0; x < w; ++x) {
                const int idx = y * w + x;
                if (!opaque[idx]) continue;
                const float dx = std::abs(static_cast<float>(x) - an.neckX);
                if (dx <= coreHalf * 0.96f) continue;
                const Rgb c = unpackUnpremul(clean.pbgra.data() + static_cast<size_t>(idx) * 4);
                const float gr = c.g - c.r;
                const bool darkWhale = (c.b > c.r + 0.02f && c.luma() < 0.44f && c.sat() < 0.88f && gr < 0.14f);
                const bool lowerWhale = (t >= 0.54f && c.b > c.r + 0.02f && c.luma() < 0.78f && c.sat() < 0.78f && gr < 0.16f);
                if (darkWhale || lowerWhale) {
                    tailMask[idx] = 1u;
                    q.push(idx);
                }
            }
        }
        while (!q.empty()) {
            const int cur = q.front();
            q.pop();
            const int x = cur % w;
            const int y = cur / w;
            constexpr int dxs[4] = {-1, 1, 0, 0};
            constexpr int dys[4] = {0, 0, -1, 1};
            for (int k = 0; k < 4; ++k) {
                const int nx = x + dxs[k];
                const int ny = y + dys[k];
                if (nx < 0 || nx >= w || ny < 0 || ny >= h) continue;
                const int ni = ny * w + nx;
                if (tailMask[ni] || !opaque[ni]) continue;
                const float nt = (static_cast<float>(ny) - an.neckY) / bodyH;
                if (nt < 0.28f) continue;
                const float ndx = std::abs(static_cast<float>(nx) - an.neckX);
                if (ndx <= outfitCoreHalfWidth(id, nt, faceW) * 0.90f) continue;
                const Rgb c = unpackUnpremul(clean.pbgra.data() + static_cast<size_t>(ni) * 4);
                const bool brightCyanHair = (c.g > c.r + 0.19f && c.luma() > 0.36f && c.sat() > 0.48f);
                if (brightCyanHair) continue;
                if (isDarkOutlineColor(c) || (c.b > c.r + 0.01f && c.sat() < 0.86f && c.luma() < 0.80f && (c.g - c.r) < 0.16f)) {
                    tailMask[ni] = 1u;
                    q.push(ni);
                }
            }
        }
        // Pick the component with highest (maxY * 3 + maxDx * 2) score so actual protruding whale tail wins!
        std::vector<uint8_t> visT(n, 0u);
        std::vector<int> bestComp, compT;
        float bestScore = -1.0f;
        std::queue<int> qt;
        for (int i = 0; i < w * h; ++i) {
            if (!tailMask[i] || visT[i]) continue;
            compT.clear();
            visT[i] = 1u;
            qt.push(i);
            int maxY = 0;
            float maxDx = 0.0f;
            while (!qt.empty()) {
                int cur = qt.front(); qt.pop();
                compT.push_back(cur);
                int cx = cur % w, cy = cur / w;
                maxY = std::max(maxY, cy);
                maxDx = std::max(maxDx, std::abs(static_cast<float>(cx) - an.neckX));
                constexpr int dxs[4] = {-1, 1, 0, 0};
                constexpr int dys[4] = {0, 0, -1, 1};
                for (int k = 0; k < 4; ++k) {
                    int nx = cx + dxs[k], ny = cy + dys[k];
                    if (nx < 0 || nx >= w || ny < 0 || ny >= h) continue;
                    int ni = ny * w + nx;
                    if (tailMask[ni] && !visT[ni]) { visT[ni] = 1u; qt.push(ni); }
                }
            }
            if (compT.size() >= 80u) {
                const float score = static_cast<float>(maxY) * 3.0f + maxDx * 2.0f + static_cast<float>(compT.size()) * 0.05f;
                if (score > bestScore) {
                    bestScore = score;
                    bestComp.swap(compT);
                }
            }
        }
        tailMask.assign(n, 0u);
        for (int idx : bestComp) tailMask[idx] = 1u;
        dilateMask(tailMask, opaque, w, h, 1);
    } else if (id == "codex") {
        std::queue<int> wlq, wrq;
        for (int y = 0; y < h; ++y) {
            const float t = (static_cast<float>(y) - an.neckY) / bodyH;
            if (t < -0.08f || t > 0.56f) continue;
            for (int x = 0; x < w; ++x) {
                const int idx = y * w + x;
                if (!opaque[idx]) continue;
                const float dx = std::abs(static_cast<float>(x) - an.neckX);
                if (dx <= faceW * 0.46f) continue;
                const Rgb c = unpackUnpremul(clean.pbgra.data() + static_cast<size_t>(idx) * 4);
                const bool wingMembrane = (c.b > c.r + 0.015f && c.b > c.g + 0.012f && c.luma() > 0.36f);
                if (!wingMembrane) continue;
                if (static_cast<float>(x) < an.neckX) {
                    leftWingMask[idx] = 1u;
                    wlq.push(idx);
                } else {
                    rightWingMask[idx] = 1u;
                    wrq.push(idx);
                }
            }
        }
        auto growWing = [&](std::vector<uint8_t>& wm, std::queue<int>& wq, bool isLeft) {
            while (!wq.empty()) {
                const int cur = wq.front();
                wq.pop();
                const int x = cur % w;
                const int y = cur / w;
                constexpr int dxs[4] = {-1, 1, 0, 0};
                constexpr int dys[4] = {0, 0, -1, 1};
                for (int k = 0; k < 4; ++k) {
                    const int nx = x + dxs[k];
                    const int ny = y + dys[k];
                    if (nx < 0 || nx >= w || ny < 0 || ny >= h) continue;
                    if (isLeft && static_cast<float>(nx) >= an.neckX) continue;
                    if (!isLeft && static_cast<float>(nx) < an.neckX) continue;
                    const int ni = ny * w + nx;
                    if (wm[ni] || !opaque[ni]) continue;
                    const float nt = (static_cast<float>(ny) - an.neckY) / bodyH;
                    if (nt < -0.10f || nt > 0.60f) continue;
                    const float ndx = std::abs(static_cast<float>(nx) - an.neckX);
                    if (ndx <= faceW * 0.44f) continue;
                    const Rgb c = unpackUnpremul(clean.pbgra.data() + static_cast<size_t>(ni) * 4);
                    const bool wingRib = (c.luma() < 0.56f && c.b >= c.r - 0.01f);
                    const bool wingTint = (c.b > c.r + 0.015f && c.b > c.g + 0.012f);
                    if (wingRib || wingTint) {
                        wm[ni] = 1u;
                        wq.push(ni);
                    }
                }
            }
            keepLargestComponent(wm, w, h, 60);
            dilateMask(wm, opaque, w, h, 1);
        };
        growWing(leftWingMask, wlq, true);
        growWing(rightWingMask, wrq, false);

        for (int y = 0; y < h; ++y) {
            const float t = (static_cast<float>(y) - an.neckY) / bodyH;
            if (t < 0.26f) continue;
            const float coreHalf = outfitCoreHalfWidth(id, t, faceW);
            for (int x = 0; x < w; ++x) {
                const int idx = y * w + x;
                if (!opaque[idx] || leftWingMask[idx] || rightWingMask[idx] || outfitMask[idx]) continue;
                const float dx = std::abs(static_cast<float>(x) - an.neckX);
                if (dx > coreHalf) tailMask[idx] = 1u;
            }
        }
        // Keep ALL sizable tail/outer components so detached scaly tail tips never float behind when hidden.
        std::vector<uint8_t> visT(n, 0u), keptT(n, 0u);
        std::vector<int> compT;
        std::queue<int> qt;
        for (int i = 0; i < w * h; ++i) {
            if (!tailMask[i] || visT[i]) continue;
            compT.clear();
            visT[i] = 1u;
            qt.push(i);
            double sumY = 0.0;
            while (!qt.empty()) {
                int cur = qt.front(); qt.pop();
                compT.push_back(cur);
                sumY += static_cast<double>(cur / w);
                int cx = cur % w, cy = cur / w;
                constexpr int dxs[4] = {-1, 1, 0, 0};
                constexpr int dys[4] = {0, 0, -1, 1};
                for (int k = 0; k < 4; ++k) {
                    int nx = cx + dxs[k], ny = cy + dys[k];
                    if (nx < 0 || nx >= w || ny < 0 || ny >= h) continue;
                    int ni = ny * w + nx;
                    if (tailMask[ni] && !visT[ni]) { visT[ni] = 1u; qt.push(ni); }
                }
            }
            const float avgT = (static_cast<float>(sumY / std::max<size_t>(1, compT.size())) - an.neckY) / bodyH;
            if (compT.size() >= 60 && avgT >= 0.26f) {
                for (int idx : compT) keptT[idx] = 1u;
            }
        }
        tailMask.swap(keptT);
        dilateMask(tailMask, opaque, w, h, 2);
    } else if (id == "gemini") {
        for (int y = 0; y < h; ++y) {
            const float t = (static_cast<float>(y) - an.neckY) / bodyH;
            if (t < 0.44f || t > 0.96f) continue;
            const float coreHalf = outfitCoreHalfWidth(id, t, faceW);
            for (int x = 0; x < w; ++x) {
                if (static_cast<float>(x) >= an.neckX) continue;
                const int idx = y * w + x;
                if (!opaque[idx]) continue;
                const float dx = std::abs(static_cast<float>(x) - an.neckX);
                if (dx <= coreHalf) continue;
                const Rgb c = unpackUnpremul(clean.pbgra.data() + static_cast<size_t>(idx) * 4);
                const bool catTint = (c.b > c.g + 0.04f || (c.r > 0.62f && c.b > 0.54f)) && c.luma() > 0.34f;
                if (catTint || isDarkOutlineColor(c)) tailMask[idx] = 1u;
            }
        }
        keepLargestComponent(tailMask, w, h, 70);
        bool hasTail = false;
        for (uint8_t v : tailMask) {
            if (v) { hasTail = true; break; }
        }
        if (!hasTail) {
            // Idle front view: cat tail peeks downward between left skirt ribbon and left leg.
            for (int y = 0; y < h; ++y) {
                const float t = (static_cast<float>(y) - an.neckY) / bodyH;
                if (t < 0.60f || t > 0.94f) continue;
                for (int x = 0; x < w; ++x) {
                    const float rx = static_cast<float>(x) - an.neckX;
                    if (rx < -0.72f * faceW || rx > -0.16f * faceW) continue;
                    const int idx = y * w + x;
                    if (!opaque[idx]) continue;
                    const Rgb c = unpackUnpremul(clean.pbgra.data() + static_cast<size_t>(idx) * 4);
                    const bool tailCol = (c.b > c.g + 0.05f || (c.r > 0.62f && c.b > 0.54f)) &&
                                         c.luma() > 0.38f && c.sat() > 0.16f;
                    if (tailCol) tailMask[idx] = 1u;
                }
            }
            keepLargestComponent(tailMask, w, h, 45);
        }
    }

    for (size_t i = 0; i < n; ++i) {
        if (tailMask[i] || leftWingMask[i] || rightWingMask[i]) {
            backHairMask[i] = 0u;
            outfitMask[i] = 0u;
        }
    }
    // Remove tiny floating dust specks (< 48px) and detached far-side Codex tail tips left behind after cutting off tails/wings.
    if (id == "deepseek" || id == "codex") {
        std::vector<uint8_t> visB(n, 0u);
        std::vector<int> compB;
        std::queue<int> qb;
        for (int i = 0; i < w * h; ++i) {
            if (!backHairMask[i] || visB[i]) continue;
            compB.clear();
            visB[i] = 1u;
            qb.push(i);
            float minDx = static_cast<float>(w);
            while (!qb.empty()) {
                int cur = qb.front(); qb.pop();
                compB.push_back(cur);
                int cx = cur % w, cy = cur / w;
                minDx = std::min(minDx, std::abs(static_cast<float>(cx) - an.neckX));
                constexpr int dxs[4] = {-1, 1, 0, 0};
                constexpr int dys[4] = {0, 0, -1, 1};
                for (int k = 0; k < 4; ++k) {
                    int nx = cx + dxs[k], ny = cy + dys[k];
                    if (nx < 0 || nx >= w || ny < 0 || ny >= h) continue;
                    int ni = ny * w + nx;
                    if (backHairMask[ni] && !visB[ni]) { visB[ni] = 1u; qb.push(ni); }
                }
            }
            const bool detachedFarCodex = (id == "codex" && minDx > faceW * 0.95f);
            if (compB.size() < 48u || detachedFarCodex) {
                for (int idx : compB) backHairMask[idx] = 0u;
            }
        }
    }
}

const std::vector<WardrobeItemInfo>& cosplayCatalog() {
    static const std::vector<WardrobeItemInfo> kCatalog = {
        {"deepseek", "DeepSeek · 大肥鱼", "鲸鱼女仆装", "白发带和呆毛", "鲸鱼大尾巴", true, "agents/deepseek"}
    };
    return kCatalog;
}

const WardrobeItemInfo* findWardrobeItem(std::string_view id) {
    for (const auto& item : cosplayCatalog()) {
        if (item.id == id) return &item;
    }
    return nullptr;
}

std::string normalizeCosplayId(std::string_view baseId, std::string_view requestedId, bool allowNone) {
    if (requestedId.empty() || requestedId == baseId) return {};
    if (allowNone && baseId == "deepseek" && requestedId == "basin") return "basin";
    if (allowNone && requestedId == "none") return "none";
    if (findWardrobeItem(requestedId)) return std::string(requestedId);
    return {};
}

std::string normalizeAppendageId(std::string_view baseId, std::string_view requestedId) {
    if (requestedId.empty() || requestedId == baseId) return {};
    if (requestedId == "none") return "none";
    if (const auto* item = findWardrobeItem(requestedId); item && item->hasAppendage) {
        return std::string(requestedId);
    }
    return {};
}

RgbaImage stripStickerHalo(const RgbaImage& src) {
    if (!src.valid()) return src;
    RgbaImage out = src;
    const int w = src.width;
    const int h = src.height;
    const size_t n = static_cast<size_t>(w) * h;

    // Exterior flood-fill removes ONLY background-connected white die-cut border and thin outer light-grey rim,
    // leaving interior white clothes (Codex dress, DeepSeek apron, eyes) 100% untouched!
    std::vector<uint8_t> remove(n, 0u);
    std::queue<int> q;
    auto seed = [&](int x, int y) {
        if (x < 0 || x >= w || y < 0 || y >= h) return;
        int idx = y * w + x;
        if (remove[idx]) return;
        Rgb c = unpackUnpremul(src.pbgra.data() + idx * 4);
        if (c.a < 0.08f) {
            remove[idx] = 1u;
            q.push(idx);
        }
    };
    for (int x = 0; x < w; ++x) { seed(x, 0); seed(x, h - 1); }
    for (int y = 0; y < h; ++y) { seed(0, y); seed(w - 1, y); }

    // Peel exterior transparent + very bright white/grey border pixels (up to 4 px deep).
    std::vector<int> depth(n, -1);
    while (!q.empty()) {
        int cur = q.front();
        q.pop();
        depth[cur] = 0;
        int x = cur % w;
        int y = cur / w;
        constexpr int dxs[4] = {-1, 1, 0, 0};
        constexpr int dys[4] = {0, 0, -1, 1};
        for (int k = 0; k < 4; ++k) {
            int nx = x + dxs[k];
            int ny = y + dys[k];
            if (nx < 0 || nx >= w || ny < 0 || ny >= h) continue;
            int ni = ny * w + nx;
            if (remove[ni]) continue;
            Rgb c = unpackUnpremul(src.pbgra.data() + ni * 4);
            if (c.a < 0.08f) {
                remove[ni] = 1u;
                q.push(ni);
            }
        }
    }

    for (int pass = 1; pass <= 4; ++pass) {
        std::vector<int> next;
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                int idx = y * w + x;
                if (remove[idx]) continue;
                bool touchesOuter = false;
                if (x > 0 && remove[idx - 1]) touchesOuter = true;
                else if (x + 1 < w && remove[idx + 1]) touchesOuter = true;
                else if (y > 0 && remove[idx - w]) touchesOuter = true;
                else if (y + 1 < h && remove[idx + w]) touchesOuter = true;
                if (!touchesOuter) continue;

                Rgb c = unpackUnpremul(src.pbgra.data() + idx * 4);
                // Peel the outer thin light-grey cut stroke (pass 1..2) then tight #F6F6F3 halo (pass 3..4),
                // stopping immediately upon hitting the character's darker ink outline or bright white hair!
                if (pass <= 2 ? isOuterStrokePixel(c) : isTightHaloPixel(c)) {
                    next.push_back(idx);
                }
            }
        }
        if (next.empty()) break;
        for (int idx : next) {
            remove[idx] = 1u;
            depth[idx] = pass;
        }
    }

    for (size_t i = 0; i < n; ++i) {
        if (remove[i]) {
            uint8_t* p = out.pbgra.data() + i * 4;
            p[0] = p[1] = p[2] = p[3] = 0u;
        }
    }
    return out;
}

RgbaImage applyStickerHalo(const RgbaImage& src, int radiusPx) {
    if (!src.valid() || radiusPx <= 0) return src;
    const int w = src.width;
    const int h = src.height;
    const size_t n = static_cast<size_t>(w) * h;

    // Distance field from any solid alpha pixel
    std::vector<float> dist(n, 1e6f);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            if (src.pbgra[(static_cast<size_t>(y) * w + x) * 4 + 3] >= 64) {
                dist[y * w + x] = 0.0f;
            }
        }
    }
    const float maxR = static_cast<float>(radiusPx) + 1.5f;
    std::vector<uint8_t> halo(n * 4, 0u);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            float best = dist[y * w + x];
            if (best > 0.0f) {
                int rCeil = static_cast<int>(std::ceil(maxR));
                for (int dy = -rCeil; dy <= rCeil; ++dy) {
                    int ny = y + dy;
                    if (ny < 0 || ny >= h) continue;
                    for (int dx = -rCeil; dx <= rCeil; ++dx) {
                        int nx = x + dx;
                        if (nx < 0 || nx >= w) continue;
                        if (dist[ny * w + nx] == 0.0f) {
                            float d = std::hypot(static_cast<float>(dx), static_cast<float>(dy));
                            if (d < best) best = d;
                        }
                    }
                }
            }
            uint8_t* hp = halo.data() + (static_cast<size_t>(y) * w + x) * 4;
            if (best <= static_cast<float>(radiusPx)) {
                // Crisp #F6F6F3 die-cut white border
                hp[0] = 0xF3u; hp[1] = 0xF6u; hp[2] = 0xF6u; hp[3] = 0xFFu;
            } else if (best <= static_cast<float>(radiusPx) + 1.15f) {
                // Subtle soft cool-grey outer cut stroke
                float cov = clampf(1.0f - (best - static_cast<float>(radiusPx)) / 1.15f, 0.0f, 1.0f);
                uint8_t a = static_cast<uint8_t>(std::round(cov * 220.0f));
                hp[0] = static_cast<uint8_t>((0xC8u * a) / 255u);
                hp[1] = static_cast<uint8_t>((0xC4u * a) / 255u);
                hp[2] = static_cast<uint8_t>((0xBFu * a) / 255u);
                hp[3] = a;
            }
        }
    }

    RgbaImage out;
    out.width = w;
    out.height = h;
    out.pbgra = std::move(halo);
    for (size_t i = 0; i < n; ++i) {
        compositeOver(out.pbgra.data() + i * 4, src.pbgra.data() + i * 4);
    }
    return out;
}

SpriteAnatomy analyzeSpriteAnatomy(const RgbaImage& clean, std::string_view characterId) {
    SpriteAnatomy an{};
    if (!clean.valid()) return an;
    const int w = clean.width;
    const int h = clean.height;
    an.minX = w; an.minY = h; an.maxX = -1; an.maxY = -1;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            if (clean.pbgra[(static_cast<size_t>(y) * w + x) * 4 + 3] >= 24) {
                an.minX = std::min(an.minX, x);
                an.maxX = std::max(an.maxX, x);
                an.minY = std::min(an.minY, y);
                an.maxY = std::max(an.maxY, y);
            }
        }
    }
    if (an.maxX < an.minX || an.maxY < an.minY) return an;
    an.contentW = an.maxX - an.minX + 1;
    an.contentH = an.maxY - an.minY + 1;
    an.footY = static_cast<float>(an.maxY + 1);

    // Search warm face-skin pixels strictly inside the chibi head height window.
    const int fy0 = std::max(an.minY, an.minY + static_cast<int>(an.contentH * 0.20f));
    const int fy1 = std::min(an.maxY, an.minY + static_cast<int>(an.contentH * 0.64f));
    std::vector<uint8_t> skinMask(static_cast<size_t>(w) * h, 0u);
    for (int y = fy0; y <= fy1; ++y) {
        for (int x = an.minX; x <= an.maxX; ++x) {
            Rgb c = unpackUnpremul(clean.pbgra.data() + (static_cast<size_t>(y) * w + x) * 4);
            if (isSkinPixel(c)) skinMask[y * w + x] = 1u;
        }
    }
    keepLargestComponent(skinMask, w, h, std::max(30, static_cast<int>(an.contentW * an.contentH * 0.008f)));

    int sMinX = w, sMaxX = -1, sMinY = h, sMaxY = -1;
    double sumX = 0.0, sumN = 0.0;
    for (int y = fy0; y <= fy1; ++y) {
        for (int x = an.minX; x <= an.maxX; ++x) {
            if (skinMask[y * w + x]) {
                sMinX = std::min(sMinX, x);
                sMaxX = std::max(sMaxX, x);
                sMinY = std::min(sMinY, y);
                sMaxY = std::max(sMaxY, y);
                sumX += static_cast<double>(x) + 0.5;
                sumN += 1.0;
            }
        }
    }

    if (sumN >= 40.0 && sMaxX > sMinX && sMaxY > sMinY) {
        an.foundFaceSkin = true;
        an.faceMinX = static_cast<float>(sMinX);
        an.faceMaxX = static_cast<float>(sMaxX + 1);
        an.faceCenterX = static_cast<float>(sumX / sumN);
        an.faceTopY = static_cast<float>(sMinY);
        an.chinY = static_cast<float>(sMaxY + 1);
        an.faceW = std::max(24.0f, an.faceMaxX - an.faceMinX);
    } else {
        an.faceCenterX = static_cast<float>(an.minX + an.maxX + 1) * 0.5f;
        an.faceW = an.contentW * 0.44f;
        an.faceMinX = an.faceCenterX - an.faceW * 0.5f;
        an.faceMaxX = an.faceCenterX + an.faceW * 0.5f;
        an.faceTopY = an.minY + an.contentH * 0.30f;
        an.chinY = an.minY + an.contentH * 0.54f;
    }

    an.neckX = an.faceCenterX;
    an.neckY = an.chinY + an.contentH * 0.004f;
    an.bodyH = std::max(24.0f, an.footY - an.neckY);

    // Estimate rounded scalp dome top strictly inside center forehead band,
    // ignoring protruding ears/horns/ahoge/iron basin so headwear extraction gets the full silhouette.
    const float minScalpY = std::max(static_cast<float>(an.minY), an.faceTopY - an.faceW * 0.56f);
    const float maxScalpY = std::max(minScalpY + 2.0f, an.faceTopY - an.faceW * 0.30f);
    const int sx0 = std::max(0, static_cast<int>(an.faceCenterX - an.faceW * 0.22f));
    const int sx1 = std::min(w - 1, static_cast<int>(an.faceCenterX + an.faceW * 0.22f));
    const float minDomeWidth = (sx1 - sx0 + 1) * 0.78f;
    an.scalpTopY = clampf(an.faceTopY - an.faceW * 0.44f, minScalpY, maxScalpY);
    for (int y = static_cast<int>(minScalpY); y <= static_cast<int>(maxScalpY); ++y) {
        int solidCount = 0;
        for (int x = sx0; x <= sx1; ++x) {
            const uint8_t* px = clean.pbgra.data() + (static_cast<size_t>(y) * w + x) * 4;
            if (px[3] < 32) continue;
            Rgb c = unpackUnpremul(px);
            if (characterId == "deepseek" && c.sat() < 0.24f && c.luma() > 0.20f) continue;
            ++solidCount;
        }
        if (static_cast<float>(solidCount) >= minDomeWidth) {
            an.scalpTopY = static_cast<float>(y);
            break;
        }
    }
    return an;
}

namespace cosplay_internal {

SplitCharacterLayers splitCharacterSpriteImpl(const RgbaImage& raw, std::string_view characterId,
                                              bool isPixel, const RgbaImage* crownFallback,
                                              bool keepHeadwearInHead) {
    SplitCharacterLayers res{};
    if (!raw.valid()) return res;

    const WardrobeRule rule = ruleForCharacter(characterId);
    const RgbaImage clean = (!isPixel && hasStickerHaloPerimeter(raw)) ? stripStickerHalo(raw) : raw;
    res.anatomy = analyzeSpriteAnatomy(clean, characterId);
    const SpriteAnatomy& an = res.anatomy;
    const int w = clean.width;
    const int h = clean.height;
    const size_t n = static_cast<size_t>(w) * h;

    std::vector<uint8_t> opaque(n, 0u);
    for (size_t i = 0; i < n; ++i) {
        if (clean.pbgra[i * 4 + 3] >= 24) opaque[i] = 1u;
    }

    // 1. Headwear mask
    std::vector<uint8_t> hwMask = buildHeadwearMask(clean, an, characterId);

    // 2. Determine which pixels belong to the Outfit vs BackHair/Tail/Wings below the chin curve.
    std::vector<uint8_t> outfitMask(n, 0u);
    std::vector<uint8_t> backHairMask(n, 0u);
    std::vector<uint8_t> headMask(n, 0u);

    if (rule.outfitMask == OutfitMaskKind::CodexEnvelope) {
        // Codex has white hair + white lace dress + wide lavender wings/tail.
        // Separate cleanly with an anatomical A-line gown envelope below chinCurveAt(x).
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                int idx = y * w + x;
                if (!opaque[idx]) continue;
                float cy = chinCurveAt(an, static_cast<float>(x));
                if (static_cast<float>(y) < cy) {
                    if (keepHeadwearInHead || !hwMask[idx]) headMask[idx] = 1u;
                    continue;
                }
                float t = clampf((static_cast<float>(y) - an.neckY) / std::max(1.0f, an.bodyH), 0.0f, 1.0f);
                float envHalf = outfitCoreHalfWidth(characterId, t, an.faceW);
                const float dx = std::abs(static_cast<float>(x) - an.neckX);
                Rgb c = unpackUnpremul(clean.pbgra.data() + idx * 4);
                const bool lavenderWing = (c.b > c.r + 0.06f && c.b > c.g + 0.04f && dx > an.faceW * 0.48f);
                if (dx <= envHalf && !lavenderWing) {
                    outfitMask[idx] = 1u;
                } else {
                    backHairMask[idx] = 1u;
                }
            }
        }
        keepLargestComponent(outfitMask, w, h, 80);
    } else {
        // Protected anatomical core: color-guided hair BFS NEVER enters inside outfitCoreHalfWidth(t),
        // keeping 100% of every outfit intact (daisies on Claude's skirt, DeepSeek's navy bodice,
        // Gemini's indigo idol dress, Anya's Eden uniform) while trimming flowing back hair & tails.
        std::vector<uint8_t> lowerHair(n, 0u);
        std::queue<int> q;
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                int idx = y * w + x;
                if (!opaque[idx]) continue;
                float cy = chinCurveAt(an, static_cast<float>(x));
                if (static_cast<float>(y) < cy) continue;
                const float dx = std::abs(static_cast<float>(x) - an.neckX);
                const float t = clampf((static_cast<float>(y) - an.neckY) / std::max(1.0f, an.bodyH), 0.0f, 1.0f);
                const float coreHalf = outfitCoreHalfWidth(characterId, t, an.faceW);
                if (dx <= coreHalf) continue;

                Rgb c = unpackUnpremul(clean.pbgra.data() + idx * 4);
                if (isHairColorFor(characterId, c) || (rule.hasTailOrWings && t > 0.30f && dx > coreHalf + an.faceW * 0.08f)) {
                    lowerHair[idx] = 1u;
                    q.push(idx);
                }
            }
        }
        while (!q.empty()) {
            int cur = q.front();
            q.pop();
            int x = cur % w;
            int y = cur / w;
            constexpr int dxs[4] = {-1, 1, 0, 0};
            constexpr int dys[4] = {0, 0, -1, 1};
            for (int k = 0; k < 4; ++k) {
                int nx = x + dxs[k];
                int ny = y + dys[k];
                if (nx < 0 || nx >= w || ny < 0 || ny >= h) continue;
                int ni = ny * w + nx;
                if (lowerHair[ni] || !opaque[ni]) continue;
                if (static_cast<float>(ny) < chinCurveAt(an, static_cast<float>(nx))) continue;
                const float ndx = std::abs(static_cast<float>(nx) - an.neckX);
                const float nt = clampf((static_cast<float>(ny) - an.neckY) / std::max(1.0f, an.bodyH), 0.0f, 1.0f);
                if (ndx <= outfitCoreHalfWidth(characterId, nt, an.faceW)) continue;

                Rgb c = unpackUnpremul(clean.pbgra.data() + ni * 4);
                if (isHairColorFor(characterId, c) || isDarkOutlineColor(c)) {
                    lowerHair[ni] = 1u;
                    q.push(ni);
                }
            }
        }

        // For any side hair pixels that are outside coreHalf AND clearly hair-colored (e.g. Anya pink bob
        // or Claude curls touching sides of torso), assign them cleanly to backHair!
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                int idx = y * w + x;
                if (!opaque[idx]) continue;
                float cy = chinCurveAt(an, static_cast<float>(x));
                if (static_cast<float>(y) < cy) {
                    if (keepHeadwearInHead || !hwMask[idx]) headMask[idx] = 1u;
                    continue;
                }
                const float dx = std::abs(static_cast<float>(x) - an.neckX);
                const float t = clampf((static_cast<float>(y) - an.neckY) / std::max(1.0f, an.bodyH), 0.0f, 1.0f);
                const float coreHalf = outfitCoreHalfWidth(characterId, t, an.faceW);
                Rgb c = unpackUnpremul(clean.pbgra.data() + idx * 4);
                const bool outsideHair = (dx > coreHalf) && (lowerHair[idx] || isHairColorFor(characterId, c));
                if (outsideHair) {
                    backHairMask[idx] = 1u;
                } else {
                    outfitMask[idx] = 1u;
                }
            }
        }
        // Absorb outer 1px floating lineart specks disconnected from main outfit body.
        keepLargestComponent(outfitMask, w, h, 80);
    }

    // Guarantee zero dropped opaque pixels when keepLargestComponent trims outfit specks.
    for (size_t i = 0; i < n; ++i) {
        if (opaque[i] && !outfitMask[i] && !headMask[i] && !hwMask[i]) {
            backHairMask[i] = 1u;
        }
    }

    std::vector<uint8_t> tailMask;
    std::vector<uint8_t> leftWingMask;
    std::vector<uint8_t> rightWingMask;
    extractAppendageMasks(clean, opaque, an, characterId, outfitMask, backHairMask,
                          tailMask, leftWingMask, rightWingMask);

    extractMasked(clean, backHairMask, res.backHair);
    extractMasked(clean, tailMask, res.tail);
    extractMasked(clean, leftWingMask, res.leftWing);
    extractMasked(clean, rightWingMask, res.rightWing);
    extractMasked(clean, outfitMask, res.outfit);
    extractMasked(clean, headMask, res.headFace);
    extractMasked(clean, hwMask, res.headwear);

    res.backHairAnchor = {an.neckX, std::max(an.scalpTopY + an.faceW * 0.25f, an.faceTopY + an.faceW * 0.22f), true};
    res.tailAnchor = computeNearestAnchor(tailMask, w, h, an.neckX, an.neckY + an.bodyH * 0.65f, 12);
    res.leftWingAnchor = computeNearestAnchor(leftWingMask, w, h, an.neckX - an.faceW * 0.36f, an.neckY + an.bodyH * 0.18f, 10);
    res.rightWingAnchor = computeNearestAnchor(rightWingMask, w, h, an.neckX + an.faceW * 0.36f, an.neckY + an.bodyH * 0.18f, 10);

    if (!keepHeadwearInHead) {
        if (characterId == "deepseek" && crownFallback && crownFallback->valid()) {
            applyDeepSeekCrownFallback(res.headFace, an, *crownFallback, isPixel);
        } else {
            inpaintRemovedHeadwear(res.headFace, hwMask, an, characterId);
        }
    }

    return res;
}

} // namespace cosplay_internal

SplitCharacterLayers splitCharacterSprite(const RgbaImage& raw, std::string_view characterId,
                                          bool isPixel, const RgbaImage* crownFallback) {
    return cosplay_internal::splitCharacterSpriteImpl(raw, characterId, isPixel, crownFallback, false);
}

} // namespace ac
