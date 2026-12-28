#include "toothless_theme.h"

#include <algorithm>
#include <cmath>

namespace ac {

namespace {

constexpr float kDegT = kPi / 180.0f;
constexpr float kHeadScaleT = 0.80f;
constexpr Vec3 kDragonSkullR{28.5f, 17.6f, 23.0f};
constexpr int kTailSegsT = 14;
constexpr float kTailLenT = 62.0f;
constexpr float kTailR0T = 4.8f;
constexpr float kTailR1T = 1.8f;
constexpr float kReachT = 46.0f;
constexpr float kOutlineIsoT = 3.0f;

struct DragonEarSlice {
    float x, y, z, hw, hh, th, a, b;
};

DragonEarSlice evalDragonEar(float side, float pitch, float splay, float yNorm) {
    // Authentic chibi Night Fury paddle/teardrop ear-flaps: wider, sleeker, swept back & outward
    float prof = std::sin(clampf(yNorm, 0.0f, 1.0f) * kPi * 0.88f + 0.12f);
    float w = lerpf(4.6f, 9.8f, prof);
    float th = lerpf(3.2f, 6.2f, yNorm);
    float len = 25.0f;
    float baseX = 11.5f + (1.0f - yNorm) * 11.5f;
    float baseY = 10.5f + (1.0f - yNorm) * len * 0.42f;
    float baseZ = -4.5f - (1.0f - yNorm) * len * 0.86f;

    float a = -pitch * (1.0f - yNorm);
    float b = -splay * (1.0f - yNorm);
    float rx = baseX - 11.5f, ry = baseY - 10.5f, rz = baseZ + 4.5f;
    float ca = std::cos(a), sa = std::sin(a);
    float y1 = ry * ca - rz * sa, z1 = ry * sa + rz * ca;
    float cb = std::cos(b), sb = std::sin(b);
    float x2 = rx * cb - y1 * sb, y2 = rx * sb + y1 * cb;
    return {side * (11.5f + x2), 10.5f + y2, -4.5f + z1, w * 0.68f, 3.6f, th * 0.65f, a, side * b};
}

inline float dragonTailR(float idx) {
    return lerpf(kTailR0T, kTailR1T, std::pow(idx / static_cast<float>(kTailSegsT), 0.92f));
}

} // namespace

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
    monitorRect_ = area;
    dpiScale_ = newDpi;
    cursorPos_ = cursorPos;
    if (isMonitorSwitch) {
        chase_.onMonitorSwitched(area, dpiScale_);
        return;
    }
    chase_.reset(cursorPos, area, scale_, dpiScale_, offset_);
    chaseOut_ = chase_.lastOutput();
    yaw_ = chaseOut_.facingYaw3D;
    yawVel_ = 0.0f;
    charWorldPos_ = chaseOut_.position;
    initializedPos_ = true;
}

