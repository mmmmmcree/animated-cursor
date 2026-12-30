#pragma once

#include "math_utils.h"
#include "types.h"
#include <algorithm>
#include <cstdint>

namespace ac {

enum class ChaseState : uint8_t {
    Idle = 0,
    Walk,
    AccelerateRun,
    SkidTurn,
    PouncePrep,
    PounceAir,
    PounceLand
};

struct ChaseProfile {
    Vec2 defaultRestOffset{58.0f, 64.0f}; // Bottom-right home anchor when user offset == (0,0)
    float chaseTrailDist = 44.0f;
    float wakeDist = 11.0f;
    float stopDist = 6.5f;
    float walkSpeed = 285.0f;
    float runSpeed = 920.0f;
    float accelRate = 2400.0f;
    float decelRate = 2800.0f;
    float runTriggerDist = 85.0f;
    float pounceMinDist = 105.0f;
    float pounceTriggerDist = 270.0f;
    float pounceMinRunSec = 0.28f;
    float pounceMinSpeedFrac = 0.72f;
    float pounceMinRunDist = 200.0f;
    float pouncePrepDur = 0.075f;
    float pounceAirMinDur = 0.18f;
    float pounceAirMaxDur = 0.30f;
    float pounceMaxDist = 330.0f;
    float pounceMaxSpeed = 1420.0f;
    float pounceArcHeight = 38.0f;
    float pounceLandDur = 0.11f;
    float pounceCooldown = 1.45f;
    float skidDur = 0.14f;
    float restSettleSec = 0.18f;
    float restYaw3D = -45.0f * (kPi / 180.0f);
    float marginX = 58.0f;
    float marginTop = 86.0f;
    float marginBottom = 24.0f;

    // Cursor-focus avoidance ellipse around the visual body center (relative to ground pivot).
    float bodyCenterOffsetY = -22.0f;
    float focusAvoidRadiusX = 48.0f;
    float focusAvoidRadiusY = 42.0f;

    // Architecture C geodesic pursuit & hysteresis parameters.
    float omegaVel = 14.0f;
    float aBrake = 2950.0f;
    float omegaSettle = 12.0f;
    float kFeedForward = 0.90f;
    float farBoostStart = 980.0f;
    float farBoostEnd = 1750.0f;
    float farBoostMax = 0.65f;
    float avoidBandSafe = 1.03f;
    float avoidBandInf = 1.88f;
    float kRepulse = 14.5f;
    float gammaCurl = 1.06f;
    float omegaYaw = 12.0f;
    float facingFlipDeadband = 55.0f;
    float dpiSmoothTau = 0.16f;
    float restFlipHyst = 28.0f;

    // Velocity-clamped stride integration (prevents high-speed strobing).
    float strideLength = 190.0f;
    float minStrideHz = 1.8f;
    float maxStrideHz = 4.6f;

    static ChaseProfile cat() {
        ChaseProfile p;
        p.defaultRestOffset = {62.0f, 68.0f};
        p.chaseTrailDist = 44.0f;
        p.wakeDist = 11.0f;
        p.stopDist = 7.5f;
        p.walkSpeed = 355.0f;
        p.runSpeed = 1140.0f;
        p.accelRate = 2800.0f;
        p.decelRate = 3200.0f;
        p.runTriggerDist = 70.0f;
        p.pounceMinDist = 105.0f;
        p.pounceTriggerDist = 270.0f;
        p.pounceMinRunSec = 0.28f;
        p.pounceMinSpeedFrac = 0.72f;
        p.pounceMinRunDist = 200.0f;
        p.pouncePrepDur = 0.055f;
        p.pounceAirMinDur = 0.18f;
        p.pounceAirMaxDur = 0.30f;
        p.pounceMaxDist = 330.0f;
        p.pounceMaxSpeed = 1600.0f;
        p.pounceArcHeight = 38.0f;
        p.pounceLandDur = 0.065f;
        p.pounceCooldown = 1.45f;
        p.restSettleSec = 0.18f;
        p.bodyCenterOffsetY = -22.0f;
        p.focusAvoidRadiusX = 56.0f;
        p.focusAvoidRadiusY = 48.0f;
        p.farBoostStart = 960.0f;
        p.farBoostEnd = 1500.0f;
        p.farBoostMax = 0.95f;
        p.omegaVel = 14.8f;
        p.aBrake = 3350.0f;
        p.omegaSettle = 13.5f;
        p.kFeedForward = 0.92f;
        p.dpiSmoothTau = 0.12f;
        p.avoidBandSafe = 1.03f;
        p.avoidBandInf = 1.85f;
        p.kRepulse = 14.0f;
        p.gammaCurl = 1.05f;
        p.omegaYaw = 13.5f;
        p.facingFlipDeadband = 44.0f;
        p.restFlipHyst = 28.0f;
        p.strideLength = 155.0f;
        p.minStrideHz = 2.0f;
        p.maxStrideHz = 5.4f;
        return p;
    }

