#pragma once

#include "core/ani_loader.h"
#include "core/canvas2d.h"
#include "core/math_utils.h"
#include "core/particle_system.h"
#include "core/theme.h"
#include "themes/ani_anime/ani_anime_theme.h"
#include <array>
#include <filesystem>
#include <string>
#include <vector>

namespace ac {

class AnyaTheme : public ITheme {
public:
    ThemeMetadata metadata() const override;
    bool initialize(const ThemeRuntimeOptions& opts) override;

    void setVariant(int index) override;
    void setScale(float scale) override;
    void setOffset(Vec2 offset) override { offset_ = offset; }
    void setStripCornerBadge(bool enabled) override;
    void onMonitorChanged(const RectI& area, float dpiScale, Vec2 cursorPos) override;

    void update(const InputSnapshot& input, double dt) override;
    double recommendedHz(int maxFps) const override;

    LayerRequest characterLayerRequest() const override;
    void renderCharacter(Canvas2D& canvas, float dpiScale) override;

    LayerRequest propLayerRequest() const override;
    void renderProp(Canvas2D& canvas, float dpiScale) override;

private:
    enum class ExprState {
        Normal,
        WakuWaku,
        SmugHeh,
        Peanut,
        Shock,
        Petrified,
        Peek,
        Drowsy,
        Sleep
    };

    struct GhostSample {
        bool valid = false;
        Vec2 worldPos{};
        float tilt = 0.0f;
        float flipX = 1.0f;
        float scaleX = 1.0f;
        float scaleY = 1.0f;
        float hop = 0.0f;
        float age = 0.0f;
        const SpriteFrame* frame = nullptr;
    };

    void loadPixelClips();
    const SpriteClip& pixelClipForState(ExprState state) const;
    void renderLive2DAnya(Canvas2D& canvas, Vec2 pivot, float scaleX, float scaleY, float tiltRad, float dpiScale);
    void renderPixelAnya(Canvas2D& canvas, Vec2 pivot, float dpiScale);
    void drawPeanutProp(Canvas2D& canvas, Vec2 center, float radius, float rotation, float alpha) const;

    PngDecodeFn pngDecoder_;
    int variantIndex_ = 0; // 0=Eden Live2D, 1=Home Live2D, 2=Pixel Classic, 3=Pixel CatEar, 4=Pixel Uniform
    float scale_ = 1.0f;
    Vec2 offset_{92.0f, 98.0f};
    bool stripCornerBadge_ = true;

    AniPackSpec pixelSpec_{};
    bool hasPixelSpec_ = false;
    std::vector<SpriteClip> pixelIdleClips_;
    SpriteClip pxHappy_, pxSmug_, pxHelp_, pxPeanut_, pxShock_, pxPetrified_, pxPeek_;

    RectI monitorRect_{0, 0, 1920, 1080};
    float dpiScale_ = 1.0f;
    bool initializedPos_ = false;

    Spring2D posSpring_{Vec2{400, 400}, 235.0f, 21.0f};
    Spring1D headTiltSpring_{0.0f, 210.0f, 17.0f};
    Spring1D ahogeSpring_{0.0f, 270.0f, 8.5f};
    Spring1D hairSwaySpring_{0.0f, 160.0f, 11.0f};
    Spring1D squashSpring_{1.0f, 360.0f, 18.0f};
    Spring1D armRaiseSpring_{0.0f, 280.0f, 15.0f};

    Vec2 cursorPos_{};
    Vec2 lookTarget_{};
    float facing_ = 1.0f;
    float flipScaleX_ = 1.0f;
    float hopPhase_ = 0.0f;
    float hopOffset_ = 0.0f;
    float spinAngle_ = 0.0f;
    float shiverOffset_ = 0.0f;
    float animTime_ = 0.0f;
    float currentSpeed_ = 0.0f;
    float breathOffset_ = 0.0f;
    float blinkTimer_ = 2.4f;
    float sleepBubbleSize_ = 0.0f;

    ExprState state_ = ExprState::Normal;
    double wakuUntil_ = -10.0;
    double smugUntil_ = -10.0;
    double shockUntil_ = -10.0;
    double scrollSpinStart_ = -10.0;
    double nextIdleMicroAct_ = 3.2;
    double nextSleepZTime_ = 0.0;
    double nextCrumbTime_ = 0.0;
    double nextShockLineTime_ = 0.0;
    double nextHandSparkleTime_ = 0.0;
    double nextGhostSampleTime_ = 0.0;
    double lastTime_ = 0.0;

    std::array<GhostSample, 4> ghosts_{};
    size_t ghostCursor_ = 0;

    ParticleSystem particles_;

    bool propActive_ = false;
    bool propDragging_ = false;
    Vec2 propPos_{};
    Vec2 propVel_{};
    float propRot_ = 0.0f;
    float propRotVel_ = 0.0f;
    float propAlpha_ = 1.0f;
    double propReleaseTime_ = -10.0;
};

} // namespace ac
