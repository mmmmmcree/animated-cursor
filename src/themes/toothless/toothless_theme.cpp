#include "toothless_theme.h"

#include "core/wheel_motion.h"

#include <algorithm>
#include <cmath>

namespace ac {

namespace {

constexpr float kDegT = kPi / 180.0f;
constexpr float kHeadScaleT = 0.80f;
constexpr Vec3 kDragonSkullR{27.6f, 19.2f, 22.6f};
constexpr int kTailSegsT = 14;
constexpr float kTailLenT = 62.0f;
constexpr float kTailR0T = 4.8f;
constexpr float kTailR1T = 1.8f;
constexpr float kReachT = 46.0f;
constexpr float kOutlineIsoT = 3.0f;

struct DragonEarSlice {
    float x, y, z, hw, hh, th;
};

DragonEarSlice evalDragonEar(float side, float pitch, float splay, float yNorm) {
    // Authentic chibi Night Fury paddle/teardrop ear-flaps: fuller, swept out & back so silhouette reads clearly
    float prof = std::sin(clampf(yNorm, 0.0f, 1.0f) * kPi * 0.88f + 0.12f);
    float w = lerpf(4.4f, 9.6f, prof);
    float th = lerpf(3.2f, 6.2f, yNorm);
    float len = 28.0f;
    float baseX = 11.5f + (1.0f - yNorm) * 14.5f;
    float baseY = 11.2f + (1.0f - yNorm) * len * 0.54f;
    float baseZ = -3.8f - (1.0f - yNorm) * len * 0.78f;

    float a = -pitch * (1.0f - yNorm);
    float b = -splay * (1.0f - yNorm);
    float rx = baseX - 11.5f, ry = baseY - 10.5f, rz = baseZ + 4.5f;
    float ca = std::cos(a), sa = std::sin(a);
    float y1 = ry * ca - rz * sa, z1 = ry * sa + rz * ca;
    float cb = std::cos(b), sb = std::sin(b);
    float x2 = rx * cb - y1 * sb, y2 = rx * sb + y1 * cb;
    return {side * (11.5f + x2), 10.5f + y2, -4.5f + z1, w * 0.68f, 3.6f, th * 0.65f};
}

inline float dragonTailR(float idx) {
    return lerpf(kTailR0T, kTailR1T, std::pow(idx / static_cast<float>(kTailSegsT), 0.92f));
}

inline std::pair<float, float> quinticBlendWeights(float dur, float t) {
    float u = std::min(1.0f, t / std::max(1e-4f, dur));
    float u3 = u * u * u;
    float u4 = u3 * u;
    float u5 = u4 * u;
    return {1.0f - 10.0f * u3 + 15.0f * u4 - 6.0f * u5,
            (u - 6.0f * u3 + 8.0f * u4 - 3.0f * u5) * dur};
}

struct DragonFacePalette {
    ColorF irisOuter;
    ColorF irisInner;
    ColorF eyeliner;
    ColorF pupil;
    ColorF lid;
    ColorF happyArc;
    ColorF nostril;
    ColorF mouthLine;
    float eyelinerWidth = 0.90f;
    float nostrilAlpha = 0.45f;
    float mouthAlpha = 0.55f;
};

struct AlmondPathSpec {
    float rx = 0.0f;
    float ry = 0.0f;
    float oy = 0.0f;
    float slant = 0.0f;
    bool fierceLid = false;
};

struct DragonEyeParams {
    float side = 1.0f;
    float vis = 1.0f;
    float eyeOpen = 1.0f;
    float eyeHappy = 0.0f;
    float eyeDizzy = 0.0f;
    float pupilSlit = 0.0f;
    float fxPhase = 0.0f;
    bool fierce = false;
    float effectiveScale = 1.0f;
};

DragonFacePalette dragonFacePalette(bool lightFury) {
    if (lightFury) {
        return {
            ColorF::fromHex(0x1D74D0), // irisOuter
            ColorF::fromHex(0x74E0FF), // irisInner
            ColorF::fromHex(0x455D85), // eyeliner
            ColorF::fromHex(0x06070B), // pupil
            ColorF::fromHex(0x6E86AE), // lid
            ColorF::fromHex(0x455D85), // happyArc
            ColorF::fromHex(0x8FA4C6), // nostril
            ColorF::fromHex(0x7A93BA), // mouthLine
            1.15f, 0.55f, 0.65f
        };
    }
    return {
        ColorF::fromHex(0x157F35), // irisOuter
        ColorF::fromHex(0x6EF04A), // irisInner
        ColorF::fromHex(0x07080D), // eyeliner
        ColorF::fromHex(0x06070B), // pupil
        ColorF::fromHex(0x3D4963), // lid
        ColorF::fromHex(0x6EF04A), // happyArc
        ColorF::fromHex(0x364056), // nostril
        ColorF::fromHex(0x3B465E), // mouthLine
        0.90f, 0.45f, 0.55f
    };
}

inline void appendDecalPt(Path2D& path, const SkullDecalPt& pt, int& validCount) {
    if (!pt.ok) return;
    if (validCount++ == 0) path.moveTo({pt.u, pt.v});
    else path.lineTo({pt.u, pt.v});
}

void drawDragonEyeArc(Canvas2D& canvas, const SkullDecalProjector& proj, ColorF color,
                      float baseY, float ampY, float strokeW, float effectiveScale) {
    std::vector<SkullDecalPt> pts;
    pts.reserve(13);
    for (int i = 0; i <= 12; ++i) {
        float u = static_cast<float>(i) / 12.0f;
        pts.push_back(proj.map(lerpf(-6.4f, 6.4f, u), baseY + std::sin(kPi * u) * ampY));
    }
    drawDecalCurve(canvas, pts, false, strokeW, 0.85f / std::max(0.4f, effectiveScale), color);
}

Path2D buildDragonAlmondPath(const SkullDecalProjector& proj, float side, const AlmondPathSpec& spec) {
    Path2D p;
    int valid = 0;
    constexpr int kPts = 28;
    for (int i = 0; i < kPts; ++i) {
        float a = static_cast<float>(i) / static_cast<float>(kPts) * kTau;
        float cx = std::cos(a) * spec.rx;
        float sa = std::sin(a);
        float sy = sa * spec.ry * (0.94f + 0.06f * sa);
        // Subtle fierce lid flatten on the inner-upper edge when pouncing/charging plasma
        if (spec.fierceLid && sa > 0.15f) {
            float innerT = clampf((-cx * side) / std::max(1e-3f, spec.rx), 0.0f, 1.0f);
            sy *= (1.0f - 0.24f * innerT * sa);
        }
        float skew = cx * spec.slant * side;
        appendDecalPt(p, proj.map(cx, spec.oy + sy + skew), valid);
    }
    if (valid >= 4) p.closePath();
    return p;
}

void drawDragonEye(Canvas2D& canvas, const SkullDecalProjector& proj, const DragonFacePalette& pal,
                   const DragonEyeParams& ep) {
    if (ep.eyeDizzy > 0.5f) {
        std::vector<SkullDecalPt> sp;
        sp.reserve(33);
        for (int i = 0; i <= 32; ++i) {
            float u = static_cast<float>(i) / 32.0f;
            float a = u * kTau * 2.1f + ep.fxPhase * kTau * 2.0f * ep.side;
            float r = 6.8f * (0.08f + 0.92f * u);
            sp.push_back(proj.map(std::cos(a) * r * ep.side, std::sin(a) * r));
        }
        drawDecalCurve(canvas, sp, false, 1.85f, 0.85f / std::max(0.4f, ep.effectiveScale),
                       pal.irisInner.withAlpha(ep.vis));
        return;
    }

    if (ep.eyeHappy > 0.35f) {
        drawDragonEyeArc(canvas, proj, pal.happyArc.withAlpha(ep.vis), -1.2f, 3.6f, 2.1f, ep.effectiveScale);
        return;
    }

    if (ep.eyeOpen < 0.35f) {
        drawDragonEyeArc(canvas, proj, pal.lid.withAlpha(ep.vis), 0.8f, -2.1f, 1.85f, ep.effectiveScale);
        return;
    }

    constexpr float kEyeRx = 8.4f;
    constexpr float kEyeRy = 6.1f;
    const float openFactor = lerpf(0.68f, 1.0f, smoothstep(0.35f, 1.0f, clampf(ep.eyeOpen, 0.35f, 1.15f)));
    const float wideBoost = (ep.eyeOpen > 1.0f) ? clampf(1.0f + (ep.eyeOpen - 1.0f) * 0.42f, 1.0f, 1.05f) : 1.0f;
    const float effRy = kEyeRy * openFactor * wideBoost;
    const float slant = ep.fierce ? 0.13f : 0.07f;

    Path2D iris = buildDragonAlmondPath(proj, ep.side, {kEyeRx, effRy, 0.0f, slant, ep.fierce});
    Path2D irisInner = buildDragonAlmondPath(proj, ep.side, {kEyeRx * 0.86f, effRy * 0.78f, -0.50f, slant * 0.8f, false});

    const float slit = clampf(ep.pupilSlit, 0.0f, 1.0f);
    const float prx = lerpf(5.45f, 1.85f, slit);
    const float pry = lerpf(std::min(effRy * 0.82f, 4.95f), effRy * 0.86f, slit);
    Path2D pupil = buildDragonAlmondPath(proj, ep.side, {prx, pry, 0.18f, 0.0f, false});

    if (!iris.empty()) {
        canvas.fillPath(iris, pal.irisOuter.withAlpha(ep.vis));
        canvas.strokePath(iris, pal.eyelinerWidth, pal.eyeliner.withAlpha(ep.vis * 0.88f), true, true);
    }
    if (!irisInner.empty()) canvas.fillPath(irisInner, pal.irisInner.withAlpha(ep.vis));
    if (!pupil.empty()) canvas.fillPath(pupil, pal.pupil.withAlpha(ep.vis));

    // Coherent un-mirrored top-left key catchlight + subtle lower-right glint (same light on both eyes)
    SkullDecalPt sp1 = proj.map(-2.0f, effRy * 0.30f);
    SkullDecalPt sp2 = proj.map(2.1f, -effRy * 0.28f);
    if (sp1.ok) canvas.fillCircle({sp1.u, sp1.v}, 1.80f, ColorF{1, 1, 1, ep.vis * 0.96f});
    if (sp2.ok) canvas.fillCircle({sp2.u, sp2.v}, 0.72f, ColorF{1, 1, 1, ep.vis * 0.82f});
}

void drawDragonMouth(Canvas2D& canvas, const SkullDecalProjector& proj, const DragonFacePalette& pal,
                     float mVis, float mouthOpen, float plasmaGlow, float effectiveScale) {
    if (plasmaGlow > 0.15f) {
        Path2D glow, core;
        int gValid = 0, cValid = 0;
        for (int i = 0; i < 20; ++i) {
            float a = static_cast<float>(i) / 20.0f * kTau;
            appendDecalPt(glow, proj.map(std::cos(a) * 7.8f, 0.8f + std::sin(a) * 4.0f), gValid);
            appendDecalPt(core, proj.map(std::cos(a) * 4.4f, 0.8f + std::sin(a) * 2.2f), cValid);
        }
        if (gValid >= 4) { glow.closePath(); canvas.fillPath(glow, ColorF::fromHex(0x8E52FF, mVis * 0.95f)); }
        if (cValid >= 4) { core.closePath(); canvas.fillPath(core, ColorF::fromHex(0xE6FBFF, mVis)); }
        for (float side : {1.0f, -1.0f}) {
            SkullDecalPt f0 = proj.map(side * 4.4f, 3.2f);
            SkullDecalPt f1 = proj.map(side * 3.5f, 1.0f);
            SkullDecalPt f2 = proj.map(side * 2.6f, 3.4f);
            if (f0.ok && f1.ok && f2.ok) {
                Path2D fg;
                fg.moveTo({f0.u, f0.v});
                fg.lineTo({f1.u, f1.v});
                fg.lineTo({f2.u, f2.v});
                fg.closePath();
                canvas.fillPath(fg, ColorF{1, 1, 1, mVis * 0.92f});
            }
        }
        return;
    }

    if (mouthOpen > 0.2f) {
        // Adorable rounded D-shape open gummy smile
        Path2D mouth, tongue;
        int mValid = 0, tValid = 0;
        for (int i = 0; i <= 10; ++i) {
            float u = static_cast<float>(i) / 10.0f;
            appendDecalPt(mouth, proj.map(lerpf(-7.6f, 7.6f, u), 2.5f - std::sin(kPi * u) * 0.45f), mValid);
        }
        for (int i = 0; i <= 12; ++i) {
            float a = (static_cast<float>(i) / 12.0f) * kPi;
            appendDecalPt(mouth, proj.map(std::cos(a) * 7.6f, 2.5f - std::sin(a) * 4.9f), mValid);
        }
        for (int i = 0; i < 16; ++i) {
            float a = static_cast<float>(i) / 16.0f * kTau;
            appendDecalPt(tongue, proj.map(std::cos(a) * 4.6f, -0.65f + std::sin(a) * 1.65f), tValid);
        }
        if (mValid >= 4) {
            mouth.closePath();
            canvas.fillPath(mouth, ColorF::fromHex(0x8A3347, mVis));
            if (tValid >= 4) { tongue.closePath(); canvas.fillPath(tongue, ColorF::fromHex(0xF0859C, mVis)); }
            canvas.strokePath(mouth, 1.1f, ColorF::fromHex(0x592232, mVis * 0.72f), true, true);
        }
        return;
    }

    // Compact, clean, understated gentle Toothless smile (no dimple slashes)
    std::vector<SkullDecalPt> smile;
    smile.reserve(15);
    for (int i = 0; i <= 14; ++i) {
        float u = static_cast<float>(i) / 14.0f;
        smile.push_back(proj.map(lerpf(-5.6f, 5.6f, u), 1.4f - std::sin(kPi * u) * 1.6f));
    }
    drawDecalCurve(canvas, smile, false, 1.15f, 0.80f / std::max(0.4f, effectiveScale),
                   pal.mouthLine.withAlpha(mVis * pal.mouthAlpha));
}

} // namespace

void ToothlessTheme::packDragonBlend(const DragonPose& p, std::array<float, kDragonBlendFields>& o) {
    o[0] = p.root.x; o[1] = p.root.y; o[2] = p.root.z;
    o[3] = p.yaw;
    o[4] = p.pitch; o[5] = p.roll; o[6] = p.squash;
    o[7] = p.pelvis.x; o[8] = p.pelvis.y; o[9] = p.pelvis.z;
    o[10] = p.chest.x; o[11] = p.chest.y; o[12] = p.chest.z;
    o[13] = p.head.x; o[14] = p.head.y; o[15] = p.head.z;
    o[16] = p.headYaw; o[17] = p.headPitch; o[18] = p.headRoll;
    o[19] = p.earPitch; o[20] = p.earSplay;
    o[21] = p.wingSpread; o[22] = p.wingFlap;
    o[23] = p.legFL.x; o[24] = p.legFL.y; o[25] = p.legFL.z;
    o[26] = p.legFR.x; o[27] = p.legFR.y; o[28] = p.legFR.z;
    o[29] = p.legBL.x; o[30] = p.legBL.y; o[31] = p.legBL.z;
    o[32] = p.legBR.x; o[33] = p.legBR.y; o[34] = p.legBR.z;
    o[35] = p.tailLift; o[36] = p.tailSide; o[37] = p.tailCurlSide; o[38] = p.tailWave;
    o[39] = p.eyeOpen; o[40] = p.eyeHappy; o[41] = p.pupilSlit; o[42] = p.mouthOpen; o[43] = p.shadowScale;
}

void ToothlessTheme::unpackDragonBlend(const std::array<float, kDragonBlendFields>& v, DragonPose& p) {
    p.root = {v[0], v[1], v[2]};
    p.yaw = v[3];
    p.pitch = v[4]; p.roll = v[5]; p.squash = v[6];
    p.pelvis = {v[7], v[8], v[9]};
    p.chest = {v[10], v[11], v[12]};
    p.head = {v[13], v[14], v[15]};
    p.headYaw = v[16]; p.headPitch = v[17]; p.headRoll = v[18];
    p.earPitch = v[19]; p.earSplay = v[20];
    p.wingSpread = clampf(v[21], 0.0f, 1.0f); p.wingFlap = v[22];
    p.legFL = {v[23], v[24], v[25]};
    p.legFR = {v[26], v[27], v[28]};
    p.legBL = {v[29], v[30], v[31]};
    p.legBR = {v[32], v[33], v[34]};
    p.tailLift = v[35]; p.tailSide = v[36]; p.tailCurlSide = v[37]; p.tailWave = v[38];
    p.eyeOpen = clampf(v[39], 0.0f, 1.3f); p.eyeHappy = v[40]; p.pupilSlit = clampf(v[41], 0.0f, 1.0f);
    p.mouthOpen = clampf(v[42], 0.0f, 1.0f); p.shadowScale = clampf(v[43], 0.45f, 1.3f);
}

bool ToothlessTheme::isSlowDragonChannel(size_t idx) {
    return idx == 21 || idx == 22 || (idx >= 35 && idx <= 38);
}

ThemeMetadata ToothlessTheme::metadata() const {
    ThemeMetadata m;
    m.id = "toothless";
    m.displayName = "无牙仔 · 夜煞";
    m.description = "3D 骨架贴纸猫系飞龙：4 翼耳、扇形蝙蝠龙翼、标志性红义尾翼、圆瞳/竖瞳切换、电浆吐息与名场面跳舞";
    m.variants = {
        ThemeVariantInfo{"夜煞 · 无牙仔 (红尾翼)"},
        ThemeVariantInfo{"光煞 · 白夜煞"}
    };
    m.accentColor = ColorF::fromHex(0x55E866);
    m.supportsCornerStripToggle = false;
    return m;
}

bool ToothlessTheme::initialize(const ThemeRuntimeOptions& opts) {
    variantIndex_ = std::clamp(opts.variantIndex, 0, 1);
    scale_ = clampf(opts.scale, 0.25f, 4.5f);
    chaseSpeed_ = clampf(opts.chaseSpeed, 0.40f, 2.50f);
    followMode_ = opts.followMode;
    offset_ = opts.offset;
    return true;
}

void ToothlessTheme::setVariant(int index) {
    variantIndex_ = std::clamp(index, 0, 1);
    wingSpreadSpring_.impulse(4.0f);
}

void ToothlessTheme::setScale(float scale) {
    scale_ = clampf(scale, 0.25f, 4.5f);
}

void ToothlessTheme::onMonitorChanged(const RectI& area, float dpiScale, Vec2 cursorPos) {
    float newDpi = std::max(0.5f, dpiScale);
    bool isMonitorSwitch = initializedPos_ &&
        (area.left != monitorRect_.left || area.top != monitorRect_.top ||
         area.right != monitorRect_.right || area.bottom != monitorRect_.bottom ||
         std::abs(newDpi - dpiScale_) > 0.01f);
    float oldS = scale_ * dpiScale_;
    monitorRect_ = area;
    dpiScale_ = newDpi;
    cursorPos_ = cursorPos;
    float s = std::max(0.25f, scale_ * dpiScale_);
    if (isMonitorSwitch) {
        chase_.onMonitorSwitched(area, dpiScale_);
        if (std::abs(s - oldS) > 1e-4f && s > 1e-4f) {
            float ratio = oldS / s;
            rootXZ_ *= ratio;
            rootVelXZ_ *= ratio;
            for (auto& f : feet_) {
                f.x *= ratio; f.z *= ratio;
                if (f.stepping) {
                    f.stepStartX *= ratio; f.stepStartZ *= ratio;
                    if (f.hasStepTarget) { f.stepTargetX *= ratio; f.stepTargetZ *= ratio; }
                }
            }
        }
        return;
    }
    chase_.reset(cursorPos, area, scale_, dpiScale_, offset_);
    chaseOut_ = chase_.lastOutput();
    yaw_ = chaseOut_.facingYaw3D;
    yawVel_ = 0.0f;
    charWorldPos_ = chaseOut_.position;
    rootXZ_ = {charWorldPos_.x / s, charWorldPos_.y / (s * kRigSE)};
    rootVelXZ_ = {};
    feetInit_ = false;
    poseHistInit_ = false;
    blend_ = {};
    idleQuietSec_ = 0.0f;
    petFocusActive_ = false;
    currentPose_ = evalPose(DragonState::Idle, animTime_, yaw_);
    initializedPos_ = true;
}

void ToothlessTheme::startState(DragonState next, float blendDur) {
    if (state_ == next) return;
    state_ = next;
    blend_ = {true, blendDur, 0.0f, true};
}

void ToothlessTheme::applyPoseBlend(DragonPose& pose, float dt) {
    std::array<float, kDragonBlendFields> cur{};
    packDragonBlend(pose, cur);
    if (!poseHistInit_) {
        prevPose_ = cur;
        prevPrevPose_ = cur;
        blendDelta_.fill(0.0f);
        blendVel_.fill(0.0f);
        poseHistInit_ = true;
        return;
    }
    if (blend_.fresh) {
        blend_.fresh = false;
        const float invPrevDt = 1.0f / std::max(0.004f, lastDt_);
        for (size_t i = 0; i < kDragonBlendFields; ++i) {
            float d = (i == 3 || i == 16) ? angleWrap(prevPose_[i] - cur[i]) : (prevPose_[i] - cur[i]);
            float v = (i == 3 || i == 16) ? angleWrap(prevPose_[i] - prevPrevPose_[i]) : (prevPose_[i] - prevPrevPose_[i]);
            blendDelta_[i] = d;
            blendVel_[i] = clampf(v * invPrevDt, -180.0f, 180.0f);
        }
    }
    if (blend_.active) {
        blend_.t += dt;
        const float maxDur = blend_.dur * 1.6f;
        for (size_t i = 0; i < kDragonBlendFields; ++i) {
            const float dur = isSlowDragonChannel(i) ? maxDur : blend_.dur;
            if (blend_.t < dur) {
                auto [h00, h10] = quinticBlendWeights(dur, blend_.t);
                float off = blendDelta_[i] * h00 + blendVel_[i] * h10;
                cur[i] = (i == 3 || i == 16) ? angleWrap(cur[i] + off) : (cur[i] + off);
            }
        }
        if (blend_.t >= maxDur) {
            blend_.active = false;
        }
    }
    prevPrevPose_ = prevPose_;
    prevPose_ = cur;
    lastDt_ = dt;
    unpackDragonBlend(cur, pose);
}

void ToothlessTheme::updateFootLocks(DragonPose& pose, float dt, bool forceAir, float airH) {
    Vec3* legs[4] = {&pose.legFL, &pose.legFR, &pose.legBL, &pose.legBR};
    float ang = pose.yaw;
    float cy = std::cos(ang), sy = std::sin(ang);
    float rx = rootXZ_.x + pose.root.x;
    float rz = rootXZ_.y + pose.root.z;
    bool stand = (state_ == DragonState::Idle || state_ == DragonState::Sit || state_ == DragonState::Loading);
    bool air = (forceAir || airH > 1.2f || !stand);

    constexpr float kFlatY = 0.612f;
    float sp = std::hypot(rootVelXZ_.x, rootVelXZ_.y * kFlatY) + std::abs(yawVel_) * 20.0f;
    float stepDur = clampf(0.17f - sp * 2e-4f, 0.09f, 0.17f);
    int steppingCount = 0;
    struct Cand { float dist; int idx; };
    std::vector<Cand> cands;

    for (int i = 0; i < 4; ++i) {
        auto& f = feet_[i];
        float bx = rx + legs[i]->x * cy + legs[i]->z * sy;
        float bz = rz - legs[i]->x * sy + legs[i]->z * cy;
        if (!feetInit_) {
            f = {bx, bz, legs[i]->y, bx, bz, legs[i]->y, 0, 0, 0, true, false};
        }
        f.bx = bx; f.bz = bz; f.by = legs[i]->y;
        if (air || legs[i]->y > 0.9f) {
            f.stepping = false;
            f.down = false;
            float decay = std::exp(-dt / (air ? 0.05f : 0.04f));
            f.rx *= decay; f.rz *= decay; f.h *= decay;
        } else if (f.stepping) {
            ++steppingCount;
            f.stepU = std::min(1.0f, f.stepU + dt / f.stepDur);
            float e = smoothstep(0.0f, 1.0f, f.stepU);
            float w = f.hasStepTarget ? (1.0f - smoothstep(0.35f, 0.70f, f.stepU)) : 1.0f;
            float gx = bx + clampf(rootVelXZ_.x * f.stepDur * 0.6f, -14.0f, 14.0f);
            float gz = bz + clampf(rootVelXZ_.y * f.stepDur * 0.6f, -14.0f, 14.0f);
            f.stepTargetX = (w == 1.0f) ? gx : lerpf(f.stepTargetX, gx, w);
            f.stepTargetZ = (w == 1.0f) ? gz : lerpf(f.stepTargetZ, gz, w);
            f.hasStepTarget = true;
            f.rx = lerpf(f.stepStartX, f.stepTargetX, e) - bx;
            f.rz = lerpf(f.stepStartZ, f.stepTargetZ, e) - bz;
            f.h = f.stepH * std::sin(kPi * f.stepU);
            if (f.stepU >= 1.0f) { f.stepping = false; f.down = true; f.h = 0.0f; }
        } else {
            if (f.down) { f.rx = f.x - bx; f.rz = f.z - bz; }
            else f.down = true;
            f.h *= std::exp(-dt / 0.03f);
            cands.push_back({std::hypot(f.rx, f.rz * kFlatY), i});
        }
    }
    feetInit_ = true;

    std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) { return a.dist > b.dist; });
    static const int kPair[4] = {1, 0, 3, 2};
    float thresh = (speed_ < 20.0f && std::abs(yawVel_) < 0.6f) ? 2.2f : 9.0f;
    float maxDist = 17.0f;
    for (const auto& c : cands) {
        if (c.dist > maxDist || (c.dist > thresh && steppingCount < 2 && !feet_[kPair[c.idx]].stepping)) {
            auto& f = feet_[c.idx];
            f.stepping = true;
            f.stepU = 0.0f;
            f.stepDur = (c.dist > maxDist) ? (stepDur * 0.75f) : stepDur;
            f.stepStartX = f.x;
            f.stepStartZ = f.z;
            f.hasStepTarget = false;
            f.stepH = clampf(3.0f + c.dist * 0.35f, 3.0f, 9.0f);
            ++steppingCount;
        }
    }

    for (int i = 0; i < 4; ++i) {
        auto& f = feet_[i];
        float wx = f.bx + f.rx;
        float wz = f.bz + f.rz;
        f.x = wx; f.z = wz; f.y = legs[i]->y + f.h;
        float relX = wx - rx, relZ = wz - rz;
        legs[i]->x = relX * cy - relZ * sy;
        legs[i]->z = relX * sy + relZ * cy;
        legs[i]->y = f.y;
    }
}

