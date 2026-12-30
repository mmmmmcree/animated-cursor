#include "ani_anime_theme.h"

#include "core/config_store.h"
#include "platform/platform.h"
#include <algorithm>
#include <cmath>

namespace ac {

namespace {

std::filesystem::path expandTilde(const std::string& raw, const std::filesystem::path& baseDir) {
    if (raw.empty()) return {};
    std::string s = raw;
    if (s[0] == '~' && (s.size() == 1 || s[1] == '/' || s[1] == '\\')) {
        std::string home = platform::getEnvUtf8("HOME");
        if (home.empty()) home = platform::getEnvUtf8("USERPROFILE");
        if (!home.empty()) {
            s = home + s.substr(1);
        }
    }
    std::filesystem::path p = pathFromUtf8(s);
    return p.is_absolute() ? p : (baseDir / p);
}

bool dirExists(const std::filesystem::path& p) {
    if (p.empty()) return false;
    std::error_code ec;
    return std::filesystem::exists(p, ec) && std::filesystem::is_directory(p, ec);
}

} // namespace

bool AniAnimeTheme::parsePackIni(const std::filesystem::path& iniPath, AniPackSpec& outSpec) {
    IniFile ini;
    if (!ini.load(iniPath)) return false;

    outSpec = AniPackSpec{};
    outSpec.packDir = iniPath.parent_path();

    outSpec.meta.id = ini.getString("theme", "id", "");
    outSpec.meta.displayName = ini.getString("theme", "name", outSpec.meta.id);
    outSpec.meta.description = ini.getString("theme", "description", "");
    outSpec.meta.accentColor = parseHexColor(ini.getString("theme", "accent_color", "#FF8FAB"));
    outSpec.meta.supportsCornerStripToggle = true;

    outSpec.pixelArt = ini.getBool("theme", "pixel_art", true);
    outSpec.defaultScale = ini.getFloat("theme", "default_scale", 1.0f);
    outSpec.propType = ini.getString("theme", "prop_type", "peanut");
    outSpec.idleStripSpec = ini.getString("theme", "idle_strip", "disconnected_top_left");

    // Resolution order:
    // 1. ANIMATED_CURSOR_ANYA_DIR env var (for id == "anya")
    // 2. Platform-specific asset_root.<windows|linux|macos> if directory exists
    // 3. Generic asset_root relative to packDir if directory exists
    std::filesystem::path chosenRoot;
    if (outSpec.meta.id == "anya") {
        std::string envDir = platform::getEnvUtf8("ANIMATED_CURSOR_ANYA_DIR");
        if (!envDir.empty()) {
            std::filesystem::path candidate = expandTilde(envDir, outSpec.packDir);
            if (dirExists(candidate)) chosenRoot = candidate;
        }
    }
    if (chosenRoot.empty()) {
        std::string platKey = "asset_root." + platform::platformKey();
        std::string platVal = ini.getString("theme", platKey, "");
        if (!platVal.empty()) {
            std::filesystem::path candidate = expandTilde(platVal, outSpec.packDir);
            if (dirExists(candidate)) chosenRoot = candidate;
        }
    }
    if (chosenRoot.empty()) {
        std::string fallback = ini.getString("theme", "asset_root", "");
        if (!fallback.empty()) {
            std::filesystem::path candidate = expandTilde(fallback, outSpec.packDir);
            if (dirExists(candidate)) chosenRoot = candidate;
        }
    }
    if (chosenRoot.empty()) chosenRoot = outSpec.packDir;
    outSpec.assetRoot = chosenRoot;

    for (int i = 0; i < 16; ++i) {
        std::string idx = std::to_string(i);
        std::string idle = ini.getString("variants", idx + ".idle", "");
        if (idle.empty()) break;
        std::string vname = ini.getString("variants", idx + ".name", "Variant " + idx);
        outSpec.variants.push_back(AniVariantDef{vname, idle});
        outSpec.meta.variants.push_back(ThemeVariantInfo{vname});
    }

    auto readClip = [&](const char* key) -> AniClipDef {
        AniClipDef cd;
        cd.relPath = ini.getString("clips", key, "");
        cd.stripSpec = ini.getString("clips", std::string(key) + ".strip", "none");
        return cd;
    };
    outSpec.happy = readClip("happy");
    outSpec.smug = readClip("smug");
    outSpec.help = readClip("help");
    outSpec.peanut = readClip("peanut");
    outSpec.shock = readClip("shock");
    outSpec.petrified = readClip("petrified");
    outSpec.peek = readClip("peek");

    return !outSpec.meta.id.empty();
}

AniAnimeTheme::AniAnimeTheme(AniPackSpec spec) : spec_(std::move(spec)) {}

std::filesystem::path AniAnimeTheme::resolveAssetPath(const std::string& rel) const {
    if (rel.empty()) return {};
    std::filesystem::path p = pathFromUtf8(rel);
    return p.is_absolute() ? p : (spec_.assetRoot / p);
}

void AniAnimeTheme::loadAllClips() {
    variantIdleClips_.clear();

    auto loadOne = [&](const std::string& rel, const std::string& stripSpec, SpriteClip& dst) {
        dst = {};
        if (rel.empty()) return;
        std::filesystem::path full = resolveAssetPath(rel);
        StripOptions opts = stripCornerBadge_ ? parseStripSpec(stripSpec) : StripOptions{};
        std::string ext = full.extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        std::error_code ec;
        if (ext == ".ani") {
            AniLoader::loadAni(full, opts, dst, pngDecoder_);
        } else if (ext == ".png") {
            SpriteFrame f;
            if (AniLoader::loadPngFrame(full, opts, f, pngDecoder_)) {
                dst.frames.push_back(std::move(f));
                dst.sequence = {0};
                dst.durations = {0.1f};
                dst.totalDuration = 0.1f;
                AniLoader::recomputeBounds(dst);
            }
        } else if (std::filesystem::is_directory(full, ec)) {
            AniLoader::loadPngFolder(full, opts, 0.08f, dst, pngDecoder_);
        }
    };

    for (const auto& v : spec_.variants) {
        SpriteClip clip;
        loadOne(v.idlePath, stripCornerBadge_ ? spec_.idleStripSpec : "none", clip);
        variantIdleClips_.push_back(std::move(clip));
    }

    loadOne(spec_.happy.relPath, spec_.happy.stripSpec, happyClip_);
    loadOne(spec_.smug.relPath, spec_.smug.stripSpec, smugClip_);
    loadOne(spec_.help.relPath, spec_.help.stripSpec, helpClip_);
    loadOne(spec_.peanut.relPath, spec_.peanut.stripSpec, peanutClip_);
    loadOne(spec_.shock.relPath, spec_.shock.stripSpec, shockClip_);
    loadOne(spec_.petrified.relPath, spec_.petrified.stripSpec, petrifiedClip_);
    loadOne(spec_.peek.relPath, spec_.peek.stripSpec, peekClip_);
}

bool AniAnimeTheme::initialize(const ThemeRuntimeOptions& opts) {
    pngDecoder_ = opts.pngDecoder;
    scale_ = clampf(opts.scale, 0.25f, 4.5f);
    chaseSpeed_ = clampf(opts.chaseSpeed, 0.40f, 2.50f);
    followMode_ = opts.followMode;
    offset_ = opts.offset;
    stripCornerBadge_ = opts.stripCornerBadge;
    variantIndex_ = opts.variantIndex;
    loadAllClips();
    if (!variantIdleClips_.empty()) {
        variantIndex_ = std::clamp(variantIndex_, 0, static_cast<int>(variantIdleClips_.size()) - 1);
    } else {
        variantIndex_ = 0;
    }
    return true;
}

void AniAnimeTheme::setVariant(int index) {
    if (variantIdleClips_.empty()) return;
    variantIndex_ = std::clamp(index, 0, static_cast<int>(variantIdleClips_.size()) - 1);
    squashSpring_.impulse(-3.2f);
}

void AniAnimeTheme::setScale(float scale) {
    scale_ = clampf(scale, 0.25f, 4.5f);
    squashSpring_.impulse(2.0f);
}

void AniAnimeTheme::setStripCornerBadge(bool enabled) {
    if (stripCornerBadge_ == enabled) return;
    stripCornerBadge_ = enabled;
    loadAllClips();
}

void AniAnimeTheme::onMonitorChanged(const RectI& area, float dpiScale, Vec2 cursorPos) {
    float newDpi = std::max(0.5f, dpiScale);
    bool isMonitorSwitch = initializedPos_ &&
        (area.left != monitorRect_.left || area.top != monitorRect_.top ||
         area.right != monitorRect_.right || area.bottom != monitorRect_.bottom ||
         std::abs(newDpi - dpiScale_) > 0.01f);
    monitorRect_ = area;
    dpiScale_ = newDpi;
    if (isMonitorSwitch) return;
    Vec2 start = cursorPos + Vec2{42.0f * scale_ * dpiScale_, 54.0f * scale_ * dpiScale_};
    posSpring_.reset(start);
    directOrbitInit_ = false;
    initializedPos_ = true;
}

const SpriteClip& AniAnimeTheme::clipForState(ExprState state) const {
    auto fallbackIdle = [&]() -> const SpriteClip& {
        if (!variantIdleClips_.empty()) {
            return variantIdleClips_[std::clamp(variantIndex_, 0, static_cast<int>(variantIdleClips_.size()) - 1)];
        }
        return happyClip_;
    };

    switch (state) {
    case ExprState::Happy: return !happyClip_.empty() ? happyClip_ : fallbackIdle();
    case ExprState::Smug: return !smugClip_.empty() ? smugClip_ : fallbackIdle();
    case ExprState::Help: return !helpClip_.empty() ? helpClip_ : fallbackIdle();
    case ExprState::Peanut: return !peanutClip_.empty() ? peanutClip_ : fallbackIdle();
    case ExprState::Shock: return !shockClip_.empty() ? shockClip_ : fallbackIdle();
    case ExprState::Petrified: return !petrifiedClip_.empty() ? petrifiedClip_ : fallbackIdle();
    case ExprState::Peek: return !peekClip_.empty() ? peekClip_ : fallbackIdle();
    case ExprState::Sleep:
    case ExprState::Idle:
    default: return fallbackIdle();
    }
}

void AniAnimeTheme::update(const InputSnapshot& input, double dt) {
    animTime_ += static_cast<float>(dt);
    lastTime_ = input.time;
    dpiScale_ = std::max(0.5f, input.dpiScale);
    monitorRect_ = input.monitorRect;

    const float s = scale_ * dpiScale_;
    if (!initializedPos_) {
        posSpring_.reset(input.cursorPos + Vec2{36.0f * s, 58.0f * s});
        initializedPos_ = true;
    }

    Vec2 effOff = offset_ * s;
    if (input.cursorPos.x + effOff.x > monitorRect_.right - 56.0f * s) effOff.x = -std::abs(effOff.x);
    if (input.cursorPos.y + effOff.y > monitorRect_.bottom - 24.0f * s) effOff.y = -std::abs(effOff.y) * 0.65f;
    Vec2 target = input.cursorPos + effOff;
    if (input.dragging) target = input.cursorPos + Vec2{effOff.x * 0.72f, effOff.y * 0.72f};
    target.x = clampf(target.x, monitorRect_.left + 48.0f * s, monitorRect_.right - 48.0f * s);
    target.y = clampf(target.y, monitorRect_.top + 96.0f * s, monitorRect_.bottom - 18.0f * s);

    Vec2 pos{};
    Vec2 vel{};
    if (followMode_ == FollowMode::Direct) {
        if (!directOrbitInit_) {
            directOrbitAngle_ = (length2(offset_) > 1.0f) ? std::atan2(offset_.y, offset_.x) : 0.78f;
            directOrbitInit_ = true;
        }
        const float minX = monitorRect_.left + 48.0f * s;
        const float maxX = monitorRect_.right - 48.0f * s;
        const float minY = monitorRect_.top + 96.0f * s;
        const float maxY = monitorRect_.bottom - 18.0f * s;
        const float dragMul = input.dragging ? 0.78f : 1.0f;
        const float rx = 52.0f * s * dragMul;
        const float ry = 56.0f * s * dragMul;
        if (length2(input.velocity) > 45.0f * dpiScale_) {
            const float desiredAng = std::atan2(-input.velocity.y, -input.velocity.x);
            const float dAng = angleWrap(desiredAng - directOrbitAngle_);
            directOrbitAngle_ = angleWrap(directOrbitAngle_ + dAng * expSmoothing(10.0f, dt));
        }
        float ox = std::cos(directOrbitAngle_) * rx;
        float oy = std::sin(directOrbitAngle_) * ry;
        if (input.cursorPos.x + ox > maxX) ox = -std::abs(ox);
        else if (input.cursorPos.x + ox < minX) ox = std::abs(ox);
        if (input.cursorPos.y + oy > maxY) oy = -std::abs(oy);
        else if (input.cursorPos.y + oy < minY) oy = std::abs(oy);
        target.x = clampf(input.cursorPos.x + ox, minX, maxX);
        target.y = clampf(input.cursorPos.y + oy, minY, maxY);

        posSpring_.reset(target);
        pos = target;
        vel = input.velocity;
        float vl = length2(vel);
        float maxV = 1200.0f * dpiScale_;
        if (vl > maxV && vl > 1e-4f) vel *= (maxV / vl);
    } else {
        const float k2 = chaseSpeed_ * chaseSpeed_;
        if (input.dragging) posSpring_.setParams(460.0f * k2, 30.0f * chaseSpeed_);
        else if (input.speed > 700.0f) posSpring_.setParams(320.0f * k2, 24.0f * chaseSpeed_);
        else posSpring_.setParams(240.0f * k2, 21.0f * chaseSpeed_);

        pos = posSpring_.step(target, dt);
        vel = posSpring_.velocity();
    }
    currentSpeed_ = length2(vel);

    float targetTilt = clampf(vel.x * 0.00028f, -0.26f, 0.26f);
    tiltSpring_.step(targetTilt, dt);

    if (vel.x > 165.0f * dpiScale_) facing_ = 1.0f;
    else if (vel.x < -165.0f * dpiScale_) facing_ = -1.0f;
    flipScaleX_ = lerpf(flipScaleX_, facing_, expSmoothing(18.0f, dt));

    if (currentSpeed_ > 110.0f * dpiScale_) {
        float freq = clampf(currentSpeed_ / (170.0f * dpiScale_), 4.2f, 10.5f);
        hopPhase_ = std::fmod(hopPhase_ + static_cast<float>(dt) * freq * kPi, kTau * 100.0f);
        float amp = clampf((currentSpeed_ - 110.0f * dpiScale_) / (500.0f * dpiScale_), 0.2f, 1.0f) * 9.0f * scale_;
        hopOffset_ = -std::abs(std::sin(hopPhase_)) * amp;
    } else {
        hopOffset_ = lerpf(hopOffset_, 0.0f, expSmoothing(14.0f, dt));
    }

    float breathRate = (input.quietSeconds >= 4.5) ? 1.5f : 2.9f;
    float breathAmp = (input.quietSeconds >= 4.5) ? 3.0f : 1.9f;
    breathOffset_ = std::sin(animTime_ * breathRate) * breathAmp * scale_;

    if (input.shakeTriggered) {
        dizzyUntil_ = input.time + 1.55;
        squashSpring_.impulse(-4.5f);
        particles_.spawnSweat({26.0f * scale_, -66.0f * scale_}, {36.0f * scale_, -24.0f * scale_}, 8.0f * scale_);
        particles_.spawnShockLines({0.0f, -52.0f * scale_}, 38.0f * scale_, 5, ColorF::fromHex(0xFFD166));
    }

    const float fdt = clampf(static_cast<float>(dt), 0.001f, 0.05f);
    const WheelDominantAxis wheelAxis = resolveWheelAxis(input.effectiveWheelY(), input.effectiveWheelX());
    if (wheelAxis == WheelDominantAxis::Vertical) {
        flip_.trigger(somersaultDeltaFromWheelY(input.effectiveWheelY()), 0.52f);
        happyUntil_ = std::max(happyUntil_, input.time + 0.65);
        squashSpring_.impulse(4.8f);
        particles_.spawnMiniPeanut({-12.0f * scale_, -52.0f * scale_}, {-55.0f * scale_, -120.0f * scale_}, 8.5f * scale_);
        particles_.spawnMiniPeanut({14.0f * scale_, -52.0f * scale_}, {60.0f * scale_, -105.0f * scale_}, 7.5f * scale_);
    } else if (wheelAxis == WheelDominantAxis::Horizontal) {
        twirl_.trigger(input.effectiveWheelX(), 0.48f);
        happyUntil_ = std::max(happyUntil_, input.time + 0.60);
        squashSpring_.impulse(3.2f);
        particles_.burstSparkles({0.0f, -52.0f * scale_}, 5, 88.0f * scale_, 7.5f * scale_, ColorF::fromHex(0xFFD166));
    }

    if (input.leftClicked) {
        happyUntil_ = input.time + 0.55;
        squashSpring_.impulse(-4.6f);
        int burst = std::min(12, 5 + input.clickCombo * 2);
        particles_.burstSparkles({0.0f, -48.0f * scale_}, burst, 95.0f * scale_, 8.5f * scale_, ColorF::fromHex(0xFFD166));
        if (input.clickCombo >= 2) {
            particles_.spawnHeart({18.0f * scale_, -74.0f * scale_}, {14.0f * scale_, -50.0f * scale_}, 9.0f * scale_, ColorF::fromHex(0xFF7FA8));
        }
        particles_.spawnClickRing({0.0f, -38.0f * scale_}, 16.0f * scale_, 56.0f * scale_, spec_.meta.accentColor.withAlpha(0.75f));
    }

    if (input.rightClicked || input.middleClicked) {
        smugUntil_ = input.time + 0.65;
        squashSpring_.impulse(3.5f);
        particles_.burstSparkles({22.0f * scale_, -62.0f * scale_}, 4, 65.0f * scale_, 7.0f * scale_, ColorF::fromHex(0x9BE7FF));
    }

    if (flip_.step(fdt)) {
        squashSpring_.impulse(-4.8f);
    }
    twirl_.step(fdt);

    ExprState prevState = state_;
    if (input.dragging) state_ = ExprState::Peanut;
    else if (input.time < dizzyUntil_) state_ = ExprState::Shock;
    else if (input.time < happyUntil_) state_ = ExprState::Happy;
    else if (input.time < smugUntil_) state_ = ExprState::Smug;
    else if (input.semanticCursor == CursorSemantic::Wait) state_ = ExprState::Petrified;
    else if (input.semanticCursor == CursorSemantic::No) state_ = ExprState::Shock;
    else if (input.semanticCursor == CursorSemantic::Hand) state_ = ExprState::Happy;
    else if (input.semanticCursor == CursorSemantic::IBeam) state_ = ExprState::Peek;
    else if (input.semanticCursor == CursorSemantic::AppStarting) state_ = ExprState::Smug;
    else if (input.semanticCursor == CursorSemantic::Help) state_ = ExprState::Help;
    else if (input.semanticCursor == CursorSemantic::Cross) state_ = ExprState::Peanut;
    else if (input.quietSeconds >= 4.5) state_ = ExprState::Sleep;
    else state_ = ExprState::Idle;

    if (state_ != prevState) squashSpring_.impulse(-2.2f);

    if (state_ == ExprState::Petrified || state_ == ExprState::Shock) {
        shiverOffset_ = std::sin(animTime_ * 56.0f) * 2.2f * scale_;
        if (input.time >= nextShockLineTime_) {
            particles_.spawnShockLines({0.0f, -52.0f * scale_}, 36.0f * scale_, 3, ColorF::fromHex(0x8FD3FF, 0.85f));
            nextShockLineTime_ = input.time + 0.48;
        }
    } else {
        shiverOffset_ = 0.0f;
    }

    if (input.semanticCursor == CursorSemantic::Hand && input.time >= nextHandSparkleTime_) {
        particles_.burstSparkles({0.0f, -58.0f * scale_}, 2, 48.0f * scale_, 6.0f * scale_, ColorF::fromHex(0xFFE082, 0.9f));
        nextHandSparkleTime_ = input.time + 0.55;
    }
    if (state_ == ExprState::Sleep && input.time >= nextSleepZTime_) {
        particles_.spawnSleepZ({22.0f * scale_, -66.0f * scale_}, 12.0f * scale_, ColorF::fromHex(0xFFB3C6, 0.95f));
        nextSleepZTime_ = input.time + 0.92;
    }

    squashSpring_.step(1.0f, dt);

    for (auto& g : ghosts_) {
        if (g.valid) {
            g.age += static_cast<float>(dt);
            if (g.age > 0.19f) g.valid = false;
        }
    }
    if (currentSpeed_ > 620.0f * dpiScale_ && input.time >= nextGhostSampleTime_) {
        const SpriteClip& activeClip = clipForState(state_);
        const SpriteFrame* frame = activeClip.sampleAt(animTime_);
        float sy = squashSpring_.value;
        float sx = (sy > 0.25f) ? (1.0f / sy) : 1.0f;
        ghosts_[ghostCursor_ % ghosts_.size()] = GhostSample{
            true, pos, tiltSpring_.value, flipScaleX_, sx, sy, hopOffset_, 0.0f, frame
        };
        ++ghostCursor_;
        nextGhostSampleTime_ = input.time + 0.032;
    }

    if (input.dragging) {
        propActive_ = true;
        propDragging_ = true;
        Vec2 prevProp = propPos_;
        propPos_ = input.cursorPos;
        if (length2(prevProp) > 0.0f) {
            Vec2 iv = (propPos_ - prevProp) / std::max(0.004f, static_cast<float>(dt));
            propVel_ = lerp2(propVel_, iv, 0.4f);
            propVel_.x = clampf(propVel_.x, -1200.0f * dpiScale_, 1200.0f * dpiScale_);
            propVel_.y = clampf(propVel_.y, -1200.0f * dpiScale_, 1200.0f * dpiScale_);
        }
        propRot_ = std::fmod(propRot_ + static_cast<float>(dt) * 4.5f + input.delta.x * 0.025f, kTau);
        propAlpha_ = 1.0f;
    } else if (propDragging_) {
        propDragging_ = false;
        propReleaseTime_ = input.time;
        propRotVel_ = (propVel_.x >= 0.0f ? 1.0f : -1.0f) * clampf(std::abs(propVel_.x) * 0.015f, 3.0f, 14.0f);
        if (std::abs(propVel_.y) < 120.0f) propVel_.y = -240.0f * dpiScale_;
    } else if (propActive_) {
        double elapsed = input.time - propReleaseTime_;
        if (elapsed > 0.95) {
            propActive_ = false;
        } else {
            const float propDt = clampf(static_cast<float>(dt), 0.0f, 0.1f);
            propVel_.y += 680.0f * dpiScale_ * propDt;
            propVel_ *= std::exp(-2.2f * propDt);
            propPos_ += propVel_ * propDt;
            propRot_ += propRotVel_ * propDt;
            propAlpha_ = 1.0f - smoothstep(0.45f, 0.95f, static_cast<float>(elapsed));
        }
    }

    particles_.update(dt);
}

double AniAnimeTheme::recommendedHz(int maxFps) const {
    if (propActive_ || particles_.hasAlive() || flip_.isActive() || twirl_.isActive() ||
        currentSpeed_ > 35.0f * dpiScale_) {
        return static_cast<double>(maxFps);
    }
    if (state_ == ExprState::Sleep) return 18.0;
    if (state_ == ExprState::Idle) return std::min(maxFps, 30);
    return static_cast<double>(maxFps);
}

LayerRequest AniAnimeTheme::characterLayerRequest() const {
    LayerRequest req{};
    req.visible = initializedPos_;
    int side = std::max(140, static_cast<int>(std::ceil(220.0f * scale_)));
    req.width = side;
    req.height = side;
    Vec2 pos = posSpring_.position();
    req.screenX = static_cast<int>(std::round(pos.x - (side * 0.5f) * dpiScale_));
    req.screenY = static_cast<int>(std::round(pos.y - (side * 0.80f) * dpiScale_));
    req.alpha = 255;
    return req;
}

void AniAnimeTheme::drawProceduralAnyaFallback(Canvas2D& canvas, float halfSize, float alpha) const {
    float s = halfSize / 36.0f;
    canvas.fillEllipse({0, -34.0f * s}, 27.0f * s, 25.0f * s, ColorF{0.20f, 0.12f, 0.16f, alpha});
    canvas.fillEllipse({0, -34.0f * s}, 24.5f * s, 22.5f * s, ColorF{0.97f, 0.66f, 0.72f, alpha});
    for (float sign : {-1.0f, 1.0f}) {
        canvas.fillEllipse({sign * 20.0f * s, -52.0f * s}, 7.0f * s, 8.5f * s, ColorF{0.18f, 0.18f, 0.22f, alpha});
        canvas.fillEllipse({sign * 19.0f * s, -51.0f * s}, 3.0f * s, 5.0f * s, ColorF{0.95f, 0.78f, 0.28f, alpha});
    }
    canvas.fillEllipse({0, -30.0f * s}, 18.0f * s, 16.0f * s, ColorF{1.0f, 0.92f, 0.87f, alpha});
    for (float sign : {-1.0f, 1.0f}) {
        canvas.fillEllipse({sign * 7.5f * s, -30.0f * s}, 4.0f * s, 4.8f * s, ColorF{0.22f, 0.68f, 0.45f, alpha});
        canvas.fillEllipse({sign * 8.6f * s, -31.8f * s}, 1.6f * s, 1.8f * s, ColorF{1.0f, 1.0f, 1.0f, alpha});
    }
    canvas.fillRoundedRect({-15.0f * s, -15.0f * s, 15.0f * s, 0.0f}, 6.0f * s, 6.0f * s, ColorF{0.18f, 0.18f, 0.22f, alpha});
    canvas.fillCircle({0, -10.0f * s}, 3.2f * s, ColorF{0.95f, 0.82f, 0.32f, alpha});
}

void AniAnimeTheme::drawSpriteOrFallback(
    Canvas2D& canvas,
    const SpriteClip& clip,
    const SpriteFrame* frame,
    Vec2 pivotLocal,
    float scaleX,
    float scaleY,
    float tiltRad,
    float alpha,
    float spinScaleX,
    float spinScaleY) const {
    const float targetH = 82.0f * scale_;
    canvas.pushTransform();
    canvas.concatTransform(Mat2D::translate(pivotLocal.x, pivotLocal.y));
    canvas.concatTransform(Mat2D::translate(0.0f, -targetH * 0.45f));
    canvas.concatTransform(Mat2D::rotate(tiltRad));
    if (spinScaleX != 1.0f || spinScaleY != 1.0f) {
        canvas.concatTransform(Mat2D::scale(spinScaleX, spinScaleY));
    }
    canvas.concatTransform(Mat2D::translate(0.0f, targetH * 0.45f));
    canvas.concatTransform(Mat2D::scale(scaleX, scaleY));

    if (frame && !clip.empty() && clip.contentHeight > 1.0f) {
        float drawScale = targetH / clip.contentHeight;
        float w = frame->width * drawScale;
        float h = frame->height * drawScale;
        float dx = -clip.pivotX * drawScale;
        float dy = -clip.pivotY * drawScale;
        // Bilinear sampling on the 128x128 4x pixel art gives silky anti-aliased tilt & squash!
        canvas.drawSprite(*frame, RectF{dx, dy, dx + w, dy + h}, alpha, false);
    } else {
        drawProceduralAnyaFallback(canvas, targetH * 0.5f, alpha);
    }

    canvas.popTransform();
}

void AniAnimeTheme::renderCharacter(Canvas2D& canvas, float dpiScale) {
    int side = std::max(140, static_cast<int>(std::ceil(220.0f * scale_)));
    canvas.setTransform(Mat2D::scale(dpiScale, dpiScale));

    const Vec2 pivot{side * 0.5f, side * 0.80f};
    const Vec2 curPos = posSpring_.position();

    // Wheel 3D pitch flip & yaw turntable motion
    const bool flipping = flip_.isActive();
    const bool twirling = twirl_.isActive();
    float spinScaleX = 1.0f;
    float spinScaleY = 1.0f;
    float wheelTilt = 0.0f;
    float wheelHop = 0.0f;
    if (flipping) {
        const float cP = std::cos(flip_.angle);
        const float sP = std::sin(flip_.angle);
        const float pitchSy = ((cP >= 0.0f) ? 1.0f : -1.0f) * (0.24f + 0.76f * std::abs(cP));
        const float depthMul = 1.0f + 0.14f * sP;
        spinScaleX *= depthMul;
        spinScaleY *= pitchSy * depthMul;
        wheelTilt += 0.18f * sP;
        wheelHop = std::max(wheelHop, 24.0f * scale_ * flip_.hopArc());
    }
    if (twirling) {
        const float cY = std::cos(twirl_.angle);
        const float sY = std::sin(twirl_.angle);
        const float yawSx = ((cY >= 0.0f) ? 1.0f : -1.0f) * (0.24f + 0.76f * std::abs(cY));
        spinScaleX *= yawSx;
        wheelTilt += twirl_.dir * 0.12f * sY;
        wheelHop = std::max(wheelHop, 10.0f * scale_ * twirl_.hopArc());
    }

    // Soft anime ground shadow
    float lift = clampf((-hopOffset_ + wheelHop) / (24.0f * scale_ + 1.0f), 0.0f, 0.5f);
    canvas.fillEllipse(
        {pivot.x, pivot.y + 2.0f * scale_},
        28.0f * scale_ * (1.0f - lift * 0.35f),
        7.5f * scale_ * (1.0f - lift * 0.35f),
        ColorF{0.16f, 0.08f, 0.14f, 0.24f});

    const SpriteClip& activeClip = clipForState(state_);
    const SpriteFrame* activeFrame = activeClip.sampleAt(animTime_);

    // Speed afterimage ghosts
    for (const auto& g : ghosts_) {
        if (!g.valid) continue;
        float alpha = 0.28f * (1.0f - g.age / 0.19f);
        if (alpha <= 0.02f) continue;
        Vec2 offsetDip = (g.worldPos - curPos) / dpiScale;
        Vec2 gPivot{pivot.x + offsetDip.x, pivot.y + offsetDip.y + g.hop};
        drawSpriteOrFallback(canvas, activeClip, g.frame ? g.frame : activeFrame,
            gPivot, g.scaleX * g.flipX, g.scaleY, g.tilt, alpha);
    }

    float sy = squashSpring_.value;
    float sx = (sy > 0.25f) ? (1.0f / std::sqrt(sy)) : 1.0f;
    Vec2 charPivot{pivot.x + shiverOffset_, pivot.y + hopOffset_ + breathOffset_ - wheelHop};

    drawSpriteOrFallback(canvas, activeClip, activeFrame,
        charPivot, sx * flipScaleX_, sy, tiltSpring_.value + wheelTilt, 1.0f, spinScaleX, spinScaleY);

    if (state_ == ExprState::Shock && lastTime_ < dizzyUntil_) {
        for (int i = 0; i < 3; ++i) {
            float ang = animTime_ * 6.5f + i * (kTau / 3.0f);
            float sx2 = charPivot.x + std::cos(ang) * 26.0f * scale_;
            float sy2 = charPivot.y - 84.0f * scale_ + std::sin(ang) * 7.5f * scale_;
            canvas.fillCircle({sx2, sy2}, 4.2f * scale_, ColorF{1.0f, 0.86f, 0.32f, 0.95f});
        }
    }

    canvas.pushTransform();
    canvas.concatTransform(Mat2D::translate(pivot.x, pivot.y));
    particles_.render(canvas);
    canvas.popTransform();
}

void AniAnimeTheme::drawPeanutProp(Canvas2D& canvas, Vec2 center, float radius, float rotation, float alpha) const {
    canvas.pushTransform();
    canvas.concatTransform(Mat2D::translate(center.x, center.y));
    canvas.concatTransform(Mat2D::rotate(rotation));

    // Warm golden aura
    canvas.fillEllipse({0, 0}, radius * 1.45f, radius * 1.1f, ColorF{1.0f, 0.86f, 0.45f, alpha * 0.30f});
    // Dark outline
    ColorF outline{0.28f, 0.16f, 0.08f, alpha};
    canvas.fillEllipse({-radius * 0.45f, 0}, radius * 0.68f, radius * 0.56f, outline);
    canvas.fillEllipse({radius * 0.45f, 0}, radius * 0.64f, radius * 0.54f, outline);
    // Golden shell
    ColorF shell{0.92f, 0.72f, 0.42f, alpha};
    canvas.fillEllipse({-radius * 0.45f, 0}, radius * 0.52f, radius * 0.42f, shell);
    canvas.fillEllipse({radius * 0.45f, 0}, radius * 0.48f, radius * 0.40f, shell);
    // Specular highlight & shell line
    canvas.fillEllipse({-radius * 0.52f, -radius * 0.16f}, radius * 0.24f, radius * 0.12f, ColorF{1.0f, 0.92f, 0.70f, alpha * 0.85f});
    canvas.drawLine({-radius * 0.75f, radius * 0.05f}, {radius * 0.7f, radius * 0.05f}, 1.4f, ColorF{0.66f, 0.44f, 0.20f, alpha * 0.65f});

    canvas.popTransform();
}

LayerRequest AniAnimeTheme::propLayerRequest() const {
    LayerRequest req{};
    if (!propActive_ || propAlpha_ <= 0.02f) return req;
    int side = std::max(64, static_cast<int>(std::ceil(76.0f * scale_)));
    req.visible = true;
    req.width = side;
    req.height = side;
    req.screenX = static_cast<int>(std::round(propPos_.x - (side * 0.5f) * dpiScale_));
    req.screenY = static_cast<int>(std::round(propPos_.y - (side * 0.5f) * dpiScale_));
    req.alpha = static_cast<uint8_t>(clampf(propAlpha_, 0.0f, 1.0f) * 255.0f);
    return req;
}

void AniAnimeTheme::renderProp(Canvas2D& canvas, float dpiScale) {
    int side = std::max(64, static_cast<int>(std::ceil(76.0f * scale_)));
    canvas.setTransform(Mat2D::scale(dpiScale, dpiScale));
    drawPeanutProp(canvas, {side * 0.5f, side * 0.5f}, 16.0f * scale_, propRot_, 1.0f);
}

} // namespace ac
