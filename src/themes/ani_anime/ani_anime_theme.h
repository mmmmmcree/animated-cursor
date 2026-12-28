#pragma once

#include "core/ani_loader.h"
#include "core/canvas2d.h"
#include "core/math_utils.h"
#include "core/particle_system.h"
#include "core/theme.h"
#include "core/wheel_motion.h"
#include <array>
#include <filesystem>
#include <string>
#include <vector>

namespace ac {

struct AniVariantDef {
    std::string name;
    std::string idlePath;
};

struct AniClipDef {
    std::string relPath;
    std::string stripSpec;
};

struct AniPackSpec {
    ThemeMetadata meta;
    std::filesystem::path packDir;
    std::filesystem::path assetRoot;
    bool pixelArt = true;
    float defaultScale = 1.0f;
    std::string propType = "peanut";
    std::string idleStripSpec = "disconnected_top_left";
    std::vector<AniVariantDef> variants;

    AniClipDef happy;
    AniClipDef smug;
    AniClipDef help;
    AniClipDef peanut;
    AniClipDef shock;
    AniClipDef petrified;
    AniClipDef peek;
};

class AniAnimeTheme : public ITheme {
public:
    static bool parsePackIni(const std::filesystem::path& iniPath, AniPackSpec& outSpec);

    explicit AniAnimeTheme(AniPackSpec spec);
    ~AniAnimeTheme() override = default;

    ThemeMetadata metadata() const override { return spec_.meta; }
    bool initialize(const ThemeRuntimeOptions& opts) override;

    void setVariant(int index) override;
    void setScale(float scale) override;
    void setChaseSpeed(float speed) override { chaseSpeed_ = clampf(speed, 0.40f, 2.50f); }
    void setFollowMode(FollowMode mode) override { followMode_ = mode; }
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
        Idle, Happy, Smug, Help, Peanut, Shock, Petrified, Peek, Sleep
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

    void loadAllClips();
    std::filesystem::path resolveAssetPath(const std::string& rel) const;
    const SpriteClip& clipForState(ExprState state) const;
    void drawSpriteOrFallback(
        Canvas2D& canvas,
        const SpriteClip& clip,
        const SpriteFrame* frame,
        Vec2 pivotLocal,
        float scaleX,
        float scaleY,
        float tiltRad,
        float alpha,
        float spinScaleX = 1.0f,
        float spinScaleY = 1.0f) const;
    void drawProceduralAnyaFallback(Canvas2D& canvas, float halfSize, float alpha) const;
    void drawPeanutProp(Canvas2D& canvas, Vec2 center, float radius, float rotation, float alpha) const;

    AniPackSpec spec_;
    PngDecodeFn pngDecoder_;
    int variantIndex_ = 0;
    float scale_ = 1.0f;
    float chaseSpeed_ = 1.0f;
    FollowMode followMode_ = FollowMode::Chase;
    Vec2 offset_{92.0f, 98.0f};
    bool stripCornerBadge_ = true;

    std::vector<SpriteClip> variantIdleClips_;
    SpriteClip happyClip_;
    SpriteClip smugClip_;
    SpriteClip helpClip_;
    SpriteClip peanutClip_;
    SpriteClip shockClip_;
    SpriteClip petrifiedClip_;
    SpriteClip peekClip_;

    RectI monitorRect_{0, 0, 1920, 1080};
    float dpiScale_ = 1.0f;
    bool initializedPos_ = false;

    Spring2D posSpring_{Vec2{400, 400}, 260.0f, 22.0f};
    Spring1D tiltSpring_{0.0f, 220.0f, 18.0f};
    Spring1D squashSpring_{1.0f, 360.0f, 19.0f};

    float facing_ = 1.0f;
    float flipScaleX_ = 1.0f;
    float directOrbitAngle_ = 0.78f;
    bool directOrbitInit_ = false;
    float hopPhase_ = 0.0f;
    float hopOffset_ = 0.0f;
    float shiverOffset_ = 0.0f;
    float animTime_ = 0.0f;
    float currentSpeed_ = 0.0f;
    float breathOffset_ = 0.0f;

    ExprState state_ = ExprState::Idle;
    double happyUntil_ = -10.0;
    double smugUntil_ = -10.0;
    double dizzyUntil_ = -10.0;
    WheelAxisAnimator flip_;
    WheelAxisAnimator twirl_;
    double nextSleepZTime_ = 0.0;
    double nextHandSparkleTime_ = 0.0;
    double nextGhostSampleTime_ = 0.0;
    double nextShockLineTime_ = 0.0;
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
