#pragma once

#include "core/app_controller.h"
#include "core/canvas2d.h"
#include "imgui.h"
#include "imgui_sw_renderer.h"
#include <memory>
#include <string>

namespace ac::ui {

struct SettingsActionFlags {
    bool themeChanged = false;
    bool variantChanged = false;
    bool cosplayChanged = false;
    bool pointerModeChanged = false;
    bool pointerSizeChanged = false;
    bool gpuModeToggled = false;
    bool pauseToggled = false;
    bool reloadedThemes = false;
    bool hotUpdateRequested = false;
    bool startupToggled = false;
    bool closeRequested = false;
};

struct SettingsWindowMetrics {
    int clientWidth = 860;
    int clientHeight = 760;
    float uiScale = 1.0f;
    float fontSize = 16.5f;
};

SettingsWindowMetrics computeSettingsWindowMetrics(int workWidthPx, int workHeightPx, float dpiScale);

class SettingsPanel {
public:
    SettingsPanel() = default;
    ~SettingsPanel();

    SettingsPanel(const SettingsPanel&) = delete;
    SettingsPanel& operator=(const SettingsPanel&) = delete;

    bool init(int width = 860, int height = 760, float uiScale = 1.0f);
    void shutdown();
    bool isInitialized() const { return initialized_; }

    void setUiScale(float uiScale);
    float uiScale() const { return uiScale_; }
    float effectiveFontSize() const;

    void onResize(int width, int height);
    void onMouseMove(float x, float y);
    void onMouseButton(int button, bool down);
    void onMouseWheel(float dx, float dy);

    SettingsActionFlags buildFrame(AppController& ctrl, double dt, ImDrawData*& outDrawData);
    void renderDrawDataSw(ImDrawData* drawData);
    SettingsActionFlags renderFrame(AppController& ctrl, double dt);
    void invalidateRendererTextures();
    const Canvas2D& canvas() const { return uiCanvas_; }
    const Canvas2D& previewCanvas() const { return previewCanvas_; }
    uint64_t previewRevision() const { return previewRevision_; }
    static constexpr ImTextureID previewTextureId() { return 42001u; }

    int width() const { return targetW_; }
    int height() const { return targetH_; }
    bool hasCjkFont() const { return cjkLoaded_; }

private:
    void applyUiScaleStyle();
    void applyAccentStyle(ColorF accent);
    void ensurePreviewTheme(AppController& ctrl);
    void updatePreview(AppController& ctrl, double dt);

    ImGuiContext* ctx_ = nullptr;
    ImguiSwRenderer renderer_;
    Canvas2D uiCanvas_;
    Canvas2D previewCanvas_;
    Canvas2D previewTmpChar_;
    Canvas2D previewTmpProp_;
    double previewAccumDt_ = 1.0;
    bool previewDirty_ = true;
    int targetW_ = 860;
    int targetH_ = 840;
    float uiScale_ = 1.0f;
    int previewPx_ = 208;
    bool cjkLoaded_ = false;
    bool initialized_ = false;

    std::unique_ptr<ITheme> previewTheme_;
    std::string previewThemeId_;
    int previewVariant_ = -1;
    std::string previewCosplayOutfit_;
    std::string previewCosplayHeadwear_;
    std::string previewCosplayAppendage_;
    BodyType previewBodyType_ = BodyType::Chibi;
    uint64_t previewRevision_ = 1;
    double previewTime_ = 0.0;

    int pendingAction_ = -1; // 0=click/happy, 1=right/dance, 2=drag prop, 3=shake
    double pendingActionEnd_ = -10.0;
    double lastStatusRefresh_ = -10.0;
    bool cachedStartupSupported_ = false;
    bool cachedStartupEnabled_ = false;
    std::string cachedStartupMethod_;
    bool cachedUpdateAvailable_ = false;
};

} // namespace ac::ui
