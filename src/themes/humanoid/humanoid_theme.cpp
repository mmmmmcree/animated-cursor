#include "humanoid_theme.h"

#include "humanoid_props.h"
#include "core/sdf_rig.h"
#include "platform/platform.h"

#include <algorithm>
#include <cmath>
#include <filesystem>

namespace ac {

namespace {

constexpr float kPivotNormX = 0.50f;
constexpr float kPivotNormY = 0.87f;

int roundUp16(float v) {
    int n = static_cast<int>(std::ceil(v));
    return ((n + 15) / 16) * 16;
}

void mixHash(uint64_t& h, uint64_t v) {
    h ^= v;
    h *= 1099511628211ULL;
}

} // namespace

HumanoidTheme::HumanoidTheme(HumanoidSpec spec)
    : spec_(std::move(spec)), chase_(spec_.chaseProfile) {}

ThemeMetadata HumanoidTheme::metadata() const {
    ThemeMetadata m;
    m.id = spec_.id;
    m.displayName = spec_.displayName;
    m.description = spec_.description;
    for (const auto& v : spec_.variants) {
        m.variants.push_back(ThemeVariantInfo{v.name});
    }
    m.accentColor = spec_.accentColor;
    m.supportsCornerStripToggle = spec_.supportsCornerStripToggle;
    return m;
}

void HumanoidTheme::clearAniClips() {
    aniIdleClips_.clear();
    aniIdleClips_.shrink_to_fit();
    aniHappy_ = {};
    aniSmug_ = {};
    aniHelp_ = {};
    aniPeanut_ = {};
    aniShock_ = {};
    aniPetrified_ = {};
    aniPeek_ = {};
    aniLoaded_ = false;
}

void HumanoidTheme::loadAniClips() const {
    aniIdleClips_.clear();
    if (!hasAniSpec_) return;
    auto resolve = [&](const std::string& rel) -> std::filesystem::path {
        if (rel.empty()) return {};
        std::filesystem::path p = pathFromUtf8(rel);
        return p.is_absolute() ? p : (aniSpec_.assetRoot / p);
    };
    auto loadOne = [&](const std::string& rel, const std::string& stripSpec, SpriteClip& dst) {
        dst = {};
        if (rel.empty()) return;
        StripOptions opts = stripCornerBadge_ ? parseStripSpec(stripSpec) : StripOptions{};
        AniLoader::loadAni(resolve(rel), opts, dst, pngDecoder_);
    };
    for (const auto& v : aniSpec_.variants) {
        SpriteClip c;
        loadOne(v.idlePath, stripCornerBadge_ ? aniSpec_.idleStripSpec : "none", c);
        aniIdleClips_.push_back(std::move(c));
    }
    loadOne(aniSpec_.happy.relPath, aniSpec_.happy.stripSpec, aniHappy_);
    loadOne(aniSpec_.smug.relPath, aniSpec_.smug.stripSpec, aniSmug_);
    loadOne(aniSpec_.help.relPath, aniSpec_.help.stripSpec, aniHelp_);
    loadOne(aniSpec_.peanut.relPath, aniSpec_.peanut.stripSpec, aniPeanut_);
    loadOne(aniSpec_.shock.relPath, aniSpec_.shock.stripSpec, aniShock_);
    loadOne(aniSpec_.petrified.relPath, aniSpec_.petrified.stripSpec, aniPetrified_);
    loadOne(aniSpec_.peek.relPath, aniSpec_.peek.stripSpec, aniPeek_);
    aniLoaded_ = true;
}

void HumanoidTheme::ensureVariantLoaded(int idx) const {
    if (stylePacks_.size() != spec_.variants.size()) {
        stylePacks_.assign(spec_.variants.size(), HumanoidStylePack{});
    }
    if (spec_.variants.empty()) return;
    int safeIdx = std::clamp(idx, 0, static_cast<int>(spec_.variants.size()) - 1);
    const auto& vd = spec_.variants[safeIdx];
    std::error_code ec;

    if (vd.isAniVariant) {
        if (!spec_.hasAniFallback) return;
        if (!hasAniSpec_) {
            for (const auto& dir : platform::themeSearchDirs()) {
                std::filesystem::path ini = dir / pathFromUtf8(spec_.assetSubpath) / "theme.ini";
                if (std::filesystem::exists(ini, ec) && std::filesystem::is_regular_file(ini, ec)) {
                    if (AniAnimeTheme::parsePackIni(ini, aniSpec_)) {
                        hasAniSpec_ = true;
                        break;
                    }
                }
            }
        }
        if (hasAniSpec_ && !aniLoaded_) {
            loadAniClips();
        }
        return;
    }

    if (stylePacks_[safeIdx].anyLoaded() || !pngDecoder_ || vd.styleSubdir.empty()) return;
    const auto dirs = platform::themeSearchDirs();
    for (const auto& dir : dirs) {
        std::filesystem::path styleDir = dir / pathFromUtf8(spec_.assetSubpath) / vd.styleSubdir;
        if (std::filesystem::is_directory(styleDir, ec)) {
            if (loadHumanoidPngPack(styleDir, vd.isPixel, pngDecoder_, stylePacks_[safeIdx])) {
                break;
            }
        }
    }
}

void HumanoidTheme::unloadOtherVariants(int keepIdx) {
    for (size_t i = 0; i < stylePacks_.size(); ++i) {
        if (static_cast<int>(i) != keepIdx) {
            stylePacks_[i].clear();
        }
    }
    if (keepIdx >= 0 && keepIdx < static_cast<int>(spec_.variants.size()) &&
        !spec_.variants[keepIdx].isAniVariant) {
        clearAniClips();
    }
}

int HumanoidTheme::loadedVariantCount() const {
    int count = 0;
    for (const auto& p : stylePacks_) {
        if (p.anyLoaded()) ++count;
    }
    if (aniLoaded_) ++count;
    return count;
}

bool HumanoidTheme::initialize(const ThemeRuntimeOptions& opts) {
    pngDecoder_ = opts.pngDecoder;
    int maxVar = std::max(0, static_cast<int>(spec_.variants.size()) - 1);
    variantIndex_ = std::clamp(opts.variantIndex, 0, maxVar);
    scale_ = clampf(opts.scale, 0.30f, 3.0f);
    chaseSpeed_ = clampf(opts.chaseSpeed, 0.40f, 2.50f);
    followMode_ = opts.followMode;
    offset_ = opts.offset;
    stripCornerBadge_ = opts.stripCornerBadge;
    lastDustStepIdx_ = -1;
    lastDustTime_ = -10.0;
    stylePacks_.assign(spec_.variants.size(), HumanoidStylePack{});
    hasAniSpec_ = false;
    clearAniClips();
    ensureVariantLoaded(variantIndex_);
    animator_.reset();
    pixelsDirty_ = true;
    return true;
}

void HumanoidTheme::setVariant(int index) {
    int maxVar = std::max(0, static_cast<int>(spec_.variants.size()) - 1);
    variantIndex_ = std::clamp(index, 0, maxVar);
    ensureVariantLoaded(variantIndex_);
    unloadOtherVariants(variantIndex_);
    animator_.impulseSquash(-3.8f);
    animator_.notifyPoseEvent();
    pixelsDirty_ = true;
}

void HumanoidTheme::setScale(float scale) {
    scale_ = clampf(scale, 0.30f, 3.0f);
    animator_.impulseSquash(2.0f);
    pixelsDirty_ = true;
}

void HumanoidTheme::setChaseSpeed(float speed) {
    chaseSpeed_ = clampf(speed, 0.40f, 2.50f);
    pixelsDirty_ = true;
}

void HumanoidTheme::setStripCornerBadge(bool enabled) {
    if (stripCornerBadge_ == enabled) return;
    stripCornerBadge_ = enabled;
    if (hasAniSpec_ && aniLoaded_) loadAniClips();
    pixelsDirty_ = true;
}

void HumanoidTheme::onMonitorChanged(const RectI& area, float dpiScale, Vec2 cursorPos) {
    float newDpi = std::max(0.5f, dpiScale);
    bool isMonitorSwitch = initializedPos_ &&
        (area.left != monitorRect_.left || area.top != monitorRect_.top ||
         area.right != monitorRect_.right || area.bottom != monitorRect_.bottom ||
         std::abs(newDpi - dpiScale_) > 0.01f);
    monitorRect_ = area;
    dpiScale_ = newDpi;
    cursorPos_ = cursorPos;
    if (isMonitorSwitch) {
        chase_.onMonitorSwitched(area, dpiScale_);
        pixelsDirty_ = true;
        return;
    }
    chase_.reset(cursorPos, area, scale_, dpiScale_, offset_);
    chaseOut_ = chase_.lastOutput();
    animator_.reset();
    initializedPos_ = true;
    pixelsDirty_ = true;
}

int HumanoidTheme::runFrameCount(int variant) const {
    if (variant < 0 || variant >= static_cast<int>(spec_.variants.size())) return 0;
    ensureVariantLoaded(variant);
    return static_cast<int>(stylePacks_[variant].poses[static_cast<size_t>(HumanoidPose::Run)].frames.size());
}

const SpriteClip& HumanoidTheme::aniClipForExpr(HumanoidExpr expr, int variant) const {
    auto fallback = [&]() -> const SpriteClip& {
        if (!aniIdleClips_.empty()) {
            int aniIdx = spec_.variants[std::clamp(variant, 0, static_cast<int>(spec_.variants.size()) - 1)].aniIdleIndex;
            int idx = std::clamp(aniIdx, 0, static_cast<int>(aniIdleClips_.size()) - 1);
            return aniIdleClips_[idx];
        }
        return aniHappy_;
    };
    switch (expr) {
    case HumanoidExpr::Excited:
    case HumanoidExpr::HappyPet:  return !aniHappy_.empty() ? aniHappy_ : fallback();
    case HumanoidExpr::Smug:      return !aniSmug_.empty() ? aniSmug_ : fallback();
    case HumanoidExpr::HoldProp:  return !aniPeanut_.empty() ? aniPeanut_ : fallback();
    case HumanoidExpr::Shock:     return !aniShock_.empty() ? aniShock_ : fallback();
    case HumanoidExpr::Petrified: return !aniPetrified_.empty() ? aniPetrified_ : fallback();
    case HumanoidExpr::Peek:      return !aniPeek_.empty() ? aniPeek_ : fallback();
    default:                      return fallback();
    }
}

void HumanoidTheme::computeTightSize(int& outW, int& outH) const {
    outW = std::clamp(roundUp16(160.0f * scale_), 112, 512);
    outH = std::clamp(roundUp16(192.0f * scale_), 128, 576);
}

uint64_t HumanoidTheme::computeRenderSignature(const HumanoidAnimOutput& ao, float airLift,
                                               float subX, float subY) const {
    uint64_t h = 14695981039346656037ULL;
    mixHash(h, static_cast<uint64_t>(variantIndex_));
    mixHash(h, static_cast<uint64_t>(expr_));
    mixHash(h, static_cast<uint64_t>(ao.curPose));
    mixHash(h, static_cast<uint64_t>(ao.prevPose));
    mixHash(h, static_cast<uint64_t>(ao.runFrameA));
    mixHash(h, static_cast<uint64_t>(ao.runFrameB));
    mixHash(h, static_cast<uint64_t>(std::lround(ao.runFrameBlend * 32.0f)));
    mixHash(h, static_cast<uint64_t>(std::lround(ao.poseCrossfade * 32.0f)));
    mixHash(h, static_cast<uint64_t>(std::lround(ao.scaleX * 200.0f)));
    mixHash(h, static_cast<uint64_t>(std::lround(ao.scaleY * 200.0f)));
    mixHash(h, static_cast<uint64_t>(std::lround(ao.skewX * 200.0f)));
    mixHash(h, static_cast<uint64_t>(std::lround(ao.tiltRad * 200.0f)));
    mixHash(h, static_cast<uint64_t>(std::lround(ao.flipScaleX * 120.0f)));
    mixHash(h, static_cast<uint64_t>(std::lround(ao.turnYawRad * 160.0f)));
    mixHash(h, static_cast<uint64_t>(std::lround(ao.sideBlend * 64.0f)));
    mixHash(h, static_cast<uint64_t>(std::lround(ao.headYawRad * 160.0f)));
    mixHash(h, static_cast<uint64_t>(std::lround(ao.headPitchRad * 160.0f)));
    mixHash(h, static_cast<uint64_t>(std::lround(ao.bodyPitchRad * 160.0f)));
    mixHash(h, static_cast<uint64_t>(std::lround(ao.depthScale * 200.0f)));
    mixHash(h, static_cast<uint64_t>(std::lround((airLift + ao.breathOffset) * 16.0f)));
    mixHash(h, static_cast<uint64_t>(std::lround(spinAngle_ * 200.0f)));
    mixHash(h, static_cast<uint64_t>(std::lround(shiverOffset_ * 16.0f)));
    mixHash(h, static_cast<uint64_t>(std::lround(ao.desaturate * 32.0f)));
    mixHash(h, static_cast<uint64_t>(std::lround(subX * 32.0f * dpiScale_)));
    mixHash(h, static_cast<uint64_t>(std::lround(subY * 32.0f * dpiScale_)));
    mixHash(h, static_cast<uint64_t>(std::lround(sleepBubbleSize_ * 8.0f)));
    mixHash(h, static_cast<uint64_t>(std::lround(wakuBubbleAmount_ * 32.0f)));
    mixHash(h, static_cast<uint64_t>(particles_.hasAlive() ? 1 : 0));
    if (particles_.hasAlive() || expr_ == HumanoidExpr::Sleep || expr_ == HumanoidExpr::HappyPet) {
        mixHash(h, static_cast<uint64_t>(std::lround(animTime_ * 30.0f)));
    }
    return h;
}

void HumanoidTheme::update(const InputSnapshot& input, double dtRaw) {
    float dt = clampf(static_cast<float>(dtRaw), 0.001f, 0.05f);
    animTime_ += dt;
    dpiScale_ = std::max(0.5f, input.dpiScale);
    monitorRect_ = input.monitorRect;
    cursorPos_ = input.cursorPos;
    quietSec_ = static_cast<float>(input.quietSeconds);

    if (!initializedPos_) onMonitorChanged(monitorRect_, dpiScale_, cursorPos_);

    bool moved = (input.speed > 55.0f * dpiScale_ || length2(input.delta) > 4.5f * dpiScale_);
    bool sleepingLocked = (expr_ == HumanoidExpr::Sleep && !moved && !input.dragging &&
                           animTime_ >= excitedUntil_ && animTime_ >= smugUntil_ &&
                           animTime_ >= shockUntil_ && animTime_ >= petUntil_);
    bool shockLocked = (animTime_ < shockUntil_);

    ChaseInput cin{};
    cin.cursorPos = cursorPos_;
    cin.cursorDelta = input.delta;
    cin.cursorSpeed = input.speed;
    cin.quietSeconds = input.quietSeconds;
    cin.monitorRect = monitorRect_;
    cin.scale = scale_;
    cin.dpiScale = dpiScale_;
    cin.speedScale = chaseSpeed_;
    cin.userOffset = offset_;
    cin.movementLocked = (sleepingLocked || shockLocked);
    cin.dragging = input.dragging;
    cin.directFollow = (followMode_ == FollowMode::Direct);
    cin.allowPounce = (!shockLocked && expr_ != HumanoidExpr::Petrified);
    chaseOut_ = chase_.step(cin, dt);

    // Subtle tactile ground-contact dust puffs (launch, land, skid, fast sprint footplants).
    const ColorF dustCol{
        lerpf(0.92f, spec_.accentColor.r, 0.12f),
        lerpf(0.90f, spec_.accentColor.g, 0.12f),
        lerpf(0.96f, spec_.accentColor.b, 0.12f),
        0.32f
    };
    const float faceSign = (chaseOut_.facingDirSmooth >= 0.0f) ? 1.0f : -1.0f;
    if (chaseOut_.justLaunchedAir) {
        particles_.spawnSmokePuff({-faceSign * 7.0f * scale_, -2.0f * scale_},
                                  {-faceSign * 38.0f * scale_, -12.0f * scale_}, 5.2f * scale_, dustCol);
        particles_.spawnSmokePuff({-faceSign * 2.0f * scale_, -1.0f * scale_},
                                  {-faceSign * 24.0f * scale_, -18.0f * scale_}, 4.2f * scale_, dustCol);
    }
    if (chaseOut_.justLanded) {
        particles_.spawnSmokePuff({-10.0f * scale_, -1.5f * scale_},
                                  {-34.0f * scale_, -12.0f * scale_}, 5.4f * scale_, dustCol);
        particles_.spawnSmokePuff({10.0f * scale_, -1.5f * scale_},
                                  {34.0f * scale_, -12.0f * scale_}, 5.4f * scale_, dustCol);
    }
    if (chaseOut_.justSkidded) {
        particles_.spawnSmokePuff({faceSign * 8.0f * scale_, -2.0f * scale_},
                                  {faceSign * 42.0f * scale_, -10.0f * scale_}, 5.6f * scale_, dustCol);
        particles_.spawnSmokePuff({faceSign * 14.0f * scale_, -1.0f * scale_},
                                  {faceSign * 28.0f * scale_, -16.0f * scale_}, 4.0f * scale_, dustCol);
    }
    if (chaseOut_.state == ChaseState::AccelerateRun && chaseOut_.speedNorm > 0.72f) {
        int stepIdx = static_cast<int>(std::floor(chaseOut_.stridePhase / kPi));
        if (stepIdx != lastDustStepIdx_ && animTime_ - lastDustTime_ >= 0.14) {
            particles_.spawnSmokePuff({-faceSign * 8.0f * scale_, -1.5f * scale_},
                                      {-faceSign * 22.0f * scale_, -10.0f * scale_}, 3.6f * scale_, dustCol);
            lastDustStepIdx_ = stepIdx;
            lastDustTime_ = animTime_;
        }
    } else if (chaseOut_.state == ChaseState::Idle) {
        lastDustStepIdx_ = -1;
    }

    double nowMs = animTime_ * 1000.0;
    if (gesture_.add(cursorPos_, nowMs)) {
        auto gr = gesture_.read(nowMs);
        if (gr.kind == GestureKind::HardShake && animTime_ >= gestureCooldown_) {
            shockUntil_ = animTime_ + 1.65;
            gestureCooldown_ = animTime_ + 1.95;
            animator_.impulseSquash(-4.5f);
            animator_.notifyPoseEvent();
        } else if (gr.kind == GestureKind::SoftPet && animTime_ >= gestureCooldown_) {
            petUntil_ = animTime_ + 1.9;
            gestureCooldown_ = animTime_ + 2.0;
            animator_.impulseSquash(3.2f);
            animator_.notifyPoseEvent();
        }
    }
    if (input.shakeTriggered) {
        shockUntil_ = animTime_ + 1.65;
        animator_.impulseSquash(-4.5f);
        animator_.notifyPoseEvent();
    }
    if (input.wheelDelta != 0) {
        scrollSpinStart_ = animTime_;
        excitedUntil_ = std::max(excitedUntil_, animTime_ + 0.72);
        animator_.impulseSquash(4.2f);
        animator_.notifyPoseEvent();
        if (spec_.hasAnyaFx) {
            particles_.spawnMiniPeanut({-22.0f * scale_, -56.0f * scale_}, {-44.0f * scale_, -98.0f * scale_}, 7.2f * scale_);
            particles_.spawnMiniPeanut({22.0f * scale_, -56.0f * scale_}, {46.0f * scale_, -90.0f * scale_}, 6.6f * scale_);
        }
    }
    if (input.leftClicked) {
        excitedUntil_ = animTime_ + 1.05;
        animator_.impulseSquash(-4.2f);
        animator_.notifyPoseEvent();
        if (spec_.hasAnyaFx && input.clickCombo >= 2) {
            wakuBubbleUntil_ = animTime_ + 1.15;
        }
        particles_.burstSparkles({-24.0f * scale_, -86.0f * scale_}, 2, 48.0f * scale_, 6.4f * scale_, spec_.sparkleColor);
        particles_.burstSparkles({24.0f * scale_, -86.0f * scale_}, 2, 48.0f * scale_, 6.4f * scale_, spec_.sparkleColor);
    }
    if (input.rightClicked || input.middleClicked) {
        smugUntil_ = animTime_ + 1.35;
        animator_.impulseSquash(2.8f);
        animator_.notifyPoseEvent();
    }

    if (spec_.hasAnyaFx && input.quietSeconds >= 2.2 && input.quietSeconds < 4.5 &&
        animTime_ >= nextIdleMicroAct_ && animTime_ >= excitedUntil_ &&
        animTime_ >= smugUntil_ && animTime_ >= shockUntil_ && !input.dragging) {
        smugUntil_ = animTime_ + 1.15;
        nextIdleMicroAct_ = animTime_ + 6.5;
    }

    if (animTime_ - scrollSpinStart_ < 0.56) {
        float u = static_cast<float>((animTime_ - scrollSpinStart_) / 0.56);
        spinAngle_ = smoothstep(0.0f, 1.0f, u) * kTau;
    } else {
        spinAngle_ = 0.0f;
    }

    HumanoidExpr prevExpr = expr_;
    if (input.dragging) expr_ = HumanoidExpr::HoldProp;
    else if (animTime_ < shockUntil_) expr_ = HumanoidExpr::Shock;
    else if (animTime_ < petUntil_) expr_ = HumanoidExpr::HappyPet;
    else if (animTime_ < excitedUntil_) expr_ = HumanoidExpr::Excited;
    else if (animTime_ < smugUntil_) expr_ = HumanoidExpr::Smug;
    else if (chaseOut_.atHome && input.quietSeconds >= 6.0) expr_ = HumanoidExpr::Sleep;
    else if (spec_.hasAnyaFx && chaseOut_.atHome && input.quietSeconds >= 4.4) expr_ = HumanoidExpr::Drowsy;
    else if (spec_.hasAnyaFx && input.semanticCursor == CursorSemantic::Wait) expr_ = HumanoidExpr::Petrified;
    else if (input.semanticCursor == CursorSemantic::No) expr_ = HumanoidExpr::Shock;
    else if (input.semanticCursor == CursorSemantic::Hand) expr_ = HumanoidExpr::Excited;
    else if (spec_.hasAnyaFx && input.semanticCursor == CursorSemantic::IBeam) expr_ = HumanoidExpr::Peek;
    else if (spec_.hasAnyaFx && input.semanticCursor == CursorSemantic::AppStarting && input.quietSeconds < 2.0) expr_ = HumanoidExpr::Smug;
    else if (spec_.hasAnyaFx && input.semanticCursor == CursorSemantic::Cross) expr_ = HumanoidExpr::HoldProp;
    else expr_ = HumanoidExpr::Normal;

    if (expr_ != prevExpr) animator_.impulseSquash(-2.4f);

    wakuBubbleAmount_ = spec_.hasAnyaFx
        ? lerpf(wakuBubbleAmount_, (animTime_ < wakuBubbleUntil_) ? 1.0f : 0.0f, expSmoothing(16.0f, dt))
        : 0.0f;
    shiverOffset_ = (expr_ == HumanoidExpr::Shock || expr_ == HumanoidExpr::Petrified)
        ? std::sin(animTime_ * 52.0f) * 2.0f * scale_ : 0.0f;
    sleepBubbleSize_ = (spec_.hasAnyaFx && expr_ == HumanoidExpr::Sleep)
        ? (4.8f + 4.2f * (0.5f + 0.5f * std::sin(animTime_ * 2.2f))) * scale_
        : lerpf(sleepBubbleSize_, 0.0f, expSmoothing(14.0f, dt));

    if (spec_.hasAnyaFx && expr_ == HumanoidExpr::HoldProp && animTime_ >= nextCrumbTime_) {
        particles_.spawnPeanutCrumbs({0.0f, -18.0f * scale_}, 2, 54.0f * scale_, 2.8f * scale_);
        nextCrumbTime_ = animTime_ + 0.36;
    }
    if (input.semanticCursor == CursorSemantic::Hand && animTime_ >= nextSparkleTime_) {
        particles_.burstSparkles({24.0f * scale_, -84.0f * scale_}, 1, 38.0f * scale_, 6.0f * scale_, spec_.sparkleColor);
        nextSparkleTime_ = animTime_ + 0.6;
    }

    const auto& vd = spec_.variants[std::clamp(variantIndex_, 0, static_cast<int>(spec_.variants.size()) - 1)];
    const auto& pack = stylePacks_[std::clamp(variantIndex_, 0, static_cast<int>(stylePacks_.size()) - 1)];
    float lookDenom = std::max(40.0f, 180.0f * scale_ * dpiScale_);
    Vec2 lookRelNorm{
        clampf((cursorPos_.x - chaseOut_.position.x) / lookDenom, -1.0f, 1.0f),
        clampf((cursorPos_.y - (chaseOut_.position.y - 46.0f * scale_ * dpiScale_)) / lookDenom, -1.0f, 1.0f)
    };
    HumanoidAnimOutput ao = animator_.step(chaseOut_, expr_, pack, vd.isPixel, spec_.hasAnyaFx,
                                           scale_, animTime_, quietSec_, dt, lookRelNorm, chaseSpeed_);

    if (input.dragging) {
        bool wasDragging = propDragging_;
        propActive_ = true;
        propDragging_ = true;
        Vec2 prev = propPos_;
        propPos_ = computeDragPropPos(input.cursorPos, monitorRect_, scale_, dpiScale_, 26.0f, &propFlipX_, &propFlipY_);
        propVel_ = wasDragging ? lerp2(propVel_, (propPos_ - prev) / std::max(0.004f, dt), 0.36f) : Vec2{};
        propRot_ = std::fmod(propRot_ + dt * 2.8f, kTau);
        propAlpha_ = 1.0f;
    } else if (propDragging_) {
        propDragging_ = false;
        propReleaseTime_ = animTime_;
    } else if (propActive_) {
        double elapsed = animTime_ - propReleaseTime_;
        if (elapsed > 0.9) propActive_ = false;
        else {
            propVel_.y += 480.0f * dpiScale_ * dt;
            propVel_ *= std::exp(-2.6f * dt);
            propPos_ += propVel_ * dt;
            propAlpha_ = 1.0f - smoothstep(0.42f, 0.9f, static_cast<float>(elapsed));
        }
    }

    particles_.update(dt);

    int w = 0, h = 0;
    computeTightSize(w, h);
    float idealLeft = chaseOut_.position.x - w * kPivotNormX * dpiScale_;
    float idealTop = chaseOut_.position.y - h * kPivotNormY * dpiScale_;
    float subX = (idealLeft - std::floor(idealLeft)) / dpiScale_;
    float subY = (idealTop - std::floor(idealTop)) / dpiScale_;
    float airLift = (chaseOut_.state == ChaseState::PounceAir) ? chaseOut_.airHeight : ao.hopLift;
    uint64_t sig = computeRenderSignature(ao, airLift + ao.flipHopDip, subX, subY);
    if (sig != lastRenderSig_ || vd.isAniVariant) {
        pixelsDirty_ = true;
        lastRenderSig_ = sig;
    } else {
        pixelsDirty_ = false;
    }
}

double HumanoidTheme::recommendedHz(int maxFps) const {
    if (propActive_ || particles_.hasAlive() || spinAngle_ > 0.001f || !animator_.isSettled()) {
        return static_cast<double>(maxFps);
    }
    if (expr_ == HumanoidExpr::Sleep) {
        return std::max(12.0, static_cast<double>(maxFps) / 6.0);
    }
    return std::max(30.0, static_cast<double>(maxFps) / 2.0);
}

LayerRequest HumanoidTheme::characterLayerRequest() const {
    LayerRequest req{};
    req.visible = initializedPos_;
    computeTightSize(req.width, req.height);
    float idealLeft = chaseOut_.position.x - req.width * kPivotNormX * dpiScale_;
    float idealTop = chaseOut_.position.y - req.height * kPivotNormY * dpiScale_;
    req.screenX = static_cast<int>(std::floor(idealLeft));
    req.screenY = static_cast<int>(std::floor(idealTop));
    req.subpixelX = (idealLeft - req.screenX) / dpiScale_;
    req.subpixelY = (idealTop - req.screenY) / dpiScale_;
    req.alpha = 255;
    req.pixelsDirty = pixelsDirty_;
    return req;
}

const HumanoidMipSprite* HumanoidTheme::samplePoseSprite(const HumanoidStylePack& pack, HumanoidPose pose,
                                                         int runFrameIdx, HumanoidPose& outActualPose) const {
    auto tryPose = [&](HumanoidPose slot, int fIdx) -> const HumanoidMipSprite* {
        const auto& clip = pack.poses[static_cast<size_t>(slot)];
        if (clip.frames.empty()) return nullptr;
        int idx = std::clamp(fIdx, 0, static_cast<int>(clip.frames.size()) - 1);
        if (clip.frames[idx].valid()) {
            outActualPose = slot;
            return &clip.frames[idx];
        }
        return nullptr;
    };

    if (auto* p = tryPose(pose, (pose == HumanoidPose::Run) ? runFrameIdx : 0)) return p;
    if (pose == HumanoidPose::Pounce) {
        if (auto* p = tryPose(HumanoidPose::Run, runFrameIdx)) return p;
        if (auto* p = tryPose(HumanoidPose::Action, 0)) return p;
    }
    if (pose == HumanoidPose::Smug || pose == HumanoidPose::HoldProp) {
        if (auto* p = tryPose(HumanoidPose::Action, 0)) return p;
    }
    if (auto* p = tryPose(HumanoidPose::Idle, 0)) return p;
    outActualPose = HumanoidPose::Idle;
    return nullptr;
}

void HumanoidTheme::drawSpriteAt(Canvas2D& canvas, const HumanoidMipSprite& spr, float targetH,
                                 bool isPixel, float alpha, float desat,
                                 const SpriteRowWarp* rowWarps, int warpCount,
                                 const SpriteVolumetricParams& vol, float dpiScale) const {
    if (alpha <= 0.002f) return;
    const float ds = targetH / spr.contentH;
    const float dstOverSrc = ds * dpiScale;
    const auto& lvl = spr.mips.selectForScale(dstOverSrc);

    SpriteBlitOptions opts{};
    opts.alpha = alpha;
    opts.filter = isPixel ? SpriteFilterMode::SharpBilinear : SpriteFilterMode::Bilinear;
    opts.desaturate = desat;
    opts.rowWarps = isPixel ? nullptr : rowWarps;
    opts.rowWarpCount = isPixel ? 0 : warpCount;
    opts.volumetric = vol;
    opts.volumetric.surface = &spr.surface;
    opts.volumetric.parallaxStrength = isPixel ? 0.38f : 1.0f;
    opts.volumetric.shadeStrength = isPixel ? 0.22f : 1.0f;
    opts.volumetric.rimStrength = isPixel ? 0.28f : 1.0f;

    RectF dst{-spr.pivotX * ds, -spr.pivotY * ds,
              (spr.mips.levels[0].width - spr.pivotX) * ds,
              (spr.mips.levels[0].height - spr.pivotY) * ds};
    canvas.drawPbgraBlit(lvl.pbgra.data(), lvl.width, lvl.height, dst, opts);
}

void HumanoidTheme::drawFallbackBadge(Canvas2D& canvas, Vec2 pivot, float s) const {
    canvas.fillCircle({pivot.x, pivot.y - 42.0f * s}, 28.0f * s, stickerWhite());
    canvas.fillCircle({pivot.x, pivot.y - 42.0f * s}, 24.0f * s, spec_.accentColor);
    canvas.strokeCircle({pivot.x, pivot.y - 42.0f * s}, 24.0f * s, 2.0f * s, spec_.inkColor);
    canvas.fillCircle({pivot.x - 8.0f * s, pivot.y - 44.0f * s}, 3.6f * s, ColorF{1, 1, 1, 1});
    canvas.fillCircle({pivot.x + 8.0f * s, pivot.y - 44.0f * s}, 3.6f * s, ColorF{1, 1, 1, 1});
}

void HumanoidTheme::renderAniVariant(Canvas2D& canvas, Vec2 pivot, int variant, float dpiScale) const {
    const SpriteClip& clip = aniClipForExpr(expr_, variant);
    const SpriteFrame* frame = clip.sampleAt(animTime_);
    if (!frame || frame->pbgra.empty()) {
        drawFallbackBadge(canvas, pivot, scale_);
        return;
    }
    const auto& ao = animator_.lastOutput();
    canvas.setTransform(Mat2D::scale(dpiScale, dpiScale));
    canvas.fillSoftShadowEllipse({pivot.x, pivot.y + 1.5f * scale_},
                                 24.0f * scale_ * chaseOut_.shadowScale,
                                 5.5f * scale_ * chaseOut_.shadowScale,
                                 ColorF{0.12f, 0.12f, 0.20f, 0.22f * chaseOut_.shadowAlpha});
    float targetH = 82.0f * scale_;
    float ds = targetH / static_cast<float>(std::max(1, frame->height));
    float dw = frame->width * ds;
    float airLift = (chaseOut_.state == ChaseState::PounceAir) ? chaseOut_.airHeight : ao.hopLift;

    canvas.pushTransform();
    canvas.concatTransform(Mat2D::translate(pivot.x + shiverOffset_, pivot.y - airLift + ao.breathOffset));
    canvas.concatTransform(Mat2D::rotate(ao.tiltRad + spinAngle_));
    canvas.concatTransform(Mat2D::scale(ao.scaleX * ao.flipScaleX, ao.scaleY));
    SpriteBlitOptions opts{};
    opts.alpha = 1.0f;
    opts.filter = SpriteFilterMode::SharpBilinear;
    opts.desaturate = ao.desaturate;
    canvas.drawPbgraBlit(frame->pbgra.data(), frame->width, frame->height,
                         RectF{-dw * 0.5f, -targetH, dw * 0.5f, 0.0f}, opts);
    canvas.popTransform();
}

void HumanoidTheme::renderHumanoid(Canvas2D& canvas, Vec2 pivot, HumanoidExpr expr, int variant,
                                   const HumanoidAnimOutput& ao, float airLift, float shScale, float shAlpha,
                                   float timeSec, float dpiScale) const {
    const int safeVar = std::clamp(variant, 0, static_cast<int>(spec_.variants.size()) - 1);
    ensureVariantLoaded(safeVar);
    const auto& vd = spec_.variants[safeVar];
    if (vd.isAniVariant && hasAniSpec_) {
        renderAniVariant(canvas, pivot, safeVar, dpiScale);
        return;
    }

    const float s = scale_;
    canvas.setTransform(Mat2D::scale(dpiScale, dpiScale));

    // 2-layer light-offset volumetric ground shadow (penumbra + tight shoe-contact umbra).
    const float groundAo = clampf(1.0f - airLift / std::max(1.0f, 18.0f * s), 0.0f, 1.0f);
    const float umbraFade = clampf(1.0f - airLift / std::max(1.0f, 22.0f * s), 0.0f, 1.0f);
    canvas.fillSoftShadowEllipse({pivot.x + 2.2f * s + airLift * 0.24f, pivot.y + 1.6f * s},
                                 26.0f * s * shScale * (1.0f + 0.08f * std::abs(ao.skewX * 3.0f)),
                                 6.0f * s * shScale,
                                 ColorF{0.12f, 0.12f, 0.20f, 0.18f * shAlpha});
    canvas.fillSoftShadowEllipse({pivot.x + 0.8f * s, pivot.y + 1.2f * s},
                                 14.5f * s * shScale,
                                 3.2f * s * shScale,
                                 ColorF{0.10f, 0.10f, 0.18f, 0.20f * shAlpha * umbraFade});

    // Pick style pack (fallback across packs if a style directory is missing).
    const HumanoidStylePack* pack = &stylePacks_[safeVar];
    bool isPixel = vd.isPixel;
    if (!pack->poses[static_cast<size_t>(HumanoidPose::Idle)].valid()) {
        for (size_t i = 0; i < stylePacks_.size(); ++i) {
            if (stylePacks_[i].poses[static_cast<size_t>(HumanoidPose::Idle)].valid()) {
                pack = &stylePacks_[i];
                isPixel = spec_.variants[i].isPixel;
                break;
            }
        }
    }

    HumanoidPose actualCur = HumanoidPose::Idle;
    const HumanoidMipSprite* sprA = samplePoseSprite(*pack, ao.curPose, ao.runFrameA, actualCur);
    if (!sprA) {
        drawFallbackBadge(canvas, pivot, s);
        return;
    }

    auto poseHeight = [&](HumanoidPose p) -> float {
        float h = vd.baseHeightDip;
        if (p == HumanoidPose::Sleep) h *= 0.88f;
        return h * s;
    };
    const float targetH = poseHeight(actualCur);

    // Base foot-pivot-anchored transform: feet stay grounded on the contact shadow!
    canvas.pushTransform();
    canvas.concatTransform(Mat2D::translate(pivot.x + shiverOffset_, pivot.y - airLift - ao.flipHopDip + ao.breathOffset));
    canvas.concatTransform(Mat2D::rotate(ao.tiltRad + spinAngle_));
    canvas.concatTransform(Mat2D::skewX(ao.skewX));

    const SpriteRowWarp* warps = ao.useRowWarp ? ao.rowWarps.data() : nullptr;
    const int warpCount = ao.useRowWarp ? static_cast<int>(ao.rowWarps.size()) : 0;

    SpriteVolumetricParams baseVol{};
    baseVol.neckV = 0.54f;
    baseVol.groundAo = groundAo;
    baseVol.rimColor = ColorF{
        lerpf(1.0f, spec_.accentColor.r, 0.25f),
        lerpf(1.0f, spec_.accentColor.g, 0.25f),
        lerpf(1.0f, spec_.accentColor.b, 0.25f),
        1.0f
    };

    auto drawLayered = [&](const HumanoidMipSprite& spr, float hDip, float alpha, float localSx,
                           const SpriteVolumetricParams& vol) {
        if (alpha <= 0.002f) return;
        canvas.pushTransform();
        canvas.concatTransform(Mat2D::scale(ao.scaleX * ao.depthScale * localSx, ao.scaleY * ao.depthScale));
        drawSpriteAt(canvas, spr, hDip, isPixel, alpha, ao.desaturate, warps, warpCount, vol, dpiScale);
        canvas.popTransform();
    };

    auto isDirPose = [](HumanoidPose p) {
        return p == HumanoidPose::Run || p == HumanoidPose::Pounce;
    };

    // Single-pass 100% opaque volumetric rendering (zero mid-turn double-ghosting or alpha washout!).
    if (isDirPose(ao.curPose)) {
        if (!ao.useSideView) {
            HumanoidPose frontActual = HumanoidPose::Idle;
            const HumanoidMipSprite* sprFront = samplePoseSprite(*pack, HumanoidPose::Idle, 0, frontActual);
            if (!sprFront) sprFront = samplePoseSprite(*pack, HumanoidPose::Action, 0, frontActual);
            if (sprFront) {
                SpriteVolumetricParams fVol = baseVol;
                fVol.flipSignX = 1.0f;
                fVol.headYawRad = clampf(ao.turnYawRad * 1.25f, -0.72f, 0.72f);
                fVol.bodyYawRad = clampf(ao.turnYawRad * 0.85f, -0.58f, 0.58f);
                fVol.headPitchRad = ao.headPitchRad;
                fVol.bodyPitchRad = ao.bodyPitchRad;
                float frontSx = std::max(0.90f, std::cos(ao.turnYawRad * 0.45f));
                canvas.pushTransform();
                canvas.concatTransform(Mat2D::rotate(ao.turnYawRad * 0.07f));
                drawLayered(*sprFront, poseHeight(frontActual), 1.0f, frontSx, fVol);
                canvas.popTransform();
            }
        } else {
            float sideSign = (ao.sideSign >= 0.0f) ? 1.0f : -1.0f;
            float sideSx = (0.88f + 0.12f * smoothstep(0.46f, 1.35f, std::abs(ao.turnYawRad))) * sideSign;
            float resYaw = clampf((ao.turnYawRad - sideSign * 1.08f) * 0.65f, -0.55f, 0.55f);
            SpriteVolumetricParams sVol = baseVol;
            sVol.flipSignX = sideSign;
            sVol.headYawRad = resYaw;
            sVol.bodyYawRad = resYaw * 0.72f;
            sVol.headPitchRad = ao.headPitchRad;
            sVol.bodyPitchRad = ao.bodyPitchRad;
            drawLayered(*sprA, targetH, 1.0f, sideSx, sVol);
        }
    } else {
        SpriteVolumetricParams fVol = baseVol;
        fVol.flipSignX = 1.0f;
        fVol.headYawRad = ao.headYawRad;
        fVol.bodyYawRad = ao.bodyYawRad;
        fVol.headPitchRad = ao.headPitchRad;
        fVol.bodyPitchRad = ao.bodyPitchRad;
        float frontSx = std::max(0.90f, std::cos(ao.bodyYawRad * 0.35f));
        drawLayered(*sprA, targetH, 1.0f, frontSx, fVol);
    }

    canvas.popTransform();

    if (expr == HumanoidExpr::Sleep) {
        drawStickerZzz(canvas, {pivot.x + 14.0f * s, pivot.y - airLift + ao.breathOffset - targetH * 0.94f},
                       timeSec * 0.35f, 1.0f, spec_.accentColor, s);
        if (spec_.hasAnyaFx && sleepBubbleSize_ > 1.0f) {
            Vec2 bub{pivot.x + 10.0f * s, pivot.y - airLift + ao.breathOffset - targetH * 0.42f};
            canvas.fillCircle(bub, sleepBubbleSize_, ColorF{0.78f, 0.94f, 1.0f, 0.55f});
            canvas.strokeCircle(bub, sleepBubbleSize_, 1.2f * s, ColorF{0.92f, 0.98f, 1.0f, 0.85f});
        }
    }
    if (expr == HumanoidExpr::HappyPet) {
        drawStickerHearts(canvas, {pivot.x, pivot.y - airLift + ao.breathOffset - targetH * 0.96f},
                          timeSec * 0.45f, 1.0f, spec_.accentColor, s);
    }
    if (spec_.hasAnyaFx && wakuBubbleAmount_ > 0.05f) {
        drawSpeechBubble(canvas, {pivot.x, pivot.y - airLift - targetH * 0.92f}, 1.0f,
                         "WAKU!", wakuBubbleAmount_, 0.6f, static_cast<int>(timeSec * 6.0f), 0.0f, s * 0.72f);
    }

    canvas.pushTransform();
    canvas.concatTransform(Mat2D::translate(pivot.x, pivot.y));
    particles_.render(canvas);
    canvas.popTransform();
}

void HumanoidTheme::renderCharacter(Canvas2D& canvas, float dpiScale) {
    int w = 0, h = 0;
    computeTightSize(w, h);
    float idealLeft = chaseOut_.position.x - w * kPivotNormX * dpiScale;
    float idealTop = chaseOut_.position.y - h * kPivotNormY * dpiScale;
    float subX = (idealLeft - std::floor(idealLeft)) / dpiScale;
    float subY = (idealTop - std::floor(idealTop)) / dpiScale;
    Vec2 pivot{w * kPivotNormX + subX, h * kPivotNormY + subY};

    const auto& ao = animator_.lastOutput();
    float airLift = (chaseOut_.state == ChaseState::PounceAir) ? chaseOut_.airHeight : ao.hopLift;
    renderHumanoid(canvas, pivot, expr_, variantIndex_, ao, airLift,
                   chaseOut_.shadowScale, chaseOut_.shadowAlpha, animTime_, dpiScale);
}

bool HumanoidTheme::buildGpuScene(gpu::GpuFrameScene& outScene, float dpiScale) {
    outScene.clear();
    if (!initializedPos_ || spec_.variants.empty()) return false;
    const int safeVar = std::clamp(variantIndex_, 0, static_cast<int>(spec_.variants.size()) - 1);
    const auto& vd = spec_.variants[safeVar];
    if (vd.isAniVariant) return false;
    // Complex vector overlays (Sleep Zzz/bubble, HappyPet hearts, WAKU bubble) use CPU Canvas2D fallback.
    if (expr_ == HumanoidExpr::Sleep || expr_ == HumanoidExpr::HappyPet ||
        (spec_.hasAnyaFx && wakuBubbleAmount_ > 0.05f)) {
        return false;
    }

    ensureVariantLoaded(safeVar);
    const HumanoidStylePack& pack = stylePacks_[safeVar];
    const auto& ao = animator_.lastOutput();
    HumanoidPose actualCur = HumanoidPose::Idle;
    const HumanoidMipSprite* sprA = samplePoseSprite(pack, ao.curPose, ao.runFrameA, actualCur);
    if (!sprA || sprA->colorTexId == 0 || sprA->surfaceTexId == 0) return false;

    int w = 0, h = 0;
    computeTightSize(w, h);
    float idealLeft = chaseOut_.position.x - w * kPivotNormX * dpiScale;
    float idealTop = chaseOut_.position.y - h * kPivotNormY * dpiScale;
    float subX = (idealLeft - std::floor(idealLeft)) / dpiScale;
    float subY = (idealTop - std::floor(idealTop)) / dpiScale;
    Vec2 pivot{w * kPivotNormX + subX, h * kPivotNormY + subY};

    const float s = scale_;
    const float airLift = (chaseOut_.state == ChaseState::PounceAir) ? chaseOut_.airHeight : ao.hopLift;
    const float shScale = chaseOut_.shadowScale;
    const float shAlpha = chaseOut_.shadowAlpha;
    const float groundAo = clampf(1.0f - airLift / std::max(1.0f, 18.0f * s), 0.0f, 1.0f);
    const float umbraFade = clampf(1.0f - airLift / std::max(1.0f, 22.0f * s), 0.0f, 1.0f);

    outScene.widthPx = std::max(1, static_cast<int>(std::ceil(w * dpiScale)));
    outScene.heightPx = std::max(1, static_cast<int>(std::ceil(h * dpiScale)));
    outScene.globalAlpha = 255;
    outScene.hasVolumetricScene = true;

    // 2-layer light-offset ground shadow (physical px).
    outScene.shadows.push_back(gpu::GpuSoftShadowCmd{
        (pivot.x + 2.2f * s + airLift * 0.24f) * dpiScale,
        (pivot.y + 1.6f * s) * dpiScale,
        26.0f * s * shScale * (1.0f + 0.08f * std::abs(ao.skewX * 3.0f)) * dpiScale,
        6.0f * s * shScale * dpiScale,
        0.12f, 0.12f, 0.20f, 0.18f * shAlpha
    });
    outScene.shadows.push_back(gpu::GpuSoftShadowCmd{
        (pivot.x + 0.8f * s) * dpiScale,
        (pivot.y + 1.2f * s) * dpiScale,
        14.5f * s * shScale * dpiScale,
        3.2f * s * shScale * dpiScale,
        0.10f, 0.10f, 0.18f, 0.20f * shAlpha * umbraFade
    });

    auto poseHeight = [&](HumanoidPose p) -> float {
        float hh = vd.baseHeightDip;
        if (p == HumanoidPose::Sleep) hh *= 0.88f;
        return hh * s;
    };
    auto isDirPose = [](HumanoidPose p) {
        return p == HumanoidPose::Run || p == HumanoidPose::Pounce;
    };

    Mat2D xf = Mat2D::scale(dpiScale, dpiScale);
    xf = Mat2D::multiply(xf, Mat2D::translate(pivot.x + shiverOffset_, pivot.y - airLift - ao.flipHopDip + ao.breathOffset));
    xf = Mat2D::multiply(xf, Mat2D::rotate(ao.tiltRad + spinAngle_));
    xf = Mat2D::multiply(xf, Mat2D::skewX(ao.skewX));

    const HumanoidMipSprite* drawSpr = sprA;
    float drawH = poseHeight(actualCur);
    float localSx = 1.0f;
    float flipSignX = 1.0f;
    float headYaw = ao.headYawRad;
    float bodyYaw = ao.bodyYawRad;

    if (isDirPose(ao.curPose)) {
        if (!ao.useSideView) {
            HumanoidPose frontActual = HumanoidPose::Idle;
            const HumanoidMipSprite* sprFront = samplePoseSprite(pack, HumanoidPose::Idle, 0, frontActual);
            if (!sprFront) sprFront = samplePoseSprite(pack, HumanoidPose::Action, 0, frontActual);
            if (sprFront && sprFront->colorTexId != 0 && sprFront->surfaceTexId != 0) {
                drawSpr = sprFront;
                drawH = poseHeight(frontActual);
            }
            flipSignX = 1.0f;
            headYaw = clampf(ao.turnYawRad * 1.25f, -0.72f, 0.72f);
            bodyYaw = clampf(ao.turnYawRad * 0.85f, -0.58f, 0.58f);
            localSx = std::max(0.90f, std::cos(ao.turnYawRad * 0.45f));
            xf = Mat2D::multiply(xf, Mat2D::rotate(ao.turnYawRad * 0.07f));
        } else {
            flipSignX = (ao.sideSign >= 0.0f) ? 1.0f : -1.0f;
            localSx = (0.88f + 0.12f * smoothstep(0.46f, 1.35f, std::abs(ao.turnYawRad))) * flipSignX;
            float resYaw = clampf((ao.turnYawRad - flipSignX * 1.08f) * 0.65f, -0.55f, 0.55f);
            headYaw = resYaw;
            bodyYaw = resYaw * 0.72f;
        }
    } else {
        localSx = std::max(0.90f, std::cos(ao.bodyYawRad * 0.35f));
    }

    xf = Mat2D::multiply(xf, Mat2D::scale(ao.scaleX * ao.depthScale * localSx, ao.scaleY * ao.depthScale));

    const auto& baseLvl = drawSpr->mips.levels[0];
    const float ds = drawH / drawSpr->contentH;
    const float dstW = static_cast<float>(baseLvl.width) * ds;
    const float dstH = static_cast<float>(baseLvl.height) * ds;
    const float effScale = std::max(0.001f, std::max(std::hypot(xf.a, xf.b), std::hypot(xf.c, xf.d)));

    gpu::GpuVolumetricSpriteCmd sc{};
    sc.colorTexId = drawSpr->colorTexId;
    sc.surfaceTexId = drawSpr->surfaceTexId;
    sc.colorPbgra = baseLvl.pbgra.data();
    sc.colorW = baseLvl.width;
    sc.colorH = baseLvl.height;
    sc.surfaceRgba = drawSpr->surface.data.data();
    sc.surfaceDim = SpriteSurfaceMap::kDim;
    sc.matA = xf.a; sc.matB = xf.b; sc.matC = xf.c; sc.matD = xf.d;
    sc.matTx = xf.tx; sc.matTy = xf.ty;
    sc.dstLeft = -drawSpr->pivotX * ds;
    sc.dstTop = -drawSpr->pivotY * ds;
    sc.dstRight = (static_cast<float>(baseLvl.width) - drawSpr->pivotX) * ds;
    sc.dstBottom = (static_cast<float>(baseLvl.height) - drawSpr->pivotY) * ds;
    sc.alpha = 1.0f;
    sc.desaturate = ao.desaturate;
    sc.sharpBilinear = vd.isPixel ? 1.0f : 0.0f;
    sc.sharpPxPerSrcX = std::max(1.0f, (dstW * effScale) / static_cast<float>(std::max(1, baseLvl.width)));
    sc.sharpPxPerSrcY = std::max(1.0f, (dstH * effScale) / static_cast<float>(std::max(1, baseLvl.height)));
    sc.headYawRad = headYaw;
    sc.bodyYawRad = bodyYaw;
    sc.headPitchRad = ao.headPitchRad;
    sc.bodyPitchRad = ao.bodyPitchRad;
    sc.neckV = 0.54f;
    sc.parallaxStrength = vd.isPixel ? 0.38f : 1.0f;
    sc.shadeStrength = vd.isPixel ? 0.22f : 1.0f;
    sc.rimStrength = vd.isPixel ? 0.28f : 1.0f;
    sc.groundAo = groundAo;
    sc.flipSignX = flipSignX;
    sc.rimR = lerpf(1.0f, spec_.accentColor.r, 0.25f);
    sc.rimG = lerpf(1.0f, spec_.accentColor.g, 0.25f);
    sc.rimB = lerpf(1.0f, spec_.accentColor.b, 0.25f);
    sc.useRowWarp = (!vd.isPixel && ao.useRowWarp);
    if (sc.useRowWarp) sc.rowWarps = ao.rowWarps;
    outScene.sprites.push_back(sc);

    // Export active particles as lightweight GPU quads (dust puffs, sparkles, click rings).
    if (particles_.hasAlive()) {
        for (const auto& pt : particles_.particles()) {
            if (!pt.active || pt.lifetime <= 0.0f) continue;
            float u = clampf(pt.age / pt.lifetime, 0.0f, 1.0f);
            float alpha = pt.color.a * (1.0f - u);
            if (alpha <= 0.01f) continue;
            gpu::GpuParticleCmd pc{};
            if (pt.type == ParticleType::SmokePuff) {
                pc.shape = gpu::GpuParticleShape::SmokePuff;
                pc.radius = pt.size * (0.75f + 0.55f * u) * dpiScale;
            } else if (pt.type == ParticleType::Sparkle4) {
                pc.shape = gpu::GpuParticleShape::Sparkle4;
                pc.radius = pt.size * (1.0f - 0.35f * u) * dpiScale;
            } else if (pt.type == ParticleType::ClickRing) {
                pc.shape = gpu::GpuParticleShape::Ring;
                pc.radius = pt.size * (0.6f + 0.8f * u) * dpiScale;
            } else {
                // Rare themed particles (e.g. mini peanuts) fall back to CPU so visual fidelity stays 100%.
                outScene.clear();
                return false;
            }
            pc.centerX = (pivot.x + pt.pos.x) * dpiScale;
            pc.centerY = (pivot.y + pt.pos.y) * dpiScale;
            pc.rotation = pt.rotation;
            pc.r = pt.color.r;
            pc.g = pt.color.g;
            pc.b = pt.color.b;
            pc.a = alpha;
            outScene.particles.push_back(pc);
        }
    }

    return true;
}

LayerRequest HumanoidTheme::propLayerRequest() const {
    LayerRequest req{};
    if (!propActive_ || propAlpha_ <= 0.02f) return req;
    int side = std::max(84, static_cast<int>(std::ceil(104.0f * scale_)));
    req.visible = true;
    req.width = side;
    req.height = side;
    float idealLeft = propPos_.x - side * 0.5f * dpiScale_;
    float idealTop = propPos_.y - side * 0.5f * dpiScale_;
    req.screenX = static_cast<int>(std::floor(idealLeft));
    req.screenY = static_cast<int>(std::floor(idealTop));
    req.subpixelX = (idealLeft - req.screenX) / dpiScale_;
    req.subpixelY = (idealTop - req.screenY) / dpiScale_;
    req.alpha = static_cast<uint8_t>(clampf(propAlpha_, 0.0f, 1.0f) * 255.0f);
    req.pixelsDirty = true;
    return req;
}

void HumanoidTheme::renderProp(Canvas2D& canvas, float dpiScale) {
    int side = std::max(84, static_cast<int>(std::ceil(104.0f * scale_)));
    renderPropSample(canvas, {side * 0.5f, side * 0.5f}, 21.0f * scale_, propRot_, animTime_, dpiScale);
}

void HumanoidTheme::renderStateSample(Canvas2D& canvas, HumanoidExpr expr, int variant, Vec2 pivot,
                                      float scale, float timeSec, float dpiScale,
                                      ChaseState locoOverride, float stridePhase,
                                      float airH, float facingDir) {
    float prevScale = scale_;
    scale_ = scale;
    const int safeVar = std::clamp(variant, 0, static_cast<int>(spec_.variants.size()) - 1);
    ensureVariantLoaded(safeVar);
    const auto& vd = spec_.variants[safeVar];
    const auto& pack = stylePacks_[safeVar];

    ChaseOutput fake{};
    fake.state = locoOverride;
    fake.stridePhase = stridePhase;
    fake.strideBounce = 0.0f;
    fake.gaitWeight = (locoOverride == ChaseState::Walk || locoOverride == ChaseState::AccelerateRun) ? 1.0f : 0.0f;
    fake.facingDirSmooth = facingDir;
    fake.squashY = (locoOverride == ChaseState::PouncePrep) ? 0.88f
                 : (locoOverride == ChaseState::PounceAir) ? 1.05f
                 : (locoOverride == ChaseState::PounceLand) ? 0.86f : 1.0f;
    fake.shadowScale = (locoOverride == ChaseState::PounceAir) ? 0.68f : 1.0f;
    fake.shadowAlpha = (locoOverride == ChaseState::PounceAir) ? 0.56f : 1.0f;

    HumanoidAnimOutput ao{};
    auto has = [&](HumanoidPose p) { return pack.poses[static_cast<size_t>(p)].valid(); };
    if (locoOverride == ChaseState::PounceAir) ao.curPose = has(HumanoidPose::Pounce) ? HumanoidPose::Pounce : HumanoidPose::Run;
    else if (locoOverride == ChaseState::Walk || locoOverride == ChaseState::AccelerateRun ||
             locoOverride == ChaseState::PouncePrep || locoOverride == ChaseState::PounceLand) ao.curPose = HumanoidPose::Run;
    else if (expr == HumanoidExpr::Sleep) ao.curPose = HumanoidPose::Sleep;
    else if (expr == HumanoidExpr::Shock || expr == HumanoidExpr::Petrified) ao.curPose = has(HumanoidPose::Shock) ? HumanoidPose::Shock : HumanoidPose::Idle;
    else if (expr == HumanoidExpr::HoldProp) ao.curPose = has(HumanoidPose::HoldProp) ? HumanoidPose::HoldProp : HumanoidPose::Action;
    else if (expr == HumanoidExpr::Smug) ao.curPose = has(HumanoidPose::Smug) ? HumanoidPose::Smug : HumanoidPose::Action;
    else if (expr == HumanoidExpr::Excited || expr == HumanoidExpr::HappyPet) ao.curPose = HumanoidPose::Action;
    else ao.curPose = HumanoidPose::Idle;

    ao.prevPose = ao.curPose;
    ao.poseCrossfade = 1.0f;
    ao.scaleY = fake.squashY;
    ao.scaleX = 1.0f / std::sqrt(fake.squashY);
    ao.flipScaleX = (facingDir < 0.0f) ? -1.0f : 1.0f;
    if (ao.curPose == HumanoidPose::Run || ao.curPose == HumanoidPose::Pounce) {
        ao.sideSign = (facingDir < 0.0f) ? -1.0f : 1.0f;
        ao.turnYawRad = ao.sideSign * 1.25f;
        ao.useSideView = true;
        ao.sideBlend = 1.0f;
        ao.headYawRad = clampf(ao.turnYawRad * 0.55f, -0.68f, 0.68f);
        ao.bodyYawRad = clampf(ao.turnYawRad * 0.48f, -0.58f, 0.58f);
    } else {
        ao.useSideView = false;
        ao.sideBlend = 0.0f;
        ao.sideSign = 1.0f;
        ao.turnYawRad = 0.0f;
        ao.headYawRad = 0.0f;
        ao.bodyYawRad = 0.0f;
    }
    ao.depthScale = 1.0f;
    ao.desaturate = (spec_.hasAnyaFx && expr == HumanoidExpr::Petrified) ? 0.90f : 0.0f;
    int rCount = runFrameCount(safeVar);
    if (rCount >= 2) {
        float normC = std::fmod(stridePhase / kTau, 1.0f);
        if (normC < 0.0f) normC += 1.0f;
        ao.runFrameA = static_cast<int>(std::floor(normC * rCount)) % rCount;
        ao.runFrameB = ao.runFrameA;
    }

    (void)vd;
    renderHumanoid(canvas, pivot, expr, safeVar, ao, airH * scale,
                   fake.shadowScale, fake.shadowAlpha, timeSec, dpiScale);
    scale_ = prevScale;
}

void HumanoidTheme::renderRunFrameSample(Canvas2D& canvas, int variant, int frameIdx,
                                         Vec2 pivot, float scale, float dpiScale) const {
    const int safeVar = std::clamp(variant, 0, static_cast<int>(spec_.variants.size()) - 1);
    ensureVariantLoaded(safeVar);
    const auto& vd = spec_.variants[safeVar];
    const auto& pack = stylePacks_[safeVar];
    HumanoidPose actual = HumanoidPose::Run;
    const HumanoidMipSprite* spr = samplePoseSprite(pack, HumanoidPose::Run, frameIdx, actual);
    canvas.setTransform(Mat2D::scale(dpiScale, dpiScale));
    canvas.fillSoftShadowEllipse({pivot.x + 2.0f * scale, pivot.y + 1.5f * scale},
                                 25.0f * scale, 5.8f * scale,
                                 ColorF{0.12f, 0.12f, 0.20f, 0.20f});
    if (!spr) {
        drawFallbackBadge(canvas, pivot, scale);
        return;
    }
    canvas.pushTransform();
    canvas.concatTransform(Mat2D::translate(pivot.x, pivot.y));
    SpriteVolumetricParams vol{};
    drawSpriteAt(canvas, *spr, vd.baseHeightDip * scale, vd.isPixel, 1.0f, 0.0f, nullptr, 0, vol, dpiScale);
    canvas.popTransform();
}

void HumanoidTheme::renderTurnSample(Canvas2D& canvas, int variant, float turnYawRad, float pitchRad,
                                     ChaseState locoOverride, float stridePhase,
                                     Vec2 pivot, float scale, float dpiScale) {
    float prevScale = scale_;
    scale_ = scale;
    const int safeVar = std::clamp(variant, 0, static_cast<int>(spec_.variants.size()) - 1);
    ensureVariantLoaded(safeVar);
    const auto& pack = stylePacks_[safeVar];
    const bool hasRun = pack.poses[static_cast<size_t>(HumanoidPose::Run)].valid();

    HumanoidAnimOutput ao{};
    if (locoOverride == ChaseState::PounceAir && pack.poses[static_cast<size_t>(HumanoidPose::Pounce)].valid()) {
        ao.curPose = HumanoidPose::Pounce;
    } else if ((locoOverride == ChaseState::Walk || locoOverride == ChaseState::AccelerateRun ||
                locoOverride == ChaseState::PounceAir) && hasRun) {
        ao.curPose = HumanoidPose::Run;
    } else {
        ao.curPose = HumanoidPose::Idle;
    }
    ao.prevPose = ao.curPose;
    ao.poseCrossfade = 1.0f;
    ao.scaleX = 1.0f;
    ao.scaleY = 1.0f;
    ao.turnYawRad = clampf(turnYawRad, -1.48f, 1.48f);
    bool isDir = (ao.curPose == HumanoidPose::Run || ao.curPose == HumanoidPose::Pounce);
    ao.useSideView = isDir && (std::abs(ao.turnYawRad) >= 0.50f);
    ao.sideBlend = ao.useSideView ? 1.0f : 0.0f;
    ao.sideSign = (ao.turnYawRad >= 0.0f) ? 1.0f : -1.0f;
    ao.headYawRad = isDir ? clampf(ao.turnYawRad * 0.55f, -0.68f, 0.68f) : clampf(ao.turnYawRad, -0.60f, 0.60f);
    ao.bodyYawRad = clampf(ao.turnYawRad * 0.48f, -0.58f, 0.58f);
    ao.headPitchRad = clampf(pitchRad, -0.34f, 0.34f);
    ao.bodyPitchRad = clampf(pitchRad * 0.5f, -0.34f, 0.34f);
    ao.depthScale = clampf(1.0f - ao.bodyPitchRad * 0.16f, 0.955f, 1.045f);
    int rCount = runFrameCount(safeVar);
    if (rCount >= 2) {
        float normC = std::fmod(stridePhase / kTau, 1.0f);
        if (normC < 0.0f) normC += 1.0f;
        ao.runFrameA = static_cast<int>(std::floor(normC * rCount)) % rCount;
        ao.runFrameB = ao.runFrameA;
    }

    renderHumanoid(canvas, pivot, HumanoidExpr::Normal, safeVar, ao,
                   (locoOverride == ChaseState::PounceAir) ? 16.0f * scale : 0.0f,
                   (locoOverride == ChaseState::PounceAir) ? 0.82f : 1.0f,
                   (locoOverride == ChaseState::PounceAir) ? 0.72f : 1.0f,
                   0.45f, dpiScale);
    scale_ = prevScale;
}

void HumanoidTheme::renderPropSample(Canvas2D& canvas, Vec2 center, float radius, float rotation,
                                     float timeSec, float dpiScale) const {
    canvas.setTransform(Mat2D::scale(dpiScale, dpiScale));
    drawHumanoidProp(canvas, spec_.propKind, center, radius, rotation, spec_.inkColor, timeSec, 1.0f, true);
}

} // namespace ac
