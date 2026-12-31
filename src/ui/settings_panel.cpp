#include "settings_panel.h"

#include "core/math_utils.h"
#include "platform/platform.h"
#include "themes/humanoid/humanoid_cosplay.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>

namespace ac::ui {

namespace {

constexpr ImTextureID kPreviewTexId = SettingsPanel::previewTextureId();
constexpr float kBaseFontSize = 16.5f;
constexpr float kBasePreviewPx = 208.0f;

bool isAnimatedFigure(const AppController& ctrl) {
    return ctrl.activeMeta().supportsCosplay && ctrl.activeVariant().isModel3D;
}

std::string findCjkFontPath() {
    static const char* kCandidates[] = {
        "C:/Windows/Fonts/msyh.ttc",
        "C:/Windows/Fonts/simhei.ttf",
        "/mnt/c/Windows/Fonts/msyh.ttc",
        "/System/Library/Fonts/PingFang.ttc",
        "/System/Library/Fonts/STHeiti Light.ttc",
        "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/truetype/noto/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/truetype/wqy/wqy-zenhei.ttc"
    };
    std::error_code ec;
    for (const char* p : kCandidates) {
        std::filesystem::path fp = pathFromUtf8(p);
        if (std::filesystem::exists(fp, ec) && std::filesystem::is_regular_file(fp, ec)) {
            return p;
        }
    }
    return {};
}

} // namespace

SettingsWindowMetrics computeSettingsWindowMetrics(int workWidthPx, int workHeightPx, float dpiScale) {
    SettingsWindowMetrics m{};
    float dpi = clampf(dpiScale, 0.75f, 3.5f);
    int safeW = std::max(640, workWidthPx);
    int safeH = std::max(480, workHeightPx);

    float resFactor = std::min(static_cast<float>(safeW) / 1920.0f,
                               static_cast<float>(safeH) / 1040.0f);
    float rawScale = dpi;
    if (resFactor > dpi * 1.05f) {
        rawScale = dpi + (resFactor - dpi) * 0.42f;
    } else if (resFactor < 0.92f) {
        rawScale = std::min(dpi, std::max(0.80f, resFactor * 1.04f));
    }

    constexpr float kBaseW = 860.0f;
    constexpr float kBaseH = 840.0f;
    float chromeW = 24.0f * dpi;
    float chromeH = 56.0f * dpi;
    float maxClientW = std::max(540.0f, static_cast<float>(safeW) * 0.88f - chromeW);
    float maxClientH = std::max(460.0f, static_cast<float>(safeH) * 0.88f - chromeH);
    float fitScale = std::min(maxClientW / kBaseW, maxClientH / kBaseH);

    m.uiScale = clampf(std::min(rawScale, fitScale), 0.78f, 2.50f);
    m.clientWidth = std::clamp(static_cast<int>(std::round(kBaseW * m.uiScale)),
                               540, static_cast<int>(maxClientW));
    m.clientHeight = std::clamp(static_cast<int>(std::round(kBaseH * m.uiScale)),
                                460, static_cast<int>(maxClientH));
    m.fontSize = clampf(kBaseFontSize * m.uiScale, 13.0f, 38.0f);
    return m;
}

SettingsPanel::~SettingsPanel() {
    shutdown();
}

float SettingsPanel::effectiveFontSize() const {
    return clampf(kBaseFontSize * uiScale_, 13.0f, 38.0f);
}

void SettingsPanel::applyUiScaleStyle() {
    if (!ctx_) return;
    ImGui::SetCurrentContext(ctx_);
    ImGuiStyle st{};
    st.WindowRounding = 0.0f;
    st.ChildRounding = 10.0f;
    st.FrameRounding = 7.0f;
    st.GrabRounding = 7.0f;
    st.PopupRounding = 8.0f;
    st.ScrollbarRounding = 7.0f;
    st.WindowPadding = ImVec2(14.0f, 12.0f);
    st.FramePadding = ImVec2(8.0f, 3.8f);
    st.ItemSpacing = ImVec2(8.0f, 4.8f);
    st.ScaleAllSizes(uiScale_);
    st.FontSizeBase = kBaseFontSize;
    st.FontScaleDpi = uiScale_;
    ImGui::GetStyle() = st;

    previewPx_ = std::clamp(static_cast<int>(std::round(kBasePreviewPx * uiScale_)), 148, 420);
    if (previewCanvas_.width() != previewPx_ || previewCanvas_.height() != previewPx_) {
        previewCanvas_.resize(previewPx_, previewPx_);
    }
    if (previewTheme_) {
        float c = static_cast<float>(previewPx_) * 0.5f;
        previewTheme_->onMonitorChanged(RectI{0, 0, previewPx_, previewPx_}, uiScale_, {c, previewPx_ * 0.56f});
    }
}

void SettingsPanel::setUiScale(float uiScale) {
    float next = clampf(uiScale, 0.75f, 2.60f);
    if (!initialized_) {
        uiScale_ = next;
        return;
    }
    if (std::abs(next - uiScale_) < 0.01f) return;
    uiScale_ = next;
    previewDirty_ = true;
    applyUiScaleStyle();
}

bool SettingsPanel::init(int width, int height, float uiScale) {
    if (initialized_) return true;
    uiScale_ = clampf(uiScale, 0.75f, 2.60f);
    previewPx_ = std::clamp(static_cast<int>(std::round(kBasePreviewPx * uiScale_)), 148, 420);
    targetW_ = std::max(480, width);
    targetH_ = std::max(360, height);
    previewCanvas_.resize(previewPx_, previewPx_);

    ctx_ = ImGui::CreateContext();
    ImGui::SetCurrentContext(ctx_);
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.DisplaySize = ImVec2(static_cast<float>(targetW_), static_cast<float>(targetH_));

    renderer_.init(io);

    std::string fontPath = findCjkFontPath();
    if (!fontPath.empty()) {
        ImFontConfig cfg{};
        cfg.OversampleH = 2;
        cfg.OversampleV = 1;
        ImFont* f = io.Fonts->AddFontFromFileTTF(fontPath.c_str(), kBaseFontSize, &cfg);
        cjkLoaded_ = (f != nullptr);
    }
    if (!cjkLoaded_) {
        io.Fonts->AddFontDefault();
    }

    applyUiScaleStyle();

    initialized_ = true;
    return true;
}

void SettingsPanel::shutdown() {
    if (!initialized_) return;
    renderer_.shutdown();
    previewTheme_.reset();
    previewThemeId_.clear();
    previewThemeId_.shrink_to_fit();
    previewCosplayOutfit_.clear();
    previewCosplayHeadwear_.clear();
    previewCosplayAppendage_.clear();
    previewVariant_ = -1;
    uiCanvas_.release();
    previewCanvas_.release();
    previewTmpChar_.release();
    previewTmpProp_.release();
    if (ctx_) {
        ImGui::DestroyContext(ctx_);
        ctx_ = nullptr;
    }
    initialized_ = false;
}

void SettingsPanel::invalidateRendererTextures() {
    renderer_.shutdown();
    if (!ctx_) return;
    ImGui::SetCurrentContext(ctx_);
    ImGuiPlatformIO& pio = ImGui::GetPlatformIO();
    for (ImTextureData* tex : pio.Textures) {
        if (!tex || tex->Status == ImTextureStatus_Destroyed) continue;
        tex->SetTexID(ImTextureID_Invalid);
        if (!tex->WantDestroyNextFrame && tex->Pixels != nullptr) {
            tex->SetStatus(ImTextureStatus_WantCreate);
        } else {
            tex->SetStatus(ImTextureStatus_Destroyed);
        }
    }
}

void SettingsPanel::applyAccentStyle(ColorF accent) {
    ImGuiStyle& st = ImGui::GetStyle();
    ImVec4* colors = st.Colors;
    colors[ImGuiCol_WindowBg] = ImVec4(0.11f, 0.10f, 0.14f, 1.0f);
    colors[ImGuiCol_ChildBg] = ImVec4(0.15f, 0.14f, 0.19f, 1.0f);
    colors[ImGuiCol_Text] = ImVec4(0.95f, 0.94f, 0.98f, 1.0f);
    colors[ImGuiCol_TextDisabled] = ImVec4(0.60f, 0.58f, 0.68f, 1.0f);
    colors[ImGuiCol_Border] = ImVec4(0.28f, 0.26f, 0.35f, 0.65f);
    colors[ImGuiCol_FrameBg] = ImVec4(0.21f, 0.19f, 0.27f, 1.0f);
    colors[ImGuiCol_FrameBgHovered] = ImVec4(0.27f, 0.25f, 0.35f, 1.0f);
    colors[ImGuiCol_FrameBgActive] = ImVec4(accent.r * 0.55f, accent.g * 0.55f, accent.b * 0.55f, 1.0f);
    colors[ImGuiCol_Button] = ImVec4(0.22f, 0.20f, 0.29f, 1.0f);
    colors[ImGuiCol_ButtonHovered] = ImVec4(accent.r * 0.72f, accent.g * 0.72f, accent.b * 0.72f, 1.0f);
    colors[ImGuiCol_ButtonActive] = ImVec4(accent.r, accent.g, accent.b, 1.0f);
    colors[ImGuiCol_SliderGrab] = ImVec4(accent.r, accent.g, accent.b, 0.95f);
    colors[ImGuiCol_SliderGrabActive] = ImVec4(std::min(1.0f, accent.r + 0.12f), std::min(1.0f, accent.g + 0.12f), std::min(1.0f, accent.b + 0.12f), 1.0f);
    colors[ImGuiCol_CheckMark] = ImVec4(accent.r, accent.g, accent.b, 1.0f);
    colors[ImGuiCol_Header] = ImVec4(accent.r * 0.55f, accent.g * 0.55f, accent.b * 0.55f, 0.85f);
    colors[ImGuiCol_HeaderHovered] = ImVec4(accent.r * 0.78f, accent.g * 0.78f, accent.b * 0.78f, 0.95f);
    colors[ImGuiCol_HeaderActive] = ImVec4(accent.r, accent.g, accent.b, 1.0f);
    colors[ImGuiCol_Separator] = ImVec4(0.30f, 0.28f, 0.38f, 0.8f);
}

void SettingsPanel::onResize(int width, int height) {
    if (!initialized_) return;
    targetW_ = std::max(480, width);
    targetH_ = std::max(360, height);
}

void SettingsPanel::onMouseMove(float x, float y) {
    if (!ctx_) return;
    ImGui::SetCurrentContext(ctx_);
    ImGui::GetIO().AddMousePosEvent(x, y);
}

void SettingsPanel::onMouseButton(int button, bool down) {
    if (!ctx_) return;
    ImGui::SetCurrentContext(ctx_);
    ImGui::GetIO().AddMouseButtonEvent(button, down);
}

void SettingsPanel::onMouseWheel(float dx, float dy) {
    if (!ctx_) return;
    ImGui::SetCurrentContext(ctx_);
    ImGui::GetIO().AddMouseWheelEvent(dx, dy);
}

void SettingsPanel::ensurePreviewTheme(AppController& ctrl) {
    const std::string& id = ctrl.activeMeta().id;
    int var = ctrl.config().variantIndex;
    if (!previewTheme_ || previewThemeId_ != id) {
        std::filesystem::path packDir;
        previewTheme_ = ctrl.registry().createTheme(id, &packDir);
        if (previewTheme_) {
            ThemeRuntimeOptions rOpts{};
            rOpts.variantIndex = var;
            rOpts.scale = 1.0f;
            rOpts.chaseSpeed = ctrl.config().chaseSpeed;
            rOpts.followMode = ctrl.config().followMode;
            rOpts.offset = {0.0f, 0.0f};
            rOpts.stripCornerBadge = ctrl.config().stripCornerBadge;
            rOpts.cosplayOutfit = ctrl.config().cosplayOutfit;
            rOpts.cosplayHeadwear = ctrl.config().cosplayHeadwear;
            rOpts.cosplayAppendage = ctrl.config().cosplayAppendage;
            rOpts.bodyType = ctrl.config().bodyType;
            rOpts.packDir = packDir;
            rOpts.pngDecoder = ctrl.pngDecoder();
            previewTheme_->initialize(rOpts);
            previewTheme_->onMonitorChanged(RectI{0, 0, previewPx_, previewPx_}, uiScale_,
                                            {previewPx_ * 0.50f, previewPx_ * 0.56f});
            previewThemeId_ = id;
            previewVariant_ = var;
            previewCosplayOutfit_ = ctrl.config().cosplayOutfit;
            previewCosplayHeadwear_ = ctrl.config().cosplayHeadwear;
            previewCosplayAppendage_ = ctrl.config().cosplayAppendage;
            previewBodyType_ = ctrl.config().bodyType;
            previewDirty_ = true;
        }
    } else if (previewVariant_ != var) {
        previewTheme_->setVariant(var);
        previewVariant_ = var;
        previewDirty_ = true;
    }
    if (previewTheme_) {
        if (previewCosplayOutfit_ != ctrl.config().cosplayOutfit ||
            previewCosplayHeadwear_ != ctrl.config().cosplayHeadwear ||
            previewCosplayAppendage_ != ctrl.config().cosplayAppendage) {
            previewCosplayOutfit_ = ctrl.config().cosplayOutfit;
            previewCosplayHeadwear_ = ctrl.config().cosplayHeadwear;
            previewCosplayAppendage_ = ctrl.config().cosplayAppendage;
            previewTheme_->setCosplay(previewCosplayOutfit_, previewCosplayHeadwear_, previewCosplayAppendage_);
            previewDirty_ = true;
        }
        if (previewBodyType_ != ctrl.config().bodyType) {
            previewBodyType_ = ctrl.config().bodyType;
            previewTheme_->setBodyType(previewBodyType_);
            previewDirty_ = true;
        }
        previewTheme_->setStripCornerBadge(ctrl.config().stripCornerBadge);
        previewTheme_->setChaseSpeed(ctrl.config().chaseSpeed);
        previewTheme_->setFollowMode(ctrl.config().followMode);
    }
}

void SettingsPanel::updatePreview(AppController& ctrl, double dt) {
    ensurePreviewTheme(ctrl);
    if (!previewTheme_) {
        previewCanvas_.clear();
        return;
    }
    const bool staticPreview = ctrl.activeVariant().isStatic;
    const bool animatedFigure = isAnimatedFigure(ctrl);
    if (staticPreview) {
        pendingAction_ = -1;
        if (!previewDirty_) return;
    }
    previewAccumDt_ += dt;
    if (!previewDirty_ && previewAccumDt_ < (1.0 / 24.0)) {
        return;
    }
    const double stepDt = clampf(static_cast<float>(previewAccumDt_), 0.008f, 0.08f);
    previewAccumDt_ = 0.0;
    previewDirty_ = false;
    ++previewRevision_;
    previewCanvas_.clear();

    const float ps = static_cast<float>(previewPx_);
    const float sc = ps / kBasePreviewPx;

    // Soft cool-slate studio backdrop so #F6F6F3 die-cut sticker halos pop clearly!
    ColorF accent = ctrl.activeMeta().accentColor;
    previewCanvas_.fillRoundedRect({0, 0, ps, ps}, 12.0f * sc, 12.0f * sc, ColorF{0.18f, 0.19f, 0.24f, 1.0f});
    previewCanvas_.fillCircle({ps * 0.50f, ps * 0.567f}, 82.0f * sc, accent.withAlpha(0.14f));
    previewCanvas_.fillCircle({ps * 0.50f, ps * 0.567f}, 48.0f * sc, accent.withAlpha(0.08f));

    previewTime_ += stepDt;
    InputSnapshot snap{};
    snap.cursorPos = {ps * 0.50f, ps * 0.56f};
    if (!staticPreview && !animatedFigure) {
        snap.cursorPos.x += std::sin(static_cast<float>(previewTime_ * 1.4)) * 22.0f * sc;
        snap.cursorPos.y = ps * 0.558f + std::cos(static_cast<float>(previewTime_ * 1.1)) * 8.0f * sc;
        snap.clickCombo = 2;
    }
    snap.monitorRect = RectI{0, 0, previewPx_, previewPx_};
    snap.dpiScale = uiScale_;
    snap.time = previewTime_;

    if (animatedFigure && pendingAction_ >= 0 && pendingAction_ != 2) {
        // Each click starts a clip. A second click would restart it on the next frame.
        snap.leftClicked = pendingAction_ == 0;
        snap.rightClicked = pendingAction_ == 1;
        snap.shakeTriggered = pendingAction_ == 3;
        pendingAction_ = -1;
    } else if (pendingAction_ == 0 && previewTime_ < pendingActionEnd_) {
        snap.leftClicked = (pendingActionEnd_ - previewTime_ > 0.70);
    } else if (pendingAction_ == 1 && previewTime_ < pendingActionEnd_) {
        snap.rightClicked = (pendingActionEnd_ - previewTime_ > 1.05);
    } else if (pendingAction_ == 2 && previewTime_ < pendingActionEnd_) {
        snap.dragging = true;
    } else if (pendingAction_ == 3 && previewTime_ < pendingActionEnd_) {
        snap.shakeTriggered = (pendingActionEnd_ - previewTime_ > 1.15);
    } else {
        pendingAction_ = -1;
    }

    previewTheme_->update(snap, stepDt);
    auto creq = previewTheme_->characterLayerRequest();
    if (creq.visible && creq.width > 0 && creq.height > 0) {
        const float renderDpi = staticPreview ? 2.0f * sc : animatedFigure ? 1.35f * sc : 1.0f;
        const int width = static_cast<int>(std::ceil(creq.width * renderDpi));
        const int height = static_cast<int>(std::ceil(creq.height * renderDpi));
        if (previewTmpChar_.width() != width || previewTmpChar_.height() != height) {
            previewTmpChar_.resize(width, height);
        } else {
            previewTmpChar_.clear();
        }
        previewTheme_->renderCharacter(previewTmpChar_, renderDpi);
        if (staticPreview) {
            // Fit the visible model, excluding the transparent margins around the cursor anchor.
            const PixelStats bounds = previewTmpChar_.computeStats();
            if (!bounds.opaqueCount) return;
            const int extent = std::max(bounds.maxX - bounds.minX, bounds.maxY - bounds.minY) + 1;
            const float fit = (ps - 32.0f * sc) / extent;
            const float dx = (ps - (bounds.minX + bounds.maxX + 1) * fit) * 0.5f;
            const float dy = (ps - (bounds.minY + bounds.maxY + 1) * fit) * 0.5f;
            previewCanvas_.drawPbgra(previewTmpChar_.data(), width, height,
                                     RectF{dx, dy, dx + width * fit, dy + height * fit});
            return;
        }
        // Crop the model's transparent jump clearance around a fixed floor.
        // Fitting each animated frame to its alpha bounds would cancel its motion.
        const float fit = animatedFigure ? renderDpi :
            std::min(sc, (ps - 8.0f * sc) / static_cast<float>(std::max(creq.width, creq.height)));
        const float dw = creq.width * fit;
        const float dh = creq.height * fit;
        const float dx = (ps - dw) * 0.5f;
        const float dy = animatedFigure ? ps * 0.84f - dh * 0.87f : (ps - dh) * 0.5f + 4.0f * sc;
        previewCanvas_.drawPbgra(previewTmpChar_.data(), previewTmpChar_.width(), previewTmpChar_.height(),
                                 RectF{dx, dy, dx + dw, dy + dh}, 1.0f, false);
    }
    auto preq = previewTheme_->propLayerRequest();
    if (preq.visible && preq.width > 0 && preq.height > 0) {
        if (previewTmpProp_.width() != preq.width || previewTmpProp_.height() != preq.height) {
            previewTmpProp_.resize(preq.width, preq.height);
        } else {
            previewTmpProp_.clear();
        }
        previewTheme_->renderProp(previewTmpProp_, 1.0f);
        float pOffX = 26.0f * sc;
        float pOffY = 22.0f * sc;
        previewCanvas_.drawPbgra(previewTmpProp_.data(), previewTmpProp_.width(), previewTmpProp_.height(),
                                 RectF{pOffX, pOffY, pOffX + preq.width * 0.85f * sc, pOffY + preq.height * 0.85f * sc},
                                 1.0f, false);
    }
}

SettingsActionFlags SettingsPanel::buildFrame(AppController& ctrl, double dt, ImDrawData*& outDrawData) {
    SettingsActionFlags flags{};
    outDrawData = nullptr;
    if (!initialized_ || !ctx_) return flags;

    ImGui::SetCurrentContext(ctx_);
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(static_cast<float>(targetW_), static_cast<float>(targetH_));
    io.DeltaTime = clampf(static_cast<float>(dt), 0.001f, 0.1f);

    applyAccentStyle(ctrl.activeMeta().accentColor);
    updatePreview(ctrl, io.DeltaTime);

    const float s = uiScale_;
    const float pv = static_cast<float>(previewPx_);
    const ImGuiStyle& st = ImGui::GetStyle();
    const float halfBtnW = std::max(60.0f, (pv - st.ItemSpacing.x) * 0.5f);

    ImGui::NewFrame();

    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGuiWindowFlags winFlags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                                ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse;
    ImGui::Begin("##AnimatedCursorSettings", nullptr, winFlags);

    // Header
    ColorF accent = ctrl.activeMeta().accentColor;
    ImGui::TextColored(ImVec4(accent.r, accent.g, accent.b, 1.0f), "AnimatedCursor 设置面板");
    ImGui::SameLine();
    ImGui::TextDisabled("· 跨平台丝滑桌面伴随光标");
    ImGui::SameLine(io.DisplaySize.x - 112.0f * s);
    if (ImGui::Button("隐藏面板", ImVec2(94.0f * s, 0))) {
        flags.closeRequested = true;
    }
    ImGui::Separator();

    // Left column: Theme preview and applicable controls
    ImGui::BeginChild("##LeftPreview", ImVec2(pv + 34.0f * s, 0), ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar);
    ImGui::Text("%s", ctrl.activeMeta().displayName.c_str());
    ImGui::Spacing();
    ImGui::Image(ImTextureRef(kPreviewTexId), ImVec2(pv, pv));
    ImGui::Spacing();
    if (ctrl.activeVariant().isStatic) {
        ImGui::TextDisabled("静态预览");
        ImGui::TextWrapped("角色保持固定姿势。可在右侧更换头饰或隐藏尾巴。");
    } else {
        const bool animatedFigure = isAnimatedFigure(ctrl);
        ImGui::TextDisabled("动作预览触发");
        if (ImGui::Button(animatedFigure ? "挥手" : "开心 / 攻击", ImVec2(halfBtnW, 0))) { pendingAction_ = 0; pendingActionEnd_ = previewTime_ + 0.78; previewDirty_ = true; }
        ImGui::SameLine();
        if (ImGui::Button(animatedFigure ? "跳舞" : "得意 / 跳舞", ImVec2(halfBtnW, 0))) { pendingAction_ = 1; pendingActionEnd_ = previewTime_ + 1.15; previewDirty_ = true; }
        if (ImGui::Button("拖动道具", ImVec2(halfBtnW, 0))) { pendingAction_ = 2; pendingActionEnd_ = previewTime_ + 1.40; previewDirty_ = true; }
        ImGui::SameLine();
        if (ImGui::Button(animatedFigure ? "转圈跌倒" : "晕眩 / 震惊", ImVec2(halfBtnW, 0))) { pendingAction_ = 3; pendingActionEnd_ = previewTime_ + 1.25; previewDirty_ = true; }
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
    bool paused = ctrl.config().paused;
    if (ImGui::Button(paused ? "恢复动画光标" : "暂停并恢复系统指针", ImVec2(pv, 32.0f * s))) {
        ctrl.togglePause();
        flags.pauseToggled = true;
    }
    if (ImGui::Button("重载主题目录", ImVec2(halfBtnW, 0))) {
        ctrl.reloadThemes();
        flags.reloadedThemes = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("恢复默认", ImVec2(halfBtnW, 0))) {
        ctrl.resetDefaults();
        flags.pointerModeChanged = true;
        flags.pointerSizeChanged = true;
        flags.gpuModeToggled = true;
    }
    ImGui::EndChild();

    ImGui::SameLine();

    // Right column: Theme, Variant, Placement Offset, Pointer & Performance
    ImGui::BeginChild("##RightControls", ImVec2(0, 0), ImGuiChildFlags_Borders);

    ImGui::TextColored(ImVec4(accent.r, accent.g, accent.b, 1.0f), "1. 主题与外观");
    const auto& entries = ctrl.registry().entries();
    int curThemeIdx = 0;
    for (size_t i = 0; i < entries.size(); ++i) {
        if (entries[i].meta.id == ctrl.activeMeta().id) { curThemeIdx = static_cast<int>(i); break; }
    }
    if (ImGui::BeginCombo("当前主题", entries.empty() ? "" : entries[curThemeIdx].meta.displayName.c_str())) {
        for (size_t i = 0; i < entries.size(); ++i) {
            bool sel = (static_cast<int>(i) == curThemeIdx);
            if (ImGui::Selectable(entries[i].meta.displayName.c_str(), sel)) {
                ctrl.activateTheme(entries[i].meta.id, 0);
                flags.themeChanged = true;
            }
            if (sel) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }

    const auto& vars = ctrl.activeMeta().variants;
    int curVar = std::clamp(ctrl.config().variantIndex, 0, std::max(0, static_cast<int>(vars.size()) - 1));
    if (vars.size() > 1) {
        if (ImGui::BeginCombo("外观变体", vars[curVar].name.c_str())) {
            for (size_t i = 0; i < vars.size(); ++i) {
                bool sel = (static_cast<int>(i) == curVar);
                if (ImGui::Selectable(vars[i].name.c_str(), sel)) {
                    ctrl.setVariant(static_cast<int>(i));
                    flags.variantChanged = true;
                }
                if (sel) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
    }

    if (!ctrl.activeMeta().description.empty()) {
        ImGui::TextWrapped("%s", ctrl.activeMeta().description.c_str());
    }

    const bool fixedFigure = ctrl.activeVariant().isStatic;
    if (ctrl.activeMeta().supportsCosplay && !fixedFigure && !ctrl.activeVariant().isModel3D) {
        int bt = static_cast<int>(ctrl.config().bodyType);
        ImGui::TextDisabled("体型比例");
        ImGui::SameLine();
        if (ImGui::RadioButton("标准比例", &bt, 0)) ctrl.setBodyType(BodyType::Standard);
        ImGui::SameLine();
        if (ImGui::RadioButton("幼态小短腿 (推荐)", &bt, 1)) ctrl.setBodyType(BodyType::Chibi);
        ImGui::SameLine();
        if (ImGui::RadioButton("超Q豆丁", &bt, 2)) ctrl.setBodyType(BodyType::Mini);
    }

    if (ctrl.activeMeta().supportsCosplay) {
        ImGui::Spacing();
        ImGui::TextColored(ImVec4(accent.r, accent.g, accent.b, 1.0f), "装扮与配饰（头饰 · 尾巴）");
        const auto& catalog = cosplayCatalog();
        const std::string& baseId = ctrl.activeMeta().id;
        const std::string& curOutfit = ctrl.config().cosplayOutfit;
        const std::string& curHw = ctrl.config().cosplayHeadwear;
        const std::string& curApp = ctrl.config().cosplayAppendage;
        const bool hasOtherOutfits = std::any_of(catalog.begin(), catalog.end(),
            [&](const WardrobeItemInfo& it) { return it.id != baseId; });

        auto renderWardrobeCombo = [&](const char* comboLabel, const std::string& currentId,
                                       const char* noneOptionLabel, bool onlyAppendages,
                                       auto partNameFn, auto applyFn) {
            std::string originalLabel = "角色原装";
            if (const auto* baseItem = findWardrobeItem(baseId);
                baseItem && (!onlyAppendages || baseItem->hasAppendage)) {
                const std::string& ownName = partNameFn(*baseItem);
                if (!ownName.empty()) {
                    originalLabel = "角色原装（" + ownName + "）";
                }
            }
            std::string previewLabel = originalLabel;
            if (noneOptionLabel && currentId == "none") {
                previewLabel = noneOptionLabel;
            } else if (const auto* item = findWardrobeItem(currentId);
                       item && item->id != baseId && (!onlyAppendages || item->hasAppendage)) {
                previewLabel = item->displayName + " · " + partNameFn(*item);
            }
            if (!ImGui::BeginCombo(comboLabel, previewLabel.c_str())) return;

            const bool baseSel = currentId.empty() || currentId == baseId;
            if (ImGui::Selectable(originalLabel.c_str(), baseSel)) {
                applyFn("");
                flags.cosplayChanged = true;
            }
            if (baseSel) ImGui::SetItemDefaultFocus();

            if (noneOptionLabel) {
                const bool noneSel = (currentId == "none");
                if (ImGui::Selectable(noneOptionLabel, noneSel)) {
                    applyFn("none");
                    flags.cosplayChanged = true;
                }
                if (noneSel) ImGui::SetItemDefaultFocus();
            }

            for (const auto& item : catalog) {
                if (item.id == baseId || (onlyAppendages && !item.hasAppendage)) continue;
                const std::string itemLabel = item.displayName + " · " + partNameFn(item);
                const bool sel = (currentId == item.id);
                if (ImGui::Selectable(itemLabel.c_str(), sel)) {
                    applyFn(item.id);
                    flags.cosplayChanged = true;
                }
                if (sel) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        };

        if (hasOtherOutfits) {
            renderWardrobeCombo(
                "换装服装", curOutfit, nullptr, false,
                [](const WardrobeItemInfo& it) -> const std::string& { return it.outfitName; },
                [&](const std::string& id) { ctrl.setCosplayOutfit(id); });
        }

        if (baseId == "deepseek") {
            int headwear = curHw == "basin" ? 1 : 0;
            if (ImGui::Combo("头饰", &headwear, "白发带和呆毛（默认）\0干饭（铁盆）\0")) {
                ctrl.setCosplayHeadwear(headwear == 1 ? "basin" : "");
                flags.cosplayChanged = true;
            }
        } else {
            renderWardrobeCombo(
                "头饰", curHw, "无头饰（摘下）", false,
                [](const WardrobeItemInfo& it) -> const std::string& { return it.headwearName; },
                [&](const std::string& id) { ctrl.setCosplayHeadwear(id); });
        }

        renderWardrobeCombo(
            "特殊部位（尾巴）", curApp, "无特殊部位（隐藏）", true,
            [](const WardrobeItemInfo& it) -> const std::string& { return it.appendageName; },
            [&](const std::string& id) { ctrl.setCosplayAppendage(id); });

        if (ImGui::Button("还原原装")) {
            ctrl.resetCosplay();
            flags.cosplayChanged = true;
        }
    }

    ImGui::Separator();

    if (fixedFigure) {
        ImGui::TextColored(ImVec4(accent.r, accent.g, accent.b, 1.0f), "2. 位置与尺寸（固定在指针旁）");
    } else {
        ImGui::TextColored(ImVec4(accent.r, accent.g, accent.b, 1.0f), "2. 位置、速度与尺寸（运动按方向追逐 · 常态归位右下角）");
        int fm = static_cast<int>(ctrl.config().followMode);
        if (ImGui::RadioButton("物理追逐模式", &fm, 0)) ctrl.setFollowMode(FollowMode::Chase);
        ImGui::SameLine();
        if (ImGui::RadioButton("跟手模式 (随方向紧随 · 自动绕行)", &fm, 1)) ctrl.setFollowMode(FollowMode::Direct);
    }

    float ox = ctrl.config().offsetX;
    float oy = ctrl.config().offsetY;
    float scale = ctrl.config().sizeScale;

    if (ImGui::Button(fixedFigure ? "指针右侧 (默认)" : "智能右下归位 (推荐)")) { ox = 0.0f; oy = 0.0f; ctrl.setOffset({ox, oy}); }
    ImGui::SameLine();
    if (ImGui::Button("右下中距")) { ox = 56.0f; oy = 62.0f; ctrl.setOffset({ox, oy}); }
    ImGui::SameLine();
    if (ImGui::Button("右下远距")) { ox = 92.0f; oy = 98.0f; ctrl.setOffset({ox, oy}); }
    ImGui::SameLine();
    if (ImGui::Button("左下远距")) { ox = -92.0f; oy = 98.0f; ctrl.setOffset({ox, oy}); }

    if (ImGui::SliderFloat("水平偏移 X", &ox, -200.0f, 200.0f, "%.0f px")) {
        ctrl.setOffset({ox, oy});
    }
    if (ImGui::SliderFloat("垂直偏移 Y", &oy, -160.0f, 200.0f, "%.0f px")) {
        ctrl.setOffset({ox, oy});
    }
    if (ImGui::SliderFloat("角色缩放", &scale, 0.25f, 4.00f, "%.2fx")) {
        ctrl.setScale(scale);
    }
    if (ImGui::Button("0.6x 小巧")) { ctrl.setScale(0.60f); }
    ImGui::SameLine();
    if (ImGui::Button("1.0x 默认")) { ctrl.setScale(1.00f); }
    ImGui::SameLine();
    if (ImGui::Button("1.6x 偏大")) { ctrl.setScale(1.60f); }
    ImGui::SameLine();
    if (ImGui::Button("2.5x 超大")) { ctrl.setScale(2.50f); }
    if (!fixedFigure) {
        float speed = ctrl.config().chaseSpeed;
        ImGui::BeginDisabled(ctrl.config().followMode == FollowMode::Direct);
        char speedFmt[64]{};
        std::snprintf(speedFmt, sizeof(speedFmt), "%.2fx (全程约 %.2fs)", speed, 0.90f / std::max(0.40f, speed));
        if (ImGui::SliderFloat("追踪速度", &speed, 0.40f, 2.50f, speedFmt)) {
            ctrl.setChaseSpeed(speed);
        }
        if (ImGui::Button("悠闲 1.5s")) { ctrl.setChaseSpeed(0.60f); }
        ImGui::SameLine();
        if (ImGui::Button("标准 0.9s")) { ctrl.setChaseSpeed(1.00f); }
        ImGui::SameLine();
        if (ImGui::Button("敏捷 0.6s")) { ctrl.setChaseSpeed(1.50f); }
        ImGui::SameLine();
        if (ImGui::Button("极速 0.45s")) { ctrl.setChaseSpeed(2.00f); }
        ImGui::EndDisabled();
    }

    ImGui::Separator();

    ImGui::TextColored(ImVec4(accent.r, accent.g, accent.b, 1.0f), "3. 系统指针与性能");
    int pm = static_cast<int>(ctrl.config().pointerMode);
    if (ImGui::RadioButton("迷你箭头 (推荐)", &pm, 1)) { ctrl.setPointerMode(PointerMode::MiniArrow); flags.pointerModeChanged = true; }
    ImGui::SameLine();
    if (ImGui::RadioButton("主题光点", &pm, 0)) { ctrl.setPointerMode(PointerMode::AccentDot); flags.pointerModeChanged = true; }
    ImGui::SameLine();
    if (ImGui::RadioButton("保留系统指针(远程兼容)", &pm, 2)) { ctrl.setPointerMode(PointerMode::KeepSystem); flags.pointerModeChanged = true; }
    float ptrScale = ctrl.config().pointerScale;
    if (ImGui::SliderFloat("指针大小", &ptrScale, 0.50f, 2.50f, "%.2fx")) {
        ctrl.setPointerScale(ptrScale);
        flags.pointerSizeChanged = true;
    }
    ImGui::TextDisabled("主题光点 / 迷你箭头会自动适配 14 种系统光标形态（输入/手型/缩放/加载/禁止等）");

    int fps = ctrl.config().targetFps;
    if (ImGui::RadioButton("60 FPS (节能)", &fps, 60)) ctrl.setTargetFps(60);
    ImGui::SameLine();
    if (ImGui::RadioButton("120 FPS (极致丝滑)", &fps, 120)) ctrl.setTargetFps(120);
    ImGui::SameLine();
    bool gpuSupported = ctrl.gpuHardwareSupported();
    bool gpuOn = gpuSupported && ctrl.config().gpuRendering;
    if (!gpuSupported) ImGui::BeginDisabled();
    if (ImGui::Checkbox("GPU 加速", &gpuOn)) {
        ctrl.setGpuRendering(gpuOn);
        flags.gpuModeToggled = true;
    }
    if (!gpuSupported) ImGui::EndDisabled();
    ImGui::SameLine();
    if (ctrl.gpuBackendActive()) {
        if (!ctrl.gpuAdapterName().empty()) {
            ImGui::TextDisabled("· %s (%s)", ctrl.activeGpuBackendName().c_str(), ctrl.gpuAdapterName().c_str());
        } else {
            ImGui::TextDisabled("· %s", ctrl.activeGpuBackendName().c_str());
        }
    } else if (!gpuSupported) {
        ImGui::TextDisabled("· CPU (未检测到可用硬件GPU)");
    } else if (!ctrl.config().gpuRendering) {
        ImGui::TextDisabled("· CPU (已关闭)");
    } else {
        ImGui::TextDisabled("· 回退CPU");
    }

    if (ctrl.activeMeta().supportsCornerStripToggle) {
        bool strip = ctrl.config().stripCornerBadge;
        if (ImGui::Checkbox("自动去除 .ani 素材左上角原光标角标", &strip)) {
            ctrl.setStripCornerBadge(strip);
        }
    }

    ImGui::Separator();

    if (previewTime_ - lastStatusRefresh_ >= 2.0 || lastStatusRefresh_ < 0.0) {
        auto ss = platform::queryStartupStatus();
        cachedStartupSupported_ = ss.supported;
        cachedStartupEnabled_ = ss.enabled;
        cachedStartupMethod_ = ss.method;
        cachedUpdateAvailable_ = platform::detectStagedUpdate().available;
        lastStatusRefresh_ = previewTime_;
    }

    ImGui::TextColored(ImVec4(accent.r, accent.g, accent.b, 1.0f), "4. 热更新与开机服务");
    if (cachedStartupSupported_) {
        bool startupOn = cachedStartupEnabled_;
        if (ImGui::Checkbox("开机自启服务", &startupOn)) {
            if (platform::setStartupEnabled(startupOn)) {
                cachedStartupEnabled_ = startupOn;
                flags.startupToggled = true;
            }
        }
        ImGui::SameLine();
        ImGui::TextDisabled(cachedStartupEnabled_ ? "（已注册 · %s）" : "（未注册 · %s）",
                            cachedStartupMethod_.c_str());
    }
    bool autoHot = ctrl.config().hotReload;
    if (ImGui::Checkbox("自动热重载主题与配置", &autoHot)) {
        ctrl.setHotReloadEnabled(autoHot);
    }
    if (ctrl.hotReloadCount() > 0) {
        ImGui::SameLine();
        ImGui::TextDisabled("· 已热重载 %d 次", ctrl.hotReloadCount());
    }
    if (ImGui::Button(cachedUpdateAvailable_ ? "发现新版 · 一键热更新" : "热重启程序", ImVec2(184.0f * s, 0))) {
        flags.hotUpdateRequested = true;
    }
    ImGui::SameLine();
    ImGui::TextDisabled("v%s · 更新目录: update/AnimatedCursor.exe", AC_APP_VERSION);

    ImGui::TextDisabled("快捷键：Ctrl+Alt+S 打开/隐藏设置 · Ctrl+Alt+P 暂停/恢复系统指针");
    ImGui::EndChild();

    ImGui::End();
    ImGui::Render();

    outDrawData = ImGui::GetDrawData();
    return flags;
}

void SettingsPanel::renderDrawDataSw(ImDrawData* drawData) {
    if (!drawData) return;
    if (uiCanvas_.width() != targetW_ || uiCanvas_.height() != targetH_) {
        uiCanvas_.resize(targetW_, targetH_);
    }
    renderer_.registerPreviewTexture(kPreviewTexId, &previewCanvas_);
    renderer_.render(drawData, uiCanvas_, 0xFF1C1923u);
}

SettingsActionFlags SettingsPanel::renderFrame(AppController& ctrl, double dt) {
    ImDrawData* drawData = nullptr;
    SettingsActionFlags flags = buildFrame(ctrl, dt, drawData);
    renderDrawDataSw(drawData);
    return flags;
}

} // namespace ac::ui
