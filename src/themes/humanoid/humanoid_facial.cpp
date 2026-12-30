#include "humanoid_facial.h"

#include "core/math_utils.h"
#include "humanoid_mesh2d.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace ac {

namespace {

struct Rgb {
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;
    float a = 0.0f;

    float maxC() const { return std::max({r, g, b}); }
    float minC() const { return std::min({r, g, b}); }
    float sat() const {
        const float mx = maxC();
        return (mx > 1e-4f) ? (mx - minC()) / mx : 0.0f;
    }
    float luma() const { return 0.299f * r + 0.587f * g + 0.114f * b; }
};

Rgb unpackUnpremul(const uint8_t* px) {
    const float a = static_cast<float>(px[3]) * (1.0f / 255.0f);
    if (a <= 1e-4f) return {};
    const float invA = 1.0f / a;
    return {
        clampf(static_cast<float>(px[2]) * (1.0f / 255.0f) * invA, 0.0f, 1.0f),
        clampf(static_cast<float>(px[1]) * (1.0f / 255.0f) * invA, 0.0f, 1.0f),
        clampf(static_cast<float>(px[0]) * (1.0f / 255.0f) * invA, 0.0f, 1.0f),
        a
    };
}

bool isFaceSkinPixel(const Rgb& c) {
    if (c.a < 0.70f) return false;
    return c.r >= 0.72f && c.g >= 0.56f && c.b >= 0.44f &&
           c.r >= c.g + 0.01f && c.g >= c.b - 0.01f &&
           (c.r - c.b) >= 0.03f && (c.r - c.b) <= 0.34f &&
           c.sat() <= 0.38f && c.luma() >= 0.62f;
}

ColorF defaultBlushForChar(std::string_view charId) {
    if (charId == "claude")   return ColorF{0.98f, 0.54f, 0.52f, 0.40f};
    if (charId == "deepseek") return ColorF{0.96f, 0.58f, 0.70f, 0.38f};
    if (charId == "codex")    return ColorF{0.96f, 0.56f, 0.72f, 0.36f};
    return ColorF{1.0f, 0.56f, 0.68f, 0.42f};
}

struct EyeCluster {
    bool valid = false;
    float cx = 0.0f;
    float cy = 0.0f;
    float minX = 0.0f;
    float maxX = 0.0f;
    float minY = 0.0f;
    float maxY = 0.0f;
    int count = 0;
    float upperR = 0.0f, upperG = 0.0f, upperB = 0.0f;
    int upperCount = 0;
};

struct EyeSample {
    int x = 0;
    int y = 0;
    float weight = 0.0f;
    Rgb color{};
};

EyeCluster findBestEyeCluster(const std::vector<EyeSample>& samples, float skinW, float skinH, int minCount) {
    EyeCluster out{};
    if (static_cast<int>(samples.size()) < minCount) return out;

    // Locate density peak using weighted mean of top-half-ish samples inside the half-face window.
    double bestScore = -1.0;
    float seedX = 0.0f, seedY = 0.0f;
    const float winRx = std::max(4.0f, skinW * 0.14f);
    const float winRy = std::max(4.0f, skinH * 0.20f);
    const size_t stride = std::max<size_t>(1, samples.size() / 96);

    for (size_t i = 0; i < samples.size(); i += stride) {
        const auto& s = samples[i];
        double score = 0.0;
        for (size_t j = 0; j < samples.size(); j += stride) {
            const auto& o = samples[j];
            const float dx = static_cast<float>(o.x - s.x);
            const float dy = static_cast<float>(o.y - s.y);
            if (std::abs(dx) <= winRx && std::abs(dy) <= winRy) {
                score += static_cast<double>(o.weight);
            }
        }
        if (score > bestScore) {
            bestScore = score;
            seedX = static_cast<float>(s.x);
            seedY = static_cast<float>(s.y);
        }
    }

    // Refine centroid & bounding box around the peak window.
    double sumW = 0.0, sumX = 0.0, sumY = 0.0;
    float minX = 1e9f, maxX = -1e9f, minY = 1e9f, maxY = -1e9f;
    int count = 0;
    for (const auto& s : samples) {
        if (std::abs(static_cast<float>(s.x) - seedX) > winRx ||
            std::abs(static_cast<float>(s.y) - seedY) > winRy) {
            continue;
        }
        sumW += static_cast<double>(s.weight);
        sumX += static_cast<double>(s.x) * static_cast<double>(s.weight);
        sumY += static_cast<double>(s.y) * static_cast<double>(s.weight);
        minX = std::min(minX, static_cast<float>(s.x));
        maxX = std::max(maxX, static_cast<float>(s.x));
        minY = std::min(minY, static_cast<float>(s.y));
        maxY = std::max(maxY, static_cast<float>(s.y));
        ++count;
    }
    if (count < minCount || sumW <= 1e-4) return out;

    out.valid = true;
    out.cx = static_cast<float>(sumX / sumW);
    out.cy = static_cast<float>(sumY / sumW);
    out.minX = minX;
    out.maxX = maxX;
    out.minY = minY;
    out.maxY = maxY;
    out.count = count;

    // Sample darkest pixels in the upper half of the eye cluster for eyelash ink.
    std::vector<Rgb> upperDark;
    const float midY = out.cy;
    for (const auto& s : samples) {
        if (s.x < minX || s.x > maxX || s.y < minY || s.y > midY + 1.0f) continue;
        upperDark.push_back(s.color);
    }
    std::sort(upperDark.begin(), upperDark.end(), [](const Rgb& a, const Rgb& b) {
        return a.luma() < b.luma();
    });
    const size_t take = std::max<size_t>(1, upperDark.size() / 4);
    for (size_t i = 0; i < std::min(take, upperDark.size()); ++i) {
        out.upperR += upperDark[i].r;
        out.upperG += upperDark[i].g;
        out.upperB += upperDark[i].b;
        ++out.upperCount;
    }
    return out;
}

ColorF sampleAdjacentSkinTone(const uint8_t* pbgra, int w, int h,
                              const EyeCluster& eyeL, const EyeCluster& eyeR,
                              const ColorF& fallback) {
    double sumR = 0.0, sumG = 0.0, sumB = 0.0;
    int count = 0;
    auto scanRect = [&](float x0f, float y0f, float x1f, float y1f) {
        const int x0 = std::clamp(static_cast<int>(std::floor(x0f)), 0, w - 1);
        const int x1 = std::clamp(static_cast<int>(std::ceil(x1f)), 0, w - 1);
        const int y0 = std::clamp(static_cast<int>(std::floor(y0f)), 0, h - 1);
        const int y1 = std::clamp(static_cast<int>(std::ceil(y1f)), 0, h - 1);
        for (int y = y0; y <= y1; ++y) {
            const uint8_t* row = pbgra + static_cast<size_t>(y) * w * 4;
            for (int x = x0; x <= x1; ++x) {
                const Rgb c = unpackUnpremul(row + x * 4);
                if (!isFaceSkinPixel(c)) continue;
                sumR += c.r;
                sumG += c.g;
                sumB += c.b;
                ++count;
            }
        }
    };

    const float spanX = std::max(4.0f, eyeR.cx - eyeL.cx);
    const float midY = 0.5f * (eyeL.cy + eyeR.cy);
    scanRect(eyeL.maxX + 2.0f, midY - spanX * 0.14f, eyeR.minX - 2.0f, midY + spanX * 0.22f);
    scanRect(eyeL.minX, eyeL.maxY + 2.0f, eyeL.maxX, eyeL.maxY + spanX * 0.20f);
    scanRect(eyeR.minX, eyeR.maxY + 2.0f, eyeR.maxX, eyeR.maxY + spanX * 0.20f);

    if (count < 8) return fallback;
    const float inv = 1.0f / static_cast<float>(count);
    return ColorF{
        static_cast<float>(sumR) * inv,
        static_cast<float>(sumG) * inv,
        static_cast<float>(sumB) * inv,
        1.0f
    };
}

struct SolidBatch {
    ColorF color{};
    std::vector<Vec2> verts; // Local DIP coordinates
    std::vector<uint16_t> indices;
    std::vector<std::vector<Vec2>> cpuPolys; // Seamless closed polygons for Canvas2D fallback

