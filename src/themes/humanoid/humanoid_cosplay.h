#pragma once

#include "humanoid_sprite_pack.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ac {

struct WardrobeItemInfo {
    std::string id;
    std::string displayName;
    std::string outfitName;
    std::string headwearName;
    std::string appendageName;
    bool hasAppendage = false;
    std::string assetSubpath;
};

struct CosplaySelection {
    std::string outfitId;    // "" or baseId => original outfit
    std::string headwearId;  // DeepSeek uses "basin" for the optional bowl, "" or "none" for its headband.
    std::string appendageId; // "" or baseId => original appendage; "none" => hide tail/wings
};

struct ComponentAnchor {
    float x = 0.0f;
    float y = 0.0f;
    bool valid = false;
};

struct RgbaImage {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> pbgra; // Premultiplied BGRA

    bool valid() const {
        return width > 0 && height > 0 &&
               pbgra.size() == static_cast<size_t>(width) * static_cast<size_t>(height) * 4u;
    }
    void allocate(int w, int h) {
        width = w;
        height = h;
        pbgra.assign(static_cast<size_t>(w) * static_cast<size_t>(h) * 4u, 0u);
    }
    bool hasOpaquePixels(uint8_t threshold = 20) const;
};

struct SpriteAnatomy {
    int minX = 0, minY = 0, maxX = 0, maxY = 0;
    int contentW = 0, contentH = 0;
    float faceCenterX = 0.0f;
    float faceMinX = 0.0f;
    float faceMaxX = 0.0f;
    float faceTopY = 0.0f;
    float chinY = 0.0f;
    float faceW = 1.0f;
    float neckX = 0.0f;
    float neckY = 0.0f;
    float footY = 0.0f;
    float bodyH = 1.0f;
    float scalpTopY = 0.0f;
    bool foundFaceSkin = false;
};

struct SplitCharacterLayers {
    SpriteAnatomy anatomy{};
    RgbaImage backHair;
    RgbaImage tail;
    RgbaImage leftWing;
    RgbaImage rightWing;
    RgbaImage outfit;
    RgbaImage headFace;
    RgbaImage headwear;
    ComponentAnchor backHairAnchor{};
    ComponentAnchor tailAnchor{};
    ComponentAnchor leftWingAnchor{};
    ComponentAnchor rightWingAnchor{};
};

struct LayeredCosplayResult {
    RgbaImage mainBody;
    RgbaImage backHair;
    RgbaImage tail;
    RgbaImage leftWing;
    RgbaImage rightWing;
    ComponentAnchor backHairAnchor{};
    ComponentAnchor tailAnchor{};
    ComponentAnchor leftWingAnchor{};
    ComponentAnchor rightWingAnchor{};
    AppendageKind appendageKind = AppendageKind::None;
    bool valid() const { return mainBody.valid(); }
};

struct CosplayComposeParams {
    std::string_view baseId;
    std::string_view outfitId;
    std::string_view headwearId;
    std::string_view appendageId;
    HumanoidPose pose = HumanoidPose::Idle;
    int runFrameIndex = 0;
    bool isPixel = false;
};

const std::vector<WardrobeItemInfo>& cosplayCatalog();
const WardrobeItemInfo* findWardrobeItem(std::string_view id);

std::string normalizeCosplayId(std::string_view baseId, std::string_view requestedId, bool allowNone);
std::string normalizeAppendageId(std::string_view baseId, std::string_view requestedId);

RgbaImage stripStickerHalo(const RgbaImage& src);
RgbaImage applyStickerHalo(const RgbaImage& src, int radiusPx = 2);

SpriteAnatomy analyzeSpriteAnatomy(const RgbaImage& clean, std::string_view characterId);
SplitCharacterLayers splitCharacterSprite(const RgbaImage& raw, std::string_view characterId,
                                          bool isPixel, const RgbaImage* crownFallback = nullptr);

LayeredCosplayResult composeCosplayLayered(const RgbaImage& baseRaw,
                                           const RgbaImage* outfitDonorRaw,
                                           const RgbaImage* headwearDonorRaw,
                                           const RgbaImage* appendageDonorRaw,
                                           const RgbaImage* baseCrownFallbackRaw,
                                           const CosplayComposeParams& params);

RgbaImage composeCosplayImage(const RgbaImage& baseRaw,
                              const RgbaImage* outfitDonorRaw,
                              const RgbaImage* headwearDonorRaw,
                              const RgbaImage* baseCrownFallbackRaw,
                              const CosplayComposeParams& params,
                              const RgbaImage* appendageDonorRaw = nullptr);

bool buildArticulatedLayersForStylePack(std::string_view baseId,
                                        bool isPixel,
                                        HumanoidStylePack& inOutPack);

bool applyCosplayToStylePack(std::string_view baseId,
                             std::string_view styleSubdir,
                             bool isPixel,
                             const CosplaySelection& selection,
                             const PngDecodeFn& pngDecoder,
                             HumanoidStylePack& inOutPack);

// Loads a single pose image for inspection/testing from theme search dirs.
bool loadWardrobePoseImage(std::string_view characterId,
                           std::string_view styleSubdir,
                           HumanoidPose pose,
                           int runFrameIndex,
                           const PngDecodeFn& pngDecoder,
                           RgbaImage& outImg);

} // namespace ac