void ToothlessTheme::updateInertia(DragonPose& pose, float dt, Vec2 targetXZ) {
    float wTarget = (state_ == DragonState::Idle) ? 1.0f
                  : (state_ == DragonState::Sit || state_ == DragonState::Loading) ? 0.30f
                  : (state_ == DragonState::Walk || state_ == DragonState::FlySprint) ? 0.45f : 0.0f;
    lookW_ = lerpf(lookW_, wTarget, expSmoothing(11.0f, dt));

    float h = dt * 0.25f;
    for (int i = 0; i < 4; ++i) {
        float lv = 1.0f - std::exp(-h / 0.03f);
        lagV_ = lerp2(lagV_, rootVelXZ_, lv);
        lagA_.x += ((lagV_.x - lagT_.x) * 300.0f - lagA_.x * 17.0f) * h;
        lagA_.y += ((lagV_.y - lagT_.y) * 300.0f - lagA_.y * 17.0f) * h;
        lagT_ += lagA_ * h;
        tailSwingV_ += ((clampf(yawVel_, -9.0f, 9.0f) * 0.075f - tailSwingX_) * 210.0f - tailSwingV_ * 13.0f) * h;
        tailSwingX_ += tailSwingV_ * h;
    }

    float cy = std::cos(yaw_), sy = std::sin(yaw_);
    float lx = lagT_.x - lagV_.x, lz = lagT_.y - lagV_.y;
    float fwdLag = 5.5f * std::tanh(((lx * sy + lz * cy) * 0.02f) / 5.5f) * lookW_;
    float sideLag = 3.8f * std::tanh(((lx * cy - lz * sy) * 0.016f) / 3.8f) * lookW_;

    pose.pelvis.z += fwdLag * 0.38f;
    pose.chest.z += fwdLag * 0.78f;
    pose.head.z += fwdLag * 1.25f;
    pose.head.y -= std::abs(fwdLag) * 0.28f;
    pose.headPitch += fwdLag * 0.020f;
    pose.pelvis.x += sideLag * 0.3f;
    pose.chest.x += sideLag * 0.55f;
    pose.head.x += sideLag * 1.0f;
    pose.headRoll -= sideLag * 0.02f;
    pose.earPitch += std::max(0.0f, -fwdLag) * 0.022f;

    float ts = 0.72f * std::tanh(tailSwingX_ / 0.72f) * lookW_;
    pose.tailSide -= ts * 0.55f;
    pose.tailCurlSide -= ts * 1.35f;

    float ax = targetXZ.x - rootXZ_.x;
    float az = targetXZ.y - rootXZ_.y;
    float ad = std::hypot(ax, az);
    float tyaw = 0.0f, tpitch = 0.0f;
    if ((state_ == DragonState::Idle || state_ == DragonState::Sit) && ad > 0.4f * kReachT) {
        float rel = angleWrap(std::atan2(ax, az) - yaw_);
        tyaw = clampf(rel, -0.82f, 0.82f) * (std::abs(rel) > 2.6f ? 0.3f : 1.0f);
        tpitch = -clampf((kReachT - ad) / (kReachT * 1.5f), -0.18f, 0.22f);
    }
    float lk = 1.0f - std::exp(-dt / 0.055f);
    lookYaw_ = lerpf(lookYaw_, tyaw * 0.8f, lk);
    lookPitch_ = lerpf(lookPitch_, tpitch, lk);
    pose.headYaw += lookYaw_ * lookW_;
    pose.headPitch += lookPitch_ * lookW_;
    pose.headRoll -= lookYaw_ * 0.12f * lookW_;
}