    bool empty() const { return indices.empty(); }

    void addEllipse(Vec2 center, float rx, float ry, int segs) {
        if (rx <= 0.1f || ry <= 0.1f || segs < 6) return;
        if (verts.size() + static_cast<size_t>(segs) + 1 > 65500) return;
        const auto base = static_cast<uint16_t>(verts.size());
        verts.push_back(center);
        std::vector<Vec2> poly;
        poly.reserve(static_cast<size_t>(segs));
        for (int i = 0; i < segs; ++i) {
            const float a = (static_cast<float>(i) / static_cast<float>(segs)) * kTau;
            const Vec2 p{center.x + std::cos(a) * rx, center.y + std::sin(a) * ry};
            verts.push_back(p);
            poly.push_back(p);
        }
        for (int i = 0; i < segs; ++i) {
            const auto cur = static_cast<uint16_t>(base + 1 + i);
            const auto nxt = static_cast<uint16_t>(base + 1 + ((i + 1) % segs));
            indices.push_back(base);
            indices.push_back(cur);
            indices.push_back(nxt);
        }
        cpuPolys.push_back(std::move(poly));
    }

    void addRibbon(const std::vector<Vec2>& curve, float halfThick) {
        if (curve.size() < 2 || halfThick <= 0.05f) return;
        const size_t n = curve.size();
        if (verts.size() + n * 2 > 65500) return;
        const auto base = static_cast<uint16_t>(verts.size());
        std::vector<Vec2> poly(n * 2);
        for (size_t i = 0; i < n; ++i) {
            Vec2 dir{};
            if (i == 0) dir = {curve[1].x - curve[0].x, curve[1].y - curve[0].y};
            else if (i + 1 == n) dir = {curve[n - 1].x - curve[n - 2].x, curve[n - 1].y - curve[n - 2].y};
            else dir = {curve[i + 1].x - curve[i - 1].x, curve[i + 1].y - curve[i - 1].y};
            const float len = std::max(1e-3f, length2(dir));
            const Vec2 nrm{-dir.y / len, dir.x / len};
            const float t = static_cast<float>(i) / static_cast<float>(n - 1);
            const float taper = 0.65f + 0.35f * std::sin(t * kPi);
            const float ht = halfThick * taper;
            const Vec2 pPos{curve[i].x + nrm.x * ht, curve[i].y + nrm.y * ht};
            const Vec2 pNeg{curve[i].x - nrm.x * ht, curve[i].y - nrm.y * ht};
            verts.push_back(pPos);
            verts.push_back(pNeg);
            poly[i] = pPos;
            poly[n * 2 - 1 - i] = pNeg;
        }
        for (size_t i = 0; i + 1 < n; ++i) {
            const auto i0 = static_cast<uint16_t>(base + i * 2);
            const auto i1 = static_cast<uint16_t>(i0 + 1);
            const auto i2 = static_cast<uint16_t>(i0 + 2);
            const auto i3 = static_cast<uint16_t>(i0 + 3);
            indices.push_back(i0);
            indices.push_back(i1);
            indices.push_back(i2);
            indices.push_back(i1);
            indices.push_back(i3);
            indices.push_back(i2);
        }
        cpuPolys.push_back(std::move(poly));
    }