void ToothlessTheme::update(const InputSnapshot& input, double dtRaw) {
    float dt = clampf(static_cast<float>(dtRaw), 0.001f, 0.05f);
    animTime_ += dt;
    dpiScale_ = std::max(0.5f, input.dpiScale);
    monitorRect_ = input.monitorRect;
    cursorPos_ = input.cursorPos;

    if (!initializedPos_) onMonitorChanged(monitorRect_, dpiScale_, cursorPos_);

    // Gesture tracking: SoftPet triggers Toothless Dance! HardShake triggers SpinFall!
    // Use animTime_ consistently as the action/timer timebase so pauses or lag never freeze poses.
    double nowMs = animTime_ * 1000.0;
    if (gesture_.add(cursorPos_, nowMs)) {
        auto gr = gesture_.read(nowMs);
        if (gr.kind == GestureKind::HardShake && animTime_ >= gestureCooldown_) {
            activeAction_ = DragonState::SpinFall;
            actionStart_ = animTime_;
            actionUntil_ = animTime_ + 2.4;
            gestureCooldown_ = animTime_ + 2.6;
        } else if (gr.kind == GestureKind::SoftPet && animTime_ >= gestureCooldown_ && state_ != DragonState::SpinFall) {
            activeAction_ = DragonState::Dance;
            actionStart_ = animTime_;
            actionUntil_ = animTime_ + 2.2;
            gestureCooldown_ = animTime_ + 2.4;
        }
    }

    if (input.leftClicked || input.middleClicked) {
        activeAction_ = DragonState::PouncePlasma;
        actionStart_ = animTime_;
        actionUntil_ = animTime_ + 0.62;
        wingSpreadSpring_.impulse(4.0f);
        Vec2 toCur = cursorPos_ - charWorldPos_;
        float tl = std::max(1.0f, length2(toCur));
        particles_.burstPlasma({std::sin(yaw_) * 30.0f * scale_, -30.0f * scale_}, toCur / tl, 10, 130.0f * scale_, 5.5f * scale_);
    } else if (input.rightClicked) {
        activeAction_ = DragonState::Dance;
        actionStart_ = animTime_;
        actionUntil_ = animTime_ + 2.2;
    }
    const int wy = input.effectiveWheelY();
    const int wx = input.effectiveWheelX();
    if (wy != 0) {
        twirl_.reset();
        flip_.trigger(wy, 0.62f);
        activeAction_ = DragonState::BarrelRoll;
        actionStart_ = animTime_;
        actionUntil_ = animTime_ + flip_.duration;
    } else if (wx != 0) {
        flip_.reset();
        twirl_.trigger(wx, 0.56f);
        activeAction_ = DragonState::WheelSpin;
        actionStart_ = animTime_;
        actionUntil_ = animTime_ + twirl_.duration;
    }
    if (input.shakeTriggered) {
        activeAction_ = DragonState::SpinFall;
        actionStart_ = animTime_;
        actionUntil_ = animTime_ + 2.4;
    }

    flip_.step(dt);
    twirl_.step(dt);
    if (activeAction_ == DragonState::BarrelRoll) {
        actionUntil_ = flip_.isActive() ? (animTime_ + std::max(0.01f, flip_.duration - flip_.elapsed)) : animTime_;
    } else if (activeAction_ == DragonState::WheelSpin) {
        actionUntil_ = twirl_.isActive() ? (animTime_ + std::max(0.01f, twirl_.duration - twirl_.elapsed)) : animTime_;
    }

    bool actionActive = (animTime_ < actionUntil_);
    bool loading = (input.semanticCursor == CursorSemantic::Wait);
    bool moved = (length2(input.delta) > 3.5f * dpiScale_ || input.speed > 55.0f * dpiScale_);
    bool sleepingOrSitting = (!moved && !input.dragging && !actionActive &&
                              chaseOut_.atHome && input.quietSeconds >= 1.6);
    bool lockMove = (actionActive && (activeAction_ == DragonState::SpinFall ||
                                      activeAction_ == DragonState::Dance ||
                                      activeAction_ == DragonState::BarrelRoll ||
                                      activeAction_ == DragonState::WheelSpin)) ||
                    sleepingOrSitting;

    ChaseInput cin{};
    cin.cursorPos = cursorPos_;
    cin.cursorDelta = input.delta;
    cin.cursorSpeed = input.speed;
    cin.quietSeconds = input.quietSeconds;
    cin.monitorRect = monitorRect_;
    cin.scale = scale_;
    cin.dpiScale = dpiScale_;
    cin.speedScale = chaseSpeed_;
    cin.userOffset = offset_;
    cin.movementLocked = lockMove;
    cin.dragging = input.dragging;
    cin.directFollow = (followMode_ == FollowMode::Direct);
    cin.allowPounce = (!input.dragging && !actionActive);
    chaseOut_ = chase_.step(cin, dt);

    charWorldPos_ = chaseOut_.position;
    speed_ = chaseOut_.speed;
    stridePhase_ = chaseOut_.stridePhase;

    if (input.dragging) state_ = DragonState::DragOrb;
    else if (actionActive) state_ = activeAction_;
    else if (chaseOut_.state == ChaseState::PouncePrep) state_ = DragonState::PouncePrep;
    else if (chaseOut_.state == ChaseState::PounceAir) state_ = DragonState::PounceAir;
    else if (chaseOut_.state == ChaseState::PounceLand) state_ = DragonState::PounceLand;
    else if (chaseOut_.state == ChaseState::SkidTurn) state_ = DragonState::SkidTurn;
    else if (chaseOut_.state == ChaseState::AccelerateRun) state_ = (chaseOut_.speedNorm > 0.58f) ? DragonState::FlySprint : DragonState::Walk;
    else if (chaseOut_.state == ChaseState::Walk) state_ = DragonState::Walk;
    else if (chaseOut_.atHome && input.quietSeconds >= 4.6) state_ = DragonState::Sleep;
    else if (loading && speed_ < 40.0f && chaseOut_.atHome) state_ = DragonState::Loading;
    else if (chaseOut_.atHome && input.quietSeconds >= 1.6) state_ = DragonState::Sit;
    else state_ = DragonState::Idle;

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

    particles_.update(dt);
}

