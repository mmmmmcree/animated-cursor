#include "toothless_theme.h"

#include <algorithm>
#include <cmath>

namespace ac {

ThemeMetadata ToothlessTheme::metadata() const {
    ThemeMetadata m;
    m.id = "toothless";
    m.displayName = "无牙仔 · 夜煞";
    m.description = "猫系小飞龙：5 段柔性龙尾与标志性红义尾翼、蝙蝠翼展翅飞行、圆瞳/竖瞳切换、电浆吐息与无牙仔名场面跳舞";
    m.variants = {
        ThemeVariantInfo{"夜煞 · 无牙仔 (红尾翼)"},
        ThemeVariantInfo{"光煞 · 白夜煞"}
    };
    m.accentColor = ColorF::fromHex(0x5BE36A);
    m.supportsCornerStripToggle = false;
    return m;
}

bool ToothlessTheme::initialize(const ThemeRuntimeOptions& opts) {
    variantIndex_ = std::clamp(opts.variantIndex, 0, 1);
    scale_ = clampf(opts.scale, 0.4f, 2.5f);
    offset_ = opts.offset;
    return true;
}

void ToothlessTheme::setVariant(int index) {
    variantIndex_ = std::clamp(index, 0, 1);
    squashSpring_.impulse(-3.8f);
    wingSpreadSpring_.impulse(6.0f);
}

void ToothlessTheme::setScale(float scale) {
    scale_ = clampf(scale, 0.4f, 2.5f);
}

void ToothlessTheme::onMonitorChanged(const RectI& area, float dpiScale, Vec2 cursorPos) {
    monitorRect_ = area;
    dpiScale_ = std::max(0.5f, dpiScale);
    cursorPos_ = cursorPos;
    posSpring_.reset(cursorPos + offset_ * (scale_ * dpiScale_));
    initializedPos_ = true;
}

void ToothlessTheme::update(const InputSnapshot& input, double dt) {
    animTime_ += static_cast<float>(dt);
    dpiScale_ = std::max(0.5f, input.dpiScale);
    monitorRect_ = input.monitorRect;
    cursorPos_ = input.cursorPos;

    const float s = scale_ * dpiScale_;
    if (!initializedPos_) {
        posSpring_.reset(input.cursorPos + offset_ * s);
        initializedPos_ = true;
    }

    Vec2 effOff = offset_ * s;
    if (cursorPos_.x + effOff.x > monitorRect_.right - 76.0f * s) effOff.x = -std::abs(effOff.x);
    if (cursorPos_.y + effOff.y > monitorRect_.bottom - 28.0f * s) effOff.y = -std::abs(effOff.y) * 0.62f;
    Vec2 target = input.cursorPos + (input.dragging ? effOff * 0.72f : effOff);
    target.x = clampf(target.x, monitorRect_.left + 58.0f * s, monitorRect_.right - 58.0f * s);
    target.y = clampf(target.y, monitorRect_.top + 80.0f * s, monitorRect_.bottom - 26.0f * s);

    posSpring_.setParams(input.dragging ? 370.0f : 205.0f, input.dragging ? 27.0f : 19.0f);
    Vec2 pos = posSpring_.step(target, dt);
    Vec2 vel = posSpring_.velocity();
    speed_ = length2(vel);

    Vec2 toCursor = cursorPos_ - (pos + Vec2{0, -32.0f * s});
    float dlen = length2(toCursor);
    Vec2 desiredLook = (dlen > 4.0f) ? (toCursor / dlen) : Vec2{0, 0};
    lookDir_ = lerp2(lookDir_, desiredLook, expSmoothing(14.0f, dt));

    if (vel.x > 120.0f * dpiScale_) facing_ = 1.0f;
    else if (vel.x < -120.0f * dpiScale_) facing_ = -1.0f;
    else if (std::abs(toCursor.x) > 36.0f * s) facing_ = (toCursor.x >= 0.0f) ? 1.0f : -1.0f;
    flipX_ = lerpf(flipX_, facing_, expSmoothing(16.0f, dt));

    if (speed_ > 35.0f * dpiScale_) {
        stridePhase_ = std::fmod(stridePhase_ + static_cast<float>(dt) * clampf(speed_ / (68.0f * dpiScale_), 4.0f, 15.0f), kTau);
    }

    blinkTimer_ -= static_cast<float>(dt);
    if (blinkTimer_ < -0.14f) blinkTimer_ = 2.8f + std::fmod(animTime_ * 1.5f, 2.5f);

    // Signature dragon interactions!
    if (input.leftClicked) {
        activeAction_ = DragonState::PouncePlasma;
        actionStart_ = input.time;
        actionUntil_ = input.time + 0.56;
        squashSpring_.impulse(-4.6f);
        wingSpreadSpring_.impulse(4.0f);
        Vec2 mouthOrigin{26.0f * scale_ * flipX_, -34.0f * scale_};
        particles_.burstPlasma(mouthOrigin, desiredLook, 10, 145.0f * scale_, 6.0f * scale_);
        particles_.spawnClickRing({0.0f, -20.0f * scale_}, 14.0f * scale_, 48.0f * scale_, ColorF::fromHex(0xA46BFF, 0.72f));
    } else if (input.rightClicked) {
        // Viral Toothless Dance!!
        activeAction_ = DragonState::Dance;
        actionStart_ = input.time;
        actionUntil_ = input.time + 1.65;
        squashSpring_.impulse(4.0f);
        particles_.spawnMusicNote({24.0f * scale_, -62.0f * scale_}, {20.0f * scale_, -42.0f * scale_}, 11.0f * scale_, ColorF::fromHex(0x5BE36A));
    } else if (input.middleClicked) {
        activeAction_ = DragonState::PouncePlasma;
        actionStart_ = input.time;
        actionUntil_ = input.time + 0.44;
        squashSpring_.impulse(-4.2f);
        particles_.burstSparkles({16.0f * scale_, -42.0f * scale_}, 6, 85.0f * scale_, 7.0f * scale_, ColorF::fromHex(0x63E6FF));
    }
    if (input.wheelDelta != 0) {
        activeAction_ = DragonState::BarrelRoll;
        actionStart_ = input.time;
        actionUntil_ = input.time + 0.60;
        squashSpring_.impulse(4.2f);
    }
    if (input.shakeTriggered) {
        activeAction_ = DragonState::Dizzy;
        actionStart_ = input.time;
        actionUntil_ = input.time + 1.55;
        particles_.spawnSmokePuff({20.0f * scale_, -36.0f * scale_}, {28.0f * scale_, -34.0f * scale_}, 6.5f * scale_, ColorF{0.58f, 0.56f, 0.70f, 0.75f});
    }

    if (input.dragging) state_ = DragonState::DragOrb;
    else if (input.time < actionUntil_) state_ = activeAction_;
    else if (input.quietSeconds >= 4.8) state_ = DragonState::Sleep;
    else if (input.quietSeconds >= 2.0) state_ = DragonState::Sit;
    else if (speed_ > 340.0f * dpiScale_) state_ = DragonState::FlySprint;
    else if (speed_ > 35.0f * dpiScale_) state_ = DragonState::Walk;
    else state_ = DragonState::Idle;

    // Articulated wing spread & flapping!
    float wingTarget = 0.0f;
    if (state_ == DragonState::FlySprint || state_ == DragonState::DragOrb || state_ == DragonState::BarrelRoll) wingTarget = 1.0f;
    else if (state_ == DragonState::Dance || state_ == DragonState::Dizzy) wingTarget = 0.82f;
    else if (state_ == DragonState::PouncePlasma) wingTarget = 0.55f;
    wingSpreadSpring_.step(wingTarget, dt);

    if (wingSpreadSpring_.value > 0.15f) {
        float flapRate = (state_ == DragonState::Dance) ? 14.0f : (state_ == DragonState::FlySprint ? 16.0f : 9.0f);
        wingFlapPhase_ = std::fmod(wingFlapPhase_ + static_cast<float>(dt) * flapRate, kTau);
    }

    // Dynamic ear-flaps & cat-dragon pupils!
    float earTarget = 0.0f; // 0=relaxed alert, +1=perked forward, -1=sleek swept back
    if (state_ == DragonState::FlySprint || state_ == DragonState::PouncePlasma) earTarget = -0.85f;
    else if (state_ == DragonState::Dance) earTarget = 0.7f;
    else if (state_ == DragonState::Sleep) earTarget = -0.45f;
    earPerkSpring_.step(earTarget, dt);

    float slitTarget = (state_ == DragonState::PouncePlasma || state_ == DragonState::DragOrb) ? 1.0f : 0.0f;
    pupilSlitSpring_.step(slitTarget, dt);

    // 5-segment sinuous spring tail chain!
    float baseWag = std::sin(animTime_ * (speed_ > 80.0f ? 7.5f : (state_ == DragonState::Dance ? 12.0f : 2.8f))) * 0.6f;
    tailWagSpring_.step(baseWag, dt);
    tailChain_[0] = tailWagSpring_.value;
    float follow = expSmoothing(11.0f, dt);
    for (size_t i = 1; i < tailChain_.size(); ++i) {
        tailChain_[i] = lerpf(tailChain_[i], tailChain_[i - 1], follow);
    }

    if (state_ == DragonState::BarrelRoll) {
        float u = clampf(static_cast<float>((input.time - actionStart_) / 0.60), 0.0f, 1.0f);
        rollAngle_ = smoothstep(0.0f, 1.0f, u) * kTau;
    } else {
        rollAngle_ = 0.0f;
    }

    if (state_ == DragonState::Dance && input.time >= nextDanceNote_) {
        float sideSign = (std::sin(animTime_ * 8.0f) >= 0.0f) ? 1.0f : -1.0f;
        particles_.spawnMusicNote({sideSign * 26.0f * scale_, -62.0f * scale_},
                                  {sideSign * 18.0f * scale_, -40.0f * scale_},
                                  10.5f * scale_,
                                  variantIndex_ == 0 ? ColorF::fromHex(0x5BE36A) : ColorF::fromHex(0x63E6FF));
        nextDanceNote_ = input.time + 0.38;
    }

    if (state_ == DragonState::Sleep && input.time >= nextSleepParticle_) {
        particles_.spawnSleepZ({22.0f * scale_, -46.0f * scale_}, 11.5f * scale_,
                               variantIndex_ == 0 ? ColorF::fromHex(0x5BE36A, 0.9f) : ColorF::fromHex(0x8FE3FF, 0.9f));
        particles_.spawnSmokePuff({24.0f * scale_, -30.0f * scale_}, {20.0f * scale_, -22.0f * scale_},
                                  4.8f * scale_, ColorF{0.58f, 0.56f, 0.72f, 0.55f});
        nextSleepParticle_ = input.time + 1.05;
    }

    squashSpring_.step(1.0f, dt);

    // Independent Violet-Blue Plasma Orb prop!
    if (input.dragging) {
        orbActive_ = true;
        orbDragging_ = true;
        Vec2 prev = orbPos_;
        orbPos_ = input.cursorPos;
        if (length2(prev) > 0.0f) {
            Vec2 iv = (orbPos_ - prev) / std::max(0.004f, static_cast<float>(dt));
            orbVel_ = lerp2(orbVel_, iv, 0.38f);
            orbVel_.x = clampf(orbVel_.x, -1200.0f * dpiScale_, 1200.0f * dpiScale_);
            orbVel_.y = clampf(orbVel_.y, -1200.0f * dpiScale_, 1200.0f * dpiScale_);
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
            orbVel_ *= std::exp(-3.4f * fdt);
            orbPos_ += orbVel_ * fdt;
            orbAlpha_ = 1.0f - smoothstep(0.38f, 0.85f, static_cast<float>(elapsed));
        }
    }

    particles_.update(dt);
}

double ToothlessTheme::recommendedHz(int maxFps) const {
    if (orbActive_ || particles_.hasAlive() || speed_ > 25.0f * dpiScale_ ||
        state_ == DragonState::PouncePlasma || state_ == DragonState::Dance ||
        state_ == DragonState::BarrelRoll || state_ == DragonState::Dizzy) {
        return static_cast<double>(maxFps);
    }
    if (state_ == DragonState::Sleep) return 18.0;
    return std::min(maxFps, 45);
}

LayerRequest ToothlessTheme::characterLayerRequest() const {
    LayerRequest req{};
    req.visible = initializedPos_;
    int side = std::max(180, static_cast<int>(std::ceil(220.0f * scale_)));
    req.width = side;
    req.height = side;
    Vec2 p = posSpring_.position();
    req.screenX = static_cast<int>(std::round(p.x - (side * 0.5f) * dpiScale_));
    req.screenY = static_cast<int>(std::round(p.y - (side * 0.72f) * dpiScale_));
    req.alpha = 255;
    return req;
}

void ToothlessTheme::renderCharacter(Canvas2D& canvas, float dpiScale) {
    int side = std::max(180, static_cast<int>(std::ceil(220.0f * scale_)));
    const float s = scale_;
    const Vec2 origin{side * 0.5f, side * 0.72f};

    const bool lightFury = (variantIndex_ == 1);
    const ColorF body = lightFury ? ColorF{0.94f, 0.96f, 0.99f, 1.0f} : ColorF{0.11f, 0.12f, 0.16f, 1.0f};
    const ColorF outline = lightFury ? ColorF{0.58f, 0.66f, 0.80f, 1.0f} : ColorF{0.05f, 0.05f, 0.08f, 1.0f};
    const ColorF sheen = lightFury ? ColorF{1.0f, 1.0f, 1.0f, 0.92f} : ColorF{0.23f, 0.25f, 0.34f, 1.0f};
    const ColorF wingMem = lightFury ? ColorF{0.84f, 0.90f, 0.98f, 0.95f} : ColorF{0.15f, 0.16f, 0.22f, 0.96f};
    const ColorF eyeCol = lightFury ? ColorF{0.29f, 0.82f, 1.0f, 1.0f} : ColorF{0.35f, 0.90f, 0.42f, 1.0f};
    const ColorF redFin = lightFury ? body : ColorF{0.86f, 0.22f, 0.24f, 1.0f};

    canvas.setTransform(Mat2D::scale(dpiScale, dpiScale));
    float wingSpread = wingSpreadSpring_.value;
    float hoverLift = (wingSpread > 0.2f && state_ != DragonState::Dance)
        ? (std::sin(wingFlapPhase_) * 4.5f + 6.0f * wingSpread) * s
        : 0.0f;

    // Ground shadow
    canvas.fillEllipse({origin.x, origin.y + 5.0f * s},
                       34.0f * s * (1.0f - clampf(hoverLift / (40.0f * s + 1.0f), 0.0f, 0.3f)),
                       8.5f * s, ColorF{0.06f, 0.06f, 0.12f, 0.26f});

    float sy = squashSpring_.value;
    float sx = (sy > 0.3f) ? (1.0f / std::sqrt(sy)) : 1.0f;
    float bob = (state_ == DragonState::Dance)
        ? -std::abs(std::sin(animTime_ * 12.0f)) * 9.0f * s
        : (state_ == DragonState::Walk || state_ == DragonState::FlySprint)
            ? -std::abs(std::sin(stridePhase_)) * 5.5f * s
            : std::sin(animTime_ * 2.5f) * 1.4f * s;
    float danceSway = (state_ == DragonState::Dance) ? std::sin(animTime_ * 10.5f) * 0.22f : 0.0f;
    float crouch = (state_ == DragonState::Sleep) ? 0.62f : 1.0f;

    canvas.pushTransform();
    canvas.concatTransform(Mat2D::translate(origin.x, origin.y + bob - hoverLift));
    canvas.concatTransform(Mat2D::translate(0.0f, -24.0f * s));
    canvas.concatTransform(Mat2D::rotate(rollAngle_ + danceSway));
    canvas.concatTransform(Mat2D::translate(0.0f, 24.0f * s));
    canvas.concatTransform(Mat2D::scale(sx * flipX_, sy * crouch));

    // 1. Sinuous 5-segment tail + dual tail fins (iconic RED prosthetic left fin on Toothless!)
    Vec2 tailPts[5];
    tailPts[0] = {-18.0f * s, -15.0f * s};
    for (int i = 1; i < 5; ++i) {
        float t = static_cast<float>(i);
        tailPts[i] = {
            (-18.0f - t * 11.5f) * s,
            (-15.0f - t * 4.2f + tailChain_[i] * 14.0f * (t / 4.0f)) * s
        };
    }
    for (int i = 0; i < 4; ++i) {
        float w = (8.8f - i * 1.3f) * s;
        canvas.drawLine(tailPts[i], tailPts[i + 1], w + 2.6f * s, outline);
        canvas.drawLine(tailPts[i], tailPts[i + 1], w, body);
    }
    // Tail fins at tip (left prosthetic red fin!)
    Vec2 tip = tailPts[4];
    float finSpread = (0.72f + 0.45f * wingSpread) * s;
    const Vec2 leftFin[4] = {
        {tip.x + 4.0f * s, tip.y},
        {tip.x - 10.0f * s, tip.y - 12.0f * finSpread},
        {tip.x - 20.0f * s, tip.y - 5.0f * finSpread},
        {tip.x - 6.0f * s, tip.y + 1.0f * s}
    };
    const Vec2 rightFin[4] = {
        {tip.x + 4.0f * s, tip.y},
        {tip.x - 10.0f * s, tip.y + 11.0f * finSpread},
        {tip.x - 19.0f * s, tip.y + 4.0f * finSpread},
        {tip.x - 6.0f * s, tip.y - 1.0f * s}
    };
    canvas.fillPolygon(rightFin, 4, body);
    canvas.strokePolygon(rightFin, 4, 1.8f * s, outline, true);
    canvas.fillPolygon(leftFin, 4, redFin);
    canvas.strokePolygon(leftFin, 4, 1.8f * s, outline, true);
    if (!lightFury) {
        // White painted Viking tail emblem stripe!
        canvas.drawLine({tip.x - 7.0f * s, tip.y - 6.5f * finSpread},
                        {tip.x - 13.0f * s, tip.y - 3.5f * finSpread}, 1.8f * s, ColorF{0.96f, 0.90f, 0.86f, 0.9f});
    }

    // 2. Articulated Scalloped Bat-Like Dragon Wings!
    float flap = (wingSpread > 0.1f) ? std::sin(wingFlapPhase_) * 0.42f * wingSpread : 0.0f;
    for (float sideW : {-1.0f, 1.0f}) {
        canvas.pushTransform();
        canvas.concatTransform(Mat2D::translate(sideW * 4.0f * s - 4.0f * s, -26.0f * s));
        canvas.concatTransform(Mat2D::rotate(sideW * (0.28f - wingSpread * 0.92f + flap)));
        float span = (18.0f + 34.0f * wingSpread) * s;
        float liftY = (-10.0f - 28.0f * wingSpread) * s;
        const Vec2 wing[5] = {
            {0.0f, 0.0f},
            {sideW * span * 0.52f, liftY * 1.15f},
            {sideW * span, liftY * 0.55f},
            {sideW * span * 0.65f, liftY * 0.05f + 4.0f * s},
            {sideW * span * 0.28f, 6.0f * s}
        };
        canvas.fillPolygon(wing, 5, wingMem);
        canvas.strokePolygon(wing, 5, 2.2f * s, outline, true);
        // Inner wing bone ribs
        canvas.drawLine({0, 0}, wing[1], 2.0f * s, sheen);
        canvas.drawLine({0, 0}, wing[2], 1.6f * s, sheen);
        canvas.popTransform();
    }

    // 3. Cute stepping feline-dragon legs & paws
    float step = (state_ == DragonState::Walk || state_ == DragonState::FlySprint) ? std::sin(stridePhase_) * 6.5f * s : 0.0f;
    float dancePaw = (state_ == DragonState::Dance) ? std::sin(animTime_ * 14.0f) * 8.0f * s : 0.0f;
    canvas.fillEllipse({-12.0f * s - step, -4.5f * s}, 8.0f * s, 5.5f * s, outline);
    canvas.fillEllipse({-12.0f * s - step, -4.5f * s}, 6.6f * s, 4.4f * s, body);
    canvas.fillEllipse({12.0f * s + step, -4.5f * s}, 8.0f * s, 5.5f * s, outline);
    canvas.fillEllipse({12.0f * s + step, -4.5f * s}, 6.6f * s, 4.4f * s, body);

    // 4. Sleek plump dragon body
    canvas.fillEllipse({-1.0f * s, -19.0f * s}, 24.5f * s, 16.5f * s, outline);
    canvas.fillEllipse({-1.0f * s, -19.0f * s}, 22.0f * s, 14.4f * s, body);
    canvas.fillEllipse({4.0f * s, -15.0f * s}, 13.0f * s, 8.8f * s, sheen);

    // Front animated paws (flailing happily in Toothless Dance!)
    canvas.fillEllipse({14.0f * s - step, -5.0f * s - std::abs(dancePaw)}, 6.8f * s, 4.8f * s, body);
    canvas.fillEllipse({22.0f * s + step, -5.0f * s - std::abs(dancePaw) * 0.6f}, 6.8f * s, 4.8f * s, body);

    // 5. Night Fury Head + 2 Top Ear-Flaps + 2 Cheek Ear-Nubs!
    const Vec2 head{13.0f * s, -35.0f * s};
    float earRot = earPerkSpring_.value * 0.35f;
    for (float sign : {-1.0f, 1.0f}) {
        // Large primary ear-flap
        canvas.pushTransform();
        canvas.concatTransform(Mat2D::translate(head.x + sign * 8.0f * s, head.y - 11.0f * s));
        canvas.concatTransform(Mat2D::rotate(sign * (0.28f - earRot)));
        const Vec2 ear[3] = {{-5.0f * s, 2.0f * s}, {sign * 10.0f * s, -22.0f * s}, {6.0f * s, 2.0f * s}};
        canvas.fillPolygon(ear, 3, body);
        canvas.strokePolygon(ear, 3, 2.0f * s, outline, true);
        canvas.popTransform();
        // Smaller side cheek ear-nub
        canvas.fillEllipse({head.x + sign * 19.0f * s, head.y - 1.5f * s}, 7.0f * s, 3.6f * s, outline);
        canvas.fillEllipse({head.x + sign * 18.5f * s, head.y - 1.5f * s}, 5.6f * s, 2.6f * s, body);
    }

    canvas.fillEllipse(head, 22.0f * s, 16.5f * s, outline);
    canvas.fillEllipse(head, 19.8f * s, 14.6f * s, body);
    canvas.fillEllipse({head.x - 4.0f * s, head.y - 7.5f * s}, 9.5f * s, 3.8f * s, sheen.withAlpha(0.55f));

    // Glowing emerald/aqua cat-dragon eyes with dynamic round <-> vertical-slit pupils!
    bool closed = (state_ == DragonState::Sleep) || (blinkTimer_ < 0.0f && state_ != DragonState::PouncePlasma);
    float slit = clampf(pupilSlitSpring_.value, 0.0f, 1.0f);
    Vec2 look = lookDir_ * (2.2f * s);
    for (float sign : {-1.0f, 1.0f}) {
        float ex = head.x + sign * 8.2f * s;
        float ey = head.y - 1.2f * s;
        if (closed) {
            canvas.drawCubicBezier(
                {ex - 4.5f * s, ey}, {ex - 1.5f * s, ey + 3.0f * s},
                {ex + 1.5f * s, ey + 3.0f * s}, {ex + 4.5f * s, ey},
                2.2f * s, eyeCol, 8);
        } else {
            canvas.fillEllipse({ex, ey}, 6.2f * s, 5.8f * s, eyeCol);
            float pupilRx = lerpf(4.2f, 1.5f, slit) * s;
            float pupilRy = lerpf(4.4f, 5.0f, slit) * s;
            canvas.fillEllipse({ex + look.x, ey + look.y * 0.6f}, pupilRx, pupilRy, ColorF{0.05f, 0.05f, 0.08f, 1.0f});
            canvas.fillCircle({ex + look.x - 1.8f * s, ey + look.y * 0.6f - 2.0f * s}, 1.9f * s, ColorF{1, 1, 1, 0.96f});
            canvas.fillCircle({ex + look.x + 1.6f * s, ey + look.y * 0.6f + 1.5f * s}, 0.9f * s, ColorF{1, 1, 1, 0.85f});
        }
    }

    // Wide toothless gummy smile / charging plasma glow!
    if (state_ == DragonState::PouncePlasma || state_ == DragonState::DragOrb) {
        canvas.fillEllipse({head.x + 1.5f * s, head.y + 6.8f * s}, 7.0f * s, 3.8f * s, ColorF{0.64f, 0.42f, 1.0f, 0.95f});
        canvas.fillEllipse({head.x + 1.5f * s, head.y + 6.8f * s}, 4.0f * s, 2.2f * s, ColorF{0.82f, 0.96f, 1.0f, 1.0f});
    } else if (state_ == DragonState::Dance) {
        canvas.fillEllipse({head.x + 1.0f * s, head.y + 6.8f * s}, 6.8f * s, 3.4f * s, ColorF{0.86f, 0.42f, 0.50f, 0.95f});
    } else {
        canvas.drawCubicBezier(
            {head.x - 6.5f * s, head.y + 5.8f * s},
            {head.x - 1.5f * s, head.y + 8.8f * s},
            {head.x + 3.5f * s, head.y + 8.8f * s},
            {head.x + 8.5f * s, head.y + 5.8f * s},
            1.6f * s, lightFury ? outline : sheen, 8);
    }

    // Orbiting dizzy stars when shaken
    if (state_ == DragonState::Dizzy) {
        for (int i = 0; i < 3; ++i) {
            float ang = animTime_ * 6.5f + i * (kTau / 3.0f);
            canvas.fillCircle({head.x + std::cos(ang) * 24.0f * s, head.y - 26.0f * s + std::sin(ang) * 6.0f * s},
                              3.8f * s, ColorF{1.0f, 0.88f, 0.30f, 0.95f});
        }
    }

    canvas.popTransform();

    canvas.pushTransform();
    canvas.concatTransform(Mat2D::translate(origin.x, origin.y));
    particles_.render(canvas);
    canvas.popTransform();
}

LayerRequest ToothlessTheme::propLayerRequest() const {
    LayerRequest req{};
    if (!orbActive_ || orbAlpha_ <= 0.02f) return req;
    int side = std::max(76, static_cast<int>(std::ceil(88.0f * scale_)));
    req.visible = true;
    req.width = side;
    req.height = side;
    req.screenX = static_cast<int>(std::round(orbPos_.x - (side * 0.5f) * dpiScale_));
    req.screenY = static_cast<int>(std::round(orbPos_.y - (side * 0.5f) * dpiScale_));
    req.alpha = static_cast<uint8_t>(clampf(orbAlpha_, 0.0f, 1.0f) * 255.0f);
    return req;
}

void ToothlessTheme::renderProp(Canvas2D& canvas, float dpiScale) {
    int side = std::max(76, static_cast<int>(std::ceil(88.0f * scale_)));
    float pulse = 1.0f + 0.14f * std::sin(animTime_ * 18.0f);
    float r = 16.0f * scale_ * pulse;
    Vec2 c{side * 0.5f, side * 0.5f};

    canvas.setTransform(Mat2D::scale(dpiScale, dpiScale));
    canvas.fillCircle(c, r * 1.95f, ColorF{0.58f, 0.25f, 1.0f, 0.22f});
    canvas.fillCircle(c, r * 1.38f, ColorF{0.68f, 0.40f, 1.0f, 0.48f});
    canvas.strokeCircle(c, r * 1.12f, 2.2f * scale_, ColorF{0.48f, 0.90f, 1.0f, 0.85f});
    canvas.fillCircle(c, r * 0.82f, ColorF{0.82f, 0.95f, 1.0f, 0.98f});
    canvas.fillCircle(c, r * 0.42f, ColorF{1.0f, 1.0f, 1.0f, 1.0f});
}

} // namespace ac
