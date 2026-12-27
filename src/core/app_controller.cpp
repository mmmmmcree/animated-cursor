#include "app_controller.h"

#include "math_utils.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <iostream>

namespace ac {

bool AppController::init(const ControllerOptions& opts) {
    opts_ = opts;
    if (!opts_.configPath.empty()) {
        config_.load(opts_.configPath);
    }
    if (!opts_.themeOverride.empty()) config_.themeId = opts_.themeOverride;
    if (opts_.variantOverride >= 0) config_.variantIndex = opts_.variantOverride;
    if (opts_.sizeOverride > 0.3f) config_.sizeScale = clampf(opts_.sizeOverride, 0.4f, 2.5f);
    if (opts_.fpsOverride == 60 || opts_.fpsOverride == 120) config_.targetFps = opts_.fpsOverride;
    if (opts_.pointerModeOverride >= 0 && opts_.pointerModeOverride <= 2) {
        config_.pointerMode = static_cast<PointerMode>(opts_.pointerModeOverride);
        config_.keepSystemCursor = (config_.pointerMode == PointerMode::KeepSystem);
    }

    registry_.clear();
    if (opts_.registerThemesFn) opts_.registerThemesFn(registry_);
    if (registry_.entries().empty()) return false;

    std::string chosen = registry_.findById(config_.themeId)
        ? config_.themeId
        : registry_.defaultThemeId();
    return activateTheme(chosen, config_.variantIndex);
}

void AppController::reloadThemes() {
    std::string prevId = activeMeta_.id.empty() ? config_.themeId : activeMeta_.id;
    int prevVar = config_.variantIndex;
    registry_.clear();
    if (opts_.registerThemesFn) opts_.registerThemesFn(registry_);
    if (!registry_.findById(prevId)) {
        prevId = registry_.defaultThemeId();
        prevVar = 0;
    }
    activateTheme(prevId, prevVar);
}

bool AppController::activateTheme(const std::string& themeId, int variantIndex) {
    std::filesystem::path packDir;
    auto next = registry_.createTheme(themeId, &packDir);
    if (!next) return false;

    ThemeRuntimeOptions rOpts{};
    rOpts.variantIndex = variantIndex;
    rOpts.scale = config_.sizeScale;
    rOpts.offset = {config_.offsetX, config_.offsetY};
    rOpts.stripCornerBadge = config_.stripCornerBadge;
    rOpts.packDir = packDir;
    rOpts.pngDecoder = opts_.pngDecoder;

    if (!next->initialize(rOpts)) return false;

    activeTheme_ = std::move(next);
    activeMeta_ = activeTheme_->metadata();
    config_.themeId = activeMeta_.id;
    int maxVar = static_cast<int>(activeMeta_.variants.size()) - 1;
    config_.variantIndex = (maxVar >= 0) ? std::clamp(variantIndex, 0, maxVar) : 0;
    activeTheme_->setVariant(config_.variantIndex);
    activeTheme_->setOffset({config_.offsetX, config_.offsetY});
    if (!opts_.configPath.empty()) config_.save(opts_.configPath);
    return true;
}

void AppController::cycleTheme() {
    const auto& entries = registry_.entries();
    if (entries.size() < 2) return;
    size_t idx = 0;
    for (size_t i = 0; i < entries.size(); ++i) {
        if (entries[i].meta.id == activeMeta_.id) { idx = i; break; }
    }
    const auto& next = entries[(idx + 1) % entries.size()];
    activateTheme(next.meta.id, 0);
}

void AppController::cycleVariant() {
    if (activeMeta_.variants.size() < 2) return;
    int next = (config_.variantIndex + 1) % static_cast<int>(activeMeta_.variants.size());
    setVariant(next);
}

void AppController::setVariant(int index) {
    if (activeMeta_.variants.empty()) return;
    config_.variantIndex = std::clamp(index, 0, static_cast<int>(activeMeta_.variants.size()) - 1);
    if (activeTheme_) activeTheme_->setVariant(config_.variantIndex);
    if (!opts_.configPath.empty()) config_.save(opts_.configPath);
}

void AppController::setScale(float scale) {
    config_.sizeScale = clampf(scale, 0.4f, 2.5f);
    if (activeTheme_) activeTheme_->setScale(config_.sizeScale);
    if (!opts_.configPath.empty()) config_.save(opts_.configPath);
}

void AppController::setOffset(Vec2 offset) {
    config_.offsetX = clampf(offset.x, -240.0f, 240.0f);
    config_.offsetY = clampf(offset.y, -240.0f, 240.0f);
    if (activeTheme_) activeTheme_->setOffset({config_.offsetX, config_.offsetY});
    if (!opts_.configPath.empty()) config_.save(opts_.configPath);
}

void AppController::resetDefaults() {
    config_.sizeScale = 1.0f;
    config_.offsetX = 92.0f;
    config_.offsetY = 98.0f;
    config_.pointerMode = PointerMode::AccentDot;
    config_.keepSystemCursor = false;
    config_.targetFps = 120;
    config_.stripCornerBadge = true;
    config_.paused = false;
    if (activeTheme_) {
        activeTheme_->setScale(config_.sizeScale);
        activeTheme_->setOffset({config_.offsetX, config_.offsetY});
        activeTheme_->setStripCornerBadge(config_.stripCornerBadge);
    }
    if (!opts_.configPath.empty()) config_.save(opts_.configPath);
}

void AppController::setPointerMode(PointerMode mode) {
    config_.pointerMode = mode;
    config_.keepSystemCursor = (mode == PointerMode::KeepSystem);
    if (!opts_.configPath.empty()) config_.save(opts_.configPath);
}

void AppController::setTargetFps(int fps) {
    config_.targetFps = (fps <= 60) ? 60 : 120;
    if (!opts_.configPath.empty()) config_.save(opts_.configPath);
}

void AppController::setStripCornerBadge(bool enabled) {
    config_.stripCornerBadge = enabled;
    if (activeTheme_) activeTheme_->setStripCornerBadge(enabled);
    if (!opts_.configPath.empty()) config_.save(opts_.configPath);
}

void AppController::togglePause() {
    config_.paused = !config_.paused;
    if (!opts_.configPath.empty()) config_.save(opts_.configPath);
}

void AppController::onMonitorChanged(const RectI& area, float dpiScale, Vec2 cursorPos) {
    if (activeTheme_) activeTheme_->onMonitorChanged(area, dpiScale, cursorPos);
}

FrameOutput AppController::stepAndRender(const InputSnapshot& input, double dt) {
    FrameOutput out{};
    if (!activeTheme_ || config_.paused) return out;

    activeTheme_->update(input, dt);
    out.charReq = activeTheme_->characterLayerRequest();
    out.propReq = activeTheme_->propLayerRequest();

    float dpi = std::max(0.5f, input.dpiScale);

    if (out.charReq.visible && out.charReq.width > 0 && out.charReq.height > 0 && out.charReq.alpha > 0) {
        int pxW = std::max(1, static_cast<int>(std::ceil(out.charReq.width * dpi)));
        int pxH = std::max(1, static_cast<int>(std::ceil(out.charReq.height * dpi)));
        if (charCanvas_.width() != pxW || charCanvas_.height() != pxH) charCanvas_.resize(pxW, pxH);
        else charCanvas_.clear();
        activeTheme_->renderCharacter(charCanvas_, dpi);
    }

    if (out.propReq.visible && out.propReq.width > 0 && out.propReq.height > 0 && out.propReq.alpha > 0) {
        int pxW = std::max(1, static_cast<int>(std::ceil(out.propReq.width * dpi)));
        int pxH = std::max(1, static_cast<int>(std::ceil(out.propReq.height * dpi)));
        if (propCanvas_.width() != pxW || propCanvas_.height() != pxH) propCanvas_.resize(pxW, pxH);
        else propCanvas_.clear();
        activeTheme_->renderProp(propCanvas_, dpi);
    }

    double hz = std::min(static_cast<double>(config_.targetFps), std::max(10.0, activeTheme_->recommendedHz(config_.targetFps)));
    out.nextIntervalSec = 1.0 / hz;
    return out;
}

int AppController::runSelfTest() const {
    if (registry_.entries().empty()) return 1;
    Canvas2D cChar, cProp;

    for (const auto& entry : registry_.entries()) {
        std::filesystem::path packDir;
        auto theme = registry_.createTheme(entry.meta.id, &packDir);
        if (!theme) return 2;

        ThemeRuntimeOptions rOpts{};
        rOpts.packDir = packDir;
        rOpts.scale = 1.0f;
        rOpts.stripCornerBadge = true;
        rOpts.pngDecoder = opts_.pngDecoder;
        if (!theme->initialize(rOpts)) return 3;

        theme->onMonitorChanged(RectI{0, 0, 1920, 1080}, 1.0f, {500.0f, 500.0f});
        double t = 0.0;
        for (int i = 0; i < 6; ++i) {
            t += 1.0 / 60.0;
            InputSnapshot snap{};
            snap.cursorPos = {500.0f + i * 12.0f, 500.0f};
            snap.delta = {12.0f, 0.0f};
            snap.velocity = {720.0f, 0.0f};
            snap.speed = 720.0f;
            snap.dpiScale = 1.0f;
            snap.time = t;
            snap.leftClicked = (i == 2);
            snap.dragging = (i >= 3);
            theme->update(snap, 1.0 / 60.0);
        }

        auto creq = theme->characterLayerRequest();
        if (!creq.visible || creq.width <= 0 || creq.height <= 0) return 4;
        cChar.resize(creq.width, creq.height);
        theme->renderCharacter(cChar, 1.0f);
        if (!cChar.hasAnyOpaquePixel()) return 5;

        auto preq = theme->propLayerRequest();
        if (preq.visible && preq.width > 0 && preq.height > 0) {
            cProp.resize(preq.width, preq.height);
            theme->renderProp(cProp, 1.0f);
            if (!cProp.hasAnyOpaquePixel()) return 6;
        }
        std::cout << "[SELF-TEST OK] theme=" << entry.meta.id
                  << " hash=0x" << std::hex << cChar.pixelHash() << std::dec << "\n";
    }
    return 0;
}

int AppController::runBenchmark(const std::string& themeOverride) {
    if (!themeOverride.empty()) {
        if (!activateTheme(themeOverride, 0)) return 1;
    }
    if (!activeTheme_) return 1;

    activeTheme_->onMonitorChanged(RectI{0, 0, 1920, 1080}, 1.0f, {700.0f, 500.0f});

    using clock = std::chrono::steady_clock;
    auto t0 = clock::now();
    constexpr int kTotalSteps = 360; // Deterministic 6s @ 60Hz workload (also measures raw render ms!)
    Vec2 prev{700.0f, 500.0f};
    double shortestMs = 1e9;
    double longestMs = 0.0;

    for (int i = 0; i < kTotalSteps; ++i) {
        double u = static_cast<double>(i + 1) / 60.0;
        float cx = 700.0f + 340.0f * std::sin(static_cast<float>(u * 3.8));
        float cy = 500.0f + 190.0f * std::sin(static_cast<float>(u * 5.2));
        InputSnapshot snap{};
        snap.cursorPos = {cx, cy};
        snap.delta = snap.cursorPos - prev;
        prev = snap.cursorPos;
        snap.velocity = snap.delta * 60.0f;
        snap.speed = length2(snap.velocity);
        snap.monitorRect = RectI{0, 0, 1920, 1080};
        snap.dpiScale = 1.0f;
        snap.time = u;
        snap.dragging = (u >= 2.0 && u < 3.6);
        snap.dragReleasedJustNow = (i == 216);
        snap.leftClicked = (i % 65 == 0);
        snap.wheelDelta = (i == 252) ? 120 : 0;
        snap.shakeTriggered = (i == 288);
        snap.quietSeconds = (u >= 5.2) ? (u - 5.2 + 4.6) : 0.0;

        auto f0 = clock::now();
        stepAndRender(snap, 1.0 / 60.0);
        auto f1 = clock::now();
        double frameMs = std::chrono::duration<double, std::milli>(f1 - f0).count();
        shortestMs = std::min(shortestMs, frameMs);
        longestMs = std::max(longestMs, frameMs);
    }

    double totalSec = std::chrono::duration<double>(clock::now() - t0).count();
    double renderFps = static_cast<double>(kTotalSteps) / std::max(1e-6, totalSec);
    double avgFrameMs = (totalSec * 1000.0) / static_cast<double>(kTotalSteps);
    uint64_t finalHash = charCanvas_.pixelHash();

    std::ofstream out("benchmark.txt");
    out << "theme " << activeMeta_.id
        << " frames " << kTotalSteps
        << " render_seconds " << std::fixed << std::setprecision(4) << totalSec
        << " max_render_fps " << std::setprecision(1) << renderFps
        << " avg_frame_ms " << std::setprecision(3) << avgFrameMs
        << " min_frame_ms " << shortestMs
        << " max_frame_ms " << longestMs
        << " final_pixel_hash 0x" << std::hex << finalHash << std::dec << "\n";

    std::cout << "[BENCHMARK] theme=" << activeMeta_.id
              << " max_render_fps=" << std::fixed << std::setprecision(1) << renderFps
              << " avg_frame_ms=" << std::setprecision(3) << avgFrameMs
              << " final_pixel_hash=0x" << std::hex << finalHash << std::dec << "\n";
    return 0;
}

void AppController::printThemes() const {
    for (const auto& e : registry_.entries()) {
        std::cout << e.meta.id << "\t" << e.meta.displayName << "\tvariants=" << e.meta.variants.size() << "\n";
    }
}

} // namespace ac
