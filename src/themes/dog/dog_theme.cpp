#include "dog_theme.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace ac {

namespace {

constexpr float kLookReach = 44.0f;
constexpr float kDegToRad = kPi / 180.0f;

inline std::pair<float, float> quinticBlendWeights(float dur, float t) {
    const float u = std::min(1.0f, t / std::max(1e-4f, dur));
    const float u3 = u * u * u;
    const float u4 = u3 * u;
    const float u5 = u4 * u;
    return {1.0f - 10.0f * u3 + 15.0f * u4 - 6.0f * u5,
            (u - 6.0f * u3 + 8.0f * u4 - 3.0f * u5) * dur};
}

inline void applySitPosture(DogPose& p, float corgiDrop) {
    p.pelvis = {0.0f, 13.5f - corgiDrop * 0.35f, -7.5f};
    p.chest = {0.0f, 29.5f - corgiDrop * 0.45f, 4.5f};
    p.head = {0.0f, 52.5f - corgiDrop * 0.50f, 12.5f};
    p.legFL = {8.5f, 0.0f, 17.5f};
    p.legFR = {-8.5f, 0.0f, 17.5f};
    p.legBL = {15.5f, 0.0f, 4.5f};
    p.legBR = {-15.5f, 0.0f, 4.5f};
}

inline DogPose makeBaseDogPose(const DogBreedSpec& spec, float yawRad, float earPitch, float earFlop) {
    DogPose p;
    p.yaw = yawRad;
    p.pelvis = {0.0f, spec.standPelvisY, spec.pelvisZ};
    p.chest = {0.0f, spec.standChestY, spec.chestZ};
    p.head = {0.0f, spec.standHeadY, spec.headZ};
    p.legFL = {spec.frontLegX, 0.0f, spec.chestZ + 2.5f};
    p.legFR = {-spec.frontLegX, 0.0f, spec.chestZ + 2.5f};
    p.legBL = {spec.rearLegX, 0.0f, spec.pelvisZ};
    p.legBR = {-spec.rearLegX, 0.0f, spec.pelvisZ};
    p.earPitch = earPitch;
    p.earFlop = earFlop;
    return p;
}

} // namespace

void DogTheme::packDogBlend(const DogPose& p, std::array<float, kDogBlendFields>& o) {
    o[kChRootX] = p.root.x; o[kChRootY] = p.root.y; o[kChRootZ] = p.root.z;
    o[kChYaw] = p.yaw; o[kChPitch] = p.pitch; o[kChRoll] = p.roll; o[kChSquash] = p.squash;
    o[kChPelvisX] = p.pelvis.x; o[kChPelvisY] = p.pelvis.y; o[kChPelvisZ] = p.pelvis.z;
    o[kChChestX] = p.chest.x; o[kChChestY] = p.chest.y; o[kChChestZ] = p.chest.z;
    o[kChHeadX] = p.head.x; o[kChHeadY] = p.head.y; o[kChHeadZ] = p.head.z;
    o[kChHeadYaw] = p.headYaw; o[kChHeadPitch] = p.headPitch; o[kChHeadRoll] = p.headRoll;
    o[kChEarPitch] = p.earPitch; o[kChEarSplay] = p.earSplay; o[kChEarFlop] = p.earFlop;
    o[kChLegFLX] = p.legFL.x; o[kChLegFLY] = p.legFL.y; o[kChLegFLZ] = p.legFL.z;
    o[kChLegFRX] = p.legFR.x; o[kChLegFRY] = p.legFR.y; o[kChLegFRZ] = p.legFR.z;
    o[kChLegBLX] = p.legBL.x; o[kChLegBLY] = p.legBL.y; o[kChLegBLZ] = p.legBL.z;
    o[kChLegBRX] = p.legBR.x; o[kChLegBRY] = p.legBR.y; o[kChLegBRZ] = p.legBR.z;
    o[kChTailLift] = p.tailLift; o[kChTailSide] = p.tailSide;
    o[kChTailCurlUp] = p.tailCurlUp; o[kChTailCurlSide] = p.tailCurlSide; o[kChTailWave] = p.tailWave;
    o[kChEyeOpen] = p.eyeOpen; o[kChEyeHappy] = p.eyeHappy;
    o[kChMouthOpen] = p.mouthOpen; o[kChTongueOut] = p.tongueOut;
    o[kChShadowScale] = p.shadowScale; o[kChShadowAlpha] = p.shadowAlpha;
}

void DogTheme::unpackDogBlend(const std::array<float, kDogBlendFields>& v, DogPose& p) {
    p.root = {v[kChRootX], v[kChRootY], v[kChRootZ]};
    p.yaw = v[kChYaw]; p.pitch = v[kChPitch]; p.roll = v[kChRoll]; p.squash = v[kChSquash];
    p.pelvis = {v[kChPelvisX], v[kChPelvisY], v[kChPelvisZ]};
    p.chest = {v[kChChestX], v[kChChestY], v[kChChestZ]};
    p.head = {v[kChHeadX], v[kChHeadY], v[kChHeadZ]};
    p.headYaw = v[kChHeadYaw]; p.headPitch = v[kChHeadPitch]; p.headRoll = v[kChHeadRoll];
    p.earPitch = v[kChEarPitch]; p.earSplay = v[kChEarSplay]; p.earFlop = v[kChEarFlop];
    p.legFL = {v[kChLegFLX], v[kChLegFLY], v[kChLegFLZ]};
    p.legFR = {v[kChLegFRX], v[kChLegFRY], v[kChLegFRZ]};
    p.legBL = {v[kChLegBLX], v[kChLegBLY], v[kChLegBLZ]};
    p.legBR = {v[kChLegBRX], v[kChLegBRY], v[kChLegBRZ]};
    p.tailLift = v[kChTailLift]; p.tailSide = v[kChTailSide];
    p.tailCurlUp = v[kChTailCurlUp]; p.tailCurlSide = v[kChTailCurlSide]; p.tailWave = v[kChTailWave];
    p.eyeOpen = clampf(v[kChEyeOpen], 0.0f, 1.3f); p.eyeHappy = v[kChEyeHappy];
    p.mouthOpen = clampf(v[kChMouthOpen], 0.0f, 1.0f); p.tongueOut = clampf(v[kChTongueOut], 0.0f, 1.2f);
    p.shadowScale = clampf(v[kChShadowScale], 0.45f, 1.3f); p.shadowAlpha = clampf(v[kChShadowAlpha], 0.2f, 1.0f);
}