    static ChaseProfile dog() {
        ChaseProfile p = cat();
        p.defaultRestOffset = {64.0f, 70.0f};
        p.walkSpeed = 365.0f;
        p.runSpeed = 1160.0f;
        p.pounceArcHeight = 40.0f;
        p.strideLength = 152.0f;
        return p;
    }

    static ChaseProfile toothless() {
        ChaseProfile p;
        p.defaultRestOffset = {70.0f, 72.0f};
        p.chaseTrailDist = 50.0f;
        p.wakeDist = 11.0f;
        p.stopDist = 7.5f;
        p.walkSpeed = 370.0f;
        p.runSpeed = 1180.0f;
        p.accelRate = 2900.0f;
        p.decelRate = 3150.0f;
        p.runTriggerDist = 72.0f;
        p.pounceMinDist = 120.0f;
        p.pounceTriggerDist = 290.0f;
        p.pounceMinRunSec = 0.26f;
        p.pounceMinSpeedFrac = 0.72f;
        p.pounceMinRunDist = 210.0f;
        p.pouncePrepDur = 0.060f;
        p.pounceAirMinDur = 0.21f;
        p.pounceAirMaxDur = 0.34f;
        p.pounceMaxDist = 360.0f;
        p.pounceMaxSpeed = 1680.0f;
        p.pounceArcHeight = 54.0f;
        p.pounceLandDur = 0.070f;
        p.pounceCooldown = 1.30f;
        p.restSettleSec = 0.18f;
        p.marginX = 64.0f;
        p.marginTop = 94.0f;
        p.marginBottom = 26.0f;
        p.bodyCenterOffsetY = -24.0f;
        p.focusAvoidRadiusX = 62.0f;
        p.focusAvoidRadiusY = 50.0f;
        p.omegaVel = 14.5f;
        p.aBrake = 3250.0f;
        p.omegaSettle = 12.8f;
        p.kFeedForward = 0.90f;
        p.farBoostStart = 980.0f;
        p.farBoostEnd = 1560.0f;
        p.farBoostMax = 0.85f;
        p.avoidBandSafe = 1.03f;
        p.avoidBandInf = 1.85f;
        p.kRepulse = 14.0f;
        p.gammaCurl = 1.05f;
        p.omegaYaw = 12.8f;
        p.facingFlipDeadband = 45.0f;
        p.restFlipHyst = 30.0f;
        p.strideLength = 165.0f;
        p.minStrideHz = 2.0f;
        p.maxStrideHz = 5.2f;
        return p;
    }

    static ChaseProfile anya() {
        ChaseProfile p;
        p.defaultRestOffset = {66.0f, 86.0f};
        p.chaseTrailDist = 46.0f;
        p.wakeDist = 11.0f;
        p.stopDist = 6.5f;
        p.walkSpeed = 340.0f;
        p.runSpeed = 1080.0f;
        p.accelRate = 2700.0f;
        p.decelRate = 3100.0f;
        p.runTriggerDist = 74.0f;
        p.pounceMinDist = 100.0f;
        p.pounceTriggerDist = 300.0f;
        p.pounceMinRunSec = 0.22f;
        p.pounceMinSpeedFrac = 0.72f;
        p.pounceMinRunDist = 165.0f;
        p.pouncePrepDur = 0.055f;
        p.pounceAirMinDur = 0.19f;
        p.pounceAirMaxDur = 0.30f;
        p.pounceMaxDist = 360.0f;
        p.pounceMaxSpeed = 1620.0f;
        p.pounceArcHeight = 34.0f;
        p.pounceLandDur = 0.065f;
        p.pounceCooldown = 1.25f;
        p.restSettleSec = 0.18f;
        p.marginX = 58.0f;
        p.marginTop = 108.0f;
        p.marginBottom = 24.0f;
        p.bodyCenterOffsetY = -46.0f;
        p.focusAvoidRadiusX = 54.0f;
        p.focusAvoidRadiusY = 64.0f;
        p.omegaVel = 14.4f;
        p.aBrake = 3050.0f;
        p.omegaSettle = 12.6f;
        p.kFeedForward = 0.90f;
        p.farBoostStart = 960.0f;
        p.farBoostEnd = 1520.0f;
        p.farBoostMax = 0.85f;
        p.avoidBandSafe = 1.03f;
        p.avoidBandInf = 1.90f;
        p.kRepulse = 15.0f;
        p.gammaCurl = 1.08f;
        p.omegaYaw = 14.5f;
        p.facingFlipDeadband = 46.0f;
        p.restFlipHyst = 28.0f;
        p.strideLength = 190.0f;
        p.minStrideHz = 1.8f;
        p.maxStrideHz = 4.2f;
        return p;
    }

