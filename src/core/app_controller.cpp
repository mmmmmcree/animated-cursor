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
    if (!opts_.outfitOverride.empty()) config_.cosplayOutfit = opts_.outfitOverride;
    if (!opts_.headwearOverride.empty()) config_.cosplayHeadwear = opts_.headwearOverride;
    if (!opts_.appendageOverride.empty()) config_.cosplayAppendage = opts_.appendageOverride;
    if (opts_.bodyTypeOverride >= 0 && opts_.bodyTypeOverride <= 2) {
        config_.bodyType = static_cast<BodyType>(opts_.bodyTypeOverride);
    }
    if (opts_.variantOverride >= 0) config_.variantIndex = opts_.variantOverride;
    if (opts_.sizeOverride > 0.2f) config_.sizeScale = clampf(opts_.sizeOverride, 0.25f, 4.0f);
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
    resetSemanticFilter();
    cursorHiddenDwell_ = 0.0;
    visibilityAlpha_ = 1.0f;
    bool ok = activateTheme(chosen, config_.variantIndex);
    if (ok && (!opts_.configPath.empty() || !opts_.watchThemeDirs.empty())) {
        watcher_.setAsyncMode(true);
        watcher_.configure(opts_.configPath, opts_.watchThemeDirs);
    }
    return ok;
}

void AppController::resetSemanticFilter() {
    filteredSemantic_ = CursorSemantic::Unknown;
    waitDwell_ = 0.0;
    appStartDwell_ = 0.0;
    loadingHold_ = 0.0;
}

CursorSemantic AppController::filterSemanticCursor(CursorSemantic raw, double dt) {
    double fdt = clampf(static_cast<float>(dt), 0.0f, 0.1f);
    if (raw == CursorSemantic::Wait) {
        waitDwell_ += fdt;
        appStartDwell_ = 0.0;
        if (waitDwell_ >= 0.45) {
            filteredSemantic_ = CursorSemantic::Wait;
            loadingHold_ = 0.40;
        }
        return filteredSemantic_;
    }
    if (raw == CursorSemantic::AppStarting) {
        appStartDwell_ += fdt;
        waitDwell_ = 0.0;
        if (appStartDwell_ >= 1.00) {
            filteredSemantic_ = CursorSemantic::AppStarting;
            loadingHold_ = 0.40;
        }
        return filteredSemantic_;
    }
    waitDwell_ = 0.0;
    appStartDwell_ = 0.0;
    if ((filteredSemantic_ == CursorSemantic::Wait || filteredSemantic_ == CursorSemantic::AppStarting) &&
        loadingHold_ > 0.0) {
        loadingHold_ -= fdt;
        return filteredSemantic_;
    }
    filteredSemantic_ = raw;
    return filteredSemantic_;
}

void AppController::saveConfig() {
    if (opts_.configPath.empty()) return;
    if (config_.save(opts_.configPath)) {
        watcher_.markSelfConfigWrite();
    }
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
    if (!opts_.configPath.empty() || !opts_.watchThemeDirs.empty()) {
        watcher_.configure(opts_.configPath, opts_.watchThemeDirs);
    }
}

