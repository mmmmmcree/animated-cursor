#pragma once

#include "core/canvas2d.h"
#include "core/math_utils.h"
#include "core/particle_system.h"
#include "core/theme.h"

namespace ac {

class SlimeTheme : public ITheme {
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
    ColorF bodyColor() const;
    ColorF darkColor() const;

    int variantIndex_ = 0;
    float scale_ = 1.0f;
    Vec2 offset_{92.0f, 98.0f};
    float dpiScale_ = 1.0f;
    RectI monitorRect_{0, 0, 1920, 1080};
    bool initializedPos_ = false;

    Spring2D posSpring_{Vec2{400, 400}, 210.0f, 16.0f};
    Spring1D squashSpring_{1.0f, 300.0f, 11.0f};
    Spring1D shearSpring_{0.0f, 240.0f, 12.0f};

    float animTime_ = 0.0f;
    float hopOffset_ = 0.0f;
    float speed_ = 0.0f;
    Vec2 lookDir_{};
    bool happyEyes_ = false;
    bool sleeping_ = false;
    double happyUntil_ = -10.0;
    double nextSleepZ_ = 0.0;

    ParticleSystem particles_;

    bool orbActive_ = false;
    bool orbDragging_ = false;
    Vec2 orbPos_{};
    Vec2 orbVel_{};
    float orbAlpha_ = 1.0f;
    double orbReleaseTime_ = -10.0;
};

} // namespace ac
