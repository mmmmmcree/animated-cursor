#pragma once

#include "canvas2d.h"
#include "config_store.h"
#include "hot_reload.h"
#include "theme_registry.h"
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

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
    std::vector<std::filesystem::path> watchThemeDirs;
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
    void setChaseSpeed(float speed);
    void setFollowMode(FollowMode mode);
    void setGpuRendering(bool enabled);
    bool gpuRenderingPreferred() const { return config_.gpuRendering; }
    void setGpuBackendActive(bool active, std::string backendName);
    bool gpuBackendActive() const { return gpuBackendActive_; }
    const std::string& activeGpuBackendName() const { return gpuBackendName_; }
    void setPointerScale(float scale);
    void setNativeCursorBaselinePx(int logicalCursorPx);
    void setDisplayRefreshHz(double hz);
    double displayRefreshHz() const { return displayRefreshHz_; }
    float effectiveThemeScale() const;
    void setOffset(Vec2 offset);
    void resetDefaults();
    void setPointerMode(PointerMode mode);
    void setTargetFps(int fps);
    void setStripCornerBadge(bool enabled);
    void setHotReloadEnabled(bool enabled);
    void togglePause();

    HotReloadEvents pollHotReload(double nowSec);
    int hotReloadCount() const { return hotReloadCount_; }
    double lastHotReloadTime() const { return lastHotReloadTime_; }

    void onMonitorChanged(const RectI& area, float dpiScale, Vec2 cursorPos);
    FrameOutput stepAndRender(const InputSnapshot& input, double dt);
    FrameOutput stepFrame(const InputSnapshot& input, double dt, bool preferGpuScene);

    const AppConfig& config() const { return config_; }
    const ThemeRegistry& registry() const { return registry_; }
    const ThemeMetadata& activeMeta() const { return activeMeta_; }
    const Canvas2D& charCanvas() const { return charCanvas_; }
    const Canvas2D& propCanvas() const { return propCanvas_; }
    const gpu::GpuFrameScene& charGpuScene() const { return charGpuScene_; }
    bool hasCharGpuScene() const { return charGpuScene_.hasVolumetricScene; }
    const PngDecodeFn& pngDecoder() const { return opts_.pngDecoder; }

    int runSelfTest() const;
    int runBenchmark(const std::string& themeOverride = "");
    void printThemes() const;

private:
    void saveConfig();
    CursorSemantic filterSemanticCursor(CursorSemantic raw, double dt);
    void resetSemanticFilter();

    ControllerOptions opts_{};
    AppConfig config_{};
    ThemeRegistry registry_;
    std::unique_ptr<ITheme> activeTheme_;
    ThemeMetadata activeMeta_{};
    Canvas2D charCanvas_;
    Canvas2D propCanvas_;
    gpu::GpuFrameScene charGpuScene_;
    bool gpuBackendActive_ = false;
    std::string gpuBackendName_ = "CPU";
    HotReloadWatcher watcher_;
    int hotReloadCount_ = 0;
    double lastHotReloadTime_ = -1.0;

    CursorSemantic filteredSemantic_ = CursorSemantic::Unknown;
    double waitDwell_ = 0.0;
    double appStartDwell_ = 0.0;
    double loadingHold_ = 0.0;
    double cursorHiddenDwell_ = 0.0;
    float visibilityAlpha_ = 1.0f;
    float lastRenderedVisAlpha_ = -1.0f;
    int nativeCursorLogicalPx_ = 0;
    double displayRefreshHz_ = 120.0;
    bool forceCharPixelsDirty_ = true;
    bool forcePropPixelsDirty_ = true;
};

} // namespace ac
