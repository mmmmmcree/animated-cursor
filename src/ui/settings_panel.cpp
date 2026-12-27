#include "settings_panel.h"

#include "core/math_utils.h"
#include "platform/platform.h"
#include <algorithm>
#include <cmath>
#include <filesystem>

namespace ac::ui {

namespace {

constexpr ImTextureID kPreviewTexId = 42001u;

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

SettingsPanel::~SettingsPanel() {
    shutdown();
}

bool SettingsPanel::init(int width, int height) {
    if (initialized_) return true;
    uiCanvas_.resize(std::max(480, width), std::max(360, height));
    previewCanvas_.resize(208, 208);

    ctx_ = ImGui::CreateContext();
    ImGui::SetCurrentContext(ctx_);
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.DisplaySize = ImVec2(static_cast<float>(uiCanvas_.width()), static_cast<float>(uiCanvas_.height()));

    renderer_.init(io);

    std::string fontPath = findCjkFontPath();
    if (!fontPath.empty()) {
        ImFontConfig cfg{};
        cfg.OversampleH = 2;
        cfg.OversampleV = 1;
        ImFont* f = io.Fonts->AddFontFromFileTTF(fontPath.c_str(), 16.5f, &cfg);
        cjkLoaded_ = (f != nullptr);
    }
    if (!cjkLoaded_) {
        io.Fonts->AddFontDefault();
    }

    ImGuiStyle& st = ImGui::GetStyle();
    st.WindowRounding = 0.0f;
    st.ChildRounding = 10.0f;
    st.FrameRounding = 7.0f;
    st.GrabRounding = 7.0f;
    st.PopupRounding = 8.0f;
    st.ScrollbarRounding = 7.0f;
    st.WindowPadding = ImVec2(16.0f, 14.0f);
    st.FramePadding = ImVec2(9.0f, 5.0f);
    st.ItemSpacing = ImVec2(9.0f, 7.0f);

    initialized_ = true;
    return true;
}

void SettingsPanel::shutdown() {
    if (!initialized_) return;
    renderer_.shutdown();
    previewTheme_.reset();
    if (ctx_) {
        ImGui::DestroyContext(ctx_);
        ctx_ = nullptr;
    }
    initialized_ = false;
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
    int w = std::max(480, width);
    int h = std::max(360, height);
    if (uiCanvas_.width() != w || uiCanvas_.height() != h) {
        uiCanvas_.resize(w, h);
    }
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
            rOpts.scale = 1.05f;
            rOpts.offset = {0.0f, 44.0f};
            rOpts.stripCornerBadge = ctrl.config().stripCornerBadge;
            rOpts.packDir = packDir;
            rOpts.pngDecoder = ctrl.pngDecoder();
            previewTheme_->initialize(rOpts);
            previewTheme_->onMonitorChanged(RectI{0, 0, 208, 208}, 1.0f, {104.0f, 118.0f});
            previewThemeId_ = id;
            previewVariant_ = var;
        }
    } else if (previewVariant_ != var) {
        previewTheme_->setVariant(var);
        previewVariant_ = var;
    }
    if (previewTheme_) {
        previewTheme_->setStripCornerBadge(ctrl.config().stripCornerBadge);
    }
}

