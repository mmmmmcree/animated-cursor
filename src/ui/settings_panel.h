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
    bool pointerModeChanged = false;
    bool pauseToggled = false;
    bool reloadedThemes = false;
    bool closeRequested = false;
};

class SettingsPanel {
public:
    SettingsPanel() = default;
    ~SettingsPanel();

    SettingsPanel(const SettingsPanel&) = delete;
    SettingsPanel& operator=(const SettingsPanel&) = delete;

    bool init(int width = 790, int height = 590);
    void shutdown();

    void onResize(int width, int height);
    void onMouseMove(float x, float y);
    void onMouseButton(int button, bool down);
    void onMouseWheel(float dx, float dy);

    SettingsActionFlags renderFrame(AppController& ctrl, double dt);
    const Canvas2D& canvas() const { return uiCanvas_; }

    int width() const { return uiCanvas_.width(); }
    int height() const { return uiCanvas_.height(); }
    bool hasCjkFont() const { return cjkLoaded_; }

private:
    void applyAccentStyle(ColorF accent);
    void ensurePreviewTheme(AppController& ctrl);
    void updatePreview(AppController& ctrl, double dt);

    ImGuiContext* ctx_ = nullptr;
    ImguiSwRenderer renderer_;
    Canvas2D uiCanvas_;
    Canvas2D previewCanvas_;
    bool cjkLoaded_ = false;
    bool initialized_ = false;

    std::unique_ptr<ITheme> previewTheme_;
    std::string previewThemeId_;
    int previewVariant_ = -1;
    double previewTime_ = 0.0;

    int pendingAction_ = -1; // 0=click/happy, 1=right/dance, 2=drag prop, 3=shake
    double pendingActionEnd_ = -10.0;
};

} // namespace ac::ui
