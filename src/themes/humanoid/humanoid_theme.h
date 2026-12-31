#pragma once

#include "core/ani_loader.h"
#include "core/canvas2d.h"
#include "core/chase_physics.h"
#include "core/gesture_tracker.h"
#include "core/particle_system.h"
#include "core/theme.h"
#include "core/wheel_motion.h"
#include "humanoid_animator.h"
#include "humanoid_sprite_pack.h"
#include "themes/ani_anime/ani_anime_theme.h"

#include <cstdint>
#include <memory>
#include <vector>

namespace ac {

class Model3DTheme;

class HumanoidTheme : public ITheme {
public:
    explicit HumanoidTheme(HumanoidSpec spec);
    ~HumanoidTheme() override;

    ThemeMetadata metadata() const override;
    bool initialize(const ThemeRuntimeOptions& opts) override;

    void setVariant(int index) override;
    void setScale(float scale) override;
    void setChaseSpeed(float speed) override;
    void setFollowMode(FollowMode mode) override { followMode_ = mode; pixelsDirty_ = true; }
    void setOffset(Vec2 offset) override { offset_ = offset; pixelsDirty_ = true; }
    void setStripCornerBadge(bool enabled) override;
    void setCosplay(const std::string& outfitId, const std::string& headwearId,
                    const std::string& appendageId = "") override;
    void setBodyType(BodyType bodyType) override;
    void onMonitorChanged(const RectI& area, float dpiScale, Vec2 cursorPos) override;

    void update(const InputSnapshot& input, double dt) override;
    double recommendedHz(int maxFps) const override;

    LayerRequest characterLayerRequest() const override;
    void renderCharacter(Canvas2D& canvas, float dpiScale) override;
    bool buildGpuScene(gpu::GpuFrameScene& outScene, float dpiScale) override;

    LayerRequest propLayerRequest() const override;
    void renderProp(Canvas2D& canvas, float dpiScale) override;

    // Contact-sheet & test helpers
    void renderStateSample(Canvas2D& canvas, HumanoidExpr expr, int variant, Vec2 pivot,
                           float scale, float timeSec, float dpiScale = 1.0f,
                           ChaseState locoOverride = ChaseState::Idle,
                           float stridePhase = 0.0f, float airH = 0.0f,
                           float facingDir = 1.0f);
    void renderRunFrameSample(Canvas2D& canvas, int variant, int frameIdx,
                              Vec2 pivot, float scale, float dpiScale = 1.0f) const;
    void renderTurnSample(Canvas2D& canvas, int variant, float turnYawRad, float pitchRad,
                          ChaseState locoOverride, float stridePhase,
                          Vec2 pivot, float scale, float dpiScale = 1.0f);
    void renderWheelSample(Canvas2D& canvas, int variant, float flipRad, float twirlRad,
                           float twirlDir, Vec2 pivot, float scale, float dpiScale = 1.0f);
    void renderPropSample(Canvas2D& canvas, Vec2 center, float radius, float rotation,
                          float timeSec, float dpiScale = 1.0f) const;

    const HumanoidSpec& spec() const { return spec_; }
    const std::string& cosplayOutfit() const { return cosplayOutfit_; }
    const std::string& cosplayHeadwear() const { return cosplayHeadwear_; }
    const std::string& cosplayAppendage() const { return cosplayAppendage_; }
    BodyType bodyType() const { return bodyType_; }
    int runFrameCount(int variant) const;
    int loadedVariantCount() const;

private:
    bool usesPortrait(int idx) const;
    bool isStaticVariant() const { return !spec_.variants.empty() && usesPortrait(variantIndex_); }
    void drawPortrait(Canvas2D& canvas, int variant, RectF destination) const;
    void updateDragProp(const InputSnapshot& input, float dt);
    void ensureVariantLoaded(int idx) const;
    void unloadOtherVariants(int keepIdx);
    void clearAniClips();
    void loadAniClips() const;
    const SpriteClip& aniClipForExpr(HumanoidExpr expr, int variant) const;
    struct WheelRenderState {
        bool anyActive = false;
        float extraAirLift = 0.0f;
        float comY = 0.0f;
        float rollRad = 0.0f;
        float scaleX = 1.0f;
        float scaleY = 1.0f;
        float extraSkewX = 0.0f;
        bool usePitchOverride = false;
        float overrideHeadPitch = 0.0f;
        float overrideBodyPitch = 0.0f;
        float trapezoidTaper = 0.0f;
        bool twirlActive = false;
        float twirlPhi = 0.0f;
        float twirlDir = 1.0f;
        float swirlAmp = 0.0f;
    };

    struct PoseDrawPlan {
        const HumanoidMipSprite* spr = nullptr;
        float drawH = 92.0f;
        float localSx = 1.0f;
        float extraRotateRad = 0.0f;
        float flipSignX = 1.0f;
        float headYawRad = 0.0f;
        float bodyYawRad = 0.0f;
        float headPitchRad = 0.0f;
        float bodyPitchRad = 0.0f;
    };

    struct LayeredSpriteDraw {
        const SpriteMipChain* mips = nullptr;
        const SpriteSurfaceMap* surface = nullptr;
        uint64_t colorTexId = 0;
        uint64_t surfaceTexId = 0;
        float pivotX = 0.0f;
        float pivotY = 0.0f;
        float offsetX = 0.0f;
        float offsetY = 0.0f;
        float contentH = 1.0f;
        float localAnchorX = 0.0f;
        float localAnchorY = 0.0f;
        float rotateRad = 0.0f;
        float scaleX = 1.0f;
        float scaleY = 1.0f;
        float parallaxMul = 1.0f;
        bool useRowWarp = false;
        std::array<SpriteRowWarp, 32> rowWarps{};
    };