void ToothlessTheme::update(const InputSnapshot& input, double dtRaw) {
    float dt = clampf(static_cast<float>(dtRaw), 0.001f, 0.05f);
    animTime_ += dt;
    dpiScale_ = std::max(0.5f, input.dpiScale);
    monitorRect_ = input.monitorRect;
    cursorPos_ = input.cursorPos;

    if (!initializedPos_) onMonitorChanged(monitorRect_, dpiScale_, cursorPos_);

    // Gesture tracking: SoftPet triggers Toothless Dance near the pet spot! HardShake triggers SpinFall!
    double nowMs = animTime_ * 1000.0;
    if (gesture_.add(cursorPos_, nowMs)) {
        auto gr = gesture_.read(nowMs);
        if (gr.kind == GestureKind::HardShake && animTime_ >= gestureCooldown_) {
            activeAction_ = DragonState::SpinFall;
            actionStart_ = animTime_;
            actionUntil_ = animTime_ + 2.4;
            gestureCooldown_ = animTime_ + 2.6;
            idleQuietSec_ = 0.0f;
            petFocusActive_ = false;
        } else if (gr.kind == GestureKind::SoftPet && animTime_ >= gestureCooldown_ && state_ != DragonState::SpinFall) {
            activeAction_ = DragonState::Dance;
            actionStart_ = animTime_;
            actionUntil_ = animTime_ + 2.2;
            gestureCooldown_ = animTime_ + 2.4;
            petFocusScreen_ = chaseOut_.position;
            petFocusActive_ = true;
            idleQuietSec_ = 0.0f;
        }
    }

    if (input.leftClicked || input.middleClicked) {
        activeAction_ = DragonState::PouncePlasma;
        actionStart_ = animTime_;
        actionUntil_ = animTime_ + 0.62;
        idleQuietSec_ = 0.0f;
        petFocusActive_ = false;
        wingSpreadSpring_.impulse(4.0f);
        Vec2 toCur = cursorPos_ - charWorldPos_;
        float tl = std::max(1.0f, length2(toCur));
        particles_.burstPlasma({std::sin(yaw_) * 30.0f * scale_, -30.0f * scale_}, toCur / tl, 10, 130.0f * scale_, 5.5f * scale_);
    } else if (input.rightClicked) {
        activeAction_ = DragonState::Dance;
        actionStart_ = animTime_;
        actionUntil_ = animTime_ + 2.2;
        idleQuietSec_ = 0.0f;
    }
    const WheelDominantAxis wheelAxis = resolveWheelAxis(input.effectiveWheelY(), input.effectiveWheelX());
    if (wheelAxis == WheelDominantAxis::Vertical) {
        twirlDrive_.reset();
        flipDrive_.impulse(somersaultDeltaFromWheelY(input.effectiveWheelY()), 9.8f, 0.22f);
        activeAction_ = DragonState::BarrelRoll;
        actionStart_ = animTime_;
        actionUntil_ = animTime_ + 0.85;
        idleQuietSec_ = 0.0f;
    } else if (wheelAxis == WheelDominantAxis::Horizontal) {
        flipDrive_.reset();
        twirlDrive_.impulse(input.effectiveWheelX(), 10.6f, 0.22f);
        activeAction_ = DragonState::WheelSpin;
        actionStart_ = animTime_;
        actionUntil_ = animTime_ + 0.85;
        idleQuietSec_ = 0.0f;
    }
    if (input.shakeTriggered) {
        activeAction_ = DragonState::SpinFall;
        actionStart_ = animTime_;
        actionUntil_ = animTime_ + 2.4;
        idleQuietSec_ = 0.0f;
        petFocusActive_ = false;
    }

    flipDrive_.step(dt);
    twirlDrive_.step(dt);
    if (activeAction_ == DragonState::BarrelRoll) {
        actionUntil_ = flipDrive_.isActive() ? (animTime_ + 0.12) : animTime_;
    } else if (activeAction_ == DragonState::WheelSpin) {
        actionUntil_ = twirlDrive_.isActive() ? (animTime_ + 0.12) : animTime_;
    }

    bool actionActive = (animTime_ < actionUntil_);
    if (!actionActive) petFocusActive_ = false;
    bool loading = (input.semanticCursor == CursorSemantic::Wait);
    bool moved = (length2(input.delta) > 3.5f * dpiScale_ || input.speed > 55.0f * dpiScale_);

    if (moved || input.dragging || actionActive) {
        idleQuietSec_ = 0.0f;
    } else if (chaseOut_.atHome) {
        idleQuietSec_ += dt;
    }

    const bool wasAsleep = (state_ == DragonState::Sleep);
    const bool wakeFromMove = wasAsleep && (moved || input.dragging || actionActive);
    if (wakeFromMove) {
        wakeTimer_ = 0.34f;
    } else if (wakeTimer_ > 0.0f) {
        wakeTimer_ = std::max(0.0f, wakeTimer_ - dt);
    }

    bool sleepingOrSitting = (!moved && !input.dragging && !actionActive &&
                              chaseOut_.atHome && (wasAsleep || idleQuietSec_ >= 1.2f));
    bool lockMove = (actionActive && (activeAction_ == DragonState::SpinFall ||
                                      activeAction_ == DragonState::BarrelRoll ||
                                      activeAction_ == DragonState::WheelSpin)) ||
                    sleepingOrSitting;

    ChaseInput cin{};
    cin.cursorPos = cursorPos_;
    cin.cursorDelta = input.delta;
    cin.cursorSpeed = input.speed;
    cin.quietSeconds = idleQuietSec_;
    cin.monitorRect = monitorRect_;
    cin.scale = scale_;
    cin.dpiScale = dpiScale_;
    cin.speedScale = chaseSpeed_;
    cin.userOffset = offset_;
    cin.movementLocked = lockMove;
    cin.dragging = input.dragging;
    cin.directFollow = (followMode_ == FollowMode::Direct);
    cin.allowPounce = (!input.dragging && !actionActive);
    if (petFocusActive_ && activeAction_ == DragonState::Dance && !input.dragging) {
        cin.hasOverrideTarget = true;
        cin.overrideTarget = petFocusScreen_;
    }
    chaseOut_ = chase_.step(cin, dt);

    const float sPx = std::max(0.25f, scale_ * dpiScale_);
    Vec2 prevRootXZ = rootXZ_;
    charWorldPos_ = chaseOut_.position;
    rootXZ_ = {charWorldPos_.x / sPx, charWorldPos_.y / (sPx * kRigSE)};
    rootVelXZ_ = (rootXZ_ - prevRootXZ) / dt;
    speed_ = chaseOut_.speed;
    stridePhase_ = chaseOut_.stridePhase;

    DragonState nextState = DragonState::Idle;
    if (input.dragging) nextState = DragonState::DragOrb;
    else if (actionActive) nextState = activeAction_;
    else if (wakeTimer_ > 0.0f) nextState = DragonState::Wake;
    else if (chaseOut_.state == ChaseState::PouncePrep) nextState = DragonState::PouncePrep;
    else if (chaseOut_.state == ChaseState::PounceAir) nextState = DragonState::PounceAir;
    else if (chaseOut_.state == ChaseState::PounceLand) nextState = DragonState::PounceLand;
    else if (chaseOut_.state == ChaseState::SkidTurn) nextState = DragonState::SkidTurn;
    else if (chaseOut_.state == ChaseState::AccelerateRun) nextState = (chaseOut_.speedNorm > 0.58f) ? DragonState::FlySprint : DragonState::Walk;
    else if (chaseOut_.state == ChaseState::Walk) nextState = DragonState::Walk;
    else if (wasAsleep && !moved && !input.dragging) nextState = DragonState::Sleep;
    else if (chaseOut_.atHome && idleQuietSec_ >= 3.2f) nextState = DragonState::Sleep;
    else if (loading && speed_ < 40.0f && chaseOut_.atHome) nextState = DragonState::Loading;
    else if (chaseOut_.atHome && idleQuietSec_ >= 1.2f) nextState = DragonState::Sit;
    else nextState = DragonState::Idle;

    if (nextState != state_) {
        float blendDur = (nextState == DragonState::Sleep) ? 0.28f
                       : (nextState == DragonState::Sit) ? 0.22f
                       : (nextState == DragonState::Wake) ? 0.14f
                       : (nextState == DragonState::PouncePrep || nextState == DragonState::PounceAir) ? 0.08f
                       : 0.16f;
        startState(nextState, blendDur);
    }

    if (state_ == DragonState::Dance) {
        float err = angleWrap(0.0f - yaw_);
        yawVel_ = clampf(yawVel_ + (220.0f * err - 26.0f * yawVel_) * dt, -12.0f, 12.0f);
        yaw_ = angleWrap(yaw_ + yawVel_ * dt);
    } else {
        yaw_ = chaseOut_.facingYaw3D;
        yawVel_ = chaseOut_.yawVel3D;
    }

    float wingTgt = 0.08f;
    if (state_ == DragonState::FlySprint || state_ == DragonState::DragOrb ||
        state_ == DragonState::BarrelRoll || state_ == DragonState::PounceAir) wingTgt = 1.0f;
    else if (state_ == DragonState::Dance) wingTgt = 0.92f;
    else if (state_ == DragonState::WheelSpin) wingTgt = 0.85f;
    else if (state_ == DragonState::SkidTurn) wingTgt = 0.78f;
    else if (state_ == DragonState::PouncePlasma) wingTgt = 0.65f;
    else if (state_ == DragonState::SpinFall) wingTgt = 0.55f;
    else if (state_ == DragonState::PounceLand) wingTgt = 0.48f;
    else if (state_ == DragonState::PouncePrep) wingTgt = 0.22f;
    wingSpreadSpring_.step(wingTgt, dt);

    float flapRate = (state_ == DragonState::Dance) ? 13.0f
                   : (state_ == DragonState::FlySprint || state_ == DragonState::PounceAir) ? 16.0f : 8.0f;
    if (wingSpreadSpring_.value > 0.16f) {
        wingFlapPhase_ = std::fmod(wingFlapPhase_ + dt * flapRate, kTau);
    }

    float earTgt = 0.15f;
    if (state_ == DragonState::FlySprint || state_ == DragonState::PouncePlasma ||
        state_ == DragonState::PouncePrep || state_ == DragonState::PounceAir) earTgt = -0.35f;
    else if (state_ == DragonState::Dance) earTgt = 0.45f;
    else if (state_ == DragonState::Sleep) earTgt = -0.25f;
    earPerkSpring_.step(earTgt, dt);

    float slitTgt = (state_ == DragonState::PouncePlasma || state_ == DragonState::DragOrb ||
                     state_ == DragonState::PouncePrep || state_ == DragonState::PounceAir) ? 1.0f : 0.0f;
    pupilSlitSpring_.step(slitTgt, dt);

    blinkTimer_ -= dt;
    if (blinkTimer_ < -0.14f) blinkTimer_ = 2.8f + std::fmod(animTime_ * 1.4f, 2.4f);

    if (loading) spinPhase_ = std::fmod(spinPhase_ + dt * 1.25f, 1.0f);

    if (state_ == DragonState::Sleep && animTime_ >= nextSleepSmoke_) {
        particles_.spawnSmokePuff({20.0f * scale_ * std::sin(yaw_), -32.0f * scale_},
                                  {18.0f * scale_ * std::sin(yaw_), -24.0f * scale_},
                                  4.8f * scale_, ColorF{0.58f, 0.58f, 0.72f, 0.52f});
        nextSleepSmoke_ = animTime_ + 1.2;
    }

    // Plasma orb prop (zero-occlusion bottom-right with hysteresis & clean velocity on drag start)
    if (input.dragging) {
        bool wasDragging = orbDragging_;
        orbActive_ = true;
        orbDragging_ = true;
        Vec2 prev = orbPos_;
        orbPos_ = computeDragPropPos(input.cursorPos, monitorRect_, scale_, dpiScale_, 26.0f, &orbFlipX_, &orbFlipY_);
        if (wasDragging) {
            orbVel_ = lerp2(orbVel_, (orbPos_ - prev) / std::max(0.004f, dt), 0.36f);
            orbVel_.x = clampf(orbVel_.x, -1200.0f * dpiScale_, 1200.0f * dpiScale_);
            orbVel_.y = clampf(orbVel_.y, -1200.0f * dpiScale_, 1200.0f * dpiScale_);
        } else {
            orbVel_ = {};
        }
        orbAlpha_ = 1.0f;
    } else if (orbDragging_) {
        orbDragging_ = false;
        orbReleaseTime_ = animTime_;
    } else if (orbActive_) {
        double elapsed = animTime_ - orbReleaseTime_;
        if (elapsed > 0.85) orbActive_ = false;
        else {
            orbVel_ *= std::exp(-3.4f * dt);
            orbPos_ += orbVel_ * dt;
            orbAlpha_ = 1.0f - smoothstep(0.35f, 0.85f, static_cast<float>(elapsed));
        }
    }

    // Build Cat-grade blended, foot-locked, inertia-coupled pose for live rendering.
    DragonPose livePose = evalPose(state_, animTime_, yaw_,
                                   chaseOut_.stateProgress, chaseOut_.airHeight,
                                   chaseOut_.shadowScale, chaseOut_.shadowAlpha);
    applyPoseBlend(livePose, dt);
    updateInertia(livePose, dt, {cursorPos_.x / sPx, cursorPos_.y / (sPx * kRigSE)});
    bool forceAir = (state_ == DragonState::FlySprint || state_ == DragonState::PounceAir ||
                     state_ == DragonState::DragOrb || state_ == DragonState::BarrelRoll ||
                     state_ == DragonState::WheelSpin || state_ == DragonState::Dance ||
                     state_ == DragonState::SpinFall || state_ == DragonState::Sleep);
    updateFootLocks(livePose, dt, forceAir, chaseOut_.airHeight);
    currentPose_ = livePose;

    particles_.update(dt);
}

