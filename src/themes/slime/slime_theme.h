#pragma once

#include "core/canvas2d.h"
#include "core/chase_physics.h"
#include "core/gesture_tracker.h"
#include "core/math_utils.h"
#include "core/particle_system.h"
#include "core/sdf_rig.h"
#include "core/theme.h"
#include "core/wheel_motion.h"

namespace ac {

class SlimeTheme : public ITheme {
public:
    enum class SlimeExpr {
        Normal,
        HappyPop,
        LovePet,
        DizzyShake,
        SleepPuddle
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
    void renderStateSample(Canvas2D& canvas, SlimeExpr expr, int variant, Vec2 pivot,
                           float scale, float timeSec, float lookX = 0.0f, float dpiScale = 1.0f) const;
    void renderPounceSample(Canvas2D& canvas, ChaseState cs, float prog, int variant,
                            Vec2 pivot, float scale, float dpiScale = 1.0f) const;
    void renderOrbSample(Canvas2D& canvas, int variant, Vec2 center, float radius, float dpiScale = 1.0f) const;

private:
    struct Palette {
        ColorF top, mid, bot, outline, caustic, shadow, accent;
    };

    Palette paletteFor(int variant) const;
    void drawTopper(Canvas2D& canvas, int variant, Vec2 apex, float s, float tilt, float t, bool halo) const;
    void drawSlimeBody(Canvas2D& canvas, SlimeExpr expr, int variant, Vec2 pivot,
                       float s, float sx, float sy, float shear, float wobble, float spin,
                       float airLift, float shadowScale, float shadowAlpha,
                       Vec2 lookDir, float timeSec, float dpiScale,
                       const WheelAxisAnimator* flip = nullptr,
                       const WheelAxisAnimator* twirl = nullptr) const;

    int variantIndex_ = 0; // 0=Sakura, 1=Rimuru Hydro, 2=Matcha Sprout
    float scale_ = 1.0f;
    float chaseSpeed_ = 1.0f;
    FollowMode followMode_ = FollowMode::Chase;
    Vec2 offset_{0.0f, 0.0f};
    float dpiScale_ = 1.0f;
    RectI monitorRect_{0, 0, 1920, 1080};
    bool initializedPos_ = false;

    ChaseController chase_{ChaseProfile::slime()};
    ChaseOutput chaseOut_{};
    Spring1D squashSpring_{1.0f, 310.0f, 10.5f};
    Spring1D shearSpring_{0.0f, 240.0f, 12.0f};
    Spring1D wobbleSpring_{0.0f, 290.0f, 7.5f};

    float animTime_ = 0.0f;
    float hopPhase_ = 0.0f;
    float hopOffset_ = 0.0f;
    float speed_ = 0.0f;
    Vec2 lookDir_{};
    SlimeExpr expr_ = SlimeExpr::Normal;
    double happyUntil_ = -10.0;
    double petUntil_ = -10.0;
    double dizzyUntil_ = -10.0;
    float sleepBubble_ = 0.0f;
    WheelAxisAnimator flip_;
    WheelAxisAnimator twirl_;

    GestureTracker gesture_;
    double gestureCooldown_ = -10.0;
    ParticleSystem particles_;

    bool orbActive_ = false;
    bool orbDragging_ = false;
    Vec2 orbPos_{};
    Vec2 orbVel_{};
    float orbAlpha_ = 1.0f;
    double orbReleaseTime_ = -10.0;
};

} // namespace ac