    void addEyelidPatch(Vec2 center, float rx, float ry, float closeAmt) {
        constexpr int kSegs = 12;
        if (verts.size() + (kSegs + 1) * 2 > 65500) return;
        const float c = clampf(closeAmt, 0.0f, 1.0f);
        const float topY = center.y - ry * 0.86f;
        const float botMidY = lerpf(center.y - ry * 0.78f, center.y + ry * 0.92f, c);
        const float botEdgeY = lerpf(center.y - ry * 0.22f, center.y + ry * 0.18f, c);
        const auto base = static_cast<uint16_t>(verts.size());
        std::vector<Vec2> poly((kSegs + 1) * 2);
        for (int i = 0; i <= kSegs; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(kSegs);
            const float u = t * 2.0f - 1.0f;
            const float x = center.x + u * rx * 0.94f;
            const float arch = std::sqrt(std::max(0.0f, 1.0f - u * u));
            const float yTop = lerpf(center.y - ry * 0.06f, topY, arch);
            const float yBot = std::max(yTop, lerpf(botEdgeY, botMidY, arch));
            const Vec2 pTop{x, yTop};
            const Vec2 pBot{x, yBot};
            verts.push_back(pTop);
            verts.push_back(pBot);
            poly[static_cast<size_t>(i)] = pTop;
            poly[static_cast<size_t>((kSegs + 1) * 2 - 1 - i)] = pBot;
        }
        for (int i = 0; i < kSegs; ++i) {
            const auto i0 = static_cast<uint16_t>(base + i * 2);
            const auto i1 = static_cast<uint16_t>(i0 + 1);
            const auto i2 = static_cast<uint16_t>(i0 + 2);
            const auto i3 = static_cast<uint16_t>(i0 + 3);
            indices.push_back(i0);
            indices.push_back(i1);
            indices.push_back(i2);
            indices.push_back(i1);
            indices.push_back(i3);
            indices.push_back(i2);
        }
        cpuPolys.push_back(std::move(poly));
    }
};

struct EyeLocalGeo {
    Vec2 center{};
    float rx = 1.0f;
    float ry = 1.0f;
};

EyeLocalGeo computeWarpedEye(Vec2 srcEye, const HumanoidFaceRig& rig,
                             float srcW, float srcH, float pivotX, float pivotY,
                             float ds, float bodyWidthPad, float bodyMode) {
    const Vec2 c = bodyWarpedLocalPoint(srcEye.x, srcEye.y, srcW, srcH,
                                        pivotX, pivotY, ds, bodyWidthPad, bodyMode);
    const Vec2 px = bodyWarpedLocalPoint(srcEye.x + rig.eyeRx, srcEye.y, srcW, srcH,
                                         pivotX, pivotY, ds, bodyWidthPad, bodyMode);
    const Vec2 py = bodyWarpedLocalPoint(srcEye.x, srcEye.y + rig.eyeRy, srcW, srcH,
                                         pivotX, pivotY, ds, bodyWidthPad, bodyMode);
    return EyeLocalGeo{
        c,
        std::max(0.8f, std::abs(px.x - c.x)),
        std::max(0.8f, std::abs(py.y - c.y))
    };
}

void resolveSourceDims(const HumanoidFaceRig& rig, float pivotX, float pivotY,
                       float inW, float inH, float& outW, float& outH) {
    if (inW > 1.0f && inH > 1.0f) {
        outW = inW;
        outH = inH;
        return;
    }
    const float minX = std::max(pivotX * 2.0f, rig.eyeR.x + rig.eyeRx * 2.0f);
    const float minY = std::max(pivotY / 0.87f, std::max(rig.eyeL.y, rig.eyeR.y) * 2.5f);
    outW = std::max(1.0f, minX);
    outH = std::max(1.0f, minY);
}

void buildFacialBatches(const HumanoidFaceRig& rig, const FacialAnimState& face,
                        float pivotX, float pivotY, float ds,
                        float bodyWidthPad, float bodyMode, float alpha,
                        float srcW, float srcH, std::vector<SolidBatch>& outBatches) {
    outBatches.clear();
    if (!rig.valid || alpha <= 0.004f) return;

    float effW = 0.0f, effH = 0.0f;
    resolveSourceDims(rig, pivotX, pivotY, srcW, srcH, effW, effH);

    const std::array<EyeLocalGeo, 2> eyes = {
        computeWarpedEye(rig.eyeL, rig, effW, effH, pivotX, pivotY, ds, bodyWidthPad, bodyMode),
        computeWarpedEye(rig.eyeR, rig, effW, effH, pivotX, pivotY, ds, bodyWidthPad, bodyMode)
    };

    float closeAmt = clampf(face.blinkClose, 0.0f, 1.0f);
    bool drawLid = false;
    switch (face.lidMode) {
    case FacialLidMode::HappyArc:
        // Avoid slapping opaque skin patches over bangs; keep rosy blush + bright twin catchlights.
        closeAmt = 0.0f;
        drawLid = false;
        break;
    case FacialLidMode::ClosedSleep:
        closeAmt = 1.0f;
        drawLid = true;
        break;
    case FacialLidMode::Drowsy:
        closeAmt = std::max(0.48f, closeAmt);
        drawLid = true;
        break;
    case FacialLidMode::WideShock:
        closeAmt = 0.0f;
        drawLid = false;
        break;
    case FacialLidMode::Normal:
    default:
        drawLid = (closeAmt >= 0.04f);
        break;
    }

    // 1. Soft layered rosy cheek blush ovals.
    const float blushA = clampf(face.blushAlpha, 0.0f, 1.0f) * rig.blushColor.a * alpha;
    if (blushA > 0.01f) {
        SolidBatch outerBlush{ColorF{rig.blushColor.r, rig.blushColor.g, rig.blushColor.b, blushA * 0.45f}, {}, {}};
        SolidBatch innerBlush{ColorF{rig.blushColor.r, rig.blushColor.g, rig.blushColor.b, blushA * 0.65f}, {}, {}};
        for (size_t i = 0; i < 2; ++i) {
            const float sign = (i == 0) ? -1.0f : 1.0f;
            const Vec2 cheek{eyes[i].center.x + sign * eyes[i].rx * 0.28f,
                             eyes[i].center.y + eyes[i].ry * 1.18f};
            outerBlush.addEllipse(cheek, eyes[i].rx * 1.05f, eyes[i].ry * 0.50f, 12);
            innerBlush.addEllipse(cheek, eyes[i].rx * 0.64f, eyes[i].ry * 0.30f, 10);
        }
        outBatches.push_back(std::move(outerBlush));
        outBatches.push_back(std::move(innerBlush));
    }
    if (face.blushOnly) return;

    // 2. Smooth-closing skin-toned upper eyelid + delicate anime lash arc.
    if (drawLid) {
        const float lidAlpha = alpha * smoothstep(0.0f, 0.28f, closeAmt);
        SolidBatch lidSkin{ColorF{rig.skinColor.r, rig.skinColor.g, rig.skinColor.b, lidAlpha}, {}, {}};
        SolidBatch lashes{ColorF{rig.lashColor.r, rig.lashColor.g, rig.lashColor.b, alpha}, {}, {}};
        constexpr int kCurvePts = 11;
        std::vector<Vec2> curve;
        curve.reserve(kCurvePts);

        for (const auto& e : eyes) {
            const float patchClose = (face.lidMode == FacialLidMode::ClosedSleep) ? 1.0f : closeAmt;
            lidSkin.addEyelidPatch(e.center, e.rx, e.ry, patchClose);

            curve.clear();
            const float lashHalfThick = std::min(1.5f * ds, std::max(0.45f * ds, e.ry * 0.12f));
            for (int i = 0; i < kCurvePts; ++i) {
                const float t = static_cast<float>(i) / static_cast<float>(kCurvePts - 1);
                const float u = t * 2.0f - 1.0f;
                const float arch = std::sin(t * kPi);
                const float x = e.center.x + u * e.rx * 0.94f;
                float y = e.center.y;
                if (face.lidMode == FacialLidMode::ClosedSleep) {
                    y = e.center.y + e.ry * 0.10f + arch * e.ry * 0.34f;
                } else {
                    const float baseLidY = lerpf(e.center.y - e.ry * 0.80f, e.center.y + e.ry * 0.68f, closeAmt);
                    const float curveSign = lerpf(-0.14f, 0.24f, smoothstep(0.60f, 1.0f, closeAmt));
                    y = baseLidY + arch * e.ry * curveSign;
                }
                curve.push_back({x, y});
            }
            lashes.addRibbon(curve, lashHalfThick);
        }
        outBatches.push_back(std::move(lidSkin));
        outBatches.push_back(std::move(lashes));
    }

    // 3. Cursor-tracking glossy white eye catchlight micro-diamond/dot when eyes are open.
    if (closeAmt < 0.55f && face.lidMode != FacialLidMode::ClosedSleep) {
        const float openFade = 1.0f - smoothstep(0.30f, 0.55f, closeAmt);
        const float hiAlpha = openFade * 0.88f * alpha;
        if (hiAlpha > 0.01f) {
            SolidBatch glint{ColorF{1.0f, 1.0f, 1.0f, hiAlpha}, {}, {}};
            const float lx = clampf(face.eyeLookX, -1.0f, 1.0f);
            const float ly = clampf(face.eyeLookY, -1.0f, 1.0f);
            for (const auto& e : eyes) {
                const Vec2 pt{
                    e.center.x - e.rx * 0.20f + lx * e.rx * 0.28f,
                    e.center.y - e.ry * 0.22f + ly * e.ry * 0.22f
                };
                const float mul = (face.lidMode == FacialLidMode::WideShock) ? 0.34f
                                : (face.lidMode == FacialLidMode::HappyArc) ? 0.30f : 0.26f;
                const float rad = std::max(0.75f, std::min(e.rx, e.ry) * mul);
                glint.addEllipse(pt, rad, rad * 0.92f, 6);
            }
            outBatches.push_back(std::move(glint));
        }
    }
}

} // namespace

