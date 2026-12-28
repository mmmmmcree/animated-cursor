#pragma once

#include "cat_clips.h"
#include "cat_pose.h"
#include "core/canvas2d.h"
#include "core/chase_physics.h"
#include "core/gesture_tracker.h"
#include "core/math_utils.h"
#include "core/sdf_rig.h"
#include "core/theme.h"
#include <array>
#include <deque>
#include <string>
#include <vector>

namespace ac {

class CatTheme : public ITheme {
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

    LayerRequest propLayerRequest() const override;
    void renderProp(Canvas2D& canvas, float dpiScale) override;

    // Direct pose rendering helper for visual contact-sheet tests.
    void renderPoseOnCanvas(Canvas2D& canvas, const CatPose& pose, Vec2 origin,
                            float scale, bool orange, float dpiScale = 1.0f);
    void renderYarnSample(Canvas2D& canvas, Vec2 center, float scale, float dpiScale = 1.0f);

private:
    enum class StateKind {
        Idle,
        Sit,
        Loading,
        LieDown,
        Sleep,
        Wake,
        SpinFall,
        Purr360,
        Roll,
        WheelSpin
    };

    struct FootLock {
        float x = 0.0f, z = 0.0f, y = 0.0f;
        float bx = 0.0f, bz = 0.0f, by = 0.0f;
        float rx = 0.0f, rz = 0.0f, h = 0.0f, curl = 0.0f;
        bool down = true;
        bool stepping = false;
        float stepU = 0.0f, stepDur = 0.14f;
        float stepStartX = 0.0f, stepStartZ = 0.0f;
        bool hasStepTarget = false;
        float stepTargetX = 0.0f, stepTargetZ = 0.0f;
        float stepH = 4.0f;
    };

    struct PawAction {
        bool active = false;
        int side = 0; // 0=left, 1=right, 2=both
        float t = 0.0f;
        bool hit = false;
        bool chained = false;
        float hx = 0.0f, hz = 0.0f;
        float mv = 0.0f;
        float cx = 0.0f, cz = 0.0f;
    };

    struct BlendState {
        bool active = false;
        float dur = 0.16f;
        float t = 0.0f;
        bool fresh = false;
    };

    struct YarnNode {
        float x = 0.0f;
        float z = 0.0f;
    };

    void startState(StateKind s, float blendDur, float startT = 0.0f);
    void wakeUp(bool fast);
    void triggerPaw(int side);
    void triggerMeow(float loud);
    void updateFootLocks(CatPose& pose, float dt, bool forceAir, float hopH);
    void updateInertia(CatPose& pose, float dt, Vec2 velXZ, Vec2 targetXZ, float cursorSpeedPx);
    void updateYarn(const InputSnapshot& input, double dt);
    void rollYarnMatrix(float dx, float dz);
    void initYarnGeometry();

    void solveRig(const CatPose& pose, CatSolvedRig& out) const;
    void buildSdf(const CatSolvedRig& rig, const CatPose& pose, float scale, bool hiRes);
    void drawTabbyStripes(Canvas2D& canvas, const CatSolvedRig& rig, const CatPose& pose, bool hiRes) const;
    void drawCatFace(Canvas2D& canvas, const CatSolvedRig& rig, const CatPose& pose, float scale, bool hiRes) const;
    void drawCatFx(Canvas2D& canvas, const CatSolvedRig& rig, const CatPose& pose, bool frontLayer) const;

    int variantIndex_ = 0; // 0=black, 1=orange
    float scale_ = 1.0f;
    float chaseSpeed_ = 1.0f;
    FollowMode followMode_ = FollowMode::Chase;
    Vec2 offset_{0.0f, 0.0f};
    float dpiScale_ = 1.0f;
    RectI monitorRect_{0, 0, 1920, 1080};
    bool initializedPos_ = false;

    // Dedicated bounded pursuit + pounce locomotion controller
    ChaseController chase_{ChaseProfile::cat()};
    ChaseOutput chaseOut_{};
    ChaseState prevChaseState_ = ChaseState::Idle;

    // World XZ coordinates (matching CatController: x=screenX/s, z=screenY/(s*SE))
    Vec2 rootXZ_{};
    Vec2 rootVelXZ_{};
    Vec2 prevTargetXZ_{};
    float yaw_ = -45.0f * kDeg;
    float yawVel_ = 0.0f;
    float desiredYaw_ = -45.0f * kDeg;
    bool turnToActive_ = false;
    float filteredSpeed_ = 0.0f;

