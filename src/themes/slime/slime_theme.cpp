#include "slime_theme.h"

#include <algorithm>
#include <cmath>

namespace ac {

ThemeMetadata SlimeTheme::metadata() const {
    ThemeMetadata m;
    m.id = "slime";
    m.displayName = "果冻史莱姆";
    m.description = "融合原神 / 利姆露 / 冒险岛透亮果冻审美的白边贴纸史莱姆：三段渐变、底部焦散光弧、浮游气泡、樱花/水滴/嫩芽顶饰与果冻球";
    m.variants = {
        ThemeVariantInfo{"樱花果冻"},
        ThemeVariantInfo{"利姆露水蓝"},
        ThemeVariantInfo{"抹茶嫩芽"}
    };
    m.accentColor = ColorF::fromHex(0x6CE5F5);
    m.supportsCornerStripToggle = false;
    return m;
}

SlimeTheme::Palette SlimeTheme::paletteFor(int variant) const {
    switch (variant) {
    case 1: // Rimuru / Genshin Hydro
        return {
            ColorF::fromHex(0x98F2FF, 0.90f),
            ColorF::fromHex(0x47C5F5, 0.92f),
            ColorF::fromHex(0x1E8ED4, 0.96f),
            ColorF::fromHex(0x145E99),
            ColorF::fromHex(0xC2FAFF, 0.72f),
            ColorF::fromHex(0x1E6CA8, 0.22f),
            ColorF::fromHex(0x6CE5F5)
        };
    case 2: // Matcha / Dendro Sprout
        return {
            ColorF::fromHex(0xC6F79E, 0.90f),
            ColorF::fromHex(0x7AD96E, 0.92f),
            ColorF::fromHex(0x45A84A, 0.96f),
            ColorF::fromHex(0x2D7333),
            ColorF::fromHex(0xE8FFD4, 0.72f),
            ColorF::fromHex(0x2E7A34, 0.22f),
            ColorF::fromHex(0x8BE07B)
        };
    default: // Sakura Jelly
        return {
            ColorF::fromHex(0xFFD1E1, 0.90f),
            ColorF::fromHex(0xFF91B7, 0.92f),
            ColorF::fromHex(0xE85A8B, 0.96f),
            ColorF::fromHex(0xA6325B),
            ColorF::fromHex(0xFFEAF2, 0.75f),
            ColorF::fromHex(0xA8325E, 0.22f),
            ColorF::fromHex(0xFF8FAB)
        };
    }
}

bool SlimeTheme::initialize(const ThemeRuntimeOptions& opts) {
    variantIndex_ = std::clamp(opts.variantIndex, 0, 2);
    scale_ = clampf(opts.scale, 0.25f, 4.5f);
    chaseSpeed_ = clampf(opts.chaseSpeed, 0.40f, 2.50f);
    followMode_ = opts.followMode;
    offset_ = opts.offset;
    return true;
}

void SlimeTheme::setVariant(int index) {
    variantIndex_ = std::clamp(index, 0, 2);
    squashSpring_.impulse(-5.2f);
    wobbleSpring_.impulse(4.0f);
}

void SlimeTheme::setScale(float scale) {
    scale_ = clampf(scale, 0.25f, 4.5f);
}

void SlimeTheme::onMonitorChanged(const RectI& area, float dpiScale, Vec2 cursorPos) {
    float newDpi = std::max(0.5f, dpiScale);
    bool isMonitorSwitch = initializedPos_ &&
        (area.left != monitorRect_.left || area.top != monitorRect_.top ||
         area.right != monitorRect_.right || area.bottom != monitorRect_.bottom ||
         std::abs(newDpi - dpiScale_) > 0.01f);
    monitorRect_ = area;
    dpiScale_ = newDpi;
    if (isMonitorSwitch) {
        chase_.onMonitorSwitched(area, dpiScale_);
        return;
    }
    chase_.reset(cursorPos, area, scale_, dpiScale_, offset_);
    chaseOut_ = chase_.lastOutput();
    initializedPos_ = true;
}

void SlimeTheme::update(const InputSnapshot& input, double dtRaw) {
    float dt = clampf(static_cast<float>(dtRaw), 0.001f, 0.05f);
    animTime_ += dt;
    dpiScale_ = std::max(0.5f, input.dpiScale);
    monitorRect_ = input.monitorRect;

    if (!initializedPos_) onMonitorChanged(monitorRect_, dpiScale_, input.cursorPos);

    bool moved = (length2(input.delta) > 3.0f * dpiScale_ || input.speed > 55.0f * dpiScale_);
    bool lockMove = (expr_ == SlimeExpr::SleepPuddle && input.quietSeconds >= 4.6 && !moved && !input.dragging);

    ChaseInput cin{};
    cin.cursorPos = input.cursorPos;
    cin.cursorDelta = input.delta;
    cin.cursorSpeed = input.speed;
    cin.quietSeconds = input.quietSeconds;
    cin.monitorRect = monitorRect_;
    cin.scale = scale_;
    cin.dpiScale = dpiScale_;
    cin.speedScale = chaseSpeed_;
    cin.userOffset = offset_;
    cin.movementLocked = lockMove;
    cin.dragging = input.dragging;
    cin.directFollow = (followMode_ == FollowMode::Direct);
    cin.allowPounce = (input.time >= dizzyUntil_);
    chaseOut_ = chase_.step(cin, dt);

    Vec2 pos = chaseOut_.position;
    Vec2 vel = chaseOut_.velocity;
    speed_ = chaseOut_.speed;

    Vec2 diff = input.cursorPos - pos;
    float dl = length2(diff);
    Vec2 desiredLook = (dl > 2.0f) ? (diff / dl) : Vec2{chaseOut_.facingX, -0.2f};
    if (speed_ > 85.0f * dpiScale_) {
        desiredLook = lerp2(desiredLook, {chaseOut_.facingX, -0.15f}, 0.55f);
    }
    lookDir_ = lerp2(lookDir_, desiredLook, expSmoothing(14.0f, dt));

    shearSpring_.step(clampf(chaseOut_.bodyLean * 0.9f, -0.34f, 0.34f), dt);
    wobbleSpring_.step(0.0f, dt);

    if (chaseOut_.state == ChaseState::Walk || chaseOut_.state == ChaseState::AccelerateRun) {
        hopPhase_ = chaseOut_.stridePhase * 0.5f;
        hopOffset_ = -std::abs(std::sin(hopPhase_)) * clampf(chaseOut_.speedNorm, 0.25f, 1.0f) * 11.0f * scale_;
    } else {
        hopOffset_ = lerpf(hopOffset_, 0.0f, expSmoothing(14.0f, dt));
    }

    double nowMs = input.time * 1000.0;
    if (gesture_.add(input.cursorPos, nowMs)) {
        auto gr = gesture_.read(nowMs);
        if (gr.kind == GestureKind::HardShake && input.time >= gestureCooldown_) {
            dizzyUntil_ = input.time + 1.9;
            gestureCooldown_ = input.time + 2.0;
            squashSpring_.impulse(-9.0f);
            wobbleSpring_.impulse(10.0f);
        } else if (gr.kind == GestureKind::SoftPet && input.time >= gestureCooldown_) {
            petUntil_ = input.time + 1.9;
            gestureCooldown_ = input.time + 2.0;
            wobbleSpring_.impulse(5.5f);
        }
    }

    Palette pal = paletteFor(variantIndex_);
    if (chaseOut_.justLanded) {
        squashSpring_.impulse(-7.5f);
        wobbleSpring_.impulse(8.5f);
        particles_.spawnDroplets({0, -14.0f * scale_}, 3, 78.0f * scale_, 3.8f * scale_, pal.mid);
    }
    if (input.leftClicked) {
        happyUntil_ = input.time + 0.65;
        squashSpring_.impulse(-7.0f);
        wobbleSpring_.impulse(6.0f);
        particles_.spawnDroplets({0, -40.0f * scale_}, 5, 110.0f * scale_, 5.0f * scale_, pal.mid);
    }
    if (input.rightClicked || input.middleClicked) {
        petUntil_ = input.time + 1.6;
        squashSpring_.impulse(-4.5f);
        wobbleSpring_.impulse(5.0f);
    }
    const int wy = input.effectiveWheelY();
    const int wx = input.effectiveWheelX();
    if (wy != 0) {
        flip_.trigger(wy, 0.54f);
        happyUntil_ = std::max(happyUntil_, input.time + 0.72);
        squashSpring_.impulse(6.5f);
        particles_.spawnDroplets({0, -42.0f * scale_}, 6, 130.0f * scale_, 5.5f * scale_, pal.top);
    }
    if (wx != 0) {
        twirl_.trigger(wx, 0.50f);
        happyUntil_ = std::max(happyUntil_, input.time + 0.68);
        wobbleSpring_.impulse(7.5f);
        particles_.spawnDroplets({0, -34.0f * scale_}, 5, 115.0f * scale_, 4.8f * scale_, pal.caustic);
    }
    if (input.shakeTriggered) {
        dizzyUntil_ = input.time + 1.9;
        squashSpring_.impulse(-9.0f);
        wobbleSpring_.impulse(10.0f);
    }

    if (flip_.step(dt)) {
        squashSpring_.impulse(-6.5f);
        wobbleSpring_.impulse(5.5f);
        particles_.spawnDroplets({0, -14.0f * scale_}, 4, 82.0f * scale_, 4.0f * scale_, pal.mid);
    }
    twirl_.step(dt);

    if (input.time < dizzyUntil_) expr_ = SlimeExpr::DizzyShake;
    else if (input.time < petUntil_) expr_ = SlimeExpr::LovePet;
    else if (input.time < happyUntil_ || input.dragging) expr_ = SlimeExpr::HappyPop;
    else if (chaseOut_.atHome && input.quietSeconds >= 4.6) expr_ = SlimeExpr::SleepPuddle;
    else expr_ = SlimeExpr::Normal;

    float restSq = (expr_ == SlimeExpr::SleepPuddle) ? 0.58f
                 : (expr_ == SlimeExpr::DizzyShake) ? 0.74f
                 : (chaseOut_.state == ChaseState::PouncePrep) ? 0.62f
                 : (chaseOut_.state == ChaseState::PounceAir) ? 1.30f
                 : (chaseOut_.state == ChaseState::PounceLand) ? chaseOut_.squashY
                 : (1.0f + std::sin(animTime_ * 3.4f) * 0.055f);
    squashSpring_.step(restSq, dt);
    (void)vel;

    sleepBubble_ = (expr_ == SlimeExpr::SleepPuddle)
        ? (4.8f + 4.2f * (0.5f + 0.5f * std::sin(animTime_ * 2.1f))) * scale_
        : lerpf(sleepBubble_, 0.0f, expSmoothing(14.0f, dt));

    // Dewdrop Jelly Orb prop
    if (input.dragging) {
        orbActive_ = true;
        orbDragging_ = true;
        Vec2 prev = orbPos_;
        orbPos_ = computeDragPropPos(input.cursorPos, monitorRect_, scale_, dpiScale_, 24.0f);
        if (length2(prev) > 0.0f) orbVel_ = lerp2(orbVel_, (orbPos_ - prev) / std::max(0.004f, dt), 0.35f);
        orbAlpha_ = 1.0f;
    } else if (orbDragging_) {
        orbDragging_ = false;
        orbReleaseTime_ = input.time;
    } else if (orbActive_) {
        double elapsed = input.time - orbReleaseTime_;
        if (elapsed > 0.85) orbActive_ = false;
        else {
            orbVel_.y += 500.0f * dpiScale_ * dt;
            orbVel_ *= std::exp(-2.8f * dt);
            orbPos_ += orbVel_ * dt;
            orbAlpha_ = 1.0f - smoothstep(0.4f, 0.85f, static_cast<float>(elapsed));
        }
    }

    particles_.update(dt);
}

double SlimeTheme::recommendedHz(int maxFps) const {
    if (orbActive_ || particles_.hasAlive() || chaseOut_.state != ChaseState::Idle ||
        flip_.isActive() || twirl_.isActive() ||
        speed_ > 25.0f * dpiScale_ || expr_ != SlimeExpr::Normal) {
        return static_cast<double>(std::min(maxFps, 120));
    }
    if (expr_ == SlimeExpr::SleepPuddle) return 16.0;
    return std::min(maxFps, 45);
}

LayerRequest SlimeTheme::characterLayerRequest() const {
    LayerRequest req{};
    req.visible = initializedPos_;
    int side = std::max(210, static_cast<int>(std::ceil(264.0f * scale_)));
    req.width = side;
    req.height = side;
    Vec2 p = chaseOut_.position;
    req.screenX = static_cast<int>(std::round(p.x - side * 0.50f * dpiScale_));
    req.screenY = static_cast<int>(std::round(p.y - side * 0.82f * dpiScale_));
    req.alpha = 255;
    return req;
}

void SlimeTheme::drawTopper(Canvas2D& canvas, int variant, Vec2 apex, float s, float tilt, float t, bool halo) const {
    canvas.pushTransform();
    canvas.concatTransform(Mat2D::translate(apex.x, apex.y));
    canvas.concatTransform(Mat2D::rotate(tilt + std::sin(t * 3.8f) * 0.12f));

    if (variant == 0) {
        // 5-petal sakura blossom!
        Path2D flower;
        for (int i = 0; i < 5; ++i) {
            float a = -kPi * 0.5f + static_cast<float>(i) * (kTau / 5.0f);
            flower.ellipse({std::cos(a) * 6.0f * s, std::sin(a) * 6.0f * s - 4.0f * s}, 5.2f * s, 3.6f * s, a);
        }
        if (halo) canvas.strokePath(flower, 7.2f * s, stickerWhite(), true, true);
        else {
            canvas.fillPath(flower, ColorF::fromHex(0xFFE6F0));
            canvas.strokePath(flower, 1.5f * s, ColorF::fromHex(0xCC5880), true, true);
            canvas.fillCircle({0.0f, -4.0f * s}, 3.0f * s, ColorF::fromHex(0xFFD66E));
        }
    } else if (variant == 1) {
        // Translucent Hydro droplet crown!
        Path2D drop;
        drop.moveTo({0, -16.0f * s});
        drop.cubicTo({8.0f * s, -7.0f * s}, {8.0f * s, 2.0f * s}, {0.0f, 2.0f * s}, 8);
        drop.cubicTo({-8.0f * s, 2.0f * s}, {-8.0f * s, -7.0f * s}, {0.0f, -16.0f * s}, 8);
        drop.closePath();
        if (halo) canvas.strokePath(drop, 7.2f * s, stickerWhite(), true, true);
        else {
            canvas.fillPathLinear(drop, {{0, -16 * s}, {0, 2 * s}, ColorF::fromHex(0xC2FAFF, 0.95f), ColorF::fromHex(0x28A7E0, 0.95f)});
            canvas.fillEllipse({-2.0f * s, -6.5f * s}, 1.8f * s, 3.0f * s, ColorF{1, 1, 1, 0.85f});
            canvas.strokePath(drop, 1.7f * s, ColorF::fromHex(0x145E99), true, true);
        }
    } else {
        // Twin Dendro / Matcha sprout leaves!
        Path2D stem; stem.moveTo({0, 2.0f * s}); stem.quadTo({1.0f * s, -6.0f * s}, {0.0f, -10.0f * s}, 6);
        Path2D leafL; leafL.ellipse({-6.5f * s, -12.0f * s}, 7.2f * s, 3.8f * s, 0.42f);
        Path2D leafR; leafR.ellipse({6.5f * s, -12.0f * s}, 7.2f * s, 3.8f * s, -0.42f);
        if (halo) {
            canvas.strokePath(stem, 9.0f * s, stickerWhite(), true, true);
            canvas.strokePath(leafL, 7.2f * s, stickerWhite(), true, true);
            canvas.strokePath(leafR, 7.2f * s, stickerWhite(), true, true);
        } else {
            canvas.strokePath(stem, 2.4f * s, ColorF::fromHex(0x2D7333), true, true);
            canvas.fillPath(leafL, ColorF::fromHex(0xA4F07D));
            canvas.fillPath(leafR, ColorF::fromHex(0x88E063));
            canvas.strokePath(leafL, 1.6f * s, ColorF::fromHex(0x2D7333), true, true);
            canvas.strokePath(leafR, 1.6f * s, ColorF::fromHex(0x2D7333), true, true);
        }
    }
    canvas.popTransform();
}

void SlimeTheme::drawSlimeBody(Canvas2D& canvas, SlimeExpr expr, int variant, Vec2 pivot,
                               float s, float sx, float sy, float shear, float wobble, float spin,
                               float airLift, float shadowScale, float shadowAlpha,
                               Vec2 lookDir, float timeSec, float dpiScale,
                               const WheelAxisAnimator* flip,
                               const WheelAxisAnimator* twirl) const {
    Palette pal = paletteFor(variant);

    // 64-vertex smooth plump mochi-pudding dome with harmonic jiggle (Genshin / Rimuru silhouette!)
    auto makeDome = [&](float amp) -> Path2D {
        Path2D p;
        constexpr int N = 64;
        for (int i = 0; i < N; ++i) {
            float a = static_cast<float>(i) / static_cast<float>(N) * kTau;
            float ca = std::cos(a), sa = std::sin(a);
            // Rounder upper dome crown + plump flat-rounded base
            float topRound = (sa < 0.0f) ? (1.0f + 0.16f * std::pow(-sa, 0.65f) * (1.0f + sa)) : 1.0f;
            float rx = 32.0f * (sa > 0.0f ? (1.0f + 0.08f * sa) : topRound);
            float ry = (sa > 0.0f) ? 10.5f : 39.5f;
            float jig = 1.0f + amp * 0.045f * std::cos(3.0f * a + timeSec * 12.0f) * (sa < 0.2f ? 1.0f : 0.2f);
            Vec2 pt{ca * rx * s * jig, (-10.0f + sa * ry) * s * jig};
            if (i == 0) p.moveTo(pt);
            else p.lineTo(pt);
        }
        p.closePath();
        return p;
    };

    Path2D dome = makeDome(wobble);
    Vec2 apex{0.0f, -49.0f * s};

    const bool flipping = (flip && flip->isActive());
    const bool twirling = (twirl && twirl->isActive());
    const float flipArc = flipping ? flip->hopArc() : 0.0f;
    const float twirlArc = twirling ? twirl->hopArc() : 0.0f;
    const float flipLift = 28.0f * s * flipArc;
    const float twirlLift = 8.0f * s * twirlArc;
    const float wheelLift = std::max(flipLift, twirlLift);
    const float totalLift = (expr == SlimeExpr::SleepPuddle) ? 0.0f : std::max(airLift, wheelLift);
    float effShadowScale = shadowScale;
    float effShadowAlpha = shadowAlpha;
    if (wheelLift > airLift && expr != SlimeExpr::SleepPuddle) {
        const float extra = clampf(wheelLift / (32.0f * s), 0.0f, 1.0f);
        effShadowScale = std::min(shadowScale, 1.0f - 0.26f * extra);
        effShadowAlpha = std::min(shadowAlpha, 1.0f - 0.32f * extra);
    }

    const float cT = flipping ? std::cos(flip->angle) : 1.0f;
    const float sT = flipping ? std::sin(flip->angle) : 0.0f;
    const float pitchSy = ((cT >= 0.0f) ? 1.0f : -1.0f) * (0.28f + 0.72f * std::abs(cT));
    const float depthMul = 1.0f + 0.14f * sT;
    const float flipTilt = 0.24f * sT;
    const float bulgeSx = twirling ? (1.0f + 0.08f * twirlArc) : 1.0f;

    canvas.setTransform(Mat2D::scale(dpiScale, dpiScale));

    // Soft multi-layer tinted ground contact shadow snug right beneath base
    for (int i = 0; i < 4; ++i) {
        float r = (34.0f - i * 4.5f) * s * clampf(sx * bulgeSx, 0.85f, 1.35f) * effShadowScale;
        canvas.fillEllipse({pivot.x, pivot.y + 0.5f * s}, r, r * 0.22f, pal.shadow.withAlpha(0.14f * effShadowAlpha));
    }

    canvas.pushTransform();
    canvas.concatTransform(Mat2D::translate(pivot.x, pivot.y - totalLift));
    if (flipping) {
        canvas.concatTransform(Mat2D::translate(0.0f, -24.0f * s));
        canvas.concatTransform(Mat2D::rotate(flipTilt));
        canvas.concatTransform(Mat2D::scale(depthMul, pitchSy * depthMul));
        canvas.concatTransform(Mat2D::translate(0.0f, 24.0f * s));
    } else if (std::abs(spin) > 1e-4f) {
        canvas.concatTransform(Mat2D::translate(0.0f, -24.0f * s));
        canvas.concatTransform(Mat2D::rotate(spin));
        canvas.concatTransform(Mat2D::translate(0.0f, 24.0f * s));
    }
    canvas.concatTransform(Mat2D::scale(sx * bulgeSx, sy));
    canvas.concatTransform(Mat2D::skewX(shear * 0.6f));

    // PASS 1: Unified die-cut white vinyl sticker halo (#F6F6F3)!
    canvas.strokePath(dome, 8.8f * s, stickerWhite(), true, true);
    drawTopper(canvas, variant, apex, s, shear * 0.5f, timeSec, true);

    // PASS 2: Clipped multi-layer translucent jelly interior!
    canvas.fillPathLinear(dome, {{0, -54.0f * s}, {0, 0.0f}, pal.top, pal.bot, true, 0.54f, pal.mid});
    canvas.pushClip(dome);

    // Luminous internal bottom caustic refraction crescent framing base beneath face!
    Path2D caustic;
    caustic.ellipse({0.0f, -2.5f * s}, 26.5f * s, 7.2f * s);
    canvas.fillPath(caustic, pal.caustic.withAlpha(0.52f));

    // 4 floating parallax inner micro-bubbles
    struct Bub { float x, y, r, ph; };
    const Bub bubs[4] = {{-16, -24, 3.2f, 0.0f}, {18, -32, 2.4f, 1.6f}, {-8, -14, 1.8f, 3.1f}, {12, -16, 2.8f, 4.7f}};
    for (const auto& b : bubs) {
        float by = (b.y + std::sin(timeSec * 2.2f + b.ph) * 2.6f) * s;
        canvas.fillCircle({b.x * s, by}, b.r * s, ColorF{1, 1, 1, 0.42f});
        canvas.strokeCircle({b.x * s, by}, b.r * s, 0.9f * s, ColorF{1, 1, 1, 0.65f});
    }

    // Wet-glass glossy specular crescent + glint droplet
    Path2D spec;
    spec.ellipse({-12.5f * s, -38.5f * s}, 9.5f * s, 4.8f * s, -0.45f);
    canvas.fillPath(spec, ColorF{1, 1, 1, 0.80f});
    canvas.fillCircle({-21.0f * s, -27.5f * s}, 2.8f * s, ColorF{1, 1, 1, 0.82f});

    canvas.popClip();
    canvas.strokePath(dome, 2.4f * s, pal.outline, true, true);

    // PASS 3: 2.5D parallax cute anime face (with horizontal hemisphere occlusion & pitch parallax)
    const float faceCos = twirling ? std::cos(twirl->angle) : 1.0f;
    const float faceOffsetX = twirling ? (std::sin(twirl->angle) * 20.0f * s) : 0.0f;
    const float faceOffsetY = flipping ? (sT * 9.0f * s) : 0.0f;
    const bool showFace = (!twirling || faceCos > 0.05f);

    if (showFace) {
        canvas.pushTransform();
        if (twirling || flipping) {
            canvas.concatTransform(Mat2D::translate(faceOffsetX, faceOffsetY));
            if (twirling) canvas.concatTransform(Mat2D::scale(faceCos, 1.0f));
        }

        Vec2 eyeOff = lookDir * (3.2f * s);
        float eyeY = -22.5f * s + eyeOff.y * 0.5f;
        ColorF faceInk{pal.outline.r * 0.55f, pal.outline.g * 0.55f, pal.outline.b * 0.55f, 1.0f};

        for (float sign : {-1.0f, 1.0f}) {
            float ex = sign * 10.5f * s + eyeOff.x;
            if (expr == SlimeExpr::HappyPop) {
                Path2D chev;
                chev.moveTo({ex - sign * 4.2f * s, eyeY - 3.2f * s});
                chev.lineTo({ex + sign * 3.0f * s, eyeY});
                chev.lineTo({ex - sign * 4.2f * s, eyeY + 3.2f * s});
                canvas.strokePath(chev, 2.7f * s, faceInk, true, true);
            } else if (expr == SlimeExpr::LovePet) {
                Path2D arch;
                arch.moveTo({ex - 4.8f * s, eyeY + 2.0f * s});
                arch.quadTo({ex, eyeY - 4.8f * s}, {ex + 4.8f * s, eyeY + 2.0f * s}, 8);
                canvas.strokePath(arch, 2.6f * s, faceInk, true, true);
            } else if (expr == SlimeExpr::DizzyShake) {
                Path2D sp;
                for (int i = 0; i <= 20; ++i) {
                    float u = static_cast<float>(i) / 20.0f;
                    float a = u * kTau * 2.0f + timeSec * 7.0f * sign;
                    float r = 4.6f * s * (0.1f + 0.9f * u);
                    Vec2 p{ex + std::cos(a) * r, eyeY + std::sin(a) * r};
                    if (i == 0) sp.moveTo(p); else sp.lineTo(p);
                }
                canvas.strokePath(sp, 2.0f * s, faceInk, true, true);
            } else if (expr == SlimeExpr::SleepPuddle) {
                Path2D lid;
                lid.moveTo({ex - 4.8f * s, eyeY});
                lid.quadTo({ex, eyeY + 3.0f * s}, {ex + 4.8f * s, eyeY}, 8);
                canvas.strokePath(lid, 2.4f * s, faceInk, true, true);
            } else {
                canvas.fillEllipse({ex, eyeY}, 3.8f * s, 4.7f * s, faceInk);
                canvas.fillCircle({ex - 1.2f * s, eyeY - 1.7f * s}, 1.5f * s, ColorF{1, 1, 1, 0.96f});
                canvas.fillCircle({ex + 1.2f * s, eyeY + 1.4f * s}, 0.8f * s, ColorF{1, 1, 1, 0.85f});
            }
            float blushA = (expr == SlimeExpr::LovePet || expr == SlimeExpr::HappyPop) ? 0.62f : 0.36f;
            canvas.fillEllipse({ex + sign * 4.8f * s, eyeY + 5.8f * s}, 4.6f * s, 2.6f * s,
                               ColorF::fromHex(0xFF6B94, blushA));
        }

        // Cute ω cat mouth!
        Vec2 mc{eyeOff.x * 0.9f, eyeY + 4.2f * s};
        Path2D mouth;
        if (expr == SlimeExpr::DizzyShake) {
            mouth.ellipse(mc, 3.2f * s, 2.4f * s);
            canvas.strokePath(mouth, 1.9f * s, faceInk, true, true);
        } else {
            mouth.moveTo({mc.x - 4.6f * s, mc.y - 0.6f * s});
            mouth.quadTo({mc.x - 2.3f * s, mc.y + 3.2f * s}, {mc.x, mc.y - 0.2f * s}, 6);
            mouth.quadTo({mc.x + 2.3f * s, mc.y + 3.2f * s}, {mc.x + 4.6f * s, mc.y - 0.6f * s}, 6);
            canvas.strokePath(mouth, 2.0f * s, faceInk, true, true);
        }

        // Sleep bubble
        if (expr == SlimeExpr::SleepPuddle) {
            float br = (6.0f + 3.5f * (0.5f + 0.5f * std::sin(timeSec * 2.1f))) * s;
            Vec2 bc{mc.x + 6.0f * s, mc.y + 1.5f * s};
            canvas.fillCircle(bc, br, ColorF::fromHex(0xE0F6FF, 0.55f));
            canvas.strokeCircle(bc, br, 1.4f * s, ColorF{1, 1, 1, 0.92f});
        }

        canvas.popTransform();
    }

    // Elemental topper drawn crisp above apex
    drawTopper(canvas, variant, apex, s, shear * 0.5f, timeSec, false);

    canvas.popTransform();

    // Sticker FX cleanly floating ABOVE the slime (never on eyes!)
    if (expr == SlimeExpr::SleepPuddle) drawStickerZzz(canvas, {pivot.x + 8.0f * s, pivot.y - 34.0f * s}, timeSec * 0.35f, 1.0f, pal.outline);
    if (expr == SlimeExpr::LovePet) drawStickerHearts(canvas, {pivot.x, pivot.y - 46.0f * s}, timeSec * 0.45f, 1.0f, pal.accent);
    if (expr == SlimeExpr::DizzyShake) {
        for (int i = 0; i < 5; ++i) {
            float ang = (static_cast<float>(i) / 5.0f + timeSec * 0.75f) * kTau;
            Vec2 sp{pivot.x + std::cos(ang) * 26.0f * s, pivot.y - 54.0f * s + std::sin(ang) * 6.5f * s};
            float r = (4.6f + 0.9f * std::sin(ang)) * s;
            Path2D star;
            for (int k = 0; k < 10; ++k) {
                float a = -kPi * 0.5f + static_cast<float>(k) * kPi / 5.0f;
                float rad = (k & 1) ? (r * 0.48f) : r;
                Vec2 p{sp.x + std::cos(a) * rad, sp.y + std::sin(a) * rad};
                if (k == 0) star.moveTo(p); else star.lineTo(p);
            }
            star.closePath();
            canvas.strokePath(star, 2.8f * s, stickerWhite(), true, true);
            canvas.fillPath(star, ColorF::fromHex(0xFFD644));
        }
    }
}

void SlimeTheme::renderStateSample(Canvas2D& canvas, SlimeExpr expr, int variant, Vec2 pivot,
                                   float scale, float timeSec, float lookX, float dpiScale) const {
    float sy = (expr == SlimeExpr::SleepPuddle) ? 0.58f
             : (expr == SlimeExpr::DizzyShake) ? 0.72f
             : (expr == SlimeExpr::HappyPop) ? 0.86f : 1.0f;
    float sx = 1.0f / std::sqrt(sy);
    float wob = (expr == SlimeExpr::DizzyShake) ? 1.8f : (expr == SlimeExpr::HappyPop ? 0.9f : 0.25f);
    drawSlimeBody(canvas, expr, variant, pivot, scale, sx, sy, 0.0f, wob, 0.0f, 0.0f, 1.0f, 1.0f,
                  {lookX, 0.0f}, timeSec, dpiScale);
}

void SlimeTheme::renderPounceSample(Canvas2D& canvas, ChaseState cs, float prog, int variant,
                                    Vec2 pivot, float scale, float dpiScale) const {
    float sy = 1.0f, shear = 0.0f, air = 0.0f, shScale = 1.0f, shAlpha = 1.0f, wob = 0.4f;
    SlimeExpr ex = SlimeExpr::Normal;
    if (cs == ChaseState::AccelerateRun) {
        sy = 0.90f + 0.14f * std::sin(prog * kTau);
        shear = 0.24f;
        air = std::abs(std::sin(prog * kPi)) * 10.0f * scale;
        shScale = 0.92f;
        wob = 0.9f;
    } else if (cs == ChaseState::PouncePrep) {
        sy = lerpf(0.95f, 0.62f, smoothstep(0.0f, 1.0f, prog));
        shear = 0.08f;
        wob = 0.6f;
    } else if (cs == ChaseState::PounceAir) {
        float arc = 4.0f * prog * (1.0f - prog);
        sy = 1.28f;
        shear = 0.22f * (1.0f - 2.0f * prog);
        air = 56.0f * scale * arc;
        shScale = 1.0f - 0.34f * arc;
        shAlpha = 1.0f - 0.45f * arc;
        ex = SlimeExpr::HappyPop;
        wob = 1.2f;
    } else if (cs == ChaseState::PounceLand) {
        sy = lerpf(0.64f, 1.0f, smoothstep(0.0f, 1.0f, prog));
        shScale = lerpf(1.16f, 1.0f, prog);
        wob = 1.4f * (1.0f - prog);
    }
    float sx = 1.0f / std::sqrt(sy);
    drawSlimeBody(canvas, ex, variant, pivot, scale, sx, sy, shear, wob, 0.0f, air, shScale, shAlpha,
                  {0.7f, -0.15f}, 0.5f, dpiScale);
}

void SlimeTheme::renderCharacter(Canvas2D& canvas, float dpiScale) {
    int side = std::max(210, static_cast<int>(std::ceil(264.0f * scale_)));
    Vec2 pivot{side * 0.50f, side * 0.82f};
    float sy = clampf(squashSpring_.value, 0.45f, 1.55f);
    float sx = 1.0f / std::sqrt(sy);
    float airLift = (chaseOut_.state == ChaseState::PounceAir) ? chaseOut_.airHeight : (-hopOffset_);
    drawSlimeBody(canvas, expr_, variantIndex_, pivot, scale_, sx, sy, shearSpring_.value,
                  wobbleSpring_.value, 0.0f, airLift, chaseOut_.shadowScale, chaseOut_.shadowAlpha,
                  lookDir_, animTime_, dpiScale, &flip_, &twirl_);
    canvas.pushTransform();
    canvas.concatTransform(Mat2D::translate(pivot.x, pivot.y));
    particles_.render(canvas);
    canvas.popTransform();
}

LayerRequest SlimeTheme::propLayerRequest() const {
    LayerRequest req{};
    if (!orbActive_ || orbAlpha_ <= 0.02f) return req;
    int side = std::max(68, static_cast<int>(std::ceil(78.0f * scale_)));
    req.visible = true;
    req.width = side;
    req.height = side;
    req.screenX = static_cast<int>(std::round(orbPos_.x - side * 0.5f * dpiScale_));
    req.screenY = static_cast<int>(std::round(orbPos_.y - side * 0.5f * dpiScale_));
    req.alpha = static_cast<uint8_t>(clampf(orbAlpha_, 0.0f, 1.0f) * 255.0f);
    return req;
}

void SlimeTheme::renderOrbSample(Canvas2D& canvas, int variant, Vec2 center, float radius, float dpiScale) const {
    Palette pal = paletteFor(variant);
    canvas.setTransform(Mat2D::scale(dpiScale, dpiScale));
    canvas.fillEllipse({center.x, center.y + radius * 0.9f}, radius * 0.95f, radius * 0.25f, pal.shadow);
    canvas.fillCircle(center, radius + 3.2f, stickerWhite());
    Path2D c; c.addCircle(center, radius, 32);
    canvas.fillPathLinear(c, {{center.x, center.y - radius}, {center.x, center.y + radius}, pal.top, pal.bot, true, 0.55f, pal.mid});
    canvas.pushClip(c);
    canvas.fillEllipse({center.x, center.y + radius * 0.58f}, radius * 0.72f, radius * 0.34f, pal.caustic);
    canvas.fillEllipse({center.x - radius * 0.32f, center.y - radius * 0.36f}, radius * 0.30f, radius * 0.18f, ColorF{1, 1, 1, 0.85f});
    canvas.popClip();
    canvas.strokePath(c, 2.0f, pal.outline, true, true);
}

void SlimeTheme::renderProp(Canvas2D& canvas, float dpiScale) {
    int side = std::max(68, static_cast<int>(std::ceil(78.0f * scale_)));
    renderOrbSample(canvas, variantIndex_, {side * 0.5f, side * 0.5f}, 15.0f * scale_, dpiScale);
}

} // namespace ac
