#include "humanoid_cosplay_internal.h"

#include "core/math_utils.h"
#include "platform/platform.h"

#include <algorithm>
#include <cstring>
#include <filesystem>

namespace ac {

namespace {

using namespace cosplay_internal;

bool stripSourceHeadwear(const CosplayComposeParams& params) {
    // The original stickers already wear the bowl, except for the clean action pose.
    if (params.baseId == "deepseek") {
        return params.pose != HumanoidPose::Action && params.headwearId != "basin";
    }
    return params.headwearId == "none";
}

bool useHeadwearDonor(const CosplayComposeParams& params, const RgbaImage* donor) {
    if (!donor || !donor->valid()) return false;
    if (params.baseId == "deepseek") {
        return params.pose == HumanoidPose::Action && params.headwearId == "basin";
    }
    return !params.headwearId.empty() && params.headwearId != "none" && params.headwearId != params.baseId;
}

RgbaImage cropLayerRect(const RgbaImage& img, int minX, int minY, int outW, int outH) {
    if (!img.valid()) return {};
    RgbaImage cropped;
    cropped.allocate(outW, outH);
    for (int y = 0; y < outH; ++y) {
        std::memcpy(cropped.pbgra.data() + static_cast<size_t>(y) * outW * 4,
                    img.pbgra.data() + (static_cast<size_t>(minY + y) * img.width + minX) * 4,
                    static_cast<size_t>(outW) * 4);
    }
    return cropped;
}

void computeOpaqueBounds(const RgbaImage& img, int& minX, int& minY, int& maxX, int& maxY) {
    if (!img.valid()) return;
    for (int y = 0; y < img.height; ++y) {
        for (int x = 0; x < img.width; ++x) {
            if (img.pbgra[(static_cast<size_t>(y) * img.width + x) * 4 + 3] >= 8) {
                minX = std::min(minX, x);
                maxX = std::max(maxX, x);
                minY = std::min(minY, y);
                maxY = std::max(maxY, y);
            }
        }
    }
}

} // namespace

LayeredCosplayResult composeCosplayLayered(const RgbaImage& baseRaw,
                                           const RgbaImage* outfitDonorRaw,
                                           const RgbaImage* headwearDonorRaw,
                                           const RgbaImage* appendageDonorRaw,
                                           const RgbaImage* baseCrownFallbackRaw,
                                           const CosplayComposeParams& params) {
    LayeredCosplayResult out{};
    if (!baseRaw.valid()) return out;

    const bool swapOutfit = (outfitDonorRaw != nullptr && outfitDonorRaw->valid() &&
                             !params.outfitId.empty() && params.outfitId != params.baseId);
    const bool stripHeadwear = stripSourceHeadwear(params);
    const bool swapHeadwear = useHeadwearDonor(params, headwearDonorRaw);
    const bool stripAppendage = (params.appendageId == "none");
    const bool swapAppendage = (appendageDonorRaw != nullptr && appendageDonorRaw->valid() &&
                                !stripAppendage && !params.appendageId.empty() && params.appendageId != params.baseId);

    const bool keepHeadwearInHead = (!swapHeadwear && !stripHeadwear) ||
                                  (params.baseId == "deepseek" && params.pose == HumanoidPose::Action);
    const RgbaImage* useCrown = keepHeadwearInHead ? nullptr : baseCrownFallbackRaw;
    SplitCharacterLayers base = splitCharacterSpriteImpl(baseRaw, params.baseId, params.isPixel, useCrown, keepHeadwearInHead);
    const SpriteAnatomy& bAn = base.anatomy;

    const int padX = std::max(14, static_cast<int>(baseRaw.width * 0.24f));
    const int padTop = std::max(12, static_cast<int>(baseRaw.height * 0.14f));
    const int padBot = 6;
    const int outW = baseRaw.width + padX * 2;
    const int outH = baseRaw.height + padTop + padBot;
    const float ox = static_cast<float>(padX);
    const float oy = static_cast<float>(padTop);

    RgbaImage backHairC, tailC, leftWingC, rightWingC, mainC;
    backHairC.allocate(outW, outH);
    tailC.allocate(outW, outH);
    leftWingC.allocate(outW, outH);
    rightWingC.allocate(outW, outH);
    mainC.allocate(outW, outH);

    // 1. Base back hair (always preserved from base character)
    blitTransformed(backHairC, base.backHair, 0.0f, 0.0f, ox, oy, 1.0f, 1.0f, true);
    out.backHairAnchor = {ox + base.backHairAnchor.x, oy + base.backHairAnchor.y, base.backHairAnchor.valid};

    // 2. Appendage layers (base, swapped donor, or hidden)
    if (swapAppendage) {
        SplitCharacterLayers appDonor = splitCharacterSpriteImpl(*appendageDonorRaw, params.appendageId, params.isPixel, nullptr, true);
        const SpriteAnatomy& aAn = appDonor.anatomy;
        const float appScale = clampf(bAn.bodyH / std::max(24.0f, aAn.bodyH), 0.72f, 1.38f);
        const float faceScale = clampf(bAn.faceW / std::max(20.0f, aAn.faceW), 0.72f, 1.38f);
        const float wingScale = clampf(lerpf(appScale, faceScale, 0.45f), 0.72f, 1.38f);
        if (appDonor.tail.hasOpaquePixels()) {
            const float dstTx = ox + bAn.neckX;
            const float dstTy = oy + bAn.neckY + bAn.bodyH * 0.65f;
            blitTransformed(tailC, appDonor.tail,
                            appDonor.tailAnchor.valid ? appDonor.tailAnchor.x : aAn.neckX,
                            appDonor.tailAnchor.valid ? appDonor.tailAnchor.y : (aAn.neckY + aAn.bodyH * 0.65f),
                            dstTx, dstTy, appScale, appScale, params.isPixel);
            out.tailAnchor = {dstTx, dstTy, true};
        }
        if (appDonor.leftWing.hasOpaquePixels()) {
            const float dstLx = ox + bAn.neckX - bAn.faceW * 0.36f;
            const float dstLy = oy + bAn.neckY + bAn.bodyH * 0.18f;
            blitTransformed(leftWingC, appDonor.leftWing,
                            appDonor.leftWingAnchor.valid ? appDonor.leftWingAnchor.x : (aAn.neckX - aAn.faceW * 0.36f),
                            appDonor.leftWingAnchor.valid ? appDonor.leftWingAnchor.y : (aAn.neckY + aAn.bodyH * 0.18f),
                            dstLx, dstLy, wingScale, wingScale, params.isPixel);
            out.leftWingAnchor = {dstLx, dstLy, true};
        }
        if (appDonor.rightWing.hasOpaquePixels()) {
            const float dstRx = ox + bAn.neckX + bAn.faceW * 0.36f;
            const float dstRy = oy + bAn.neckY + bAn.bodyH * 0.18f;
            blitTransformed(rightWingC, appDonor.rightWing,
                            appDonor.rightWingAnchor.valid ? appDonor.rightWingAnchor.x : (aAn.neckX + aAn.faceW * 0.36f),
                            appDonor.rightWingAnchor.valid ? appDonor.rightWingAnchor.y : (aAn.neckY + aAn.bodyH * 0.18f),
                            dstRx, dstRy, wingScale, wingScale, params.isPixel);
            out.rightWingAnchor = {dstRx, dstRy, true};
        }
        out.appendageKind = appendageKindForId(params.appendageId);
    } else if (!stripAppendage) {
        if (base.tail.hasOpaquePixels()) {
            blitTransformed(tailC, base.tail, 0.0f, 0.0f, ox, oy, 1.0f, 1.0f, true);
            out.tailAnchor = {ox + base.tailAnchor.x, oy + base.tailAnchor.y, base.tailAnchor.valid};
        }
        if (base.leftWing.hasOpaquePixels()) {
            blitTransformed(leftWingC, base.leftWing, 0.0f, 0.0f, ox, oy, 1.0f, 1.0f, true);
            out.leftWingAnchor = {ox + base.leftWingAnchor.x, oy + base.leftWingAnchor.y, base.leftWingAnchor.valid};
        }
        if (base.rightWing.hasOpaquePixels()) {
            blitTransformed(rightWingC, base.rightWing, 0.0f, 0.0f, ox, oy, 1.0f, 1.0f, true);
            out.rightWingAnchor = {ox + base.rightWingAnchor.x, oy + base.rightWingAnchor.y, base.rightWingAnchor.valid};
        }
        if (out.tailAnchor.valid || out.leftWingAnchor.valid || out.rightWingAnchor.valid) {
            out.appendageKind = appendageKindForId(params.baseId);
        }
    }

    // 3. Outfit + headFace + headwear onto mainC
    if (swapOutfit) {
        SplitCharacterLayers donor = splitCharacterSpriteImpl(*outfitDonorRaw, params.outfitId, params.isPixel, nullptr, true);
        const SpriteAnatomy& dAn = donor.anatomy;
        const float scaleY = clampf(bAn.bodyH / std::max(20.0f, dAn.bodyH), 0.78f, 1.28f);
        const float faceRatio = clampf(bAn.faceW / std::max(20.0f, dAn.faceW), 0.80f, 1.25f);
        const float scaleX = clampf(lerpf(scaleY, faceRatio, 0.45f), 0.78f, 1.28f);
        blitTransformed(mainC, donor.outfit, dAn.neckX, dAn.neckY,
                        ox + bAn.neckX, oy + bAn.neckY - 2.0f, scaleX, scaleY, params.isPixel);
    } else {
        blitTransformed(mainC, base.outfit, 0.0f, 0.0f, ox, oy, 1.0f, 1.0f, true);
    }
    blitTransformed(mainC, base.headFace, 0.0f, 0.0f, ox, oy, 1.0f, 1.0f, true);

    if (swapHeadwear) {
        const auto donorId = params.headwearId == "basin" ? std::string_view("deepseek") : params.headwearId;
        SplitCharacterLayers hwDonor = splitCharacterSpriteImpl(*headwearDonorRaw, donorId, params.isPixel, nullptr, true);
        const SpriteAnatomy& hAn = hwDonor.anatomy;
        const WardrobeRule hwRule = ruleForCharacter(donorId);
        const float hwScale = clampf(bAn.faceW / std::max(20.0f, hAn.faceW), 0.72f, 1.38f);
        if (hwRule.isSideHeadwear) {
            const float srcAx = hAn.faceCenterX + hAn.faceW * hwRule.anchorOffsetXRatio;
            const float srcAy = hAn.faceTopY + hAn.faceW * hwRule.anchorOffsetYRatio;
            const float dstAx = ox + bAn.faceCenterX + bAn.faceW * hwRule.anchorOffsetXRatio;
            const float dstAy = oy + bAn.faceTopY + bAn.faceW * hwRule.anchorOffsetYRatio;
            blitTransformed(mainC, hwDonor.headwear, srcAx, srcAy, dstAx, dstAy, hwScale, hwScale, params.isPixel);
        } else {
            blitTransformed(mainC, hwDonor.headwear, hAn.faceCenterX, hAn.scalpTopY,
                            ox + bAn.faceCenterX, oy + bAn.scalpTopY + 1.0f, hwScale, hwScale, params.isPixel);
        }
    }

    int minX = outW, minY = outH, maxX = -1, maxY = -1;
    computeOpaqueBounds(backHairC, minX, minY, maxX, maxY);
    computeOpaqueBounds(tailC, minX, minY, maxX, maxY);
    computeOpaqueBounds(leftWingC, minX, minY, maxX, maxY);
    computeOpaqueBounds(rightWingC, minX, minY, maxX, maxY);
    computeOpaqueBounds(mainC, minX, minY, maxX, maxY);
    if (maxX < minX || maxY < minY) {
        out.mainBody = baseRaw;
        return out;
    }

    const int margin = params.isPixel ? 2 : 5;
    minX = std::max(0, minX - margin);
    minY = std::max(0, minY - margin);
    maxX = std::min(outW - 1, maxX + margin);
    maxY = std::min(outH - 1, maxY + margin);
    const int cw = maxX - minX + 1;
    const int ch = maxY - minY + 1;

    out.mainBody = cropLayerRect(mainC, minX, minY, cw, ch);
    sealInteriorHeadHoles(out.mainBody, bAn, ox - static_cast<float>(minX), oy - static_cast<float>(minY));

    // Also seal any tiny seam pockets enclosed between backHair and mainBody around lower cheeks/neck.
    if (backHairC.hasOpaquePixels()) {
        out.backHair = cropLayerRect(backHairC, minX, minY, cw, ch);
        out.backHairAnchor.x -= static_cast<float>(minX);
        out.backHairAnchor.y -= static_cast<float>(minY);
        tuckSubLayerIntoBody(out.backHair.pbgra, out.mainBody.pbgra, cw, ch, 6);

        RgbaImage combo;
        combo.allocate(cw, ch);
        const size_t cn = static_cast<size_t>(cw) * ch;
        for (size_t i = 0; i < cn; ++i) {
            copyPixel(combo.pbgra.data() + i * 4, out.backHair.pbgra.data() + i * 4);
            compositeOver(combo.pbgra.data() + i * 4, out.mainBody.pbgra.data() + i * 4);
        }
        sealInteriorHeadHoles(combo, bAn, ox - static_cast<float>(minX), oy - static_cast<float>(minY));
        for (size_t i = 0; i < cn; ++i) {
            if (out.mainBody.pbgra[i * 4 + 3] < 32u && out.backHair.pbgra[i * 4 + 3] < 32u &&
                combo.pbgra[i * 4 + 3] >= 32u) {
                copyPixel(out.backHair.pbgra.data() + i * 4, combo.pbgra.data() + i * 4);
            }
        }
        tuckSubLayerIntoBody(out.backHair.pbgra, out.mainBody.pbgra, cw, ch, 9);
    }
    if (tailC.hasOpaquePixels()) {
        out.tail = cropLayerRect(tailC, minX, minY, cw, ch);
        out.tailAnchor.x -= static_cast<float>(minX);
        out.tailAnchor.y -= static_cast<float>(minY);
        tuckSubLayerIntoBody(out.tail.pbgra, out.mainBody.pbgra, cw, ch, 5);
    }
    if (leftWingC.hasOpaquePixels()) {
        out.leftWing = cropLayerRect(leftWingC, minX, minY, cw, ch);
        out.leftWingAnchor.x -= static_cast<float>(minX);
        out.leftWingAnchor.y -= static_cast<float>(minY);
        tuckSubLayerIntoBody(out.leftWing.pbgra, out.mainBody.pbgra, cw, ch, 5);
    }
    if (rightWingC.hasOpaquePixels()) {
        out.rightWing = cropLayerRect(rightWingC, minX, minY, cw, ch);
        out.rightWingAnchor.x -= static_cast<float>(minX);
        out.rightWingAnchor.y -= static_cast<float>(minY);
        tuckSubLayerIntoBody(out.rightWing.pbgra, out.mainBody.pbgra, cw, ch, 5);
    }
    return out;
}

RgbaImage composeCosplayImage(const RgbaImage& baseRaw,
                              const RgbaImage* outfitDonorRaw,
                              const RgbaImage* headwearDonorRaw,
                              const RgbaImage* baseCrownFallbackRaw,
                              const CosplayComposeParams& params,
                              const RgbaImage* appendageDonorRaw) {
    if (!baseRaw.valid()) return {};
    const bool swapOutfit = (outfitDonorRaw != nullptr && outfitDonorRaw->valid() &&
                             !params.outfitId.empty() && params.outfitId != params.baseId);
    const bool stripHeadwear = stripSourceHeadwear(params);
    const bool swapHeadwear = useHeadwearDonor(params, headwearDonorRaw);
    const bool stripAppendage = (params.appendageId == "none");
    const bool swapAppendage = (appendageDonorRaw != nullptr && appendageDonorRaw->valid() &&
                                !stripAppendage && !params.appendageId.empty() && params.appendageId != params.baseId);
    if (!swapOutfit && !swapHeadwear && !stripHeadwear && !stripAppendage && !swapAppendage) {
        return baseRaw;
    }

    LayeredCosplayResult layered = composeCosplayLayered(
        baseRaw, outfitDonorRaw, headwearDonorRaw, appendageDonorRaw, baseCrownFallbackRaw, params);
    if (!layered.valid()) return baseRaw;

    RgbaImage flat;
    flat.allocate(layered.mainBody.width, layered.mainBody.height);
    const size_t n = static_cast<size_t>(flat.width) * flat.height;
    auto blendIn = [&](const RgbaImage& layer) {
        if (!layer.valid() || layer.width != flat.width || layer.height != flat.height) return;
        for (size_t i = 0; i < n; ++i) {
            compositeOver(flat.pbgra.data() + i * 4, layer.pbgra.data() + i * 4);
        }
    };
    blendIn(layered.tail);
    blendIn(layered.leftWing);
    blendIn(layered.rightWing);
    blendIn(layered.backHair);
    blendIn(layered.mainBody);

    const WardrobeRule baseRule = ruleForCharacter(params.baseId);
    if (!params.isPixel && baseRule.hasStickerHalo) {
        return applyStickerHalo(flat, 2);
    }
    return flat;
}

bool buildArticulatedLayersForStylePack(std::string_view baseId,
                                        bool isPixel,
                                        HumanoidStylePack& inOutPack) {
    if (isPixel || !inOutPack.anyLoaded()) return false;
    bool builtAny = false;
    for (size_t pi = 0; pi < static_cast<size_t>(HumanoidPose::Count); ++pi) {
        HumanoidPoseClip& clip = inOutPack.poses[pi];
        for (size_t fi = 0; fi < clip.frames.size(); ++fi) {
            HumanoidMipSprite& spr = clip.frames[fi];
            if (!spr.valid() || spr.hasComponentLayers) continue;

            RgbaImage fullRaw = imageFromMipSprite(spr);
            SplitCharacterLayers layers = splitCharacterSpriteImpl(fullRaw, baseId, false, nullptr, true);
            const bool hasAny = layers.backHair.hasOpaquePixels() || layers.tail.hasOpaquePixels() ||
                                layers.leftWing.hasOpaquePixels() || layers.rightWing.hasOpaquePixels();
            if (!hasAny) continue;

            const int w = layers.headFace.width;
            const int h = layers.headFace.height;
            RgbaImage mainBody;
            mainBody.allocate(w, h);
            const size_t n = static_cast<size_t>(w) * h;
            for (size_t i = 0; i < n; ++i) {
                if (layers.outfit.valid()) compositeOver(mainBody.pbgra.data() + i * 4, layers.outfit.pbgra.data() + i * 4);
                if (layers.headFace.valid()) compositeOver(mainBody.pbgra.data() + i * 4, layers.headFace.pbgra.data() + i * 4);
            }
            if (!mainBody.hasOpaquePixels()) continue;
            sealInteriorHeadHoles(mainBody, layers.anatomy, 0.0f, 0.0f);

            if (layers.backHair.hasOpaquePixels()) {
                tuckSubLayerIntoBody(layers.backHair.pbgra, mainBody.pbgra, w, h, 6);
                populateHumanoidSubLayer(w, h, std::move(layers.backHair.pbgra),
                                         layers.backHairAnchor.x, layers.backHairAnchor.y, spr.backHairLayer);
            }
            if (layers.tail.hasOpaquePixels()) {
                tuckSubLayerIntoBody(layers.tail.pbgra, mainBody.pbgra, w, h, 5);
                populateHumanoidSubLayer(w, h, std::move(layers.tail.pbgra),
                                         layers.tailAnchor.x, layers.tailAnchor.y, spr.tailLayer);
            }
            if (layers.leftWing.hasOpaquePixels()) {
                tuckSubLayerIntoBody(layers.leftWing.pbgra, mainBody.pbgra, w, h, 5);
                populateHumanoidSubLayer(w, h, std::move(layers.leftWing.pbgra),
                                         layers.leftWingAnchor.x, layers.leftWingAnchor.y, spr.leftWingLayer);
            }
            if (layers.rightWing.hasOpaquePixels()) {
                tuckSubLayerIntoBody(layers.rightWing.pbgra, mainBody.pbgra, w, h, 5);
                populateHumanoidSubLayer(w, h, std::move(layers.rightWing.pbgra),
                                         layers.rightWingAnchor.x, layers.rightWingAnchor.y, spr.rightWingLayer);
            }
            if (spr.tailLayer.valid() || spr.leftWingLayer.valid() || spr.rightWingLayer.valid()) {
                spr.appendageKind = appendageKindForId(baseId);
            }

            spr.surface.buildFromPbgra(w, h, mainBody.pbgra.data());
            spr.mips.build(w, h, std::move(mainBody.pbgra));
            spr.colorTexId = allocHumanoidSpriteTexId();
            spr.surfaceTexId = allocHumanoidSpriteTexId();
            spr.hasComponentLayers = true;
            builtAny = true;
        }
    }
    return builtAny;
}

bool loadWardrobePoseImage(std::string_view characterId,
                           std::string_view styleSubdir,
                           HumanoidPose pose,
                           int runFrameIndex,
                           const PngDecodeFn& pngDecoder,
                           RgbaImage& outImg) {
    outImg = {};
    const WardrobeItemInfo* item = findWardrobeItem(characterId);
    if (!item || !pngDecoder || styleSubdir.empty()) return false;

    const auto fnames = candidateFilenamesForPose(pose, runFrameIndex);
    const auto dirs = platform::themeSearchDirs();
    for (const auto& dir : dirs) {
        std::filesystem::path styleDir = dir / pathFromUtf8(item->assetSubpath) / styleSubdir;
        for (const char* fname : fnames) {
            if (loadImageFromPath(styleDir / fname, pngDecoder, outImg)) {
                return true;
            }
        }
    }
    // Non-standard style packs seamlessly fall back to donor "hd" assets when a pose is omitted.
    if (styleSubdir != "hd" && styleSubdir != "pixel") {
        for (const auto& dir : dirs) {
            std::filesystem::path hdDir = dir / pathFromUtf8(item->assetSubpath) / "hd";
            for (const char* fname : fnames) {
                if (loadImageFromPath(hdDir / fname, pngDecoder, outImg)) {
                    return true;
                }
            }
        }
    }
    return false;
}

bool applyCosplayToStylePack(std::string_view baseId,
                             std::string_view styleSubdir,
                             bool isPixel,
                             const CosplaySelection& selection,
                             const PngDecodeFn& pngDecoder,
                             HumanoidStylePack& inOutPack) {
    const std::string outfitId = normalizeCosplayId(baseId, selection.outfitId, false);
    const std::string headwearId = normalizeCosplayId(baseId, selection.headwearId, true);
    const std::string appendageId = normalizeAppendageId(baseId, selection.appendageId);
    if (baseId != "deepseek" && outfitId.empty() && headwearId.empty() && appendageId.empty()) return false;
    if (!inOutPack.anyLoaded() || !pngDecoder) return false;

    // DeepSeek's action.png has no iron basin, providing clean unobstructed crown hair!
    RgbaImage baseCrownFallback;
    if (baseId == "deepseek" && headwearId != "basin") {
        loadWardrobePoseImage(baseId, styleSubdir, HumanoidPose::Action, 0, pngDecoder, baseCrownFallback);
    }

    for (size_t pi = 0; pi < static_cast<size_t>(HumanoidPose::Count); ++pi) {
        auto pose = static_cast<HumanoidPose>(pi);
        HumanoidPoseClip& clip = inOutPack.poses[pi];
        for (size_t fi = 0; fi < clip.frames.size(); ++fi) {
            if (!clip.frames[fi].valid()) continue;
            // Only pre-split packs need the original file to recover hair and tail.
            RgbaImage baseImg;
            if (!clip.frames[fi].hasComponentLayers ||
                !loadWardrobePoseImage(baseId, styleSubdir, pose, static_cast<int>(fi), pngDecoder, baseImg)) {
                baseImg = imageFromMipSprite(clip.frames[fi]);
            }

            RgbaImage outfitDonor;
            const RgbaImage* outfitPtr = nullptr;
            if (!outfitId.empty()) {
                if (loadWardrobePoseImage(outfitId, styleSubdir, pose, static_cast<int>(fi), pngDecoder, outfitDonor)) {
                    outfitPtr = &outfitDonor;
                }
            }

            RgbaImage hwDonor;
            const RgbaImage* hwPtr = nullptr;
            if (headwearId == "basin") {
                if (pose == HumanoidPose::Action &&
                    loadWardrobePoseImage(baseId, styleSubdir, HumanoidPose::Idle, 0, pngDecoder, hwDonor)) {
                    hwPtr = &hwDonor;
                }
            } else if (!headwearId.empty() && headwearId != "none") {
                HumanoidPose hwPose = (headwearId == "deepseek" && pose == HumanoidPose::Action)
                    ? HumanoidPose::Idle : pose;
                if (loadWardrobePoseImage(headwearId, styleSubdir, hwPose, static_cast<int>(fi), pngDecoder, hwDonor)) {
                    hwPtr = &hwDonor;
                }
            }

            RgbaImage appDonor;
            const RgbaImage* appPtr = nullptr;
            if (!appendageId.empty() && appendageId != "none") {
                if (loadWardrobePoseImage(appendageId, styleSubdir, pose, static_cast<int>(fi), pngDecoder, appDonor)) {
                    appPtr = &appDonor;
                }
            }

            CosplayComposeParams cp{};
            cp.baseId = baseId;
            cp.outfitId = outfitId;
            cp.headwearId = headwearId;
            cp.appendageId = appendageId;
            cp.pose = pose;
            cp.runFrameIndex = static_cast<int>(fi);
            cp.isPixel = isPixel;

            auto tryPopulateSubLayer = [baseId](int w, int h, RgbaImage& img, const ComponentAnchor& anchor,
                                          HumanoidSubLayer& dst) {
                if (!img.valid() || !img.hasOpaquePixels()) return;
                if (baseId == "deepseek") {
                    // The body warp uses normalized full-sprite coordinates. Keep the
                    // origin shared by all three layers, even on the short-leg presets.
                    dst.surface.buildFromPbgra(w, h, img.pbgra.data());
                    dst.mips.build(w, h, std::move(img.pbgra));
                    dst.colorTexId = allocHumanoidSpriteTexId();
                    dst.surfaceTexId = allocHumanoidSpriteTexId();
                    dst.rootX = anchor.x;
                    dst.rootY = anchor.y;
                    return;
                }
                populateHumanoidSubLayer(w, h, std::move(img.pbgra), anchor.x, anchor.y, dst);
            };

            if (isPixel) {
                RgbaImage composed = composeCosplayImage(
                    baseImg, outfitPtr, hwPtr,
                    baseCrownFallback.valid() ? &baseCrownFallback : nullptr,
                    cp, appPtr);
                if (!composed.valid()) continue;
                HumanoidMipSprite nextSpr = buildMipSpriteFromImage(std::move(composed));
                if (nextSpr.valid()) {
                    clip.frames[fi] = std::move(nextSpr);
                }
                continue;
            }

            LayeredCosplayResult layered = composeCosplayLayered(
                baseImg, outfitPtr, hwPtr, appPtr,
                baseCrownFallback.valid() ? &baseCrownFallback : nullptr,
                cp);
            if (!layered.valid()) continue;
            HumanoidMipSprite nextSpr = buildMipSpriteFromImage(std::move(layered.mainBody));
            if (!nextSpr.valid()) continue;

            const int w = nextSpr.mips.levels[0].width;
            const int h = nextSpr.mips.levels[0].height;
            tryPopulateSubLayer(w, h, layered.backHair,  layered.backHairAnchor,  nextSpr.backHairLayer);
            tryPopulateSubLayer(w, h, layered.tail,      layered.tailAnchor,      nextSpr.tailLayer);
            tryPopulateSubLayer(w, h, layered.leftWing,  layered.leftWingAnchor,  nextSpr.leftWingLayer);
            tryPopulateSubLayer(w, h, layered.rightWing, layered.rightWingAnchor, nextSpr.rightWingLayer);
            nextSpr.appendageKind = layered.appendageKind;
            nextSpr.hasComponentLayers = nextSpr.backHairLayer.valid() || nextSpr.tailLayer.valid() ||
                                         nextSpr.leftWingLayer.valid() || nextSpr.rightWingLayer.valid();
            clip.frames[fi] = std::move(nextSpr);
        }
    }
    return true;
}

} // namespace ac
