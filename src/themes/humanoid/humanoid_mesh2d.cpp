#include "humanoid_mesh2d.h"

#include "core/math_utils.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace ac {

namespace {

constexpr float kMaxNodeThetaRad = 0.55f;
constexpr float kMaxNodeOmega = 12.0f;
constexpr float kMaxCumAngleRad = 0.72f;

Vec2 normalizeOrFallback(Vec2 v, Vec2 fallback) {
    const float len = length2(v);
    if (len < 1e-3f) return fallback;
    return {v.x / len, v.y / len};
}

Vec2 chooseChainAxis(const HumanoidSubLayer& sub, const HumanoidMipSprite& mainSpr,
                     float ds, float bodyWidthPad, float bodyMode,
                     const Vec2& anchorLocal, bool isTail, bool isWing, float wingSign) {
    if (!isTail && !isWing) {
        return {0.0f, 1.0f};
    }

    const auto& subLvl = sub.mips.levels[0];
    const auto& mainLvl = mainSpr.mips.levels[0];
    const float mainW = static_cast<float>(std::max(1, mainLvl.width));
    const float mainH = static_cast<float>(std::max(1, mainLvl.height));
    const float centerX = sub.offsetX + static_cast<float>(subLvl.width) * 0.5f;
    const float centerY = sub.offsetY + static_cast<float>(subLvl.height) * 0.5f;
    const Vec2 centerLocal = bodyWarpedLocalPoint(centerX, centerY, mainW, mainH,
                                                  mainSpr.pivotX, mainSpr.pivotY,
                                                  ds, bodyWidthPad, bodyMode);
    const Vec2 delta{centerLocal.x - anchorLocal.x, centerLocal.y - anchorLocal.y};
    if (isWing) {
        const float safeSign = (wingSign < 0.0f) ? -1.0f : 1.0f;
        const Vec2 fallback{safeSign * 0.92f, -0.39f};
        Vec2 axis = normalizeOrFallback(delta, fallback);
        if (axis.x * safeSign < 0.25f) {
            axis = normalizeOrFallback({safeSign * 0.85f, axis.y * 0.5f - 0.15f}, fallback);
        }
        return axis;
    }
    return normalizeOrFallback(delta, {1.0f, 0.25f});
}

struct SpineSample {
    float along = 0.0f;
    float perp = 0.0f;
    float angle = 0.0f;
};

SpineSample sampleSpine(const std::array<float, 5>& spineAlong,
                        const std::array<float, 5>& spinePerp,
                        const std::array<float, 5>& cumAngle,
                        float sNorm) {
    const float f = clampf(sNorm, 0.0f, 1.0f) * 4.0f;
    const int seg = std::clamp(static_cast<int>(std::floor(f)), 0, 3);
    const float t = clampf(f - static_cast<float>(seg), 0.0f, 1.0f);
    return SpineSample{
        lerpf(spineAlong[seg], spineAlong[seg + 1], t),
        lerpf(spinePerp[seg], spinePerp[seg + 1], t),
        lerpf(cumAngle[seg], cumAngle[seg + 1], t)
    };
}

} // namespace

void SpringChain2D::reset() {
    theta.fill(0.0f);
    omega.fill(0.0f);
}