HumanoidFaceRig detectHumanoidFaceRig(const uint8_t* pbgra, int w, int h,
                                      float pivotX, float pivotY,
                                      std::string_view charId) {
    (void)pivotY;
    HumanoidFaceRig rig{};
    if (!pbgra || w < 24 || h < 24) return rig;

    const int y0 = std::clamp(static_cast<int>(std::floor(0.12f * static_cast<float>(h))), 0, h - 1);
    const int y1 = std::clamp(static_cast<int>(std::ceil(0.52f * static_cast<float>(h))), y0, h - 1);
    const float refCx = (pivotX > 0.0f && pivotX < static_cast<float>(w)) ? pivotX : (0.5f * static_cast<float>(w));
    const int x0 = std::clamp(static_cast<int>(std::floor(refCx - 0.38f * static_cast<float>(w))), 0, w - 1);
    const int x1 = std::clamp(static_cast<int>(std::ceil(refCx + 0.38f * static_cast<float>(w))), x0, w - 1);

    std::vector<Vec2> skinPts;
    double skinR = 0.0, skinG = 0.0, skinB = 0.0;
    double meanX = 0.0, meanY = 0.0;
    for (int y = y0; y <= y1; ++y) {
        const uint8_t* row = pbgra + static_cast<size_t>(y) * w * 4;
        for (int x = x0; x <= x1; ++x) {
            const Rgb c = unpackUnpremul(row + x * 4);
            if (!isFaceSkinPixel(c)) continue;
            skinPts.push_back({static_cast<float>(x), static_cast<float>(y)});
            meanX += static_cast<double>(x);
            meanY += static_cast<double>(y);
            skinR += c.r;
            skinG += c.g;
            skinB += c.b;
        }
    }

    const size_t minSkin = static_cast<size_t>(std::max(24, (w * h) / 600));
    if (skinPts.size() < minSkin) return rig;

    const float avgX = static_cast<float>(meanX / static_cast<double>(skinPts.size()));
    const float avgY = static_cast<float>(meanY / static_cast<double>(skinPts.size()));
    const float invSkin = 1.0f / static_cast<float>(skinPts.size());
    const ColorF avgSkin{
        static_cast<float>(skinR) * invSkin,
        static_cast<float>(skinG) * invSkin,
        static_cast<float>(skinB) * invSkin,
        1.0f
    };
    const float skinLuma = 0.299f * avgSkin.r + 0.587f * avgSkin.g + 0.114f * avgSkin.b;

    // Reject stray warm highlights far from the main face centroid.
    float sMinX = 1e9f, sMaxX = -1e9f, sMinY = 1e9f, sMaxY = -1e9f;
    int coreSkinCount = 0;
    for (const auto& pt : skinPts) {
        if (std::abs(pt.x - avgX) > 0.28f * static_cast<float>(w) ||
            std::abs(pt.y - avgY) > 0.16f * static_cast<float>(h)) {
            continue;
        }
        sMinX = std::min(sMinX, pt.x);
        sMaxX = std::max(sMaxX, pt.x);
        sMinY = std::min(sMinY, pt.y);
        sMaxY = std::max(sMaxY, pt.y);
        ++coreSkinCount;
    }
    if (coreSkinCount < static_cast<int>(minSkin / 2)) return rig;

    const float skinW = sMaxX - sMinX + 1.0f;
    const float skinH = sMaxY - sMinY + 1.0f;
    if (skinW < std::max(14.0f, 0.12f * static_cast<float>(w)) ||
        skinH < std::max(12.0f, 0.08f * static_cast<float>(h))) {
        return rig;
    }

    const float skinCx = 0.5f * (sMinX + sMaxX);
    const int ey0 = std::clamp(static_cast<int>(std::floor(sMinY + 0.18f * skinH)), 0, h - 1);
    const int ey1 = std::clamp(static_cast<int>(std::ceil(sMinY + 0.80f * skinH)), ey0, h - 1);
    const int lX0 = std::clamp(static_cast<int>(std::floor(skinCx - 0.38f * skinW)), 0, w - 1);
    const int lX1 = std::clamp(static_cast<int>(std::ceil(skinCx - 0.11f * skinW)), lX0, w - 1);
    const int rX0 = std::clamp(static_cast<int>(std::floor(skinCx + 0.11f * skinW)), 0, w - 1);
    const int rX1 = std::clamp(static_cast<int>(std::ceil(skinCx + 0.38f * skinW)), rX0, w - 1);

    std::vector<EyeSample> leftSamples, rightSamples;
    auto collectSide = [&](int sx0, int sx1, std::vector<EyeSample>& dst) {
        for (int y = ey0; y <= ey1; ++y) {
            const uint8_t* row = pbgra + static_cast<size_t>(y) * w * 4;
            for (int x = sx0; x <= sx1; ++x) {
                const Rgb c = unpackUnpremul(row + x * 4);
                if (c.a < 0.78f || isFaceSkinPixel(c)) continue;
                const float lumaDiff = skinLuma - c.luma();
                const float satDiff = c.sat();
                const bool isDarkEye = (lumaDiff >= 0.16f);
                const bool isIrisColor = (lumaDiff >= 0.08f && satDiff >= 0.24f);
                if (!isDarkEye && !isIrisColor) continue;
                const float normOffX = std::abs(static_cast<float>(x) - skinCx) / std::max(1.0f, skinW);
                const float normOffY = (static_cast<float>(y) - sMinY) / std::max(1.0f, skinH);
                const float xPrior = 1.0f - 0.35f * clampf(std::abs(normOffX - 0.24f) / 0.18f, 0.0f, 1.0f);
                const float yPrior = 1.0f - 0.35f * clampf(std::abs(normOffY - 0.50f) / 0.32f, 0.0f, 1.0f);
                const float wt = clampf((lumaDiff * 1.4f + satDiff * 0.45f) * xPrior * yPrior, 0.10f, 2.0f);
                dst.push_back(EyeSample{x, y, wt, c});
            }
        }
    };
    collectSide(lX0, lX1, leftSamples);
    collectSide(rX0, rX1, rightSamples);

    const int minEyePx = std::max(8, static_cast<int>(skinW * skinH * 0.008f));
    const EyeCluster eyeL = findBestEyeCluster(leftSamples, skinW, skinH, minEyePx);
    const EyeCluster eyeR = findBestEyeCluster(rightSamples, skinW, skinH, minEyePx);
    if (!eyeL.valid || !eyeR.valid) return rig;

    // Validate symmetry of left/right eye pair.
    const float offL = skinCx - eyeL.cx;
    const float offR = eyeR.cx - skinCx;
    const float avgOff = 0.5f * (offL + offR);
    if (offL < 0.11f * skinW || offR < 0.11f * skinW) return rig;
    if (avgOff < 0.13f * skinW || avgOff > 0.35f * skinW) return rig;
    if (std::abs(offL - offR) > 0.12f * skinW) return rig;
    if (std::abs(eyeL.cy - eyeR.cy) > 0.10f * skinH) return rig;

    const float eyeW = 0.5f * ((eyeL.maxX - eyeL.minX + 1.0f) + (eyeR.maxX - eyeR.minX + 1.0f));
    const float eyeH = 0.5f * ((eyeL.maxY - eyeL.minY + 1.0f) + (eyeR.maxY - eyeR.minY + 1.0f));
    if (eyeH < 0.03f * skinH) return rig; // Likely closed-eye slit

    rig.valid = true;
    rig.eyeL = {eyeL.cx, eyeL.cy};
    rig.eyeR = {eyeR.cx, eyeR.cy};
    rig.eyeRx = clampf(eyeW * 0.52f, 0.07f * skinW, 0.16f * skinW);
    rig.eyeRy = clampf(eyeH * 0.52f, 0.06f * skinH, 0.22f * skinH);
    rig.skinColor = sampleAdjacentSkinTone(pbgra, w, h, eyeL, eyeR, avgSkin);

    const int lashTotal = eyeL.upperCount + eyeR.upperCount;
    if (lashTotal > 0) {
        const float invL = 1.0f / static_cast<float>(lashTotal);
        rig.lashColor = ColorF{
            clampf((eyeL.upperR + eyeR.upperR) * invL, 0.06f, 0.42f),
            clampf((eyeL.upperG + eyeR.upperG) * invL, 0.05f, 0.36f),
            clampf((eyeL.upperB + eyeR.upperB) * invL, 0.08f, 0.44f),
            1.0f
        };
    }
    rig.blushColor = defaultBlushForChar(charId);
    return rig;
}

