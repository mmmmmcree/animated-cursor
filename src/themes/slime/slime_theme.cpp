#include "slime_theme.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace ac {

ThemeMetadata SlimeTheme::metadata() const {
    ThemeMetadata m;
    m.id = "slime";
    m.displayName = "软弹史莱姆";
    m.description = "Q 弹果冻物理变形的动漫史莱姆，支持水滴粒子、点击笑眼与果冻球互动";
    m.variants = {ThemeVariantInfo{"樱花粉"}, ThemeVariantInfo{"薄荷蓝"}, ThemeVariantInfo{"抹茶绿"}};
    m.accentColor = ColorF::fromHex(0x6CE5E8);
    m.supportsCornerStripToggle = false;
    return m;
}

ColorF SlimeTheme::bodyColor() const {
    switch (variantIndex_) {
    case 1: return ColorF::fromHex(0x6BE5F5, 0.90f);
    case 2: return ColorF::fromHex(0x8BE07B, 0.90f);
    default: return ColorF::fromHex(0xFF9EBB, 0.90f);
    }
}

ColorF SlimeTheme::darkColor() const {
    switch (variantIndex_) {
    case 1: return ColorF::fromHex(0x2899BA, 1.0f);
    case 2: return ColorF::fromHex(0x46963B, 1.0f);
    default: return ColorF::fromHex(0xD1567F, 1.0f);
    }
}

bool SlimeTheme::initialize(const ThemeRuntimeOptions& opts) {
    variantIndex_ = std::clamp(opts.variantIndex, 0, 2);
    scale_ = clampf(opts.scale, 0.4f, 2.5f);
    offset_ = opts.offset;
    return true;
}

void SlimeTheme::setVariant(int index) {
    variantIndex_ = std::clamp(index, 0, 2);
    squashSpring_.impulse(-5.0f);
}

void SlimeTheme::setScale(float scale) {
    scale_ = clampf(scale, 0.4f, 2.5f);
}

void SlimeTheme::onMonitorChanged(const RectI& area, float dpiScale, Vec2 cursorPos) {
    monitorRect_ = area;
    dpiScale_ = std::max(0.5f, dpiScale);
    posSpring_.reset(cursorPos + Vec2{36.0f * scale_ * dpiScale_, 48.0f * scale_ * dpiScale_});
    initializedPos_ = true;
}

