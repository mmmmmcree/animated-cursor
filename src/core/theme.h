#pragma once

#include "ani_loader.h"
#include "canvas2d.h"
#include "types.h"
#include <filesystem>
#include <string>
#include <vector>

namespace ac {

struct ThemeVariantInfo {
    std::string name;
};

struct ThemeMetadata {
    std::string id;
    std::string displayName;
    std::string description;
    std::vector<ThemeVariantInfo> variants;
    ColorF accentColor = ColorF::fromHex(0xFF8FAB);
    bool supportsCornerStripToggle = false;
};

struct ThemeRuntimeOptions {
    int variantIndex = 0;
    float scale = 1.0f;
    Vec2 offset{92.0f, 98.0f};
    bool stripCornerBadge = true;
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
    virtual void setOffset(Vec2 offset) { (void)offset; }
    virtual void setStripCornerBadge(bool enabled) { (void)enabled; }
    virtual void onMonitorChanged(const RectI& area, float dpiScale, Vec2 cursorPos) = 0;

    virtual void update(const InputSnapshot& input, double dt) = 0;
    virtual double recommendedHz(int maxFps) const = 0;

    virtual LayerRequest characterLayerRequest() const = 0;
    virtual void renderCharacter(Canvas2D& canvas, float dpiScale) = 0;

    virtual LayerRequest propLayerRequest() const { return LayerRequest{}; }
    virtual void renderProp(Canvas2D& canvas, float dpiScale) { (void)canvas; (void)dpiScale; }
};

} // namespace ac
