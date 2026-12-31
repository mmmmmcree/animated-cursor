#pragma once

#include "ani_loader.h"
#include "canvas2d.h"
#include "gpu/gpu_types.h"
#include "types.h"
#include <filesystem>
#include <string>
#include <vector>

namespace ac {

struct ThemeVariantInfo {
    std::string name;
    bool isStatic = false;
    bool isModel3D = false;
};

struct ThemeMetadata {
    std::string id;
    std::string displayName;
    std::string description;
    std::vector<ThemeVariantInfo> variants;
    ColorF accentColor = ColorF::fromHex(0xFF8FAB);
    bool supportsCornerStripToggle = false;
    bool supportsCosplay = false;
};

struct ThemeRuntimeOptions {
    int variantIndex = 0;
    float scale = 1.0f;
    float chaseSpeed = 1.0f;
    FollowMode followMode = FollowMode::Chase;
    Vec2 offset{0.0f, 0.0f};
    bool stripCornerBadge = true;
    std::string cosplayOutfit;
    std::string cosplayHeadwear;
    std::string cosplayAppendage;
    BodyType bodyType = BodyType::Chibi;
    std::filesystem::path packDir;
    PngDecodeFn pngDecoder;
};

class ITheme {
public:
    virtual ~ITheme() = default;

    virtual ThemeMetadata metadata() const = 0;
    virtual bool initialize(const ThemeRuntimeOptions& opts) = 0;

    virtual void setVariant(int index) = 0;
    virtual void setScale(float scale) = 0;
    virtual void setChaseSpeed(float speed) { (void)speed; }
    virtual void setFollowMode(FollowMode mode) { (void)mode; }
    virtual void setOffset(Vec2 offset) { (void)offset; }
    virtual void setStripCornerBadge(bool enabled) { (void)enabled; }
    virtual void setCosplay(const std::string& outfitId, const std::string& headwearId,
                            const std::string& appendageId = "") {
        (void)outfitId; (void)headwearId; (void)appendageId;
    }
    virtual void setBodyType(BodyType bodyType) { (void)bodyType; }
    virtual void onMonitorChanged(const RectI& area, float dpiScale, Vec2 cursorPos) = 0;

    virtual void update(const InputSnapshot& input, double dt) = 0;
    virtual double recommendedHz(int maxFps) const = 0;

    virtual LayerRequest characterLayerRequest() const = 0;
    virtual void renderCharacter(Canvas2D& canvas, float dpiScale) = 0;
    virtual bool buildGpuScene(gpu::GpuFrameScene& outScene, float dpiScale) {
        (void)outScene; (void)dpiScale;
        return false;
    }

    virtual LayerRequest propLayerRequest() const { return LayerRequest{}; }
    virtual void renderProp(Canvas2D& canvas, float dpiScale) { (void)canvas; (void)dpiScale; }
};

} // namespace ac