bool DogTheme::isWrappedAngleChannel(size_t idx) {
    return idx == kChYaw || idx == kChHeadYaw;
}

bool DogTheme::isSlowDogChannel(size_t idx) {
    return idx == kChEarFlop || (idx >= kChTailLift && idx <= kChTailWave);
}

ThemeMetadata DogTheme::metadata() const {
    ThemeMetadata m;
    m.id = "dog";
    m.displayName = "萌犬追飞盘";
    m.description = "真 3D 软陶 SDF 萌犬伙伴：萨摩耶、柴犬、金毛、柯基、哈士奇 5 品种专属头型配饰与无穿模立体光影，附带吐舌撒娇、汪汪叫与 3D 滚动网球";
    m.variants.reserve(static_cast<size_t>(DogBreed::Count));
    for (int i = 0; i < static_cast<int>(DogBreed::Count); ++i) {
        m.variants.push_back(ThemeVariantInfo{dogBreedSpec(static_cast<DogBreed>(i)).variantName});
    }
    m.accentColor = ColorF::fromHex(0xF0A038);
    m.supportsCornerStripToggle = false;
    return m;
}

bool DogTheme::initialize(const ThemeRuntimeOptions& opts) {
    variantIndex_ = std::clamp(opts.variantIndex, 0, static_cast<int>(DogBreed::Count) - 1);
    scale_ = clampf(opts.scale, 0.25f, 4.5f);
    chaseSpeed_ = clampf(opts.chaseSpeed, 0.40f, 2.50f);
    followMode_ = opts.followMode;
    offset_ = opts.offset;
    return true;
}

void DogTheme::setVariant(int index) {
    variantIndex_ = std::clamp(index, 0, static_cast<int>(DogBreed::Count) - 1);
    earFlopSpring_.impulse(4.2f);
    earPerkSpring_.impulse(2.6f);
}

void DogTheme::setScale(float scale) {
    scale_ = clampf(scale, 0.25f, 4.5f);
}

void DogTheme::rescaleFeetForDpi(float ratio) {
    rootXZ_ *= ratio;
    rootVelXZ_ *= ratio;
    for (auto& f : feet_) {
        f.x *= ratio;
        f.z *= ratio;
        if (!f.stepping) continue;
        f.stepStartX *= ratio;
        f.stepStartZ *= ratio;
        if (f.hasStepTarget) {
            f.stepTargetX *= ratio;
            f.stepTargetZ *= ratio;
        }
    }
}

void DogTheme::onMonitorChanged(const RectI& area, float dpiScale, Vec2 cursorPos) {
    const float newDpi = std::max(0.5f, dpiScale);
    const bool isMonitorSwitch = initializedPos_ &&
        (area.left != monitorRect_.left || area.top != monitorRect_.top ||
         area.right != monitorRect_.right || area.bottom != monitorRect_.bottom ||
         std::abs(newDpi - dpiScale_) > 0.01f);
    const float oldS = scale_ * dpiScale_;
    monitorRect_ = area;
    dpiScale_ = newDpi;
    cursorPos_ = cursorPos;
    const float s = std::max(0.25f, scale_ * dpiScale_);

    if (isMonitorSwitch) {
        chase_.onMonitorSwitched(area, dpiScale_);
        if (std::abs(s - oldS) > 1e-4f && s > 1e-4f) rescaleFeetForDpi(oldS / s);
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
    const DogBreedSpec& spec = dogBreedSpec(static_cast<DogBreed>(variantIndex_));
    currentPose_ = evalPose(makeLiveEvalParams(spec));
    initializedPos_ = true;
}

void DogTheme::startState(DogState next, float blendDur) {
    if (state_ == next) return;
    state_ = next;
    blend_ = {true, blendDur, 0.0f, true};
}

void DogTheme::applyPoseBlend(DogPose& pose, float dt) {
    std::array<float, kDogBlendFields> cur{};
    packDogBlend(pose, cur);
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
        for (size_t i = 0; i < kDogBlendFields; ++i) {
            const float d = isWrappedAngleChannel(i) ? angleWrap(prevPose_[i] - cur[i]) : (prevPose_[i] - cur[i]);
            const float v = isWrappedAngleChannel(i) ? angleWrap(prevPose_[i] - prevPrevPose_[i]) : (prevPose_[i] - prevPrevPose_[i]);
            blendDelta_[i] = d;
            blendVel_[i] = clampf(v * invPrevDt, -180.0f, 180.0f);
        }
    }
    if (blend_.active) {
        blend_.t += dt;
        const float maxDur = blend_.dur * 1.6f;
        for (size_t i = 0; i < kDogBlendFields; ++i) {
            const float dur = isSlowDogChannel(i) ? maxDur : blend_.dur;
            if (blend_.t < dur) {
                auto [h00, h10] = quinticBlendWeights(dur, blend_.t);
                const float off = blendDelta_[i] * h00 + blendVel_[i] * h10;
                cur[i] = isWrappedAngleChannel(i) ? angleWrap(cur[i] + off) : (cur[i] + off);
            }
        }
        if (blend_.t >= maxDur) blend_.active = false;
    }
    prevPrevPose_ = prevPose_;
    prevPose_ = cur;
    lastDt_ = dt;
    unpackDogBlend(cur, pose);
}

