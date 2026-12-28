#pragma once

#include "humanoid_cosplay.h"

#include <cstdint>
#include <filesystem>
#include <string_view>
#include <vector>

namespace ac::cosplay_internal {

enum class HeadwearKind : uint8_t {
    IronBasin,
    SideDaisy,
    CatEarsStar,
    DragonHorns,
    HornCones
};

enum class OutfitMaskKind : uint8_t {
    ColorHairBfs,
    CodexEnvelope
};

struct WardrobeRule {
    HeadwearKind headwear = HeadwearKind::HornCones;
    OutfitMaskKind outfitMask = OutfitMaskKind::ColorHairBfs;
    bool hasTailOrWings = false;
    bool hasStickerHalo = true;
    bool isSideHeadwear = false;
    float anchorOffsetXRatio = 0.0f;
    float anchorOffsetYRatio = 0.0f;
};

WardrobeRule ruleForCharacter(std::string_view id);
AppendageKind appendageKindForId(std::string_view id);

void copyPixel(uint8_t* dst, const uint8_t* src);
void compositeOver(uint8_t* dst, const uint8_t* src);
void blitTransformed(RgbaImage& dst, const RgbaImage& src,
                     float srcAnchorX, float srcAnchorY,
                     float dstAnchorX, float dstAnchorY,
                     float scaleX, float scaleY, bool nearest);

void sealInteriorHeadHoles(RgbaImage& img, const SpriteAnatomy& bAn, float ox, float oy);
SplitCharacterLayers splitCharacterSpriteImpl(const RgbaImage& raw, std::string_view characterId,
                                              bool isPixel, const RgbaImage* crownFallback,
                                              bool keepHeadwearInHead);

bool loadImageFromPath(const std::filesystem::path& fp, const PngDecodeFn& pngDecoder, RgbaImage& outImg);
HumanoidMipSprite buildMipSpriteFromImage(RgbaImage img);
std::vector<const char*> candidateFilenamesForPose(HumanoidPose pose, int runFrameIdx);
RgbaImage imageFromMipSprite(const HumanoidMipSprite& spr);

} // namespace ac::cosplay_internal
