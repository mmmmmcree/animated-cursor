#pragma once

#include "core/ani_loader.h"
#include "core/canvas2d.h"
#include "core/chase_physics.h"
#include "core/types.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace ac {

enum class HumanoidPose : uint8_t {
    Idle = 0,
    Run,
    Pounce,
    Action,
    Sleep,
    Smug,
    HoldProp,
    Shock,
    Peek,
    Count
};

enum class HumanoidExpr : uint8_t {
    Normal = 0,
    Excited,
    Smug,
    HappyPet,
    HoldProp,
    Shock,
    Petrified,
    Peek,
    Drowsy,
    Sleep
};

enum class HumanoidPropKind : uint8_t {
    WafflePeanut = 0,
    GeminiStar,
    ClaudeCrab,
    CodexBadge,
    DeepSeekBowl
};

struct HumanoidVariantDef {
    std::string name;
    std::string styleSubdir;   // e.g. "hd" or "pixel"
    bool isPixel = false;
    bool isAniVariant = false;
    int aniIdleIndex = 0;
    float baseHeightDip = 90.0f;
    bool isSdf3D = false;
    bool isModel3D = false;
    std::string model3dRelPath;
    bool isStatic = false;  // Fixed model render, separate from pose and accessory layers.
};

struct HumanoidSpec {
    std::string id;
    std::string displayName;
    std::string description;
    std::string assetSubpath;  // Relative to themes/, e.g. "anya" or "agents/deepseek"
    ColorF accentColor = ColorF::fromHex(0xFF8FAB);
    ColorF inkColor = ColorF::fromHex(0x2D2354);
    ColorF sparkleColor = ColorF::fromHex(0xFFD166);
    HumanoidPropKind propKind = HumanoidPropKind::WafflePeanut;
    ChaseProfile chaseProfile = ChaseProfile::chibiAgent();
    std::vector<HumanoidVariantDef> variants;
    bool supportsCornerStripToggle = false;
    bool hasAnyaFx = false;    // WAKU bubble, peanut crumbs, sleep bubble, dread aura, petrified stone desat
    bool hasAniFallback = false;
};

enum class AppendageKind : uint8_t {
    None = 0,
    WhaleTail,
    DragonWingsTail,
    CatTail
};

struct HumanoidSubLayer {
    SpriteMipChain mips;
    SpriteSurfaceMap surface;
    uint64_t colorTexId = 0;
    uint64_t surfaceTexId = 0;
    float offsetX = 0.0f; // Cropped sub-layer top-left inside main sprite mip-0 canvas
    float offsetY = 0.0f;
    float rootX = 0.0f;   // Source mip-0 px coordinate inside main sprite canvas
    float rootY = 0.0f;
    bool valid() const { return mips.valid(); }
    void clear() {
        mips.levels.clear();
        mips.levels.shrink_to_fit();
        surface.data.clear();
        surface.data.shrink_to_fit();
        colorTexId = 0;
        surfaceTexId = 0;
        offsetX = offsetY = 0.0f;
        rootX = rootY = 0.0f;
    }
};

struct HumanoidFaceRig {
    bool valid = false;
    Vec2 eyeL{}, eyeR{}; // Coordinates in mip-0 source pixel space of main sprite
    float eyeRx = 0.0f;
    float eyeRy = 0.0f;
    ColorF skinColor{1.0f, 0.94f, 0.90f, 1.0f};
    ColorF lashColor{0.18f, 0.14f, 0.22f, 1.0f};
    ColorF blushColor{1.0f, 0.56f, 0.68f, 0.42f};
};

struct HumanoidMipSprite {
    SpriteMipChain mips;
    SpriteSurfaceMap surface;
    uint64_t colorTexId = 0;
    uint64_t surfaceTexId = 0;
    float pivotX = 0.0f;
    float pivotY = 0.0f;
    float contentH = 0.0f;
    HumanoidSubLayer backHairLayer;
    HumanoidSubLayer tailLayer;
    HumanoidSubLayer leftWingLayer;
    HumanoidSubLayer rightWingLayer;
    AppendageKind appendageKind = AppendageKind::None;
    bool hasComponentLayers = false;
    HumanoidFaceRig faceRig{};
    bool valid() const { return mips.valid() && contentH > 1.0f; }
    void clear() {
        mips.levels.clear();
        mips.levels.shrink_to_fit();
        surface.data.clear();
        surface.data.shrink_to_fit();
        colorTexId = 0;
        surfaceTexId = 0;
        pivotX = pivotY = contentH = 0.0f;
        backHairLayer.clear();
        tailLayer.clear();
        leftWingLayer.clear();
        rightWingLayer.clear();
        appendageKind = AppendageKind::None;
        hasComponentLayers = false;
        faceRig = {};
    }
};

struct HumanoidPoseClip {
    std::vector<HumanoidMipSprite> frames;
    bool valid() const { return !frames.empty() && frames[0].valid(); }
    void clear() {
        for (auto& f : frames) f.clear();
        frames.clear();
        frames.shrink_to_fit();
    }
};

struct HumanoidStylePack {
    bool isPixel = false;
    SpriteMipChain portrait;
    std::array<HumanoidPoseClip, static_cast<size_t>(HumanoidPose::Count)> poses{};
    bool anyLoaded() const {
        if (portrait.valid()) return true;
        for (const auto& p : poses) {
            if (p.valid()) return true;
        }
        return false;
    }
    void clear() {
        portrait.levels.clear();
        for (auto& p : poses) p.clear();
        isPixel = false;
    }
};

uint64_t allocHumanoidSpriteTexId();
void populateHumanoidSubLayer(int w, int h, std::vector<uint8_t> pbgra,
                              float rootX, float rootY, HumanoidSubLayer& out);

// Expands sub-layer colors outward up to tuckPx pixels strictly underneath opaque body pixels,
// preventing hairline seam cracks during swing/flap rotation without bloating silhouettes.
void tuckSubLayerIntoBody(std::vector<uint8_t>& subPbgra, const std::vector<uint8_t>& bodyPbgra,
                          int w, int h, int tuckPx = 3);

bool loadHumanoidPngPack(const std::filesystem::path& styleDir, bool isPixel,
                         const PngDecodeFn& pngDecoder, HumanoidStylePack& outPack);

// Computes bottom-most opaque foot Y and head/torso centroid X (upper 55% bbox)
// so 2.5D horizontal flips and 4-frame stride swaps keep the head rock-steady.
bool computeStableHumanoidPivot(const uint8_t* pbgra, int w, int h,
                                float& outPivotX, float& outPivotY, float& outContentH);

} // namespace ac
