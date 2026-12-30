#include "humanoid_animator.h"

#include "core/math_utils.h"
#include <algorithm>
#include <cmath>

namespace ac {

namespace {

bool isHighPriorityPose(HumanoidPose p) {
    return p == HumanoidPose::Pounce || p == HumanoidPose::Shock;
}

bool isLocomotionPose(HumanoidPose p) {
    return p == HumanoidPose::Run || p == HumanoidPose::Pounce;
}

bool isDirectionalPose(HumanoidPose p) {
    return p == HumanoidPose::Run || p == HumanoidPose::Pounce;
}

} // namespace

void HumanoidAnimator::reset() {
    squashDyn_.reset(1.0f);
    skewDyn_.reset(0.0f);
    tiltDyn_.reset(0.0f);
    hairLagDyn_.reset(0.0f);
    flipDyn_.reset(1.0f);
    desatDyn_.reset(0.0f);
    turnYawDyn_.reset(0.0f);
    headYawDyn_.reset(0.0f);
    headPitchDyn_.reset(0.0f);
    bodyPitchDyn_.reset(0.0f);
    hairSwingDyn_.reset(0.0f);
    hairLoftDyn_.reset(1.0f);
    tailSwingDyn_.reset(0.0f);
    wingFlapDyn_.reset(0.0f);
    prevHeadYawRad_ = 0.0f;
    hairChain_.reset();
    tailChain_.reset();
    wingChain_.reset();
    pendingChainKick_ = 0.0f;
    eyeLookX_ = 0.0f;
    eyeLookY_ = 0.0f;
    blinkTimer_ = facialRng_.range(2.6f, 5.2f);
    blinkPhase_ = -1.0f;
    blinkDoublePending_ = false;
    blinkDoubleGap_ = 0.0f;
    blushAlpha_ = 0.0f;
    curPose_ = HumanoidPose::Idle;
    prevPose_ = HumanoidPose::Idle;
    usingSideView_ = false;
    crossfadeT_ = 1.0f;
    dwellTimer_ = 1.0f;
    settledHoldSec_ = 0.0f;
    lastOut_ = {};
}

HumanoidPose HumanoidAnimator::resolveDesiredPose(const ChaseOutput& chase, HumanoidExpr expr,
                                                  const HumanoidStylePack& pack) const {
    auto has = [&](HumanoidPose p) { return pack.poses[static_cast<size_t>(p)].valid(); };

    if (chase.state == ChaseState::PounceAir) {
        if (has(HumanoidPose::Pounce)) return HumanoidPose::Pounce;
        if (has(HumanoidPose::Run)) return HumanoidPose::Run;
        if (has(HumanoidPose::Action)) return HumanoidPose::Action;
    } else if (chase.state == ChaseState::Walk ||
               chase.state == ChaseState::AccelerateRun ||
               chase.state == ChaseState::PouncePrep ||
               chase.state == ChaseState::PounceLand ||
               chase.state == ChaseState::SkidTurn) {
        if (has(HumanoidPose::Run)) return HumanoidPose::Run;
    }

    switch (expr) {
    case HumanoidExpr::Sleep:
        if (has(HumanoidPose::Sleep)) return HumanoidPose::Sleep;
        break;
    case HumanoidExpr::Shock:
    case HumanoidExpr::Petrified:
        if (has(HumanoidPose::Shock)) return HumanoidPose::Shock;
        break;
    case HumanoidExpr::HoldProp:
        if (has(HumanoidPose::HoldProp)) return HumanoidPose::HoldProp;
        if (has(HumanoidPose::Action)) return HumanoidPose::Action;
        break;
    case HumanoidExpr::Smug:
        if (has(HumanoidPose::Smug)) return HumanoidPose::Smug;
        if (has(HumanoidPose::Action)) return HumanoidPose::Action;
        break;
    case HumanoidExpr::Peek:
        if (has(HumanoidPose::Peek)) return HumanoidPose::Peek;
        break;
    case HumanoidExpr::Excited:
    case HumanoidExpr::HappyPet:
        if (has(HumanoidPose::Action)) return HumanoidPose::Action;
        break;
    default:
        break;
    }
    return HumanoidPose::Idle;
}

HumanoidAnimOutput HumanoidAnimator::step(const ChaseOutput& chase, HumanoidExpr expr,
                                          const HumanoidStylePack& pack, bool isPixel,
                                          bool hasPetrifiedDesat, float scale, float timeSec,
                                          float quietSeconds, float dtRaw,
                                          Vec2 lookRelNorm, float chaseSpeed) {
    float dt = clampf(dtRaw, 0.001f, 0.05f);
    float safeSpeed = clampf(chaseSpeed, 0.40f, 2.50f);
    float lx = clampf(lookRelNorm.x, -1.0f, 1.0f);
    float ly = clampf(lookRelNorm.y, -1.0f, 1.0f);
    dwellTimer_ += dt;

    HumanoidPose wantPose = resolveDesiredPose(chase, expr, pack);
    bool allowSwap = (wantPose != curPose_);
    if (allowSwap) {
        bool urgent = isHighPriorityPose(wantPose) || isHighPriorityPose(curPose_) ||
                      (wantPose == HumanoidPose::Action && curPose_ == HumanoidPose::Idle);
        bool locoToggle = (isLocomotionPose(wantPose) != isLocomotionPose(curPose_));
        if (!urgent && locoToggle && dwellTimer_ < 0.11f / std::sqrt(safeSpeed)) {
            allowSwap = false;
        }
    }
    if (allowSwap) {
        prevPose_ = curPose_;
        curPose_ = wantPose;
        crossfadeT_ = 1.0f;
        dwellTimer_ = 0.0f;
        squashDyn_.impulse(-1.5f);
    }

    // Crisp 4-frame distance-coupled running cycle (zero double-leg ghosting!).
    int runFrameCount = static_cast<int>(pack.poses[static_cast<size_t>(HumanoidPose::Run)].frames.size());
    int frameA = 0, frameB = 0;
    if (runFrameCount >= 2) {
        float normCycle = std::fmod(chase.stridePhase / kTau, 1.0f);
        if (normCycle < 0.0f) normCycle += 1.0f;
        float fPos = normCycle * static_cast<float>(runFrameCount);
        frameA = static_cast<int>(std::floor(fPos)) % runFrameCount;
        frameB = frameA;
    }

    // Second-Order Dynamics secondary motion (all foot-pivot anchored!).
    float targetSquash = chase.squashY;
    if (chase.justLanded) squashDyn_.impulse(-3.8f);
    if (chase.justLaunchedAir) squashDyn_.impulse(2.8f);
    float sy = clampf(squashDyn_.step(targetSquash, dt), 0.62f, 1.38f);
    float sx = 1.0f / std::sqrt(std::max(0.25f, sy));

    // Forward lean shear driven by horizontal velocity & acceleration.
    float targetSkew = 0.0f;
    if (chase.state == ChaseState::Walk || chase.state == ChaseState::AccelerateRun) {
        targetSkew = clampf((-chase.velocity.x * 0.00018f - chase.acceleration.x * 0.000018f) / safeSpeed, -0.14f, 0.14f);
    } else if (chase.state == ChaseState::SkidTurn) {
        targetSkew = clampf((chase.velocity.x * 0.00022f) / safeSpeed, -0.16f, 0.16f);
    } else if (chase.state == ChaseState::PounceAir) {
        targetSkew = clampf((-chase.velocity.x * 0.00012f) / safeSpeed, -0.12f, 0.12f);
    }
    float skewX = clampf(skewDyn_.step(targetSkew, dt), -0.18f, 0.18f);

    // Subtle body roll/tilt + rhythmic counter-sway during stride (<= +-5 deg!).
    float targetTilt = clampf(chase.bodyLean * 0.34f, -0.16f, 0.16f);
    if (curPose_ == HumanoidPose::Run && chase.gaitWeight > 0.15f) {
        targetTilt += std::sin(chase.stridePhase) * 0.045f * chase.gaitWeight;
    } else if (expr == HumanoidExpr::HappyPet) {
        targetTilt += std::sin(timeSec * 8.0f) * 0.055f;
    } else if (expr == HumanoidExpr::Drowsy) {
        targetTilt += std::sin(timeSec * 1.4f) * 0.06f;
    } else if (expr == HumanoidExpr::Shock) {
        targetTilt += std::sin(timeSec * 38.0f) * 0.055f;
    }
    float tiltRad = clampf(tiltDyn_.step(targetTilt, dt), -0.22f, 0.22f);

    float breathRate = (quietSeconds >= 6.0f) ? 1.5f : 2.5f;
    float breathWave = std::sin(timeSec * breathRate);
    float breathOff = breathWave * 1.15f * scale;

    // Continuous 3D turntable yaw/pitch + Live2D-style cursor head tracking.
    const bool directional = isDirectionalPose(curPose_);
    float targetTurnRad = 0.0f;
    float targetHeadYaw = 0.0f;
    float targetHeadPitch = 0.0f;
    float targetBodyPitch = 0.0f;

    if (directional) {
        bool mostlyVertical = (std::abs(chase.velocity.x) <= 55.0f * safeSpeed &&
                               std::abs(chase.velocity.y) > 35.0f * safeSpeed);
        if (mostlyVertical) {
            targetTurnRad = clampf(chase.facingDirSmooth * 0.92f, -1.42f, 1.42f);
        } else {
            targetTurnRad = clampf(std::sin(chase.facingYaw3D) * 1.42f, -1.42f, 1.42f);
        }
        targetHeadYaw = clampf(targetTurnRad * 0.55f + lx * 0.22f, -0.68f, 0.68f);

        if (chase.state == ChaseState::PounceAir) {
            targetBodyPitch = lerpf(0.28f, -0.26f, clampf(chase.stateProgress, 0.0f, 1.0f));
            targetHeadPitch = clampf(targetBodyPitch * 0.85f + 0.06f, -0.34f, 0.34f);
        } else {
            float vyNorm = clampf(chase.velocity.y / std::max(280.0f, 750.0f * safeSpeed), -1.0f, 1.0f);
            targetBodyPitch = -vyNorm * 0.22f;
            targetHeadPitch = clampf(targetBodyPitch + (-ly) * 0.14f, -0.34f, 0.34f);
        }
    } else if (expr == HumanoidExpr::Sleep) {
        targetTurnRad = 0.0f;
        targetHeadYaw = 0.0f;
        targetHeadPitch = -0.12f - 0.05f * breathWave;
        targetBodyPitch = targetHeadPitch * 0.32f;
    } else {
        targetTurnRad = clampf(lx * 0.42f, -0.45f, 0.45f);
        targetHeadYaw = clampf(lx * 0.58f, -0.60f, 0.60f);
        targetHeadPitch = clampf((-ly) * 0.34f, -0.34f, 0.34f);
        targetBodyPitch = targetHeadPitch * 0.32f;
    }

    float turnYawRad = clampf(turnYawDyn_.step(targetTurnRad, dt), -1.48f, 1.48f);
    float headYawRad = clampf(headYawDyn_.step(targetHeadYaw, dt), -0.75f, 0.75f);
    float headPitchRad = clampf(headPitchDyn_.step(targetHeadPitch, dt), -0.45f, 0.45f);
    float bodyPitchRad = clampf(bodyPitchDyn_.step(targetBodyPitch, dt), -0.45f, 0.45f);
    float bodyYawRad = clampf(turnYawRad * 0.48f, -0.58f, 0.58f);
    if (directional) {
        float absTurn = std::abs(turnYawRad);
        if (!usingSideView_ && absTurn >= 0.52f) {
            usingSideView_ = true;
            squashDyn_.impulse(-1.4f);
        } else if (usingSideView_ && absTurn <= 0.42f) {
            usingSideView_ = false;
            squashDyn_.impulse(-1.1f);
        }
    } else {
        usingSideView_ = false;
    }
    float sideBlend = usingSideView_ ? 1.0f : 0.0f;
    float sideSign = (turnYawRad >= 0.0f) ? 1.0f : -1.0f;
    float depthScale = clampf(1.0f - bodyPitchRad * 0.16f, 0.955f, 1.045f);

    // Backwards-compatible flipScaleX (never collapses into a thin 0.14 card edge!).
    float targetFlip = directional ? (chase.facingDirSmooth >= 0.0f ? 1.0f : -1.0f) : 1.0f;
    float rawFlip = flipDyn_.step(targetFlip, dt);
    float absFlip = std::abs(rawFlip);
    float flipScaleX = (rawFlip >= 0.0f ? 1.0f : -1.0f) * std::max(0.84f, std::min(1.0f, absFlip));
    float flipHop = (directional && std::abs(std::abs(turnYawRad) - 0.48f) < 0.16f)
        ? (1.0f - std::abs(std::abs(turnYawRad) - 0.48f) / 0.16f) * 2.2f * scale
        : 0.0f;

    // Smooth C-infinity stride bounce (zero abs-sin cusp!).
    float hopLift = 0.0f;
    if (chase.state == ChaseState::Walk || chase.state == ChaseState::AccelerateRun || chase.gaitWeight > 0.12f) {
        float amp = (runFrameCount >= 2 ? 3.8f : 5.2f) * scale;
        hopLift = chase.strideBounce * amp;
    } else if (chase.state == ChaseState::Idle && expr == HumanoidExpr::Excited) {
        hopLift = 0.5f * (1.0f - std::cos(timeSec * 9.5f)) * 4.2f * scale;
    }

    float hairLagTarget = clampf((-chase.velocity.x * 0.0028f - chase.acceleration.x * 0.0003f) / safeSpeed, -2.6f, 2.6f) * scale;
    float hairLag = hairLagDyn_.step(hairLagTarget, dt);

    // Secondary damped spring-pendulum physics for back hair, tail, and wings.
    if (chase.justLanded) {
        hairLoftDyn_.impulse(2.4f);
        tailSwingDyn_.impulse(chase.facingDirSmooth >= 0.0f ? 2.6f : -2.6f);
        wingFlapDyn_.impulse(-2.2f);
    } else if (chase.justLaunchedAir) {
        hairLoftDyn_.impulse(-1.8f);
        tailSwingDyn_.impulse(chase.facingDirSmooth >= 0.0f ? -2.2f : 2.2f);
        wingFlapDyn_.impulse(3.2f);
    }
    if (chase.justSkidded) {
        tailSwingDyn_.impulse(chase.velocity.x >= 0.0f ? -3.0f : 3.0f);
    }

    const float headYawVel = (headYawRad - prevHeadYawRad_) / std::max(0.002f, dt);
    prevHeadYawRad_ = headYawRad;
    const float breeze = std::sin(timeSec * 1.9f) * 0.025f + std::sin(timeSec * 3.1f) * 0.015f;
    const float hairSwingTarget = clampf(
        (-chase.velocity.x * 0.00010f - chase.acceleration.x * 0.000012f) / safeSpeed -
        headYawVel * 0.016f + breeze,
        -0.14f, 0.14f);
    const float hairSwingRad = clampf(hairSwingDyn_.step(hairSwingTarget, dt), -0.14f, 0.14f);
    const float hairLoftTarget = (chase.state == ChaseState::PounceAir) ? 1.045f : (1.0f + 0.012f * breathWave);
    const float hairLoftScaleY = clampf(hairLoftDyn_.step(hairLoftTarget, dt), 0.95f, 1.07f);
    const float hairTipWaveDip = clampf(hairLag * 1.15f - hairSwingDyn_.velocity() * 1.4f * scale, -5.5f * scale, 5.5f * scale);

    float tailTarget = 0.0f;
    if (expr == HumanoidExpr::Sleep) {
        tailTarget = std::sin(timeSec * 1.1f) * 0.03f;
    } else if (expr == HumanoidExpr::HappyPet || expr == HumanoidExpr::Excited) {
        tailTarget = std::sin(timeSec * 9.5f) * 0.28f;
    } else if (expr == HumanoidExpr::Shock) {
        tailTarget = std::sin(timeSec * 26.0f) * 0.10f;
    } else if (chase.state == ChaseState::Walk || chase.state == ChaseState::AccelerateRun || chase.gaitWeight > 0.15f) {
        const float velLag = clampf(-chase.velocity.x * 0.00022f / safeSpeed, -0.14f, 0.14f);
        tailTarget = std::sin(chase.stridePhase) * 0.18f + velLag;
    } else {
        const float amp = (quietSeconds > 6.0f) ? 0.06f : 0.14f;
        tailTarget = std::sin(timeSec * 2.8f) * amp;
    }
    const float tailWagRad = clampf(tailSwingDyn_.step(tailTarget, dt), -0.36f, 0.36f);
    const float tailTipFlexDip = clampf(-tailSwingDyn_.velocity() * 1.8f * scale, -5.5f * scale, 5.5f * scale);
    const float tailScaleMul = clampf(1.0f + 0.025f * std::sin(timeSec * 2.8f), 0.96f, 1.04f);

    float wingTarget = 0.0f;
    if (expr == HumanoidExpr::Sleep) {
        wingTarget = -0.12f;
    } else if (chase.state == ChaseState::PounceAir) {
        wingTarget = std::sin(timeSec * 14.0f) * 0.30f;
    } else if (chase.state == ChaseState::Walk || chase.state == ChaseState::AccelerateRun || chase.gaitWeight > 0.15f) {
        wingTarget = std::sin(chase.stridePhase) * 0.20f;
    } else if (expr == HumanoidExpr::HappyPet || expr == HumanoidExpr::Excited) {
        wingTarget = std::sin(timeSec * 11.0f) * 0.22f;
    } else {
        wingTarget = std::sin(timeSec * 2.4f) * 0.07f;
    }
    const float wingFlapRad = clampf(wingFlapDyn_.step(wingTarget, dt), -0.34f, 0.34f);
    const float wingScaleX = clampf(1.0f - 0.10f * std::abs(std::sin(wingFlapRad)), 0.88f, 1.02f);

    // Step 4-node deformable spring chains for back hair, tail, and wings.
    const float chainKick = pendingChainKick_;
    pendingChainKick_ = 0.0f;
    const float bounceDrive = (chase.strideBounce - 0.5f) * chase.gaitWeight * 0.25f;
    const float hairDrive = clampf(
        (-chase.velocity.x * 0.00048f - chase.acceleration.x * 0.000035f) / safeSpeed -
        headYawVel * 0.032f + hairSwingRad * 1.15f + chainKick * 0.18f,
        -2.2f, 2.2f);
    const float tailDrive = clampf(
        tailWagRad * 1.65f + (-chase.velocity.x * 0.00055f) / safeSpeed +
        bounceDrive + (chase.justLanded ? 0.35f : 0.0f) + (chase.justSkidded ? -0.45f : 0.0f) +
        chainKick * 0.24f,
        -2.2f, 2.2f);
    const float wingDrive = clampf(
        wingFlapRad * 1.55f + (chase.justLaunchedAir ? 0.40f : 0.0f) +
        (chase.justLanded ? -0.32f : 0.0f) + chainKick * 0.16f,
        -2.2f, 2.2f);
    hairChain_.step(hairDrive, timeSec * 2.8f, dt, 78.0f, 7.2f);
    tailChain_.step(tailDrive, timeSec * 3.2f + 1.1f, dt, 96.0f, 7.6f);
    wingChain_.step(wingDrive, timeSec * 2.5f + 2.2f, dt, 112.0f, 8.4f);

    // Live facial expression layering: smooth cursor gaze, organic blinks, lid modes, blush pulse.
    FacialLidMode lidMode = FacialLidMode::Normal;
    if (expr == HumanoidExpr::HappyPet || expr == HumanoidExpr::Excited) {
        lidMode = FacialLidMode::HappyArc;
    } else if (expr == HumanoidExpr::Drowsy) {
        lidMode = FacialLidMode::Drowsy;
    } else if (expr == HumanoidExpr::Sleep) {
        lidMode = FacialLidMode::ClosedSleep;
    } else if (expr == HumanoidExpr::Shock || expr == HumanoidExpr::Petrified) {
        lidMode = FacialLidMode::WideShock;
    }

    float targetLookX = clampf(lx * 0.92f, -1.0f, 1.0f);
    float targetLookY = clampf(ly * 0.85f, -1.0f, 1.0f);
    if (expr == HumanoidExpr::Sleep) {
        targetLookX = 0.0f;
        targetLookY = 0.0f;
    } else if (expr == HumanoidExpr::Drowsy) {
        targetLookX *= 0.45f;
        targetLookY = clampf(targetLookY * 0.40f + 0.15f, -1.0f, 1.0f);
    }
    const float gazeLerp = expSmoothing(14.0f, dt);
    eyeLookX_ = lerpf(eyeLookX_, targetLookX, gazeLerp);
    eyeLookY_ = lerpf(eyeLookY_, targetLookY, gazeLerp);

    constexpr float kBlinkDuration = 0.14f;
    float blinkClose = 0.0f;
    if (lidMode == FacialLidMode::ClosedSleep || lidMode == FacialLidMode::HappyArc) {
        blinkClose = 1.0f;
        blinkPhase_ = -1.0f;
        blinkDoublePending_ = false;
    } else if (lidMode == FacialLidMode::WideShock) {
        blinkClose = 0.0f;
        blinkPhase_ = -1.0f;
        blinkDoublePending_ = false;
    } else {
        if (blinkPhase_ >= 0.0f) {
            blinkPhase_ += dt;
            if (blinkPhase_ >= kBlinkDuration) {
                blinkPhase_ = -1.0f;
                if (blinkDoublePending_) {
                    blinkDoublePending_ = false;
                    blinkDoubleGap_ = facialRng_.range(0.09f, 0.15f);
                } else {
                    blinkTimer_ = facialRng_.range(2.6f, 5.2f);
                }
            } else {
                const float u = clampf(blinkPhase_ / kBlinkDuration, 0.0f, 1.0f);
                blinkClose = smoothstep(0.0f, 0.38f, u) * (1.0f - smoothstep(0.52f, 1.0f, u));
            }
        } else if (blinkDoubleGap_ > 0.0f) {
            blinkDoubleGap_ -= dt;
            if (blinkDoubleGap_ <= 0.0f) {
                blinkPhase_ = 0.0f;
            }
        } else {
            blinkTimer_ -= dt;
            if (blinkTimer_ <= 0.0f) {
                blinkPhase_ = 0.0f;
                blinkDoublePending_ = (facialRng_.nextFloat() < 0.22f);
            }
        }
        if (lidMode == FacialLidMode::Drowsy) {
            blinkClose = std::max(0.48f, blinkClose);
        }
    }

    float targetBlush = 0.0f;
    if (expr == HumanoidExpr::HappyPet) {
        targetBlush = 0.78f + 0.14f * std::sin(timeSec * 5.2f);
    } else if (expr == HumanoidExpr::Excited) {
        targetBlush = 0.52f + 0.12f * std::sin(timeSec * 6.0f);
    } else if (expr == HumanoidExpr::Smug) {
        targetBlush = 0.36f + 0.08f * std::sin(timeSec * 3.4f);
    }
    blushAlpha_ = clampf(lerpf(blushAlpha_, targetBlush, expSmoothing(6.5f, dt)), 0.0f, 1.0f);

    float targetDesat = (hasPetrifiedDesat && expr == HumanoidExpr::Petrified) ? 0.90f : 0.0f;
    float desat = clampf(desatDyn_.step(targetDesat, dt), 0.0f, 1.0f);

    HumanoidAnimOutput out{};
    out.curPose = curPose_;
    out.prevPose = prevPose_;
    out.runFrameA = frameA;
    out.runFrameB = frameB;
    out.runFrameBlend = 0.0f;
    out.poseCrossfade = 1.0f;
    out.scaleX = sx;
    out.scaleY = sy;
    out.skewX = skewX;
    out.tiltRad = tiltRad;
    out.flipScaleX = flipScaleX;
    out.flipHopDip = flipHop;
    out.hopLift = hopLift;
    out.breathOffset = breathOff;
    out.desaturate = desat;
    out.turnYawRad = turnYawRad;
    out.sideBlend = sideBlend;
    out.useSideView = usingSideView_;
    out.sideSign = sideSign;
    out.headYawRad = headYawRad;
    out.bodyYawRad = bodyYawRad;
    out.headPitchRad = headPitchRad;
    out.bodyPitchRad = bodyPitchRad;
    out.depthScale = depthScale;
    out.hairSwingRad = hairSwingRad;
    out.hairLoftScaleY = hairLoftScaleY;
    out.hairTipWaveDip = hairTipWaveDip;
    out.hairBreezePhase = timeSec * 2.8f;
    out.tailWagRad = tailWagRad;
    out.tailTipFlexDip = tailTipFlexDip;
    out.tailScaleMul = tailScaleMul;
    out.wingFlapRad = wingFlapRad;
    out.wingScaleX = wingScaleX;
    out.facial = FacialAnimState{eyeLookX_, eyeLookY_, blinkClose, lidMode, blushAlpha_};
    out.hairChain = hairChain_;
    out.tailChain = tailChain_;
    out.wingChain = wingChain_;

    // 1D per-row spine breath, hair-lag bend, head-neck sway & pitch taper (HD only).
    if (!isPixel) {
        out.useRowWarp = true;
        const float headSwayAmp = std::sin(headYawRad) * 2.4f * scale;
        const float taperAmt = -bodyPitchRad * 0.18f;
        constexpr int kRows = static_cast<int>(out.rowWarps.size());
        for (int i = 0; i < kRows; ++i) {
            float v = (static_cast<float>(i) + 0.5f) / static_cast<float>(kRows);
            // Quadratic bend pinned 100% at feet (v >= 0.85 => 0 shift).
            float lagMask = (v < 0.85f) ? ((0.85f - v) / 0.85f) : 0.0f;
            float headMask = (v < 0.54f) ? ((0.54f - v) / 0.54f) : 0.0f;
            float footAnchor = 1.0f - smoothstep(0.84f, 0.98f, v);
            float dx = hairLag * lagMask * lagMask + headSwayAmp * headMask;
            // Ribcage breath expansion on v in [0.36, 0.74].
            float breathEnv = 0.0f;
            if (v > 0.36f && v < 0.74f) {
                float u = (v - 0.36f) / 0.38f;
                breathEnv = std::sin(u * kPi);
            }
            float rowSx = (1.0f + breathEnv * breathWave * 0.018f) *
                          (1.0f + (0.50f - v) * taperAmt * footAnchor);
            out.rowWarps[i] = SpriteRowWarp{dx, clampf(rowSx, 0.86f, 1.14f)};
        }
    }

    bool dynSettled = chase.settled &&
                      crossfadeT_ >= 1.0f &&
                      squashDyn_.isSettled(1.0f, 0.004f, 0.02f) &&
                      skewDyn_.isSettled(0.0f, 0.003f, 0.015f) &&
                      tiltDyn_.isSettled(targetTilt, 0.004f, 0.02f) &&
                      hairLagDyn_.isSettled(0.0f, 0.02f, 0.1f) &&
                      flipDyn_.isSettled(targetFlip, 0.01f, 0.04f) &&
                      turnYawDyn_.isSettled(targetTurnRad, 0.012f, 0.04f) &&
                      headYawDyn_.isSettled(targetHeadYaw, 0.012f, 0.04f) &&
                      headPitchDyn_.isSettled(targetHeadPitch, 0.012f, 0.04f) &&
                      bodyPitchDyn_.isSettled(targetBodyPitch, 0.012f, 0.04f) &&
                      desatDyn_.isSettled(targetDesat, 0.01f, 0.04f) &&
                      blinkPhase_ < 0.0f &&
                      blinkDoubleGap_ <= 0.0f &&
                      hopLift < 0.15f &&
                      expr != HumanoidExpr::Excited &&
                      expr != HumanoidExpr::HappyPet &&
                      expr != HumanoidExpr::Shock &&
                      expr != HumanoidExpr::Drowsy;
    out.settled = dynSettled;
    if (dynSettled) settledHoldSec_ += dt;
    else settledHoldSec_ = 0.0f;

    lastOut_ = out;
    return out;
}

} // namespace ac
