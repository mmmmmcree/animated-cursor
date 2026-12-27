#pragma once

#include "core/canvas2d.h"
#include "core/math_utils.h"
#include "core/particle_system.h"
#include "core/theme.h"
#include <array>

namespace ac {

class ToothlessTheme : public ITheme {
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
    enum class DragonState {
        Idle,
        Walk,
        FlySprint,
        Sit,
        Sleep,
        PouncePlasma,
        Dance,
        DragOrb,
        BarrelRoll,
        Dizzy
    };

    int variantIndex_ = 0; // 0=Night Fury (Toothless), 1=Light Fury
    float scale_ = 1.0f;
    Vec2 offset_{92.0f, 98.0f};
    float dpiScale_ = 1.0f;
    RectI monitorRect_{0, 0, 1920, 1080};
    bool initializedPos_ = false;

    Spring2D posSpring_{Vec2{400, 400}, 205.0f, 19.0f};
    Spring1D squashSpring_{1.0f, 320.0f, 16.0f};
    Spring1D wingSpreadSpring_{0.0f, 200.0f, 14.0f};
    Spring1D earPerkSpring_{0.0f, 220.0f, 15.0f};
    Spring1D pupilSlitSpring_{0.0f, 260.0f, 18.0f}; // 0=huge cute round, 1=vertical dragon slit
    Spring1D tailWagSpring_{0.0f, 110.0f, 8.5f};

    std::array<float, 5> tailChain_{}; // Relative phase/sway offsets for 5-segment tail

    Vec2 cursorPos_{};
    Vec2 lookDir_{};
    float facing_ = 1.0f;
    float flipX_ = 1.0f;
    float stridePhase_ = 0.0f;
    float wingFlapPhase_ = 0.0f;
    float animTime_ = 0.0f;
    float speed_ = 0.0f;
    float rollAngle_ = 0.0f;
    float blinkTimer_ = 2.8f;

    DragonState state_ = DragonState::Idle;
    double actionStart_ = -10.0;
    double actionUntil_ = -10.0;
    DragonState activeAction_ = DragonState::Idle;
    double nextSleepParticle_ = 0.0;
    double nextDanceNote_ = 0.0;

    ParticleSystem particles_;

    // Independent Violet-Blue Plasma Orb prop!
    bool orbActive_ = false;
    bool orbDragging_ = false;
    Vec2 orbPos_{};
    Vec2 orbVel_{};
    float orbAlpha_ = 1.0f;
    double orbReleaseTime_ = -10.0;
};

} // namespace ac