void emitFacialOverlaysGpu(std::vector<gpu::GpuMesh2DCmd>& outMeshes,
                           const HumanoidFaceRig& rig,
                           const FacialAnimState& face,
                           const Mat2D& layerXf,
                           float pivotX, float pivotY,
                           float ds,
                           float bodyWidthPad,
                           float bodyMode,
                           float alpha,
                           float srcW,
                           float srcH) {
    std::vector<SolidBatch> batches;
    buildFacialBatches(rig, face, pivotX, pivotY, ds, bodyWidthPad, bodyMode, alpha, srcW, srcH, batches);
    for (const auto& b : batches) {
        if (b.empty() || b.color.a <= 0.004f) continue;
        gpu::GpuMesh2DCmd cmd{};
        cmd.colorTexId = 0; // White 1x1 tint texture
        cmd.layerPass = 1;
        cmd.alpha = clampf(b.color.a, 0.0f, 1.0f);
        cmd.tintR = clampf(b.color.r, 0.0f, 1.0f);
        cmd.tintG = clampf(b.color.g, 0.0f, 1.0f);
        cmd.tintB = clampf(b.color.b, 0.0f, 1.0f);
        cmd.vertices.reserve(b.verts.size());
        for (const auto& v : b.verts) {
            const Vec2 px = layerXf.transformPoint(v);
            cmd.vertices.push_back(gpu::GpuMesh2DVert{px.x, px.y, 0.5f, 0.5f});
        }
        cmd.indices = b.indices;
        outMeshes.push_back(std::move(cmd));
    }
}

void drawFacialOverlaysCpu(Canvas2D& canvas,
                           const HumanoidFaceRig& rig,
                           const FacialAnimState& face,
                           const Mat2D& layerXf,
                           float pivotX, float pivotY,
                           float ds,
                           float bodyWidthPad,
                           float bodyMode,
                           float alpha,
                           float srcW,
                           float srcH) {
    std::vector<SolidBatch> batches;
    buildFacialBatches(rig, face, pivotX, pivotY, ds, bodyWidthPad, bodyMode, alpha, srcW, srcH, batches);
    if (batches.empty()) return;

    canvas.pushTransform();
    canvas.setTransform(layerXf);
    for (const auto& b : batches) {
        if (b.empty() || b.color.a <= 0.004f) continue;
        for (const auto& poly : b.cpuPolys) {
            if (poly.size() >= 3) {
                canvas.fillPolygon(poly.data(), poly.size(), b.color);
            }
        }
    }
    canvas.popTransform();
}

} // namespace ac
