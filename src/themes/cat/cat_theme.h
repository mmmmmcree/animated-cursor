#pragma once

#include "core/canvas2d.h"
#include "core/math_utils.h"
#include "core/particle_system.h"
#include "core/theme.h"

namespace ac {

class CatTheme : public ITheme {
public:
    ThemeMetadata metadata() const override;
    bool initialize(const ThemeRuntimeOptions& opts) override;

    void setVariant(int index) override;
    void setScale(float scale) override;
    void setOffset(Vec2 offset) override { offset_ = offset; }
    void onMonitorChanged(const RectI& area, float dpiScale, Vec2 cursorPos) override;

    void update(const InputSnapshot& input, double dt) override;
    double recommendedHz(int maxFps) const override;

    LayerRequest characterLayerRequest() const override;
    void renderCharacter(Canvas2D& canvas, float dpiScale) override;

    LayerRequest propLayerRequest() const override;
    void renderProp(Canvas2D& canvas, float dpiScale) override;

private:
    enum class CatState { Idle, Walk, Run, Sit, LieDown, Sleep, Drag, PawLeft, PawRight, PawBoth, Roll, Dizzy };

    int variantIndex_ = 0;
    float scale_ = 1.0f;
    Vec2 offset_{92.0f, 98.0f};
    float dpiScale_ = 1.0f;
    RectI monitorRect_{0, 0, 1920, 1080};
    bool initializedPos_ = false;

    Spring2D posSpring_{Vec2{400, 400}, 200.0f, 20.0f};
    Spring1D tailAngle_{0.0f, 120.0f, 9.0f};
    Spring1D squashSpring_{1.0f, 340.0f, 18.0f};

    Vec2 cursorPos_{};
    float facing_ = 1.0f;
    float flipX_ = 1.0f;
    float stridePhase_ = 0.0f;
    float animTime_ = 0.0f;
    float speed_ = 0.0f;
    float rollAngle_ = 0.0f;
    float blinkTimer_ = 2.6f;

    CatState state_ = CatState::Idle;
    double actionUntil_ = -10.0;
    double actionStart_ = -10.0;
    CatState activeAction_ = CatState::Idle;
    double nextSleepZ_ = 0.0;

    ParticleSystem particles_;

    bool yarnActive_ = false;
    bool yarnDragging_ = false;
    Vec2 yarnPos_{};
    Vec2 yarnVel_{};
    float yarnSpin_ = 0.0f;
    float yarnAlpha_ = 1.0f;
    double yarnReleaseTime_ = -10.0;
};

} // namespace ac