    static ChaseProfile chibiAgent() {
        ChaseProfile p = anya();
        p.walkSpeed = 350.0f;
        p.runSpeed = 1110.0f;
        p.accelRate = 2800.0f;
        p.decelRate = 3150.0f;
        p.pounceMaxSpeed = 1660.0f;
        p.omegaVel = 14.6f;
        p.aBrake = 3150.0f;
        p.omegaSettle = 12.8f;
        p.kFeedForward = 0.90f;
        p.farBoostMax = 0.88f;
        p.omegaYaw = 15.0f;
        p.facingFlipDeadband = 48.0f;
        p.strideLength = 190.0f;
        p.minStrideHz = 1.8f;
        p.maxStrideHz = 4.2f;
        return p;
    }

    static ChaseProfile slime() {
        ChaseProfile p;
        p.defaultRestOffset = {60.0f, 70.0f};
        p.chaseTrailDist = 42.0f;
        p.wakeDist = 11.0f;
        p.stopDist = 7.5f;
        p.walkSpeed = 305.0f;
        p.runSpeed = 960.0f;
        p.accelRate = 2250.0f;
        p.decelRate = 2600.0f;
        p.runTriggerDist = 66.0f;
        p.pounceMinDist = 90.0f;
        p.pounceTriggerDist = 225.0f;
        p.pounceMinRunSec = 0.26f;
        p.pounceMinSpeedFrac = 0.66f;
        p.pounceMinRunDist = 165.0f;
        p.pouncePrepDur = 0.065f;
        p.pounceAirMinDur = 0.21f;
        p.pounceAirMaxDur = 0.34f;
        p.pounceMaxDist = 285.0f;
        p.pounceMaxSpeed = 1420.0f;
        p.pounceArcHeight = 56.0f;
        p.pounceLandDur = 0.075f;
        p.pounceCooldown = 1.05f;
        p.restSettleSec = 0.18f;
        p.marginX = 48.0f;
        p.marginTop = 82.0f;
        p.marginBottom = 22.0f;
        p.bodyCenterOffsetY = -28.0f;
        p.focusAvoidRadiusX = 52.0f;
        p.focusAvoidRadiusY = 46.0f;
        p.omegaVel = 13.6f;
        p.aBrake = 2900.0f;
        p.omegaSettle = 11.6f;
        p.kFeedForward = 0.88f;
        p.farBoostStart = 960.0f;
        p.farBoostEnd = 1480.0f;
        p.farBoostMax = 0.75f;
        p.avoidBandSafe = 1.03f;
        p.avoidBandInf = 1.80f;
        p.kRepulse = 13.0f;
        p.gammaCurl = 1.02f;
        p.omegaYaw = 12.2f;
        p.facingFlipDeadband = 42.0f;
        p.restFlipHyst = 26.0f;
        p.strideLength = 175.0f;
        p.minStrideHz = 1.8f;
        p.maxStrideHz = 4.4f;
        return p;
    }
};

inline Vec2 computeDragPropPos(Vec2 cursorPos, const RectI& monitorRect,
                               float scale, float dpiScale, float propHalfSize = 26.0f,
                               int* flipXState = nullptr, int* flipYState = nullptr) {
    float s = std::max(0.25f, scale * dpiScale);
    float magX = 36.0f * s;
    float magY = 36.0f * s;
    float pad = propHalfSize * s;
    float hyst = 18.0f * s;

    int fx = flipXState ? *flipXState : 1;
    int fy = flipYState ? *flipYState : 1;
    if (fx >= 0) {
        if (cursorPos.x + magX > monitorRect.right - pad) fx = -1;
    } else {
        if (cursorPos.x + magX < monitorRect.right - pad - hyst) fx = 1;
    }
    if (fy >= 0) {
        if (cursorPos.y + magY > monitorRect.bottom - pad) fy = -1;
    } else {
        if (cursorPos.y + magY < monitorRect.bottom - pad - hyst) fy = 1;
    }
    if (flipXState) *flipXState = fx;
    if (flipYState) *flipYState = fy;

    return {
        clampf(cursorPos.x + fx * magX, monitorRect.left + pad, monitorRect.right - pad),
        clampf(cursorPos.y + fy * magY, monitorRect.top + pad, monitorRect.bottom - pad)
    };
}

struct ChaseInput {
    Vec2 cursorPos{};
    Vec2 cursorDelta{};
    float cursorSpeed = 0.0f;
    double quietSeconds = 0.0;
    RectI monitorRect{0, 0, 1920, 1080};
    float scale = 1.0f;
    float dpiScale = 1.0f;
    float speedScale = 1.0f;
    Vec2 userOffset{};
    bool movementLocked = false;
    bool dragging = false;
    bool directFollow = false;
    bool allowPounce = true;
    bool hasOverrideTarget = false;
    Vec2 overrideTarget{};
};

struct ChaseOutput {
    ChaseState state = ChaseState::Idle;
    Vec2 position{};
    Vec2 velocity{};
    Vec2 acceleration{};
    float speed = 0.0f;
    float speedNorm = 0.0f;
    float airHeight = 0.0f; // Logical px (multiply by dpiScale for physical screen px)
    float stateTime = 0.0f;
    float stateProgress = 0.0f;
    float stridePhase = 0.0f;
    float strideBounce = 0.0f; // C-infinity 0.5*(1 - cos(stridePhase)) * gaitWeight
    float gaitWeight = 0.0f;   // Smooth [0..1] blend (0=idle, ~0.45=walk, 1=sprint)
    float facingYaw3D = -45.0f * (kPi / 180.0f);
    float yawVel3D = 0.0f;
    float facingX = -1.0f;
    float facingDirSmooth = 1.0f; // Deadband-hysteretic smooth horizontal facing [-1, +1]
    float bodyLean = 0.0f;
    float squashY = 1.0f;
    float shadowScale = 1.0f;
    float shadowAlpha = 1.0f;
    float homeBlend = 1.0f;
    Vec2 subpixelOffset{};
    bool atHome = true;
    bool settled = true;
    bool justStartedPounce = false;
    bool justLaunchedAir = false;
    bool justLanded = false;
    bool justSkidded = false;
    Vec2 desiredTarget{};
    Vec2 moveDir{-1.0f, 0.0f};
};

// Architecture C: Analytic tangent-arc geodesic around the cursor focus disk,
// exact circle-box feasible anchor projection, relative-frame low-lag pursuit,
// and zero-curl radial CBF shield.
class ChaseController {
public:
    explicit ChaseController(ChaseProfile profile = {});