void SettingsPanel::updatePreview(AppController& ctrl, double dt) {
    ensurePreviewTheme(ctrl);
    previewCanvas_.clear();
    if (!previewTheme_) return;

    // Subtle soft dark radial studio backdrop for the preview box
    ColorF accent = ctrl.activeMeta().accentColor;
    previewCanvas_.fillRoundedRect({0, 0, 208, 208}, 12, 12, ColorF{0.11f, 0.10f, 0.15f, 1.0f});
    previewCanvas_.fillCircle({104, 116}, 76, accent.withAlpha(0.11f));
    previewCanvas_.fillCircle({104, 116}, 46, accent.withAlpha(0.08f));

    previewTime_ += dt;
    InputSnapshot snap{};
    snap.cursorPos = {104.0f + std::sin(static_cast<float>(previewTime_ * 1.4)) * 22.0f,
                      116.0f + std::cos(static_cast<float>(previewTime_ * 1.1)) * 8.0f};
    snap.monitorRect = RectI{0, 0, 208, 208};
    snap.dpiScale = 1.0f;
    snap.time = previewTime_;
    snap.clickCombo = 2;

    if (pendingAction_ == 0 && previewTime_ < pendingActionEnd_) {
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

    previewTheme_->update(snap, dt);
    auto creq = previewTheme_->characterLayerRequest();
    if (creq.visible && creq.width > 0 && creq.height > 0) {
        Canvas2D tmp(creq.width, creq.height);
        previewTheme_->renderCharacter(tmp, 1.0f);
        // Blit centered into 208x208 preview canvas
        SpriteFrame sf{};
        sf.width = tmp.width();
        sf.height = tmp.height();
        sf.pbgra.assign(tmp.data(), tmp.data() + tmp.byteSize());
        float dx = (208.0f - creq.width) * 0.5f;
        float dy = (208.0f - creq.height) * 0.5f - 28.0f;
        previewCanvas_.drawSprite(sf, RectF{dx, dy, dx + creq.width, dy + creq.height}, 1.0f, false);
    }
    auto preq = previewTheme_->propLayerRequest();
    if (preq.visible && preq.width > 0 && preq.height > 0) {
        Canvas2D tmpP(preq.width, preq.height);
        previewTheme_->renderProp(tmpP, 1.0f);
        SpriteFrame pf{};
        pf.width = tmpP.width();
        pf.height = tmpP.height();
        pf.pbgra.assign(tmpP.data(), tmpP.data() + tmpP.byteSize());
        previewCanvas_.drawSprite(pf, RectF{26.0f, 22.0f, 26.0f + preq.width * 0.85f, 22.0f + preq.height * 0.85f}, 1.0f, false);
    }
}

SettingsActionFlags SettingsPanel::renderFrame(AppController& ctrl, double dt) {
    SettingsActionFlags flags{};
    if (!initialized_ || !ctx_) return flags;

    ImGui::SetCurrentContext(ctx_);
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(static_cast<float>(uiCanvas_.width()), static_cast<float>(uiCanvas_.height()));
    io.DeltaTime = clampf(static_cast<float>(dt), 0.001f, 0.1f);

    applyAccentStyle(ctrl.activeMeta().accentColor);
    updatePreview(ctrl, io.DeltaTime);
    renderer_.registerPreviewTexture(kPreviewTexId, &previewCanvas_);

    ImGui::NewFrame();

    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGuiWindowFlags winFlags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                                ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse;
    ImGui::Begin("##AnimatedCursorSettings", nullptr, winFlags);

    // Header
    ColorF ac = ctrl.activeMeta().accentColor;
    ImGui::TextColored(ImVec4(ac.r, ac.g, ac.b, 1.0f), "AnimatedCursor 设置面板");
    ImGui::SameLine();
    ImGui::TextDisabled("· 跨平台 C++20 丝滑动漫伴随光标");
    ImGui::SameLine(io.DisplaySize.x - 108.0f);
    if (ImGui::Button("隐藏面板", ImVec2(90, 0))) {
        flags.closeRequested = true;
    }
    ImGui::Separator();

    // Left column: Live animated preview + action test buttons
    ImGui::BeginChild("##LeftPreview", ImVec2(242, 0), ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar);
    ImGui::Text("%s", ctrl.activeMeta().displayName.c_str());
    ImGui::Spacing();
    ImGui::Image(ImTextureRef(kPreviewTexId), ImVec2(208, 208));
    ImGui::Spacing();
    ImGui::TextDisabled("动作预览触发");
    if (ImGui::Button("开心 / 攻击", ImVec2(100, 0))) { pendingAction_ = 0; pendingActionEnd_ = previewTime_ + 0.78; }
    ImGui::SameLine();
    if (ImGui::Button("得意 / 跳舞", ImVec2(100, 0))) { pendingAction_ = 1; pendingActionEnd_ = previewTime_ + 1.15; }
    if (ImGui::Button("拖动道具", ImVec2(100, 0))) { pendingAction_ = 2; pendingActionEnd_ = previewTime_ + 1.40; }
    ImGui::SameLine();
    if (ImGui::Button("晕眩 / 震惊", ImVec2(100, 0))) { pendingAction_ = 3; pendingActionEnd_ = previewTime_ + 1.25; }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
    bool paused = ctrl.config().paused;
    if (ImGui::Button(paused ? "恢复动画光标" : "暂停并恢复系统指针", ImVec2(208, 32))) {
        ctrl.togglePause();
        flags.pauseToggled = true;
    }
    if (ImGui::Button("重载主题目录", ImVec2(100, 0))) {
        ctrl.reloadThemes();
        flags.reloadedThemes = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("恢复默认", ImVec2(100, 0))) {
        ctrl.resetDefaults();
        flags.pointerModeChanged = true;
    }
    ImGui::EndChild();

    ImGui::SameLine();

    // Right column: Theme, Variant, Placement Offset, Pointer & Performance
    ImGui::BeginChild("##RightControls", ImVec2(0, 0), ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar);

    ImGui::TextColored(ImVec4(ac.r, ac.g, ac.b, 1.0f), "1. 主题与外观");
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
    if (!vars.empty()) {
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

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    ImGui::TextColored(ImVec4(ac.r, ac.g, ac.b, 1.0f), "2. 位置与防遮挡（默认右下角远距）");
    float ox = ctrl.config().offsetX;
    float oy = ctrl.config().offsetY;
    float scale = ctrl.config().sizeScale;

    if (ImGui::Button("右下远距 (推荐)")) { ox = 92.0f; oy = 98.0f; ctrl.setOffset({ox, oy}); }
    ImGui::SameLine();
    if (ImGui::Button("右下中距")) { ox = 58.0f; oy = 64.0f; ctrl.setOffset({ox, oy}); }
    ImGui::SameLine();
    if (ImGui::Button("左下远距")) { ox = -92.0f; oy = 98.0f; ctrl.setOffset({ox, oy}); }
    ImGui::SameLine();
    if (ImGui::Button("贴近光标")) { ox = 36.0f; oy = 46.0f; ctrl.setOffset({ox, oy}); }

    if (ImGui::SliderFloat("水平偏移 X", &ox, -200.0f, 200.0f, "%.0f px")) {
        ctrl.setOffset({ox, oy});
    }
    if (ImGui::SliderFloat("垂直偏移 Y", &oy, -160.0f, 200.0f, "%.0f px")) {
        ctrl.setOffset({ox, oy});
    }
    if (ImGui::SliderFloat("角色缩放", &scale, 0.55f, 1.65f, "%.2fx")) {
        ctrl.setScale(scale);
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    ImGui::TextColored(ImVec4(ac.r, ac.g, ac.b, 1.0f), "3. 系统指针与性能");
    int pm = static_cast<int>(ctrl.config().pointerMode);
    if (ImGui::RadioButton("主题光点", &pm, 0)) { ctrl.setPointerMode(PointerMode::AccentDot); flags.pointerModeChanged = true; }
    ImGui::SameLine();
    if (ImGui::RadioButton("迷你箭头", &pm, 1)) { ctrl.setPointerMode(PointerMode::MiniArrow); flags.pointerModeChanged = true; }
    ImGui::SameLine();
    if (ImGui::RadioButton("保留系统指针(远程兼容)", &pm, 2)) { ctrl.setPointerMode(PointerMode::KeepSystem); flags.pointerModeChanged = true; }

    int fps = ctrl.config().targetFps;
    if (ImGui::RadioButton("60 FPS (节能)", &fps, 60)) ctrl.setTargetFps(60);
    ImGui::SameLine();
    if (ImGui::RadioButton("120 FPS (极致丝滑)", &fps, 120)) ctrl.setTargetFps(120);

    if (ctrl.activeMeta().supportsCornerStripToggle) {
        bool strip = ctrl.config().stripCornerBadge;
        if (ImGui::Checkbox("自动去除 .ani 素材左上角原光标角标", &strip)) {
            ctrl.setStripCornerBadge(strip);
        }
    }

    ImGui::Spacing();
    ImGui::TextDisabled("快捷键：Ctrl+Alt+S 打开/隐藏设置 · Ctrl+Alt+P 暂停/恢复系统指针");
    ImGui::EndChild();

    ImGui::End();
    ImGui::Render();

    renderer_.render(ImGui::GetDrawData(), uiCanvas_, 0xFF1C1923u);
    return flags;
}

} // namespace ac::ui