double ToothlessTheme::recommendedHz(int maxFps) const {
    if (state_ == DragonState::Sleep && !orbActive_ && !flipDrive_.isActive() &&
        !twirlDrive_.isActive() && !blend_.active) {
        return 15.0;
    }
    if (orbActive_ || particles_.hasAlive() || speed_ > 25.0f * dpiScale_ ||
        flipDrive_.isActive() || twirlDrive_.isActive() || blend_.active ||
        state_ == DragonState::PouncePlasma || state_ == DragonState::Dance ||
        state_ == DragonState::BarrelRoll || state_ == DragonState::WheelSpin ||
        state_ == DragonState::SpinFall || state_ == DragonState::Wake) {
        return static_cast<double>(std::min(maxFps, 120));
    }
    return std::min(maxFps, 45);
}

LayerRequest ToothlessTheme::characterLayerRequest() const {
    LayerRequest req{};
    req.visible = initializedPos_;
    int side = std::max(256, static_cast<int>(std::ceil(320.0f * scale_)));
    req.width = side;
    req.height = side;
    req.screenX = static_cast<int>(std::round(charWorldPos_.x - (side * 0.50f) * dpiScale_));
    req.screenY = static_cast<int>(std::round(charWorldPos_.y - (side * 0.76f) * dpiScale_));
    req.alpha = 255;
    return req;
}

