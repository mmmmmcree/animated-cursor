#include "humanoid_theme.h"

#include "themes/model3d/model3d_theme.h"
#include "humanoid_cosplay.h"
#include "humanoid_facial.h"
#include "humanoid_mesh2d.h"
#include "humanoid_props.h"
#include "core/sdf_rig.h"
#include "platform/platform.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>

namespace ac {

namespace {

constexpr float kPivotNormX = 0.50f;
constexpr float kPivotNormY = 0.87f;

struct BodyTypeParams {
    float heightMul = 1.0f;
    float widthPad = 1.0f;
    float modeFloat = 0.0f;
};

BodyTypeParams bodyTypeParams(BodyType bt) {
    switch (bt) {
    case BodyType::Chibi:    return {0.96f, 1.18f, 1.0f};
    case BodyType::Mini:     return {0.91f, 1.28f, 2.0f};
    case BodyType::Standard:
    default:                 return {1.00f, 1.00f, 0.0f};
    }
}

int roundUp16(float v) {
    int n = static_cast<int>(std::ceil(v));
    return ((n + 15) / 16) * 16;
}

void mixHash(uint64_t& h, uint64_t v) {
    h ^= v;
    h *= 1099511628211ULL;
}

void cacheFaceRigsForStylePack(HumanoidStylePack& pack, std::string_view charId) {
    constexpr std::array<HumanoidPose, 4> kFacePoses = {
        HumanoidPose::Idle, HumanoidPose::Action, HumanoidPose::HoldProp, HumanoidPose::Smug
    };
    for (HumanoidPose pose : kFacePoses) {
        auto& clip = pack.poses[static_cast<size_t>(pose)];
        for (auto& spr : clip.frames) {
            if (!spr.valid()) continue;
            const auto& base = spr.mips.levels[0];
            // The tall hair strand shifts the whale's eyes below the usual search window.
            const int skip = charId == "deepseek" && pose == HumanoidPose::Idle ? base.height / 6 : 0;
            spr.faceRig = detectHumanoidFaceRig(base.pbgra.data() + skip * base.width * 4, base.width,
                                                base.height - skip, spr.pivotX, spr.pivotY - skip, charId);
            if (spr.faceRig.valid) {
                spr.faceRig.eyeL.y += static_cast<float>(skip);
                spr.faceRig.eyeR.y += static_cast<float>(skip);
            }
        }
    }
}

bool shouldDrawFacialOverlays(bool isPixel, const HumanoidMipSprite& spr,
                              bool wheelActive, bool useSideView, HumanoidExpr expr) {
    return !isPixel && spr.faceRig.valid && !wheelActive && !useSideView &&
           expr != HumanoidExpr::Sleep;
}

FacialAnimState resolveEffectiveFacialState(const FacialAnimState& raw, HumanoidPose actualPose) {
    FacialAnimState eff = raw;
    if (actualPose != HumanoidPose::Idle) {
        // Non-Idle poses (Action/Smug/HoldProp/Shock) already contain hand-drawn expression eyes.
        eff.blushOnly = true;
    }
    return eff;
}

void emitDeformedSubLayersGpu(std::vector<gpu::GpuMesh2DCmd>& outMeshes,
                              const HumanoidMipSprite& spr,
                              const Mat2D& mainXf,
                              float ds,
                              const BodyTypeParams& bt,
                              const HumanoidAnimOutput& ao,
                              bool& outTailOk, bool& outLeftWingOk,
                              bool& outRightWingOk, bool& outBackHairOk) {
    auto emitOne = [&](const HumanoidSubLayer& sub, const SpringChain2D& chain,
                       bool isTail, bool isWing, float wingSign) -> bool {
        if (!sub.valid() || sub.colorTexId == 0) return false;
        gpu::GpuMesh2DCmd cmd{};
        if (!buildDeformedSubLayerMesh(cmd, sub, spr, mainXf, ds, bt.widthPad, bt.modeFloat,
                                       chain, isTail, isWing, wingSign, 1.0f, ao.desaturate)) {
            return false;
        }
        outMeshes.push_back(std::move(cmd));
        return true;
    };
    outTailOk = emitOne(spr.tailLayer, ao.tailChain, true, false, 1.0f);
    outLeftWingOk = emitOne(spr.leftWingLayer, ao.wingChain, false, true, -1.0f);
    outRightWingOk = emitOne(spr.rightWingLayer, ao.wingChain, false, true, 1.0f);
    outBackHairOk = emitOne(spr.backHairLayer, ao.hairChain, false, false, 1.0f);
}

} // namespace

HumanoidTheme::HumanoidTheme(HumanoidSpec spec)
    : spec_(std::move(spec)), chase_(spec_.chaseProfile) {}

HumanoidTheme::~HumanoidTheme() = default;

ThemeMetadata HumanoidTheme::metadata() const {
    ThemeMetadata m;
    m.id = spec_.id;
    m.displayName = spec_.displayName;
    m.description = spec_.description;
    for (int i = 0; i < static_cast<int>(spec_.variants.size()); ++i) {
        const auto& variant = spec_.variants[i];
        const bool portrait = usesPortrait(i);
        m.variants.push_back(ThemeVariantInfo{variant.name, portrait, variant.isModel3D && !portrait});
    }
    m.accentColor = spec_.accentColor;
    m.supportsCornerStripToggle = spec_.supportsCornerStripToggle;
    m.supportsCosplay = true;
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

bool HumanoidTheme::usesPortrait(int idx) const {
    const auto& variant = spec_.variants[idx];
    // A model can share the pre-rendered variant's directory as its fallback.
    return variant.isStatic || (variant.isModel3D && !variant.styleSubdir.empty() &&
                                model3dLoadAttemptedIdx_ == idx && model3dVariantIdx_ != idx);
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

    if (vd.isModel3D) {
        if ((!model3d_ || model3dVariantIdx_ != safeIdx) &&
            model3dLoadAttemptedIdx_ != safeIdx && !vd.model3dRelPath.empty()) {
            model3dLoadAttemptedIdx_ = safeIdx;
            model3d_.reset();
            model3dVariantIdx_ = -1;
            std::filesystem::path found;
            for (const auto& dir : platform::themeSearchDirs()) {
                std::filesystem::path cand = dir / pathFromUtf8(spec_.assetSubpath) / pathFromUtf8(vd.model3dRelPath);
                if (std::filesystem::exists(cand, ec) && std::filesystem::is_regular_file(cand, ec)) {
                    found = cand;
                    break;
                }
            }
            if (!found.empty()) {
                model3d_ = std::make_unique<Model3DTheme>(found, spec_.id + "_3d", vd.name, spec_.accentColor, true);
                ThemeRuntimeOptions mOpts{};
                mOpts.scale = scale_;
                mOpts.chaseSpeed = chaseSpeed_;
                mOpts.followMode = followMode_;
                mOpts.offset = offset_;
                mOpts.cosplayHeadwear = cosplayHeadwear_;
                mOpts.cosplayAppendage = cosplayAppendage_;
                mOpts.pngDecoder = pngDecoder_;
                if (model3d_->initialize(mOpts) && model3d_->isLoaded()) {
                    model3d_->onMonitorChanged(monitorRect_, dpiScale_, cursorPos_);
                    model3d_->setExternalChaseOutput(chaseOut_);
                    model3dVariantIdx_ = safeIdx;
                } else {
                    model3d_.reset();
                }
            }
        }
        if (!usesPortrait(safeIdx)) return;
    }

    if (stylePacks_[safeIdx].anyLoaded() || !pngDecoder_ || vd.styleSubdir.empty()) return;
    const auto dirs = platform::themeSearchDirs();
    if (usesPortrait(safeIdx)) {
        // Each choice is a complete render from the same camera, including occlusion
        // and contact shadows. Do not cut up the face, hair or tail as sticker layers.
        const std::string hat = cosplayHeadwear_ == "basin" ? "basin" : "ribbon";
        const auto file = hat + (cosplayAppendage_ == "none" ? "-notail.png" : ".png");
        const auto folder = pathFromUtf8(spec_.assetSubpath) / vd.styleSubdir;
        for (const auto& dir : dirs) {
            SpriteFrame frame;
            if (!AniLoader::loadPngFrame(dir / folder / file, {}, frame, pngDecoder_)) continue;
            auto& portrait = stylePacks_[safeIdx].portrait;
            portrait.build(frame.width, frame.height, std::move(frame.pbgra));
            if (portrait.valid()) break;
        }
        return;
    }
    for (const auto& dir : dirs) {
        std::filesystem::path styleDir = dir / pathFromUtf8(spec_.assetSubpath) / vd.styleSubdir;
        if (!std::filesystem::is_directory(styleDir, ec)) continue;
        if (!loadHumanoidPngPack(styleDir, vd.isPixel, pngDecoder_, stylePacks_[safeIdx])) continue;
        if (spec_.id == "deepseek" || !cosplayOutfit_.empty() || !cosplayHeadwear_.empty() || !cosplayAppendage_.empty()) {
            applyCosplayToStylePack(spec_.id, vd.styleSubdir, vd.isPixel,
                                    CosplaySelection{cosplayOutfit_, cosplayHeadwear_, cosplayAppendage_},
                                    pngDecoder_, stylePacks_[safeIdx]);
        } else if (!vd.isPixel) {
            buildArticulatedLayersForStylePack(spec_.id, false, stylePacks_[safeIdx]);
        }
        if (!vd.isPixel) {
            cacheFaceRigsForStylePack(stylePacks_[safeIdx], spec_.id);
        }
        break;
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
    if (keepIdx >= 0 && keepIdx < static_cast<int>(spec_.variants.size()) &&
        model3dVariantIdx_ != keepIdx && model3dLoadAttemptedIdx_ != keepIdx) {
        model3d_.reset();
        model3dVariantIdx_ = -1;
        model3dLoadAttemptedIdx_ = -1;
    }
}

int HumanoidTheme::loadedVariantCount() const {
    int count = 0;
    for (const auto& p : stylePacks_) {
        if (p.anyLoaded()) ++count;
    }
    if (aniLoaded_) ++count;
    if (model3d_) ++count;
    return count;
}

bool HumanoidTheme::initialize(const ThemeRuntimeOptions& opts) {
    pngDecoder_ = opts.pngDecoder;
    int maxVar = std::max(0, static_cast<int>(spec_.variants.size()) - 1);
    variantIndex_ = std::clamp(opts.variantIndex, 0, maxVar);
    scale_ = clampf(opts.scale, 0.25f, 4.5f);
    chaseSpeed_ = clampf(opts.chaseSpeed, 0.40f, 2.50f);
    followMode_ = opts.followMode;
    offset_ = opts.offset;
    stripCornerBadge_ = opts.stripCornerBadge;
    cosplayOutfit_ = normalizeCosplayId(spec_.id, opts.cosplayOutfit, false);
    cosplayHeadwear_ = normalizeCosplayId(spec_.id, opts.cosplayHeadwear, true);
    cosplayAppendage_ = normalizeAppendageId(spec_.id, opts.cosplayAppendage);
    bodyType_ = opts.bodyType;
    wheelFlip_.reset();
    wheelTwirl_.reset();
    lastDustStepIdx_ = -1;
    lastDustTime_ = -10.0;
    stylePacks_.assign(spec_.variants.size(), HumanoidStylePack{});
    hasAniSpec_ = false;
    model3d_.reset();
    model3dVariantIdx_ = -1;
    model3dLoadAttemptedIdx_ = -1;
    clearAniClips();
    ensureVariantLoaded(variantIndex_);
    animator_.reset();
    pixelsDirty_ = true;
    return true;
}

void HumanoidTheme::setVariant(int index) {
    const bool wasStatic = isStaticVariant();
    int maxVar = std::max(0, static_cast<int>(spec_.variants.size()) - 1);
    variantIndex_ = std::clamp(index, 0, maxVar);
    ensureVariantLoaded(variantIndex_);
    unloadOtherVariants(variantIndex_);
    pixelsDirty_ = true;
    if (isStaticVariant()) {
        propActive_ = propDragging_ = false;
        particles_.clear();
        return;
    }
    if (wasStatic) {
        // The old chase state may refer to a different monitor or pointer position.
        initializedPos_ = false;
        onMonitorChanged(monitorRect_, dpiScale_, cursorPos_);
    }
    animator_.impulseSquash(-3.8f);
    animator_.notifyPoseEvent();
}

void HumanoidTheme::setScale(float scale) {
    scale_ = clampf(scale, 0.25f, 4.5f);
    if (model3d_) model3d_->setScale(scale_);
    animator_.impulseSquash(2.0f);
    pixelsDirty_ = true;
}

void HumanoidTheme::setChaseSpeed(float speed) {
    chaseSpeed_ = clampf(speed, 0.40f, 2.50f);
    if (model3d_) model3d_->setChaseSpeed(chaseSpeed_);
    pixelsDirty_ = true;
}

void HumanoidTheme::setStripCornerBadge(bool enabled) {
    if (stripCornerBadge_ == enabled) return;
    stripCornerBadge_ = enabled;
    if (hasAniSpec_ && aniLoaded_) loadAniClips();
    pixelsDirty_ = true;
}

void HumanoidTheme::setCosplay(const std::string& outfitId, const std::string& headwearId,
                               const std::string& appendageId) {
    std::string nextOutfit = normalizeCosplayId(spec_.id, outfitId, false);
    std::string nextHeadwear = normalizeCosplayId(spec_.id, headwearId, true);
    std::string nextAppendage = normalizeAppendageId(spec_.id, appendageId);
    if (nextOutfit == cosplayOutfit_ && nextHeadwear == cosplayHeadwear_ && nextAppendage == cosplayAppendage_) return;
    cosplayOutfit_ = std::move(nextOutfit);
    cosplayHeadwear_ = std::move(nextHeadwear);
    cosplayAppendage_ = std::move(nextAppendage);
    if (model3d_) model3d_->setCosplay(cosplayOutfit_, cosplayHeadwear_, cosplayAppendage_);
    pixelsDirty_ = true;
    if (model3dVariantIdx_ == variantIndex_) return;
    if (!spec_.variants.empty() && stylePacks_.size() == spec_.variants.size()) {
        int safeIdx = std::clamp(variantIndex_, 0, static_cast<int>(spec_.variants.size()) - 1);
        if (!spec_.variants[safeIdx].isAniVariant && !spec_.variants[safeIdx].isSdf3D &&
            (!spec_.variants[safeIdx].isModel3D || usesPortrait(safeIdx))) {
            stylePacks_[safeIdx].clear();
            ensureVariantLoaded(safeIdx);
        }
    }
    if (isStaticVariant()) return;
    animator_.impulseSquash(-3.2f);
    animator_.notifyPoseEvent();
    particles_.burstSparkles({-20.0f * scale_, -76.0f * scale_}, 2, 42.0f * scale_, 5.8f * scale_, spec_.sparkleColor);
    particles_.burstSparkles({20.0f * scale_, -76.0f * scale_}, 2, 42.0f * scale_, 5.8f * scale_, spec_.sparkleColor);
}

void HumanoidTheme::setBodyType(BodyType bodyType) {
    if (bodyType_ == bodyType) return;
    bodyType_ = bodyType;
    animator_.impulseSquash(-2.4f);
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
    if (isStaticVariant()) {
        initializedPos_ = true;
        pixelsDirty_ = true;
        return;
    }
    if (isMonitorSwitch) {
        chase_.onMonitorSwitched(area, dpiScale_);
        if (model3d_) {
            model3d_->setScale(scale_);
            model3d_->onMonitorChanged(area, dpiScale_, cursorPos_);
        }
        pixelsDirty_ = true;
        return;
    }
    chase_.reset(cursorPos, area, scale_, dpiScale_, offset_);
    chaseOut_ = chase_.lastOutput();
    animator_.reset();
    idleQuietSec_ = 0.0f;
    petFocusActive_ = false;
    if (model3d_) {
        model3d_->setScale(scale_);
        model3d_->onMonitorChanged(area, dpiScale_, cursorPos_);
    }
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
    const float baseW = (bodyType_ != BodyType::Standard) ? 192.0f : 176.0f;
    outW = std::clamp(roundUp16(baseW * scale_), 112, 896);
    outH = std::clamp(roundUp16(196.0f * scale_), 128, 896);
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
    mixHash(h, static_cast<uint64_t>(std::lround(ao.hairSwingRad * 180.0f)));
    mixHash(h, static_cast<uint64_t>(std::lround(ao.hairTipWaveDip * 16.0f)));
    mixHash(h, static_cast<uint64_t>(std::lround(ao.tailWagRad * 180.0f)));
    mixHash(h, static_cast<uint64_t>(std::lround(ao.wingFlapRad * 180.0f)));
    mixHash(h, static_cast<uint64_t>(std::lround(ao.hairBreezePhase * 12.0f)));
    mixHash(h, static_cast<uint64_t>(ao.facial.lidMode));
    mixHash(h, static_cast<uint64_t>(std::lround(ao.facial.blinkClose * 64.0f)));
    mixHash(h, static_cast<uint64_t>(std::lround(ao.facial.eyeLookX * 48.0f)));
    mixHash(h, static_cast<uint64_t>(std::lround(ao.facial.eyeLookY * 48.0f)));
    mixHash(h, static_cast<uint64_t>(std::lround(ao.facial.blushAlpha * 32.0f)));
    for (int i = 0; i < 4; ++i) {
        mixHash(h, static_cast<uint64_t>(std::lround(ao.hairChain.theta[i] * 180.0f)));
        mixHash(h, static_cast<uint64_t>(std::lround(ao.tailChain.theta[i] * 180.0f)));
        mixHash(h, static_cast<uint64_t>(std::lround(ao.wingChain.theta[i] * 180.0f)));
    }
    mixHash(h, static_cast<uint64_t>(std::hash<std::string>{}(cosplayOutfit_)));
    mixHash(h, static_cast<uint64_t>(std::hash<std::string>{}(cosplayHeadwear_)));
    mixHash(h, static_cast<uint64_t>(std::hash<std::string>{}(cosplayAppendage_)));
    mixHash(h, static_cast<uint64_t>(std::lround(scale_ * 100.0f)));
    mixHash(h, static_cast<uint64_t>(stripCornerBadge_ ? 1 : 0));
    mixHash(h, static_cast<uint64_t>(std::lround((airLift + ao.breathOffset) * 16.0f)));
    mixHash(h, static_cast<uint64_t>(static_cast<int>(bodyType_)));
    mixHash(h, static_cast<uint64_t>(wheelFlip_.isActive() ? 1 : 0));
    mixHash(h, static_cast<uint64_t>(std::lround(wheelFlip_.angle * 200.0f)));
    mixHash(h, static_cast<uint64_t>(wheelTwirl_.isActive() ? 1 : 0));
    mixHash(h, static_cast<uint64_t>(std::lround(wheelTwirl_.angle * 200.0f)));
    mixHash(h, static_cast<uint64_t>(wheelTwirl_.dir >= 0.0f ? 1 : 0));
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
    if (isStaticVariant()) {
        cursorPos_ = input.cursorPos;
        monitorRect_ = input.monitorRect;
        const float dpi = std::max(0.5f, input.dpiScale);
        pixelsDirty_ |= !initializedPos_ || dpi != dpiScale_;
        dpiScale_ = dpi;
        initializedPos_ = true;
        return;
    }
    float dt = clampf(static_cast<float>(dtRaw), 0.001f, 0.05f);
    animTime_ += dt;
    dpiScale_ = std::max(0.5f, input.dpiScale);
    monitorRect_ = input.monitorRect;
    cursorPos_ = input.cursorPos;
    quietSec_ = static_cast<float>(input.quietSeconds);

    if (!initializedPos_) onMonitorChanged(monitorRect_, dpiScale_, cursorPos_);

    const int safeVarIdx = std::clamp(variantIndex_, 0, std::max(0, static_cast<int>(spec_.variants.size()) - 1));
    const bool isModel3DVar = (!spec_.variants.empty() && spec_.variants[safeVarIdx].isModel3D);
    if (isModel3DVar) ensureVariantLoaded(safeVarIdx);

    bool moved = (input.speed > 55.0f * dpiScale_ || length2(input.delta) > 4.5f * dpiScale_);
    const bool isWaitCursor = (input.semanticCursor == CursorSemantic::Wait);
    const bool isBusyCursor = (input.semanticCursor == CursorSemantic::AppStarting);
    if (moved || input.dragging || input.leftClicked || input.rightClicked || input.middleClicked ||
        input.effectiveWheelY() != 0 || input.effectiveWheelX() != 0 || input.shakeTriggered) {
        idleQuietSec_ = 0.0f;
        if (!input.leftClicked && !input.rightClicked) petFocusActive_ = false;
    } else if (chaseOut_.atHome && animTime_ >= excitedUntil_ && animTime_ >= smugUntil_ &&
               animTime_ >= shockUntil_ && animTime_ >= petUntil_) {
        idleQuietSec_ += dt;
    }

    const bool wasAsleep = isModel3DVar ? (model3d_ && model3d_->isSleeping()) : (expr_ == HumanoidExpr::Sleep);
    // Wait/AppStarting never wakes a sleeping companion.
    bool sleepingLocked = (wasAsleep && !moved && !input.dragging &&
                           animTime_ >= excitedUntil_ && animTime_ >= smugUntil_ &&
                           animTime_ >= shockUntil_ && animTime_ >= petUntil_);
    bool shockLocked = (animTime_ < shockUntil_);
    bool modelLocked = isModel3DVar && model3d_ && model3d_->isSleeping() && !moved && !input.dragging;

    ChaseInput cin{};
    cin.cursorPos = cursorPos_;
    cin.cursorDelta = input.delta;
    cin.cursorSpeed = input.speed;
    cin.quietSeconds = idleQuietSec_;
    cin.monitorRect = monitorRect_;
    cin.scale = scale_;
    cin.dpiScale = dpiScale_;
    cin.speedScale = chaseSpeed_;
    cin.userOffset = offset_;
    cin.movementLocked = (sleepingLocked || shockLocked || modelLocked);
    cin.dragging = input.dragging;
    cin.directFollow = (followMode_ == FollowMode::Direct);
    cin.allowPounce = (!shockLocked && expr_ != HumanoidExpr::Petrified);
    if (petFocusActive_ && animTime_ < petUntil_ && !input.dragging) {
        cin.hasOverrideTarget = true;
        cin.overrideTarget = petFocusScreen_;
    }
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
            petFocusScreen_ = chaseOut_.position;
            petFocusActive_ = true;
            animator_.impulseSquash(3.2f);
            animator_.notifyPoseEvent();
        }
    }
    if (input.shakeTriggered) {
        shockUntil_ = animTime_ + 1.65;
        animator_.impulseSquash(-4.5f);
        animator_.notifyPoseEvent();
    }
    const WheelDominantAxis wheelAxis = resolveWheelAxis(input.effectiveWheelY(), input.effectiveWheelX());
    if (wheelAxis == WheelDominantAxis::Vertical) {
        wheelFlip_.trigger(somersaultDeltaFromWheelY(input.effectiveWheelY()), 0.56f);
        excitedUntil_ = std::max(excitedUntil_, animTime_ + 0.72);
        animator_.impulseSquash(4.0f);
        animator_.notifyPoseEvent();
        if (spec_.hasAnyaFx) {
            particles_.spawnMiniPeanut({-22.0f * scale_, -56.0f * scale_}, {-44.0f * scale_, -98.0f * scale_}, 7.2f * scale_);
            particles_.spawnMiniPeanut({22.0f * scale_, -56.0f * scale_}, {46.0f * scale_, -90.0f * scale_}, 6.6f * scale_);
        }
    } else if (wheelAxis == WheelDominantAxis::Horizontal) {
        wheelTwirl_.trigger(input.effectiveWheelX(), 0.50f);
        excitedUntil_ = std::max(excitedUntil_, animTime_ + 0.68);
        animator_.impulseSquash(2.8f);
        animator_.notifyPoseEvent();
        particles_.burstSparkles({-20.0f * scale_, -76.0f * scale_}, 1, 40.0f * scale_, 5.8f * scale_, spec_.sparkleColor);
        particles_.burstSparkles({20.0f * scale_, -76.0f * scale_}, 1, 40.0f * scale_, 5.8f * scale_, spec_.sparkleColor);
    }
    if (wheelFlip_.step(dt)) {
        animator_.impulseSquash(-4.5f);
        particles_.spawnSmokePuff({-10.0f * scale_, -1.5f * scale_}, {-34.0f * scale_, -12.0f * scale_}, 5.0f * scale_, dustCol);
        particles_.spawnSmokePuff({10.0f * scale_, -1.5f * scale_}, {34.0f * scale_, -12.0f * scale_}, 5.0f * scale_, dustCol);
    }
    wheelTwirl_.step(dt);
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

    updateDragProp(input, dt);
    if (isModel3DVar && model3d_) {
        // The model consumes the shared chase output, but owns its animation
        // clock. Skip the sticker rig and its sprite render signature.
        model3d_->setExternalChaseOutput(chaseOut_);
        model3d_->update(input, dt);
        particles_.clear();
        return;
    }

    HumanoidExpr prevExpr = expr_;
    if (input.dragging) expr_ = HumanoidExpr::HoldProp;
    else if (animTime_ < shockUntil_) expr_ = HumanoidExpr::Shock;
    else if (animTime_ < petUntil_) expr_ = HumanoidExpr::HappyPet;
    else if (animTime_ < excitedUntil_) expr_ = HumanoidExpr::Excited;
    else if (animTime_ < smugUntil_) expr_ = HumanoidExpr::Smug;
    else if (wasAsleep && !moved && !input.dragging) expr_ = HumanoidExpr::Sleep;
    else if (chaseOut_.atHome && idleQuietSec_ >= 6.0f) expr_ = HumanoidExpr::Sleep;
    else if (spec_.hasAnyaFx && chaseOut_.atHome && idleQuietSec_ >= 4.4f) expr_ = HumanoidExpr::Drowsy;
    else if (spec_.hasAnyaFx && isWaitCursor) expr_ = HumanoidExpr::Petrified;
    else if (input.semanticCursor == CursorSemantic::No) expr_ = HumanoidExpr::Shock;
    else if (input.semanticCursor == CursorSemantic::Hand) expr_ = HumanoidExpr::Excited;
    else if (spec_.hasAnyaFx && input.semanticCursor == CursorSemantic::IBeam) expr_ = HumanoidExpr::Peek;
    else if (spec_.hasAnyaFx && isBusyCursor && idleQuietSec_ < 2.0f) expr_ = HumanoidExpr::Smug;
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
    if (isStaticVariant()) return static_cast<double>(maxFps);
    const int safeVar = std::clamp(variantIndex_, 0, std::max(0, static_cast<int>(spec_.variants.size()) - 1));
    if (!spec_.variants.empty() && spec_.variants[safeVar].isModel3D && model3d_) {
        return model3d_->recommendedHz(maxFps);
    }
    if (propActive_ || particles_.hasAlive() || wheelFlip_.isActive() || wheelTwirl_.isActive() || !animator_.isSettled()) {
        return static_cast<double>(maxFps);
    }
    if (expr_ == HumanoidExpr::Sleep) {
        return std::max(12.0, static_cast<double>(maxFps) / 6.0);
    }
    return std::max(30.0, static_cast<double>(maxFps) / 2.0);
}

LayerRequest HumanoidTheme::characterLayerRequest() const {
    if (isStaticVariant()) {
        LayerRequest req{};
        req.visible = initializedPos_;
        req.width = req.height = static_cast<int>(std::ceil(spec_.variants[variantIndex_].baseHeightDip * scale_));
        const int side = static_cast<int>(std::ceil(req.width * dpiScale_));
        const auto place = [side](float pos, int lo, int hi) {
            return std::clamp(static_cast<int>(std::round(pos)), lo, std::max(lo, hi - side));
        };
        // Leave the system pointer and its click target unobstructed. Only change
        // the integer window origin as the pointer moves, never the cached pixels.
        req.screenX = place(cursorPos_.x + (4.0f + offset_.x) * dpiScale_, monitorRect_.left, monitorRect_.right);
        req.screenY = place(cursorPos_.y + offset_.y * dpiScale_ - side * 0.5f, monitorRect_.top, monitorRect_.bottom);
        req.pixelsDirty = pixelsDirty_;
        return req;
    }
    const int safeVar = std::clamp(variantIndex_, 0, std::max(0, static_cast<int>(spec_.variants.size()) - 1));
    if (!spec_.variants.empty() && spec_.variants[safeVar].isModel3D && model3d_) {
        return model3d_->characterLayerRequest();
    }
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

HumanoidTheme::WheelRenderState HumanoidTheme::computeWheelRenderState(const HumanoidAnimOutput& ao, float targetH) const {
    WheelRenderState ws{};
    ws.anyActive = wheelFlip_.isActive() || wheelTwirl_.isActive();
    ws.comY = -targetH * 0.48f;
    if (wheelFlip_.isActive()) {
        const float theta = wheelFlip_.angle;
        ws.extraAirLift = std::max(ws.extraAirLift, 26.0f * scale_ * wheelFlip_.hopArc());
        if (ao.useSideView) {
            const float sSign = (ao.sideSign >= 0.0f) ? 1.0f : -1.0f;
            ws.rollRad = theta * sSign;
        } else {
            const float cT = std::cos(theta);
            const float sT = std::sin(theta);
            const float pitchScaleY = ((cT >= 0.0f) ? 1.0f : -1.0f) * (0.22f + 0.78f * std::abs(cT));
            const float depthMul = 1.0f + 0.15f * sT;
            const float tuckW = 1.0f + 0.10f * (1.0f - std::abs(cT));
            ws.scaleX = depthMul * tuckW;
            ws.scaleY = depthMul * pitchScaleY;
            ws.rollRad = 0.22f * sT;
            ws.usePitchOverride = true;
            ws.overrideHeadPitch = clampf(-0.45f * sT, -0.45f, 0.45f);
            ws.overrideBodyPitch = ws.overrideHeadPitch;
            ws.trapezoidTaper = 0.26f * sT;
        }
    }
    if (wheelTwirl_.isActive()) {
        const float phi = angleWrap(wheelTwirl_.angle);
        ws.extraAirLift = std::max(ws.extraAirLift, 10.0f * scale_ * wheelTwirl_.hopArc());
        ws.twirlActive = true;
        ws.twirlPhi = phi;
        ws.twirlDir = wheelTwirl_.dir;
        ws.rollRad += wheelTwirl_.dir * 0.12f * std::sin(wheelTwirl_.angle);
        ws.extraSkewX += -wheelTwirl_.dir * 0.08f * wheelTwirl_.hopArc();
        ws.swirlAmp = std::sin(wheelTwirl_.angle) * 4.0f * scale_;
    }
    return ws;
}

HumanoidTheme::PoseDrawPlan HumanoidTheme::resolvePoseDrawPlan(
    const HumanoidStylePack& pack, const HumanoidVariantDef& vd,
    const HumanoidAnimOutput& ao, const WheelRenderState& ws,
    const HumanoidMipSprite* sprA, float targetH, bool requireGpuIds) const {
    const BodyTypeParams bt = bodyTypeParams(bodyType_);
    auto poseHeight = [&](HumanoidPose p) -> float {
        float hh = vd.baseHeightDip * bt.heightMul;
        if (p == HumanoidPose::Sleep) hh *= 0.88f;
        return hh * scale_;
    };
    auto usable = [&](const HumanoidMipSprite* sp) -> bool {
        return sp && (!requireGpuIds || (sp->colorTexId != 0 && sp->surfaceTexId != 0));
    };

    PoseDrawPlan plan{};
    plan.spr = sprA;
    plan.drawH = targetH;
    plan.headYawRad = ao.headYawRad;
    plan.bodyYawRad = ao.bodyYawRad;
    plan.headPitchRad = ws.usePitchOverride ? ws.overrideHeadPitch : ao.headPitchRad;
    plan.bodyPitchRad = ws.usePitchOverride ? ws.overrideBodyPitch : ao.bodyPitchRad;

    if (ws.twirlActive) {
        const float absPhi = std::abs(ws.twirlPhi);
        const bool hasSide = pack.poses[static_cast<size_t>(HumanoidPose::Run)].valid() ||
                             pack.poses[static_cast<size_t>(HumanoidPose::Pounce)].valid();
        if (absPhi <= 0.58f) {
            HumanoidPose fAct = HumanoidPose::Idle;
            const HumanoidMipSprite* sprF = samplePoseSprite(pack, HumanoidPose::Idle, 0, fAct);
            if (usable(sprF)) {
                plan.spr = sprF;
                plan.drawH = poseHeight(fAct);
            }
            plan.flipSignX = 1.0f;
            plan.headYawRad = clampf(ws.twirlPhi * 1.25f, -0.75f, 0.75f);
            plan.bodyYawRad = clampf(ws.twirlPhi * 0.90f, -0.58f, 0.58f);
            plan.localSx = std::max(0.86f, std::cos(ws.twirlPhi * 0.65f));
            return plan;
        }
        if (hasSide) {
            HumanoidPose sAct = HumanoidPose::Run;
            const HumanoidMipSprite* sprS = samplePoseSprite(pack, HumanoidPose::Run, ao.runFrameA, sAct);
            if (!sprS) sprS = samplePoseSprite(pack, HumanoidPose::Pounce, 0, sAct);
            if (usable(sprS)) {
                plan.spr = sprS;
                plan.drawH = poseHeight(sAct);
            }
            plan.flipSignX = (ws.twirlPhi >= 0.0f) ? 1.0f : -1.0f;
            plan.localSx = plan.flipSignX * (0.28f + 0.72f * std::abs(std::sin(ws.twirlPhi)));
            plan.headYawRad = clampf((ws.twirlPhi - plan.flipSignX * 1.57f) * 0.50f, -0.75f, 0.75f);
            plan.bodyYawRad = plan.headYawRad * 0.72f;
            return plan;
        }
        const float cp = std::cos(ws.twirlPhi);
        plan.flipSignX = (cp >= 0.0f) ? 1.0f : -1.0f;
        plan.localSx = plan.flipSignX * (0.24f + 0.76f * std::abs(cp));
        plan.headYawRad = clampf(0.75f * std::sin(ws.twirlPhi), -0.75f, 0.75f);
        plan.bodyYawRad = plan.headYawRad * 0.72f;
        return plan;
    }

    const bool isDirPose = (ao.curPose == HumanoidPose::Run || ao.curPose == HumanoidPose::Pounce);
    if (!isDirPose) {
        plan.localSx = std::max(0.90f, std::cos(ao.bodyYawRad * 0.35f));
        return plan;
    }
    if (!ao.useSideView) {
        HumanoidPose frontAct = HumanoidPose::Idle;
        const HumanoidMipSprite* sprFront = samplePoseSprite(pack, HumanoidPose::Idle, 0, frontAct);
        if (!sprFront) sprFront = samplePoseSprite(pack, HumanoidPose::Action, 0, frontAct);
        if (usable(sprFront)) {
            plan.spr = sprFront;
            plan.drawH = poseHeight(frontAct);
        }
        plan.flipSignX = 1.0f;
        plan.headYawRad = clampf(ao.turnYawRad * 1.25f, -0.72f, 0.72f);
        plan.bodyYawRad = clampf(ao.turnYawRad * 0.85f, -0.58f, 0.58f);
        plan.localSx = std::max(0.90f, std::cos(ao.turnYawRad * 0.45f));
        plan.extraRotateRad = ao.turnYawRad * 0.07f;
        return plan;
    }
    plan.flipSignX = (ao.sideSign >= 0.0f) ? 1.0f : -1.0f;
    plan.localSx = (0.88f + 0.12f * smoothstep(0.46f, 1.35f, std::abs(ao.turnYawRad))) * plan.flipSignX;
    const float resYaw = clampf((ao.turnYawRad - plan.flipSignX * 1.08f) * 0.65f, -0.55f, 0.55f);
    plan.headYawRad = resYaw;
    plan.bodyYawRad = resYaw * 0.72f;
    return plan;
}

size_t HumanoidTheme::collectLayeredDraws(const HumanoidMipSprite& spr, float targetH, bool isPixel,
                                          const HumanoidAnimOutput& ao, const WheelRenderState& ws,
                                          std::array<LayeredSpriteDraw, 5>& outDraws) const {
    size_t drawCount = 0;
    const BodyTypeParams bt = bodyTypeParams(bodyType_);
    const float ds = targetH / std::max(1.0f, spr.contentH);
    const float srcW = static_cast<float>(std::max(1, spr.mips.levels[0].width));
    const float srcH = static_cast<float>(std::max(1, spr.mips.levels[0].height));

    auto makeMainWarps = [&](LayeredSpriteDraw& d) {
        const bool needWheelWarp = (!isPixel && (std::abs(ws.trapezoidTaper) > 1e-4f || std::abs(ws.swirlAmp) > 1e-4f));
        if (!isPixel && (ao.useRowWarp || needWheelWarp)) {
            d.useRowWarp = true;
            for (int i = 0; i < 32; ++i) {
                const float v = (static_cast<float>(i) + 0.5f) / 32.0f;
                const float baseDx = ao.useRowWarp ? ao.rowWarps[i].dxLocal : 0.0f;
                const float baseSx = ao.useRowWarp ? ao.rowWarps[i].scaleX : 1.0f;
                d.rowWarps[i].dxLocal = needWheelWarp ? (baseDx + ws.swirlAmp * (1.0f - v)) : baseDx;
                d.rowWarps[i].scaleX = needWheelWarp
                    ? clampf(baseSx * (1.0f + ws.trapezoidTaper * (0.50f - v)), 0.72f, 1.32f)
                    : baseSx;
            }
        }
    };

    auto pushSub = [&](const HumanoidSubLayer& sub, float rot, float sx, float sy,
                       float parallaxMul, bool tailFlex, bool hairWave) {
        if (!sub.valid()) return;
        LayeredSpriteDraw d{};
        d.mips = &sub.mips;
        d.surface = &sub.surface;
        d.colorTexId = sub.colorTexId;
        d.surfaceTexId = sub.surfaceTexId;
        d.pivotX = spr.pivotX;
        d.pivotY = spr.pivotY;
        d.offsetX = sub.offsetX;
        d.offsetY = sub.offsetY;
        d.contentH = spr.contentH;
        const Vec2 anc = bodyWarpedLocalPoint(sub.rootX, sub.rootY, srcW, srcH,
                                              spr.pivotX, spr.pivotY, ds, bt.widthPad, bt.modeFloat);
        d.localAnchorX = anc.x;
        d.localAnchorY = anc.y;
        d.rotateRad = rot;
        d.scaleX = sx;
        d.scaleY = sy;
        d.parallaxMul = parallaxMul;

        if (!isPixel && (tailFlex || hairWave)) {
            d.useRowWarp = true;
            const float rootV = clampf(sub.rootY / srcH, 0.1f, 0.9f);
            const float subH = static_cast<float>(std::max(1, sub.mips.levels[0].height));
            for (int i = 0; i < 32; ++i) {
                const float subV = (static_cast<float>(i) + 0.5f) / 32.0f;
                const float v = clampf((sub.offsetY + subV * subH) / srcH, 0.0f, 1.0f);
                float dx = 0.0f;
                if (tailFlex) {
                    const float dist = clampf(std::abs(v - rootV) / 0.35f, 0.0f, 1.0f);
                    dx += ao.tailTipFlexDip * dist * dist;
                }
                if (hairWave && v > 0.34f) {
                    const float hv = clampf((v - 0.34f) / 0.66f, 0.0f, 1.0f);
                    const float ripple = std::sin(ao.hairBreezePhase - hv * 2.8f) * 1.15f * scale_;
                    dx += (ao.hairTipWaveDip + ripple) * hv * hv;
                }
                d.rowWarps[i] = SpriteRowWarp{dx, 1.0f};
            }
        }
        if (drawCount < outDraws.size()) outDraws[drawCount++] = d;
    };

    if (spr.hasComponentLayers && !isPixel) {
        pushSub(spr.tailLayer, ao.tailWagRad, ao.tailScaleMul, ao.tailScaleMul, 0.0f, true, false);
        pushSub(spr.leftWingLayer, ao.wingFlapRad, ao.wingScaleX, 1.0f, 0.0f, false, false);
        pushSub(spr.rightWingLayer, -ao.wingFlapRad, ao.wingScaleX, 1.0f, 0.0f, false, false);
        pushSub(spr.backHairLayer, ao.hairSwingRad, 1.0f, ao.hairLoftScaleY, 0.25f, false, true);
    }

    LayeredSpriteDraw mainDraw{};
    mainDraw.mips = &spr.mips;
    mainDraw.surface = &spr.surface;
    mainDraw.colorTexId = spr.colorTexId;
    mainDraw.surfaceTexId = spr.surfaceTexId;
    mainDraw.pivotX = spr.pivotX;
    mainDraw.pivotY = spr.pivotY;
    mainDraw.contentH = spr.contentH;
    makeMainWarps(mainDraw);
    if (drawCount < outDraws.size()) outDraws[drawCount++] = mainDraw;
    return drawCount;
}

void HumanoidTheme::drawSpriteLayerAt(Canvas2D& canvas, const LayeredSpriteDraw& layer, float targetH,
                                      bool isPixel, float alpha, float desat,
                                      const SpriteVolumetricParams& vol, float dpiScale) const {
    if (alpha <= 0.002f || !layer.mips || !layer.mips->valid() || !layer.surface) return;
    const BodyTypeParams bt = bodyTypeParams(bodyType_);
    const float ds = targetH / std::max(1.0f, layer.contentH);
    const float dstOverSrc = ds * dpiScale;
    const auto& lvl = layer.mips->selectForScale(dstOverSrc);

    const bool hasPivotXf = (std::abs(layer.rotateRad) > 1e-5f ||
                             std::abs(layer.scaleX - 1.0f) > 1e-4f ||
                             std::abs(layer.scaleY - 1.0f) > 1e-4f);
    if (hasPivotXf) {
        canvas.pushTransform();
        canvas.concatTransform(Mat2D::translate(layer.localAnchorX, layer.localAnchorY));
        if (std::abs(layer.rotateRad) > 1e-5f) canvas.concatTransform(Mat2D::rotate(layer.rotateRad));
        if (std::abs(layer.scaleX - 1.0f) > 1e-4f || std::abs(layer.scaleY - 1.0f) > 1e-4f) {
            canvas.concatTransform(Mat2D::scale(layer.scaleX, layer.scaleY));
        }
        canvas.concatTransform(Mat2D::translate(-layer.localAnchorX, -layer.localAnchorY));
    }

    SpriteBlitOptions opts{};
    opts.alpha = alpha;
    opts.filter = isPixel ? SpriteFilterMode::SharpBilinear : SpriteFilterMode::Bilinear;
    opts.desaturate = desat;
    opts.rowWarps = (!isPixel && layer.useRowWarp) ? layer.rowWarps.data() : nullptr;
    opts.rowWarpCount = (!isPixel && layer.useRowWarp) ? static_cast<int>(layer.rowWarps.size()) : 0;
    opts.volumetric = vol;
    opts.volumetric.surface = layer.surface;
    opts.volumetric.parallaxStrength = (isPixel ? 0.38f : 1.0f) * layer.parallaxMul;
    opts.volumetric.shadeStrength = isPixel ? 0.22f : 1.0f;
    opts.volumetric.rimStrength = isPixel ? 0.28f : 1.0f;
    opts.volumetric.bodyMode = bt.modeFloat;
    opts.volumetric.bodyWidthPad = bt.widthPad;

    RectF dst{(layer.offsetX - layer.pivotX) * ds * bt.widthPad,
              (layer.offsetY - layer.pivotY) * ds,
              (layer.offsetX + layer.mips->levels[0].width - layer.pivotX) * ds * bt.widthPad,
              (layer.offsetY + layer.mips->levels[0].height - layer.pivotY) * ds};
    canvas.drawPbgraBlit(lvl.pbgra.data(), lvl.width, lvl.height, dst, opts);
    if (hasPivotXf) {
        canvas.popTransform();
    }
}

void HumanoidTheme::drawSpriteAt(Canvas2D& canvas, const HumanoidMipSprite& spr, float targetH,
                                 bool isPixel, float alpha, float desat,
                                 const SpriteRowWarp* rowWarps, int warpCount,
                                 const SpriteVolumetricParams& vol, float dpiScale) const {
    if (alpha <= 0.002f) return;
    const BodyTypeParams bt = bodyTypeParams(bodyType_);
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
    opts.volumetric.bodyMode = bt.modeFloat;
    opts.volumetric.bodyWidthPad = bt.widthPad;

    RectF dst{-spr.pivotX * ds * bt.widthPad, -spr.pivotY * ds,
              (spr.mips.levels[0].width - spr.pivotX) * ds * bt.widthPad,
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
    const WheelRenderState ws = computeWheelRenderState(ao, targetH);
    const float totalLift = std::max(airLift, ws.extraAirLift);

    canvas.pushTransform();
    canvas.concatTransform(Mat2D::translate(pivot.x + shiverOffset_, pivot.y - totalLift + ao.breathOffset));
    canvas.concatTransform(Mat2D::rotate(ao.tiltRad));
    float twirlSx = 1.0f;
    if (ws.twirlActive) {
        const float cp = std::cos(ws.twirlPhi);
        twirlSx = ((cp >= 0.0f) ? 1.0f : -1.0f) * (0.24f + 0.76f * std::abs(cp));
    }
    canvas.concatTransform(Mat2D::translate(0.0f, ws.comY));
    canvas.concatTransform(Mat2D::rotate(ws.rollRad));
    canvas.concatTransform(Mat2D::scale(ws.scaleX, ws.scaleY));
    canvas.concatTransform(Mat2D::translate(0.0f, -ws.comY));
    canvas.concatTransform(Mat2D::scale(ao.scaleX * ao.flipScaleX * twirlSx, ao.scaleY));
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
    if (usesPortrait(safeVar)) {
        const float side = vd.baseHeightDip * scale_;
        canvas.setTransform(Mat2D::scale(dpiScale, dpiScale));
        drawPortrait(canvas, safeVar, {pivot.x - side * 0.5f, pivot.y - side, pivot.x + side * 0.5f, pivot.y});
        return;
    }
    if (vd.isModel3D && model3d_) {
        model3d_->renderCharacter(canvas, dpiScale);
        return;
    }
    if (vd.isAniVariant && hasAniSpec_) {
        renderAniVariant(canvas, pivot, safeVar, dpiScale);
        return;
    }

    const float s = scale_;
    const BodyTypeParams bt = bodyTypeParams(bodyType_);
    canvas.setTransform(Mat2D::scale(dpiScale, dpiScale));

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
        float h = vd.baseHeightDip * bt.heightMul;
        if (p == HumanoidPose::Sleep) h *= 0.88f;
        return h * s;
    };
    const float targetH = poseHeight(actualCur);
    const WheelRenderState ws = computeWheelRenderState(ao, targetH);
    const float totalLift = std::max(airLift, ws.extraAirLift);
    const float flipLiftNorm = clampf(ws.extraAirLift / std::max(1.0f, 26.0f * s), 0.0f, 1.0f);
    const float effShScale = shScale * (1.0f - 0.30f * flipLiftNorm);
    const float effShAlpha = shAlpha * (1.0f - 0.38f * flipLiftNorm);

    // 2-layer light-offset volumetric ground shadow (penumbra + tight shoe-contact umbra).
    const float groundAo = clampf(1.0f - totalLift / std::max(1.0f, 18.0f * s), 0.0f, 1.0f);
    const float umbraFade = clampf(1.0f - totalLift / std::max(1.0f, 22.0f * s), 0.0f, 1.0f);
    canvas.fillSoftShadowEllipse({pivot.x + 2.2f * s + totalLift * 0.24f, pivot.y + 1.6f * s},
                                 26.0f * s * effShScale * (1.0f + 0.08f * std::abs((ao.skewX + ws.extraSkewX) * 3.0f)),
                                 6.0f * s * effShScale,
                                 ColorF{0.12f, 0.12f, 0.20f, 0.18f * effShAlpha});
    canvas.fillSoftShadowEllipse({pivot.x + 0.8f * s, pivot.y + 1.2f * s},
                                 14.5f * s * effShScale,
                                 3.2f * s * effShScale,
                                 ColorF{0.10f, 0.10f, 0.18f, 0.20f * effShAlpha * umbraFade});

    // Base foot-pivot-anchored transform with body-center wheel somersault/spin!
    canvas.pushTransform();
    canvas.concatTransform(Mat2D::translate(pivot.x + shiverOffset_, pivot.y - totalLift - ao.flipHopDip + ao.breathOffset));
    canvas.concatTransform(Mat2D::rotate(ao.tiltRad));
    canvas.concatTransform(Mat2D::skewX(ao.skewX + ws.extraSkewX));
    if (ws.anyActive) {
        canvas.concatTransform(Mat2D::translate(0.0f, ws.comY));
        canvas.concatTransform(Mat2D::rotate(ws.rollRad));
        canvas.concatTransform(Mat2D::scale(ws.scaleX, ws.scaleY));
        canvas.concatTransform(Mat2D::translate(0.0f, -ws.comY));
    }

    SpriteVolumetricParams vol{};
    vol.neckV = 0.54f;
    vol.groundAo = groundAo;
    vol.rimColor = ColorF{
        lerpf(1.0f, spec_.accentColor.r, 0.25f),
        lerpf(1.0f, spec_.accentColor.g, 0.25f),
        lerpf(1.0f, spec_.accentColor.b, 0.25f),
        1.0f
    };

    const PoseDrawPlan plan = resolvePoseDrawPlan(*pack, vd, ao, ws, sprA, targetH, false);
    if (plan.spr) {
        vol.flipSignX = plan.flipSignX;
        vol.headYawRad = plan.headYawRad;
        vol.bodyYawRad = plan.bodyYawRad;
        vol.headPitchRad = plan.headPitchRad;
        vol.bodyPitchRad = plan.bodyPitchRad;
        if (std::abs(plan.extraRotateRad) > 1e-6f) {
            canvas.concatTransform(Mat2D::rotate(plan.extraRotateRad));
        }
        canvas.concatTransform(Mat2D::scale(ao.scaleX * ao.depthScale * plan.localSx, ao.scaleY * ao.depthScale));
        std::array<LayeredSpriteDraw, 5> draws{};
        const size_t drawCount = collectLayeredDraws(*plan.spr, plan.drawH, isPixel, ao, ws, draws);
        for (size_t di = 0; di < drawCount; ++di) {
            drawSpriteLayerAt(canvas, draws[di], plan.drawH, isPixel, 1.0f, ao.desaturate, vol, dpiScale);
        }
        if (shouldDrawFacialOverlays(isPixel, *plan.spr, ws.anyActive, ao.useSideView, expr)) {
            const auto& baseLvl = plan.spr->mips.levels[0];
            const float ds = plan.drawH / std::max(1.0f, plan.spr->contentH);
            const FacialAnimState effFace = resolveEffectiveFacialState(ao.facial, actualCur);
            drawFacialOverlaysCpu(canvas, plan.spr->faceRig, effFace, canvas.transform(),
                                  plan.spr->pivotX, plan.spr->pivotY, ds,
                                  bt.widthPad, bt.modeFloat, 1.0f,
                                  static_cast<float>(baseLvl.width), static_cast<float>(baseLvl.height));
        }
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

void HumanoidTheme::drawPortrait(Canvas2D& canvas, int variant, RectF destination) const {
    const auto& portrait = stylePacks_[variant].portrait;
    if (!portrait.valid()) {
        drawFallbackBadge(canvas, {(destination.left + destination.right) * 0.5f, destination.bottom},
                          destination.height() / 90.0f);
        return;
    }
    const auto& level = portrait.selectForScale(destination.width() / portrait.levels.front().width);
    canvas.drawPbgra(level.pbgra.data(), level.width, level.height, destination);
}

void HumanoidTheme::renderCharacter(Canvas2D& canvas, float dpiScale) {
    if (isStaticVariant()) {
        canvas.setTransform(Mat2D{});
        drawPortrait(canvas, variantIndex_, {0, 0, float(canvas.width()), float(canvas.height())});
        pixelsDirty_ = false;
        return;
    }
    if (model3d_ && model3dVariantIdx_ == variantIndex_) {
        model3d_->renderCharacter(canvas, dpiScale);
        return;
    }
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
    if (vd.isModel3D) {
        ensureVariantLoaded(safeVar);
        return model3d_ ? model3d_->buildGpuScene(outScene, dpiScale) : false;
    }
    if (vd.isStatic || vd.isAniVariant || vd.isSdf3D) return false;
    // Complex vector overlays (Sleep Zzz/bubble, HappyPet hearts, WAKU bubble) use CPU Canvas2D fallback.
    if (expr_ == HumanoidExpr::Sleep || expr_ == HumanoidExpr::HappyPet ||
        (spec_.hasAnyaFx && wakuBubbleAmount_ > 0.05f)) {
        return false;
    }

    ensureVariantLoaded(safeVar);
    const HumanoidStylePack* packPtr = &stylePacks_[safeVar];
    bool isPixel = vd.isPixel;
    if (!packPtr->poses[static_cast<size_t>(HumanoidPose::Idle)].valid()) {
        for (size_t i = 0; i < stylePacks_.size(); ++i) {
            if (stylePacks_[i].poses[static_cast<size_t>(HumanoidPose::Idle)].valid()) {
                packPtr = &stylePacks_[i];
                isPixel = spec_.variants[i].isPixel;
                break;
            }
        }
    }
    const HumanoidStylePack& pack = *packPtr;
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
    const BodyTypeParams bt = bodyTypeParams(bodyType_);
    const float airLift = (chaseOut_.state == ChaseState::PounceAir) ? chaseOut_.airHeight : ao.hopLift;
    const float shScale = chaseOut_.shadowScale;
    const float shAlpha = chaseOut_.shadowAlpha;
    const float targetH = vd.baseHeightDip * bt.heightMul * ((actualCur == HumanoidPose::Sleep) ? 0.88f : 1.0f) * s;
    const WheelRenderState ws = computeWheelRenderState(ao, targetH);
    const float totalLift = std::max(airLift, ws.extraAirLift);
    const float flipLiftNorm = clampf(ws.extraAirLift / std::max(1.0f, 26.0f * s), 0.0f, 1.0f);
    const float effShScale = shScale * (1.0f - 0.30f * flipLiftNorm);
    const float effShAlpha = shAlpha * (1.0f - 0.38f * flipLiftNorm);
    const float groundAo = clampf(1.0f - totalLift / std::max(1.0f, 18.0f * s), 0.0f, 1.0f);
    const float umbraFade = clampf(1.0f - totalLift / std::max(1.0f, 22.0f * s), 0.0f, 1.0f);

    outScene.widthPx = std::max(1, static_cast<int>(std::ceil(w * dpiScale)));
    outScene.heightPx = std::max(1, static_cast<int>(std::ceil(h * dpiScale)));
    outScene.globalAlpha = 255;
    outScene.hasVolumetricScene = true;

    // 2-layer light-offset ground shadow (physical px).
    outScene.shadows.push_back(gpu::GpuSoftShadowCmd{
        (pivot.x + 2.2f * s + totalLift * 0.24f) * dpiScale,
        (pivot.y + 1.6f * s) * dpiScale,
        26.0f * s * effShScale * (1.0f + 0.08f * std::abs((ao.skewX + ws.extraSkewX) * 3.0f)) * dpiScale,
        6.0f * s * effShScale * dpiScale,
        0.12f, 0.12f, 0.20f, 0.18f * effShAlpha
    });
    outScene.shadows.push_back(gpu::GpuSoftShadowCmd{
        (pivot.x + 0.8f * s) * dpiScale,
        (pivot.y + 1.2f * s) * dpiScale,
        14.5f * s * effShScale * dpiScale,
        3.2f * s * effShScale * dpiScale,
        0.10f, 0.10f, 0.18f, 0.20f * effShAlpha * umbraFade
    });

    Mat2D xf = Mat2D::scale(dpiScale, dpiScale);
    xf = Mat2D::multiply(xf, Mat2D::translate(pivot.x + shiverOffset_, pivot.y - totalLift - ao.flipHopDip + ao.breathOffset));
    xf = Mat2D::multiply(xf, Mat2D::rotate(ao.tiltRad));
    xf = Mat2D::multiply(xf, Mat2D::skewX(ao.skewX + ws.extraSkewX));
    if (ws.anyActive) {
        xf = Mat2D::multiply(xf, Mat2D::translate(0.0f, ws.comY));
        xf = Mat2D::multiply(xf, Mat2D::rotate(ws.rollRad));
        xf = Mat2D::multiply(xf, Mat2D::scale(ws.scaleX, ws.scaleY));
        xf = Mat2D::multiply(xf, Mat2D::translate(0.0f, -ws.comY));
    }

    const PoseDrawPlan plan = resolvePoseDrawPlan(pack, vd, ao, ws, sprA, targetH, true);
    if (!plan.spr) return false;
    if (std::abs(plan.extraRotateRad) > 1e-6f) {
        xf = Mat2D::multiply(xf, Mat2D::rotate(plan.extraRotateRad));
    }
    xf = Mat2D::multiply(xf, Mat2D::scale(ao.scaleX * ao.depthScale * plan.localSx, ao.scaleY * ao.depthScale));

    const HumanoidMipSprite* drawSpr = plan.spr;
    const float drawH = plan.drawH;
    const float flipSignX = plan.flipSignX;
    const float headYaw = plan.headYawRad;
    const float bodyYaw = plan.bodyYawRad;
    const float effHeadPitch = plan.headPitchRad;
    const float effBodyPitch = plan.bodyPitchRad;

    std::array<LayeredSpriteDraw, 5> draws{};
    const size_t drawCount = collectLayeredDraws(*drawSpr, drawH, isPixel, ao, ws, draws);
    const float ds = drawH / drawSpr->contentH;

    bool tailDeformed = false, leftWingDeformed = false, rightWingDeformed = false, backHairDeformed = false;
    if (!isPixel && drawSpr->hasComponentLayers) {
        emitDeformedSubLayersGpu(outScene.meshes2D, *drawSpr, xf, ds, bt, ao,
                                 tailDeformed, leftWingDeformed, rightWingDeformed, backHairDeformed);
    }

    for (size_t di = 0; di < drawCount; ++di) {
        const auto& d = draws[di];
        if ((tailDeformed && d.mips == &drawSpr->tailLayer.mips) ||
            (leftWingDeformed && d.mips == &drawSpr->leftWingLayer.mips) ||
            (rightWingDeformed && d.mips == &drawSpr->rightWingLayer.mips) ||
            (backHairDeformed && d.mips == &drawSpr->backHairLayer.mips)) {
            continue;
        }
        if (!d.mips || !d.mips->valid() || !d.surface || d.colorTexId == 0 || d.surfaceTexId == 0) continue;
        Mat2D layerXf = xf;
        const bool hasPivotXf = (std::abs(d.rotateRad) > 1e-5f ||
                                 std::abs(d.scaleX - 1.0f) > 1e-4f ||
                                 std::abs(d.scaleY - 1.0f) > 1e-4f);
        if (hasPivotXf) {
            layerXf = Mat2D::multiply(layerXf, Mat2D::translate(d.localAnchorX, d.localAnchorY));
            if (std::abs(d.rotateRad) > 1e-5f) layerXf = Mat2D::multiply(layerXf, Mat2D::rotate(d.rotateRad));
            if (std::abs(d.scaleX - 1.0f) > 1e-4f || std::abs(d.scaleY - 1.0f) > 1e-4f) {
                layerXf = Mat2D::multiply(layerXf, Mat2D::scale(d.scaleX, d.scaleY));
            }
            layerXf = Mat2D::multiply(layerXf, Mat2D::translate(-d.localAnchorX, -d.localAnchorY));
        }
        const auto& baseLvl = d.mips->levels[0];
        const float dstW = static_cast<float>(baseLvl.width) * ds * bt.widthPad;
        const float dstH = static_cast<float>(baseLvl.height) * ds;
        const float effScale = std::max(0.001f, std::max(std::hypot(layerXf.a, layerXf.b), std::hypot(layerXf.c, layerXf.d)));

        gpu::GpuVolumetricSpriteCmd sc{};
        sc.colorTexId = d.colorTexId;
        sc.surfaceTexId = d.surfaceTexId;
        sc.colorPbgra = baseLvl.pbgra.data();
        sc.colorW = baseLvl.width;
        sc.colorH = baseLvl.height;
        sc.surfaceRgba = d.surface->data.data();
        sc.surfaceDim = SpriteSurfaceMap::kDim;
        sc.matA = layerXf.a; sc.matB = layerXf.b; sc.matC = layerXf.c; sc.matD = layerXf.d;
        sc.matTx = layerXf.tx; sc.matTy = layerXf.ty;
        sc.dstLeft = (d.offsetX - d.pivotX) * ds * bt.widthPad;
        sc.dstTop = (d.offsetY - d.pivotY) * ds;
        sc.dstRight = (d.offsetX + static_cast<float>(baseLvl.width) - d.pivotX) * ds * bt.widthPad;
        sc.dstBottom = (d.offsetY + static_cast<float>(baseLvl.height) - d.pivotY) * ds;
        sc.alpha = 1.0f;
        sc.desaturate = ao.desaturate;
        sc.sharpBilinear = isPixel ? 1.0f : 0.0f;
        sc.sharpPxPerSrcX = std::max(1.0f, (dstW * effScale) / static_cast<float>(std::max(1, baseLvl.width)));
        sc.sharpPxPerSrcY = std::max(1.0f, (dstH * effScale) / static_cast<float>(std::max(1, baseLvl.height)));
        sc.headYawRad = headYaw;
        sc.bodyYawRad = bodyYaw;
        sc.headPitchRad = effHeadPitch;
        sc.bodyPitchRad = effBodyPitch;
        sc.neckV = 0.54f;
        sc.parallaxStrength = (isPixel ? 0.38f : 1.0f) * d.parallaxMul;
        sc.shadeStrength = isPixel ? 0.22f : 1.0f;
        sc.rimStrength = isPixel ? 0.28f : 1.0f;
        sc.groundAo = groundAo;
        sc.flipSignX = flipSignX;
        sc.rimR = lerpf(1.0f, spec_.accentColor.r, 0.25f);
        sc.rimG = lerpf(1.0f, spec_.accentColor.g, 0.25f);
        sc.rimB = lerpf(1.0f, spec_.accentColor.b, 0.25f);
        sc.bodyMode = bt.modeFloat;
        sc.bodyWidthPad = bt.widthPad;
        sc.useRowWarp = (!isPixel && d.useRowWarp);
        if (sc.useRowWarp) {
            sc.rowWarps = d.rowWarps;
        }
        outScene.sprites.push_back(sc);
    }

    if (shouldDrawFacialOverlays(isPixel, *drawSpr, ws.anyActive, ao.useSideView, expr_)) {
        const auto& mainLvl = drawSpr->mips.levels[0];
        const FacialAnimState effFace = resolveEffectiveFacialState(ao.facial, actualCur);
        emitFacialOverlaysGpu(outScene.meshes2D, drawSpr->faceRig, effFace, xf,
                              drawSpr->pivotX, drawSpr->pivotY, ds,
                              bt.widthPad, bt.modeFloat, 1.0f,
                              static_cast<float>(mainLvl.width), static_cast<float>(mainLvl.height));
    }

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

void HumanoidTheme::updateDragProp(const InputSnapshot& input, float dt) {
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
}

LayerRequest HumanoidTheme::propLayerRequest() const {
    LayerRequest req{};
    if (isStaticVariant() || !propActive_ || propAlpha_ <= 0.02f) return req;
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
    if (expr == HumanoidExpr::HappyPet || expr == HumanoidExpr::Excited) {
        ao.facial.lidMode = FacialLidMode::HappyArc;
        ao.facial.blinkClose = 1.0f;
        ao.facial.blushAlpha = (expr == HumanoidExpr::HappyPet) ? 0.80f : 0.52f;
    } else if (expr == HumanoidExpr::Drowsy) {
        ao.facial.lidMode = FacialLidMode::Drowsy;
        ao.facial.blinkClose = 0.52f;
    } else if (expr == HumanoidExpr::Sleep) {
        ao.facial.lidMode = FacialLidMode::ClosedSleep;
        ao.facial.blinkClose = 1.0f;
    } else if (expr == HumanoidExpr::Shock || expr == HumanoidExpr::Petrified) {
        ao.facial.lidMode = FacialLidMode::WideShock;
    } else if (expr == HumanoidExpr::Smug) {
        ao.facial.blushAlpha = 0.36f;
    }
    int rCount = runFrameCount(safeVar);
    if (rCount >= 2) {
        float normC = std::fmod(stridePhase / kTau, 1.0f);
        if (normC < 0.0f) normC += 1.0f;
        ao.runFrameA = static_cast<int>(std::floor(normC * rCount)) % rCount;
        ao.runFrameB = ao.runFrameA;
    }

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

void HumanoidTheme::renderWheelSample(Canvas2D& canvas, int variant, float flipRad, float twirlRad,
                                      float twirlDir, Vec2 pivot, float scale, float dpiScale) {
    const float prevScale = scale_;
    const WheelAxisAnimator prevFlip = wheelFlip_;
    const WheelAxisAnimator prevTwirl = wheelTwirl_;
    scale_ = scale;
    wheelFlip_.reset();
    wheelTwirl_.reset();
    if (std::abs(flipRad) > 1e-4f) {
        wheelFlip_.active = true;
        wheelFlip_.angle = flipRad;
        wheelFlip_.dir = (flipRad >= 0.0f) ? 1.0f : -1.0f;
        wheelFlip_.duration = kTau;
        wheelFlip_.elapsed = std::min(std::abs(flipRad), kTau);
    }
    if (std::abs(twirlRad) > 1e-4f) {
        wheelTwirl_.active = true;
        wheelTwirl_.angle = twirlRad;
        wheelTwirl_.dir = (twirlDir >= 0.0f) ? 1.0f : -1.0f;
        wheelTwirl_.duration = kTau;
        wheelTwirl_.elapsed = std::min(std::abs(twirlRad), kTau);
    }
    HumanoidAnimOutput ao{};
    ao.curPose = HumanoidPose::Idle;
    ao.prevPose = ao.curPose;
    ao.poseCrossfade = 1.0f;
    ao.scaleX = 1.0f;
    ao.scaleY = 1.0f;
    ao.depthScale = 1.0f;
    ao.sideSign = 1.0f;
    renderHumanoid(canvas, pivot, HumanoidExpr::Normal, variant, ao, 0.0f, 1.0f, 1.0f, 0.45f, dpiScale);
    wheelFlip_ = prevFlip;
    wheelTwirl_ = prevTwirl;
    scale_ = prevScale;
}

void HumanoidTheme::renderPropSample(Canvas2D& canvas, Vec2 center, float radius, float rotation,
                                     float timeSec, float dpiScale) const {
    canvas.setTransform(Mat2D::scale(dpiScale, dpiScale));
    drawHumanoidProp(canvas, spec_.propKind, center, radius, rotation, spec_.inkColor, timeSec, 1.0f, true);
}

} // namespace ac