double ToothlessTheme::recommendedHz(int maxFps) const {
    if (orbActive_ || particles_.hasAlive() || speed_ > 25.0f * dpiScale_ ||
        flip_.isActive() || twirl_.isActive() ||
        state_ == DragonState::PouncePlasma || state_ == DragonState::Dance ||
        state_ == DragonState::BarrelRoll || state_ == DragonState::WheelSpin ||
        state_ == DragonState::SpinFall) {
        return static_cast<double>(std::min(maxFps, 120));
    }
    if (state_ == DragonState::Sleep) return 15.0;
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
                                                    float locoProg, float airH, float shScale, float shAlpha) const {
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
        p.tailSide = 0.35f + 0.16f * std::sin(t * 1.8f);
        p.tailCurlSide = -0.85f + 0.35f * std::sin(t * 1.8f - 0.5f);
        p.tailLift = 0.14f;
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
    case DragonState::PouncePlasma: {
        float u = clampf(static_cast<float>((t - actionStart_) / 0.62), 0.0f, 1.0f);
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
        const float arc = flip_.hopArc();
        p.pitch = flip_.angle;
        p.wingSpread = 0.92f;
        p.wingFlap = 0.25f * std::sin(flip_.angle);
        p.root.y = 10.0f + 26.0f * arc;
        p.shadowScale = 1.0f - 0.26f * arc;
        p.shadowAlpha = 1.0f - 0.30f * arc;
        break;
    }
    case DragonState::WheelSpin: {
        const float arc = twirl_.hopArc();
        p.yaw += twirl_.angle;
        p.roll = -twirl_.dir * 0.24f * arc;
        p.root.y = 10.0f * arc;
        p.wingSpread = 0.85f;
        p.wingFlap = 0.22f * std::sin(twirl_.angle);
        p.tailSide = -twirl_.dir * 0.55f * arc;
        break;
    }
    case DragonState::SpinFall: {
        float u = clampf(static_cast<float>((t - actionStart_) / 2.4), 0.0f, 1.0f);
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
        Vec3 nubPos = rig.head + rig.hx * (side * 25.0f) + rig.hy * (-2.5f) + rig.hz * (-4.5f);
        sdf_.addEllipsoid(kPartSkull, nubPos, rig.hx, rig.hy, rig.hz, 7.6f, 4.0f, 5.0f, fy, false);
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
                                    float scale, bool lightFury, int faceStyle) const {
    const ColorF irisOuter = lightFury ? ColorF::fromHex(0x176FC8) : ColorF::fromHex(0x166B2D);
    const ColorF irisMid   = lightFury ? ColorF::fromHex(0x53D0FF) : ColorF::fromHex(0x5EEB4C);
    const ColorF irisRim   = lightFury ? ColorF::fromHex(0xD4FAFF) : ColorF::fromHex(0xCEFF7D);
    const ColorF pupilCol  = ColorF::fromHex(0x06070B);
    const ColorF lineCol   = lightFury ? ColorF::fromHex(0x6D86AD) : ColorF::fromHex(0x526082);
    const ColorF browCol   = lightFury ? ColorF::fromHex(0x7E98C2) : ColorF::fromHex(0x3E4966);
    const ColorF scaleCol  = lightFury ? ColorF::fromHex(0x9FB5D6, 0.78f) : ColorF::fromHex(0x3D4863, 0.88f);

    SkullDecalProjector proj;

    // Subtle forehead dragon scale flecks (gives authentic Night Fury texture!)
    if (pose.spinAlpha <= 0.05f) {
        if (faceStyle == 2) {
            static const float kDia[4][2] = {{0.0f, 0.64f}, {-0.26f, 0.56f}, {0.26f, 0.56f}, {0.0f, 0.82f}};
            for (const auto& sc : kDia) {
                proj.setup(sdf_, rig.head, rig.hx, rig.hy, rig.hz, kDragonSkullR, kHeadScaleT, sc[0], sc[1], 0.4f);
                SkullDecalPt p = proj.map(0.0f, 0.0f);
                if (!p.ok || p.facing < 0.22f) continue;
                Path2D dm;
                dm.moveTo({p.u, p.v - 2.2f});
                dm.lineTo({p.u + 1.7f, p.v});
                dm.lineTo({p.u, p.v + 2.2f});
                dm.lineTo({p.u - 1.7f, p.v});
                dm.closePath();
                canvas.fillPath(dm, scaleCol.withAlpha(scaleCol.a * smoothstep(0.22f, 0.42f, p.facing)));
            }
        } else {
            static const float kSpots[3][3] = {
                {-0.26f, 0.64f, 1.4f}, {0.26f, 0.64f, 1.4f}, {0.0f, 0.72f, 1.55f}
            };
            for (const auto& sc : kSpots) {
                proj.setup(sdf_, rig.head, rig.hx, rig.hy, rig.hz, kDragonSkullR, kHeadScaleT, sc[0], sc[1], 0.4f);
                SkullDecalPt p = proj.map(0.0f, 0.0f);
                if (!p.ok || p.facing < 0.22f) continue;
                canvas.fillEllipse({p.u, p.v}, sc[2] * 1.1f, sc[2] * 0.72f,
                                   scaleCol.withAlpha(scaleCol.a * smoothstep(0.22f, 0.42f, p.facing)));
            }
        }
    }

    // Optional soft rosy cheek tint for Candidate B (chibi cat-dragon)
    if (faceStyle == 1 && pose.eyeDizzy <= 0.5f) {
        for (float side : {1.0f, -1.0f}) {
            proj.setup(sdf_, rig.head, rig.hx, rig.hy, rig.hz, kDragonSkullR, kHeadScaleT, side * 0.68f, -0.14f, 0.35f);
            SkullDecalPt cp = proj.map(0.0f, 0.0f);
            if (!cp.ok || cp.facing < 0.16f) continue;
            float vis = smoothstep(0.16f, 0.35f, cp.facing);
            canvas.fillEllipse({cp.u, cp.v}, 4.8f, 2.4f,
                               (lightFury ? ColorF::fromHex(0xFF9EC4, 0.36f * vis) : ColorF::fromHex(0xD87CA8, 0.30f * vis)));
        }
    }

    // Eyes with multi-stop chartreuse-emerald iris, heavy expressive brow ridge & dual catchlights
    const float eyeRx = (faceStyle == 1) ? 8.6f : (faceStyle == 2) ? 8.4f : 7.8f;
    const float eyeRy = (faceStyle == 1) ? 7.8f : (faceStyle == 2) ? 5.5f : 6.9f;
    const float eyeAz = (faceStyle == 1) ? 0.50f : 0.47f;
    const float eyeEl = (faceStyle == 1) ? 0.12f : 0.14f;
    const float slitBase = (faceStyle == 2) ? std::max(pose.pupilSlit, 0.52f)
                         : (faceStyle == 1) ? (pose.pupilSlit * 0.35f)
                         : pose.pupilSlit;
    const bool fierce = (pose.plasmaGlow > 0.12f || pose.pupilSlit > 0.65f);

    for (float side : {1.0f, -1.0f}) {
        proj.setup(sdf_, rig.head, rig.hx, rig.hy, rig.hz, kDragonSkullR, kHeadScaleT,
                   side * eyeAz, eyeEl, 0.4f);
        float vis = smoothstep(0.08f, 0.25f, proj.map(0, 0).facing);
        if (vis <= 0.01f) continue;

        if (pose.eyeDizzy > 0.5f) {
            std::vector<SkullDecalPt> sp;
            for (int i = 0; i <= 32; ++i) {
                float u = static_cast<float>(i) / 32.0f;
                float a = u * kTau * 2.1f + pose.fxPhase * kTau * 2.0f * side;
                float r = 7.4f * (0.08f + 0.92f * u);
                sp.push_back(proj.map(std::cos(a) * r * side, std::sin(a) * r));
            }
            drawDecalCurve(canvas, sp, false, 1.9f, 0.9f / std::max(0.4f, scale), irisMid.withAlpha(vis));
            continue;
        }

        if (pose.eyeOpen < 0.35f) {
            std::vector<SkullDecalPt> arc;
            for (int i = 0; i <= 12; ++i) {
                float u = static_cast<float>(i) / 12.0f;
                float x = lerpf(-6.8f, 6.8f, u);
                float y = -1.2f + std::sin(kPi * u) * 3.0f;
                arc.push_back(proj.map(x, y));
            }
            drawDecalCurve(canvas, arc, false, 2.2f, 1.0f / std::max(0.4f, scale), irisMid.withAlpha(vis));
            continue;
        }

        auto buildEyeShape = [&](float rx, float ry, float oy, float slant) -> Path2D {
            Path2D p;
            int valid = 0;
            for (int i = 0; i < 24; ++i) {
                float a = static_cast<float>(i) / 24.0f * kTau;
                float cx = std::cos(a) * rx;
                float sy = std::sin(a) * ry;
                float skew = cx * slant * side;
                SkullDecalPt pt = proj.map(cx, oy + sy + skew);
                if (!pt.ok) continue;
                if (valid == 0) p.moveTo({pt.u, pt.v});
                else p.lineTo({pt.u, pt.v});
                ++valid;
            }
            if (valid >= 4) p.closePath();
            return p;
        };

        const float slant = (faceStyle == 2) ? 0.14f : (fierce ? 0.10f : 0.04f);
        Path2D iris = buildEyeShape(eyeRx, eyeRy, 0.0f, slant);
        Path2D irisMidP = buildEyeShape(eyeRx * 0.85f, eyeRy * 0.82f, -0.35f, slant * 0.8f);
        Path2D irisRimP = buildEyeShape(eyeRx * 0.62f, eyeRy * 0.36f, -eyeRy * 0.38f, 0.0f);
        float slit = clampf(slitBase, 0.0f, 1.0f);
        float prx = (faceStyle == 1) ? lerpf(6.1f, 3.0f, slit) : lerpf(5.3f, 2.0f, slit);
        float pry = (faceStyle == 1) ? lerpf(5.8f, 6.4f, slit) : lerpf(5.1f, eyeRy * 0.88f, slit);
        Path2D pupil = buildEyeShape(prx, pry, 0.05f, 0.0f);

        if (!iris.empty()) canvas.fillPath(iris, irisOuter.withAlpha(vis));
        if (!irisMidP.empty()) canvas.fillPath(irisMidP, irisMid.withAlpha(vis));
        if (!irisRimP.empty()) canvas.fillPath(irisRimP, irisRim.withAlpha(vis * 0.72f));
        if (!pupil.empty()) canvas.fillPath(pupil, pupilCol.withAlpha(vis));

        // Dual glossy highlights (+ bonus tiny rim dot in A/B)
        SkullDecalPt sp1 = proj.map(-2.4f * side, eyeRy * 0.34f);
        SkullDecalPt sp2 = proj.map(2.2f * side, -eyeRy * 0.28f);
        SkullDecalPt sp3 = proj.map(-0.6f * side, -eyeRy * 0.56f);
        if (sp1.ok) canvas.fillCircle({sp1.u, sp1.v}, (faceStyle == 1) ? 2.55f : 2.15f, ColorF{1, 1, 1, vis * 0.97f});
        if (sp2.ok) canvas.fillCircle({sp2.u, sp2.v}, (faceStyle == 1) ? 1.35f : 1.05f, ColorF{1, 1, 1, vis * 0.92f});
        if (sp3.ok && faceStyle != 2) canvas.fillCircle({sp3.u, sp3.v}, 0.72f, irisRim.withAlpha(vis * 0.88f));

        // Expressive upper brow overhang curve along top edge of eye
        if (faceStyle != 1 || fierce) {
            std::vector<SkullDecalPt> brow;
            for (int i = 0; i <= 10; ++i) {
                float u = static_cast<float>(i) / 10.0f;
                float bx = lerpf(-eyeRx * 0.95f, eyeRx * 0.95f, u) * side;
                float arch = std::sin(kPi * u) * ((faceStyle == 2) ? 1.4f : 2.1f);
                float tiltY = (fierce || faceStyle == 2) ? lerpf(-1.8f, 1.2f, u) : lerpf(-0.3f, 0.7f, u);
                brow.push_back(proj.map(bx, eyeRy * 0.94f + arch + tiltY));
            }
            drawDecalCurve(canvas, brow, false, (faceStyle == 2) ? 2.4f : 1.85f,
                           0.95f / std::max(0.4f, scale), browCol.withAlpha(vis * 0.95f));
        }
    }

    // Two cute outward-angled comma nostril slits on the short blunt snout!
    for (float side : {1.0f, -1.0f}) {
        proj.setup(sdf_, rig.head, rig.hx, rig.hy, rig.hz, kDragonSkullR, kHeadScaleT,
                   side * 0.135f, -0.055f, 0.45f);
        SkullDecalPt n0 = proj.map(-0.6f * side, -0.55f);
        if (!n0.ok || n0.facing < 0.16f) continue;
        float nVis = smoothstep(0.16f, 0.34f, n0.facing);
        if (faceStyle == 1) {
            canvas.fillCircle({n0.u, n0.v}, 1.25f, lineCol.withAlpha(nVis * 0.92f));
        } else {
            std::vector<SkullDecalPt> nostril;
            nostril.push_back(proj.map(-1.2f * side, -1.0f));
            nostril.push_back(proj.map(0.0f, 0.25f));
            nostril.push_back(proj.map(1.1f * side, 0.85f));
            drawDecalCurve(canvas, nostril, false, 1.35f, 0.85f / std::max(0.4f, scale),
                           lineCol.withAlpha(nVis * 0.92f));
        }
    }

    // Expressive Toothless gummy cat-dragon smile / Dance grin / plasma charge roar
    proj.setup(sdf_, rig.head, rig.hx, rig.hy, rig.hz, kDragonSkullR, kHeadScaleT, 0.0f, -0.32f, 0.55f);
    float mVis = smoothstep(0.06f, 0.24f, proj.map(0, 0).facing);
    if (mVis > 0.02f) {
        if (pose.plasmaGlow > 0.15f) {
            Path2D glow, core;
            for (int i = 0; i < 20; ++i) {
                float a = static_cast<float>(i) / 20.0f * kTau;
                SkullDecalPt p1 = proj.map(std::cos(a) * 8.6f, 1.0f + std::sin(a) * 4.5f);
                SkullDecalPt p2 = proj.map(std::cos(a) * 4.8f, 1.0f + std::sin(a) * 2.5f);
                if (i == 0) { glow.moveTo({p1.u, p1.v}); core.moveTo({p2.u, p2.v}); }
                else { glow.lineTo({p1.u, p1.v}); core.lineTo({p2.u, p2.v}); }
            }
            glow.closePath(); core.closePath();
            canvas.fillPath(glow, ColorF::fromHex(0x8E52FF, mVis * 0.95f));
            canvas.fillPath(core, ColorF::fromHex(0xE6FBFF, mVis));
            // Tiny dragon fang tips visible during roar!
            for (float side : {1.0f, -1.0f}) {
                SkullDecalPt f0 = proj.map(side * 4.8f, 3.6f);
                SkullDecalPt f1 = proj.map(side * 3.8f, 1.2f);
                SkullDecalPt f2 = proj.map(side * 2.9f, 3.8f);
                if (f0.ok && f1.ok && f2.ok) {
                    Path2D fg;
                    fg.moveTo({f0.u, f0.v}); fg.lineTo({f1.u, f1.v}); fg.lineTo({f2.u, f2.v}); fg.closePath();
                    canvas.fillPath(fg, ColorF{1, 1, 1, mVis * 0.92f});
                }
            }
        } else if (pose.mouthOpen > 0.2f) {
            Path2D mouth, tongue;
            for (int i = 0; i < 20; ++i) {
                float a = static_cast<float>(i) / 20.0f * kTau;
                SkullDecalPt pt = proj.map(std::cos(a) * 9.6f, 1.1f + std::sin(a) * 4.1f);
                if (i == 0) mouth.moveTo({pt.u, pt.v});
                else mouth.lineTo({pt.u, pt.v});
                SkullDecalPt tp = proj.map(std::cos(a) * 5.8f, -0.8f + std::sin(a) * 2.2f);
                if (i == 0) tongue.moveTo({tp.u, tp.v});
                else tongue.lineTo({tp.u, tp.v});
            }
            mouth.closePath();
            tongue.closePath();
            canvas.fillPath(mouth, ColorF::fromHex(0x8C3649, mVis));
            canvas.fillPath(tongue, ColorF::fromHex(0xEC7F96, mVis));
            // Upper gummy lip outline
            std::vector<SkullDecalPt> lip;
            for (int i = 0; i <= 12; ++i) {
                float u = static_cast<float>(i) / 12.0f;
                float x = lerpf(-9.8f, 9.8f, u);
                float y = 2.6f - std::sin(kPi * u) * 0.8f;
                lip.push_back(proj.map(x, y));
            }
            drawDecalCurve(canvas, lip, false, 1.35f, 0.85f / std::max(0.4f, scale), lineCol.withAlpha(mVis));
        } else if (faceStyle == 1) {
            // Adorable tiny cat "w" gummy smile
            std::vector<SkullDecalPt> wSmile;
            for (int i = 0; i <= 16; ++i) {
                float u = static_cast<float>(i) / 16.0f;
                float x = lerpf(-8.0f, 8.0f, u);
                float y = 1.6f - std::abs(std::sin(kPi * 2.0f * u)) * 2.0f + (u > 0.45f && u < 0.55f ? 0.8f : 0.0f);
                wSmile.push_back(proj.map(x, y));
            }
            drawDecalCurve(canvas, wSmile, false, 1.55f, 0.85f / std::max(0.4f, scale), lineCol.withAlpha(mVis));
        } else if (faceStyle == 2) {
            // Sleek confident slight grin
            std::vector<SkullDecalPt> smirk;
            for (int i = 0; i <= 14; ++i) {
                float u = static_cast<float>(i) / 14.0f;
                float x = lerpf(-10.2f, 10.6f, u);
                float y = 1.6f + u * 0.8f - std::sin(kPi * u) * 1.5f;
                smirk.push_back(proj.map(x, y));
            }
            drawDecalCurve(canvas, smirk, false, 1.65f, 0.90f / std::max(0.4f, scale), lineCol.withAlpha(mVis));
        } else {
            // Signature wide gentle Toothless gummy smile with subtle cheek dimples!
            std::vector<SkullDecalPt> smile;
            for (int i = 0; i <= 16; ++i) {
                float u = static_cast<float>(i) / 16.0f;
                float x = lerpf(-11.8f, 11.8f, u);
                float y = 2.6f - std::sin(kPi * u) * 2.6f;
                smile.push_back(proj.map(x, y));
            }
            drawDecalCurve(canvas, smile, false, 1.65f, 0.9f / std::max(0.4f, scale), lineCol.withAlpha(mVis));
            for (float side : {1.0f, -1.0f}) {
                std::vector<SkullDecalPt> dimp;
                dimp.push_back(proj.map(side * 12.2f, 1.8f));
                dimp.push_back(proj.map(side * 11.4f, 3.4f));
                drawDecalCurve(canvas, dimp, false, 1.25f, 0.75f / std::max(0.4f, scale), lineCol.withAlpha(mVis * 0.85f));
            }
        }
    }

    // Loading spinner on forehead
    if (pose.spinAlpha > 0.01f) {
        proj.setup(sdf_, rig.head, rig.hx, rig.hy, rig.hz, kDragonSkullR, kHeadScaleT, 0.0f, 0.96f, 5.0f);
        drawForeheadSpinner(canvas, proj, pose.spinPhase, pose.spinAlpha,
                            ColorF{1, 1, 1, 1}, lightFury ? ColorF::fromHex(0x45A8E8) : ColorF::fromHex(0x2F9942));
    }
}

void ToothlessTheme::renderStateSample(Canvas2D& canvas, DragonState st, float timeSec,
                                       float yawRad, Vec2 origin, float scale, bool lightFury, float dpiScale,
                                       float locoProg, float airH, float shScale, float shAlpha, int faceStyle) {
    double savedStart = actionStart_;
    actionStart_ = 0.0;
    DragonPose pose = evalPose(st, timeSec, yawRad, locoProg, airH, shScale, shAlpha);
    actionStart_ = savedStart;
    if (st == DragonState::PouncePlasma) { pose.plasmaGlow = 1.0f; pose.pupilSlit = 1.0f; pose.wingSpread = 0.85f; pose.impact = 0.85f; }
    if (st == DragonState::FlySprint) { pose.wingSpread = 1.0f; pose.wingFlap = 0.20f; }
    if (st == DragonState::Dance) { pose.wingSpread = 0.96f; pose.notes = 1.0f; pose.hearts = 0.7f; }

    SolvedDragon rig;
    solveDragon(pose, rig);
    bool hiRes = (scale * dpiScale > 2.2f);
    buildDragonSdf(rig, pose, scale * dpiScale, hiRes);

    canvas.setTransform(Mat2D::scale(dpiScale, dpiScale));
    canvas.pushTransform();
    canvas.concatTransform(Mat2D::translate(origin.x, origin.y));
    canvas.concatTransform(Mat2D::scale(scale, scale));

    sdf_.drawShadow(canvas, pose.shadowAlpha, pose.shadowScale, rig.root, hiRes);

    // Depth-sort wings relative to body center; when facing camera (Dance/front view), draw BOTH wings cleanly behind torso!
    bool bothBehind = (st == DragonState::Dance || std::cos(pose.yaw) > 0.35f);
    ProjPt shL = project22(rig.chest + rig.bx * 8.0f);
    ProjPt shR = project22(rig.chest - rig.bx * 8.0f);
    float farSide = (shL.depth < shR.depth) ? 1.0f : -1.0f;
    float nearSide = -farSide;

    // Pass 1: Unified die-cut white sticker border (#F6F6F3)
    drawWing(canvas, rig, pose, farSide, lightFury, true);
    if (bothBehind) drawWing(canvas, rig, pose, nearSide, lightFury, true);
    drawTailFins(canvas, rig, pose, lightFury, true);
    Path2D stickerPath, bodyPath;
    sdf_.extractContours(sdf_.combinedField(), kOutlineIsoT, 5, stickerPath);
    sdf_.extractContours(sdf_.combinedField(), 0.0f, 1, bodyPath);
    canvas.fillPath(stickerPath, stickerWhite());
    if (!bothBehind) drawWing(canvas, rig, pose, nearSide, lightFury, true);

    // Pass 2: Far wing -> (near wing if bothBehind) -> tail fins -> body -> dorsal scutes -> face -> (near wing)
    drawWing(canvas, rig, pose, farSide, lightFury, false);
    if (bothBehind) drawWing(canvas, rig, pose, nearSide, lightFury, false);
    drawTailFins(canvas, rig, pose, lightFury, false);

    ColorF bodyCol = lightFury ? ColorF::fromHex(0xD8E4F6) : ColorF::fromHex(0x14161D);
    ColorF rimCol = lightFury ? ColorF::fromHex(0x7288AE) : ColorF::fromHex(0x3A4154);
    canvas.fillPath(bodyPath, bodyCol);
    if (lightFury) {
        // Crisp slate silhouette stroke inside white sticker halo so Light Fury never washes out!
        canvas.strokePath(bodyPath, 1.85f, ColorF::fromHex(0x7288AE, 0.85f), true, true);
    }
    drawDorsalScutes(canvas, rig, lightFury);
    drawDragonFace(canvas, rig, pose, scale * dpiScale, lightFury, faceStyle);

    ProjPt tL = project22(rig.earLTip), tR = project22(rig.earRTip);
    sdf_.drawRim(canvas, rimCol, scale * dpiScale, {tL.x, tL.y}, {tR.x, tR.y});
    if (!bothBehind) drawWing(canvas, rig, pose, nearSide, lightFury, false);

    // Sticker comic FX (cleanly positioned around head/feet, never on eyes!)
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

    canvas.pushTransform();
    canvas.concatTransform(Mat2D::translate(origin.x, origin.y));
    particles_.render(canvas);
    canvas.popTransform();
}

void ToothlessTheme::renderCharacter(Canvas2D& canvas, float dpiScale) {
    int side = std::max(256, static_cast<int>(std::ceil(320.0f * scale_)));
    Vec2 origin{side * 0.50f, side * 0.76f};
    renderStateSample(canvas, state_, animTime_, yaw_, origin, scale_, variantIndex_ == 1, dpiScale,
                      chaseOut_.stateProgress, chaseOut_.airHeight, chaseOut_.shadowScale, chaseOut_.shadowAlpha);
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