    void setProfile(const ChaseProfile& profile);
    const ChaseProfile& profile() const { return profile_; }

    void reset(Vec2 cursorPos, const RectI& monitorRect, float scale, float dpiScale, Vec2 userOffset);
    void onMonitorSwitched(const RectI& newMonitorRect, float dpiScale);
    void onScaleChanged(float oldScale, float newScale, float dpiScale);
    ChaseOutput step(const ChaseInput& in, float dt);
    const ChaseOutput& lastOutput() const { return out_; }

private:
    struct FrameMetrics {
        float dt = 0.0f;
        float k = 1.0f;
        float k2 = 1.0f;
        float safeDpi = 1.0f;
        float sCur = 1.0f;
        float sEff = 1.0f;
        float sResp = 1.0f;
        float rx = 50.0f;
        float ry = 50.0f;
        float focusScale = 1.0f;
        float restSettleSec = 0.18f;
        float omegaSettleEff = 12.0f;
        float omegaYawEff = 12.0f;
        float minStrideHzEff = 1.8f;
        float maxStrideHzEff = 4.6f;
        bool customOffset = false;
        bool cursorMoving = false;
        bool isTeleportDelta = false;
        Vec2 boxMinQ{};
        Vec2 boxMaxQ{};
    };

    struct GeodesicPlan {
        Vec2 dirPx{};
        float distPx = 0.0f;
        float effectiveR = 1.0f;
        bool obstructed = false;
    };

    struct OutputEvents {
        float squashY = 1.0f;
        float shadowScale = 1.0f;
        float shadowAlpha = 1.0f;
        float stateProgress = 0.0f;
        bool atHome = false;
        bool justStartedPounce = false;
        bool justLaunchedAir = false;
        bool justLanded = false;
        bool justSkidded = false;
    };