void SpringChain2D::step(float rootImpulse, float breezePhase, float dtRaw,
                         float stiffness, float damping) {
    const float dt = clampf(dtRaw, 0.001f, 0.05f);
    const float baseK = std::max(8.0f, stiffness);
    const float baseC = std::max(1.0f, damping);
    const float drive = clampf(rootImpulse, -2.5f, 2.5f);

    const int substeps = std::max(1, static_cast<int>(std::ceil(dt / 0.004f)));
    const float h = dt / static_cast<float>(substeps);

    for (int stepIdx = 0; stepIdx < substeps; ++stepIdx) {
        std::array<float, 4> nextTheta = theta;
        std::array<float, 4> nextOmega = omega;
        for (size_t i = 0; i < 4; ++i) {
            const float fi = static_cast<float>(i);
            const float nodeK = baseK * (1.0f - fi * 0.14f);
            const float nodeC = baseC * (1.0f - fi * 0.08f);
            const float wave = std::sin(breezePhase - fi * 0.85f) * (0.018f + 0.012f * fi);
            const float parentTarget = (i == 0) ? (drive * 0.24f) : (theta[i - 1] * 0.88f + drive * 0.06f);
            const float target = clampf(parentTarget + wave, -kMaxNodeThetaRad, kMaxNodeThetaRad);
            const float accel = -nodeK * (theta[i] - target) - nodeC * omega[i];
            nextOmega[i] = clampf(omega[i] + accel * h, -kMaxNodeOmega, kMaxNodeOmega);
            nextTheta[i] = clampf(theta[i] + nextOmega[i] * h, -kMaxNodeThetaRad, kMaxNodeThetaRad);
            if (!std::isfinite(nextTheta[i]) || !std::isfinite(nextOmega[i])) {
                nextTheta[i] = 0.0f;
                nextOmega[i] = 0.0f;
            }
        }
        theta = nextTheta;
        omega = nextOmega;
    }
}

float warpBodyVExact(float vIn, float bodyMode) {
    constexpr float kSrcNeck = 0.54f;
    constexpr float kSrcKnee = 0.81f;
    const bool isMini = (bodyMode >= 1.5f);
    const float dstNeck = isMini ? 0.69f : 0.63f;
    const float dstKnee = isMini ? 0.89f : 0.86f;
    const float sHead = vIn * (kSrcNeck / dstNeck);
    const float sTorso = kSrcNeck + (vIn - dstNeck) * ((kSrcKnee - kSrcNeck) / (dstKnee - dstNeck));
    const float sLeg = kSrcKnee + (vIn - dstKnee) * ((1.0f - kSrcKnee) / (1.0f - dstKnee));
    const float b1 = smoothstep(dstNeck - 0.055f, dstNeck + 0.055f, vIn);
    const float b2 = smoothstep(dstKnee - 0.045f, dstKnee + 0.045f, vIn);
    return clampf(lerpf(lerpf(sHead, sTorso, b1), sLeg, b2), 0.0f, 0.9999f);
}

Vec2 bodyWarpedLocalPoint(float srcX, float srcY, float srcW, float srcH,
                          float pivotX, float pivotY, float ds,
                          float bodyWidthPad, float bodyMode) {
    const float safeW = std::max(1.0f, srcW);
    const float safeH = std::max(1.0f, srcH);
    const float dstLeft = -pivotX * ds * bodyWidthPad;
    const float dstTop = -pivotY * ds;
    const float dstW = safeW * ds * bodyWidthPad;
    const float dstH = safeH * ds;
    if (bodyMode <= 0.5f) {
        return {(srcX - pivotX) * ds, (srcY - pivotY) * ds};
    }

    const float vSrc = clampf(srcY / safeH, 0.0f, 0.999f);
    float lo = 0.0f, hi = 1.0f;
    for (int i = 0; i < 10; ++i) {
        const float mid = 0.5f * (lo + hi);
        if (warpBodyVExact(mid, bodyMode) < vSrc) lo = mid;
        else hi = mid;
    }
    const float vDst = 0.5f * (lo + hi);
    const bool isMini = (bodyMode >= 1.5f);
    const float dstNeck = isMini ? 0.69f : 0.63f;
    const float dstKnee = isMini ? 0.89f : 0.86f;
    const float headSx = isMini ? 1.26f : 1.16f;
    const float torsoSx = isMini ? 0.95f : 1.00f;
    const float legSx = isMini ? 0.92f : 0.96f;
    const float cheekBoost = isMini ? 0.045f : 0.032f;
    const float wNeck = smoothstep(dstNeck - 0.07f, dstNeck + 0.07f, vDst);
    const float wKnee = smoothstep(dstKnee - 0.05f, dstKnee + 0.05f, vDst);
    const float cheek = std::sin(clampf((vSrc - 0.34f) / 0.20f, 0.0f, 1.0f) * kPi) * cheekBoost;
    const float rowBodySx = lerpf(lerpf(headSx + cheek, torsoSx, wNeck), legSx, wKnee);
    const float uPivot = clampf(pivotX / safeW, 0.25f, 0.75f);
    const float uSrc = clampf(srcX / safeW, 0.0f, 1.0f);
    const float uDst = uPivot + (uSrc - uPivot) * (rowBodySx / std::max(0.4f, bodyWidthPad));
    return {dstLeft + uDst * dstW, dstTop + vDst * dstH};
}

