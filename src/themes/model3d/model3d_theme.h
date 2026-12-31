#pragma once

#include "core/ani_loader.h"
#include "core/canvas2d.h"
#include "core/chase_physics.h"
#include "core/gesture_tracker.h"
#include "core/gltf_loader.h"
#include "core/math_utils.h"
#include "core/particle_system.h"
#include "core/theme.h"
#include "core/wheel_motion.h"
#include "gpu/gpu_types.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace ac {

enum class Model3DState : uint8_t {
    Idle = 0,
    Walk,
    Run,
    PouncePrep,
    PounceAir,
    PounceLand,
    SkidTurn,
    Sit,
    Sleep,
    Wake,
    Loading,
    SoftPetDance,
    SpinFall,
    ClickWave,
    Roll,
    WheelSpin,
    Count
};

// Cat-grade 3D skeletal companion theme driven by any glTF 2.0 .glb / .vrm asset.
// Renders via D3D12 hardware Toon + Inverted-Hull Outline pipeline on GPU,
// with a lightweight projected-triangle cel-shaded fallback on CPU Canvas2D.
class Model3DTheme final : public ITheme {
public:
    Model3DTheme(std::filesystem::path modelPath,
                 std::string id = {},
                 std::string displayName = {},
                 ColorF accentColor = ColorF::fromHex(0x6CD4FF),
                 bool managedByParent = false);

    ThemeMetadata metadata() const override;
    bool initialize(const ThemeRuntimeOptions& opts) override;

    void setVariant(int index) override { (void)index; }
    void setScale(float scale) override;
    void setChaseSpeed(float speed) override { chaseSpeed_ = clampf(speed, 0.40f, 2.50f); }
    void setFollowMode(FollowMode mode) override { followMode_ = mode; }
    void setOffset(Vec2 offset) override { offset_ = offset; }
    void setCosplay(const std::string& outfitId, const std::string& headwearId,
                    const std::string& appendageId = "") override;
    void onMonitorChanged(const RectI& area, float dpiScale, Vec2 cursorPos) override;

    void update(const InputSnapshot& input, double dt) override;
    double recommendedHz(int maxFps) const override;

    LayerRequest characterLayerRequest() const override;
    void renderCharacter(Canvas2D& canvas, float dpiScale) override;
    bool buildGpuScene(gpu::GpuFrameScene& outScene, float dpiScale) override;

    LayerRequest propLayerRequest() const override { return {}; }
    void renderProp(Canvas2D& canvas, float dpiScale) override { (void)canvas; (void)dpiScale; }

    // External metadata probe helper for ThemeRegistry drop-in discovery.
    static bool probeModelFile(const std::filesystem::path& path, ThemeMetadata& outMeta);

    // Deterministic sample helper for unit tests & turnaround contact sheets.
    void setExternalChaseOutput(const ChaseOutput& co) { chaseOut_ = co; charWorldPos_ = co.position; }
    bool buildSampleScene(gpu::GpuFrameScene& outScene, Model3DState st, float yawRad,
                          float timeSec, int sizeDip, float scale, float dpiScale) const;
    bool loadModelNow(const PngDecodeFn& decoder, std::string* outError = nullptr);
    const GlbModel& model() const { return model_; }
    bool isLoaded() const { return loaded_; }
    bool isSleeping() const { return state_ == Model3DState::Sleep; }
    bool isBusy() const;

private:
    struct ClipFrame {
        int index = -1;
        float seconds = 0;
        bool loop = false;
    };
    void bindClips();
    ClipFrame clipFor(Model3DState state, float seconds) const;
    void advanceClip(float dt, bool restart);
    float actionDuration(Model3DState state, float fallback) const;

    struct AnimPose3D {
        float yaw = -45.0f * (kPi / 180.0f);
        float pitch = 0.0f;
        float roll = 0.0f;
        float squash = 1.0f;
        float airLift = 0.0f;
        float hipDrop = 0.0f;
        float headYaw = 0.0f, headPitch = 0.0f, headRoll = 0.0f;
        float spinePitch = 0.0f, spineRoll = 0.0f;
        float armSwingL = 0.0f, armRaiseL = 0.0f;
        float armSwingR = 0.0f, armRaiseR = 0.0f;
        float elbowBendL = 0.0f, elbowBendR = 0.0f;
        float legSwingL = 0.0f, kneeBendL = 0.0f;
        float legSwingR = 0.0f, kneeBendR = 0.0f;
        float tailWagY = 0.0f, tailCurlX = 0.0f;
        float hairSwayX = 0.0f, hairSwayZ = 0.0f;
        float skirtFlare = 0.0f;
        float shadowScale = 1.0f;
        float shadowAlpha = 1.0f;
    };

