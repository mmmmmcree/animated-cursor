#pragma once

#include "core/chase_physics.h"
#include "humanoid_facial.h"
#include "humanoid_mesh2d.h"
#include "humanoid_sprite_pack.h"
#include "second_order_dynamics.h"

#include <array>

namespace ac {

struct HumanoidAnimOutput {
    HumanoidPose curPose = HumanoidPose::Idle;
    HumanoidPose prevPose = HumanoidPose::Idle;
    int runFrameA = 0;
    int runFrameB = 0;
    float runFrameBlend = 0.0f;
    float poseCrossfade = 1.0f; // 1 = fully curPose
    float scaleX = 1.0f;
    float scaleY = 1.0f;
    float skewX = 0.0f;
    float tiltRad = 0.0f;
    float flipScaleX = 1.0f;    // Compatibility flip scale (|sx| >= 0.84, never collapses flat!)
    float flipHopDip = 0.0f;    // Micro lift during mid-turn
    float hopLift = 0.0f;       // Smooth C-infinity vertical stride bounce
    float breathOffset = 0.0f;
    float desaturate = 0.0f;
    float turnYawRad = 0.0f;    // [-1.48, +1.48], -pi/2=Left, 0=Front, +pi/2=Right
    float sideBlend = 0.0f;     // 0=Front pose, 1=Side directional pose
    bool useSideView = false;   // Hysteretic opaque Front<->Side selection (zero ghosting!)
    float sideSign = 1.0f;      // +1 right, -1 left
    float headYawRad = 0.0f;
    float bodyYawRad = 0.0f;
    float headPitchRad = 0.0f;
    float bodyPitchRad = 0.0f;
    float depthScale = 1.0f;
    float hairSwingRad = 0.0f;
    float hairLoftScaleY = 1.0f;
    float hairTipWaveDip = 0.0f;
    float hairBreezePhase = 0.0f;
    float tailWagRad = 0.0f;
    float tailTipFlexDip = 0.0f;
    float tailScaleMul = 1.0f;
    float wingFlapRad = 0.0f;
    float wingScaleX = 1.0f;
    FacialAnimState facial{};
    SpringChain2D hairChain{};
    SpringChain2D tailChain{};
    SpringChain2D wingChain{};
    bool settled = true;
    std::array<SpriteRowWarp, 32> rowWarps{};
    bool useRowWarp = false;
};

class HumanoidAnimator {
public:
    void reset();
    void impulseSquash(float dv) {
        squashDyn_.impulse(dv);
        pendingChainKick_ = clampf(pendingChainKick_ + clampf(dv * 0.16f, -0.8f, 0.8f), -1.2f, 1.2f);
    }
    void notifyPoseEvent() { dwellTimer_ = 1.0f; }

    HumanoidAnimOutput step(const ChaseOutput& chase, HumanoidExpr expr,
                            const HumanoidStylePack& pack, bool isPixel,
                            bool hasPetrifiedDesat, float scale, float timeSec,
                            float quietSeconds, float dt,
                            Vec2 lookRelNorm = {}, float chaseSpeed = 1.0f);

    bool isSettled() const { return lastOut_.settled && settledHoldSec_ >= 0.50f; }
    const HumanoidAnimOutput& lastOutput() const { return lastOut_; }

private:
    HumanoidPose resolveDesiredPose(const ChaseOutput& chase, HumanoidExpr expr,
                                    const HumanoidStylePack& pack) const;

    SecondOrderDynamics1D squashDyn_{4.2f, 0.48f, 1.6f, 1.0f};
    SecondOrderDynamics1D skewDyn_{3.2f, 0.68f, 0.5f, 0.0f};
    SecondOrderDynamics1D tiltDyn_{2.8f, 0.58f, 0.8f, 0.0f};
    SecondOrderDynamics1D hairLagDyn_{2.6f, 0.52f, 0.4f, 0.0f};
    SecondOrderDynamics1D flipDyn_{4.6f, 0.72f, 0.2f, 1.0f};
    SecondOrderDynamics1D desatDyn_{3.5f, 0.90f, 0.0f, 0.0f};
    SecondOrderDynamics1D turnYawDyn_{3.6f, 0.78f, 0.25f, 0.0f};
    SecondOrderDynamics1D headYawDyn_{4.4f, 0.72f, 0.35f, 0.0f};
    SecondOrderDynamics1D headPitchDyn_{4.0f, 0.76f, 0.25f, 0.0f};
    SecondOrderDynamics1D bodyPitchDyn_{3.2f, 0.78f, 0.20f, 0.0f};
    SecondOrderDynamics1D hairSwingDyn_{2.4f, 0.42f, 0.35f, 0.0f};
    SecondOrderDynamics1D hairLoftDyn_{3.2f, 0.38f, 0.50f, 1.0f};
    SecondOrderDynamics1D tailSwingDyn_{2.8f, 0.36f, 0.60f, 0.0f};
    SecondOrderDynamics1D wingFlapDyn_{3.4f, 0.40f, 0.50f, 0.0f};
    float prevHeadYawRad_ = 0.0f;
    SpringChain2D hairChain_{};
    SpringChain2D tailChain_{};
    SpringChain2D wingChain_{};
    float pendingChainKick_ = 0.0f;
    float eyeLookX_ = 0.0f;
    float eyeLookY_ = 0.0f;
    float blinkTimer_ = 3.0f;
    float blinkPhase_ = -1.0f;
    bool blinkDoublePending_ = false;
    float blinkDoubleGap_ = 0.0f;
    float blushAlpha_ = 0.0f;
    Rng facialRng_{0xA71B4C2Du};

    HumanoidPose curPose_ = HumanoidPose::Idle;
    HumanoidPose prevPose_ = HumanoidPose::Idle;
    bool usingSideView_ = false;
    float crossfadeT_ = 1.0f;
    float dwellTimer_ = 1.0f;
    float settledHoldSec_ = 0.0f;
    HumanoidAnimOutput lastOut_{};
};

} // namespace ac