bool buildDeformedSubLayerMesh(gpu::GpuMesh2DCmd& outCmd,
                               const HumanoidSubLayer& sub,
                               const HumanoidMipSprite& mainSpr,
                               const Mat2D& mainXf,
                               float ds,
                               float bodyWidthPad,
                               float bodyMode,
                               const SpringChain2D& chain,
                               bool isTail,
                               bool isWing,
                               float wingSign,
                               float alpha,
                               float desaturate) {
    outCmd = {};
    if (!sub.valid() || !mainSpr.valid() || sub.colorTexId == 0 || alpha <= 0.002f) {
        return false;
    }

    const auto& subLvl = sub.mips.levels[0];
    const auto& mainLvl = mainSpr.mips.levels[0];
    const float subW = static_cast<float>(subLvl.width);
    const float subH = static_cast<float>(subLvl.height);
    const float mainW = static_cast<float>(std::max(1, mainLvl.width));
    const float mainH = static_cast<float>(std::max(1, mainLvl.height));

    const int cols = isWing ? 5 : 6;
    const int rows = isWing ? 4 : 8;
    const float safeWingSign = (wingSign < 0.0f) ? -1.0f : 1.0f;

    const Vec2 anchorLocal = bodyWarpedLocalPoint(sub.rootX, sub.rootY, mainW, mainH,
                                                  mainSpr.pivotX, mainSpr.pivotY,
                                                  ds, bodyWidthPad, bodyMode);
    const Vec2 axis = chooseChainAxis(sub, mainSpr, ds, bodyWidthPad, bodyMode,
                                      anchorLocal, isTail, isWing, safeWingSign);
    const Vec2 perpAxis{-axis.y, axis.x};

    // Project sub-layer corners onto principal axis to bound parametric length [0..1].
    float maxAlong = 8.0f * std::max(0.1f, ds);
    const float cornersX[2] = {sub.offsetX, sub.offsetX + subW};
    const float cornersY[2] = {sub.offsetY, sub.offsetY + subH};
    for (float cx : cornersX) {
        for (float cy : cornersY) {
            const Vec2 p = bodyWarpedLocalPoint(cx, cy, mainW, mainH,
                                                mainSpr.pivotX, mainSpr.pivotY,
                                                ds, bodyWidthPad, bodyMode);
            const float along = (p.x - anchorLocal.x) * axis.x + (p.y - anchorLocal.y) * axis.y;
            maxAlong = std::max(maxAlong, along);
        }
    }

    const float segLen = maxAlong * 0.25f;
    const float angleGain = isWing ? (safeWingSign * 0.72f) : (isTail ? 0.65f : -0.48f);
    std::array<float, 5> spineAlong{};
    std::array<float, 5> spinePerp{};
    std::array<float, 5> cumAngle{};
    float runningAng = 0.0f;
    for (int k = 0; k < 4; ++k) {
        runningAng = clampf(runningAng + chain.theta[k] * angleGain, -kMaxCumAngleRad, kMaxCumAngleRad);
        cumAngle[k + 1] = runningAng;
        spineAlong[k + 1] = spineAlong[k] + segLen * std::cos(runningAng);
        spinePerp[k + 1] = spinePerp[k] + segLen * std::sin(runningAng);
    }

    const float effScale = std::max(0.001f, std::max(std::hypot(mainXf.a, mainXf.b),
                                                     std::hypot(mainXf.c, mainXf.d)));

    outCmd.colorTexId = sub.colorTexId;
    outCmd.colorPbgra = subLvl.pbgra.data();
    outCmd.colorW = subLvl.width;
    outCmd.colorH = subLvl.height;
    outCmd.layerPass = 0;
    outCmd.alpha = clampf(alpha, 0.0f, 1.0f);
    outCmd.desaturate = clampf(desaturate, 0.0f, 1.0f);
    outCmd.sharpBilinear = 0.0f;
    outCmd.sharpPxPerSrcX = std::max(1.0f, ds * bodyWidthPad * effScale);
    outCmd.sharpPxPerSrcY = std::max(1.0f, ds * effScale);
    outCmd.tintR = 1.0f;
    outCmd.tintG = 1.0f;
    outCmd.tintB = 1.0f;

    outCmd.vertices.reserve(static_cast<size_t>(cols) * static_cast<size_t>(rows));
    outCmd.indices.reserve(static_cast<size_t>(cols - 1) * static_cast<size_t>(rows - 1) * 6u);

    for (int r = 0; r < rows; ++r) {
        const float v = static_cast<float>(r) / static_cast<float>(rows - 1);
        const float srcY = sub.offsetY + v * subH;
        for (int c = 0; c < cols; ++c) {
            const float u = static_cast<float>(c) / static_cast<float>(cols - 1);
            const float srcX = sub.offsetX + u * subW;
            const Vec2 baseLocal = bodyWarpedLocalPoint(srcX, srcY, mainW, mainH,
                                                        mainSpr.pivotX, mainSpr.pivotY,
                                                        ds, bodyWidthPad, bodyMode);
            const float relX = baseLocal.x - anchorLocal.x;
            const float relY = baseLocal.y - anchorLocal.y;
            const float along = relX * axis.x + relY * axis.y;
            const float perp = relX * perpAxis.x + relY * perpAxis.y;

            Vec2 deformedLocal = baseLocal;
            if (along > 0.0f) {
                const float sNorm = clampf(along / maxAlong, 0.0f, 1.0f);
                const SpineSample sp = sampleSpine(spineAlong, spinePerp, cumAngle, sNorm);
                const float cs = std::cos(sp.angle);
                const float sn = std::sin(sp.angle);
                float defAlong = sp.along - perp * sn;
                float defPerp = sp.perp + perp * cs;
                if (!isTail && !isWing) {
                    // Subtle cloth-like curtain billow across the width of flowing back hair.
                    const float ripple = std::sin(u * kPi * 2.0f + sNorm * 2.4f) * chain.theta[2] * 3.8f * ds;
                    defPerp += ripple * sNorm * sNorm;
                }
                deformedLocal.x = anchorLocal.x + axis.x * defAlong + perpAxis.x * defPerp;
                deformedLocal.y = anchorLocal.y + axis.y * defAlong + perpAxis.y * defPerp;
            }

            const Vec2 px = mainXf.transformPoint(deformedLocal);
            outCmd.vertices.push_back(gpu::GpuMesh2DVert{px.x, px.y, u, v});
        }
    }

    for (int r = 0; r < rows - 1; ++r) {
        for (int c = 0; c < cols - 1; ++c) {
            const auto i0 = static_cast<uint16_t>(r * cols + c);
            const auto i1 = static_cast<uint16_t>(i0 + 1);
            const auto i2 = static_cast<uint16_t>(i0 + cols);
            const auto i3 = static_cast<uint16_t>(i2 + 1);
            outCmd.indices.push_back(i0);
            outCmd.indices.push_back(i1);
            outCmd.indices.push_back(i2);
            outCmd.indices.push_back(i1);
            outCmd.indices.push_back(i3);
            outCmd.indices.push_back(i2);
        }
    }

    return !outCmd.vertices.empty() && !outCmd.indices.empty();
}

} // namespace ac