    // Gait & state machine
    StateKind state_ = StateKind::Idle;
    float stateT_ = 0.0f;
    bool wakeFull_ = true;
    int gait_ = 0; // 0=idle, 1=walk, 2=run
    float idlePhase_ = 0.0f;
    float gaitPhase_ = 0.0f;
    float idleStopTimer_ = 0.0f;
    float runStartTimer_ = 0.0f;
    float hopHeight_ = 0.0f;
    float wakeBounce_ = 0.0f;
    float idleQuietSec_ = 0.0f;
    double quietBase_ = 0.0;
    float loadingHoldSec_ = 0.0f;
    bool spinning_ = false;
    float spinPhase_ = 0.0f;
    float spinnerAlpha_ = 0.0f;
    float fxPhase_ = 0.0f;
    float dizzyEyePhase_ = 0.0f;

    // Gesture & click triggers
    GestureTracker gesture_;
    GestureResult lastGesture_{};
    double lastGestureTimeMs_ = -1e9;
    bool gestureArmed_ = true;
    double spinCooldownMs_ = -1e9;
    double purrCooldownMs_ = -1e9;
    bool pettedRecently_ = false;
    Vec2 petFocusXZ_{};
    float petBlend_ = 0.0f;
    float petLen_ = 40.0f;
    float purrFocusX_ = 0.0f, purrFocusZ_ = 0.0f, purrAwayTimer_ = 0.0f;
    double scrollUntilMs_ = -1e9;
    float scrollAccum_ = 0.0f;
    float scrollDir_ = 1.0f;
    float scrollRate_ = 0.0f;
    float rollVel_ = 0.0f;
    float rollSum_ = 0.0f;
    double hScrollUntilMs_ = -1e9;
    float hScrollAccum_ = 0.0f;
    float hScrollDir_ = 1.0f;
    float hScrollRate_ = 0.0f;
    float hSpinVel_ = 0.0f;
    float hSpinSum_ = 0.0f;

    PawAction paw_{};
    std::deque<int> pawQueue_;
    bool meowActive_ = false;
    float meowT_ = 0.0f, meowClock_ = 0.0f, meowLoud_ = 1.0f, meowTargetLoud_ = 1.0f;
    int lastClickCombo_ = 0;

    bool stretchOn_ = false;
    float stretchBlend_ = 0.0f;
    float stretchTime_ = 0.0f;
    float stretchHeight_ = 24.0f;
    float stretchOffY_ = 0.0f;
    float stretchTargetX_ = 0.0f, stretchTargetZ_ = 0.0f;

    std::array<FootLock, 4> feet_{};
    bool feetInit_ = false;

    // Pose blending state
    std::array<float, kCatBlendFields> prevPose_{};
    std::array<float, kCatBlendFields> prevPrevPose_{};
    std::array<float, kCatBlendFields> blendDelta_{};
    std::array<float, kCatBlendFields> blendVel_{};
    bool poseHistInit_ = false;
    BlendState blend_{};
    float lastDt_ = 1.0f / 60.0f;

    // Inertial lag spring
    Vec2 lagV_{}, lagT_{}, lagA_{};
    float tailSwingX_ = 0.0f, tailSwingV_ = 0.0f;
    float lookYaw_ = 0.0f, lookEX_ = 0.0f, lookEY_ = 0.0f, lookW_ = 1.0f;

    CatPose currentPose_ = CatPose::idleBase();
    Vec2 charWorldPos_{};
    Vec2 cursorPos_{};
    bool lastLoading_ = false;

    // Reusable SDF engine
    SdfRigEngine sdf_;
    bool hasYarnCurves_ = false;
    std::vector<std::vector<Vec3>> yarnCurves_;

    // Yarn ball prop physics (exact port of CatCursor/Resources/yarn.js)
    bool yarnActive_ = false;
    bool yarnDragging_ = false;
    int yarnFlipX_ = 1, yarnFlipY_ = 1;
    float yarnX_ = 0.0f, yarnZ_ = 0.0f, yarnY_ = 0.0f;
    float yarnVX_ = 0.0f, yarnVZ_ = 0.0f, yarnVY_ = 0.0f;
    float yarnR_ = 17.0f;
    float yarnAlpha_ = 1.0f;
    double yarnReleaseTime_ = -10.0;
    float yarnGripTime_ = 0.0f;
    std::array<float, 9> yarnM_{0.8f, 0.36f, 0.48f, -0.6f, 0.48f, 0.64f, 0.0f, -0.8f, 0.6f};
    std::array<YarnNode, 15> yarnTail_{};
};

} // namespace ac