void SlimeTheme::update(const InputSnapshot& input, double dt) {
    animTime_ += static_cast<float>(dt);
    dpiScale_ = std::max(0.5f, input.dpiScale);
    monitorRect_ = input.monitorRect;

    const float s = scale_ * dpiScale_;
    if (!initializedPos_) {
        posSpring_.reset(input.cursorPos + Vec2{36.0f * s, 48.0f * s});
        initializedPos_ = true;
    }

    Vec2 effOff = offset_ * s;
    if (input.cursorPos.x + effOff.x > monitorRect_.right - 64.0f * s) effOff.x = -std::abs(effOff.x);
    if (input.cursorPos.y + effOff.y > monitorRect_.bottom - 28.0f * s) effOff.y = -std::abs(effOff.y) * 0.6f;
    Vec2 target = input.cursorPos + (input.dragging ? effOff * 0.72f : effOff);
    target.x = clampf(target.x, monitorRect_.left + 44.0f * s, monitorRect_.right - 44.0f * s);
    target.y = clampf(target.y, monitorRect_.top + 64.0f * s, monitorRect_.bottom - 20.0f * s);

    Vec2 pos = posSpring_.step(target, dt);
    Vec2 vel = posSpring_.velocity();
    speed_ = length2(vel);

    Vec2 diff = input.cursorPos - pos;
    float dlen = length2(diff);
    lookDir_ = (dlen > 1.0f) ? (diff / dlen) : Vec2{0, 0};

    shearSpring_.step(clampf(vel.x * 0.00055f, -0.35f, 0.35f), dt);

    if (speed_ > 80.0f * dpiScale_) {
        hopOffset_ = -std::abs(std::sin(animTime_ * 9.0f)) * clampf(speed_ / (400.0f * dpiScale_), 0.2f, 1.0f) * 11.0f * scale_;
    } else {
        hopOffset_ = lerpf(hopOffset_, 0.0f, expSmoothing(12.0f, dt));
    }

    if (input.leftClicked || input.rightClicked) {
        happyUntil_ = input.time + 0.55;
        squashSpring_.impulse(-6.5f);
        particles_.spawnDroplets({0, -28.0f * scale_}, 6, 125.0f * scale_, 5.5f * scale_, bodyColor());
    }
    if (input.wheelDelta != 0 || input.shakeTriggered) {
        happyUntil_ = input.time + 0.8;
        squashSpring_.impulse(7.5f);
        particles_.spawnDroplets({0, -28.0f * scale_}, 8, 150.0f * scale_, 6.0f * scale_, bodyColor());
    }

    sleeping_ = (!input.dragging && input.time >= happyUntil_ && input.quietSeconds >= 4.5);
    happyEyes_ = (input.time < happyUntil_) || input.dragging;

    float restSquash = sleeping_ ? 0.65f : (1.0f + std::sin(animTime_ * 3.4f) * 0.06f);
    squashSpring_.step(restSquash, dt);

    if (sleeping_ && input.time >= nextSleepZ_) {
        particles_.spawnSleepZ({20.0f * scale_, -36.0f * scale_}, 11.0f * scale_, bodyColor().withAlpha(0.95f));
        nextSleepZ_ = input.time + 1.05;
    }

    if (input.dragging) {
        orbActive_ = true;
        orbDragging_ = true;
        Vec2 prev = orbPos_;
        orbPos_ = input.cursorPos;
        if (length2(prev) > 0.0f) {
            orbVel_ = lerp2(orbVel_, (orbPos_ - prev) / std::max(0.004f, static_cast<float>(dt)), 0.35f);
        }
        orbAlpha_ = 1.0f;
    } else if (orbDragging_) {
        orbDragging_ = false;
        orbReleaseTime_ = input.time;
    } else if (orbActive_) {
        double elapsed = input.time - orbReleaseTime_;
        if (elapsed > 0.85) orbActive_ = false;
        else {
            float fdt = clampf(static_cast<float>(dt), 0.0f, 0.1f);
            orbVel_.y += 500.0f * dpiScale_ * fdt;
            orbVel_ *= std::exp(-2.8f * fdt);
            orbPos_ += orbVel_ * fdt;
            orbAlpha_ = 1.0f - smoothstep(0.4f, 0.85f, static_cast<float>(elapsed));
        }
    }

    particles_.update(dt);
}

double SlimeTheme::recommendedHz(int maxFps) const {
    if (orbActive_ || particles_.hasAlive() || speed_ > 25.0f * dpiScale_ || happyEyes_) {
        return static_cast<double>(maxFps);
    }
    if (sleeping_) return 15.0;
    return std::min(maxFps, 35);
}

LayerRequest SlimeTheme::characterLayerRequest() const {
    LayerRequest req{};
    req.visible = initializedPos_;
    int side = std::max(132, static_cast<int>(std::ceil(170.0f * scale_)));
    req.width = side;
    req.height = side;
    Vec2 p = posSpring_.position();
    req.screenX = static_cast<int>(std::round(p.x - (side * 0.5f) * dpiScale_));
    req.screenY = static_cast<int>(std::round(p.y - (side * 0.78f) * dpiScale_));
    req.alpha = 255;
    return req;
}

