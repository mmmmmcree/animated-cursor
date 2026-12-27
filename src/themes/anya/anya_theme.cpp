#include "anya_theme.h"

#include "platform/platform.h"
#include <algorithm>
#include <cmath>

namespace ac {

ThemeMetadata AnyaTheme::metadata() const {
    ThemeMetadata m;
    m.id = "anya";
    m.displayName = "阿尼亚 · 灵动动漫";
    m.description = "Live2D 级多弹簧丝滑阿尼亚：哇库哇库星眼、「呵」得意笑、吃花生掉渣、震惊黑线、睡觉泡泡，并保留本地 .ani 像素换装";
    m.variants = {
        ThemeVariantInfo{"灵动伊甸校服 (丝滑版)"},
        ThemeVariantInfo{"灵动居家便服 (丝滑版)"},
        ThemeVariantInfo{"像素经典 (.ani 素材)"},
        ThemeVariantInfo{"像素兽耳 (.ani 素材)"},
        ThemeVariantInfo{"像素校服 (.ani 素材)"}
    };
    m.accentColor = ColorF::fromHex(0xFF8FAB);
    m.supportsCornerStripToggle = true;
    return m;
}

void AnyaTheme::loadPixelClips() {
    pixelIdleClips_.clear();
    if (!hasPixelSpec_) return;

    auto resolve = [&](const std::string& rel) -> std::filesystem::path {
        if (rel.empty()) return {};
        std::filesystem::path p = pathFromUtf8(rel);
        return p.is_absolute() ? p : (pixelSpec_.assetRoot / p);
    };

    auto loadOne = [&](const std::string& rel, const std::string& stripSpec, SpriteClip& dst) {
        dst = {};
        if (rel.empty()) return;
        std::filesystem::path full = resolve(rel);
        StripOptions opts = stripCornerBadge_ ? parseStripSpec(stripSpec) : StripOptions{};
        AniLoader::loadAni(full, opts, dst, pngDecoder_);
    };

    for (const auto& v : pixelSpec_.variants) {
        SpriteClip c;
        loadOne(v.idlePath, stripCornerBadge_ ? pixelSpec_.idleStripSpec : "none", c);
        pixelIdleClips_.push_back(std::move(c));
    }
    loadOne(pixelSpec_.happy.relPath, pixelSpec_.happy.stripSpec, pxHappy_);
    loadOne(pixelSpec_.smug.relPath, pixelSpec_.smug.stripSpec, pxSmug_);
    loadOne(pixelSpec_.help.relPath, pixelSpec_.help.stripSpec, pxHelp_);
    loadOne(pixelSpec_.peanut.relPath, pixelSpec_.peanut.stripSpec, pxPeanut_);
    loadOne(pixelSpec_.shock.relPath, pixelSpec_.shock.stripSpec, pxShock_);
    loadOne(pixelSpec_.petrified.relPath, pixelSpec_.petrified.stripSpec, pxPetrified_);
    loadOne(pixelSpec_.peek.relPath, pixelSpec_.peek.stripSpec, pxPeek_);
}

bool AnyaTheme::initialize(const ThemeRuntimeOptions& opts) {
    pngDecoder_ = opts.pngDecoder;
    variantIndex_ = std::clamp(opts.variantIndex, 0, 4);
    scale_ = clampf(opts.scale, 0.4f, 2.5f);
    offset_ = opts.offset;
    stripCornerBadge_ = opts.stripCornerBadge;

    hasPixelSpec_ = false;
    for (const auto& dir : platform::themeSearchDirs()) {
        std::filesystem::path ini = dir / "anya" / "theme.ini";
        std::error_code ec;
        if (std::filesystem::exists(ini, ec) && std::filesystem::is_regular_file(ini, ec)) {
            if (AniAnimeTheme::parsePackIni(ini, pixelSpec_)) {
                hasPixelSpec_ = true;
                break;
            }
        }
    }
    if (hasPixelSpec_) loadPixelClips();
    return true;
}

void AnyaTheme::setVariant(int index) {
    variantIndex_ = std::clamp(index, 0, 4);
    squashSpring_.impulse(-4.0f);
    ahogeSpring_.impulse(8.5f);
}

void AnyaTheme::setScale(float scale) {
    scale_ = clampf(scale, 0.4f, 2.5f);
    squashSpring_.impulse(2.5f);
}

void AnyaTheme::setStripCornerBadge(bool enabled) {
    if (stripCornerBadge_ == enabled) return;
    stripCornerBadge_ = enabled;
    if (hasPixelSpec_) loadPixelClips();
}

void AnyaTheme::onMonitorChanged(const RectI& area, float dpiScale, Vec2 cursorPos) {
    monitorRect_ = area;
    dpiScale_ = std::max(0.5f, dpiScale);
    cursorPos_ = cursorPos;
    posSpring_.reset(cursorPos + offset_ * (scale_ * dpiScale_));
    initializedPos_ = true;
}

const SpriteClip& AnyaTheme::pixelClipForState(ExprState state) const {
    auto fallback = [&]() -> const SpriteClip& {
        if (!pixelIdleClips_.empty()) {
            int pIdx = std::clamp(variantIndex_ - 2, 0, static_cast<int>(pixelIdleClips_.size()) - 1);
            return pixelIdleClips_[pIdx];
        }
        return pxHappy_;
    };
    switch (state) {
    case ExprState::WakuWaku: return !pxHappy_.empty() ? pxHappy_ : fallback();
    case ExprState::SmugHeh: return !pxSmug_.empty() ? pxSmug_ : fallback();
    case ExprState::Peanut: return !pxPeanut_.empty() ? pxPeanut_ : fallback();
    case ExprState::Shock: return !pxShock_.empty() ? pxShock_ : fallback();
    case ExprState::Petrified: return !pxPetrified_.empty() ? pxPetrified_ : fallback();
    case ExprState::Peek: return !pxPeek_.empty() ? pxPeek_ : fallback();
    default: return fallback();
    }
}

void AnyaTheme::update(const InputSnapshot& input, double dt) {
    animTime_ += static_cast<float>(dt);
    lastTime_ = input.time;
    dpiScale_ = std::max(0.5f, input.dpiScale);
    monitorRect_ = input.monitorRect;
    cursorPos_ = input.cursorPos;

    const float s = scale_ * dpiScale_;
    if (!initializedPos_) {
        posSpring_.reset(input.cursorPos + offset_ * s);
        initializedPos_ = true;
    }

    // Smart unobtrusive lower-right offset with screen-edge avoidance.
    Vec2 effOff = offset_ * s;
    if (input.cursorPos.x + effOff.x > monitorRect_.right - 72.0f * s) {
        effOff.x = -std::abs(effOff.x);
    }
    if (input.cursorPos.y + effOff.y > monitorRect_.bottom - 26.0f * s) {
        effOff.y = -std::abs(effOff.y) * 0.65f;
    }
    Vec2 target = input.cursorPos + (input.dragging ? effOff * 0.72f : effOff);
    target.x = clampf(target.x, monitorRect_.left + 58.0f * s, monitorRect_.right - 58.0f * s);
    target.y = clampf(target.y, monitorRect_.top + 108.0f * s, monitorRect_.bottom - 22.0f * s);

    if (input.dragging) posSpring_.setParams(400.0f, 28.0f);
    else if (input.speed > 750.0f) posSpring_.setParams(300.0f, 23.0f);
    else posSpring_.setParams(225.0f, 20.0f);

    Vec2 pos = posSpring_.step(target, dt);
    Vec2 vel = posSpring_.velocity();
    currentSpeed_ = length2(vel);

    // Direction toward cursor for soulful eye tracking.
    Vec2 toCursor = input.cursorPos - (pos + Vec2{0, -48.0f * s});
    float tcLen = length2(toCursor);
    Vec2 desiredLook = (tcLen > 4.0f) ? (toCursor / tcLen) : Vec2{0, 0};
    lookTarget_ = lerp2(lookTarget_, desiredLook, expSmoothing(14.0f, dt));

    // Smooth paper-flip facing toward motion or cursor.
    if (vel.x > 160.0f * dpiScale_) facing_ = 1.0f;
    else if (vel.x < -160.0f * dpiScale_) facing_ = -1.0f;
    else if (std::abs(toCursor.x) > 40.0f * s) facing_ = (toCursor.x >= 0.0f) ? 1.0f : -1.0f;
    flipScaleX_ = lerpf(flipScaleX_, facing_, expSmoothing(16.0f, dt));

    // Multi-spring Live2D secondary motion!
    float tiltTarget = clampf(vel.x * 0.00028f, -0.24f, 0.24f);
    if (state_ == ExprState::SmugHeh) tiltTarget += 0.08f * facing_;
    if (state_ == ExprState::Drowsy) tiltTarget += std::sin(animTime_ * 1.4f) * 0.14f;
    headTiltSpring_.step(tiltTarget, dt);

    float ahogeTarget = clampf(-vel.x * 0.00085f, -0.55f, 0.55f) + std::sin(animTime_ * 4.2f) * 0.07f;
    if (state_ == ExprState::WakuWaku) ahogeTarget += std::sin(animTime_ * 18.0f) * 0.28f;
    else if (state_ == ExprState::Sleep) ahogeTarget = 0.55f;
    ahogeSpring_.step(ahogeTarget, dt);

    float swayTarget = clampf(-vel.x * 0.009f, -9.0f, 9.0f) + std::sin(animTime_ * 2.4f) * 0.9f;
    hairSwaySpring_.step(swayTarget, dt);

    if (currentSpeed_ > 105.0f * dpiScale_) {
        float freq = clampf(currentSpeed_ / (165.0f * dpiScale_), 4.2f, 10.0f);
        hopPhase_ = std::fmod(hopPhase_ + static_cast<float>(dt) * freq * kPi, kTau * 100.0f);
        float amp = clampf((currentSpeed_ - 105.0f * dpiScale_) / (520.0f * dpiScale_), 0.22f, 1.0f) * 10.0f * scale_;
        hopOffset_ = -std::abs(std::sin(hopPhase_)) * amp;
    } else if (state_ == ExprState::WakuWaku) {
        hopOffset_ = -std::abs(std::sin(animTime_ * 11.5f)) * 7.5f * scale_;
    } else {
        hopOffset_ = lerpf(hopOffset_, 0.0f, expSmoothing(14.0f, dt));
    }

    float breathRate = (input.quietSeconds >= 6.0) ? 1.5f : 2.8f;
    float breathAmp = (input.quietSeconds >= 6.0) ? 2.8f : 1.8f;
    breathOffset_ = std::sin(animTime_ * breathRate) * breathAmp * scale_;

    blinkTimer_ -= static_cast<float>(dt);
    if (blinkTimer_ < -0.13f) blinkTimer_ = 2.4f + std::fmod(animTime_ * 1.9f, 2.3f);

    // Discrete anime acting triggers!
    if (input.shakeTriggered) {
        shockUntil_ = input.time + 1.65;
        squashSpring_.impulse(-5.0f);
        ahogeSpring_.impulse(14.0f);
        particles_.spawnSweat({28.0f * scale_, -76.0f * scale_}, {40.0f * scale_, -22.0f * scale_}, 8.5f * scale_);
        particles_.spawnShockLines({0.0f, -60.0f * scale_}, 40.0f * scale_, 5, ColorF::fromHex(0x8D7BFF));
    }
    if (input.wheelDelta != 0) {
        scrollSpinStart_ = input.time;
        wakuUntil_ = std::max(wakuUntil_, input.time + 0.72);
        squashSpring_.impulse(5.2f);
        ahogeSpring_.impulse(-10.0f);
        particles_.spawnMiniPeanut({-12.0f * scale_, -58.0f * scale_}, {-55.0f * scale_, -120.0f * scale_}, 8.5f * scale_);
        particles_.spawnMiniPeanut({14.0f * scale_, -58.0f * scale_}, {62.0f * scale_, -105.0f * scale_}, 7.5f * scale_);
        particles_.spawnMusicNote({24.0f * scale_, -78.0f * scale_}, {22.0f * scale_, -45.0f * scale_}, 10.5f * scale_, ColorF::fromHex(0xFF7FA8));
    }
    if (input.leftClicked) {
        wakuUntil_ = input.time + 0.95;
        squashSpring_.impulse(-4.8f);
        ahogeSpring_.impulse(11.0f);
        int burst = std::min(12, 6 + input.clickCombo * 2);
        particles_.burstSparkles({0.0f, -56.0f * scale_}, burst, 102.0f * scale_, 8.5f * scale_, ColorF::fromHex(0xFFD166));
        particles_.spawnTelepathyWave({-20.0f * scale_, -78.0f * scale_}, 6.0f * scale_, 32.0f * scale_, ColorF::fromHex(0xFF8FAB, 0.85f));
        particles_.spawnTelepathyWave({20.0f * scale_, -78.0f * scale_}, 6.0f * scale_, 32.0f * scale_, ColorF::fromHex(0xFF8FAB, 0.85f));
        if (input.clickCombo >= 2) {
            particles_.spawnHeart({20.0f * scale_, -82.0f * scale_}, {14.0f * scale_, -52.0f * scale_}, 9.5f * scale_, ColorF::fromHex(0xFF7FA8));
        }
    }
    if (input.rightClicked || input.middleClicked) {
        smugUntil_ = input.time + 1.25;
        squashSpring_.impulse(3.2f);
        ahogeSpring_.impulse(-6.5f);
        particles_.burstSparkles({24.0f * scale_, -66.0f * scale_}, 3, 62.0f * scale_, 7.5f * scale_, ColorF::fromHex(0xFFE082));
    }

    // Autonomous cheeky "Heh" micro-act during quiet idle!
    if (input.quietSeconds >= 2.2 && input.quietSeconds < 4.5 && input.time >= nextIdleMicroAct_ &&
        input.time >= wakuUntil_ && input.time >= smugUntil_ && input.time >= shockUntil_ && !input.dragging) {
        smugUntil_ = input.time + 1.1;
        nextIdleMicroAct_ = input.time + 6.5;
    }

    // Scroll spin rotation
    if (input.time - scrollSpinStart_ < 0.56) {
        float u = static_cast<float>((input.time - scrollSpinStart_) / 0.56);
        spinAngle_ = smoothstep(0.0f, 1.0f, u) * kTau * facing_;
    } else {
        spinAngle_ = 0.0f;
    }

    ExprState prevState = state_;
    if (input.dragging) state_ = ExprState::Peanut;
    else if (input.time < shockUntil_) state_ = ExprState::Shock;
    else if (input.time < wakuUntil_) state_ = ExprState::WakuWaku;
    else if (input.time < smugUntil_) state_ = ExprState::SmugHeh;
    else if (input.semanticCursor == CursorSemantic::Wait) state_ = ExprState::Petrified;
    else if (input.semanticCursor == CursorSemantic::No) state_ = ExprState::Shock;
    else if (input.semanticCursor == CursorSemantic::Hand) state_ = ExprState::WakuWaku;
    else if (input.semanticCursor == CursorSemantic::IBeam) state_ = ExprState::Peek;
    else if (input.semanticCursor == CursorSemantic::AppStarting) state_ = ExprState::SmugHeh;
    else if (input.semanticCursor == CursorSemantic::Cross) state_ = ExprState::Peanut;
    else if (input.quietSeconds >= 6.2) state_ = ExprState::Sleep;
    else if (input.quietSeconds >= 4.4) state_ = ExprState::Drowsy;
    else state_ = ExprState::Normal;

    if (state_ != prevState) squashSpring_.impulse(-2.6f);

    float targetArm = 0.0f;
    if (state_ == ExprState::WakuWaku) targetArm = 1.0f;
    else if (state_ == ExprState::Peanut) targetArm = 0.55f;
    else if (state_ == ExprState::Shock) targetArm = 0.85f;
    armRaiseSpring_.step(targetArm, dt);

    if (state_ == ExprState::Shock || state_ == ExprState::Petrified) {
        shiverOffset_ = std::sin(animTime_ * 56.0f) * 2.4f * scale_;
        if (input.time >= nextShockLineTime_) {
            particles_.spawnShockLines({0.0f, -64.0f * scale_}, 38.0f * scale_, 3, ColorF::fromHex(0x8E85FF, 0.85f));
            nextShockLineTime_ = input.time + 0.5;
        }
    } else {
        shiverOffset_ = 0.0f;
    }

    if (state_ == ExprState::Peanut && input.time >= nextCrumbTime_) {
        particles_.spawnPeanutCrumbs({0.0f, -34.0f * scale_}, 3, 72.0f * scale_, 3.2f * scale_);
        nextCrumbTime_ = input.time + 0.34;
    }

    if (input.semanticCursor == CursorSemantic::Hand && input.time >= nextHandSparkleTime_) {
        particles_.burstSparkles({0.0f, -66.0f * scale_}, 2, 48.0f * scale_, 6.0f * scale_, ColorF::fromHex(0xFFE082, 0.9f));
        nextHandSparkleTime_ = input.time + 0.55;
    }

    if (state_ == ExprState::Sleep) {
        sleepBubbleSize_ = (5.0f + 5.5f * (0.5f + 0.5f * std::sin(animTime_ * 2.2f))) * scale_;
        if (input.time >= nextSleepZTime_) {
            particles_.spawnSleepZ({24.0f * scale_, -74.0f * scale_}, 12.0f * scale_, ColorF::fromHex(0xFFB3C6, 0.95f));
            nextSleepZTime_ = input.time + 0.95;
        }
    } else {
        sleepBubbleSize_ = lerpf(sleepBubbleSize_, 0.0f, expSmoothing(14.0f, dt));
    }

    squashSpring_.step(1.0f, dt);

    // Ghost trail for pixel variants & fast sprints
    for (auto& g : ghosts_) {
        if (g.valid) {
            g.age += static_cast<float>(dt);
            if (g.age > 0.19f) g.valid = false;
        }
    }
    if (variantIndex_ >= 2 && currentSpeed_ > 620.0f * dpiScale_ && input.time >= nextGhostSampleTime_) {
        const SpriteClip& c = pixelClipForState(state_);
        const SpriteFrame* f = c.sampleAt(animTime_);
        float sy = squashSpring_.value;
        float sx = (sy > 0.25f) ? (1.0f / std::sqrt(sy)) : 1.0f;
        ghosts_[ghostCursor_ % ghosts_.size()] = GhostSample{
            true, pos, headTiltSpring_.value, flipScaleX_, sx, sy, hopOffset_, 0.0f, f
        };
        ++ghostCursor_;
        nextGhostSampleTime_ = input.time + 0.032;
    }

    // Golden Peanut Prop
    if (input.dragging) {
        propActive_ = true;
        propDragging_ = true;
        Vec2 prev = propPos_;
        propPos_ = input.cursorPos;
        if (length2(prev) > 0.0f) {
            Vec2 iv = (propPos_ - prev) / std::max(0.004f, static_cast<float>(dt));
            propVel_ = lerp2(propVel_, iv, 0.4f);
            propVel_.x = clampf(propVel_.x, -1200.0f * dpiScale_, 1200.0f * dpiScale_);
            propVel_.y = clampf(propVel_.y, -1200.0f * dpiScale_, 1200.0f * dpiScale_);
        }
        propRot_ = std::fmod(propRot_ + static_cast<float>(dt) * 4.2f + input.delta.x * 0.025f, kTau);
        propAlpha_ = 1.0f;
    } else if (propDragging_) {
        propDragging_ = false;
        propReleaseTime_ = input.time;
        propRotVel_ = (propVel_.x >= 0.0f ? 1.0f : -1.0f) * clampf(std::abs(propVel_.x) * 0.015f, 3.0f, 14.0f);
        if (std::abs(propVel_.y) < 120.0f) propVel_.y = -240.0f * dpiScale_;
    } else if (propActive_) {
        double elapsed = input.time - propReleaseTime_;
        if (elapsed > 0.95) propActive_ = false;
        else {
            float fdt = clampf(static_cast<float>(dt), 0.0f, 0.1f);
            propVel_.y += 680.0f * dpiScale_ * fdt;
            propVel_ *= std::exp(-2.2f * fdt);
            propPos_ += propVel_ * fdt;
            propRot_ += propRotVel_ * fdt;
            propAlpha_ = 1.0f - smoothstep(0.45f, 0.95f, static_cast<float>(elapsed));
        }
    }

    particles_.update(dt);
}

double AnyaTheme::recommendedHz(int maxFps) const {
    if (propActive_ || particles_.hasAlive() || currentSpeed_ > 35.0f * dpiScale_ ||
        state_ == ExprState::WakuWaku || state_ == ExprState::SmugHeh ||
        state_ == ExprState::Peanut || state_ == ExprState::Shock) {
        return static_cast<double>(maxFps);
    }
    if (state_ == ExprState::Sleep) return 18.0;
    return std::min(maxFps, 45);
}

LayerRequest AnyaTheme::characterLayerRequest() const {
    LayerRequest req{};
    req.visible = initializedPos_;
    int side = std::max(168, static_cast<int>(std::ceil(240.0f * scale_)));
    req.width = side;
    req.height = side;
    Vec2 pos = posSpring_.position();
    req.screenX = static_cast<int>(std::round(pos.x - (side * 0.5f) * dpiScale_));
    req.screenY = static_cast<int>(std::round(pos.y - (side * 0.80f) * dpiScale_));
    req.alpha = 255;
    return req;
}

void AnyaTheme::renderLive2DAnya(Canvas2D& canvas, Vec2 pivot, float scaleX, float scaleY, float tiltRad, float dpiScale) {
    const float s = scale_;
    const bool homeDress = (variantIndex_ == 1);

    const ColorF outline{0.20f, 0.11f, 0.16f, 1.0f};
    const ColorF hairPink{0.97f, 0.63f, 0.72f, 1.0f};
    const ColorF hairShadow{0.89f, 0.48f, 0.60f, 1.0f};
    const ColorF hairHi{1.0f, 0.84f, 0.89f, 0.78f};
    const ColorF skin{1.0f, 0.91f, 0.86f, 1.0f};
    const ColorF emeraldDark{0.11f, 0.34f, 0.25f, 1.0f};
    const ColorF emeraldMid{0.22f, 0.68f, 0.47f, 1.0f};
    const ColorF emeraldLight{0.56f, 0.92f, 0.72f, 1.0f};
    const ColorF gold{0.96f, 0.78f, 0.28f, 1.0f};
    const ColorF dressMain = homeDress ? ColorF{0.98f, 0.72f, 0.80f, 1.0f} : ColorF{0.17f, 0.17f, 0.23f, 1.0f};
    const ColorF dressTrim = homeDress ? ColorF{1.0f, 0.96f, 0.98f, 1.0f} : gold;
    const ColorF bowRed = homeDress ? ColorF{0.92f, 0.36f, 0.56f, 1.0f} : ColorF{0.89f, 0.27f, 0.36f, 1.0f};

    canvas.setTransform(Mat2D::scale(dpiScale, dpiScale));

    // Soft anime ground shadow
    float lift = clampf(-hopOffset_ / (18.0f * s + 1.0f), 0.0f, 0.45f);
    canvas.fillEllipse(
        {pivot.x, pivot.y + 3.0f * s},
        30.0f * s * (1.0f - lift * 0.3f),
        7.5f * s * (1.0f - lift * 0.3f),
        ColorF{0.20f, 0.09f, 0.15f, 0.24f});

    float sway = hairSwaySpring_.value * s;
    float armLift = armRaiseSpring_.value;
    float wave = (state_ == ExprState::WakuWaku) ? std::sin(animTime_ * 16.0f) * 6.0f * s : 0.0f;

    canvas.pushTransform();
    canvas.concatTransform(Mat2D::translate(pivot.x + shiverOffset_, pivot.y + hopOffset_ + breathOffset_));
    canvas.concatTransform(Mat2D::translate(0.0f, -44.0f * s));
    canvas.concatTransform(Mat2D::rotate(tiltRad + spinAngle_));
    canvas.concatTransform(Mat2D::translate(0.0f, 44.0f * s));
    canvas.concatTransform(Mat2D::scale(scaleX, scaleY));

    // 1. Back fluffy hair (sways smoothly with horizontal velocity!)
    canvas.fillEllipse({sway * 0.55f, -47.0f * s}, 34.5f * s, 29.0f * s, outline);
    canvas.fillEllipse({sway * 0.55f, -47.0f * s}, 31.8f * s, 26.4f * s, hairShadow);
    canvas.fillEllipse({sway * 0.35f, -50.0f * s}, 30.2f * s, 24.8f * s, hairPink);

    // Side flared bob locks
    for (float sign : {-1.0f, 1.0f}) {
        const Vec2 lock[4] = {
            {sign * 19.0f * s + sway * 0.3f, -52.0f * s},
            {sign * 34.0f * s + sway * 0.7f, -24.0f * s},
            {sign * 21.0f * s + sway * 0.85f, -21.0f * s},
            {sign * 13.0f * s + sway * 0.2f, -46.0f * s}
        };
        canvas.fillPolygon(lock, 4, hairPink);
        canvas.strokePolygon(lock, 4, 2.2f * s, outline, true);
    }

    // 2. Cute Chibi Body & Eden Uniform / Home Dress
    const Vec2 skirtOut[4] = {
        {-16.0f * s, -22.0f * s}, {16.0f * s, -22.0f * s},
        {22.0f * s, -1.0f * s}, {-22.0f * s, -1.0f * s}
    };
    canvas.fillPolygon(skirtOut, 4, outline);
    const Vec2 skirtIn[4] = {
        {-13.6f * s, -20.0f * s}, {13.6f * s, -20.0f * s},
        {19.4f * s, -3.5f * s}, {-19.4f * s, -3.5f * s}
    };
    canvas.fillPolygon(skirtIn, 4, dressMain);
    // Gold uniform trim / collar hem
    canvas.drawLine({-18.0f * s, -6.5f * s}, {18.0f * s, -6.5f * s}, 2.4f * s, dressTrim);
    // White collar & cute crimson ribbon
    const Vec2 collar[3] = {{-11.0f * s, -21.0f * s}, {11.0f * s, -21.0f * s}, {0.0f, -12.0f * s}};
    canvas.fillPolygon(collar, 3, ColorF{1.0f, 0.98f, 0.98f, 1.0f});
    canvas.fillEllipse({-4.2f * s, -16.5f * s}, 4.8f * s, 3.0f * s, bowRed);
    canvas.fillEllipse({4.2f * s, -16.5f * s}, 4.8f * s, 3.0f * s, bowRed);
    canvas.fillCircle({0.0f, -16.5f * s}, 2.4f * s, bowRed);

    // Articulated chibi arms (cheering in WakuWaku, holding peanut in Peanut state!)
    for (float sign : {-1.0f, 1.0f}) {
        Vec2 shoulder{sign * 15.0f * s, -18.0f * s};
        Vec2 hand{
            sign * (23.0f - armLift * (state_ == ExprState::Peanut ? 14.0f : 0.0f)) * s,
            (-10.0f - armLift * (state_ == ExprState::WakuWaku ? 26.0f : 14.0f)) * s + (sign > 0 ? wave : -wave) * 0.5f
        };
        canvas.drawLine(shoulder, hand, 8.6f * s, outline);
        canvas.drawLine(shoulder, hand, 5.8f * s, dressMain);
        canvas.fillCircle(hand, 4.2f * s, outline);
        canvas.fillCircle(hand, 3.1f * s, skin);
    }

    // 3. Head & Face
    const Vec2 faceC{0.0f, -45.0f * s};
    canvas.fillEllipse(faceC, 25.5f * s, 21.5f * s, outline);
    canvas.fillEllipse(faceC, 23.0f * s, 19.2f * s, skin);

    // Cheeks puff when eating peanut or rosy blush normally
    float cheekAlpha = (state_ == ExprState::WakuWaku || state_ == ExprState::Peanut) ? 0.65f : 0.36f;
    float cheekRx = (state_ == ExprState::Peanut) ? 6.8f * s : 5.4f * s;
    for (float sign : {-1.0f, 1.0f}) {
        canvas.fillEllipse({sign * 13.8f * s, -39.0f * s}, cheekRx, 3.2f * s, ColorF{1.0f, 0.48f, 0.62f, cheekAlpha});
    }

    // 4. Expressive Anime Eyes!
    const bool blinking = (blinkTimer_ < 0.0f) && (state_ == ExprState::Normal || state_ == ExprState::Peek);
    Vec2 look = lookTarget_ * (2.6f * s);
    float eyeY = -44.5f * s;

    for (float sign : {-1.0f, 1.0f}) {
        float ex = sign * 9.5f * s;
        if (state_ == ExprState::WakuWaku) {
            // Radiant starry Waku-Waku eyes!
            canvas.fillEllipse({ex, eyeY}, 6.6f * s, 7.6f * s, outline);
            canvas.fillEllipse({ex, eyeY}, 5.5f * s, 6.4f * s, ColorF{0.18f, 0.14f, 0.26f, 1.0f});
            canvas.pushTransform();
            canvas.concatTransform(Mat2D::translate(ex, eyeY));
            canvas.concatTransform(Mat2D::rotate(animTime_ * 2.2f * sign));
            float sr = 5.8f * s, ir = 2.0f * s;
            const Vec2 star[8] = {{0, -sr}, {ir, -ir}, {sr, 0}, {ir, ir}, {0, sr}, {-ir, ir}, {-sr, 0}, {-ir, -ir}};
            canvas.fillPolygon(star, 8, ColorF{1.0f, 0.88f, 0.26f, 1.0f});
            canvas.fillCircle({0, 0}, 2.1f * s, ColorF{1, 1, 1, 1});
            canvas.popTransform();
        } else if (state_ == ExprState::SmugHeh) {
            // Iconic Anya "Heh" 𓁹‿𓁹 half-lidded eyes!
            canvas.fillEllipse({ex, eyeY + 1.2f * s}, 5.8f * s, 3.0f * s, ColorF{1, 1, 1, 1});
            canvas.fillEllipse({ex + 1.2f * s, eyeY + 1.2f * s}, 2.5f * s, 2.2f * s, emeraldMid);
            canvas.fillCircle({ex + 1.4f * s, eyeY + 1.2f * s}, 1.2f * s, outline);
            canvas.drawLine({ex - 6.8f * s, eyeY - 1.2f * s}, {ex + 6.8f * s, eyeY - 1.2f * s}, 2.6f * s, outline);
            canvas.drawLine({ex - 5.2f * s, eyeY + 3.6f * s}, {ex + 5.2f * s, eyeY + 3.6f * s}, 1.5f * s, outline.withAlpha(0.7f));
            // Slanted smug eyebrow
            canvas.drawLine({ex - sign * 5.0f * s, eyeY - 7.5f * s},
                            {ex + sign * 5.0f * s, eyeY - 5.5f * s}, 1.9f * s, hairShadow);
        } else if (state_ == ExprState::Shock || state_ == ExprState::Petrified) {
            // Wide trembling shocked O-eyes with pinpoint pupils!
            canvas.fillCircle({ex, eyeY}, 6.2f * s, outline);
            canvas.fillCircle({ex, eyeY}, 5.0f * s, ColorF{1, 1, 1, 1});
            canvas.fillCircle({ex + std::sin(animTime_ * 45.0f) * 0.8f * s, eyeY}, 1.5f * s, outline);
        } else if (state_ == ExprState::Sleep || state_ == ExprState::Drowsy || blinking) {
            // Peaceful curved closed eyes
            canvas.drawCubicBezier(
                {ex - 5.5f * s, eyeY + 0.5f * s},
                {ex - 2.0f * s, eyeY + 4.2f * s},
                {ex + 2.0f * s, eyeY + 4.2f * s},
                {ex + 5.5f * s, eyeY + 0.5f * s},
                2.4f * s, outline, 8);
        } else if (state_ == ExprState::Peanut) {
            // Blissful > < peanut munching eyes!
            const Vec2 happy[3] = {
                {ex - sign * 4.5f * s, eyeY - 3.5f * s},
                {ex + sign * 3.5f * s, eyeY},
                {ex - sign * 4.5f * s, eyeY + 3.5f * s}
            };
            canvas.strokePolygon(happy, 3, 2.5f * s, outline, false);
        } else {
            // Cursor-tracking glossy emerald anime eyes!
            canvas.fillEllipse({ex, eyeY}, 6.0f * s, 6.8f * s, outline);
            canvas.fillEllipse({ex, eyeY + 0.4f * s}, 4.8f * s, 5.6f * s, ColorF{1, 1, 1, 1});
            canvas.fillEllipse({ex + look.x, eyeY + look.y * 0.6f}, 4.2f * s, 4.9f * s, emeraldDark);
            canvas.fillEllipse({ex + look.x, eyeY + look.y * 0.6f + 0.9f * s}, 3.4f * s, 3.8f * s, emeraldMid);
            canvas.fillEllipse({ex + look.x, eyeY + look.y * 0.6f + 2.3f * s}, 2.4f * s, 1.8f * s, emeraldLight);
            canvas.fillCircle({ex + look.x, eyeY + look.y * 0.6f}, 1.8f * s, outline);
            canvas.fillCircle({ex + look.x - 1.5f * s, eyeY + look.y * 0.6f - 2.0f * s}, 1.6f * s, ColorF{1, 1, 1, 0.98f});
            canvas.fillCircle({ex + look.x + 1.6f * s, eyeY + look.y * 0.6f + 1.5f * s}, 0.85f * s, ColorF{1, 1, 1, 0.9f});
            // Upper thick lash curve
            canvas.drawLine({ex - 5.6f * s, eyeY - 4.8f * s}, {ex + 5.6f * s, eyeY - 4.8f * s}, 2.2f * s, outline);
        }
    }

    // Held golden peanut drawn cleanly in front of chin & hands when munching!
    if (state_ == ExprState::Peanut) {
        float chew = std::sin(animTime_ * 22.0f) * 2.0f * s;
        drawPeanutProp(canvas, {0.0f, -27.0f * s + chew}, 10.5f * s, 0.22f * std::sin(animTime_ * 14.0f), 1.0f);
    }

    // 5. Mouth acting
    float mouthY = -34.5f * s;
    if (state_ == ExprState::WakuWaku) {
        canvas.fillEllipse({0.0f, mouthY}, 5.5f * s, 4.8f * s, ColorF{0.75f, 0.20f, 0.30f, 1.0f});
        canvas.fillEllipse({0.0f, mouthY + 2.0f * s}, 3.5f * s, 2.2f * s, ColorF{1.0f, 0.56f, 0.64f, 1.0f});
    } else if (state_ == ExprState::SmugHeh) {
        // Cheeky smirk!
        canvas.drawCubicBezier(
            {-5.5f * s, mouthY - 0.5f * s},
            {-1.0f * s, mouthY + 4.2f * s},
            {4.0f * s, mouthY + 3.2f * s},
            {6.5f * s, mouthY - 1.5f * s},
            2.1f * s, outline, 8);
    } else if (state_ == ExprState::Shock || state_ == ExprState::Petrified) {
        canvas.fillEllipse({0.0f, mouthY + 1.0f * s}, 4.0f * s, 5.4f * s, outline);
        canvas.fillEllipse({0.0f, mouthY + 1.0f * s}, 2.6f * s, 3.8f * s, ColorF{0.76f, 0.24f, 0.34f, 1.0f});
    } else if (state_ == ExprState::Sleep) {
        canvas.fillCircle({0.0f, mouthY}, 2.0f * s, ColorF{0.82f, 0.36f, 0.44f, 0.85f});
    } else {
        canvas.fillCircle({0.0f, mouthY}, 1.8f * s, ColorF{0.78f, 0.36f, 0.42f, 0.9f});
    }

    // Gaan! vertical anime gloom bars across forehead during shock/wait!
    if (state_ == ExprState::Shock || state_ == ExprState::Petrified) {
        for (int i = -3; i <= 3; ++i) {
            float gx = i * 5.2f * s;
            canvas.drawLine({gx, -63.0f * s}, {gx, -50.0f * s}, 2.1f * s, ColorF{0.34f, 0.28f, 0.62f, 0.55f});
        }
    }

    // 6. Front pink bangs + soft hair gloss arc
    const Vec2 bangs[9] = {
        {-26.0f * s, -48.0f * s},
        {-20.0f * s, -66.0f * s},
        {0.0f, -72.0f * s},
        {20.0f * s, -66.0f * s},
        {26.0f * s, -48.0f * s},
        {14.0f * s, -54.0f * s},
        {5.0f * s, -49.0f * s},
        {-5.0f * s, -54.0f * s},
        {-15.0f * s, -49.0f * s}
    };
    canvas.fillPolygon(bangs, 9, hairPink);
    canvas.strokePolygon(bangs, 9, 2.2f * s, outline, true);
    canvas.fillEllipse({-8.0f * s, -62.0f * s}, 7.0f * s, 2.6f * s, hairHi);
    canvas.fillEllipse({8.5f * s, -61.5f * s}, 5.5f * s, 2.2f * s, hairHi);

    // 7. Iconic Eden Academy Black-and-Gold Conical Horn Hairpins!
    for (float sign : {-1.0f, 1.0f}) {
        const Vec2 horn[3] = {
            {sign * 13.0f * s, -64.0f * s},
            {sign * 27.0f * s, -80.0f * s},
            {sign * 26.0f * s, -58.0f * s}
        };
        canvas.fillPolygon(horn, 3, ColorF{0.15f, 0.14f, 0.20f, 1.0f});
        canvas.strokePolygon(horn, 3, 2.0f * s, outline, true);
        canvas.drawLine({sign * 17.0f * s, -63.0f * s}, {sign * 25.0f * s, -66.0f * s}, 2.4f * s, gold);
    }

    // 8. Independent Spring Ahoge!
    canvas.pushTransform();
    canvas.concatTransform(Mat2D::translate(0.0f, -71.0f * s));
    canvas.concatTransform(Mat2D::rotate(ahogeSpring_.value));
    canvas.drawCubicBezier(
        {0.0f, 0.0f},
        {4.0f * s, -12.0f * s},
        {14.0f * s, -14.0f * s},
        {10.0f * s, -5.0f * s},
        6.2f * s, outline, 10);
    canvas.drawCubicBezier(
        {0.0f, 0.0f},
        {4.0f * s, -12.0f * s},
        {14.0f * s, -14.0f * s},
        {10.0f * s, -5.0f * s},
        3.6f * s, hairPink, 10);
    canvas.popTransform();

    // 9. Sleep bubble when snoozing!
    if (sleepBubbleSize_ > 1.0f) {
        canvas.fillCircle({6.0f * s, mouthY + 2.0f * s}, sleepBubbleSize_, ColorF{0.72f, 0.90f, 1.0f, 0.52f});
        canvas.strokeCircle({6.0f * s, mouthY + 2.0f * s}, sleepBubbleSize_, 1.5f * s, ColorF{0.92f, 0.98f, 1.0f, 0.85f});
        canvas.fillCircle({6.0f * s - sleepBubbleSize_ * 0.35f, mouthY + 2.0f * s - sleepBubbleSize_ * 0.35f},
                          sleepBubbleSize_ * 0.25f, ColorF{1, 1, 1, 0.85f});
    }

    // Orbiting dizzy stars when shaken
    if (state_ == ExprState::Shock && lastTime_ < shockUntil_) {
        for (int i = 0; i < 3; ++i) {
            float ang = animTime_ * 6.5f + i * (kTau / 3.0f);
            canvas.fillCircle({std::cos(ang) * 26.0f * s, -86.0f * s + std::sin(ang) * 6.5f * s},
                              4.0f * s, ColorF{1.0f, 0.86f, 0.28f, 0.95f});
        }
    }

    canvas.popTransform();

    // Particle VFX centered on pivot
    canvas.pushTransform();
    canvas.concatTransform(Mat2D::translate(pivot.x, pivot.y));
    particles_.render(canvas);
    canvas.popTransform();
}

void AnyaTheme::renderPixelAnya(Canvas2D& canvas, Vec2 pivot, float dpiScale) {
    const float s = scale_;
    const SpriteClip& activeClip = pixelClipForState(state_);
    const SpriteFrame* activeFrame = activeClip.sampleAt(animTime_);
    if (!activeFrame || activeClip.empty()) {
        float sy = squashSpring_.value;
        float sx = (sy > 0.25f) ? (1.0f / std::sqrt(sy)) : 1.0f;
        renderLive2DAnya(canvas, pivot, sx * flipScaleX_, sy, headTiltSpring_.value, dpiScale);
        return;
    }

    canvas.setTransform(Mat2D::scale(dpiScale, dpiScale));
    canvas.fillEllipse({pivot.x, pivot.y + 2.0f * s}, 28.0f * s, 7.5f * s, ColorF{0.18f, 0.09f, 0.14f, 0.24f});

    auto drawFrame = [&](const SpriteFrame* f, Vec2 pv, float sx, float sy, float tilt, float alpha) {
        if (!f || activeClip.contentHeight <= 1.0f) return;
        float targetH = 84.0f * s;
        float ds = targetH / activeClip.contentHeight;
        canvas.pushTransform();
        canvas.concatTransform(Mat2D::translate(pv.x, pv.y));
        canvas.concatTransform(Mat2D::translate(0, -targetH * 0.45f));
        canvas.concatTransform(Mat2D::rotate(tilt));
        canvas.concatTransform(Mat2D::translate(0, targetH * 0.45f));
        canvas.concatTransform(Mat2D::scale(sx, sy));
        canvas.drawSprite(*f, RectF{-activeClip.pivotX * ds, -activeClip.pivotY * ds,
                                    (f->width - activeClip.pivotX) * ds, (f->height - activeClip.pivotY) * ds},
                          alpha, false);
        canvas.popTransform();
    };

    Vec2 curPos = posSpring_.position();
    for (const auto& g : ghosts_) {
        if (!g.valid) continue;
        float alpha = 0.28f * (1.0f - g.age / 0.19f);
        Vec2 off = (g.worldPos - curPos) / dpiScale;
        drawFrame(g.frame ? g.frame : activeFrame, {pivot.x + off.x, pivot.y + off.y + g.hop},
                  g.scaleX * g.flipX, g.scaleY, g.tilt, alpha);
    }

    float sy = squashSpring_.value;
    float sx = (sy > 0.25f) ? (1.0f / std::sqrt(sy)) : 1.0f;
    drawFrame(activeFrame, {pivot.x + shiverOffset_, pivot.y + hopOffset_ + breathOffset_},
              sx * flipScaleX_, sy, headTiltSpring_.value + spinAngle_, 1.0f);

    canvas.pushTransform();
    canvas.concatTransform(Mat2D::translate(pivot.x, pivot.y));
    particles_.render(canvas);
    canvas.popTransform();
}

void AnyaTheme::renderCharacter(Canvas2D& canvas, float dpiScale) {
    int side = std::max(168, static_cast<int>(std::ceil(240.0f * scale_)));
    Vec2 pivot{side * 0.5f, side * 0.80f};
    if (variantIndex_ <= 1) {
        float sy = squashSpring_.value;
        float sx = (sy > 0.25f) ? (1.0f / std::sqrt(sy)) : 1.0f;
        renderLive2DAnya(canvas, pivot, sx * flipScaleX_, sy, headTiltSpring_.value, dpiScale);
    } else {
        renderPixelAnya(canvas, pivot, dpiScale);
    }
}

void AnyaTheme::drawPeanutProp(Canvas2D& canvas, Vec2 center, float radius, float rotation, float alpha) const {
    canvas.pushTransform();
    canvas.concatTransform(Mat2D::translate(center.x, center.y));
    canvas.concatTransform(Mat2D::rotate(rotation));
    canvas.fillEllipse({0, 0}, radius * 1.45f, radius * 1.1f, ColorF{1.0f, 0.86f, 0.45f, alpha * 0.30f});
    ColorF outline{0.28f, 0.16f, 0.08f, alpha};
    canvas.fillEllipse({-radius * 0.45f, 0}, radius * 0.68f, radius * 0.56f, outline);
    canvas.fillEllipse({radius * 0.45f, 0}, radius * 0.64f, radius * 0.54f, outline);
    ColorF shell{0.92f, 0.72f, 0.42f, alpha};
    canvas.fillEllipse({-radius * 0.45f, 0}, radius * 0.52f, radius * 0.42f, shell);
    canvas.fillEllipse({radius * 0.45f, 0}, radius * 0.48f, radius * 0.40f, shell);
    canvas.fillEllipse({-radius * 0.52f, -radius * 0.16f}, radius * 0.24f, radius * 0.12f, ColorF{1.0f, 0.92f, 0.70f, alpha * 0.85f});
    canvas.drawLine({-radius * 0.75f, radius * 0.05f}, {radius * 0.7f, radius * 0.05f}, 1.4f, ColorF{0.66f, 0.44f, 0.20f, alpha * 0.65f});
    canvas.popTransform();
}

LayerRequest AnyaTheme::propLayerRequest() const {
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

void AnyaTheme::renderProp(Canvas2D& canvas, float dpiScale) {
    int side = std::max(64, static_cast<int>(std::ceil(76.0f * scale_)));
    canvas.setTransform(Mat2D::scale(dpiScale, dpiScale));
    drawPeanutProp(canvas, {side * 0.5f, side * 0.5f}, 16.0f * scale_, propRot_, 1.0f);
}

} // namespace ac