void DogTheme::updateFootLocks(const DogBreedSpec& spec, DogPose& pose, float dt, bool forceAir) {
    Vec3* legs[4] = {&pose.legFL, &pose.legFR, &pose.legBL, &pose.legBR};
    const float cy = std::cos(pose.yaw), sy = std::sin(pose.yaw);
    const float rx = rootXZ_.x + pose.root.x;
    const float rz = rootXZ_.y + pose.root.z;
    const bool stand = (state_ == DogState::Idle || state_ == DogState::Sit || state_ == DogState::Loading);
    const bool air = (forceAir || chaseOut_.airHeight > 1.2f || !stand);

    constexpr float kFlatY = 0.612f;
    const float sp = std::hypot(rootVelXZ_.x, rootVelXZ_.y * kFlatY) + std::abs(yawVel_) * 20.0f;
    const float stepDur = clampf(0.16f - sp * 2e-4f, 0.09f, 0.16f);
    int steppingCount = 0;
    struct Cand { float dist; int idx; };
    std::vector<Cand> cands;

    for (int i = 0; i < 4; ++i) {
        auto& f = feet_[i];
        const float bx = rx + legs[i]->x * cy + legs[i]->z * sy;
        const float bz = rz - legs[i]->x * sy + legs[i]->z * cy;
        if (!feetInit_) {
            f = {bx, bz, legs[i]->y, bx, bz, 0, 0, 0, true, false};
        }
        f.bx = bx; f.bz = bz;
        if (air || legs[i]->y > 0.9f) {
            f.stepping = false;
            f.down = false;
            const float decay = std::exp(-dt / (air ? 0.05f : 0.04f));
            f.rx *= decay; f.rz *= decay; f.h *= decay;
        } else if (f.stepping) {
            ++steppingCount;
            f.stepU = std::min(1.0f, f.stepU + dt / f.stepDur);
            const float e = smoothstep(0.0f, 1.0f, f.stepU);
            const float w = f.hasStepTarget ? (1.0f - smoothstep(0.35f, 0.70f, f.stepU)) : 1.0f;
            const float gx = bx + clampf(rootVelXZ_.x * f.stepDur * 0.6f, -14.0f, 14.0f);
            const float gz = bz + clampf(rootVelXZ_.y * f.stepDur * 0.6f, -14.0f, 14.0f);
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
    const float thresh = (speed_ < 20.0f && std::abs(yawVel_) < 0.6f) ? 2.2f : 8.5f;
    const float maxDist = 16.0f;
    for (const auto& c : cands) {
        if (c.dist > maxDist || (c.dist > thresh && steppingCount < 2 && !feet_[kPair[c.idx]].stepping)) {
            auto& f = feet_[c.idx];
            f.stepping = true;
            f.stepU = 0.0f;
            f.stepDur = (c.dist > maxDist) ? (stepDur * 0.75f) : stepDur;
            f.stepStartX = f.x;
            f.stepStartZ = f.z;
            f.hasStepTarget = false;
            f.stepH = clampf(2.5f + c.dist * 0.32f, 2.5f, spec.maxStepH);
            ++steppingCount;
        }
    }

    for (int i = 0; i < 4; ++i) {
        auto& f = feet_[i];
        const float wx = f.bx + f.rx;
        const float wz = f.bz + f.rz;
        f.x = wx; f.z = wz; f.y = legs[i]->y + f.h;
        const float relX = wx - rx, relZ = wz - rz;
        legs[i]->x = relX * cy - relZ * sy;
        legs[i]->z = relX * sy + relZ * cy;
        legs[i]->y = f.y;
    }
}

void DogTheme::updateInertia(DogPose& pose, float dt, Vec2 targetXZ) {
    const float wTarget = (state_ == DogState::Idle) ? 1.0f
                        : (state_ == DogState::Sit || state_ == DogState::Loading) ? 0.30f
                        : (state_ == DogState::Walk || state_ == DogState::Run) ? 0.45f : 0.0f;
    lookW_ = lerpf(lookW_, wTarget, expSmoothing(11.0f, dt));

    const float h = dt * 0.25f;
    for (int i = 0; i < 4; ++i) {
        const float lv = 1.0f - std::exp(-h / 0.03f);
        lagV_ = lerp2(lagV_, rootVelXZ_, lv);
        lagA_.x += ((lagV_.x - lagT_.x) * 300.0f - lagA_.x * 17.0f) * h;
        lagA_.y += ((lagV_.y - lagT_.y) * 300.0f - lagA_.y * 17.0f) * h;
        lagT_ += lagA_ * h;
        tailSwingV_ += ((clampf(yawVel_, -9.0f, 9.0f) * 0.085f - tailSwingX_) * 210.0f - tailSwingV_ * 12.0f) * h;
        tailSwingX_ += tailSwingV_ * h;
    }

    const float cy = std::cos(yaw_), sy = std::sin(yaw_);
    const float lx = lagT_.x - lagV_.x, lz = lagT_.y - lagV_.y;
    const float fwdLag = 5.2f * std::tanh(((lx * sy + lz * cy) * 0.02f) / 5.2f) * lookW_;
    const float sideLag = 3.6f * std::tanh(((lx * cy - lz * sy) * 0.016f) / 3.6f) * lookW_;

    pose.pelvis.z += fwdLag * 0.36f;
    pose.chest.z += fwdLag * 0.76f;
    pose.head.z += fwdLag * 1.22f;
    pose.head.y -= std::abs(fwdLag) * 0.26f;
    pose.headPitch += fwdLag * 0.018f;
    pose.pelvis.x += sideLag * 0.28f;
    pose.chest.x += sideLag * 0.52f;
    pose.head.x += sideLag * 0.95f;
    pose.headRoll -= sideLag * 0.02f;
    pose.earPitch += std::max(0.0f, -fwdLag) * 0.024f;
    pose.earFlop += clampf(std::abs(fwdLag) * 0.08f, 0.0f, 0.45f);

    const float ts = 0.76f * std::tanh(tailSwingX_ / 0.76f) * lookW_;
    pose.tailSide -= ts * 0.65f;
    pose.tailCurlSide -= ts * 1.20f;

    const float ax = targetXZ.x - rootXZ_.x;
    const float az = targetXZ.y - rootXZ_.y;
    const float ad = std::hypot(ax, az);
    float tyaw = 0.0f, tpitch = 0.0f;
    if ((state_ == DogState::Idle || state_ == DogState::Sit) && ad > 0.4f * kLookReach) {
        const float rel = angleWrap(std::atan2(ax, az) - yaw_);
        tyaw = clampf(rel, -0.82f, 0.82f) * (std::abs(rel) > 2.6f ? 0.3f : 1.0f);
        tpitch = -clampf((kLookReach - ad) / (kLookReach * 1.5f), -0.18f, 0.22f);
    }
    const float lk = 1.0f - std::exp(-dt / 0.055f);
    lookYaw_ = lerpf(lookYaw_, tyaw * 0.8f, lk);
    lookPitch_ = lerpf(lookPitch_, tpitch, lk);
    pose.headYaw += lookYaw_ * lookW_;
    pose.headPitch += lookPitch_ * lookW_;
    pose.headRoll -= lookYaw_ * 0.12f * lookW_;
}

void DogTheme::rollBallMatrix(float dx, float dy) {
    const float dist = std::hypot(dx, dy);
    if (dist < 0.05f) return;
    const float r = std::max(4.0f, 16.5f * scale_ * dpiScale_);
    const float angle = dist / r;
    const Vec3 axis = norm3({-dy / dist, 0.0f, dx / dist});
    const float c = std::cos(angle), s = std::sin(angle), t = 1.0f - c;
    const std::array<float, 9> rot{
        t * axis.x * axis.x + c,          t * axis.x * axis.y - s * axis.z, t * axis.x * axis.z + s * axis.y,
        t * axis.x * axis.y + s * axis.z, t * axis.y * axis.y + c,          t * axis.y * axis.z - s * axis.x,
        t * axis.x * axis.z - s * axis.y, t * axis.y * axis.z + s * axis.x, t * axis.z * axis.z + c
    };
    std::array<float, 9> next{};
    for (int row = 0; row < 3; ++row) {
        for (int col = 0; col < 3; ++col) {
            next[row * 3 + col] =
                rot[row * 3 + 0] * ballM_[0 * 3 + col] +
                rot[row * 3 + 1] * ballM_[1 * 3 + col] +
                rot[row * 3 + 2] * ballM_[2 * 3 + col];
        }
    }
    ballM_ = next;
}

void DogTheme::handleGesturesAndActions(const InputSnapshot& input) {
    const double nowMs = animTime_ * 1000.0;
    if (gesture_.add(cursorPos_, nowMs)) {
        const auto gr = gesture_.read(nowMs);
        if (gr.kind == GestureKind::HardShake && animTime_ >= gestureCooldown_) {
            activeAction_ = DogState::SpinFall;
            actionStart_ = animTime_;
            actionUntil_ = animTime_ + 2.3;
            gestureCooldown_ = animTime_ + 2.5;
            idleQuietSec_ = 0.0f;
            petFocusActive_ = false;
        } else if (gr.kind == GestureKind::SoftPet && animTime_ >= gestureCooldown_ && state_ != DogState::SpinFall) {
            activeAction_ = DogState::HappyPet;
            actionStart_ = animTime_;
            actionUntil_ = animTime_ + 2.0;
            gestureCooldown_ = animTime_ + 2.2;
            petFocusScreen_ = chaseOut_.position;
            petFocusActive_ = true;
            idleQuietSec_ = 0.0f;
            earFlopSpring_.impulse(3.8f);
        }
    }

    if (input.leftClicked || input.middleClicked) {
        activeAction_ = DogState::Bark;
        actionStart_ = animTime_;
        actionUntil_ = animTime_ + 0.72;
        idleQuietSec_ = 0.0f;
        petFocusActive_ = false;
        earPerkSpring_.impulse(4.2f);
        earFlopSpring_.impulse(5.2f);
    } else if (input.rightClicked) {
        activeAction_ = DogState::HappyPet;
        actionStart_ = animTime_;
        actionUntil_ = animTime_ + 2.0;
        idleQuietSec_ = 0.0f;
        earFlopSpring_.impulse(4.2f);
    }

    if (input.shakeTriggered) {
        activeAction_ = DogState::SpinFall;
        actionStart_ = animTime_;
        actionUntil_ = animTime_ + 2.3;
        idleQuietSec_ = 0.0f;
        petFocusActive_ = false;
    }
}

void DogTheme::updateWheelDrives(const InputSnapshot& input, float dt) {
    const WheelDominantAxis wheelAxis = resolveWheelAxis(input.effectiveWheelY(), input.effectiveWheelX());
    if (wheelAxis == WheelDominantAxis::Vertical) {
        twirlDrive_.reset();
        flipDrive_.impulse(somersaultDeltaFromWheelY(input.effectiveWheelY()), 9.8f, 0.22f);
        activeAction_ = DogState::Somersault;
        actionStart_ = animTime_;
        idleQuietSec_ = 0.0f;
        earFlopSpring_.impulse(4.8f);
    } else if (wheelAxis == WheelDominantAxis::Horizontal) {
        flipDrive_.reset();
        twirlDrive_.impulse(input.effectiveWheelX(), 10.6f, 0.22f);
        activeAction_ = DogState::WheelSpin;
        actionStart_ = animTime_;
        idleQuietSec_ = 0.0f;
        earFlopSpring_.impulse(4.5f);
    }

    flipDrive_.step(dt);
    twirlDrive_.step(dt);
    if (activeAction_ == DogState::Somersault) {
        actionUntil_ = flipDrive_.isActive() ? (animTime_ + 0.12) : animTime_;
    } else if (activeAction_ == DogState::WheelSpin) {
        actionUntil_ = twirlDrive_.isActive() ? (animTime_ + 0.12) : animTime_;
    }
}

DogState DogTheme::computeTargetState(bool dragging, bool actionActive, bool loading,
                                      bool moved, bool wasAsleep) const {
    if (dragging) return DogState::DragBall;
    if (actionActive) return activeAction_;
    if (wakeTimer_ > 0.0f) return DogState::Wake;
    if (chaseOut_.state == ChaseState::PouncePrep) return DogState::PouncePrep;
    if (chaseOut_.state == ChaseState::PounceAir) return DogState::PounceAir;
    if (chaseOut_.state == ChaseState::PounceLand) return DogState::PounceLand;
    if (chaseOut_.state == ChaseState::SkidTurn) return DogState::SkidTurn;
    if (chaseOut_.state == ChaseState::AccelerateRun) return (chaseOut_.speedNorm > 0.52f) ? DogState::Run : DogState::Walk;
    if (chaseOut_.state == ChaseState::Walk) return DogState::Walk;
    if (wasAsleep && !moved) return DogState::Sleep;
    if (chaseOut_.atHome && idleQuietSec_ >= 3.2f) return DogState::Sleep;
    if (loading && speed_ < 40.0f && chaseOut_.atHome) return DogState::Loading;
    if (chaseOut_.atHome && idleQuietSec_ >= 1.2f) return DogState::Sit;
    return DogState::Idle;
}

void DogTheme::updateEarSprings(float dt) {
    float earTgt = 0.14f;
    float flopTgt = 0.0f;
    if (state_ == DogState::Run || state_ == DogState::PounceAir || state_ == DogState::DragBall) {
        earTgt = -0.24f;
        flopTgt = 0.62f + 0.20f * std::sin(stridePhase_ * 2.0f);
    } else if (state_ == DogState::Bark) {
        earTgt = 0.34f;
        flopTgt = 0.45f;
    } else if (state_ == DogState::HappyPet) {
        earTgt = 0.26f;
        flopTgt = 0.35f;
    } else if (state_ == DogState::Sleep) {
        earTgt = -0.20f;
        flopTgt = -0.15f;
    }
    earPerkSpring_.step(earTgt, dt);
    earFlopSpring_.step(flopTgt, dt);
}

void DogTheme::updateBallProp(const InputSnapshot& input, float dt) {
    if (input.dragging) {
        const bool wasDragging = ballDragging_;
        ballActive_ = true;
        ballDragging_ = true;
        const Vec2 prev = ballPos_;
        ballPos_ = computeDragPropPos(input.cursorPos, monitorRect_, scale_, dpiScale_, 26.0f, &ballFlipX_, &ballFlipY_);
        if (wasDragging) {
            const Vec2 dv = ballPos_ - prev;
            rollBallMatrix(dv.x, dv.y);
            ballVel_ = lerp2(ballVel_, dv / std::max(0.004f, dt), 0.36f);
            ballVel_.x = clampf(ballVel_.x, -1200.0f * dpiScale_, 1200.0f * dpiScale_);
            ballVel_.y = clampf(ballVel_.y, -1200.0f * dpiScale_, 1200.0f * dpiScale_);
        } else {
            ballVel_ = {};
        }
        ballAlpha_ = 1.0f;
        return;
    }

    if (ballDragging_) {
        ballDragging_ = false;
        ballReleaseTime_ = animTime_;
        return;
    }

    if (!ballActive_) return;
    const double elapsed = animTime_ - ballReleaseTime_;
    if (elapsed > 0.90) {
        ballActive_ = false;
        return;
    }
    ballVel_ *= std::exp(-3.2f * dt);
    const Vec2 dv = ballVel_ * dt;
    ballPos_ += dv;
    rollBallMatrix(dv.x, dv.y);
    ballAlpha_ = 1.0f - smoothstep(0.40f, 0.90f, static_cast<float>(elapsed));
}

DogTheme::DogEvalParams DogTheme::makeLiveEvalParams(const DogBreedSpec& spec) const {
    return DogEvalParams{
        spec, state_, animTime_, yaw_, scale_, stridePhase_,
        earPerkSpring_.value, earFlopSpring_.value, spinPhase_, wakeTimer_,
        blinkTimer_ < 0.0f,
        chaseOut_.stateProgress, chaseOut_.airHeight,
        chaseOut_.shadowScale, chaseOut_.shadowAlpha,
        actionStart_,
        flipDrive_.angle, flipDrive_.hopArc(),
        twirlDrive_.angle, twirlDrive_.hopArc(), twirlDrive_.dir
    };
}

void DogTheme::update(const InputSnapshot& input, double dtRaw) {
    const float dt = clampf(static_cast<float>(dtRaw), 0.001f, 0.05f);
    animTime_ += dt;
    dpiScale_ = std::max(0.5f, input.dpiScale);
    monitorRect_ = input.monitorRect;
    cursorPos_ = input.cursorPos;

    if (!initializedPos_) onMonitorChanged(monitorRect_, dpiScale_, cursorPos_);

    handleGesturesAndActions(input);
    updateWheelDrives(input, dt);

    const bool actionActive = (animTime_ < actionUntil_);
    if (!actionActive) petFocusActive_ = false;
    const bool loading = (input.semanticCursor == CursorSemantic::Wait);
    const bool moved = (length2(input.delta) > 3.5f * dpiScale_ || input.speed > 55.0f * dpiScale_);

    if (moved || input.dragging || actionActive) idleQuietSec_ = 0.0f;
    else if (chaseOut_.atHome) idleQuietSec_ += dt;

    const bool wasAsleep = (state_ == DogState::Sleep);
    if (wasAsleep && (moved || input.dragging || actionActive)) wakeTimer_ = 0.30f;
    else if (wakeTimer_ > 0.0f) wakeTimer_ = std::max(0.0f, wakeTimer_ - dt);

    const bool sleepingOrSitting = (!moved && !input.dragging && !actionActive &&
                                    chaseOut_.atHome && (wasAsleep || idleQuietSec_ >= 1.2f));
    const bool lockMove = (actionActive && (activeAction_ == DogState::SpinFall ||
                                            activeAction_ == DogState::Somersault ||
                                            activeAction_ == DogState::WheelSpin)) ||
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
    if (petFocusActive_ && activeAction_ == DogState::HappyPet && !input.dragging) {
        cin.hasOverrideTarget = true;
        cin.overrideTarget = petFocusScreen_;
    }
    chaseOut_ = chase_.step(cin, dt);

    const float sPx = std::max(0.25f, scale_ * dpiScale_);
    const Vec2 prevRootXZ = rootXZ_;
    charWorldPos_ = chaseOut_.position;
    rootXZ_ = {charWorldPos_.x / sPx, charWorldPos_.y / (sPx * kRigSE)};
    rootVelXZ_ = (rootXZ_ - prevRootXZ) / dt;
    speed_ = chaseOut_.speed;
    stridePhase_ = chaseOut_.stridePhase;

    const DogState nextState = computeTargetState(input.dragging, actionActive, loading, moved, wasAsleep);
    if (nextState != state_) {
        const float blendDur = (nextState == DogState::Sleep) ? 0.28f
                             : (nextState == DogState::Sit) ? 0.22f
                             : (nextState == DogState::Wake) ? 0.14f
                             : (nextState == DogState::PouncePrep || nextState == DogState::PounceAir) ? 0.08f
                             : 0.15f;
        startState(nextState, blendDur);
    }

    if (state_ == DogState::HappyPet) {
        const float err = angleWrap(-0.22f - yaw_);
        yawVel_ = clampf(yawVel_ + (210.0f * err - 25.0f * yawVel_) * dt, -11.0f, 11.0f);
        yaw_ = angleWrap(yaw_ + yawVel_ * dt);
    } else {
        yaw_ = chaseOut_.facingYaw3D;
        yawVel_ = chaseOut_.yawVel3D;
    }

    updateEarSprings(dt);
    blinkTimer_ -= dt;
    if (blinkTimer_ < -0.14f) blinkTimer_ = 2.6f + std::fmod(animTime_ * 1.3f, 2.5f);
    if (loading) spinPhase_ = std::fmod(spinPhase_ + dt * 1.25f, 1.0f);
    updateBallProp(input, dt);

    const DogBreedSpec& spec = dogBreedSpec(static_cast<DogBreed>(variantIndex_));
    DogPose livePose = evalPose(makeLiveEvalParams(spec));
    applyPoseBlend(livePose, dt);
    updateInertia(livePose, dt, {cursorPos_.x / sPx, cursorPos_.y / (sPx * kRigSE)});
    const bool forceAir = (state_ == DogState::PounceAir || state_ == DogState::Somersault ||
                           state_ == DogState::WheelSpin || state_ == DogState::SpinFall ||
                           state_ == DogState::Sleep || state_ == DogState::Bark);
    updateFootLocks(spec, livePose, dt, forceAir);
    currentPose_ = livePose;
}

double DogTheme::recommendedHz(int maxFps) const {
    if (state_ == DogState::Sleep && !ballActive_ && !flipDrive_.isActive() &&
        !twirlDrive_.isActive() && !blend_.active) {
        return 15.0;
    }
    if (ballActive_ || speed_ > 25.0f * dpiScale_ || flipDrive_.isActive() || twirlDrive_.isActive() ||
        blend_.active || state_ == DogState::Bark || state_ == DogState::HappyPet ||
        state_ == DogState::Somersault || state_ == DogState::WheelSpin ||
        state_ == DogState::SpinFall || state_ == DogState::Wake) {
        return static_cast<double>(std::min(maxFps, 120));
    }
    return std::min(maxFps, 45);
}

LayerRequest DogTheme::characterLayerRequest() const {
    LayerRequest req{};
    req.visible = initializedPos_;
    const int side = std::max(248, static_cast<int>(std::ceil(310.0f * scale_)));
    req.width = side;
    req.height = side;
    req.screenX = static_cast<int>(std::round(charWorldPos_.x - (side * 0.50f) * dpiScale_));
    req.screenY = static_cast<int>(std::round(charWorldPos_.y - (side * 0.76f) * dpiScale_));
    req.alpha = 255;
    return req;
}

DogPose DogTheme::evalPose(const DogEvalParams& ep) {
    const DogBreedSpec& spec = ep.spec;
    const DogState st = ep.state;
    const float t = ep.timeSec;
    DogPose p = makeBaseDogPose(spec, ep.yawRad, ep.earPitch, ep.earFlop);
    p.tailPhase = t * spec.tailWagFreq;
    p.fxPhase = std::fmod(t * 0.40f, 1.0f);

    const float breath = 0.5f - 0.5f * std::cos(t * 3.4f);
    p.chest.y += breath * 1.1f;
    p.head.y += breath * 1.25f;
    p.eyeOpen = (ep.blinking && st != DogState::Bark && st != DogState::SpinFall) ? 0.08f : 1.0f;

    const float corgiDrop = 22.0f - spec.standPelvisY;
    const float w = ep.stridePhase;

    switch (st) {
    case DogState::Idle: {
        const float fanAmp = (spec.tailKind == DogTailKind::DonutCurl || spec.tailKind == DogTailKind::PlumeCurl) ? 0.58f
                           : (spec.tailKind == DogTailKind::FeatheredWag || spec.tailKind == DogTailKind::SickleBrush) ? 0.26f
                           : 0.0f;
        const float baseSide = -fanAmp * std::tanh(std::sin(ep.yawRad) * 3.0f);
        p.tailSide = baseSide + 0.18f * std::sin(t * spec.tailWagFreq * 0.72f);
        p.tailCurlSide = 0.14f * std::sin(t * spec.tailWagFreq * 0.72f - 0.4f);
        p.tailWave = 0.28f;
        break;
    }
    case DogState::Walk:
        p.legBL.z = spec.pelvisZ + std::sin(w) * 12.0f;
        p.legBL.y = std::max(0.0f, std::cos(w)) * 6.5f;
        p.legFR.z = spec.chestZ + 2.5f + std::sin(w) * 12.0f;
        p.legFR.y = std::max(0.0f, std::cos(w)) * 6.5f;
        p.legBR.z = spec.pelvisZ - std::sin(w) * 12.0f;
        p.legBR.y = std::max(0.0f, -std::cos(w)) * 6.5f;
        p.legFL.z = spec.chestZ + 2.5f - std::sin(w) * 12.0f;
        p.legFL.y = std::max(0.0f, -std::cos(w)) * 6.5f;
        p.head.y += std::abs(std::sin(w)) * 1.8f;
        p.tailSide = 0.26f * std::sin(w);
        p.tailWave = 0.36f;
        break;
    case DogState::Run:
    case DogState::DragBall: {
        const float gallop = (st == DogState::DragBall) ? (t * 14.0f) : w;
        const float bounce = std::abs(std::sin(gallop));
        p.root.y = 4.5f * bounce;
        p.pitch = -0.10f * std::sin(gallop);
        p.earFlop = 0.65f + 0.22f * std::sin(gallop * 2.0f);
        p.earPitch = -0.22f;
        p.head.y += 1.5f * bounce;
        p.mouthOpen = 0.60f;
        p.tongueOut = 0.72f + 0.16f * std::sin(gallop * 2.0f);
        p.legFL.z = spec.chestZ + 7.0f + std::sin(gallop) * 12.5f;
        p.legFR.z = spec.chestZ + 7.0f + std::sin(gallop + 0.45f) * 12.5f;
        p.legFL.y = std::max(0.0f, std::cos(gallop)) * 8.5f;
        p.legFR.y = std::max(0.0f, std::cos(gallop + 0.45f)) * 8.5f;
        p.legBL.z = spec.pelvisZ - 4.0f - std::sin(gallop) * 12.5f;
        p.legBR.z = spec.pelvisZ - 4.0f - std::sin(gallop + 0.45f) * 12.5f;
        p.legBL.y = std::max(0.0f, -std::cos(gallop)) * 8.5f;
        p.legBR.y = std::max(0.0f, -std::cos(gallop + 0.45f)) * 8.5f;
        p.tailLift = -0.10f;
        p.tailWave = 0.55f;
        p.shadowScale = 1.0f - 0.10f * bounce;
        break;
    }
    case DogState::Sit:
        applySitPosture(p, corgiDrop);
        p.headYaw = 0.22f;
        p.headRoll = 0.15f;
        p.tongueOut = spec.sitTongueOut;
        p.tailSide = 0.36f * std::sin(t * spec.tailWagFreq);
        p.tailWave = 0.42f;
        break;
    case DogState::Loading:
        applySitPosture(p, corgiDrop);
        p.headRoll = 0.16f * std::sin(t * 2.2f);
        p.spinAlpha = 1.0f;
        p.spinPhase = ep.spinPhase;
        break;
    case DogState::Sleep:
        p.pelvis = {5.0f, 11.5f, -13.0f};
        p.chest = {-2.0f, 11.5f, 5.0f};
        p.head = {4.0f, 14.0f, 20.0f};
        p.headYaw = 0.72f;
        p.headRoll = 0.22f;
        p.headPitch = 0.14f;
        p.legFL = {12.0f, 0.0f, 9.0f};
        p.legFR = {-4.0f, 0.0f, 15.0f};
        p.legBL = {16.0f, 0.0f, 1.0f};
        p.legBR = {-8.0f, 0.0f, -9.0f};
        p.tailLift = -0.35f;
        p.tailCurlUp = -0.45f;
        p.tailCurlSide = (spec.tailKind == DogTailKind::FeatheredWag || spec.tailKind == DogTailKind::SickleBrush) ? 1.55f : 0.45f;
        p.tailSide = (spec.tailKind == DogTailKind::FeatheredWag) ? 1.05f : 0.85f;
        p.eyeOpen = 0.0f;
        p.zzz = 1.0f;
        p.fxPhase = std::fmod(t / 3.4f, 1.0f);
        p.shadowScale = 1.06f;
        break;
    case DogState::Wake: {
        const float u = clampf(1.0f - ep.wakeTimer / 0.30f, 0.0f, 1.0f);
        const float stretch = std::sin(u * kPi);
        p.pelvis.y += 4.5f * stretch;
        p.chest.y -= 4.0f * stretch;
        p.head.y += 3.5f * stretch;
        p.earPitch = lerpf(-0.22f, 0.28f, u);
        p.eyeOpen = smoothstep(0.15f, 0.65f, u);
        p.tailLift = 0.24f * stretch;
        break;
    }
    case DogState::Bark: {
        const float u = clampf(static_cast<float>((t - ep.actionStart) / 0.72), 0.0f, 1.0f);
        const float hop = std::sin(clampf(u / 0.55f, 0.0f, 1.0f) * kPi);
        p.root.y = 11.0f * hop;
        p.headPitch = -0.22f * hop;
        p.head.y += 4.0f * hop;
        p.earPitch = 0.36f;
        p.earFlop = 0.55f * hop;
        p.eyeHappy = 0.0f;
        p.mouthOpen = 0.92f * std::sin(clampf(u / 0.70f, 0.0f, 1.0f) * kPi);
        p.tongueOut = 0.45f * hop;
        p.woof = smoothstep(0.05f, 0.16f, u) * (1.0f - smoothstep(0.68f, 1.0f, u));
        p.woofLoud = hop;
        p.boilFrame = static_cast<int>(t * 10.0f) & 3;
        p.impact = (u > 0.35f) ? (1.0f - smoothstep(0.35f, 0.90f, u)) * 0.8f : 0.0f;
        p.shadowScale = 1.0f - 0.14f * hop;
        break;
    }
    case DogState::HappyPet: {
        const float beat = t * 12.0f;
        const float sway = std::sin(beat * 0.5f);
        const float pant = 0.5f + 0.5f * std::sin(beat);
        p.pelvis = {sway * 2.5f, spec.standPelvisY + 2.5f, spec.pelvisZ};
        p.chest = {-sway * 2.0f, spec.standChestY - 6.0f, spec.chestZ + 3.0f};
        p.head = {-sway * 1.5f, spec.standHeadY - 4.0f + pant * 2.0f, spec.headZ + 4.0f};
        p.headPitch = -0.14f;
        p.headRoll = sway * 0.18f;
        p.earPitch = 0.28f;
        p.earFlop = 0.38f + 0.18f * pant;
        p.legFL = {spec.frontLegX + 1.5f, 0.0f, spec.chestZ + 11.5f};
        p.legFR = {-(spec.frontLegX + 1.5f), 0.0f, spec.chestZ + 11.5f};
        p.eyeHappy = 1.0f;
        p.mouthOpen = 0.78f;
        p.tongueOut = 0.88f + 0.22f * pant;
        p.tailSide = 0.58f * std::sin(beat * 1.25f);
        p.tailWave = 0.90f;
        p.hearts = 1.0f;
        p.fxPhase = std::fmod(t * 0.60f, 1.0f);
        break;
    }
    case DogState::Somersault:
        p.pitch = ep.flipAngle;
        p.root.y = 8.0f + 24.0f * ep.flipHopArc;
        p.earFlop = 0.85f * ep.flipHopArc;
        p.shadowScale = 1.0f - 0.24f * ep.flipHopArc;
        p.shadowAlpha = 1.0f - 0.28f * ep.flipHopArc;
        break;
    case DogState::WheelSpin:
        p.yaw += ep.twirlAngle;
        p.roll = -ep.twirlDir * 0.22f * ep.twirlHopArc;
        p.root.y = 8.0f * ep.twirlHopArc;
        p.earFlop = 0.80f * ep.twirlHopArc;
        p.tailSide = -ep.twirlDir * 0.55f * ep.twirlHopArc;
        break;
    case DogState::SpinFall: {
        const float u = clampf(static_cast<float>((t - ep.actionStart) / 2.3), 0.0f, 1.0f);
        p.yaw += u * kTau * 2.5f * (1.0f - smoothstep(0.35f, 0.55f, u));
        const float flop = smoothstep(0.45f, 0.60f, u) * (1.0f - smoothstep(0.84f, 0.96f, u));
        p.roll = flop * 150.0f * kDegToRad;
        p.root.y = flop * 11.0f;
        p.eyeDizzy = 1.0f;
        p.stars = flop;
        p.fxPhase = std::fmod(t * 0.9f, 1.0f);
        break;
    }
    case DogState::PouncePrep: {
        const float e = smoothstep(0.0f, 1.0f, ep.locoProg);
        p.squash = lerpf(1.0f, 0.86f, e);
        p.pelvis = {std::sin(ep.locoProg * 18.0f) * 1.4f * e, spec.standPelvisY + 3.0f, spec.pelvisZ + 1.0f};
        p.chest = {0.0f, spec.standChestY - 6.0f, spec.chestZ - 1.5f};
        p.head = {0.0f, spec.standHeadY - 8.0f, spec.headZ - 1.5f};
        p.headPitch = 0.12f;
        p.earPitch = -0.32f;
        p.tailSide = 0.30f * std::sin(ep.locoProg * 18.0f);
        p.shadowScale = lerpf(1.0f, 1.08f, e);
        break;
    }
    case DogState::PounceAir: {
        const float u = clampf(ep.locoProg, 0.0f, 1.0f);
        p.root.y = (ep.airH >= 0.0f) ? (ep.airH / std::max(0.1f, ep.scale)) : 38.0f;
        p.pitch = lerpf(-0.20f, 0.16f, smoothstep(0.0f, 1.0f, u));
        p.earFlop = 0.95f;
        p.earPitch = -0.34f;
        p.legFL = {spec.frontLegX, 9.0f, spec.chestZ + 12.0f};
        p.legFR = {-spec.frontLegX, 9.0f, spec.chestZ + 12.0f};
        p.legBL = {spec.rearLegX, 4.0f, spec.pelvisZ - 10.0f};
        p.legBR = {-spec.rearLegX, 4.0f, spec.pelvisZ - 10.0f};
        p.tongueOut = 0.65f;
        p.mouthOpen = 0.50f;
        p.shadowScale = (ep.shScale >= 0.0f) ? ep.shScale : 0.68f;
        p.shadowAlpha = (ep.shAlpha >= 0.0f) ? ep.shAlpha : 0.56f;
        break;
    }
    case DogState::PounceLand: {
        const float rec = smoothstep(0.25f, 1.0f, ep.locoProg);
        p.squash = lerpf(0.78f, 1.0f, rec);
        p.chest.y = lerpf(spec.standChestY - 4.0f, spec.standChestY, rec);
        p.head.y = lerpf(spec.standHeadY - 6.0f, spec.standHeadY, rec);
        p.impact = (ep.locoProg < 0.45f) ? ((1.0f - ep.locoProg / 0.45f) * 0.68f) : 0.0f;
        p.shadowScale = lerpf(1.12f, 1.0f, rec);
        break;
    }
    case DogState::SkidTurn:
        p.pitch = -0.16f;
        p.earFlop = 0.72f;
        p.earPitch = -0.22f;
        p.legFL.z = spec.chestZ + 7.5f;
        p.legFR.z = spec.chestZ + 7.5f;
        break;
    }
    return p;
}

DogPose DogTheme::buildSamplePose(const DogSampleParams& params) {
    const DogBreedSpec& spec = dogBreedSpec(params.breed);
    DogEvalParams ep{spec};
    ep.state = params.state;
    ep.timeSec = params.timeSec;
    ep.yawRad = params.yawRad;
    ep.scale = params.scale;
    ep.locoProg = params.locoProg;
    ep.airH = params.airH;
    ep.shScale = params.shScale;
    ep.shAlpha = params.shAlpha;
    DogPose pose = evalPose(ep);
    if (params.state == DogState::Bark) {
        pose.woof = 1.0f;
        pose.woofLoud = 0.75f;
        pose.mouthOpen = 0.85f;
        pose.tongueOut = 0.45f;
        pose.impact = 0.72f;
    } else if (params.state == DogState::HappyPet) {
        pose.eyeHappy = 1.0f;
        pose.mouthOpen = 0.78f;
        pose.tongueOut = 0.92f;
        pose.hearts = 1.0f;
    } else if (params.state == DogState::Run) {
        pose.mouthOpen = 0.60f;
        pose.tongueOut = 0.76f;
    }
    return pose;
}

void DogTheme::renderStateSample(Canvas2D& canvas, const DogSampleParams& params) {
    const DogBreedSpec& spec = dogBreedSpec(params.breed);
    const DogPose pose = buildSamplePose(params);
    renderer_.renderDog(canvas, spec, pose, {params.origin, params.scale, params.dpiScale});
}

void DogTheme::renderCharacter(Canvas2D& canvas, float dpiScale) {
    const int side = std::max(248, static_cast<int>(std::ceil(310.0f * scale_)));
    const Vec2 origin{side * 0.50f, side * 0.76f};
    const DogBreedSpec& spec = dogBreedSpec(static_cast<DogBreed>(variantIndex_));
    const DogPose pose = poseHistInit_ ? currentPose_ : evalPose(makeLiveEvalParams(spec));
    renderer_.renderDog(canvas, spec, pose, {origin, scale_, dpiScale});
}

bool DogTheme::buildGpuScene(gpu::GpuFrameScene& outScene, float dpiScale) {
    if (!initializedPos_) return false;
    const int side = std::max(248, static_cast<int>(std::ceil(310.0f * scale_)));
    const int pxW = std::max(1, static_cast<int>(std::ceil(side * dpiScale)));
    const int pxH = pxW;
    const Vec2 origin{side * 0.50f, side * 0.76f};
    const DogBreedSpec& spec = dogBreedSpec(static_cast<DogBreed>(variantIndex_));
    const DogPose pose = poseHistInit_ ? currentPose_ : evalPose(makeLiveEvalParams(spec));
    return renderer_.buildDogGpuScene(outScene, spec, pose, {origin, scale_, dpiScale}, pxW, pxH);
}

bool DogTheme::buildStateSampleGpuScene(gpu::GpuFrameScene& outScene, const DogSampleParams& params,
                                        int pxW, int pxH) {
    const DogBreedSpec& spec = dogBreedSpec(params.breed);
    const DogPose pose = buildSamplePose(params);
    return renderer_.buildDogGpuScene(outScene, spec, pose, {params.origin, params.scale, params.dpiScale}, pxW, pxH);
}

LayerRequest DogTheme::propLayerRequest() const {
    LayerRequest req{};
    if (!ballActive_ || ballAlpha_ <= 0.02f) return req;
    const int side = std::max(96, static_cast<int>(std::ceil(108.0f * scale_)));
    req.visible = true;
    req.width = side;
    req.height = side;
    req.screenX = static_cast<int>(std::round(ballPos_.x - side * 0.5f * dpiScale_));
    req.screenY = static_cast<int>(std::round(ballPos_.y - side * 0.5f * dpiScale_));
    req.alpha = static_cast<uint8_t>(clampf(ballAlpha_, 0.0f, 1.0f) * 255.0f);
    return req;
}

void DogTheme::renderTennisBallSample(Canvas2D& canvas, Vec2 center, float scale, float dpiScale) {
    renderer_.renderTennisBall(canvas, center, scale, dpiScale, ballM_);
}

void DogTheme::renderProp(Canvas2D& canvas, float dpiScale) {
    const int side = std::max(96, static_cast<int>(std::ceil(108.0f * scale_)));
    renderer_.renderTennisBall(canvas, {side * 0.5f, side * 0.5f}, scale_, dpiScale, ballM_);
}

} // namespace ac