void SlimeTheme::renderCharacter(Canvas2D& canvas, float dpiScale) {
    int side = std::max(132, static_cast<int>(std::ceil(170.0f * scale_)));
    const float s = scale_;
    const Vec2 origin{side * 0.5f, side * 0.78f};
    const ColorF bc = bodyColor();
    const ColorF dc = darkColor();

    canvas.setTransform(Mat2D::scale(dpiScale, dpiScale));
    canvas.fillEllipse({origin.x, origin.y + 3.0f * s}, 30.0f * s, 8.0f * s, dc.withAlpha(0.25f));

    float sy = clampf(squashSpring_.value, 0.45f, 1.55f);
    float sx = 1.0f / std::sqrt(sy);

    canvas.pushTransform();
    canvas.concatTransform(Mat2D::translate(origin.x, origin.y + hopOffset_));
    canvas.concatTransform(Mat2D::scale(sx, sy));
    canvas.concatTransform(Mat2D::skewX(shearSpring_.value * 0.65f));

    // Smooth 36-vertex jelly contour built from 3 cubic Bezier segments.
    auto appendBezier = [](std::vector<Vec2>& out, Vec2 p0, Vec2 p1, Vec2 p2, Vec2 p3, int segs) {
        for (int i = 0; i < segs; ++i) {
            float t = static_cast<float>(i) / static_cast<float>(segs);
            float u = 1.0f - t;
            out.push_back(p0 * (u * u * u) + p1 * (3.0f * u * u * t) + p2 * (3.0f * u * t * t) + p3 * (t * t * t));
        }
    };
    std::vector<Vec2> contour;
    contour.reserve(36);
    appendBezier(contour, {-28 * s, -4 * s}, {-32 * s, -34 * s}, {-14 * s, -52 * s}, {0, -52 * s}, 12);
    appendBezier(contour, {0, -52 * s}, {14 * s, -52 * s}, {32 * s, -34 * s}, {28 * s, -4 * s}, 12);
    appendBezier(contour, {28 * s, -4 * s}, {22 * s, 4 * s}, {-22 * s, 4 * s}, {-28 * s, -4 * s}, 12);

    canvas.fillPolygon(contour.data(), contour.size(), bc);
    canvas.strokePolygon(contour.data(), contour.size(), 2.8f * s, dc.withAlpha(0.92f), true);

    // Glossy anime specular highlights
    canvas.fillEllipse({-11.0f * s, -36.0f * s}, 7.5f * s, 4.5f * s, ColorF{1, 1, 1, 0.72f});
    canvas.fillCircle({-17.0f * s, -27.0f * s}, 3.0f * s, ColorF{1, 1, 1, 0.72f});

    // Expressive eyes & rosy cheeks
    Vec2 eyeOff = lookDir_ * (3.5f * s);
    float eyeY = -22.0f * s + eyeOff.y * 0.6f;
    ColorF eyeDark{dc.r * 0.45f, dc.g * 0.45f, dc.b * 0.45f, 1.0f};
    for (float sign : {-1.0f, 1.0f}) {
        float ex = sign * 9.5f * s + eyeOff.x;
        if (happyEyes_) {
            const Vec2 arch[3] = {{ex - 4.0f * s, eyeY + 2.0f * s}, {ex, eyeY - 3.5f * s}, {ex + 4.0f * s, eyeY + 2.0f * s}};
            canvas.strokePolygon(arch, 3, 2.6f * s, eyeDark, false);
        } else if (sleeping_) {
            canvas.drawLine({ex - 4.0f * s, eyeY}, {ex + 4.0f * s, eyeY}, 2.3f * s, eyeDark);
        } else {
            canvas.fillEllipse({ex, eyeY}, 3.6f * s, 4.4f * s, ColorF{0.16f, 0.10f, 0.16f, 0.95f});
            canvas.fillCircle({ex - 1.1f * s, eyeY - 1.6f * s}, 1.4f * s, ColorF{1, 1, 1, 0.95f});
        }
        canvas.fillEllipse({ex + sign * 4.5f * s, eyeY + 5.5f * s}, 4.2f * s, 2.5f * s, ColorF{1.0f, 0.45f, 0.62f, 0.45f});
    }

    canvas.popTransform();

    canvas.pushTransform();
    canvas.concatTransform(Mat2D::translate(origin.x, origin.y));
    particles_.render(canvas);
    canvas.popTransform();
}

LayerRequest SlimeTheme::propLayerRequest() const {
    LayerRequest req{};
    if (!orbActive_ || orbAlpha_ <= 0.02f) return req;
    int side = std::max(56, static_cast<int>(std::ceil(64.0f * scale_)));
    req.visible = true;
    req.width = side;
    req.height = side;
    req.screenX = static_cast<int>(std::round(orbPos_.x - (side * 0.5f) * dpiScale_));
    req.screenY = static_cast<int>(std::round(orbPos_.y - (side * 0.5f) * dpiScale_));
    req.alpha = static_cast<uint8_t>(clampf(orbAlpha_, 0.0f, 1.0f) * 255.0f);
    return req;
}

void SlimeTheme::renderProp(Canvas2D& canvas, float dpiScale) {
    int side = std::max(56, static_cast<int>(std::ceil(64.0f * scale_)));
    float r = 14.0f * scale_;
    Vec2 c{side * 0.5f, side * 0.5f};
    canvas.setTransform(Mat2D::scale(dpiScale, dpiScale));
    canvas.fillCircle(c, r, bodyColor().withAlpha(0.92f));
    canvas.strokeCircle(c, r, 2.2f * scale_, darkColor().withAlpha(0.9f));
    canvas.fillEllipse({c.x - r * 0.35f, c.y - r * 0.35f}, r * 0.28f, r * 0.18f, ColorF{1, 1, 1, 0.85f});
}

} // namespace ac
