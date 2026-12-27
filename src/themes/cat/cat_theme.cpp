#include "cat_theme.h"

#include <algorithm>
#include <cmath>

namespace ac {

ThemeMetadata CatTheme::metadata() const {
    ThemeMetadata m;
    m.id = "cat";
    m.displayName = "猫猫追红点";
    m.description = "致敬 CatCursor 的 120 FPS 矢量小猫：追红点、拍爪、滚翻与推毛线球";
    m.variants = {ThemeVariantInfo{"黑猫"}, ThemeVariantInfo{"橘猫"}};
    m.accentColor = ColorF::fromHex(0xFF4D6D);
    m.supportsCornerStripToggle = false;
    return m;
}

bool CatTheme::initialize(const ThemeRuntimeOptions& opts) {
    variantIndex_ = std::clamp(opts.variantIndex, 0, 1);
    scale_ = clampf(opts.scale, 0.4f, 2.5f);
    offset_ = opts.offset;
    return true;
}

void CatTheme::setVariant(int index) {
    variantIndex_ = std::clamp(index, 0, 1);
    squashSpring_.impulse(-3.0f);
}

void CatTheme::setScale(float scale) {
    scale_ = clampf(scale, 0.4f, 2.5f);
}

void CatTheme::onMonitorChanged(const RectI& area, float dpiScale, Vec2 cursorPos) {
    monitorRect_ = area;
    dpiScale_ = std::max(0.5f, dpiScale);
    posSpring_.reset(cursorPos + Vec2{42.0f * scale_ * dpiScale_, 22.0f * scale_ * dpiScale_});
    cursorPos_ = cursorPos;
    initializedPos_ = true;
}

void CatTheme::update(const InputSnapshot& input, double dt) {
    animTime_ += static_cast<float>(dt);
    dpiScale_ = std::max(0.5f, input.dpiScale);
    monitorRect_ = input.monitorRect;
    cursorPos_ = input.cursorPos;

    const float s = scale_ * dpiScale_;
    if (!initializedPos_) {
        posSpring_.reset(input.cursorPos + Vec2{42.0f * s, 26.0f * s});
        initializedPos_ = true;
    }

    Vec2 effOff = offset_ * s;
    if (cursorPos_.x + effOff.x > monitorRect_.right - 64.0f * s) effOff.x = -std::abs(effOff.x);
    if (cursorPos_.y + effOff.y > monitorRect_.bottom - 28.0f * s) effOff.y = -std::abs(effOff.y) * 0.6f;
    Vec2 target = input.cursorPos + (input.dragging ? effOff * 0.72f : effOff);
    target.x = clampf(target.x, monitorRect_.left + 44.0f * s, monitorRect_.right - 44.0f * s);
    target.y = clampf(target.y, monitorRect_.top + 60.0f * s, monitorRect_.bottom - 24.0f * s);

    posSpring_.setParams(input.dragging ? 380.0f : 190.0f, input.dragging ? 28.0f : 19.0f);
    Vec2 pos = posSpring_.step(target, dt);
    Vec2 vel = posSpring_.velocity();
    speed_ = length2(vel);

    if (vel.x > 110.0f * dpiScale_) facing_ = 1.0f;
    else if (vel.x < -110.0f * dpiScale_) facing_ = -1.0f;
    else if (std::abs(cursorPos_.x - pos.x) > 16.0f * s) facing_ = (cursorPos_.x > pos.x) ? 1.0f : -1.0f;
    flipX_ = lerpf(flipX_, facing_, expSmoothing(16.0f, dt));

    if (speed_ > 35.0f * dpiScale_) {
        stridePhase_ = std::fmod(stridePhase_ + static_cast<float>(dt) * clampf(speed_ / (70.0f * dpiScale_), 4.0f, 16.0f), kTau);
    }

    blinkTimer_ -= static_cast<float>(dt);
    if (blinkTimer_ < -0.14f) blinkTimer_ = 2.6f + std::fmod(animTime_ * 1.7f, 2.2f);

    float tailTarget = std::sin(animTime_ * (speed_ > 80.0f ? 8.0f : 2.6f)) * 0.42f;
    tailAngle_.step(tailTarget, dt);

    if (input.leftClicked) {
        activeAction_ = CatState::PawLeft;
        actionStart_ = input.time;
        actionUntil_ = input.time + 0.36;
        squashSpring_.impulse(-3.8f);
        particles_.spawnClickRing({0, -18.0f * scale_}, 14.0f * scale_, 44.0f * scale_, ColorF::fromHex(0xFF6B8B, 0.7f));
    } else if (input.rightClicked) {
        activeAction_ = CatState::PawRight;
        actionStart_ = input.time;
        actionUntil_ = input.time + 0.36;
        squashSpring_.impulse(-3.8f);
    } else if (input.middleClicked) {
        activeAction_ = CatState::PawBoth;
        actionStart_ = input.time;
        actionUntil_ = input.time + 0.44;
        squashSpring_.impulse(-4.5f);
    }
    if (input.wheelDelta != 0) {
        activeAction_ = CatState::Roll;
        actionStart_ = input.time;
        actionUntil_ = input.time + 0.56;
        squashSpring_.impulse(4.0f);
    }
    if (input.shakeTriggered) {
        activeAction_ = CatState::Dizzy;
        actionStart_ = input.time;
        actionUntil_ = input.time + 1.5;
        particles_.spawnSweat({20.0f * scale_, -50.0f * scale_}, {30.0f * scale_, -18.0f * scale_}, 7.0f * scale_);
    }

    if (input.dragging) state_ = CatState::Drag;
    else if (input.time < actionUntil_) state_ = activeAction_;
    else if (input.quietSeconds >= 4.5) state_ = CatState::Sleep;
    else if (input.quietSeconds >= 2.5) state_ = CatState::LieDown;
    else if (input.quietSeconds >= 1.2) state_ = CatState::Sit;
    else if (speed_ > 340.0f * dpiScale_) state_ = CatState::Run;
    else if (speed_ > 35.0f * dpiScale_) state_ = CatState::Walk;
    else state_ = CatState::Idle;

    if (state_ == CatState::Roll) {
        float u = clampf(static_cast<float>((input.time - actionStart_) / 0.56), 0.0f, 1.0f);
        rollAngle_ = smoothstep(0.0f, 1.0f, u) * kTau;
    } else {
        rollAngle_ = 0.0f;
    }

    if (state_ == CatState::Sleep && input.time >= nextSleepZ_) {
        particles_.spawnSleepZ({20.0f * scale_, -40.0f * scale_}, 11.0f * scale_, ColorF::fromHex(0xFFD166, 0.9f));
        nextSleepZ_ = input.time + 1.0;
    }

    squashSpring_.step(1.0f, dt);

    if (input.dragging) {
        yarnActive_ = true;
        yarnDragging_ = true;
        Vec2 prev = yarnPos_;
        yarnPos_ = input.cursorPos;
        if (length2(prev) > 0.0f) {
            Vec2 iv = (yarnPos_ - prev) / std::max(0.004f, static_cast<float>(dt));
            yarnVel_ = lerp2(yarnVel_, iv, 0.38f);
            yarnVel_.x = clampf(yarnVel_.x, -1100.0f * dpiScale_, 1100.0f * dpiScale_);
            yarnVel_.y = clampf(yarnVel_.y, -1100.0f * dpiScale_, 1100.0f * dpiScale_);
        }
        yarnSpin_ += length2(input.delta) / std::max(10.0f, 16.0f * s);
        yarnAlpha_ = 1.0f;
    } else if (yarnDragging_) {
        yarnDragging_ = false;
        yarnReleaseTime_ = input.time;
    } else if (yarnActive_) {
        double elapsed = input.time - yarnReleaseTime_;
        if (elapsed > 0.9) yarnActive_ = false;
        else {
            float fdt = clampf(static_cast<float>(dt), 0.0f, 0.1f);
            yarnVel_ *= std::exp(-4.2f * fdt);
            yarnPos_ += yarnVel_ * fdt;
            yarnSpin_ += length2(yarnVel_) * fdt / std::max(10.0f, 16.0f * s);
            yarnAlpha_ = 1.0f - smoothstep(0.45f, 0.9f, static_cast<float>(elapsed));
        }
    }

    particles_.update(dt);
}

double CatTheme::recommendedHz(int maxFps) const {
    if (yarnActive_ || particles_.hasAlive() || speed_ > 25.0f * dpiScale_ ||
        state_ == CatState::PawLeft || state_ == CatState::PawRight ||
        state_ == CatState::PawBoth || state_ == CatState::Roll || state_ == CatState::Dizzy) {
        return static_cast<double>(maxFps);
    }
    if (state_ == CatState::Sleep) return 15.0;
    return std::min(maxFps, 30);
}

LayerRequest CatTheme::characterLayerRequest() const {
    LayerRequest req{};
    req.visible = initializedPos_;
    int side = std::max(140, static_cast<int>(std::ceil(180.0f * scale_)));
    req.width = side;
    req.height = side;
    Vec2 p = posSpring_.position();
    req.screenX = static_cast<int>(std::round(p.x - (side * 0.5f) * dpiScale_));
    req.screenY = static_cast<int>(std::round(p.y - (side * 0.72f) * dpiScale_));
    req.alpha = 255;
    return req;
}

void CatTheme::renderCharacter(Canvas2D& canvas, float dpiScale) {
    int side = std::max(140, static_cast<int>(std::ceil(180.0f * scale_)));
    const float s = scale_;
    const Vec2 origin{side * 0.5f, side * 0.72f};

    const bool orange = (variantIndex_ == 1);
    const ColorF fur = orange ? ColorF{0.95f, 0.62f, 0.28f, 1.0f} : ColorF{0.16f, 0.16f, 0.20f, 1.0f};
    const ColorF furDark = orange ? ColorF{0.76f, 0.42f, 0.14f, 1.0f} : ColorF{0.09f, 0.09f, 0.12f, 1.0f};
    const ColorF belly = orange ? ColorF{1.0f, 0.90f, 0.76f, 1.0f} : ColorF{0.26f, 0.26f, 0.31f, 1.0f};
    const ColorF eyeCol = orange ? ColorF{0.32f, 0.85f, 0.56f, 1.0f} : ColorF{1.0f, 0.82f, 0.26f, 1.0f};
    const ColorF pink{1.0f, 0.62f, 0.72f, 1.0f};

    canvas.setTransform(Mat2D::scale(dpiScale, dpiScale));
    canvas.fillEllipse({origin.x, origin.y + 4.0f * s}, 30.0f * s, 8.0f * s, ColorF{0.08f, 0.05f, 0.10f, 0.25f});

    float sy = squashSpring_.value;
    float sx = (sy > 0.3f) ? (1.0f / std::sqrt(sy)) : 1.0f;
    float bob = (state_ == CatState::Walk || state_ == CatState::Run)
        ? -std::abs(std::sin(stridePhase_)) * (state_ == CatState::Run ? 9.0f : 4.5f) * s
        : std::sin(animTime_ * 2.5f) * 1.4f * s;
    float crouch = (state_ == CatState::Sleep) ? 0.62f : (state_ == CatState::LieDown) ? 0.78f : 1.0f;

    canvas.pushTransform();
    canvas.concatTransform(Mat2D::translate(origin.x, origin.y + bob));
    canvas.concatTransform(Mat2D::translate(0.0f, -24.0f * s));
    canvas.concatTransform(Mat2D::rotate(rollAngle_));
    canvas.concatTransform(Mat2D::translate(0.0f, 24.0f * s));
    canvas.concatTransform(Mat2D::scale(sx * flipX_, sy * crouch));

    // Wagging Bezier tail
    float wag = tailAngle_.value * 24.0f * s;
    canvas.drawCubicBezier(
        {-20.0f * s, -16.0f * s},
        {-38.0f * s, -22.0f * s + wag * 0.4f},
        {-40.0f * s, -44.0f * s + wag},
        {-28.0f * s, -46.0f * s + wag},
        9.5f * s, furDark, 14);
    canvas.drawCubicBezier(
        {-20.0f * s, -16.0f * s},
        {-38.0f * s, -22.0f * s + wag * 0.4f},
        {-40.0f * s, -44.0f * s + wag},
        {-28.0f * s, -46.0f * s + wag},
        6.8f * s, fur, 14);

    // Back & front paws
    float step = (state_ == CatState::Walk || state_ == CatState::Run) ? std::sin(stridePhase_) * 7.0f * s : 0.0f;
    float pawSwipeL = (state_ == CatState::PawLeft || state_ == CatState::PawBoth) ? -14.0f * s : 0.0f;
    float pawSwipeR = (state_ == CatState::PawRight || state_ == CatState::PawBoth) ? -14.0f * s : 0.0f;

    canvas.fillEllipse({-12.0f * s - step, -4.0f * s}, 7.5f * s, 5.5f * s, furDark);
    canvas.fillEllipse({12.0f * s + step, -4.0f * s}, 7.5f * s, 5.5f * s, furDark);

    // Plump body
    canvas.fillEllipse({-2.0f * s, -19.0f * s}, 24.5f * s, 18.0f * s, furDark);
    canvas.fillEllipse({-2.0f * s, -19.0f * s}, 22.0f * s, 15.8f * s, fur);
    canvas.fillEllipse({4.0f * s, -15.0f * s}, 12.0f * s, 10.0f * s, belly);

    if (orange) {
        for (int i = 0; i < 3; ++i) {
            float sxp = (-14.0f + i * 7.0f) * s;
            canvas.drawLine({sxp, -33.0f * s}, {sxp - 2.0f * s, -24.0f * s}, 2.8f * s, furDark);
        }
    }

    // Front animated paws
    canvas.fillEllipse({14.0f * s - step, -5.0f * s + pawSwipeL}, 6.5f * s, 5.0f * s, fur);
    canvas.fillEllipse({22.0f * s + step, -5.0f * s + pawSwipeR}, 6.5f * s, 5.0f * s, fur);
    if (pawSwipeL < 0.0f || pawSwipeR < 0.0f) {
        canvas.fillEllipse({18.0f * s, -19.0f * s}, 4.0f * s, 3.2f * s, pink);
    }

    // Head & ears
    const Vec2 head{12.0f * s, -36.0f * s};
    for (float sign : {-1.0f, 1.0f}) {
        float ex = head.x + sign * 11.0f * s;
        const Vec2 ear[3] = {
            {ex - sign * 6.0f * s, head.y - 10.0f * s},
            {ex + sign * 4.0f * s, head.y - 26.0f * s},
            {ex + sign * 8.0f * s, head.y - 6.0f * s}
        };
        canvas.fillPolygon(ear, 3, furDark);
        canvas.strokePolygon(ear, 3, 1.4f * s, fur, true);
        canvas.fillEllipse({head.x + sign * 11.5f * s, head.y - 15.0f * s}, 2.8f * s, 4.2f * s, pink);
    }

    canvas.fillEllipse(head, 20.0f * s, 17.5f * s, furDark);
    canvas.fillEllipse(head, 18.0f * s, 15.6f * s, fur);

    bool closed = (state_ == CatState::Sleep) || (blinkTimer_ < 0.0f);
    for (float sign : {-1.0f, 1.0f}) {
        float ex = head.x + sign * 6.8f * s;
        float ey = head.y - 1.5f * s;
        if (closed) {
            ColorF lid = orange ? furDark : ColorF{0.95f, 0.85f, 0.55f, 1.0f};
            canvas.drawLine({ex - 4.0f * s, ey}, {ex + 4.0f * s, ey}, 2.2f * s, lid);
        } else {
            canvas.fillEllipse({ex, ey}, 4.6f * s, 5.2f * s, eyeCol);
            canvas.fillEllipse({ex + 1.0f * s, ey}, 2.0f * s, 3.8f * s, ColorF{0.08f, 0.08f, 0.10f, 1.0f});
            canvas.fillCircle({ex - 1.2f * s, ey - 2.0f * s}, 1.6f * s, ColorF{1, 1, 1, 0.95f});
        }
    }

    // Nose & whiskers
    canvas.fillEllipse({head.x + 1.0f * s, head.y + 4.5f * s}, 2.5f * s, 1.8f * s, pink);
    ColorF whisk{1.0f, 1.0f, 1.0f, 0.55f};
    for (float wy : {-1.0f, 1.0f}) {
        canvas.drawLine({head.x + 11.0f * s, head.y + 4.5f * s + wy * 2.0f * s},
                        {head.x + 22.0f * s, head.y + 4.5f * s + wy * 5.0f * s}, 1.3f * s, whisk);
        canvas.drawLine({head.x - 10.0f * s, head.y + 4.5f * s + wy * 2.0f * s},
                        {head.x - 21.0f * s, head.y + 4.5f * s + wy * 5.0f * s}, 1.3f * s, whisk);
    }

    canvas.popTransform();

    canvas.pushTransform();
    canvas.concatTransform(Mat2D::translate(origin.x, origin.y));
    particles_.render(canvas);
    canvas.popTransform();
}

LayerRequest CatTheme::propLayerRequest() const {
    LayerRequest req{};
    if (!yarnActive_ || yarnAlpha_ <= 0.02f) return req;
    int side = std::max(72, static_cast<int>(std::ceil(84.0f * scale_)));
    req.visible = true;
    req.width = side;
    req.height = side;
    req.screenX = static_cast<int>(std::round(yarnPos_.x - (side * 0.5f) * dpiScale_));
    req.screenY = static_cast<int>(std::round(yarnPos_.y - (side * 0.5f) * dpiScale_));
    req.alpha = static_cast<uint8_t>(clampf(yarnAlpha_, 0.0f, 1.0f) * 255.0f);
    return req;
}

void CatTheme::renderProp(Canvas2D& canvas, float dpiScale) {
    int side = std::max(72, static_cast<int>(std::ceil(84.0f * scale_)));
    float r = 17.0f * scale_;
    Vec2 c{side * 0.5f, side * 0.5f};

    canvas.setTransform(Mat2D::scale(dpiScale, dpiScale));
    canvas.drawLine({c.x - r * 0.8f, c.y + r * 0.4f}, {c.x - r * 1.9f, c.y + r * 0.9f},
                    2.6f * scale_, ColorF{0.95f, 0.72f, 0.22f, 0.9f});

    canvas.pushTransform();
    canvas.concatTransform(Mat2D::translate(c.x, c.y));
    canvas.concatTransform(Mat2D::rotate(yarnSpin_));
    canvas.fillCircle({0, 0}, r + 1.8f * scale_, ColorF{0.55f, 0.34f, 0.06f, 1.0f});
    canvas.fillCircle({0, 0}, r, ColorF{0.98f, 0.78f, 0.26f, 1.0f});
    canvas.strokeEllipse({0, 0}, r * 0.78f, r * 0.42f, 2.0f * scale_, ColorF{0.84f, 0.56f, 0.14f, 0.85f});
    canvas.strokeEllipse({0, 0}, r * 0.40f, r * 0.82f, 2.0f * scale_, ColorF{0.84f, 0.56f, 0.14f, 0.85f});
    canvas.fillEllipse({-r * 0.35f, -r * 0.35f}, r * 0.22f, r * 0.15f, ColorF{1.0f, 0.94f, 0.65f, 0.85f});
    canvas.popTransform();
}

} // namespace ac