ToothlessTheme::DragonPose ToothlessTheme::evalPose(DragonState st, float t, float yawRad,
                                                    float locoProg, float airH, float shScale, float shAlpha,
                                                    double actionStartOverride) const {
    const double effActionStart = (actionStartOverride >= 0.0) ? actionStartOverride : actionStart_;
    DragonPose p;
    p.yaw = yawRad;
    p.earPitch = earPerkSpring_.value;
    p.wingSpread = wingSpreadSpring_.value;
    p.pupilSlit = pupilSlitSpring_.value;
    p.tailPhase = t * 2.8f;
    p.fxPhase = std::fmod(t * 0.35f, 1.0f);

    float breath = 0.5f - 0.5f * std::cos(t * 3.1f);
    p.chest.y += breath * 1.1f;
    p.head.y += breath * 1.3f;
    p.eyeOpen = (blinkTimer_ < 0.0f && st != DragonState::PouncePlasma && st != DragonState::SpinFall) ? 0.08f : 1.0f;

    switch (st) {
    case DragonState::Idle:
        p.tailSide = 0.58f + 0.16f * std::sin(t * 1.8f);
        p.tailCurlSide = -0.78f + 0.30f * std::sin(t * 1.8f - 0.5f);
        p.tailLift = 0.24f;
        break;
    case DragonState::Walk: {
        float w = stridePhase_;
        p.legBL.z = -17.0f + std::sin(w) * 14.0f; p.legBL.y = std::max(0.0f, std::cos(w)) * 8.0f;
        p.legFR.z =  17.0f + std::sin(w) * 14.0f; p.legFR.y = std::max(0.0f, std::cos(w)) * 8.0f;
        p.legBR.z = -17.0f - std::sin(w) * 14.0f; p.legBR.y = std::max(0.0f, -std::cos(w)) * 8.0f;
        p.legFL.z =  17.0f - std::sin(w) * 14.0f; p.legFL.y = std::max(0.0f, -std::cos(w)) * 8.0f;
        p.head.y += std::abs(std::sin(w)) * 2.0f;
        p.tailLift = 0.18f;
        p.tailSide = 0.26f * std::sin(w);
        p.tailCurlSide = -0.75f + 0.42f * std::sin(w - 0.4f);
        break;
    }
    case DragonState::FlySprint: {
        float fl = wingFlapPhase_;
        p.wingSpread = 1.0f;
        p.wingFlap = std::sin(fl) * 0.32f;
        p.root.y = 14.0f + std::sin(fl - 0.6f) * 5.0f;
        p.shadowScale = 0.80f - 0.08f * std::sin(fl - 0.6f);
        p.shadowAlpha = 0.65f;
        p.headPitch = 0.14f;
        p.earPitch = -0.18f;
        float legKick = std::sin(fl) * 5.0f;
        p.legFL = {12.0f, 3.5f + std::max(0.0f, legKick * 0.5f), 2.0f + legKick * 0.7f};
        p.legFR = {-12.0f, 3.5f + std::max(0.0f, -legKick * 0.5f), 2.0f - legKick * 0.7f};
        p.legBL = {12.0f, 5.0f + std::max(0.0f, -legKick * 0.4f), -26.0f - legKick * 0.5f};
        p.legBR = {-12.0f, 5.0f + std::max(0.0f, legKick * 0.4f), -26.0f + legKick * 0.5f};
        p.tailLift = -0.02f;
        p.tailWave = 0.28f;
        p.tailCurlSide = -0.45f;
        p.tailPhase = -fl * 1.2f;
        break;
    }
    case DragonState::Sit:
        p.pelvis = {0, 14, -7};
        p.chest = {0, 30, 5};
        p.head = {0, 55, 13};
        p.headYaw = 0.28f;
        p.headRoll = 0.12f;
        p.legFL = {8.5f, 0, 19}; p.legFR = {-8.5f, 0, 19};
        p.legBL = {16.5f, 0, 6}; p.legBR = {-16.5f, 0, 6};
        p.tailLift = 0.0f;
        p.tailSide = 2.05f;
        p.tailCurlSide = -2.25f;
        break;
    case DragonState::Loading:
        p.pelvis = {0, 14, -7};
        p.chest = {0, 30, 5};
        p.head = {0, 55, 13};
        p.headRoll = 0.16f * std::sin(t * 2.2f);
        p.legFL = {8.5f, 0, 19}; p.legFR = {-8.5f, 0, 19};
        p.legBL = {16.5f, 0, 6}; p.legBR = {-16.5f, 0, 6};
        p.tailLift = 0.0f; p.tailSide = 1.9f; p.tailCurlSide = -1.6f;
        p.spinAlpha = 1.0f;
        p.spinPhase = spinPhase_;
        break;
    case DragonState::Sleep:
        p.pelvis = {6, 12, -14};
        p.chest = {-2, 12, 5};
        p.head = {5, 14, 21};
        p.headYaw = 0.78f; p.headRoll = 0.22f; p.headPitch = 0.15f;
        p.legFL = {13, 0, 9}; p.legFR = {-4, 0, 16};
        p.legBL = {17, 0, 1}; p.legBR = {-9, 0, -10};
        p.tailLift = -0.14f; p.tailSide = 1.45f; p.tailCurlSide = 2.4f;
        p.eyeOpen = 0.0f;
        p.wingSpread = 0.04f;
        p.zzz = 1.0f;
        p.fxPhase = std::fmod(t / 3.6f, 1.0f);
        p.shadowScale = 1.06f;
        break;
    case DragonState::Wake: {
        float u = clampf(1.0f - wakeTimer_ / 0.34f, 0.0f, 1.0f);
        float stretch = std::sin(u * kPi);
        p.pelvis = {0, 20.0f + 5.0f * stretch, -16.0f};
        p.chest = {0, 22.0f - 4.0f * stretch, 14.0f};
        p.head = {0, 40.0f + 5.0f * stretch, 24.0f};
        p.earPitch = lerpf(-0.25f, 0.28f, u);
        p.wingSpread = 0.08f + 0.38f * stretch;
        p.wingFlap = 0.14f * stretch;
        p.eyeOpen = smoothstep(0.15f, 0.65f, u);
        p.tailLift = lerpf(0.0f, 0.32f, stretch);
        break;
    }
    case DragonState::PouncePlasma: {
        float u = clampf(static_cast<float>((t - effActionStart) / 0.62), 0.0f, 1.0f);
        float lunge = std::sin(kPi * u);
        p.wingSpread = 0.72f;
        p.wingFlap = 0.25f * lunge;
        p.chest = {0, 21.0f - 2.0f * lunge, 17.0f + 5.0f * lunge};
        p.head = {0, 38.0f, 27.0f + 5.0f * lunge};
        p.headPitch = 0.12f;
        p.earPitch = -0.4f;
        p.pupilSlit = 1.0f;
        p.mouthOpen = lunge;
        p.plasmaGlow = lunge;
        p.legFL = {12, 12 * lunge, 32};
        p.legFR = {-12, 12 * lunge, 32};
        p.impact = (u > 0.25f) ? (1.0f - smoothstep(0.25f, 0.9f, u)) : 0.0f;
        break;
    }
    case DragonState::Dance: {
        // Iconic viral Toothless Dance!! Upright hopping, side-to-side sway, flapping wings & paws!
        float beat = t * 11.5f;
        float sway = std::sin(beat * 0.5f);
        float hop = std::abs(std::sin(beat));
        p.yaw = 0.0f;
        p.pelvis = {sway * 3.0f, 18.0f + hop * 6.0f, -6.0f};
        p.chest = {-sway * 3.0f, 40.0f + hop * 7.0f, 2.0f};
        p.head = {sway * 5.0f, 64.0f + hop * 8.0f, 5.0f};
        p.headRoll = -sway * 0.28f;
        p.headPitch = -0.10f;
        p.earPitch = 0.35f;
        p.earSplay = 0.48f;
        p.wingSpread = 0.95f;
        p.wingFlap = std::sin(beat) * 0.52f;
        p.legFL = {22.0f, 36.0f + std::sin(beat) * 14.0f, 16.0f};
        p.legFR = {-22.0f, 36.0f - std::sin(beat) * 14.0f, 16.0f};
        p.legBL = {13.0f, hop * 4.0f, 4.0f};
        p.legBR = {-13.0f, hop * 4.0f, 4.0f};
        p.tailLift = -0.05f;
        p.tailSide = sway * 0.55f;
        p.tailCurlSide = -sway * 0.95f;
        p.eyeHappy = 0.0f;
        p.eyeOpen = 1.12f;
        p.pupilSlit = 0.0f;
        p.mouthOpen = 0.72f;
        p.notes = 1.0f;
        p.hearts = 0.75f;
        p.fxPhase = std::fmod(t * 0.55f, 1.0f);
        p.shadowScale = 1.0f - hop * 0.14f;
        break;
    }
    case DragonState::DragOrb:
        p.wingSpread = 1.0f;
        p.wingFlap = std::sin(wingFlapPhase_) * 0.35f;
        p.root.y = 10.0f + std::sin(wingFlapPhase_ - 0.5f) * 3.0f;
        p.pupilSlit = 1.0f;
        p.plasmaGlow = 0.75f;
        p.mouthOpen = 0.25f;
        p.shadowScale = 0.86f;
        break;
    case DragonState::BarrelRoll: {
        const float arc = flipDrive_.hopArc();
        p.pitch = flipDrive_.angle;
        p.wingSpread = 0.92f;
        p.wingFlap = 0.25f * std::sin(flipDrive_.angle);
        p.root.y = 10.0f + 26.0f * arc;
        p.shadowScale = 1.0f - 0.26f * arc;
        p.shadowAlpha = 1.0f - 0.30f * arc;
        break;
    }
    case DragonState::WheelSpin: {
        const float arc = twirlDrive_.hopArc();
        p.yaw += twirlDrive_.angle;
        p.roll = -twirlDrive_.dir * 0.24f * arc;
        p.root.y = 10.0f * arc;
        p.wingSpread = 0.85f;
        p.wingFlap = 0.22f * std::sin(twirlDrive_.angle);
        p.tailSide = -twirlDrive_.dir * 0.55f * arc;
        break;
    }
    case DragonState::SpinFall: {
        float u = clampf(static_cast<float>((t - effActionStart) / 2.4), 0.0f, 1.0f);
        p.yaw += u * kTau * 2.5f * (1.0f - smoothstep(0.35f, 0.55f, u));
        float flop = smoothstep(0.45f, 0.60f, u) * (1.0f - smoothstep(0.84f, 0.96f, u));
        p.roll = flop * 155.0f * kDegT;
        p.root.y = flop * 13.0f;
        p.wingSpread = 0.62f;
        p.eyeDizzy = 1.0f;
        p.stars = flop;
        p.fxPhase = std::fmod(t * 0.9f, 1.0f);
        break;
    }
    case DragonState::PouncePrep: {
        float e = smoothstep(0.0f, 1.0f, locoProg);
        p.squash = lerpf(1.0f, 0.86f, e);
        p.pelvis = {std::sin(locoProg * 18.0f) * 1.4f * e, 26.0f, -15.0f};
        p.chest = {0.0f, 19.0f, 11.0f};
        p.head = {0.0f, 35.0f, 22.0f};
        p.headPitch = 0.14f;
        p.wingSpread = 0.22f;
        p.earPitch = -0.35f;
        p.pupilSlit = 0.85f;
        p.legFL = {11.0f, 0.0f, 14.0f}; p.legFR = {-11.0f, 0.0f, 14.0f};
        p.legBL = {11.0f, 0.0f, -19.0f}; p.legBR = {-11.0f, 0.0f, -19.0f};
        p.tailLift = 0.06f;
        p.tailSide = 0.22f * std::sin(locoProg * 16.0f);
        p.shadowScale = lerpf(1.0f, 1.08f, e);
        break;
    }
    case DragonState::PounceAir: {
        // Winged swoop-pounce!
        float u = clampf(locoProg, 0.0f, 1.0f);
        p.wingSpread = 1.0f;
        p.wingFlap = std::sin(u * kPi * 1.4f) * 0.45f;
        p.root.y = (airH >= 0.0f) ? (airH / std::max(0.1f, scale_)) : 46.0f;
        p.pitch = lerpf(-0.22f, 0.18f, smoothstep(0.0f, 1.0f, u));
        p.earPitch = -0.38f;
        p.pupilSlit = 0.90f;
        p.legFL = {10.0f, 10.0f, 30.0f}; p.legFR = {-10.0f, 10.0f, 30.0f};
        p.legBL = {10.5f, 4.0f, -28.0f}; p.legBR = {-10.5f, 4.0f, -28.0f};
        p.tailLift = -0.04f;
        p.tailWave = 0.12f;
        p.tailCurlSide = 0.0f;
        p.shadowScale = (shScale >= 0.0f) ? shScale : 0.66f;
        p.shadowAlpha = (shAlpha >= 0.0f) ? shAlpha : 0.55f;
        break;
    }
    case DragonState::PounceLand: {
        float rec = smoothstep(0.25f, 1.0f, locoProg);
        p.squash = lerpf(0.78f, 1.0f, rec);
        p.wingSpread = lerpf(0.55f, 0.25f, rec);
        p.wingFlap = -0.18f * (1.0f - rec);
        p.chest = {0.0f, lerpf(21.0f, 25.0f, rec), lerpf(16.0f, 13.0f, rec)};
        p.head = {0.0f, lerpf(38.0f, 44.0f, rec), 24.0f};
        p.headPitch = 0.12f * (1.0f - rec);
        p.legFL = {11.0f, 0.0f, lerpf(22.0f, 17.0f, rec)}; p.legFR = {-11.0f, 0.0f, lerpf(22.0f, 17.0f, rec)};
        p.impact = (locoProg < 0.45f) ? ((1.0f - locoProg / 0.45f) * 0.68f) : 0.0f;
        p.shadowScale = lerpf(1.12f, 1.0f, rec);
        break;
    }
    case DragonState::SkidTurn: {
        p.wingSpread = 0.78f;
        p.wingFlap = 0.18f;
        p.pitch = -0.18f;
        p.chest = {0.0f, 27.0f, 10.0f};
        p.legFL = {11.0f, 0.0f, 23.0f}; p.legFR = {-11.0f, 0.0f, 23.0f};
        p.earPitch = -0.25f;
        break;
    }
    }
    return p;
}