    bool isInsideMonitor(Vec2 p, const RectI& rect, float s) const;
    Vec2 clampToMonitor(Vec2 p, const RectI& rect, float s) const;
    Vec2 clampPosForMotion(Vec2 p, const RectI& rect, float s) const;
    Vec2 toQ(Vec2 footPos, Vec2 cursorPos, const FrameMetrics& fm) const;
    Vec2 fromQ(Vec2 q, Vec2 cursorPos, const FrameMetrics& fm) const;
    void computeMonitorBoxQ(const RectI& rect, Vec2 cursorPos, const FrameMetrics& fm,
                            Vec2& outMinQ, Vec2& outMaxQ) const;
    Vec2 projectOutsideDiskInBox(Vec2 qDes, float radius, Vec2 boxMin, Vec2 boxMax,
                                 float prevTheta, bool hasPrev, float& outTheta) const;
    GeodesicPlan planGeodesicAroundDisk(Vec2 q, Vec2 qGoal, float radius,
                                        Vec2 boxMin, Vec2 boxMax,
                                        float& detourSide, bool& detourLatched,
                                        const FrameMetrics& fm) const;
    Vec2 computeRestTarget(const ChaseInput& in, const FrameMetrics& fm, bool updateHysteresis);
    Vec2 computeGoalAnchor(const ChaseInput& in, const FrameMetrics& fm, Vec2 restTarget);
    void updateGaitAndOrientation(const ChaseInput& in, const FrameMetrics& fm,
                                  Vec2 goalTarget, float runMax, float walkMax, float pounceMaxSp,
                                  bool atHome, bool allowTargetAim);
    ChaseOutput finalizeOutput(const ChaseInput& in, const FrameMetrics& fm,
                               Vec2 goalTarget, float runMax, const OutputEvents& ev);
    void steerYawExact(float desiredYaw, float omega, float dt);
    ChaseOutput stepDirectFollow(const ChaseInput& in, const FrameMetrics& fm);

    ChaseProfile profile_{};
    ChaseState state_ = ChaseState::Idle;
    Vec2 pos_{};
    Vec2 vel_{};
    Vec2 accel_{};

    // Fast exponential cursor velocity estimator & motion anchor.
    Vec2 prevCursorPos_{};
    bool hasPrevCursorPos_ = false;
    Vec2 cursorVel_{};
    Vec2 stillAnchor_{};
    Vec2 lastMoveDir_{-0.7071f, -0.7071f};
    float cursorStillTimer_ = 0.0f;
    float homeBlend_ = 1.0f;
    float dpiScaleSmooth_ = 1.0f;

    // Border-hysteretic rest anchor & anchor angle continuity.
    int restFlipX_ = 1;
    int restFlipY_ = 1;
    Vec2 restOffsetSmooth_{};
    bool restOffsetInit_ = false;
    float lastAnchorTheta_ = 0.7854f;
    bool hasLastAnchorTheta_ = false;

    // Geodesic detour state (Chase & Direct).
    float detourSide_ = 1.0f;
    bool detourLatched_ = false;

    float directTheta_ = 0.7854f;
    float directThetaVel_ = 0.0f;
    float directRho_ = 1.25f;
    float directRhoVel_ = 0.0f;
    float directAvoidSide_ = 1.0f;
    bool directOrbitLatched_ = false;
    float lastDirectGoalTheta_ = 0.7854f;
    bool directTrailActive_ = false;
    bool wasDirectFollow_ = false;

    // State machine & gait state.
    float stateTime_ = 0.0f;
    float runTimer_ = 0.0f;
    float runDistAccum_ = 0.0f;
    float tripPeakDist_ = 0.0f;
    bool pounceUsedInChase_ = false;
    float pounceCooldownTimer_ = 0.0f;
    float stridePhase_ = 0.0f;
    float gaitWeight_ = 0.0f;
    float gaitVel_ = 0.0f;

    // 3D yaw & sprite facing hysteresis.
    float facingYaw3D_ = -45.0f * (kPi / 180.0f);
    float yawVel3D_ = 0.0f;
    float facingX_ = -0.35f;
    int facingDirTarget_ = 1;
    float facingDirSmooth_ = 1.0f;
    float facingDirVel_ = 0.0f;
    float facingFlipCooldown_ = 0.0f;

    float bodyLean_ = 0.0f;
    float airHeight_ = 0.0f;

    // C1-matched Cubic Hermite pounce state.
    Vec2 pounceStart_{};
    Vec2 pounceStartVel_{};
    Vec2 pounceEnd_{};
    Vec2 pounceBaseEnd_{};
    Vec2 pounceEndVel_{};
    Vec2 pounceArcOffset_{};
    float pounceActualDist_ = 0.0f;
    float pounceAirDur_ = 0.28f;
    bool initialized_ = false;

    RectI currentMonitorRect_{0, 0, 1920, 1080};
    RectI prevMonitorRect_{0, 0, 1920, 1080};
    bool crossingMonitor_ = false;

    ChaseOutput out_{};
};

} // namespace ac
