#pragma once

#include "core/canvas2d.h"
#include "core/chase_physics.h"
#include "core/gesture_tracker.h"
#include "core/math_utils.h"
#include "core/theme.h"
#include "core/wheel_motion.h"
#include "dog_breed.h"
#include "dog_pose.h"
#include "dog_renderer.h"
#include <array>

namespace ac {

struct DogSampleParams {
    DogState state = DogState::Idle;
    DogBreed breed = DogBreed::Samoyed;
    float timeSec = 0.2f;
    float yawRad = -0.35f;
    Vec2 origin{};
    float scale = 1.0f;
    float dpiScale = 1.0f;
    float locoProg = 0.5f;
    float airH = -1.0f;
    float shScale = -1.0f;
    float shAlpha = -1.0f;
};

class DogTheme : public ITheme {
public:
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
    bool buildGpuScene(gpu::GpuFrameScene& outScene, float dpiScale) override;

    LayerRequest propLayerRequest() const override;
    void renderProp(Canvas2D& canvas, float dpiScale) override;

    void renderStateSample(Canvas2D& canvas, const DogSampleParams& params);
    bool buildStateSampleGpuScene(gpu::GpuFrameScene& outScene, const DogSampleParams& params,
                                  int pxW, int pxH);
    void renderTennisBallSample(Canvas2D& canvas, Vec2 center, float scale, float dpiScale = 1.0f);

private:
    enum BlendChannel : size_t {
        kChRootX = 0, kChRootY, kChRootZ,
        kChYaw, kChPitch, kChRoll, kChSquash,
        kChPelvisX, kChPelvisY, kChPelvisZ,
        kChChestX, kChChestY, kChChestZ,
        kChHeadX, kChHeadY, kChHeadZ,
        kChHeadYaw, kChHeadPitch, kChHeadRoll,
        kChEarPitch, kChEarSplay, kChEarFlop,
        kChLegFLX, kChLegFLY, kChLegFLZ,
        kChLegFRX, kChLegFRY, kChLegFRZ,
        kChLegBLX, kChLegBLY, kChLegBLZ,
        kChLegBRX, kChLegBRY, kChLegBRZ,
        kChTailLift, kChTailSide, kChTailCurlUp, kChTailCurlSide, kChTailWave,
        kChEyeOpen, kChEyeHappy, kChMouthOpen, kChTongueOut,
        kChShadowScale, kChShadowAlpha,
        kDogBlendFields
    };

    struct DogEvalParams {
        const DogBreedSpec& spec;
        DogState state = DogState::Idle;
        float timeSec = 0.0f;
        float yawRad = 0.0f;
        float scale = 1.0f;
        float stridePhase = 0.0f;
        float earPitch = 0.14f;
        float earFlop = 0.0f;
        float spinPhase = 0.0f;
        float wakeTimer = 0.0f;
        bool blinking = false;
        float locoProg = 0.5f;
        float airH = -1.0f;
        float shScale = -1.0f;
        float shAlpha = -1.0f;
        double actionStart = 0.0;
        float flipAngle = 0.0f;
        float flipHopArc = 0.0f;
        float twirlAngle = 0.0f;
        float twirlHopArc = 0.0f;
        float twirlDir = 1.0f;
    };

    struct FootLock {
        float x = 0.0f, z = 0.0f, y = 0.0f;
        float bx = 0.0f, bz = 0.0f;
        float rx = 0.0f, rz = 0.0f, h = 0.0f;
        bool down = true;
        bool stepping = false;
        float stepU = 0.0f, stepDur = 0.14f;
        float stepStartX = 0.0f, stepStartZ = 0.0f;
        bool hasStepTarget = false;
        float stepTargetX = 0.0f, stepTargetZ = 0.0f;
        float stepH = 4.0f;
    };

    struct BlendState {
        bool active = false;
        float dur = 0.16f;
        float t = 0.0f;
        bool fresh = false;
    };