bool AppController::activateTheme(const std::string& themeId, int variantIndex) {
    std::filesystem::path packDir;
    // Evict previous theme & canvases BEFORE allocating next theme to avoid 2x peak RAM!
    activeTheme_.reset();
    charCanvas_.release();
    propCanvas_.release();
    charGpuScene_.clear();

    auto next = registry_.createTheme(themeId, &packDir);
    if (!next) return false;

    ThemeRuntimeOptions rOpts{};
    rOpts.variantIndex = variantIndex;
    rOpts.scale = effectiveThemeScale();
    rOpts.chaseSpeed = config_.chaseSpeed;
    rOpts.followMode = config_.followMode;
    rOpts.offset = {config_.offsetX, config_.offsetY};
    rOpts.stripCornerBadge = config_.stripCornerBadge;
    rOpts.cosplayOutfit = config_.cosplayOutfit;
    rOpts.cosplayHeadwear = config_.cosplayHeadwear;
    rOpts.cosplayAppendage = config_.cosplayAppendage;
    rOpts.bodyType = config_.bodyType;
    rOpts.packDir = packDir;
    rOpts.pngDecoder = opts_.pngDecoder;

    if (!next->initialize(rOpts)) return false;

    activeTheme_ = std::move(next);
    activeMeta_ = activeTheme_->metadata();
    config_.themeId = activeMeta_.id;
    int maxVar = static_cast<int>(activeMeta_.variants.size()) - 1;
    config_.variantIndex = (maxVar >= 0) ? std::clamp(variantIndex, 0, maxVar) : 0;
    activeTheme_->setVariant(config_.variantIndex);
    activeTheme_->setCosplay(config_.cosplayOutfit, config_.cosplayHeadwear, config_.cosplayAppendage);
    activeTheme_->setBodyType(config_.bodyType);
    activeTheme_->setChaseSpeed(config_.chaseSpeed);
    activeTheme_->setFollowMode(config_.followMode);
    activeTheme_->setOffset({config_.offsetX, config_.offsetY});
    resetSemanticFilter();
    forceCharPixelsDirty_ = true;
    forcePropPixelsDirty_ = true;
    saveConfig();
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

const ThemeVariantInfo& AppController::activeVariant() const {
    static const ThemeVariantInfo empty;
    if (activeMeta_.variants.empty()) return empty;
    const int last = static_cast<int>(activeMeta_.variants.size()) - 1;
    return activeMeta_.variants[std::clamp(config_.variantIndex, 0, last)];
}

void AppController::setVariant(int index) {
    if (activeMeta_.variants.empty()) return;
    config_.variantIndex = std::clamp(index, 0, static_cast<int>(activeMeta_.variants.size()) - 1);
    if (activeTheme_) {
        activeTheme_->setVariant(config_.variantIndex);
        // Lazy model loading can resolve a variant to its static fallback.
        activeMeta_ = activeTheme_->metadata();
    }
    saveConfig();
}

void AppController::setCosplayOutfit(std::string outfitId) {
    setCosplay(std::move(outfitId), config_.cosplayHeadwear, config_.cosplayAppendage);
}

void AppController::setCosplayHeadwear(std::string headwearId) {
    setCosplay(config_.cosplayOutfit, std::move(headwearId), config_.cosplayAppendage);
}

void AppController::setCosplayAppendage(std::string appendageId) {
    setCosplay(config_.cosplayOutfit, config_.cosplayHeadwear, std::move(appendageId));
}

void AppController::setCosplay(std::string outfitId, std::string headwearId, std::string appendageId) {
    if (outfitId == activeMeta_.id) outfitId.clear();
    if (headwearId == activeMeta_.id) headwearId.clear();
    if (appendageId == activeMeta_.id) appendageId.clear();
    if (config_.cosplayOutfit == outfitId && config_.cosplayHeadwear == headwearId &&
        config_.cosplayAppendage == appendageId) return;
    config_.cosplayOutfit = std::move(outfitId);
    config_.cosplayHeadwear = std::move(headwearId);
    config_.cosplayAppendage = std::move(appendageId);
    if (activeTheme_) activeTheme_->setCosplay(config_.cosplayOutfit, config_.cosplayHeadwear, config_.cosplayAppendage);
    forceCharPixelsDirty_ = true;
    saveConfig();
}

void AppController::resetCosplay() {
    setCosplay({}, {}, {});
}

void AppController::setBodyType(BodyType type) {
    int raw = static_cast<int>(type);
    if (raw < 0 || raw > 2) type = BodyType::Chibi;
    if (config_.bodyType == type) return;
    config_.bodyType = type;
    if (activeTheme_) activeTheme_->setBodyType(config_.bodyType);
    forceCharPixelsDirty_ = true;
    saveConfig();
}

float AppController::effectiveThemeScale() const {
    float baselineFactor = 1.0f;
    if (nativeCursorLogicalPx_ >= 16) {
        // Default 1.0x matches the previous 2.5x size relative to system cursor metrics.
        baselineFactor = clampf((static_cast<float>(nativeCursorLogicalPx_) * 2.30f) / 84.0f, 0.90f, 2.25f);
    }
    return clampf(config_.sizeScale * baselineFactor, 0.25f, 4.50f);
}

void AppController::setNativeCursorBaselinePx(int logicalCursorPx) {
    int next = (logicalCursorPx >= 16) ? std::clamp(logicalCursorPx, 16, 128) : 0;
    if (next == nativeCursorLogicalPx_) return;
    nativeCursorLogicalPx_ = next;
    if (activeTheme_) activeTheme_->setScale(effectiveThemeScale());
    forceCharPixelsDirty_ = true;
}

void AppController::setDisplayRefreshHz(double hz) {
    if (hz >= 30.0 && hz <= 360.0) {
        displayRefreshHz_ = hz;
    }
}

void AppController::setPointerScale(float scale) {
    config_.pointerScale = clampf(scale, 0.5f, 2.5f);
    saveConfig();
}

void AppController::setScale(float scale) {
    config_.sizeScale = clampf(scale, 0.25f, 4.0f);
    if (activeTheme_) activeTheme_->setScale(effectiveThemeScale());
    saveConfig();
}

void AppController::setChaseSpeed(float speed) {
    config_.chaseSpeed = clampf(speed, 0.40f, 2.50f);
    if (activeTheme_) activeTheme_->setChaseSpeed(config_.chaseSpeed);
    saveConfig();
}

void AppController::setFollowMode(FollowMode mode) {
    config_.followMode = (mode == FollowMode::Direct) ? FollowMode::Direct : FollowMode::Chase;
    if (activeTheme_) activeTheme_->setFollowMode(config_.followMode);
    saveConfig();
}

void AppController::setGpuRendering(bool enabled) {
    config_.gpuRendering = enabled;
    forceCharPixelsDirty_ = true;
    forcePropPixelsDirty_ = true;
    saveConfig();
}

void AppController::setGpuHardwareInfo(bool supported, std::string adapterName) {
    gpuHardwareSupported_ = supported;
    gpuAdapterName_ = supported ? std::move(adapterName) : std::string{};
}

void AppController::setGpuBackendActive(bool active, std::string backendName) {
    gpuBackendActive_ = active;
    gpuBackendName_ = active ? std::move(backendName) : std::string("CPU");
}

void AppController::setOffset(Vec2 offset) {
    config_.offsetX = clampf(offset.x, -240.0f, 240.0f);
    config_.offsetY = clampf(offset.y, -240.0f, 240.0f);
    if (activeTheme_) activeTheme_->setOffset({config_.offsetX, config_.offsetY});
    saveConfig();
}

void AppController::resetDefaults() {
    config_.sizeScale = 1.0f;
    config_.chaseSpeed = 1.0f;
    config_.followMode = FollowMode::Chase;
    config_.pointerScale = 1.0f;
    config_.offsetX = 0.0f;
    config_.offsetY = 0.0f;
    config_.pointerMode = PointerMode::MiniArrow;
    config_.keepSystemCursor = false;
    config_.targetFps = 120;
    config_.gpuRendering = true;
    config_.stripCornerBadge = true;
    config_.hotReload = true;
    config_.paused = false;
    config_.cosplayOutfit.clear();
    config_.cosplayHeadwear.clear();
    config_.cosplayAppendage.clear();
    config_.bodyType = BodyType::Chibi;
    forceCharPixelsDirty_ = true;
    forcePropPixelsDirty_ = true;
    if (activeTheme_) {
        activeTheme_->setScale(effectiveThemeScale());
        activeTheme_->setChaseSpeed(config_.chaseSpeed);
        activeTheme_->setFollowMode(config_.followMode);
        activeTheme_->setOffset({config_.offsetX, config_.offsetY});
        activeTheme_->setStripCornerBadge(config_.stripCornerBadge);
        activeTheme_->setCosplay({}, {}, {});
        activeTheme_->setBodyType(config_.bodyType);
    }
    saveConfig();
}

void AppController::setPointerMode(PointerMode mode) {
    config_.pointerMode = mode;
    config_.keepSystemCursor = (mode == PointerMode::KeepSystem);
    saveConfig();
}

void AppController::setTargetFps(int fps) {
    config_.targetFps = (fps <= 60) ? 60 : 120;
    saveConfig();
}

void AppController::setStripCornerBadge(bool enabled) {
    config_.stripCornerBadge = enabled;
    if (activeTheme_) activeTheme_->setStripCornerBadge(enabled);
    saveConfig();
}

void AppController::setHotReloadEnabled(bool enabled) {
    config_.hotReload = enabled;
    if (enabled) watcher_.resetSnapshots();
    saveConfig();
}

void AppController::togglePause() {
    config_.paused = !config_.paused;
    saveConfig();
}

HotReloadEvents AppController::pollHotReload(double nowSec) {
    HotReloadEvents ev{};
    if (!config_.hotReload) return ev;
    if (opts_.configPath.empty() && opts_.watchThemeDirs.empty()) return ev;

    ev = watcher_.poll(nowSec);
    if (ev.configChanged && !opts_.configPath.empty()) {
        AppConfig reloaded = config_;
        if (reloaded.load(opts_.configPath)) {
            std::string prevTheme = config_.themeId;
            int prevVar = config_.variantIndex;
            config_ = reloaded;
            if (config_.themeId != prevTheme) {
                std::string chosen = registry_.findById(config_.themeId)
                    ? config_.themeId
                    : registry_.defaultThemeId();
                activateTheme(chosen, config_.variantIndex);
            } else if (activeTheme_) {
                if (config_.variantIndex != prevVar) {
                    activeTheme_->setVariant(config_.variantIndex);
                    activeMeta_ = activeTheme_->metadata();
                }
                activeTheme_->setCosplay(config_.cosplayOutfit, config_.cosplayHeadwear, config_.cosplayAppendage);
                activeTheme_->setBodyType(config_.bodyType);
                activeTheme_->setScale(effectiveThemeScale());
                activeTheme_->setChaseSpeed(config_.chaseSpeed);
                activeTheme_->setFollowMode(config_.followMode);
                activeTheme_->setOffset({config_.offsetX, config_.offsetY});
                activeTheme_->setStripCornerBadge(config_.stripCornerBadge);
            }
            ++hotReloadCount_;
            lastHotReloadTime_ = nowSec;
        }
    }
    if (ev.themesChanged) {
        reloadThemes();
        ++hotReloadCount_;
        lastHotReloadTime_ = nowSec;
    }
    return ev;
}

void AppController::onMonitorChanged(const RectI& area, float dpiScale, Vec2 cursorPos) {
    if (activeTheme_) activeTheme_->onMonitorChanged(area, dpiScale, cursorPos);
}

FrameOutput AppController::stepAndRender(const InputSnapshot& input, double dt) {
    return stepFrame(input, dt, false);
}

FrameOutput AppController::stepFrame(const InputSnapshot& input, double dt, bool preferGpuScene) {
    FrameOutput out{};
    charGpuScene_.clear();
    if (!activeTheme_ || config_.paused) return out;

    double fdt = clampf(static_cast<float>(dt), 0.0f, 0.1f);
    if (!input.systemCursorVisible) {
        cursorHiddenDwell_ += fdt;
        if (cursorHiddenDwell_ >= 0.045) {
            visibilityAlpha_ = std::max(0.0f, visibilityAlpha_ - static_cast<float>(fdt) * 10.5f);
        }
    } else {
        cursorHiddenDwell_ = 0.0;
        double fadeDt = std::min(fdt, 0.025);
        visibilityAlpha_ = std::min(1.0f, visibilityAlpha_ + static_cast<float>(fadeDt) * 9.5f);
    }

    // Always step physics/drags/semantic cursor filter so hiding never freezes state or drops releases!
    InputSnapshot filtered = input;
    filtered.semanticCursor = filterSemanticCursor(input.semanticCursor, dt);
    activeTheme_->update(filtered, dt);

    if (visibilityAlpha_ <= 0.01f) {
        out.charReq.visible = false;
        out.propReq.visible = false;
        propCanvas_.release();
        out.nextIntervalSec = 1.0 / 30.0;
        return out;
    }

    out.charReq = activeTheme_->characterLayerRequest();
    out.propReq = activeTheme_->propLayerRequest();

    float dpi = std::max(0.5f, input.dpiScale);

    if (out.charReq.visible && out.charReq.width > 0 && out.charReq.height > 0 && out.charReq.alpha > 0) {
        int pxW = std::max(1, static_cast<int>(std::ceil(out.charReq.width * dpi)));
        int pxH = std::max(1, static_cast<int>(std::ceil(out.charReq.height * dpi)));
        bool alphaChanged = (std::abs(visibilityAlpha_ - lastRenderedVisAlpha_) > 0.004f);
        out.charReq.alpha = static_cast<uint8_t>(std::round(static_cast<float>(out.charReq.alpha) * visibilityAlpha_));

        if (preferGpuScene && activeTheme_->buildGpuScene(charGpuScene_, dpi)) {
            charGpuScene_.widthPx = pxW;
            charGpuScene_.heightPx = pxH;
            charGpuScene_.globalAlpha = out.charReq.alpha;
            if (charCanvas_.byteSize() > 0) charCanvas_.release();
            out.charReq.pixelsDirty = (out.charReq.pixelsDirty || forceCharPixelsDirty_ || alphaChanged);
            forceCharPixelsDirty_ = false;
            lastRenderedVisAlpha_ = visibilityAlpha_;
        } else {
            charGpuScene_.clear();
            bool resized = (charCanvas_.width() != pxW || charCanvas_.height() != pxH);
            bool needDraw = resized || out.charReq.pixelsDirty || forceCharPixelsDirty_ || alphaChanged;
            if (needDraw) {
                if (resized) charCanvas_.resize(pxW, pxH);
                else charCanvas_.clear();
                activeTheme_->renderCharacter(charCanvas_, dpi);
                out.charReq.pixelsDirty = true;
                forceCharPixelsDirty_ = false;
                lastRenderedVisAlpha_ = visibilityAlpha_;
            } else {
                out.charReq.pixelsDirty = false;
            }
        }
    }

    if (out.propReq.visible && out.propReq.width > 0 && out.propReq.height > 0 && out.propReq.alpha > 0) {
        int pxW = std::max(1, static_cast<int>(std::ceil(out.propReq.width * dpi)));
        int pxH = std::max(1, static_cast<int>(std::ceil(out.propReq.height * dpi)));
        bool resized = (propCanvas_.width() != pxW || propCanvas_.height() != pxH);
        bool needDraw = resized || out.propReq.pixelsDirty || forcePropPixelsDirty_;
        if (needDraw) {
            if (resized) propCanvas_.resize(pxW, pxH);
            else propCanvas_.clear();
            activeTheme_->renderProp(propCanvas_, dpi);
            out.propReq.pixelsDirty = true;
            forcePropPixelsDirty_ = false;
        } else {
            out.propReq.pixelsDirty = false;
        }
        out.propReq.alpha = static_cast<uint8_t>(std::round(static_cast<float>(out.propReq.alpha) * visibilityAlpha_));
    } else {
        if (propCanvas_.byteSize() > 0) propCanvas_.release();
        forcePropPixelsDirty_ = true;
    }

    const int effMaxFps = std::max(30, static_cast<int>(std::lround(std::min(static_cast<double>(config_.targetFps), displayRefreshHz_))));
    double wantHz = std::min(static_cast<double>(effMaxFps), std::max(10.0, activeTheme_->recommendedHz(effMaxFps)));
    // Snap down-clocked rates to exact integer divisors of effMaxFps (eliminates 45/18 Hz pulldown judder!).
    double div = std::max(1.0, std::round(static_cast<double>(effMaxFps) / std::max(1.0, wantHz)));
    double snappedHz = std::max(10.0, static_cast<double>(effMaxFps) / div);
    out.nextIntervalSec = 1.0 / snappedHz;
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
