#pragma once

#include "canvas2d.h"
#include "config_store.h"
#include "theme_registry.h"
#include <filesystem>
#include <functional>
#include <memory>
#include <string>

namespace ac {

struct FrameOutput {
    LayerRequest charReq{};
    LayerRequest propReq{};
    double nextIntervalSec = 1.0 / 60.0;
};

struct ControllerOptions {
    std::string themeOverride;
    int variantOverride = -1;
    float sizeOverride = -1.0f;
    int fpsOverride = -1;
    int pointerModeOverride = -1;
    std::filesystem::path configPath;
    PngDecodeFn pngDecoder;
    std::function<void(ThemeRegistry&)> registerThemesFn;
};

class AppController {
public:
    bool init(const ControllerOptions& opts);

    void reloadThemes();
    bool activateTheme(const std::string& themeId, int variantIndex);
    void cycleTheme();
    void cycleVariant();

    void setVariant(int index);
    void setScale(float scale);
    void setOffset(Vec2 offset);
    void resetDefaults();
    void setPointerMode(PointerMode mode);
    void setTargetFps(int fps);
    void setStripCornerBadge(bool enabled);
    void togglePause();

    void onMonitorChanged(const RectI& area, float dpiScale, Vec2 cursorPos);
    FrameOutput stepAndRender(const InputSnapshot& input, double dt);

    const AppConfig& config() const { return config_; }
    const ThemeRegistry& registry() const { return registry_; }
    const ThemeMetadata& activeMeta() const { return activeMeta_; }
    const Canvas2D& charCanvas() const { return charCanvas_; }
    const Canvas2D& propCanvas() const { return propCanvas_; }
    const PngDecodeFn& pngDecoder() const { return opts_.pngDecoder; }

    int runSelfTest() const;
    int runBenchmark(const std::string& themeOverride = "");
    void printThemes() const;

private:
    ControllerOptions opts_{};
    AppConfig config_{};
    ThemeRegistry registry_;
    std::unique_ptr<ITheme> activeTheme_;
    ThemeMetadata activeMeta_{};
    Canvas2D charCanvas_;
    Canvas2D propCanvas_;
};

} // namespace ac