    static void packDogBlend(const DogPose& p, std::array<float, kDogBlendFields>& out);
    static void unpackDogBlend(const std::array<float, kDogBlendFields>& v, DogPose& p);
    static bool isWrappedAngleChannel(size_t idx);
    static bool isSlowDogChannel(size_t idx);
    static DogPose evalPose(const DogEvalParams& ep);
    static DogPose buildSamplePose(const DogSampleParams& params);

    DogEvalParams makeLiveEvalParams(const DogBreedSpec& spec) const;
    void handleGesturesAndActions(const InputSnapshot& input);
    void updateWheelDrives(const InputSnapshot& input, float dt);
    DogState computeTargetState(bool dragging, bool actionActive, bool loading, bool moved, bool wasAsleep) const;
    void updateEarSprings(float dt);
    void updateBallProp(const InputSnapshot& input, float dt);
    void rescaleFeetForDpi(float ratio);

    void startState(DogState next, float blendDur);
    void applyPoseBlend(DogPose& pose, float dt);
    void updateFootLocks(const DogBreedSpec& spec, DogPose& pose, float dt, bool forceAir);
    void updateInertia(DogPose& pose, float dt, Vec2 targetXZ);
    void rollBallMatrix(float dx, float dy);

    int variantIndex_ = 0; // 0=Samoyed, 1=Shiba, 2=Golden, 3=Corgi, 4=Husky
    float scale_ = 1.0f;
    float chaseSpeed_ = 1.0f;
    FollowMode followMode_ = FollowMode::Chase;
    Vec2 offset_{0.0f, 0.0f};
    float dpiScale_ = 1.0f;
    RectI monitorRect_{0, 0, 1920, 1080};
    bool initializedPos_ = false;

    ChaseController chase_{ChaseProfile::dog()};
    ChaseOutput chaseOut_{};
    Spring1D earPerkSpring_{0.14f, 210.0f, 15.0f};
    Spring1D earFlopSpring_{0.0f, 165.0f, 9.5f};

    Vec2 cursorPos_{};
    Vec2 charWorldPos_{};
    Vec2 rootXZ_{};
    Vec2 rootVelXZ_{};
    Vec2 petFocusScreen_{};
    bool petFocusActive_ = false;
    float yaw_ = -45.0f * (kPi / 180.0f);
    float yawVel_ = 0.0f;
    float animTime_ = 0.0f;
    float stridePhase_ = 0.0f;
    float speed_ = 0.0f;
    float idleQuietSec_ = 0.0f;
    float wakeTimer_ = 0.0f;
    float blinkTimer_ = 2.6f;
    float spinPhase_ = 0.0f;

    DogState state_ = DogState::Idle;
    DogState activeAction_ = DogState::Idle;
    double actionStart_ = -10.0;
    double actionUntil_ = -10.0;
    double gestureCooldown_ = 0.0;
    GestureTracker gesture_;

    ContinuousWheelDrive flipDrive_{};
    ContinuousWheelDrive twirlDrive_{};

    Vec2 lagV_{};
    Vec2 lagT_{};
    Vec2 lagA_{};
    float tailSwingX_ = 0.0f;
    float tailSwingV_ = 0.0f;
    float lookYaw_ = 0.0f;
    float lookPitch_ = 0.0f;
    float lookW_ = 1.0f;

    std::array<float, kDogBlendFields> prevPose_{};
    std::array<float, kDogBlendFields> prevPrevPose_{};
    std::array<float, kDogBlendFields> blendDelta_{};
    std::array<float, kDogBlendFields> blendVel_{};
    bool poseHistInit_ = false;
    float lastDt_ = 1.0f / 60.0f;
    BlendState blend_{};
    DogPose currentPose_{};

    std::array<FootLock, 4> feet_{};
    bool feetInit_ = false;

    bool ballActive_ = false;
    bool ballDragging_ = false;
    float ballAlpha_ = 0.0f;
    Vec2 ballPos_{};
    Vec2 ballVel_{};
    double ballReleaseTime_ = -10.0;
    int ballFlipX_ = 1;
    int ballFlipY_ = 1;
    std::array<float, 9> ballM_{1, 0, 0, 0, 1, 0, 0, 0, 1};

    DogRenderer renderer_;
};

} // namespace ac