    struct BlendState {
        bool active = false;
        float dur = 0.16f;
        float t = 0.0f;
        bool fresh = false;
    };

    static constexpr size_t kBlendFields = 28;
    static void packPose(const AnimPose3D& p, std::array<float, kBlendFields>& o);
    static void unpackPose(const std::array<float, kBlendFields>& v, AnimPose3D& p);
    static bool isSlowChannel(size_t idx);

    AnimPose3D evalPose(Model3DState st, float t, float yawRad, float stridePhase,
                        float locoProg, float airNorm, float shScale, float shAlpha,
                        double actionStartOverride = -1.0) const;
    void applyPoseBlend(AnimPose3D& pose, float dt);
    void updateInertiaAndGaze(AnimPose3D& pose, float dt);
    void buildBonePalette(const AnimPose3D& pose, std::array<float, 64 * 16>& outBones,
                          uint32_t& outCount) const;
    void populateGpuScene(gpu::GpuFrameScene& outScene, const AnimPose3D& pose,
                          int widthDip, int heightDip, Vec2 pivotDip,
                          float scale, float dpiScale, ClipFrame clip,
                          const GlbBlendFrom* outgoing = nullptr) const;
    void renderCpuFallback(Canvas2D& canvas, const AnimPose3D& pose,
                           Vec2 pivotDip, float scale, float dpiScale) const;
    int layerSideDip() const;
    void startState(Model3DState next, float dur);

    std::filesystem::path modelPath_;
    std::string id_;
    std::string displayName_;
    ColorF accentColor_ = ColorF::fromHex(0x6CD4FF);
    bool managedByParent_ = false;
    bool dafeiyu_ = false;
    bool basin_ = false;
    bool showTail_ = true;
    PngDecodeFn pngDecoder_;

    GlbModel model_;
    std::array<int, static_cast<size_t>(Model3DState::Count)> clips_{};
    ClipFrame clip_{};
    GlbBlendFrom outgoing_{};
    float crossfadeTime_ = 0.0f;
    float crossfadeDuration_ = 0.0f;
    mutable std::vector<float> morphWeights_;
    std::vector<gpu::ToonMaterial> materialRoles_;
    std::array<std::array<float, 16>, 64> restGlobals_{};
    std::array<std::array<float, 9>, 64> restRot3_{};
    float armSideSignL_ = 1.0f;
    float armSideSignR_ = -1.0f;
    float restArmDropL_ = 0.0f;
    float restArmDropR_ = 0.0f;
    bool restGlobalsValid_ = false;
    bool loaded_ = false;
    bool loadAttempted_ = false;
    bool initializedPos_ = false;

    float scale_ = 1.0f;
    float chaseSpeed_ = 1.0f;
    FollowMode followMode_ = FollowMode::Chase;
    Vec2 offset_{0.0f, 0.0f};
    float dpiScale_ = 1.0f;
    RectI monitorRect_{0, 0, 1920, 1080};

    ChaseController chase_{ChaseProfile::chibiAgent()};
    ChaseOutput chaseOut_{};
    GestureTracker gesture_;
    double gestureCooldown_ = -10.0;
    ParticleSystem particles_;

    Vec2 cursorPos_{};
    Vec2 charWorldPos_{};
    Vec2 petFocusScreen_{};
    bool petFocusActive_ = false;

    Model3DState state_ = Model3DState::Idle;
    Model3DState activeAction_ = Model3DState::Idle;
    double actionStart_ = -10.0;
    double actionUntil_ = -10.0;
    float animTime_ = 0.0f;
    float idleQuietSec_ = 0.0f;
    float wakeTimer_ = 0.0f;
    float yaw_ = -45.0f * (kPi / 180.0f);
    float yawVel_ = 0.0f;

    ContinuousWheelDrive flipDrive_;
    ContinuousWheelDrive twirlDrive_;

    std::array<float, kBlendFields> prevPose_{};
    std::array<float, kBlendFields> prevPrevPose_{};
    std::array<float, kBlendFields> blendDelta_{};
    std::array<float, kBlendFields> blendVel_{};
    bool poseHistInit_ = false;
    BlendState blend_{};
    float lastDt_ = 1.0f / 60.0f;

    float lagVx_ = 0.0f, lagVy_ = 0.0f;
    float tailSwingX_ = 0.0f, tailSwingV_ = 0.0f;
    float hairSwingX_ = 0.0f, hairSwingV_ = 0.0f;
    float armInertiaX_ = 0.0f, armInertiaV_ = 0.0f;
    float lookYaw_ = 0.0f, lookPitch_ = 0.0f;
    AnimPose3D currentPose_{};
};

} // namespace ac