void ToothlessTheme::solveDragon(const DragonPose& pose, SolvedDragon& out) const {
    float sq = clampf(pose.squash, 0.45f, 1.8f);
    float kx = 1.0f / std::sqrt(sq);
    float cy = std::cos(pose.yaw), sy = std::sin(pose.yaw);
    float cp = std::cos(pose.pitch), sp = std::sin(pose.pitch);
    float cr = std::cos(pose.roll), sr = std::sin(pose.roll);
    auto rotR = [&](Vec3 v) -> Vec3 {
        float x1 = v.x * cr - v.y * sr, y1 = v.x * sr + v.y * cr;
        float y2 = y1 * cp - v.z * sp, z2 = y1 * sp + v.z * cp;
        return {x1 * cy + z2 * sy, y2, -x1 * sy + z2 * cy};
    };
    out.bx = rotR({1, 0, 0}); out.by = rotR({0, 1, 0}); out.bz = rotR({0, 0, 1});
    out.kx = kx; out.sq = sq;
    out.root = pose.root;

    auto pt = [&](Vec3 v) -> Vec3 {
        Vec3 r = rotR({v.x * kx, v.y * sq - 18.0f, v.z * kx});
        return {r.x + pose.root.x, r.y + 18.0f + pose.root.y, r.z + pose.root.z};
    };
    Vec3 spineDiff = pose.chest - pose.pelvis;
    Vec3 spineU = norm3(spineDiff, {0, 0, 1});
    float up = smoothstep(0.05f, 0.85f, spineU.y);
    Vec3 fwd = norm3({spineDiff.x, 0.0f, std::max(spineDiff.z, -6.0f) + 9.0f + 6.0f * up}, {0, 0, 1});
    Vec3 sideAx{fwd.z, 0, -fwd.x};
    Vec3 back = norm3(Vec3{-fwd.x * up, 1.0f - up, -fwd.z * up} - spineU * dot3(Vec3{-fwd.x * up, 1.0f - up, -fwd.z * up}, spineU), {0, 1, 0});

    out.pelvis = pt(pose.pelvis);
    out.chest = pt(pose.chest);
    out.mid = pt(lerp3(pose.pelvis, pose.chest, 0.5f) + back * 2.5f);
    out.neckCtl = pt(pose.chest + spineU * 7.0f);
    out.back = rotR(back);
    out.up = up;

    float chy = std::cos(pose.headYaw), shy = std::sin(pose.headYaw);
    float chp = std::cos(pose.headPitch), shp = std::sin(pose.headPitch);
    float chr = std::cos(pose.headRoll), shr = std::sin(pose.headRoll);
    auto rotH = [&](Vec3 v) -> Vec3 {
        float x1 = v.x * chr - v.y * shr, y1 = v.x * shr + v.y * chr;
        float y2 = y1 * chp - v.z * shp, z2 = y1 * shp + v.z * chp;
        return {x1 * chy + z2 * shy, y2, -x1 * shy + z2 * chy};
    };
    out.hx = rotR(rotH({kHeadScaleT, 0, 0}));
    out.hy = rotR(rotH({0, kHeadScaleT, 0}));
    out.hz = rotR(rotH({0, 0, kHeadScaleT}));
    out.head = pt(lerp3(pose.chest, pose.head, 0.86f));

    const Vec3 targets[4] = {pose.legFL, pose.legFR, pose.legBL, pose.legBR};
    for (int i = 0; i < 4; ++i) {
        bool front = (i < 2);
        float side = (i % 2 == 0) ? 1.0f : -1.0f;
        Vec3 base = front ? pose.chest : pose.pelvis;
        Vec3 hipL = base + sideAx * (side * (front ? 9.5f : 10.2f)) + Vec3{0, -5.0f, 0};
        Vec3 tgt{targets[i].x, targets[i].y + 4.4f, targets[i].z};
        Vec3 diff = norm3(tgt - hipL, {0, -1, 0});
        Vec3 pole = cross3(diff, sideAx) * (front ? -1.0f : 1.0f) + sideAx * (0.28f * side);
        IK2BoneResult ik = solve2BoneIK(hipL, tgt, 10.5f, 10.5f, pole);
        Vec3 dir = norm3(fwd * 0.7f + Vec3{0.1f * side, 0, 0.6f}, {0, 0, 1});
        out.legHip[i] = pt(hipL);
        out.legKnee[i] = pt(ik.knee);
        out.legPaw[i] = pt(ik.paw);
        out.legFoot[i] = pt(ik.paw + dir * 2.0f);
        out.legDir[i] = dir;
    }

    // 14-segment ground-colliding dragon tail
    float seg = kTailLenT / static_cast<float>(kTailSegsT);
    Vec3 td = norm3(rotR(rotateAroundAxis3({-fwd.x * std::cos(pose.tailLift), std::sin(pose.tailLift), -fwd.z * std::cos(pose.tailLift)}, {0, 1, 0}, -pose.tailSide)));
    Vec3 tu = norm3(rotR(rotateAroundAxis3({fwd.x * std::sin(pose.tailLift), std::cos(pose.tailLift), fwd.z * std::sin(pose.tailLift)}, {0, 1, 0}, -pose.tailSide)));
    out.tail.clear();
    out.tail.push_back(pt(pose.pelvis - spineU * 9.0f - fwd * 3.0f));
    float prevW = 0.0f;
    for (int i = 1; i <= kTailSegsT; ++i) {
        Vec3 right = cross3(tu, td);
        float u = static_cast<float>(i) / static_cast<float>(kTailSegsT);
        float w = pose.tailWave * std::sin(pose.tailPhase - 3.8f * u) * u;
        float dSide = pose.tailCurlSide / kTailSegsT + (w - prevW);
        prevW = w;
        td = norm3(td - right * std::tan(clampf(dSide, -0.8f, 0.8f)));
        Vec3 nxt = out.tail.back() + td * seg;
        float fy = pose.root.y + dragonTailR(static_cast<float>(i));
        if (nxt.y < fy) { nxt.y = fy; td = norm3(nxt - out.tail.back()); }
        out.tail.push_back(nxt);
    }

    DragonEarSlice eL = evalDragonEar(1.0f, pose.earPitch, pose.earSplay, 0.0f);
    DragonEarSlice eR = evalDragonEar(-1.0f, pose.earPitch, pose.earSplay, 0.0f);
    out.earLTip = out.head + out.hx * eL.x + out.hy * eL.y + out.hz * eL.z;
    out.earRTip = out.head + out.hx * eR.x + out.hy * eR.y + out.hz * eR.z;
}

