#pragma once

#include "core/canvas2d.h"
#include "core/chase_physics.h"
#include "core/gesture_tracker.h"
#include "core/math_utils.h"
#include "core/particle_system.h"
#include "core/sdf_rig.h"
#include "core/theme.h"
#include "core/wheel_motion.h"
#include <array>
#include <vector>

namespace ac {

class ToothlessTheme : public ITheme {
public:
    enum class DragonState {
        Idle,
        Walk,
        FlySprint,
        Sit,
        Loading,
        Sleep,
        PouncePlasma,
        Dance,
        DragOrb,
        BarrelRoll,
        WheelSpin,
        SpinFall,
        PouncePrep,
        PounceAir,
        PounceLand,
        SkidTurn
    };

    ThemeMetadata metadata() const override;
    bool initialize(const ThemeRuntimeOptions& opts) override;

    void setVariant(int index) override;
    void setScale(float scale) override;
    void setChaseSpeed(float speed) override { chaseSpeed_ = clampf(speed, 0.40f, 2.50f); }
    void setFollowMode(FollowMode mode) override { followMode_ = mode; }
    void setOffset(Vec2 offset) override { offset_ = offset; }
    void onMonitorChanged(const RectI& area, float dpiScale, Vec2 cursorPos) override;

    void update(const InputSnapshot& input, double dt) override;
    double recommendedHz(int maxFps) const override;

    LayerRequest characterLayerRequest() const override;
    void renderCharacter(Canvas2D& canvas, float dpiScale) override;

    LayerRequest propLayerRequest() const override;
    void renderProp(Canvas2D& canvas, float dpiScale) override;

    // Contact-sheet helper
    void renderStateSample(Canvas2D& canvas, DragonState st, float timeSec,
                           float yawRad, Vec2 origin, float scale, bool lightFury, float dpiScale = 1.0f,
                           float locoProg = 0.5f, float airH = -1.0f, float shScale = -1.0f, float shAlpha = -1.0f,
                           int faceStyle = 0);
    void renderPlasmaOrbSample(Canvas2D& canvas, Vec2 center, float scale, float timeSec, float dpiScale = 1.0f);

private:
    struct DragonPose {
        Vec3 root{};
        float yaw = -45.0f * (kPi / 180.0f);
        float pitch = 0.0f;
        float roll = 0.0f;
        float squash = 1.0f;
        Vec3 pelvis{0, 22, -16};
        Vec3 chest{0, 25, 13};
        Vec3 head{0, 44, 24};
        float headYaw = 0.0f;
        float headPitch = 0.0f;
        float headRoll = 0.0f;
        float earPitch = 0.15f;
        float earSplay = 0.25f;
        float wingSpread = 0.08f; // 0=folded, 1=spread wide
        float wingFlap = 0.0f;    // radians
        Vec3 legFL{11, 0, 17};
        Vec3 legFR{-11, 0, 17};
        Vec3 legBL{11, 0, -17};
        Vec3 legBR{-11, 0, -17};
        float tailLift = 0.25f;
        float tailSide = 0.0f;
        float tailCurlSide = 0.0f;
        float tailWave = 0.18f;
        float tailPhase = 0.0f;
        float eyeOpen = 1.0f;
        float eyeHappy = 0.0f;
        float eyeDizzy = 0.0f;
        float pupilSlit = 0.0f; // 0=huge round cute, 1=vertical dragon slit
        float mouthOpen = 0.0f;
        float plasmaGlow = 0.0f;
        float spinAlpha = 0.0f;
        float spinPhase = 0.0f;
        float zzz = 0.0f;
        float notes = 0.0f;
        float hearts = 0.0f;
        float stars = 0.0f;
        float impact = 0.0f;
        float fxPhase = 0.0f;
        float shadowScale = 1.0f;
        float shadowAlpha = 1.0f;
    };

    struct SolvedDragon {
        Vec3 root{};
        Vec3 pelvis{}, chest{}, mid{}, back{}, neckCtl{}, head{};
        Vec3 bx{1, 0, 0}, by{0, 1, 0}, bz{0, 0, 1};
        Vec3 hx{1, 0, 0}, hy{0, 1, 0}, hz{0, 0, 1};
        Vec3 earLTip{}, earRTip{};
        Vec3 legHip[4]{}, legKnee[4]{}, legPaw[4]{}, legFoot[4]{}, legDir[4]{};
        std::vector<Vec3> tail;
        float up = 0.0f;
        float kx = 1.0f, sq = 1.0f;
    };

    DragonPose evalPose(DragonState st, float t, float yawRad,
                        float locoProg = 0.5f, float airH = -1.0f, float shScale = -1.0f, float shAlpha = -1.0f) const;
    void solveDragon(const DragonPose& pose, SolvedDragon& out) const;
    void buildDragonSdf(const SolvedDragon& rig, const DragonPose& pose, float scale, bool hiRes);
    void drawWing(Canvas2D& canvas, const SolvedDragon& rig, const DragonPose& pose,
                  float side, bool lightFury, bool stickerOnly) const;
    void drawTailFins(Canvas2D& canvas, const SolvedDragon& rig, const DragonPose& pose,
                      bool lightFury, bool stickerOnly) const;
    void drawDorsalScutes(Canvas2D& canvas, const SolvedDragon& rig, bool lightFury) const;
    void drawDragonFace(Canvas2D& canvas, const SolvedDragon& rig, const DragonPose& pose,
                        float scale, bool lightFury, int faceStyle = 0) const;

    int variantIndex_ = 0; // 0=Night Fury (Toothless), 1=Light Fury
    float scale_ = 1.0f;
    float chaseSpeed_ = 1.0f;
    FollowMode followMode_ = FollowMode::Chase;
    Vec2 offset_{0.0f, 0.0f};
    float dpiScale_ = 1.0f;
    RectI monitorRect_{0, 0, 1920, 1080};
    bool initializedPos_ = false;

    ChaseController chase_{ChaseProfile::toothless()};
    ChaseOutput chaseOut_{};
    Spring1D wingSpreadSpring_{0.08f, 180.0f, 13.0f};
    Spring1D pupilSlitSpring_{0.0f, 240.0f, 18.0f};
    Spring1D earPerkSpring_{0.15f, 200.0f, 15.0f};

    Vec2 cursorPos_{};
    Vec2 charWorldPos_{};
    float yaw_ = -45.0f * (kPi / 180.0f);
    float yawVel_ = 0.0f;
    float animTime_ = 0.0f;
    float stridePhase_ = 0.0f;
    float wingFlapPhase_ = 0.0f;
    float speed_ = 0.0f;
    float blinkTimer_ = 2.8f;
    float spinPhase_ = 0.0f;

    DragonState state_ = DragonState::Idle;
    DragonState activeAction_ = DragonState::Idle;
    double actionStart_ = -10.0;
    double actionUntil_ = -10.0;
    double nextSleepSmoke_ = 0.0;
    WheelAxisAnimator flip_;
    WheelAxisAnimator twirl_;

    GestureTracker gesture_;
    double gestureCooldown_ = -10.0;
    ParticleSystem particles_;
    SdfRigEngine sdf_;

    // Independent 3D Plasma Orb prop
    bool orbActive_ = false;
    bool orbDragging_ = false;
    int orbFlipX_ = 1, orbFlipY_ = 1;
    Vec2 orbPos_{};
    Vec2 orbVel_{};
    float orbAlpha_ = 1.0f;
    double orbReleaseTime_ = -10.0;
};

} // namespace ac
