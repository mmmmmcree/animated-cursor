#include "cat_theme.h"

#include "core/wheel_motion.h"

#include <algorithm>
#include <cmath>

namespace ac {

namespace {

constexpr float kHeadScale = 0.80f;
constexpr float kHeadPull = 0.85f;
constexpr Vec3 kSkullR{26.0f, 20.0f, 21.5f};
constexpr float kThighLen = 11.5f;
constexpr float kShinLen = 11.0f;
constexpr float kUpperLen = 10.5f;
constexpr float kForeLen = 10.5f;
constexpr int kTailSegs = 12;
constexpr float kTailLen = 52.0f;
constexpr float kTailR0 = 4.5f;
constexpr float kTailR1 = 1.7f;
constexpr float kOutlineIso = 3.1f;
constexpr float kEyeAz = 0.485f;
constexpr float kEyeEl = 0.12f;
constexpr float kEyeR = 5.6f;
constexpr float kEyeW = 1.5f;
constexpr float kReach = cat_clips::kPawReachZ + 1.8f;

struct CoatPalette {
    ColorF fur;
    ColorF rim;
    ColorF eye;
    ColorF lid;
    bool hasPupil;
    ColorF pupil;
    ColorF spinBright;
    ColorF spinDark;
    bool hasStripe;
    ColorF stripe;
    ColorF mouth;
};

CoatPalette getCoat(bool orange) {
    if (orange) {
        return {
            ColorF::fromHex(0xEE8E35),
            ColorF::fromHex(0xB4520F),
            ColorF::fromHex(0xFFF3D6),
            ColorF::fromHex(0x4A1F06),
            true,
            ColorF::fromHex(0x1D0D04),
            ColorF{1.0f, 1.0f, 1.0f, 1.0f},
            ColorF{190.0f / 255.0f, 92.0f / 255.0f, 20.0f / 255.0f, 1.0f},
            true,
            ColorF::fromHex(0xC55F14),
            ColorF::fromHex(0x6B1420)
        };
    }
    return {
        ColorF::fromHex(0x050505),
        ColorF::fromHex(0x414141),
        ColorF::fromHex(0xEAB73C),
        ColorF::fromHex(0xEAB73C),
        false,
        ColorF{0, 0, 0, 0},
        ColorF{1.0f, 1.0f, 1.0f, 1.0f},
        ColorF{62.0f / 255.0f, 62.0f / 255.0f, 62.0f / 255.0f, 1.0f},
        false,
        ColorF{0, 0, 0, 0},
        ColorF::fromHex(0xA32A38)
    };
}

struct EarSlice {
    float x = 0, y = 0, z = 0;
    float hw = 1, hh = 1, th = 1;
    float a = 0, b = 0;
};

EarSlice evalCatEar(float side, const CatPose::Ear& ear, float y) {
    auto flare = [](float u, float amp, float pow1) {
        return amp * std::pow(1.0f - std::pow(1.0f - std::min(u / 34.0f, 1.0f), pow1), 0.86f);
    };
    float o = 1.0f + flare(y, 10.4f, 1.9f);
    float in = 1.0f + flare(y, 12.5f, 1.6f);
    float th = 1.0f + flare(y, 9.5f, 1.5f);
    float bend = smoothstep(-34.0f, -10.0f, -y);
    float lx = 15.5f + (o - in) * 0.5f;
    float ly = 41.0f - y;
    float lz = -2.5f + 0.06f * y;
    constexpr float px = 15.0f, py = 13.0f, pz = -2.0f;
    float a = -ear.pitch * bend;
    float b = -ear.splay * bend;
    float rx = lx - px, ry = ly - py, rz = lz - pz;
    float ca = std::cos(a), sa = std::sin(a);
    float y2 = ry * ca - rz * sa;
    float z2 = ry * sa + rz * ca;
    ry = y2; rz = z2;
    float cb = std::cos(b), sb = std::sin(b);
    float x2 = rx * cb - ry * sb;
    float y3 = rx * sb + ry * cb;
    rx = x2; ry = y3;
    return {side * (px + rx), py + ry, pz + rz, (o + in) * 0.5f, 1.0f + 0.03f * y, th, a, side * b};
}

inline float tailRadiusAt(float idx) {
    return lerpf(kTailR0, kTailR1, std::pow(idx / static_cast<float>(kTailSegs), 0.9f));
}

inline std::pair<float, float> quinticBlendWeights(float dur, float t) {
    float u = std::min(1.0f, t / std::max(1e-4f, dur));
    float u3 = u * u * u;
    float u4 = u3 * u;
    float u5 = u4 * u;
    return {1.0f - 10.0f * u3 + 15.0f * u4 - 6.0f * u5,
            (u - 6.0f * u3 + 8.0f * u4 - 3.0f * u5) * dur};
}

} // namespace

ThemeMetadata CatTheme::metadata() const {
    ThemeMetadata m;
    m.id = "cat";
    m.displayName = "猫猫追红点";
    m.description = "完整对齐 SpaceX-Vision/CatCursor 的 3D 骨架 SDF 贴纸小猫：16 段动作、软摸咕噜、摇晃转晕、拍爪与 3D 滚转毛线球";
    m.variants = {ThemeVariantInfo{"黑猫"}, ThemeVariantInfo{"橘猫"}};
    m.accentColor = ColorF::fromHex(0xFF455E);
    m.supportsCornerStripToggle = false;
    return m;
}

bool CatTheme::initialize(const ThemeRuntimeOptions& opts) {
    variantIndex_ = std::clamp(opts.variantIndex, 0, 1);
    scale_ = clampf(opts.scale, 0.25f, 4.5f);
    chaseSpeed_ = clampf(opts.chaseSpeed, 0.40f, 2.50f);
    followMode_ = opts.followMode;
    offset_ = opts.offset;
    initYarnGeometry();
    return true;
}

void CatTheme::initYarnGeometry() {
    if (hasYarnCurves_) return;
    hasYarnCurves_ = true;
    yarnCurves_.clear();
    for (int axis = 0; axis < 3; ++axis) {
        for (float sign : {1.0f, -1.0f}) {
            for (int u = -2; u <= 2; ++u) {
                int m = (axis + 1) % 3;
                int other = 3 - axis - m;
                float d = static_cast<float>(u) * 0.27f;
                float r = std::sqrt(std::max(0.0f, 1.0f - d * d));
                std::vector<Vec3> curve;
                for (int f = -9; f <= 9; ++f) {
                    float v = static_cast<float>(f) / 9.0f * 0.86f;
                    float arr[3] = {0.0f, 0.0f, 0.0f};
                    arr[m] = d;
                    arr[axis] = sign * r * std::cos(v);
                    arr[other] = r * std::sin(v);
                    if (std::abs(arr[axis]) >= std::max(std::abs(arr[m]), std::abs(arr[other])) - 0.03f) {
                        curve.push_back({arr[0], arr[1], arr[2]});
                    }
                }
                if (curve.size() > 1) yarnCurves_.push_back(std::move(curve));
            }
        }
    }
}

void CatTheme::setVariant(int index) {
    variantIndex_ = std::clamp(index, 0, 1);
}

void CatTheme::setScale(float scale) {
    float newS = clampf(scale, 0.25f, 4.5f);
    if (initializedPos_ && std::abs(newS - scale_) > 1e-4f) {
        float oldDen = scale_ * dpiScale_;
        float newDen = newS * dpiScale_;
        Vec2 shift{
            cursorPos_.x / newDen - cursorPos_.x / oldDen,
            cursorPos_.y / (newDen * kRigSE) - cursorPos_.y / (oldDen * kRigSE)
        };
        rootXZ_ += shift;
        prevTargetXZ_ += shift;
        for (auto& f : feet_) {
            f.x += shift.x; f.z += shift.y;
            if (f.stepping) {
                f.stepStartX += shift.x; f.stepStartZ += shift.y;
                if (f.hasStepTarget) { f.stepTargetX += shift.x; f.stepTargetZ += shift.y; }
            }
        }
    }
    scale_ = newS;
}

void CatTheme::onMonitorChanged(const RectI& area, float dpiScale, Vec2 cursorPos) {
    float newDpi = std::max(0.5f, dpiScale);
    bool isMonitorSwitch = initializedPos_ &&
        (area.left != monitorRect_.left || area.top != monitorRect_.top ||
         area.right != monitorRect_.right || area.bottom != monitorRect_.bottom ||
         std::abs(newDpi - dpiScale_) > 0.01f);
    float oldS = scale_ * dpiScale_;
    monitorRect_ = area;
    dpiScale_ = newDpi;
    cursorPos_ = cursorPos;
    float s = scale_ * dpiScale_;
    if (isMonitorSwitch) {
        chase_.onMonitorSwitched(area, dpiScale_);
        if (std::abs(s - oldS) > 1e-4f && s > 1e-4f) {
            float ratio = oldS / s;
            rootXZ_ *= ratio;
            rootVelXZ_ *= ratio;
            prevTargetXZ_ *= ratio;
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
    prevChaseState_ = chaseOut_.state;
    yaw_ = desiredYaw_ = chaseOut_.facingYaw3D;
    yawVel_ = 0.0f;
    rootXZ_ = {chaseOut_.position.x / s, chaseOut_.position.y / (s * kRigSE)};
    rootVelXZ_ = {0.0f, 0.0f};
    prevTargetXZ_ = {cursorPos.x / s, cursorPos.y / (s * kRigSE)};
    charWorldPos_ = chaseOut_.position;
    feetInit_ = false;
    initializedPos_ = true;
}

void CatTheme::startState(StateKind s, float blendDur, float startT) {
    if (state_ == StateKind::SpinFall || state_ == StateKind::Purr360 ||
        state_ == StateKind::LieDown || state_ == StateKind::WheelSpin) {
        float prevYaw = prevPose_[3];
        yaw_ = angleWrap(yaw_ + prevYaw);
        desiredYaw_ = angleWrap(desiredYaw_ + prevYaw);
        prevPrevPose_[3] -= prevYaw;
        prevPose_[3] = 0.0f;
        yawVel_ = 0.0f;
    }
    state_ = s;
    stateT_ = startT;
    blend_ = {true, blendDur, 0.0f, true};
}

void CatTheme::wakeUp(bool fast) {
    if (state_ == StateKind::Sit || state_ == StateKind::Loading ||
        state_ == StateKind::Roll || state_ == StateKind::WheelSpin ||
        (state_ == StateKind::LieDown && stateT_ < cat_clips::sitMatchFracInLieDown() + 0.12f)) {
        startState(StateKind::Idle, 0.17f);
        gait_ = 0;
        idlePhase_ = 0.0f;
    } else if (state_ == StateKind::Purr360) {
        startState(StateKind::Idle, 0.14f);
        gait_ = 0;
        idlePhase_ = 0.0f;
    } else if (state_ == StateKind::LieDown || state_ == StateKind::Sleep) {
        startState(StateKind::Wake, state_ == StateKind::Sleep ? 0.05f : 0.12f);
        wakeFull_ = !fast;
        if (fast) wakeBounce_ = 1.0f;
    } else if (state_ == StateKind::Wake && fast && wakeFull_) {
        if (stateT_ > cat_clips::wakeRiseFrac()) {
            startState(StateKind::Idle, 0.16f);
            gait_ = 0;
            idlePhase_ = 0.0f;
        } else {
            wakeFull_ = false;
        }
    }
}

void CatTheme::triggerPaw(int side) {
    if (state_ == StateKind::Purr360) startState(StateKind::Idle, 0.12f);
    if (state_ == StateKind::Sit || state_ == StateKind::LieDown || state_ == StateKind::Sleep ||
        state_ == StateKind::Wake || state_ == StateKind::Loading ||
        state_ == StateKind::Roll || state_ == StateKind::WheelSpin) {
        startState(StateKind::Idle, 0.13f);
        idlePhase_ = 0.0f;
        gait_ = 0;
    }
    if (!paw_.active) {
        paw_ = {true, side, 0.0f, false, false, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
        pawQueue_.clear();
    } else {
        if (pawQueue_.size() < 3) pawQueue_.push_back(side);
        else pawQueue_.back() = side;
    }
}

void CatTheme::triggerMeow(float loud) {
    if (state_ == StateKind::SpinFall) return;
    loud = clampf(loud, 0.0f, 1.0f);
    idleQuietSec_ = 0.0f;
    if (state_ == StateKind::LieDown || state_ == StateKind::Sleep || state_ == StateKind::Wake) {
        startState(StateKind::Idle, 0.16f);
        idlePhase_ = 0.0f;
        gait_ = 0;
    }
    if (!meowActive_) {
        meowActive_ = true;
        meowT_ = 0.0f;
        meowClock_ = 0.0f;
        meowLoud_ = loud;
        meowTargetLoud_ = loud;
        return;
    }
    meowTargetLoud_ = loud;
    if (meowT_ > 0.72f) {
        float cur = cat_clips::meowEnvelope(meowT_);
        float lo = 0.05f, hi = 0.17f;
        for (int i = 0; i < 12; ++i) {
            float m = (lo + hi) * 0.5f;
            if (cat_clips::meowEnvelope(m) < cur) lo = m;
            else hi = m;
        }
        meowT_ = lo;
    } else if (meowT_ > 0.17f) {
        meowT_ = 0.17f;
    }
}

void CatTheme::updateInertia(CatPose& pose, float dt, Vec2 velXZ, Vec2 targetXZ, float cursorSpeedPx) {
    (void)cursorSpeedPx;
    float wTarget = (state_ == StateKind::Idle) ? 1.0f
                  : (state_ == StateKind::Sit || state_ == StateKind::Loading) ? 0.25f : 0.0f;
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
    float fwdLag = 6.0f * std::tanh(((lx * sy + lz * cy) * 0.02f) / 6.0f) * lookW_;
    float sideLag = 4.0f * std::tanh(((lx * cy - lz * sy) * 0.016f) / 4.0f) * lookW_;

    pose.pelvis.z += fwdLag * 0.4f;
    pose.chest.z += fwdLag * 0.8f;
    pose.head.z += fwdLag * 1.35f;
    pose.head.y -= std::abs(fwdLag) * 0.3f;
    pose.chest.y -= std::abs(fwdLag) * 0.15f;
    pose.head.pitch += fwdLag * 0.022f;
    pose.pelvis.x += sideLag * 0.3f;
    pose.chest.x += sideLag * 0.6f;
    pose.head.x += sideLag * 1.1f;
    pose.head.roll -= sideLag * 0.02f;
    pose.earL.pitch += std::max(0.0f, -fwdLag) * 0.02f;
    pose.earR.pitch += std::max(0.0f, -fwdLag) * 0.02f;

    float ts = 0.75f * std::tanh(tailSwingX_ / 0.75f) * lookW_;
    pose.tail.side -= ts * 0.6f;
    pose.tail.curlSide -= ts * 1.5f;
    pose.tail.curlUp += 0.3f * std::tanh((fwdLag * 0.05f) / 0.3f);

    float ax = targetXZ.x + velXZ.x * 0.12f - rootXZ_.x;
    float az = targetXZ.y + velXZ.y * 0.12f - rootXZ_.y;
    float ad = std::hypot(ax, az);
    float tyaw = 0.0f, tex = 0.0f, tey = 0.0f;
    if (state_ == StateKind::Idle && ad > 0.5f * kReach) {
        float rel = angleWrap(std::atan2(ax, az) - yaw_);
        tyaw = clampf(rel, -0.85f, 0.85f) * (std::abs(rel) > 2.6f ? 0.3f : 1.0f);
        tex = clampf(rel * 1.4f, -1.0f, 1.0f);
        tey = -clampf((kReach - ad) / kReach, 0.0f, 0.6f) + (paw_.active ? -0.35f : 0.0f);
    }
    float lk = 1.0f - std::exp(-dt / 0.055f);
    lookYaw_ = lerpf(lookYaw_, tyaw * 0.8f, lk);
    lookEX_ = lerpf(lookEX_, tex, lk);
    lookEY_ = lerpf(lookEY_, tey, lk);
    pose.head.yaw += lookYaw_ * lookW_;
    pose.head.roll -= lookYaw_ * 0.12f * lookW_;
    pose.eyes.lookX = clampf(pose.eyes.lookX + lookEX_ * lookW_, -1.0f, 1.0f);
    pose.eyes.lookY = clampf(pose.eyes.lookY + lookEY_ * lookW_, -1.0f, 1.0f);
}

void CatTheme::updateFootLocks(CatPose& pose, float dt, bool forceAir, float hopH) {
    CatPose::Leg* legs[4] = {&pose.legFL, &pose.legFR, &pose.legBL, &pose.legBR};
    float ang = yaw_ + pose.root.yaw;
    float cy = std::cos(ang), sy = std::sin(ang);
    float rx = rootXZ_.x + pose.root.x;
    float rz = rootXZ_.y + pose.root.z;
    bool stand = (state_ == StateKind::Idle || state_ == StateKind::Sit || state_ == StateKind::Loading);
    bool air = (forceAir || hopH > 1.2f || !stand);

    auto pawInAction = [&](int idx) -> bool {
        if (paw_.active) {
            if (paw_.side == 0 && idx == 0) return true;
            if (paw_.side == 1 && idx == 1) return true;
            if (paw_.side == 2 && (idx == 0 || idx == 1)) return true;
        }
        if (stretchBlend_ > 0.02f && (idx == 0 || idx == 1)) return true;
        return false;
    };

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
            f = {bx, bz, legs[i]->y, bx, bz, legs[i]->y, 0, 0, 0, legs[i]->curl, true, false};
        }
        f.bx = bx; f.bz = bz; f.by = legs[i]->y; f.curl = legs[i]->curl;
        bool act = pawInAction(i);
        if (air || legs[i]->y > 0.9f || act) {
            f.stepping = false;
            f.down = false;
            float decay = std::exp(-dt / (act ? 0.03f : air ? 0.05f : 0.04f));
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
            f.curl = std::max(f.curl, 0.5f * std::sin(kPi * f.stepU));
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
    float thresh = (filteredSpeed_ < 14.0f && std::abs(yawVel_) < 0.6f && gait_ == 0) ? 2.2f : 9.0f;
    float maxDist = 17.0f * (gait_ == 2 ? 1.4f : 1.0f);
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
        if (stretchBlend_ > 0.02f && !paw_.active && (i == 0 || i == 1)) {
            float cy0 = std::cos(yaw_), sy0 = std::sin(yaw_);
            Vec2 d{prevTargetXZ_.x - (rootXZ_.x + kReach * sy0), prevTargetXZ_.y - (rootXZ_.y + kReach * cy0)};
            float dl = length2(d);
            if (dl > 26.0f) d *= (26.0f / dl);
            stretchTargetX_ = rootXZ_.x + kReach * sy0 + d.x;
            stretchTargetZ_ = rootXZ_.y + kReach * cy0 + d.y;
            wx += d.x * stretchBlend_;
            wz += d.y * stretchBlend_;
            pose.chest.x += (d.x * cy0 - d.y * sy0) * 0.15f * stretchBlend_;
            pose.chest.z += (d.x * sy0 + d.y * cy0) * 0.15f * stretchBlend_;
        } else if (pawInAction(i) && paw_.active) {
            CatClipId cid = (paw_.side == 0) ? CatClipId::PawLeft : (paw_.side == 1) ? CatClipId::PawRight : CatClipId::PawBoth;
            CatPose hitP = cat_clips::sample(cid, cat_clips::kPawHitFrac, yaw_);
            float reachX = (paw_.side == 2) ? 0.0f : (i == 0 ? hitP.legFL.x : hitP.legFR.x);
            float reachZ = ((i == 0) ? hitP.legFL.z : hitP.legFR.z) + 1.8f;
            float env = smoothstep(0.12f, cat_clips::kPawHitFrac, paw_.t) * (1.0f - smoothstep(0.56f, 0.86f, paw_.t));
            float cy0 = std::cos(yaw_), sy0 = std::sin(yaw_);
            float tx = paw_.hit ? paw_.hx : prevTargetXZ_.x;
            float tz = paw_.hit ? paw_.hz : prevTargetXZ_.y;
            Vec2 d{tx - (rootXZ_.x + reachX * cy0 + reachZ * sy0), tz - (rootXZ_.y - reachX * sy0 + reachZ * cy0)};
            float dl = length2(d);
            if (dl > 26.0f) d *= (26.0f / dl);
            paw_.cx = d.x * env;
            paw_.cz = d.y * env;
            wx += paw_.cx;
            wz += paw_.cz;
            float weight = (paw_.side == 2) ? 0.125f : 0.25f;
            pose.chest.x += (paw_.cx * cy0 - paw_.cz * sy0) * weight;
            pose.chest.z += (paw_.cx * sy0 + paw_.cz * cy0) * weight;
        }
        f.x = wx;
        f.z = wz;
        f.y = legs[i]->y + f.h;
        float relX = wx - rx;
        float relZ = wz - rz;
        legs[i]->x = relX * cy - relZ * sy;
        legs[i]->z = relX * sy + relZ * cy;
        legs[i]->y = f.y;
        legs[i]->curl = f.curl;
    }
}

void CatTheme::rollYarnMatrix(float dx, float dz) {
    float dist = std::hypot(dx, dz);
    if (dist < 1e-4f) return;
    constexpr float kWorldYarnR = 17.0f;
    float ang = dist / kWorldYarnR;
    float ax = dz / dist;
    float az = -dx / dist;
    float c = std::cos(ang), s = std::sin(ang), k = 1.0f - c;
    std::array<float, 9> r{
        k * ax * ax + c, -s * az, k * ax * az,
        s * az, c, -s * ax,
        k * ax * az, s * ax, k * az * az + c
    };
    std::array<float, 9> out{};
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            out[i * 3 + j] = r[i * 3 + 0] * yarnM_[0 * 3 + j] +
                             r[i * 3 + 1] * yarnM_[1 * 3 + j] +
                             r[i * 3 + 2] * yarnM_[2 * 3 + j];
        }
    }
    yarnM_ = out;
}

void CatTheme::updateYarn(const InputSnapshot& input, double dt) {
    float s = scale_ * dpiScale_;
    float fdt = clampf(static_cast<float>(dt), 0.0f, 0.05f);
    yarnR_ = 17.0f * scale_;
    float worldR = 17.0f;

    if (input.dragging) {
        Vec2 yarnScreen = computeDragPropPos(input.cursorPos, monitorRect_, scale_, dpiScale_, 26.0f,
                                             &yarnFlipX_, &yarnFlipY_);
        Vec2 rawAway = yarnScreen - input.cursorPos;
        float awayLen = length2(rawAway);
        Vec2 away = (awayLen > 0.1f) ? (rawAway / awayLen) : Vec2{0.7071f, 0.7071f};
        if (!yarnDragging_) {
            yarnDragging_ = true;
            yarnActive_ = true;
            yarnGripTime_ = 0.0f;
            yarnVX_ = yarnVZ_ = yarnVY_ = yarnY_ = 0.0f;
            yarnX_ = yarnScreen.x / s;
            yarnZ_ = (yarnScreen.y + yarnR_ * dpiScale_ * kRigCE) / (s * kRigSE);
            for (size_t i = 0; i < yarnTail_.size(); ++i) {
                float distT = (i + 1) * worldR * 0.28f;
                yarnTail_[i] = {
                    yarnX_ + away.x * distT - away.y * std::sin(i * 0.62f) * worldR * 0.28f,
                    yarnZ_ + away.y * distT + away.x * std::sin(i * 0.62f) * worldR * 0.28f
                };
            }
        }
        yarnGripTime_ += fdt;
        float tx = yarnScreen.x / s;
        float ty = (yarnScreen.y + yarnR_ * dpiScale_ * kRigCE) / s;
        float blend = std::max(1.0f - std::exp(-fdt / 0.035f), std::min(1.0f, yarnGripTime_ / 0.30f));
        float nx = lerpf(yarnX_, tx, blend);
        float nz = lerpf(yarnZ_, ty / kRigSE, blend);
        float dx = nx - yarnX_, dz = nz - yarnZ_;
        float ivBlend = 1.0f - std::exp(-fdt / 0.06f);
        yarnVX_ += (dx / std::max(0.004f, fdt) - yarnVX_) * ivBlend;
        yarnVZ_ += (dz / std::max(0.004f, fdt) - yarnVZ_) * ivBlend;
        yarnX_ = nx; yarnZ_ = nz; yarnY_ = yarnVY_ = 0.0f;
        rollYarnMatrix(dx, dz);
        yarnAlpha_ = 1.0f;
    } else if (yarnDragging_) {
        yarnDragging_ = false;
        yarnReleaseTime_ = input.time;
        float sp = std::hypot(yarnVX_, yarnVZ_);
        float fac = (sp < 60.0f) ? 0.0f : std::min(1.0f, 1100.0f / sp);
        yarnVX_ *= fac;
        yarnVZ_ *= fac;
    } else if (yarnActive_) {
        double elapsed = input.time - yarnReleaseTime_;
        if (elapsed >= 0.90) {
            yarnActive_ = false;
            return;
        }
        float sp = std::hypot(yarnVX_, yarnVZ_);
        if (sp > 0.0f) {
            float nextSp = std::max(0.0f, sp * std::exp(-1.05f * fdt) - 46.0f * fdt);
            float fac = nextSp / sp;
            yarnVX_ *= fac;
            yarnVZ_ *= fac;
            float dx = yarnVX_ * fdt;
            float dz = yarnVZ_ * fdt;
            yarnX_ += dx;
            yarnZ_ += dz;
            rollYarnMatrix(dx, dz);

            float minX = (monitorRect_.left + 25.0f * s) / s;
            float maxX = (monitorRect_.right - 32.0f * s) / s;
            float minZ = (monitorRect_.top + 28.0f * s) / (s * kRigSE);
            float maxZ = (monitorRect_.bottom - 18.0f * s) / (s * kRigSE);
            if (yarnX_ < minX && yarnVX_ < 0) { yarnX_ = minX; yarnVX_ = std::abs(yarnVX_) * 0.72f; }
            if (yarnX_ > maxX && yarnVX_ > 0) { yarnX_ = maxX; yarnVX_ = -std::abs(yarnVX_) * 0.72f; }
            if (yarnZ_ < minZ && yarnVZ_ < 0) { yarnZ_ = minZ; yarnVZ_ = std::abs(yarnVZ_) * 0.72f; }
            if (yarnZ_ > maxZ && yarnVZ_ > 0) { yarnZ_ = maxZ; yarnVZ_ = -std::abs(yarnVZ_) * 0.72f; }
        }
        yarnAlpha_ = clampf(static_cast<float>((0.90 - elapsed) / 0.50), 0.0f, 1.0f);
    }

    if (yarnActive_) {
        float px = yarnX_, pz = yarnZ_, segLen = worldR * 0.55f;
        for (size_t i = 0; i < yarnTail_.size(); ++i) {
            float dx = yarnTail_[i].x - px;
            float dz = yarnTail_[i].z - pz;
            float d = std::max(1e-4f, std::hypot(dx, dz));
            if (d > segLen) {
                float nx = dx / d, nz = dz / d;
                float wave = std::min(d - segLen, segLen) * 0.5f * std::sin(static_cast<float>(i) * 0.75f);
                yarnTail_[i].x = px + nx * segLen - nz * wave;
                yarnTail_[i].z = pz + nz * segLen + nx * wave;
            }
            px = yarnTail_[i].x;
            pz = yarnTail_[i].z;
            segLen = worldR * 0.24f;
        }
    }
}

void CatTheme::update(const InputSnapshot& input, double dtRaw) {
    float dt = clampf(static_cast<float>(dtRaw), 0.001f, 0.05f);
    double nowMs = input.time * 1000.0;
    dpiScale_ = std::max(0.5f, input.dpiScale);
    monitorRect_ = input.monitorRect;
    cursorPos_ = input.cursorPos;

    float s = scale_ * dpiScale_;
    if (!initializedPos_) {
        onMonitorChanged(monitorRect_, dpiScale_, cursorPos_);
    }

    Vec2 effOff = offset_ * s;
    if (offset_.x != 0.0f || offset_.y != 0.0f) {
        if (cursorPos_.x + effOff.x > monitorRect_.right - 72.0f * s) effOff.x = -std::abs(effOff.x);
        if (cursorPos_.y + effOff.y > monitorRect_.bottom - 24.0f * s) effOff.y = -std::abs(effOff.y) * 0.6f;
    }
    Vec2 targetScreen = cursorPos_ + effOff;
    targetScreen.x = clampf(targetScreen.x, monitorRect_.left + 20.0f * s, monitorRect_.right - 20.0f * s);
    targetScreen.y = clampf(targetScreen.y, monitorRect_.top + 20.0f * s, monitorRect_.bottom - 20.0f * s);

    Vec2 targetXZ{targetScreen.x / s, targetScreen.y / (s * kRigSE)};
    Vec2 velXZ{(targetXZ.x - prevTargetXZ_.x) / dt, (targetXZ.y - prevTargetXZ_.y) / dt};
    velXZ.x = clampf(velXZ.x, -1800.0f, 1800.0f);
    velXZ.y = clampf(velXZ.y, -1800.0f, 1800.0f);
    float movePx = length2(input.delta);

    // Gesture tracking: distinguish soft petting (purr360) from hard shaking (spinFall)!
    if (gesture_.add(cursorPos_, nowMs)) {
        lastGesture_ = gesture_.read(nowMs);
        if (lastGesture_.strokes >= 2) lastGestureTimeMs_ = nowMs;
        if (lastGesture_.kind == GestureKind::HardShake && state_ != StateKind::SpinFall &&
            !stretchOn_ && gestureArmed_ && nowMs >= spinCooldownMs_) {
            startState(StateKind::SpinFall, 0.1f);
            paw_.active = false; pawQueue_.clear(); turnToActive_ = false;
            pettedRecently_ = true; gestureArmed_ = false;
        } else if (lastGesture_.kind == GestureKind::SoftPet && state_ != StateKind::SpinFall &&
                   state_ != StateKind::Purr360 && !stretchOn_ && gestureArmed_ &&
                   !pettedRecently_ && nowMs >= purrCooldownMs_) {
            startState(StateKind::Purr360, 0.1f);
            paw_.active = false; pawQueue_.clear(); turnToActive_ = false;
            purrFocusX_ = (petBlend_ > 0.0f) ? petFocusXZ_.x : targetXZ.x;
            purrFocusZ_ = (petBlend_ > 0.0f) ? petFocusXZ_.y : targetXZ.y;
            purrAwayTimer_ = 0.0f;
            petLen_ = lastGesture_.maxLen;
            pettedRecently_ = true; gestureArmed_ = false;
        }
    }
    if (input.shakeTriggered && state_ != StateKind::SpinFall && !input.dragging) {
        startState(StateKind::SpinFall, 0.1f);
        paw_.active = false; pawQueue_.clear(); turnToActive_ = false;
        gestureArmed_ = false;
    }
    if (nowMs - lastGestureTimeMs_ > 350.0) {
        lastGesture_.kind = GestureKind::None;
        lastGesture_.strokes = 0;
        if (nowMs > spinCooldownMs_ && state_ != StateKind::SpinFall && state_ != StateKind::Purr360) {
            gestureArmed_ = true;
            pettedRecently_ = false;
        }
    }

    // Mouse button & drag & scroll reactions
    if (input.dragging) {
        if (!stretchOn_) {
            stretchOn_ = true;
            paw_.active = false; pawQueue_.clear(); turnToActive_ = false;
            if (state_ != StateKind::Idle && state_ != StateKind::SpinFall) {
                startState(StateKind::Idle, 0.16f);
                gait_ = 0;
            }
            stretchOffY_ = 0.0f;
            stretchHeight_ = 17.0f * 1.45f;
        }
        idleQuietSec_ = 0.0f;
    } else if (stretchOn_) {
        stretchOn_ = false;
    }

    if (!input.dragging && state_ != StateKind::SpinFall) {
        if (input.leftClicked) {
            idleQuietSec_ = 0.0f;
            triggerPaw(0);
            if (input.clickCombo >= 3 && lastClickCombo_ != input.clickCombo) {
                triggerMeow(1.0f);
                lastClickCombo_ = input.clickCombo;
            }
        }
        if (input.rightClicked) {
            idleQuietSec_ = 0.0f;
            triggerPaw(1);
        }
        if (input.middleClicked) {
            idleQuietSec_ = 0.0f;
            triggerPaw(2);
        }
    }
    if (input.clickCombo < 2) lastClickCombo_ = 0;

    const int wy = input.effectiveWheelY();
    const int wx = input.effectiveWheelX();
    const bool wheelBlocked = (state_ == StateKind::SpinFall || paw_.active || stretchOn_);
    if (wheelBlocked) {
        scrollUntilMs_ = -1e9;
        hScrollUntilMs_ = -1e9;
        scrollAccum_ = 0.0f;
        hScrollAccum_ = 0.0f;
    } else {
        const WheelDominantAxis axis = resolveWheelAxis(wy, wx);
        if (axis == WheelDominantAxis::Vertical) {
            const int flipDelta = somersaultDeltaFromWheelY(wy);
            scrollAccum_ += clampf(static_cast<float>(flipDelta), -600.0f, 600.0f);
            scrollDir_ = (flipDelta >= 0) ? 1.0f : -1.0f;
            scrollUntilMs_ = nowMs + 160.0;
            idleQuietSec_ = 0.0f;
        } else if (axis == WheelDominantAxis::Horizontal) {
            hScrollAccum_ += clampf(static_cast<float>(wx), -600.0f, 600.0f);
            hScrollDir_ = (wx >= 0) ? 1.0f : -1.0f;
            hScrollUntilMs_ = nowMs + 220.0;
            idleQuietSec_ = 0.0f;
        }
    }
    scrollRate_ += (std::abs(scrollAccum_) / dt - scrollRate_) * (1.0f - std::exp(-dt / 0.14f));
    scrollAccum_ = 0.0f;
    hScrollRate_ += (std::abs(hScrollAccum_) / dt - hScrollRate_) * (1.0f - std::exp(-dt / 0.14f));
    hScrollAccum_ = 0.0f;
    bool rolling = (!wheelBlocked && nowMs < scrollUntilMs_);
    bool wheelSpinning = (!wheelBlocked && nowMs < hScrollUntilMs_);

    const WheelDominantAxis curAxis = wheelBlocked ? WheelDominantAxis::None : resolveWheelAxis(wy, wx);
    const bool wantRoll = (curAxis == WheelDominantAxis::Vertical) || (rolling && !wheelSpinning);
    const bool wantSpin = (curAxis == WheelDominantAxis::Horizontal) || (wheelSpinning && !wantRoll);
    if (wantRoll && state_ != StateKind::Roll) {
        hScrollUntilMs_ = -1e9;
        wheelSpinning = false;
        turnToActive_ = false;
        startState(StateKind::Roll, 0.15f);
        rollVel_ = 0.0f;
        rollSum_ = 0.0f;
    } else if (wantSpin && state_ != StateKind::WheelSpin) {
        scrollUntilMs_ = -1e9;
        rolling = false;
        turnToActive_ = false;
        startState(StateKind::WheelSpin, 0.15f);
        hSpinVel_ = hScrollDir_ * 1.55f;
        hSpinSum_ = 0.0f;
    }

    // Ignore background Windows AppStarting so resting/sleeping cats aren't bothered.
    bool wantLoading = (input.semanticCursor == CursorSemantic::Wait);
    lastLoading_ = wantLoading;

    if (input.quietSeconds < quietBase_) quietBase_ = 0.0;
    bool moved = (movePx > ((state_ == StateKind::Sleep || state_ == StateKind::LieDown) ? 5.0f : 2.5f));
    if (moved || paw_.active || chaseOut_.state != ChaseState::Idle) {
        quietBase_ = input.quietSeconds;
        idleQuietSec_ = 0.0f;
    } else {
        float relQuiet = static_cast<float>(std::max(0.0, input.quietSeconds - quietBase_));
        idleQuietSec_ = std::max(idleQuietSec_ + dt, relQuiet);
    }

    // State clock advances
    if (state_ == StateKind::SpinFall) {
        stateT_ += dt / cat_clips::meta(CatClipId::SpinFall).duration;
        quietBase_ = input.quietSeconds;
        idleQuietSec_ = 0.0f;
        if (stateT_ >= 1.0f) {
            startState(StateKind::Idle, 0.12f);
            gait_ = 0;
            spinCooldownMs_ = nowMs + 1200.0;
            gestureArmed_ = false;
        }
    } else if (state_ == StateKind::Purr360) {
        stateT_ += dt / cat_clips::meta(CatClipId::Purr360).duration;
        quietBase_ = input.quietSeconds;
        idleQuietSec_ = 0.0f;
        if (std::hypot(targetXZ.x - purrFocusX_, targetXZ.y - purrFocusZ_) > std::max(80.0f, petLen_ * 1.2f / s)) {
            purrAwayTimer_ += dt;
        } else {
            purrAwayTimer_ = 0.0f;
        }
        if (stateT_ >= 1.0f || purrAwayTimer_ > 0.14f) {
            startState(StateKind::Idle, purrAwayTimer_ > 0.14f ? 0.14f : 0.10f);
            gait_ = 0;
            purrCooldownMs_ = nowMs + 1200.0;
        }
    } else if (state_ == StateKind::Wake) {
        float dur = wakeFull_ ? cat_clips::meta(CatClipId::Wake).duration : (0.26f / cat_clips::wakeRiseFrac());
        stateT_ += dt / dur;
        if (wakeFull_ && (movePx > 26.0f || input.speed > 260.0f)) wakeUp(true);
        if (stateT_ >= (wakeFull_ ? 1.0f : cat_clips::wakeRiseFrac())) {
            startState(StateKind::Idle, wakeFull_ ? 0.05f : 0.18f);
            gait_ = 0;
            quietBase_ = input.quietSeconds;
            idleQuietSec_ = 0.0f;
        }
    } else if (state_ == StateKind::Sit) {
        stateT_ += dt / cat_clips::meta(CatClipId::Sit).duration;
        if (moved || chaseOut_.state != ChaseState::Idle) wakeUp(movePx > 26.0f || input.speed > 260.0f);
        else if (wantLoading && !paw_.active) {
            // Calm direct Sit -> Loading transition (zero wake bounce!)
            startState(StateKind::Loading, 0.25f, std::fmod(stateT_, 1.0f));
            loadingHoldSec_ = 0.40f;
        } else if (idleQuietSec_ > 2.2f) {
            startState(StateKind::LieDown, 0.12f, cat_clips::sitMatchFracInLieDown());
        }
    } else if (state_ == StateKind::LieDown || state_ == StateKind::Sleep) {
        auto m = cat_clips::meta(state_ == StateKind::LieDown ? CatClipId::LieDown : CatClipId::Sleep);
        stateT_ += dt / m.duration;
        // Never wake a lying-down or sleeping cat for loading spinners!
        if (moved || chaseOut_.state != ChaseState::Idle) wakeUp(movePx > 26.0f || input.speed > 260.0f);
        else if (state_ == StateKind::LieDown && stateT_ >= 1.0f) startState(StateKind::Sleep, 0.05f);
    } else if (state_ == StateKind::Loading) {
        stateT_ += dt / cat_clips::meta(CatClipId::Loading).duration;
        if (moved || chaseOut_.state != ChaseState::Idle) {
            startState(StateKind::Idle, 0.16f);
            gait_ = 0;
        } else if (wantLoading) {
            loadingHoldSec_ = 0.40f;
        } else {
            loadingHoldSec_ -= dt;
            if (loadingHoldSec_ <= 0.0f) {
                startState(StateKind::Sit, 0.22f, std::fmod(stateT_, 1.0f));
                quietBase_ = std::max(0.0, input.quietSeconds - 1.0);
                idleQuietSec_ = 1.0f;
            }
        }
    } else if (state_ == StateKind::Roll) {
        quietBase_ = input.quietSeconds;
        idleQuietSec_ = 0.0f;
        float targetRate = rolling
            ? scrollDir_ * lerpf(1.15f, 3.0f, smoothstep(250.0f, 4500.0f, scrollRate_))
            : (rollVel_ >= 0.0f ? 1.0f : -1.0f) * std::max(std::abs(rollVel_), 3.3f);
        rollVel_ += (targetRate - rollVel_) * (1.0f - std::exp(-dt / 0.07f));
        float prevTurn = std::floor(stateT_ - 0.9f);
        stateT_ += rollVel_ * dt;
        rollSum_ += std::abs(rollVel_) * dt;
        if (!rolling && std::floor(stateT_ - 0.9f) != prevTurn && rollSum_ > 0.6f) {
            stateT_ = 0.9f;
            startState(StateKind::Idle, 0.26f);
            gait_ = 0;
        }
    } else if (state_ == StateKind::WheelSpin) {
        quietBase_ = input.quietSeconds;
        idleQuietSec_ = 0.0f;
        const float targetRate = wheelSpinning
            ? hScrollDir_ * lerpf(1.25f, 3.2f, smoothstep(80.0f, 2400.0f, hScrollRate_))
            : (hSpinVel_ >= 0.0f ? 1.0f : -1.0f) * std::max(std::abs(hSpinVel_), 2.8f);
        hSpinVel_ += (targetRate - hSpinVel_) * (1.0f - std::exp(-dt / 0.07f));
        const float prevTurn = std::floor(stateT_);
        stateT_ += hSpinVel_ * dt;
        hSpinSum_ += std::abs(hSpinVel_) * dt;
        if (!wheelSpinning && std::floor(stateT_) != prevTurn && hSpinSum_ > 0.6f) {
            stateT_ = 0.0f;
            startState(StateKind::Idle, 0.22f);
            gait_ = 0;
        }
    }

    // Soft pet target averaging
    bool holdPet = (!stretchOn_ && lastGesture_.strokes >= 2 && state_ != StateKind::SpinFall && state_ != StateKind::Purr360);
    if (holdPet) {
        Vec2 gx{lastGesture_.center.x / s, lastGesture_.center.y / (s * kRigSE)};
        if (petBlend_ < 0.02f) petFocusXZ_ = gx;
        else petFocusXZ_ = lerp2(petFocusXZ_, gx, 1.0f - std::exp(-dt / 0.10f));
    }
    petBlend_ += ((holdPet ? 1.0f : 0.0f) - petBlend_) * (1.0f - std::exp(-dt / 0.05f));
    if (petBlend_ < 0.003f) petBlend_ = 0.0f;

    Vec2 chaseAim = lerp2(targetXZ, petFocusXZ_, petBlend_);
    if (state_ == StateKind::Purr360) {
        chaseAim = {purrFocusX_, purrFocusZ_};
    }

    if (state_ == StateKind::SpinFall && stateT_ > 0.05f && stateT_ < 0.40f) {
        float u = std::min(1.0f, dt / std::max(0.05f, (0.40f - stateT_) * 3.6f));
        yaw_ = desiredYaw_ = angleWrap(yaw_ + angleWrap(-45.0f * kDeg - yaw_) * u);
    }

    bool canMove = (state_ != StateKind::SpinFall && state_ != StateKind::Sit &&
                    state_ != StateKind::LieDown && state_ != StateKind::Sleep &&
                    !(state_ == StateKind::Wake && wakeFull_));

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
    cin.movementLocked = !canMove;
    cin.dragging = stretchOn_;
    cin.directFollow = (followMode_ == FollowMode::Direct);
    cin.allowPounce = (!stretchOn_ && !paw_.active && petBlend_ < 0.25f);
    cin.hasOverrideTarget = (petBlend_ > 0.05f || state_ == StateKind::Purr360);
    if (cin.hasOverrideTarget) {
        Vec2 ovXZ = (state_ == StateKind::Purr360) ? Vec2{purrFocusX_, purrFocusZ_} : petFocusXZ_;
        cin.overrideTarget = {ovXZ.x * s, ovXZ.y * s * kRigSE};
    }

    chaseOut_ = chase_.step(cin, dt);
    rootXZ_ = {chaseOut_.position.x / s, chaseOut_.position.y / (s * kRigSE)};
    rootVelXZ_ = {chaseOut_.velocity.x / s, chaseOut_.velocity.y / (s * kRigSE)};
    if (state_ == StateKind::Idle) {
        yaw_ = chaseOut_.facingYaw3D;
        desiredYaw_ = chaseOut_.facingYaw3D;
        yawVel_ = chaseOut_.yawVel3D;
    }
    prevTargetXZ_ = targetXZ;

    if (chaseOut_.state != prevChaseState_) {
        prevChaseState_ = chaseOut_.state;
        if (state_ == StateKind::Idle) {
            float bDur = (chaseOut_.state == ChaseState::PouncePrep || chaseOut_.state == ChaseState::PounceAir)
                ? 0.08f
                : (chaseOut_.state == ChaseState::PounceLand ? 0.06f : 0.14f);
            blend_ = {true, bDur, 0.0f, true};
        }
    }

    float cy = std::cos(yaw_), sy = std::sin(yaw_);
    float fwdSpeed = rootVelXZ_.x * sy + rootVelXZ_.y * cy;
    float latSpeed = rootVelXZ_.x * cy - rootVelXZ_.y * sy;
    float rawSp = std::hypot(fwdSpeed, 0.45f * latSpeed);
    filteredSpeed_ += (rawSp - filteredSpeed_) * (1.0f - std::exp(-dt / 0.045f));

    if (state_ == StateKind::Idle) {
        gait_ = (chaseOut_.state == ChaseState::Idle) ? 0
              : (chaseOut_.state == ChaseState::Walk) ? 1 : 2;
        if (chaseOut_.state == ChaseState::Idle) {
            idlePhase_ += dt / 4.0f;
        }
        gaitPhase_ = std::fmod(chaseOut_.stridePhase / kTau, 1.0f);
    }

    float hopTarget = (chaseOut_.state == ChaseState::AccelerateRun)
        ? (std::max(0.0f, std::sin(gaitPhase_ * kTau)) * 3.0f * clampf(chaseOut_.speedNorm, 0.3f, 1.0f))
        : 0.0f;
    hopHeight_ += (hopTarget - hopHeight_) * (1.0f - std::exp(-dt / 0.03f));

    if (state_ == StateKind::Idle && chaseOut_.state == ChaseState::Idle && chaseOut_.atHome &&
        !paw_.active && !turnToActive_ && petBlend_ <= 0.0f && !stretchOn_) {
        if (wantLoading && idleQuietSec_ > 0.22f) startState(StateKind::Loading, 0.30f);
        else if (!wantLoading && idleQuietSec_ > 1.0f) startState(StateKind::Sit, 0.34f);
    }

    // Evaluate base clip pose
    CatPose pose;
    if (state_ == StateKind::Idle) {
        switch (chaseOut_.state) {
        case ChaseState::PouncePrep:
            pose = cat_clips::sample(CatClipId::PouncePrep, chaseOut_.stateProgress, yaw_);
            break;
        case ChaseState::PounceAir:
            pose = cat_clips::sample(CatClipId::PounceAir, chaseOut_.stateProgress, yaw_);
            pose.root.y += chaseOut_.airHeight / std::max(0.1f, scale_);
            pose.shadow.scale *= chaseOut_.shadowScale;
            pose.shadow.alpha *= chaseOut_.shadowAlpha;
            break;
        case ChaseState::PounceLand:
            pose = cat_clips::sample(CatClipId::PounceLand, chaseOut_.stateProgress, yaw_);
            break;
        case ChaseState::SkidTurn:
            pose = cat_clips::sample(CatClipId::Walk, gaitPhase_, yaw_);
            pose.root.pitch -= 0.16f;
            pose.chest.z -= 4.0f;
            pose.legFL.z += 7.0f;
            pose.legFR.z += 7.0f;
            pose.tail.side += 0.65f * (chaseOut_.facingX >= 0.0f ? -1.0f : 1.0f);
            pose.tail.curlSide += 0.55f * (chaseOut_.facingX >= 0.0f ? -1.0f : 1.0f);
            break;
        case ChaseState::AccelerateRun: {
            CatPose pw = cat_clips::sample(CatClipId::Walk, gaitPhase_, yaw_);
            CatPose pr = cat_clips::sample(CatClipId::Run, gaitPhase_, yaw_);
            float wRun = smoothstep(0.32f, 0.80f, chaseOut_.speedNorm);
            pose = lerpCatPose(pw, pr, wRun);
            break;
        }
        case ChaseState::Walk:
            pose = cat_clips::sample(CatClipId::Walk, gaitPhase_, yaw_);
            break;
        case ChaseState::Idle:
        default:
            pose = cat_clips::sample(CatClipId::Idle, std::fmod(idlePhase_, 1.0f), yaw_);
            break;
        }
    } else if (state_ == StateKind::WheelSpin) {
        pose = cat_clips::sample(CatClipId::Idle, std::fmod(idlePhase_, 1.0f), yaw_);
        const float spinTurns = std::fmod(std::fmod(stateT_, 1.0f) + 1.0f, 1.0f);
        const float spinAngle = kTau * spinTurns;
        const float spinEnv = clampf(smoothstep(0.0f, 0.2f, hSpinSum_), 0.0f, 1.0f);
        pose.root.yaw = spinAngle;
        pose.root.roll = -hScrollDir_ * (8.0f * kDeg) * spinEnv;
        const float hopWave = std::abs(std::sin(spinAngle * 2.0f));
        pose.root.y += 4.5f * hopWave * spinEnv;
        pose.shadow.scale *= 1.0f - 0.07f * hopWave * spinEnv;
        pose.shadow.alpha *= 1.0f - 0.10f * hopWave * spinEnv;
        pose.tail.curlSide = lerpf(pose.tail.curlSide, -hScrollDir_ * 0.45f, spinEnv);
        pose.tail.side += -hScrollDir_ * 0.25f * spinEnv;
        pose.eyes.happy = spinEnv;
        CatPose::Leg* legs[4] = {&pose.legFL, &pose.legFR, &pose.legBL, &pose.legBR};
        constexpr float stepOffsets[4] = {0.0f, 0.5f, 0.5f, 0.0f};
        for (int i = 0; i < 4; ++i) {
            const float lift = std::max(0.0f, std::sin((spinTurns * 4.0f + stepOffsets[i]) * kTau));
            legs[i]->y += 5.5f * lift * spinEnv;
            legs[i]->curl = std::max(legs[i]->curl, 0.45f * lift * spinEnv);
        }
    } else {
        CatClipId cid = CatClipId::Idle;
        switch (state_) {
        case StateKind::Sit:      cid = CatClipId::Sit; break;
        case StateKind::Loading:  cid = CatClipId::Loading; break;
        case StateKind::LieDown:  cid = CatClipId::LieDown; break;
        case StateKind::Sleep:    cid = CatClipId::Sleep; break;
        case StateKind::Wake:     cid = CatClipId::Wake; break;
        case StateKind::SpinFall: cid = CatClipId::SpinFall; break;
        case StateKind::Purr360:  cid = CatClipId::Purr360; break;
        case StateKind::Roll:     cid = CatClipId::Roll; break;
        default: break;
        }
        auto cm = cat_clips::meta(cid);
        float pT = cm.loop ? std::fmod(std::fmod(stateT_, 1.0f) + 1.0f, 1.0f) : std::min(1.0f, stateT_);
        pose = cat_clips::sample(cid, pT, yaw_);
    }

    // Overlay paw slap clip
    if (paw_.active) {
        CatClipId pcid = (paw_.side == 0) ? CatClipId::PawLeft : (paw_.side == 1) ? CatClipId::PawRight : CatClipId::PawBoth;
        float speedMul = pawQueue_.empty() ? 1.0f : 1.7f;
        paw_.t += dt / cat_clips::meta(pcid).duration * (paw_.t < cat_clips::kPawHitFrac ? speedMul : speedMul * 1.25f);
        if (paw_.t >= cat_clips::kPawHitFrac && !paw_.hit) {
            paw_.hit = true;
            paw_.hx = targetXZ.x;
            paw_.hz = targetXZ.y;
        }
        if (!pawQueue_.empty() && paw_.hit && paw_.t > cat_clips::kPawHitFrac + 0.08f) {
            int nxt = pawQueue_.front();
            pawQueue_.pop_front();
            paw_ = {true, nxt, 0.1f, false, true, 0, 0, paw_.mv, 0, 0};
            blend_ = {true, 0.07f, 0.0f, true};
        }
        if (paw_.t >= 1.0f) {
            paw_.active = false;
            idleQuietSec_ = 0.0f;
        } else {
            CatPose mp = cat_clips::sample(pcid, paw_.t, yaw_);
            CatPose bp = cat_clips::sample(pcid, 0.0f, yaw_);
            float env = (paw_.chained ? 1.0f : smoothstep(0.0f, 0.1f, paw_.t)) * (1.0f - smoothstep(0.76f, 1.0f, paw_.t));
            auto blendLeg = [&](CatPose::Leg& dst, const CatPose::Leg& src) {
                dst.x = lerpf(dst.x, src.x, env);
                dst.y = lerpf(dst.y, src.y, env);
                dst.z = lerpf(dst.z, src.z, env);
                dst.curl = lerpf(dst.curl, src.curl, env);
            };
            if (paw_.side == 0 || paw_.side == 2) blendLeg(pose.legFL, mp.legFL);
            if (paw_.side == 1 || paw_.side == 2) blendLeg(pose.legFR, mp.legFR);
            pose.chest.y += (mp.chest.y - bp.chest.y) * 0.75f;
            pose.chest.z += (mp.chest.z - bp.chest.z) * 0.75f;
            pose.head.y += (mp.head.y - bp.head.y) * 0.85f;
            pose.head.z += (mp.head.z - bp.head.z) * 0.85f;
            pose.head.pitch += (mp.head.pitch - bp.head.pitch) * 0.85f;
            pose.head.roll += (mp.head.roll - bp.head.roll) * 0.85f;
            pose.fx.impactL = mp.fx.impactL;
            pose.fx.impactR = mp.fx.impactR;
        }
    }

    // Overlay yarn-pushing stretch pose while dragging (aimed at bottom-right yarn ball, NEVER cursor!).
    Vec2 yarnWorldTarget = yarnActive_
        ? Vec2{yarnX_, yarnZ_}
        : Vec2{computeDragPropPos(cursorPos_, monitorRect_, scale_, dpiScale_, 26.0f).x / s,
               computeDragPropPos(cursorPos_, monitorRect_, scale_, dpiScale_, 26.0f).y / (s * kRigSE)};
    bool nearYarn = (chaseOut_.state != ChaseState::PounceAir &&
                     std::hypot(yarnWorldTarget.x - rootXZ_.x, yarnWorldTarget.y - rootXZ_.y) < kReach + 38.0f);
    stretchTime_ += dt;
    stretchBlend_ += (((stretchOn_ && nearYarn && state_ == StateKind::Idle &&
                        chaseOut_.state != ChaseState::PouncePrep &&
                        chaseOut_.state != ChaseState::PounceAir) ? 1.0f : 0.0f) - stretchBlend_) *
                     (1.0f - std::exp(-dt / 0.075f));
    if (stretchBlend_ > 0.01f) {
        CatPose st = cat_clips::sampleStretch(std::fmod(stretchTime_ / 2.8f, 1.0f), stretchHeight_);
        pose = lerpCatPose(pose, st, stretchBlend_ * 0.92f);
    }

    // Overlay scream / MEOW! bubble
    if (meowActive_) {
        meowT_ += dt / cat_clips::meta(CatClipId::Meow).duration;
        meowClock_ += dt;
        meowLoud_ += (meowTargetLoud_ - meowLoud_) * (1.0f - std::exp(-dt / 0.05f));
        idleQuietSec_ = std::min(idleQuietSec_, 0.1f);
        if (meowT_ >= 1.0f || state_ == StateKind::SpinFall) meowActive_ = false;
        else cat_clips::applyMeow(pose, cat_clips::meowEnvelope(meowT_), meowLoud_, meowClock_);
    }

    // Quintic pose-transition blender (prevents popping between clips!)
    std::array<float, kCatBlendFields> curArr{};
    packCatBlend(pose, curArr);
    if (!poseHistInit_) {
        prevPose_ = prevPrevPose_ = curArr;
        poseHistInit_ = true;
    }
    if (blend_.active) {
        if (blend_.fresh) {
            blend_.fresh = false;
            for (size_t k = 0; k < kCatBlendFields; ++k) {
                float d = prevPose_[k] - curArr[k];
                float v = (prevPose_[k] - prevPrevPose_[k]) / std::max(1e-4f, lastDt_);
                if (isAngleBlendField(k)) {
                    d = angleWrap(d);
                    v = angleWrap(prevPose_[k] - prevPrevPose_[k]) / std::max(1e-4f, lastDt_);
                }
                float cap = 3.0f * std::abs(d) / std::max(1e-3f, blend_.dur);
                blendDelta_[k] = d;
                blendVel_[k] = (v >= 0 ? 1.0f : -1.0f) * std::min(std::abs(v), (v * d > 0.0f) ? cap * 0.5f : cap);
            }
        }
        blend_.t += dt;
        auto [h0, h1] = quinticBlendWeights(blend_.dur, blend_.t);
        auto [t0, t1] = quinticBlendWeights(blend_.dur * 1.6f, blend_.t);
        for (size_t k = 0; k < kCatBlendFields; ++k) {
            if (isTailBlendField(k)) curArr[k] += blendDelta_[k] * t0 + blendVel_[k] * t1;
            else curArr[k] += blendDelta_[k] * h0 + blendVel_[k] * h1;
        }
        unpackCatBlend(curArr, pose);
        pose.eyes.open = clampf(pose.eyes.open, 0.0f, 1.25f);
        pose.eyes.happy = clampf(pose.eyes.happy, 0.0f, 1.0f);
        pose.eyes.dizzy = clampf(pose.eyes.dizzy, 0.0f, 1.0f);
        if (blend_.t >= blend_.dur * 1.6f) blend_.active = false;
    }
    prevPrevPose_ = prevPose_;
    prevPose_ = curArr;
    lastDt_ = dt;

    // Shared FX phases
    fxPhase_ = (state_ == StateKind::Sleep || state_ == StateKind::SpinFall || state_ == StateKind::Purr360)
        ? pose.fx.phase : std::fmod(fxPhase_ + dt * 0.35f, 1.0f);
    pose.fx.phase = fxPhase_;
    if (state_ == StateKind::SpinFall) dizzyEyePhase_ = pose.eyes.phase;
    else pose.eyes.phase = dizzyEyePhase_;

    spinnerAlpha_ += ((wantLoading ? 1.0f : 0.0f) - spinnerAlpha_) * (1.0f - std::exp(-dt / 0.06f));
    if (spinnerAlpha_ < 0.004f) { spinnerAlpha_ = 0.0f; spinPhase_ = 0.0f; }
    else spinPhase_ += dt * 1.25f;
    pose.spinner.alpha = std::min(1.0f, spinnerAlpha_ * 1.02f);
    pose.spinner.phase = std::fmod(0.75f + spinPhase_, 1.0f);

    updateInertia(pose, dt, velXZ, chaseAim, input.speed);

    wakeBounce_ = std::max(0.0f, wakeBounce_ - dt / 0.30f);
    float tiltHop = (state_ == StateKind::Idle) ? 4.5f * smoothstep(9.0f, 15.0f, std::abs(yawVel_)) : 0.0f;
    float totalHop = hopHeight_ + 11.0f * std::sin(kTau * wakeBounce_) + tiltHop;
    if (totalHop > 0.0f) {
        pose.root.y += totalHop;
        pose.shadow.scale *= 1.0f - 0.012f * totalHop;
        pose.shadow.alpha *= 1.0f - 0.015f * totalHop;
    }

    bool forceAir = (chaseOut_.state == ChaseState::PouncePrep ||
                     chaseOut_.state == ChaseState::PounceAir ||
                     chaseOut_.state == ChaseState::PounceLand ||
                     chaseOut_.state == ChaseState::SkidTurn);
    updateFootLocks(pose, dt, forceAir, totalHop);

    pose.root.yaw += yaw_;
    currentPose_ = pose;
    charWorldPos_ = chaseOut_.position;

    updateYarn(input, dt);
}

double CatTheme::recommendedHz(int maxFps) const {
    if (yarnActive_ || meowActive_ || paw_.active || stretchBlend_ > 0.05f ||
        chaseOut_.state != ChaseState::Idle ||
        state_ == StateKind::SpinFall || state_ == StateKind::Purr360 ||
        state_ == StateKind::Roll || state_ == StateKind::WheelSpin ||
        filteredSpeed_ > 2.5f || std::abs(yawVel_) > 0.15f) {
        return static_cast<double>(std::min(maxFps, 120));
    }
    if (state_ == StateKind::Sleep) return 15.0;
    if (state_ == StateKind::LieDown || state_ == StateKind::Sit) return 24.0;
    return std::min(maxFps, 60);
}

LayerRequest CatTheme::characterLayerRequest() const {
    LayerRequest req{};
    req.visible = initializedPos_;
    int side = std::max(240, static_cast<int>(std::ceil(300.0f * scale_)));
    req.width = side;
    req.height = side;
    req.screenX = static_cast<int>(std::round(charWorldPos_.x - (side * 0.50f) * dpiScale_));
    req.screenY = static_cast<int>(std::round(charWorldPos_.y - (side * 0.75f) * dpiScale_));
    req.alpha = 255;
    return req;
}

void CatTheme::solveRig(const CatPose& pose, CatSolvedRig& out) const {
    float sq = clampf(pose.root.squash, 0.4f, 2.0f);
    float kx = 1.0f / std::sqrt(sq);
    float piv = pose.root.pivotY;
    float cy = std::cos(pose.root.yaw), sy = std::sin(pose.root.yaw);
    float cp = std::cos(pose.root.pitch), sp = std::sin(pose.root.pitch);
    float cr = std::cos(pose.root.roll), sr = std::sin(pose.root.roll);

    auto rotRoot = [&](Vec3 v) -> Vec3 {
        float x1 = v.x * cr - v.y * sr;
        float y1 = v.x * sr + v.y * cr;
        float y2 = y1 * cp - v.z * sp;
        float z2 = y1 * sp + v.z * cp;
        return {x1 * cy + z2 * sy, y2, -x1 * sy + z2 * cy};
    };
    out.rootBasisX = rotRoot({1, 0, 0});
    out.rootBasisY = rotRoot({0, 1, 0});
    out.rootBasisZ = rotRoot({0, 0, 1});
    out.kx = kx; out.sq = sq;

    Vec3 pel{pose.pelvis.x, pose.pelvis.y, pose.pelvis.z};
    Vec3 che{pose.chest.x, pose.chest.y, pose.chest.z};
    Vec3 spineDiff = che - pel;
    Vec3 spineU = norm3(spineDiff, {0, 0, 1});
    float spineLen = len3(spineDiff);
    float up = smoothstep(0.05f, 0.85f, spineU.y);
    Vec3 fwd = norm3({spineDiff.x, 0.0f, std::max(spineDiff.z, -6.0f) + 9.0f + 6.0f * up}, {0, 0, 1});
    Vec3 sideAx{fwd.z, 0.0f, -fwd.x};
    Vec3 back = norm3(Vec3{-fwd.x * up, 1.0f - up, -fwd.z * up} - spineU * dot3(Vec3{-fwd.x * up, 1.0f - up, -fwd.z * up}, spineU), {0, 1, 0});
    Vec3 midLocal = lerp3(pel, che, 0.5f) + back * clampf(1.5f + (28.0f - spineLen) * 0.35f, -2.0f, 7.0f);

    float lift = 0.0f;
    auto ptRaw = [&](Vec3 v) -> Vec3 {
        Vec3 r = rotRoot({v.x * kx, v.y * sq - piv, v.z * kx});
        return {r.x + pose.root.x, r.y + piv + pose.root.y, r.z + pose.root.z};
    };
    lift = std::max(0.0f, 8.0f - std::min(ptRaw(pel).y - pose.root.y, ptRaw(che).y - pose.root.y));
    auto pt = [&](Vec3 v) -> Vec3 {
        Vec3 p = ptRaw(v);
        p.y += lift;
        return p;
    };

    out.root = {pose.root.x, pose.root.y, pose.root.z};
    out.pelvis = pt(pel);
    out.chest = pt(che);
    out.mid = pt(midLocal);
    out.spine = pt(lerp3(lerp3(pel, che, 0.5f), midLocal, 0.5f));
    out.back = rotRoot(back);
    out.upFactor = up;
    out.spineLen = spineLen;

    Vec3 neckCtlLocal = che + spineU * 6.0f;
    out.neckCtl = pt(neckCtlLocal);

    // Head axes
    float hy = pose.head.yaw, hp = pose.head.pitch, hr = pose.head.roll;
    float chy = std::cos(hy), shy = std::sin(hy);
    float chp = std::cos(hp), shp = std::sin(hp);
    float chr = std::cos(hr), shr = std::sin(hr);
    auto rotHead = [&](Vec3 v) -> Vec3 {
        float x1 = v.x * chr - v.y * shr;
        float y1 = v.x * shr + v.y * chr;
        float y2 = y1 * chp - v.z * shp;
        float z2 = y1 * shp + v.z * chp;
        return {x1 * chy + z2 * shy, y2, -x1 * shy + z2 * chy};
    };
    out.headAxX = out.rootVec(rotHead({kHeadScale, 0, 0}));
    out.headAxY = out.rootVec(rotHead({0, kHeadScale, 0}));
    out.headAxZ = out.rootVec(rotHead({0, 0, kHeadScale}));
    out.head = pt(lerp3(che, {pose.head.x, pose.head.y, pose.head.z}, kHeadPull));
    float headFloor = std::hypot(out.headAxX.y * kSkullR.x, out.headAxY.y * kSkullR.y, out.headAxZ.y * kSkullR.z);
    out.head.y += std::max(0.0f, headFloor - (out.head.y - pose.root.y));
    out.neck = lerp3(out.neckCtl, out.head, 0.45f);

    // Legs with 2-bone analytical IK
    auto solveLeg = [&](CatSolvedLeg& leg, const CatPose::Leg& in, float side, bool front) {
        Vec3 base = front ? che : pel;
        float roll = front ? pose.chest.roll : pose.pelvis.roll;
        float crl = std::cos(roll), srl = std::sin(roll);
        float c0 = side * (front ? 8.6f : (9.2f + 2.0f * up));
        float u0 = -(front ? (5.0f + up) : (5.0f - 4.0f * up));
        float f0 = front ? (1.0f + 9.5f * up) : (2.5f * up);
        Vec3 hipLocal = Vec3{base.x, base.y + c0 * srl + u0 * crl, base.z} +
                        sideAx * (c0 * crl - u0 * srl) + fwd * f0;
        Vec3 tgt{in.x, in.y + 4.6f, in.z};
        Vec3 diff = norm3(tgt - hipLocal, {0, -1, 0});
        float sgn = front ? -1.0f : 1.0f;
        Vec3 pole = cross3(diff, sideAx) * sgn + (front ? Vec3{0, 1, 0} : fwd) * (0.7f * sgn * dot3(diff, sideAx) * dot3(diff, sideAx)) + sideAx * (0.28f * side);
        IK2BoneResult ik = solve2BoneIK(hipLocal, tgt, front ? kUpperLen : kThighLen, front ? kForeLen : kShinLen, pole);
        float airLift = smoothstep(4.0f, 16.0f, in.y);
        Vec3 baseDir = norm3(Vec3{0.1f * side, 0, 1} + fwd * 0.6f);
        Vec3 shinDir = norm3(norm3(ik.paw - ik.knee, {0, -1, 0}) + (front ? fwd * 0.9f : Vec3{0, 0, 0}));
        Vec3 dir = norm3(lerp3(baseDir, shinDir, airLift * 0.85f), baseDir);
        dir = norm3(lerp3(dir, {0, -1, -0.25f}, clampf(in.curl, 0.0f, 1.0f) * 0.8f), baseDir);
        Vec3 footLocal = ik.paw + dir * 1.8f;
        footLocal.y -= 0.2f;
        leg.hip = pt(hipLocal);
        leg.knee = pt(ik.knee);
        leg.paw = pt(ik.paw);
        leg.foot = pt(footLocal);
        leg.toe = pt(footLocal + dir * 6.5f);
        leg.dir = dir;
        leg.side = side;
        leg.front = front;
    };
    solveLeg(out.legFL, pose.legFL,  1.0f, true);
    solveLeg(out.legFR, pose.legFR, -1.0f, true);
    solveLeg(out.legBL, pose.legBL,  1.0f, false);
    solveLeg(out.legBR, pose.legBR, -1.0f, false);

    // 12-segment ground-colliding tail chain
    float segLen = kTailLen / static_cast<float>(kTailSegs);
    Vec3 tDir{-fwd.x * std::cos(pose.tail.lift), std::sin(pose.tail.lift), -fwd.z * std::cos(pose.tail.lift)};
    Vec3 tUp{fwd.x * std::sin(pose.tail.lift), std::cos(pose.tail.lift), fwd.z * std::sin(pose.tail.lift)};
    tDir = norm3(rotRoot(rotateAroundAxis3(tDir, {0, 1, 0}, -pose.tail.side)));
    tUp = norm3(rotRoot(rotateAroundAxis3(tUp, {0, 1, 0}, -pose.tail.side)));
    Vec3 tStart = pt(pel - spineU * (9.0f + up) - fwd * (3.0f + 7.0f * up) + back * (3.0f * (1.0f - up)));
    float ground = clampf(pose.tail.ground, 0.0f, 1.0f);
    if (ground > 0.0f) tStart.y = std::max(tStart.y, lerpf(tStart.y, pose.root.y + tailRadiusAt(0.0f), ground));
    out.tail.clear();
    out.tail.push_back(tStart);

    float prevWave = 0.0f;
    Vec3 flatBack = norm3(rotRoot(rotateAroundAxis3({-fwd.x, 0, -fwd.z}, {0, 1, 0}, -pose.tail.side)), {0, 0, 1});
    Vec2 prevXZ{flatBack.x, flatBack.z};
    for (int i = 1; i <= kTailSegs; ++i) {
        Vec3 right = cross3(tUp, tDir);
        float u = static_cast<float>(i) / static_cast<float>(kTailSegs);
        float w = pose.tail.wave * std::sin(pose.tail.phase - 3.6f * u) * (0.15f + 0.85f * u);
        float dSide = pose.tail.curlSide / kTailSegs + (w - prevWave);
        float dUp = pose.tail.curlUp / kTailSegs;
        prevWave = w;

        Vec3 td = norm3(tDir - right * std::tan(clampf(dSide, -1.2f, 1.2f)));
        Vec3 nDir = norm3(td * std::cos(dUp) + tUp * std::sin(dUp));
        Vec3 nUp = norm3(tUp - td * (std::sin(dUp) / std::max(0.2f, std::cos(dUp))));
        nUp = norm3(nUp - nDir * dot3(nUp, nDir), {0, 1, 0});
        Vec3 prevP = out.tail.back();
        Vec3 nextP = prevP + nDir * segLen;
        float floorY = pose.root.y + tailRadiusAt(static_cast<float>(i));
        if (ground > 0.0f && nextP.y < floorY) {
            Vec3 origP = nextP;
            Vec3 origUp = nUp;
            float hit = std::min(1.0f, (floorY - nextP.y) / segLen);
            float ly = lerpf(nextP.y, floorY, ground);
            float dy = clampf(ly - prevP.y, -segLen, segLen);
            float horiz = std::sqrt(std::max(0.05f, segLen * segLen - dy * dy));
            float push = std::max(0.0f, 0.45f - (nDir.x * prevXZ.x + nDir.z * prevXZ.y));
            Vec2 dirXZ{nDir.x + prevXZ.x * push, nDir.z + prevXZ.y * push};
            float dLen = std::max(1e-4f, length2(dirXZ));
            nextP = {prevP.x + dirXZ.x / dLen * horiz, ly, prevP.z + dirXZ.y / dLen * horiz};
            nDir = norm3(nextP - prevP);
            nUp = norm3(origUp + Vec3{0, 1, 0} * (3.0f * hit * ground));
            nUp = norm3(nUp - nDir * dot3(nUp, nDir), {0, 1, 0});
            if (ground < 1.0f) {
                nextP = lerp3(origP, nextP, ground);
                nDir = norm3(nextP - prevP);
                nUp = norm3(lerp3(origUp, nUp, ground));
            }
        }
        float hl = std::hypot(nDir.x, nDir.z);
        Vec2 nXZ{prevXZ.x * (1.0f - hl) + nDir.x, prevXZ.y * (1.0f - hl) + nDir.z};
        float nl = std::max(1e-4f, length2(nXZ));
        prevXZ = {nXZ.x / nl, nXZ.y / nl};
        tDir = nDir; tUp = nUp;
        out.tail.push_back(nextP);
    }

    EarSlice elTip = evalCatEar(1.0f, pose.earL, 0.0f);
    EarSlice elBase = evalCatEar(1.0f, pose.earL, 25.0f);
    EarSlice erTip = evalCatEar(-1.0f, pose.earR, 0.0f);
    EarSlice erBase = evalCatEar(-1.0f, pose.earR, 25.0f);
    out.earLTip = out.headPt(elTip.x, elTip.y, elTip.z);
    out.earLBase = out.headPt(elBase.x, elBase.y, elBase.z);
    out.earRTip = out.headPt(erTip.x, erTip.y, erTip.z);
    out.earRBase = out.headPt(erBase.x, erBase.y, erBase.z);
}

void CatTheme::buildSdf(const CatSolvedRig& rig, const CatPose& pose, float scale, bool hiRes) {
    sdf_.clear();
    int dirStep = hiRes ? 1 : 2;

    Vec3 bx = rig.rootBasisX * rig.kx;
    Vec3 by = rig.rootBasisY * rig.sq;
    Vec3 bz = rig.rootBasisZ * rig.kx;
    auto addIso = [&](uint8_t part, Vec3 p, float r, float fy, bool hasF) {
        return sdf_.addEllipsoid(part, p, bx, by, bz, r, r, r, fy, hasF);
    };

    float floorY = pose.root.y;
    float spineScale = clampf(std::pow(28.0f / std::max(8.0f, rig.spineLen), 0.25f), 0.93f, 1.13f);
    float up = rig.upFactor;
    float rPel = lerpf(14.8f, 19.0f, up) * spineScale;
    float rMid = lerpf(14.4f, 19.0f, up) * spineScale;
    float rChe = lerpf(14.6f, 16.4f, up) * spineScale;
    float rNek = lerpf(10.6f, 12.6f, up);

    int bFirst = sdf_.atomCount();
    int spineN = hiRes ? 8 : 5;
    int neckN = hiRes ? 6 : 3;
    for (int i = 0; i <= spineN; ++i) {
        float u = static_cast<float>(i) / static_cast<float>(spineN);
        float r = (1 - u) * (1 - u) * rPel + 2 * u * (1 - u) * rMid + u * u * rChe;
        addIso(kPartBody, quadBez3(rig.pelvis, rig.mid, rig.chest, u), r, floorY, true);
    }
    int chestIdx = bFirst + spineN;
    for (int i = 1; i <= neckN; ++i) {
        float u = static_cast<float>(i) / static_cast<float>(neckN);
        addIso(kPartBody, quadBez3(rig.chest, rig.neckCtl, rig.head, u), lerpf(rChe, rNek, std::sqrt(u)), floorY, true);
    }
    sdf_.addPartGroup(kPartBody, bFirst, sdf_.atomCount() - 1, 0);

    const CatSolvedLeg* legs[4] = {&rig.legFL, &rig.legFR, &rig.legBL, &rig.legBR};
    for (int li = 0; li < 4; ++li) {
        const auto& L = *legs[li];
        uint8_t part = static_cast<uint8_t>(kPartLegFL + li);
        Vec3 rootAttach = lerp3(L.hip, L.front ? rig.chest : rig.pelvis, 0.22f);
        Vec3 ctrl = L.knee * 1.7f - (L.hip + L.paw) * 0.35f;
        float r0 = L.front ? 7.4f : lerpf(8.6f, 12.0f, up);
        float r1 = L.front ? 6.4f : lerpf(7.2f, 9.5f, up);
        float r2 = 5.1f;
        int lf = sdf_.atomCount();
        int ln = hiRes ? 6 : 4;
        for (int i = 0; i <= ln; ++i) {
            float u = static_cast<float>(i) / static_cast<float>(ln);
            addIso(part, quadBez3(rootAttach, ctrl, L.paw, u), (1 - u) * (1 - u) * r0 + 2 * u * (1 - u) * r1 + u * u * r2, floorY, true);
        }
        Vec3 fd = rig.rootVec(L.dir);
        Vec3 fs = rig.rootVec(norm3(cross3({0, 1, 0}, L.dir), {1, 0, 0}));
        Vec3 fperp = cross3(fd, fs);
        sdf_.addEllipsoid(part, L.foot, norm3(fs), norm3(fperp), norm3(fd), 5.2f, 4.5f, 7.0f, floorY, true);
        sdf_.addPartGroup(part, lf, sdf_.atomCount() - 1, 1);
    }

    int tf = sdf_.atomCount();
    for (int i = 0; i <= kTailSegs; ++i) {
        addIso(kPartTail, rig.tail[i], tailRadiusAt(static_cast<float>(i)), floorY, true);
    }
    sdf_.addPartGroup(kPartTail, tf, sdf_.atomCount() - 1, 1);

    int skIdx = sdf_.addEllipsoid(kPartSkull, rig.head, rig.headAxX, rig.headAxY, rig.headAxZ, kSkullR.x, kSkullR.y, kSkullR.z, floorY, false);
    sdf_.addPartGroup(kPartSkull, skIdx, skIdx, 2);

    auto addEar = [&](uint8_t part, float side, const CatPose::Ear& ear) {
        int ef = sdf_.atomCount();
        int en = hiRes ? 10 : 6;
        for (int i = 0; i < en; ++i) {
            float u = static_cast<float>(i) / static_cast<float>(en - 1);
            EarSlice es = evalCatEar(side, ear, 25.0f * (0.4f * u + 0.6f * u * u));
            float ca = std::cos(es.a), sa = std::sin(es.a);
            float cb = std::cos(es.b), sb = std::sin(es.b);
            auto eAx = [&](float x, float y, float z) -> Vec3 {
                float y1 = y * ca - z * sa;
                float z1 = y * sa + z * ca;
                float x2 = x * cb - y1 * sb;
                float y2 = x * sb + y1 * cb;
                return rig.headAxX * x2 + rig.headAxY * y2 + rig.headAxZ * z1;
            };
            sdf_.addEllipsoid(part, rig.headPt(es.x, es.y, es.z), eAx(1, 0, 0), eAx(0, 1, 0), eAx(0, 0, 1), es.hw, es.hh, es.th, floorY, false);
        }
        sdf_.addPartGroup(part, ef, sdf_.atomCount() - 1, 3);
        int cap = sdf_.addEllipsoid(kPartSkull, rig.head, rig.headAxX, rig.headAxY, rig.headAxZ,
                                    kSkullR.x * 0.995f, kSkullR.y * 0.995f, kSkullR.z * 0.995f, floorY, false);
        sdf_.addPartGroup(part, cap, cap, 0);
    };
    addEar(kPartEarL, 1.0f, pose.earL);
    addEar(kPartEarR, -1.0f, pose.earR);

    sdf_.computeSupport(dirStep);
    ProjPt tipL = project22(rig.earLTip);
    ProjPt tipR = project22(rig.earRTip);
    sdf_.buildField(scale, dirStep, pose.root.y, rig.upFactor, pose.pelvis.y, pose.root.roll, 2.0f,
                    {tipL.x, tipL.y}, {tipR.x, tipR.y}, chestIdx, true);
}

void CatTheme::drawTabbyStripes(Canvas2D& canvas, const CatSolvedRig& rig, const CatPose& pose, bool hiRes) const {
    const ColorF stripe = ColorF::fromHex(0xC55F14);
    int segs = hiRes ? 24 : 14;
    Path2D path;

    auto addRingBand = [&](Vec3 center, Vec3 axisDir, Vec3 baseNormal, float radius, float arcSpan, float halfW, int sCount, float bias) {
        Vec3 u = norm3(baseNormal - axisDir * dot3(baseNormal, axisDir), {0, 1, 0});
        Vec3 v = cross3(axisDir, u);
        appendProjectedBand(path, sdf_, [&](float k) {
            float ang = k * arcSpan;
            Vec3 n = u * std::cos(ang) + v * std::sin(ang);
            return std::tuple<Vec3, Vec3, Vec3>{center + n * radius, n, axisDir};
        }, halfW, sCount, bias, true);
    };

    float up = rig.upFactor;
    float sc = clampf(std::pow(28.0f / std::max(8.0f, rig.spineLen), 0.25f), 0.93f, 1.13f);
    float rP = lerpf(14.8f, 19.0f, up) * sc;
    float rM = lerpf(14.4f, 19.0f, up) * sc;
    float rC = lerpf(14.6f, 16.4f, up) * sc;
    static const float kSpineBands[5][3] = {
        {-0.02f, 1.50f, 1.9f}, {0.24f, 1.95f, 2.1f}, {0.49f, 1.50f, 2.1f},
        {0.74f, 1.95f, 2.1f}, {0.98f, 1.45f, 1.9f}
    };
    for (const auto& b : kSpineBands) {
        float u = b[0];
        Vec3 c = quadBez3(rig.pelvis, rig.mid, rig.chest, u);
        float uc = clampf(u, 0.0f, 1.0f);
        Vec3 t = norm3(quadBez3(rig.pelvis, rig.mid, rig.chest, std::min(1.0f, uc + 0.05f)) -
                       quadBez3(rig.pelvis, rig.mid, rig.chest, std::max(0.0f, uc - 0.05f)));
        float r = (1 - u) * (1 - u) * rP + 2 * u * (1 - u) * rM + u * u * rC;
        addRingBand(c, t, rig.back, r, b[1], b[2], segs, 4.0f);
    }

    // Leg tabby rings
    const CatSolvedLeg* legs[4] = {&rig.legFL, &rig.legFR, &rig.legBL, &rig.legBR};
    for (const auto* L : legs) {
        Vec3 attach = lerp3(L->hip, L->front ? rig.chest : rig.pelvis, 0.22f);
        Vec3 ctrl = L->knee * 1.7f - (L->hip + L->paw) * 0.35f;
        Vec3 out = rig.rootDir({L->side, 0, 0.35f});
        float r0 = L->front ? 7.4f : lerpf(8.6f, 12.0f, up);
        float r1 = L->front ? 6.4f : lerpf(7.2f, 9.5f, up);
        for (float u : {0.56f, 0.86f}) {
            Vec3 c = quadBez3(attach, ctrl, L->paw, u);
            Vec3 t = norm3(quadBez3(attach, ctrl, L->paw, std::min(1.0f, u + 0.05f)) -
                           quadBez3(attach, ctrl, L->paw, std::max(0.0f, u - 0.05f)));
            float r = (1 - u) * (1 - u) * r0 + 2 * u * (1 - u) * r1 + u * u * 5.1f;
            addRingBand(c, t, out, r, 1.35f, 1.35f, 10, 2.5f);
        }
    }

    // Tail rings
    for (float idx : {2.5f, 4.7f, 6.9f, 9.1f}) {
        int i = static_cast<int>(std::floor(idx));
        float f = idx - static_cast<float>(i);
        Vec3 c = lerp3(rig.tail[i], rig.tail[i + 1], f);
        Vec3 t = norm3(rig.tail[i + 1] - rig.tail[i], {0, 1, 0});
        appendProjectedBand(path, sdf_, [&](float k) {
            float ang = k * 1.75f;
            Vec3 u = norm3(Vec3{0, kRigSE, kRigCE} - t * dot3({0, kRigSE, kRigCE}, t), {0, 1, 0});
            Vec3 v = cross3(t, u);
            Vec3 n = u * std::cos(ang) + v * std::sin(ang);
            return std::tuple<Vec3, Vec3, Vec3>{c + n * tailRadiusAt(idx), n, t};
        }, 1.25f, 10, 2.0f, false);
    }
    if (!path.empty()) canvas.fillPath(path, stripe);

    // Dark orange tail tip
    ProjPt tipP = project22(rig.tail[kTailSegs]);
    if (sdf_.depthAt(tipP.x, tipP.y, 1u << kPartTail) < tipP.depth + 1.0f) {
        Path2D tip;
        for (float idx : {10.9f, 11.4f, 12.0f}) {
            int i = std::min(kTailSegs - 1, static_cast<int>(std::floor(idx)));
            ProjPt q = project22(lerp3(rig.tail[i], rig.tail[i + 1], idx - i));
            tip.addCircle({q.x, q.y}, tailRadiusAt(idx) + 0.9f, 12);
        }
        canvas.fillPath(tip, stripe);
    }

    // Head cheek stripes & forehead M stripes
    Vec3 hx = norm3(rig.headAxX), hy = norm3(rig.headAxY), hz = norm3(rig.headAxZ);
    auto skullSurf = [&](float az, float el) -> std::pair<Vec3, Vec3> {
        float lx = kSkullR.x * std::sin(az);
        float ly = kSkullR.y * std::cos(az) * std::sin(el);
        float lz = kSkullR.z * std::cos(az) * std::cos(el);
        float nx = lx / (kSkullR.x * kSkullR.x);
        float ny = ly / (kSkullR.y * kSkullR.y);
        float nz = lz / (kSkullR.z * kSkullR.z);
        return {rig.headPt(lx, ly, lz), norm3(hx * nx + hy * ny + hz * nz)};
    };
    auto addHeadBand = [&](Path2D& dst, float az0, float el0, float az1, float el1, float hw, int sCount) {
        appendProjectedBand(dst, sdf_, [&](float k) {
            float u = (k + 1.0f) * 0.5f;
            auto [p, n] = skullSurf(lerpf(az0, az1, u), lerpf(el0, el1, u));
            auto [p2, n2] = skullSurf(lerpf(az0, az1, u + 0.03f), lerpf(el0, el1, u + 0.03f));
            (void)n2;
            return std::tuple<Vec3, Vec3, Vec3>{p, n, norm3(cross3(p2 - p, n))};
        }, hw, sCount, 1.2f, true);
    };

    Path2D hp;
    for (float side : {1.0f, -1.0f}) {
        addHeadBand(hp, side * 0.98f, 0.02f, side * 1.50f, -0.25f, 1.25f, 8);
        addHeadBand(hp, side * 0.94f, -0.42f, side * 1.42f, -0.95f, 1.20f, 8);
        addHeadBand(hp, side * 0.36f, 1.85f, side * 0.42f, 2.75f, 1.50f, 10);
    }
    addHeadBand(hp, 0.0f, 1.75f, 0.0f, 2.95f, 1.70f, 12);
    if (!hp.empty()) canvas.fillPath(hp, stripe);

    float foreVis = 1.0f - clampf(pose.spinner.alpha, 0.0f, 1.0f);
    if (foreVis > 0.01f) {
        Path2D mp;
        addHeadBand(mp, 0.0f, 0.62f, 0.0f, 1.60f, 1.70f, 12);
        for (float side : {1.0f, -1.0f}) addHeadBand(mp, side * 0.27f, 0.68f, side * 0.30f, 1.50f, 1.50f, 12);
        if (!mp.empty()) canvas.fillPath(mp, stripe.withAlpha(foreVis));
    }
}

void CatTheme::drawCatFace(Canvas2D& canvas, const CatSolvedRig& rig, const CatPose& pose, float scale, bool hiRes) const {
    const CoatPalette coat = getCoat(variantIndex_ == 1);
    float minW = 0.95f / std::max(0.35f, scale);
    float open = clampf(pose.eyes.open, 0.0f, 1.25f);
    float happy = clampf(pose.eyes.happy, 0.0f, 1.0f);
    float dizzy = clampf(pose.eyes.dizzy, 0.0f, 1.0f);

    SkullDecalProjector proj;
    for (float side : {1.0f, -1.0f}) {
        proj.setup(sdf_, rig.head, rig.headAxX, rig.headAxY, rig.headAxZ, kSkullR, kHeadScale,
                   side * kEyeAz + clampf(pose.eyes.lookX, -1.0f, 1.0f) * 0.09f,
                   kEyeEl + clampf(pose.eyes.lookY, -1.0f, 1.0f) * 0.09f, 0.3f);
        float vis = smoothstep(0.08f, 0.26f, proj.map(0, 0).facing);
        if (vis <= 0.01f) continue;

        bool closed = (std::max(happy, 1.0f - smoothstep(0.3f, 0.55f, open)) > 0.5f);
        ColorF eyeCol = (dizzy > 0.5f || closed) ? coat.lid : coat.eye;

        std::vector<SkullDecalPt> pts;
        if (dizzy > 0.5f) {
            int n = hiRes ? 40 : 28;
            float ph = pose.eyes.phase * side;
            float maxR = kEyeR + 0.5f;
            for (int i = 0; i <= n; ++i) {
                float u = static_cast<float>(i) / static_cast<float>(n);
                float ang = u * kTau * 2.15f + ph;
                float r = maxR * (0.06f + 0.94f * u);
                pts.push_back(proj.map(std::cos(ang) * r * side, std::sin(ang) * r));
            }
            drawDecalCurve(canvas, pts, false, kEyeW * 0.92f, minW, eyeCol.withAlpha(vis));
            continue;
        }

        float rad = kEyeR * lerpf(1.0f, 0.75f, dizzy * 2.0f);
        int n = hiRes ? 36 : 24;
        float op = std::min(open, 1.0f);
        float upper = (op > 0.12f) ? lerpf(0.3f, 1.0f, (op - 0.12f) / 0.88f) : lerpf(-0.5f, 0.3f, op / 0.12f);
        float lower = lerpf(-0.5f, -1.0f, std::min(1.0f, op / 0.3f));
        float tilt = 0.16f * smoothstep(0.0f, 0.3f, op) * (1.0f - smoothstep(0.45f, 0.95f, op)) * (1.0f - happy) * side;
        if (open > 1.0f) { upper = open; lower = -open; }
        upper = lerpf(upper, 0.62f, happy);
        lower = lerpf(lower, 0.62f, happy);
        float yOff = lerpf(lerpf(1.2f, 0.0f, op), -2.0f, happy);
        float wMul = lerpf(1.0f, 1.04f, std::max(happy, 1.0f - op));

        for (int i = 0; i < n; ++i) {
            float a = static_cast<float>(i) / static_cast<float>(n) * kTau;
            float sv = std::sin(a), cv = std::cos(a);
            float y = yOff + rad * ((sv > 0.0f ? upper * sv : -lower * sv) - (sv > 0.0f ? tilt * cv * sv : 0.0f));
            pts.push_back(proj.map(cv * rad * wMul, y));
        }

        if (coat.hasPupil && !closed) {
            Path2D fillP;
            int valid = 0;
            for (const auto& pt : pts) {
                if (!pt.ok) continue;
                if (valid == 0) fillP.moveTo({pt.u, pt.v});
                else fillP.lineTo({pt.u, pt.v});
                ++valid;
            }
            if (valid > 5) {
                fillP.closePath();
                canvas.fillPath(fillP, coat.pupil.withAlpha(vis));
            }
        }
        drawDecalCurve(canvas, pts, true, kEyeW * lerpf(1.0f, 1.12f, happy), minW, eyeCol.withAlpha(vis));
    }

    // Open mouth (meow / scream)
    float mOpen = clampf(pose.mouth.open, 0.0f, 1.15f);
    if (mOpen > 0.03f) {
        proj.setup(sdf_, rig.head, rig.headAxX, rig.headAxY, rig.headAxZ, kSkullR, kHeadScale, 0.0f, -0.30f, 0.6f);
        float vis = smoothstep(0.06f, 0.24f, proj.map(0, 0).facing);
        if (vis > 0.01f) {
            float rx = lerpf(2.8f, 8.0f, std::sqrt(std::min(1.0f, mOpen)));
            float ry = 12.5f * mOpen;
            constexpr float cy = 3.2f;
            auto fillDecal = [&](const std::vector<Vec2>& local, ColorF col) {
                Path2D p;
                int ok = 0;
                for (const auto& lp : local) {
                    SkullDecalPt pt = proj.map(lp.x, lp.y);
                    if (!pt.ok) continue;
                    if (ok == 0) p.moveTo({pt.u, pt.v});
                    else p.lineTo({pt.u, pt.v});
                    ++ok;
                }
                if (ok >= 3) { p.closePath(); canvas.fillPath(p, col.withAlpha(vis)); }
            };
            int n = hiRes ? 32 : 20;
            std::vector<Vec2> mouthPts, tonguePts;
            mouthPts.reserve(n); tonguePts.reserve(n);
            for (int i = 0; i < n; ++i) {
                float a = static_cast<float>(i) / static_cast<float>(n) * kTau;
                float sv = std::sin(a), cv = std::cos(a);
                mouthPts.push_back({cv * rx * (sv < 0 ? 1.0f - 0.1f * sv * sv : 1.0f),
                                    cy - 1.6f * mOpen + sv * (sv > 0 ? 2.2f * mOpen : ry)});
                tonguePts.push_back({cv * rx * 0.62f,
                                     cy - 1.6f * mOpen - ry * 0.72f + sv * ry * (sv > 0 ? 0.26f : 0.20f)});
            }
            fillDecal(mouthPts, coat.mouth);
            fillDecal(tonguePts, ColorF::fromHex(0xF2878C));
            if (mOpen > 0.35f) {
                for (float side : {1.0f, -1.0f}) {
                    fillDecal({{side * rx * 0.74f, cy - 0.5f * mOpen},
                               {side * rx * 0.34f, cy + 0.3f * mOpen},
                               {side * rx * 0.52f, cy - 4.2f * mOpen}}, ColorF{1, 1, 1, 1});
                }
            }
        }
    }

    // Loading spinner on forehead
    float spVis = clampf(pose.spinner.alpha, 0.0f, 1.0f) * smoothstep(-0.5f, -0.15f, rig.headAxZ.y * kRigSE + rig.headAxZ.z * kRigCE);
    if (spVis > 0.01f) {
        proj.setup(sdf_, rig.head, rig.headAxX, rig.headAxY, rig.headAxZ, kSkullR, kHeadScale, 0.0f, 0.99f, 5.0f);
        drawForeheadSpinner(canvas, proj, pose.spinner.phase, spVis, coat.spinBright, coat.spinDark);
    }
}

void CatTheme::drawCatFx(Canvas2D& canvas, const CatSolvedRig& rig, const CatPose& pose, bool frontLayer) const {
    const auto& fx = pose.fx;
    ProjPt head2D = project22(rig.head);
    if (fx.stars > 0.01f) drawOrbiting3DStars(canvas, rig.head, fx.phase, fx.stars, frontLayer);
    if (frontLayer) {
        if (fx.zzz > 0.01f) drawStickerZzz(canvas, {head2D.x, head2D.y}, fx.phase, fx.zzz);
        if (fx.hearts > 0.01f) drawStickerHearts(canvas, {head2D.x, head2D.y}, fx.phase, fx.hearts);
        if (fx.meow > 0.01f) {
            drawSpeechBubble(canvas, {head2D.x, head2D.y}, rig.headAxZ.x / kHeadScale * 1.5f,
                             "MEOW!", fx.meow, fx.loud, static_cast<int>(fx.boil));
        }
    } else {
        if (fx.purr > 0.01f) {
            ProjPt chest2D = project22(lerp3(rig.chest, rig.head, 0.15f));
            drawPurrArcs(canvas, {chest2D.x, chest2D.y}, 22.0f, fx.phase, fx.purr);
        }
    }

    Vec3 fwd = rig.rootDir({0, 0, 1});
    bool showImpact = (fwd.z > 0.1f) ? frontLayer : !frontLayer;
    if (showImpact) {
        if (fx.impactL > 0.01f && fx.impactR > 0.01f) {
            Vec3 mid3 = lerp3(rig.legFL.foot, rig.legFR.foot, 0.5f);
            ProjPt mf = project22({mid3.x, pose.root.y, mid3.z});
            drawPawImpactRays(canvas, {mf.x, mf.y}, std::atan2(fwd.x, fwd.z), std::max(fx.impactL, fx.impactR));
        } else {
            if (fx.impactL > 0.01f) {
                ProjPt f = project22({rig.legFL.foot.x, pose.root.y, rig.legFL.foot.z});
                drawPawImpactRays(canvas, {f.x, f.y}, std::atan2(fwd.x, fwd.z), fx.impactL);
            }
            if (fx.impactR > 0.01f) {
                ProjPt f = project22({rig.legFR.foot.x, pose.root.y, rig.legFR.foot.z});
                drawPawImpactRays(canvas, {f.x, f.y}, std::atan2(fwd.x, fwd.z), fx.impactR);
            }
        }
    }
}

void CatTheme::renderPoseOnCanvas(Canvas2D& canvas, const CatPose& pose, Vec2 origin,
                                  float scale, bool orange, float dpiScale) {
    int prevVar = variantIndex_;
    variantIndex_ = orange ? 1 : 0;

    CatSolvedRig rig;
    solveRig(pose, rig);
    bool hiRes = (scale * dpiScale > 2.2f);
    buildSdf(rig, pose, scale * dpiScale, hiRes);

    canvas.setTransform(Mat2D::scale(dpiScale, dpiScale));
    canvas.pushTransform();
    canvas.concatTransform(Mat2D::translate(origin.x, origin.y));
    canvas.concatTransform(Mat2D::scale(scale, scale));

    sdf_.drawShadow(canvas, pose.shadow.alpha, pose.shadow.scale, rig.root, hiRes);
    drawCatFx(canvas, rig, pose, false);

    Path2D stickerPath, bodyPath;
    sdf_.extractContours(sdf_.combinedField(), kOutlineIso, 5, stickerPath);
    sdf_.extractContours(sdf_.combinedField(), 0.0f, 1, bodyPath);

    const CoatPalette coat = getCoat(orange);
    canvas.fillPath(stickerPath, stickerWhite());
    canvas.fillPath(bodyPath, coat.fur);

    if (coat.hasStripe) {
        canvas.pushClip(bodyPath);
        drawTabbyStripes(canvas, rig, pose, hiRes);
        canvas.popClip();
    }

    drawCatFace(canvas, rig, pose, scale * dpiScale, hiRes);

    ProjPt tipL = project22(rig.earLTip);
    ProjPt tipR = project22(rig.earRTip);
    sdf_.drawRim(canvas, coat.rim, scale * dpiScale, {tipL.x, tipL.y}, {tipR.x, tipR.y});

    drawCatFx(canvas, rig, pose, true);
    canvas.popTransform();

    variantIndex_ = prevVar;
}

void CatTheme::renderCharacter(Canvas2D& canvas, float dpiScale) {
    int side = std::max(240, static_cast<int>(std::ceil(300.0f * scale_)));
    Vec2 origin{side * 0.50f, side * 0.75f};
    renderPoseOnCanvas(canvas, currentPose_, origin, scale_, variantIndex_ == 1, dpiScale);
}

LayerRequest CatTheme::propLayerRequest() const {
    LayerRequest req{};
    if (!yarnActive_ || yarnAlpha_ <= 0.02f) return req;
    float s = scale_ * dpiScale_;
    int side = std::max(108, static_cast<int>(std::ceil(132.0f * scale_)));
    float screenX = yarnX_ * s;
    float screenY = yarnZ_ * s * kRigSE;
    req.visible = true;
    req.width = side;
    req.height = side;
    req.screenX = static_cast<int>(std::round(screenX - side * 0.5f * dpiScale_));
    req.screenY = static_cast<int>(std::round(screenY - side * 0.5f * dpiScale_));
    req.alpha = static_cast<uint8_t>(clampf(yarnAlpha_, 0.0f, 1.0f) * 255.0f);
    return req;
}

void CatTheme::renderYarnSample(Canvas2D& canvas, Vec2 center, float scale, float dpiScale) {
    initYarnGeometry();
    float r = 17.0f * scale;
    canvas.setTransform(Mat2D::scale(dpiScale, dpiScale));
    canvas.pushTransform();
    canvas.concatTransform(Mat2D::translate(center.x, center.y));

    // Soft layered ground shadow
    for (int i = 0; i < 6; ++i) {
        float sr = r * (1.22f - i * 0.12f);
        canvas.fillEllipse({r * 0.5f, r * 0.1f}, sr, sr * kRigSE, ColorF{0, 0, 0, 0.03f});
    }

    // Trailing 15-node yarn string (exact port of yarn.js)
    bool tailUninitialized = true;
    for (const auto& tn : yarnTail_) {
        if (std::abs(tn.x - yarnX_) > 0.01f || std::abs(tn.z - yarnZ_) > 0.01f) {
            tailUninitialized = false;
            break;
        }
    }
    Path2D str;
    str.moveTo({0, -2.0f * scale});
    for (size_t i = 0; i < yarnTail_.size(); ++i) {
        Vec2 p = tailUninitialized
            ? Vec2{(3.4f * static_cast<float>(i + 1)) * scale, 7.0f * std::sin(static_cast<float>(i) * 0.62f) * kRigSE * scale}
            : Vec2{(yarnTail_[i].x - yarnX_) * scale, (yarnTail_[i].z - yarnZ_) * kRigSE * scale - 1.5f * scale};
        if (i + 1 < yarnTail_.size()) {
            Vec2 nxt = tailUninitialized
                ? Vec2{(3.4f * static_cast<float>(i + 2)) * scale, 7.0f * std::sin(static_cast<float>(i + 1) * 0.62f) * kRigSE * scale}
                : Vec2{(yarnTail_[i + 1].x - yarnX_) * scale, (yarnTail_[i + 1].z - yarnZ_) * kRigSE * scale - 1.5f * scale};
            str.quadTo(p, (p + nxt) * 0.5f, 4);
        } else {
            str.lineTo(p);
        }
    }

    Vec2 ballC{0.0f, -r * kRigCE};
    Path2D ballCircle;
    ballCircle.addCircle(ballC, r, 32);

    // Die-cut sticker border (#F6F6F3)
    canvas.strokePath(str, r * 0.135f + 5.0f * scale, stickerWhite(), true, true);
    canvas.fillCircle(ballC, r + 3.4f * scale, stickerWhite());

    // Golden yarn fill
    canvas.strokePath(str, r * 0.135f, ColorF::fromHex(0xE9B53A), true, true);
    canvas.fillPath(ballCircle, ColorF::fromHex(0xE9B53A));

    // 3D rotated yarn wraps clipped to sphere
    canvas.pushClip(ballCircle);
    Path2D wraps;
    const auto& m = yarnM_;
    for (const auto& curve : yarnCurves_) {
        bool pen = false;
        for (const auto& p : curve) {
            float vx = m[0] * p.x + m[1] * p.y + m[2] * p.z;
            float vy = m[3] * p.x + m[4] * p.y + m[5] * p.z;
            float vz = m[6] * p.x + m[7] * p.y + m[8] * p.z;
            if (vz * kRigCE + vy * kRigSE < 0.0f) { pen = false; continue; }
            Vec2 sp{ballC.x + vx * r, ballC.y + (vz * kRigSE - vy * kRigCE) * r};
            if (pen) wraps.lineTo(sp);
            else { wraps.moveTo(sp); pen = true; }
        }
    }
    canvas.strokePath(wraps, std::max(1.3f, r * 0.085f), ColorF::fromHex(0xB98717), true, true);
    canvas.popClip();

    canvas.popTransform();
}

void CatTheme::renderProp(Canvas2D& canvas, float dpiScale) {
    int side = std::max(108, static_cast<int>(std::ceil(132.0f * scale_)));
    renderYarnSample(canvas, {side * 0.5f, side * 0.5f}, scale_, dpiScale);
}

} // namespace ac