void ToothlessTheme::buildDragonSdf(const SolvedDragon& rig, const DragonPose& pose, float scale, bool hiRes) {
    sdf_.clear();
    int step = hiRes ? 1 : 2;
    float fy = pose.root.y;
    Vec3 bx = rig.bx * rig.kx, by = rig.by * rig.sq, bz = rig.bz * rig.kx;
    auto addIso = [&](uint8_t part, Vec3 p, float r) {
        return sdf_.addEllipsoid(part, p, bx, by, bz, r, r, r, fy, true);
    };

    int bf = sdf_.atomCount();
    int spN = hiRes ? 8 : 5;
    for (int i = 0; i <= spN; ++i) {
        float u = static_cast<float>(i) / spN;
        float r = (1 - u) * (1 - u) * 14.2f + 2 * u * (1 - u) * 15.2f + u * u * 14.8f;
        addIso(kPartBody, quadBez3(rig.pelvis, rig.mid, rig.chest, u), r);
    }
    int chestIdx = bf + spN;
    for (int i = 1; i <= 3; ++i) {
        float u = static_cast<float>(i) / 3.0f;
        addIso(kPartBody, quadBez3(rig.chest, rig.neckCtl, rig.head, u), lerpf(14.8f, 11.4f, std::sqrt(u)));
    }
    sdf_.addPartGroup(kPartBody, bf, sdf_.atomCount() - 1, 0);

    for (int li = 0; li < 4; ++li) {
        uint8_t part = static_cast<uint8_t>(kPartLegFL + li);
        int lf = sdf_.atomCount();
        Vec3 rootAttach = lerp3(rig.legHip[li], li < 2 ? rig.chest : rig.pelvis, 0.2f);
        Vec3 ctrl = rig.legKnee[li] * 1.65f - (rig.legHip[li] + rig.legPaw[li]) * 0.32f;
        for (int i = 0; i <= 4; ++i) {
            float u = static_cast<float>(i) / 4.0f;
            addIso(part, quadBez3(rootAttach, ctrl, rig.legPaw[li], u), lerpf(li < 2 ? 7.6f : 8.8f, 5.2f, u));
        }
        addIso(part, rig.legFoot[li], 5.6f);
        sdf_.addPartGroup(part, lf, sdf_.atomCount() - 1, 1);
    }

    int tf = sdf_.atomCount();
    for (int i = 0; i <= kTailSegsT; ++i) {
        addIso(kPartTail, rig.tail[i], dragonTailR(static_cast<float>(i)));
    }
    sdf_.addPartGroup(kPartTail, tf, sdf_.atomCount() - 1, 1);

    // Wide sleek Night Fury skull + cheek ear-nubs!
    int sf = sdf_.atomCount();
    sdf_.addEllipsoid(kPartSkull, rig.head, rig.hx, rig.hy, rig.hz,
                      kDragonSkullR.x, kDragonSkullR.y, kDragonSkullR.z, fy, false);
    for (float side : {1.0f, -1.0f}) {
        Vec3 nubPos = rig.head + rig.hx * (side * 25.0f) + rig.hy * (-1.6f) + rig.hz * (-5.0f);
        sdf_.addEllipsoid(kPartSkull, nubPos, rig.hx, rig.hy, rig.hz, 7.0f, 3.6f, 4.6f, fy, false);
    }
    sdf_.addPartGroup(kPartSkull, sf, sdf_.atomCount() - 1, 2);

    // Primary swept-back ear-flaps
    auto addEar = [&](uint8_t part, float side) {
        int ef = sdf_.atomCount();
        int en = hiRes ? 8 : 6;
        for (int i = 0; i < en; ++i) {
            float yN = static_cast<float>(i) / static_cast<float>(en - 1);
            DragonEarSlice es = evalDragonEar(side, pose.earPitch, pose.earSplay, yN);
            Vec3 pos = rig.head + rig.hx * es.x + rig.hy * es.y + rig.hz * es.z;
            sdf_.addEllipsoid(part, pos, rig.hx, rig.hy, rig.hz, es.hw, es.hh, es.th, fy, false);
        }
        sdf_.addPartGroup(part, ef, sdf_.atomCount() - 1, 3);
    };
    addEar(kPartEarL, 1.0f);
    addEar(kPartEarR, -1.0f);

    sdf_.computeSupport(step);
    ProjPt tipL = project22(rig.earLTip);
    ProjPt tipR = project22(rig.earRTip);
    sdf_.buildField(scale, step, fy, rig.up, pose.pelvis.y, pose.roll, 2.2f,
                    {tipL.x, tipL.y}, {tipR.x, tipR.y}, chestIdx, true);
}

void ToothlessTheme::drawWing(Canvas2D& canvas, const SolvedDragon& rig, const DragonPose& pose,
                              float side, bool lightFury, bool stickerOnly) const {
    float spread = clampf(pose.wingSpread, 0.0f, 1.0f);
    float flap = pose.wingFlap;
    // Project wing joints with minimum lateral width so side-on flight never collapses to a vertical spike!
    Vec3 shoulder = rig.chest + rig.bx * (side * 8.0f) + rig.by * 4.5f + rig.bz * (-6.5f);
    ProjPt pS = project22(shoulder);
    ProjPt pH = project22(rig.pelvis + rig.bx * (side * 6.5f) + rig.by * 2.5f + rig.bz * (-4.5f));

    // Anchor wing span direction cleanly in 3D, blended with screen-lateral fallback when side-on.
    Vec3 wrist3 = shoulder + rig.bx * (side * lerpf(9.0f, 25.0f, spread)) +
                  rig.by * (lerpf(9.0f, 19.0f, spread) + flap * 11.0f) +
                  rig.bz * lerpf(-12.0f, -11.0f, spread);
    Vec3 tip3 = wrist3 + rig.bx * (side * lerpf(8.0f, 27.0f, spread)) +
                rig.by * (lerpf(-3.0f, 5.0f, spread) + flap * 13.0f) +
                rig.bz * lerpf(-12.0f, -15.0f, spread);

    ProjPt pW = project22(wrist3);
    ProjPt pT = project22(tip3);

    // Prevent degenerate edge-on vertical needle by gently keeping wingtip flared horizontally
    float sxSpan = pT.x - pS.x;
    float minHoriz = lerpf(16.0f, 38.0f, spread);
    if (std::abs(sxSpan) < minHoriz) {
        float dirX = (std::abs(sxSpan) > 1.0f) ? (sxSpan > 0.0f ? 1.0f : -1.0f) : (-std::sin(pose.yaw) >= 0.0f ? 1.0f : -1.0f);
        pW.x = lerpf(pW.x, pS.x + dirX * minHoriz * 0.56f, 0.72f);
        pT.x = pS.x + dirX * minHoriz;
        pW.y = std::max(pW.y, pS.y - 24.0f * spread - 6.0f);
        pT.y = std::max(pT.y, pS.y - 22.0f * spread - 2.0f);
    }

    Vec2 f1{lerpf(pW.x, pT.x, 0.68f) - (pT.x - pS.x) * 0.14f, lerpf(pW.y, pT.y, 0.68f) + lerpf(9.0f, 22.0f, spread)};
    Vec2 f2{lerpf(pW.x, pT.x, 0.34f) - (pT.x - pS.x) * 0.08f, lerpf(pW.y, pT.y, 0.34f) + lerpf(10.0f, 24.0f, spread)};

    auto scallop = [](Vec2 a, Vec2 b, Vec2 pull) -> Vec2 {
        Vec2 m = (a + b) * 0.5f;
        return m + (pull - m) * 0.26f;
    };

    Path2D wing;
    wing.moveTo({pS.x, pS.y});
    wing.quadTo({(pS.x + pW.x) * 0.5f, pW.y - 5.0f * spread}, {pW.x, pW.y}, 8);
    wing.quadTo({(pW.x + pT.x) * 0.5f, std::min(pW.y, pT.y) - 3.0f * spread}, {pT.x, pT.y}, 8);
    wing.quadTo(scallop({pT.x, pT.y}, f1, {pW.x, pW.y}), f1, 8);
    wing.quadTo(scallop(f1, f2, {pW.x, pW.y}), f2, 8);
    wing.quadTo(scallop(f2, {pH.x, pH.y}, {pS.x, pS.y}), {pH.x, pH.y}, 8);
    wing.closePath();

    if (stickerOnly) {
        canvas.strokePath(wing, 6.4f, stickerWhite(), true, true);
        return;
    }

    ColorF mem = lightFury ? ColorF::fromHex(0xCFE0F6) : ColorF::fromHex(0x1E222E);
    ColorF edge = lightFury ? ColorF::fromHex(0x7B93BA) : ColorF::fromHex(0x090A0F);
    ColorF bone = lightFury ? ColorF::fromHex(0x9BB1D4) : ColorF::fromHex(0x3F485E);

    canvas.fillPath(wing, mem);
    canvas.strokePath(wing, 2.0f, edge, true, true);
    Path2D ribs;
    ribs.moveTo({pS.x, pS.y}); ribs.lineTo({pW.x, pW.y}); ribs.lineTo({pT.x, pT.y});
    ribs.moveTo({pW.x, pW.y}); ribs.lineTo(f1);
    ribs.moveTo({pW.x, pW.y}); ribs.lineTo(f2);
    canvas.strokePath(ribs, 1.7f, bone, true, true);
}

void ToothlessTheme::drawTailFins(Canvas2D& canvas, const SolvedDragon& rig, const DragonPose& pose,
                                  bool lightFury, bool stickerOnly) const {
    if (rig.tail.size() < 3) return;
    Vec3 tip = rig.tail.back();
    Vec3 prev = rig.tail[rig.tail.size() - 2];
    Vec3 backDir = norm3(tip - prev, {0, 0, -1});
    Vec3 sideDir = norm3(cross3({0, 1, 0}, backDir), {1, 0, 0});
    float fan = 0.85f + 0.35f * clampf(pose.wingSpread, 0.0f, 1.0f);

    auto makeFin = [&](float side) -> Path2D {
        ProjPt p0 = project22(tip - backDir * 3.0f);
        ProjPt p1 = project22(tip + backDir * (8.0f * fan) + sideDir * (side * 14.5f * fan));
        ProjPt p2 = project22(tip + backDir * (19.0f * fan) + sideDir * (side * 7.5f * fan));
        ProjPt p3 = project22(tip + backDir * (11.0f * fan) + sideDir * (side * 1.2f));
        Path2D fp;
        fp.moveTo({p0.x, p0.y});
        fp.quadTo({p1.x, p1.y}, {p2.x, p2.y}, 8);
        fp.quadTo({p3.x, p3.y}, {p0.x, p0.y}, 6);
        fp.closePath();
        return fp;
    };

    Path2D rightFin = makeFin(-1.0f);
    Path2D leftFin = makeFin(1.0f);

    if (stickerOnly) {
        canvas.strokePath(rightFin, 6.2f, stickerWhite(), true, true);
        canvas.strokePath(leftFin, 6.2f, stickerWhite(), true, true);
        return;
    }

    ColorF bodyCol = lightFury ? ColorF::fromHex(0xF2F6FC) : ColorF::fromHex(0x14161D);
    ColorF outCol = lightFury ? ColorF::fromHex(0x8398BC) : ColorF::fromHex(0x090A0F);
    ColorF redFin = lightFury ? ColorF::fromHex(0xE8F0FC) : ColorF::fromHex(0xC9332B);

    canvas.fillPath(rightFin, bodyCol);
    canvas.strokePath(rightFin, 1.8f, outCol, true, true);
    canvas.fillPath(leftFin, redFin);
    canvas.strokePath(leftFin, 1.8f, outCol, true, true);

    if (!lightFury) {
        // Painted Viking emblem stripe on Toothless's red prosthetic left tail fin!
        ProjPt s0 = project22(tip + backDir * (6.0f * fan) + sideDir * (3.5f * fan));
        ProjPt s1 = project22(tip + backDir * (13.0f * fan) + sideDir * (8.8f * fan));
        Path2D em;
        em.moveTo({s0.x, s0.y});
        em.lineTo({s1.x, s1.y});
        canvas.strokePath(em, 2.0f, ColorF::fromHex(0xF2E8DC), true, true);
    }
}

void ToothlessTheme::drawDorsalScutes(Canvas2D& canvas, const SolvedDragon& rig, bool lightFury) const {
    ColorF scuteCol = lightFury ? ColorF::fromHex(0xC8D8F0) : ColorF::fromHex(0x2B3142);
    for (float u : {0.18f, 0.36f, 0.54f, 0.72f, 0.90f}) {
        Vec3 p = quadBez3(rig.pelvis, rig.mid, rig.chest, u) + rig.back * 14.0f;
        ProjPt q = project22(p);
        if (sdf_.depthAt(q.x, q.y, 1u << kPartBody) > q.depth + 6.0f) continue;
        canvas.fillCircle({q.x, q.y}, 2.4f, scuteCol);
    }
}