    WheelRenderState computeWheelRenderState(const HumanoidAnimOutput& ao, float targetH) const;
    PoseDrawPlan resolvePoseDrawPlan(const HumanoidStylePack& pack, const HumanoidVariantDef& vd,
                                     const HumanoidAnimOutput& ao, const WheelRenderState& ws,
                                     const HumanoidMipSprite* sprA, float targetH,
                                     bool requireGpuIds) const;
    size_t collectLayeredDraws(const HumanoidMipSprite& spr, float targetH, bool isPixel,
                               const HumanoidAnimOutput& ao, const WheelRenderState& ws,
                               std::array<LayeredSpriteDraw, 5>& outDraws) const;
    const HumanoidMipSprite* samplePoseSprite(const HumanoidStylePack& pack, HumanoidPose pose,
                                              int runFrameIdx, HumanoidPose& outActualPose) const;
    void drawSpriteLayerAt(Canvas2D& canvas, const LayeredSpriteDraw& layer, float targetH,
                           bool isPixel, float alpha, float desat,
                           const SpriteVolumetricParams& vol, float dpiScale) const;
    void drawSpriteAt(Canvas2D& canvas, const HumanoidMipSprite& spr, float targetH,
                      bool isPixel, float alpha, float desat,
                      const SpriteRowWarp* rowWarps, int warpCount,
                      const SpriteVolumetricParams& vol, float dpiScale) const;
    void renderHumanoid(Canvas2D& canvas, Vec2 pivot, HumanoidExpr expr, int variant,
                        const HumanoidAnimOutput& ao, float airLift, float shScale, float shAlpha,
                        float timeSec, float dpiScale) const;
    void renderAniVariant(Canvas2D& canvas, Vec2 pivot, int variant, float dpiScale) const;
    void drawFallbackBadge(Canvas2D& canvas, Vec2 pivot, float s) const;
    void computeTightSize(int& outW, int& outH) const;
    uint64_t computeRenderSignature(const HumanoidAnimOutput& ao, float airLift,
                                    float subX, float subY) const;

    HumanoidSpec spec_;
    PngDecodeFn pngDecoder_;
    mutable std::vector<HumanoidStylePack> stylePacks_; // Aligned to spec_.variants (lazy single-variant residency)
    mutable AniPackSpec aniSpec_{};
    mutable bool hasAniSpec_ = false;
    mutable bool aniLoaded_ = false;
    mutable std::vector<SpriteClip> aniIdleClips_;
    mutable SpriteClip aniHappy_, aniSmug_, aniHelp_, aniPeanut_, aniShock_, aniPetrified_, aniPeek_;

    int variantIndex_ = 0;
    float scale_ = 1.0f;
    float chaseSpeed_ = 1.0f;
    FollowMode followMode_ = FollowMode::Chase;
    Vec2 offset_{0.0f, 0.0f};
    bool stripCornerBadge_ = true;
    std::string cosplayOutfit_;
    std::string cosplayHeadwear_;
    std::string cosplayAppendage_;
    BodyType bodyType_ = BodyType::Chibi;

    RectI monitorRect_{0, 0, 1920, 1080};
    float dpiScale_ = 1.0f;
    bool initializedPos_ = false;

    ChaseController chase_;
    ChaseOutput chaseOut_{};
    HumanoidAnimator animator_;

    Vec2 cursorPos_{};
    float animTime_ = 0.0f;
    WheelAxisAnimator wheelFlip_;
    WheelAxisAnimator wheelTwirl_;
    float shiverOffset_ = 0.0f;
    float sleepBubbleSize_ = 0.0f;
    float wakuBubbleAmount_ = 0.0f;
    float quietSec_ = 0.0f;
    float idleQuietSec_ = 0.0f;
    Vec2 petFocusScreen_{};
    bool petFocusActive_ = false;
    int lastDustStepIdx_ = -1;
    double lastDustTime_ = -10.0;
    mutable std::unique_ptr<Model3DTheme> model3d_;
    mutable int model3dVariantIdx_ = -1;
    mutable int model3dLoadAttemptedIdx_ = -1;

    HumanoidExpr expr_ = HumanoidExpr::Normal;
    double excitedUntil_ = -10.0;
    double smugUntil_ = -10.0;
    double petUntil_ = -10.0;
    double shockUntil_ = -10.0;
    double wakuBubbleUntil_ = -10.0;
    double nextIdleMicroAct_ = 3.2;
    double nextCrumbTime_ = 0.0;
    double nextSparkleTime_ = 0.0;

    GestureTracker gesture_;
    double gestureCooldown_ = -10.0;
    ParticleSystem particles_;

    bool propActive_ = false;
    bool propDragging_ = false;
    int propFlipX_ = 1, propFlipY_ = 1;
    Vec2 propPos_{};
    Vec2 propVel_{};
    float propRot_ = 0.0f;
    float propAlpha_ = 1.0f;
    double propReleaseTime_ = -10.0;

    uint64_t lastRenderSig_ = 0;
    bool pixelsDirty_ = true;
};

// Catalog factory for the DeepSeek humanoid companion.
HumanoidSpec makeDeepSeekSpec();

} // namespace ac