void ToothlessTheme::drawDragonFace(Canvas2D& canvas, const SolvedDragon& rig, const DragonPose& pose,
                                    float effectiveScale, bool lightFury) const {
    const DragonFacePalette pal = dragonFacePalette(lightFury);
    const bool fierce = (pose.plasmaGlow > 0.12f || pose.pupilSlit > 0.65f);
    SkullDecalProjector proj;

    // Sleek almond cat-dragon eyes with coherent un-mirrored catchlights & happy/sleep states
    for (float side : {1.0f, -1.0f}) {
        proj.setup(sdf_, rig.head, rig.hx, rig.hy, rig.hz, kDragonSkullR, kHeadScaleT,
                   side * 0.48f, 0.17f, 0.4f);
        float vis = smoothstep(0.08f, 0.25f, proj.map(0, 0).facing);
        if (vis <= 0.01f) continue;
        DragonEyeParams ep{
            side, vis, pose.eyeOpen, pose.eyeHappy, pose.eyeDizzy,
            pose.pupilSlit, pose.fxPhase, fierce, effectiveScale
        };
        drawDragonEye(canvas, proj, pal, ep);
    }

    // Ultra-subtle tiny nostril specks lower on the blunt snout
    for (float side : {1.0f, -1.0f}) {
        proj.setup(sdf_, rig.head, rig.hx, rig.hy, rig.hz, kDragonSkullR, kHeadScaleT,
                   side * 0.105f, -0.145f, 0.45f);
        SkullDecalPt n0 = proj.map(0.0f, 0.0f);
        if (!n0.ok || n0.facing < 0.16f) continue;
        float nVis = smoothstep(0.16f, 0.34f, n0.facing);
        canvas.fillCircle({n0.u, n0.v}, 0.78f, pal.nostril.withAlpha(nVis * pal.nostrilAlpha));
    }

    // Clean compact gummy smile / Dance D-smile / plasma roar
    proj.setup(sdf_, rig.head, rig.hx, rig.hy, rig.hz, kDragonSkullR, kHeadScaleT, 0.0f, -0.31f, 0.55f);
    float mVis = smoothstep(0.06f, 0.24f, proj.map(0, 0).facing);
    if (mVis > 0.02f) {
        drawDragonMouth(canvas, proj, pal, mVis, pose.mouthOpen, pose.plasmaGlow, effectiveScale);
    }

    // Loading spinner on forehead
    if (pose.spinAlpha > 0.01f) {
        proj.setup(sdf_, rig.head, rig.hx, rig.hy, rig.hz, kDragonSkullR, kHeadScaleT, 0.0f, 0.96f, 5.0f);
        drawForeheadSpinner(canvas, proj, pose.spinPhase, pose.spinAlpha,
                            ColorF{1, 1, 1, 1}, lightFury ? ColorF::fromHex(0x45A8E8) : ColorF::fromHex(0x2F9942));
    }
}

void ToothlessTheme::renderSolvedDragon(Canvas2D& canvas, bool bothWingsBehind, const DragonPose& pose,
                                        Vec2 origin, float scale, bool lightFury, float dpiScale, bool renderParticles) {
    SolvedDragon rig;
    solveDragon(pose, rig);
    const float effectiveScale = scale * dpiScale;
    bool hiRes = (effectiveScale > 2.2f);
    buildDragonSdf(rig, pose, effectiveScale, hiRes);

    canvas.setTransform(Mat2D::scale(dpiScale, dpiScale));
    canvas.pushTransform();
    canvas.concatTransform(Mat2D::translate(origin.x, origin.y));
    canvas.concatTransform(Mat2D::scale(scale, scale));

    sdf_.drawShadow(canvas, pose.shadowAlpha, pose.shadowScale, rig.root, hiRes);

    bool bothBehind = (bothWingsBehind || std::cos(pose.yaw) > 0.35f);
    ProjPt shL = project22(rig.chest + rig.bx * 8.0f);
    ProjPt shR = project22(rig.chest - rig.bx * 8.0f);
    float farSide = (shL.depth < shR.depth) ? 1.0f : -1.0f;
    float nearSide = -farSide;

    // Pass 1: Unified die-cut white sticker border (#F6F6F3).
    drawWing(canvas, rig, pose, farSide, lightFury, true);
    if (bothBehind) drawWing(canvas, rig, pose, nearSide, lightFury, true);
    drawTailFins(canvas, rig, pose, lightFury, true);
    Path2D stickerPath, bodyPath;
    sdf_.extractContours(sdf_.combinedField(), kOutlineIsoT, 5, stickerPath);
    sdf_.extractContours(sdf_.combinedField(), 0.0f, 1, bodyPath);
    canvas.fillPath(stickerPath, stickerWhite());
    if (!bothBehind) drawWing(canvas, rig, pose, nearSide, lightFury, true);

    // Pass 2: Far wing -> (near wing if bothBehind) -> tail fins -> body -> dorsal scutes -> face -> (near wing).
    drawWing(canvas, rig, pose, farSide, lightFury, false);
    if (bothBehind) drawWing(canvas, rig, pose, nearSide, lightFury, false);
    drawTailFins(canvas, rig, pose, lightFury, false);

    ColorF bodyCol = lightFury ? ColorF::fromHex(0xEDF3FC) : ColorF::fromHex(0x14161D);
    ColorF rimCol = lightFury ? ColorF::fromHex(0x8AA2C8) : ColorF::fromHex(0x3A4154);
    canvas.fillPath(bodyPath, bodyCol);
    if (lightFury) {
        canvas.strokePath(bodyPath, 1.55f, ColorF::fromHex(0x7E96BE, 0.80f), true, true);
    }
    drawDorsalScutes(canvas, rig, lightFury);
    drawDragonFace(canvas, rig, pose, scale * dpiScale, lightFury);

    ProjPt tL = project22(rig.earLTip), tR = project22(rig.earRTip);
    sdf_.drawRim(canvas, rimCol, scale * dpiScale, {tL.x, tL.y}, {tR.x, tR.y});
    if (!bothBehind) drawWing(canvas, rig, pose, nearSide, lightFury, false);

    ProjPt head2D = project22(rig.head);
    if (pose.stars > 0.01f) drawOrbiting3DStars(canvas, rig.head, pose.fxPhase, pose.stars, true);
    if (pose.zzz > 0.01f) drawStickerZzz(canvas, {head2D.x, head2D.y}, pose.fxPhase, pose.zzz);
    if (pose.notes > 0.01f) drawStickerMusicNotes(canvas, {head2D.x, head2D.y}, pose.fxPhase, pose.notes,
                                                  lightFury ? ColorF::fromHex(0x4CC9FF) : ColorF::fromHex(0x55E866));
    if (pose.hearts > 0.01f) drawStickerHearts(canvas, {head2D.x, head2D.y}, pose.fxPhase, pose.hearts,
                                               lightFury ? ColorF::fromHex(0x74D8FF) : ColorF::fromHex(0x63F072));
    if (pose.impact > 0.01f) {
        ProjPt mf = project22({(rig.legFoot[0].x + rig.legFoot[1].x) * 0.5f, pose.root.y, (rig.legFoot[0].z + rig.legFoot[1].z) * 0.5f});
        drawPawImpactRays(canvas, {mf.x, mf.y}, pose.yaw, pose.impact);
    }

    canvas.popTransform();

    if (renderParticles) {
        canvas.pushTransform();
        canvas.concatTransform(Mat2D::translate(origin.x, origin.y));
        particles_.render(canvas);
        canvas.popTransform();
    }
}

void ToothlessTheme::renderStateSample(Canvas2D& canvas, DragonState st, float timeSec,
                                       float yawRad, Vec2 origin, float scale, bool lightFury, float dpiScale,
                                       float locoProg, float airH, float shScale, float shAlpha) {
    DragonPose pose = evalPose(st, timeSec, yawRad, locoProg, airH, shScale, shAlpha, 0.0);
    if (st == DragonState::PouncePlasma) { pose.plasmaGlow = 1.0f; pose.pupilSlit = 1.0f; pose.wingSpread = 0.85f; pose.impact = 0.85f; }
    if (st == DragonState::FlySprint) { pose.wingSpread = 1.0f; pose.wingFlap = 0.20f; }
    if (st == DragonState::Dance) { pose.wingSpread = 0.96f; pose.notes = 1.0f; pose.hearts = 0.7f; }
    renderSolvedDragon(canvas, st == DragonState::Dance, pose, origin, scale, lightFury, dpiScale, false);
}

void ToothlessTheme::renderCharacter(Canvas2D& canvas, float dpiScale) {
    int side = std::max(256, static_cast<int>(std::ceil(320.0f * scale_)));
    Vec2 origin{side * 0.50f, side * 0.76f};
    const DragonPose& pose = poseHistInit_ ? currentPose_ : evalPose(state_, animTime_, yaw_);
    renderSolvedDragon(canvas, state_ == DragonState::Dance, pose, origin, scale_, variantIndex_ == 1, dpiScale, true);
}

LayerRequest ToothlessTheme::propLayerRequest() const {
    LayerRequest req{};
    if (!orbActive_ || orbAlpha_ <= 0.02f) return req;
    int side = std::max(96, static_cast<int>(std::ceil(108.0f * scale_)));
    req.visible = true;
    req.width = side;
    req.height = side;
    req.screenX = static_cast<int>(std::round(orbPos_.x - side * 0.5f * dpiScale_));
    req.screenY = static_cast<int>(std::round(orbPos_.y - side * 0.5f * dpiScale_));
    req.alpha = static_cast<uint8_t>(clampf(orbAlpha_, 0.0f, 1.0f) * 255.0f);
    return req;
}

void ToothlessTheme::renderPlasmaOrbSample(Canvas2D& canvas, Vec2 center, float scale, float timeSec, float dpiScale) {
    float pulse = 1.0f + 0.12f * std::sin(timeSec * 15.0f);
    float r = 16.5f * scale * pulse;

    canvas.setTransform(Mat2D::scale(dpiScale, dpiScale));
    canvas.pushTransform();
    canvas.concatTransform(Mat2D::translate(center.x, center.y));

    // Soft violet outer aura
    Path2D halo; halo.addCircle({0, 0}, r * 1.65f, 28);
    canvas.fillPathRadial(halo, {{0, 0}, r * 1.65f, ColorF::fromHex(0x8E52FF, 0.45f), ColorF::fromHex(0x8E52FF, 0.0f)});

    // Crisp #F6F6F3 die-cut sticker rim
    canvas.fillCircle({0, 0}, r + 3.2f * scale, stickerWhite());

    // Luminous violet-to-cyan plasma sphere
    Path2D orb; orb.addCircle({0, 0}, r, 32);
    canvas.fillPathRadial(orb, {{-r * 0.25f, -r * 0.25f}, r * 1.25f, ColorF::fromHex(0xE8FCFF), ColorF::fromHex(0x7438F2)});

    // 3D tilted rotating orbital energy rings
    canvas.pushTransform();
    canvas.concatTransform(Mat2D::rotate(timeSec * 2.4f));
    canvas.strokeEllipse({0, 0}, r * 1.18f, r * 0.42f, 2.2f * scale, ColorF::fromHex(0x63F0FF, 0.92f));
    canvas.popTransform();

    canvas.pushTransform();
    canvas.concatTransform(Mat2D::rotate(-timeSec * 1.8f + 1.1f));
    canvas.strokeEllipse({0, 0}, r * 1.12f, r * 0.36f, 1.8f * scale, ColorF::fromHex(0xFFFFFF, 0.85f));
    canvas.popTransform();

    canvas.fillCircle({-r * 0.24f, -r * 0.24f}, r * 0.34f, ColorF{1, 1, 1, 0.95f});
    canvas.popTransform();
}

void ToothlessTheme::renderProp(Canvas2D& canvas, float dpiScale) {
    int side = std::max(96, static_cast<int>(std::ceil(108.0f * scale_)));
    renderPlasmaOrbSample(canvas, {side * 0.5f, side * 0.5f}, scale_, animTime_, dpiScale);
}

} // namespace ac
