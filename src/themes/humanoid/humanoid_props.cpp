#include "humanoid_props.h"

#include "core/math_utils.h"
#include "core/sdf_rig.h"
#include <cmath>

namespace ac {

namespace {

void drawFourPointStar(Canvas2D& canvas, Vec2 c, float rOuter, float rInner, float rot,
                       ColorF fill, ColorF stroke, float strokeW) {
    Path2D p;
    for (int i = 0; i < 8; ++i) {
        float a = rot + static_cast<float>(i) * (kPi * 0.25f) - kPi * 0.5f;
        float r = (i & 1) ? rInner : rOuter;
        Vec2 pt{c.x + std::cos(a) * r, c.y + std::sin(a) * r};
        if (i == 0) p.moveTo(pt); else p.lineTo(pt);
    }
    p.closePath();
    canvas.fillPath(p, fill);
    if (strokeW > 0.1f) canvas.strokePath(p, strokeW, stroke, true, true);
}

void drawIridescentStar(Canvas2D& canvas, Vec2 c, float rOuter, float rInner, float rot,
                        ColorF ink, float strokeW) {
    Path2D p;
    for (int i = 0; i < 8; ++i) {
        float a = rot + static_cast<float>(i) * (kPi * 0.25f) - kPi * 0.5f;
        float r = (i & 1) ? rInner : rOuter;
        Vec2 pt{c.x + std::cos(a) * r, c.y + std::sin(a) * r};
        if (i == 0) p.moveTo(pt); else p.lineTo(pt);
    }
    p.closePath();
    canvas.fillPathLinear(p, {{c.x - rOuter, c.y - rOuter}, {c.x + rOuter, c.y + rOuter},
                              ColorF::fromHex(0x76ECFF), ColorF::fromHex(0xFF9CE2),
                              true, 0.52f, ColorF::fromHex(0xD592FF)});
    canvas.strokePath(p, strokeW, ink, true, true);
    canvas.fillCircle(c, rInner * 0.45f, ColorF{1.0f, 1.0f, 1.0f, 0.92f});
}

void drawTinyWhaleIcon(Canvas2D& canvas, Vec2 c, float s, ColorF navyCol) {
    Path2D w;
    w.ellipse({c.x - 0.5f * s, c.y + 0.4f * s}, 4.2f * s, 2.7f * s, 0.0f, 0.0f, kTau, 10);
    w.moveTo({c.x + 2.8f * s, c.y + 0.4f * s});
    w.quadTo({c.x + 5.2f * s, c.y - 0.8f * s}, {c.x + 5.0f * s, c.y - 2.6f * s}, 4);
    w.lineTo({c.x + 3.6f * s, c.y - 1.5f * s});
    w.lineTo({c.x + 2.3f * s, c.y - 2.5f * s});
    w.quadTo({c.x + 2.4f * s, c.y - 0.4f * s}, {c.x + 1.8f * s, c.y + 1.6f * s}, 4);
    w.closePath();
    canvas.fillPath(w, navyCol);
    canvas.fillCircle({c.x - 2.4f * s, c.y + 0.1f * s}, 0.72f * s, ColorF{1, 1, 1, 1});
    Path2D sp;
    sp.moveTo({c.x - 1.2f * s, c.y - 2.4f * s});
    sp.quadTo({c.x - 2.4f * s, c.y - 4.0f * s}, {c.x - 3.2f * s, c.y - 3.4f * s}, 4);
    sp.moveTo({c.x - 1.2f * s, c.y - 2.4f * s});
    sp.quadTo({c.x - 0.2f * s, c.y - 4.1f * s}, {c.x + 0.8f * s, c.y - 3.5f * s}, 4);
    canvas.strokePath(sp, 0.80f * s, navyCol, true, true);
}

void drawWafflePeanut(Canvas2D& canvas, Vec2 center, float radius, float rotation,
                      float alpha, bool withHalo) {
    canvas.pushTransform();
    canvas.concatTransform(Mat2D::translate(center.x, center.y));
    canvas.concatTransform(Mat2D::rotate(rotation));

    const float r = radius;
    Path2D shell;
    shell.moveTo({0, -r * 1.10f});
    shell.cubicTo({r * 0.72f, -r * 1.05f}, {r * 0.68f, -r * 0.34f}, {r * 0.40f, 0.0f}, 10);
    shell.cubicTo({r * 0.76f, r * 0.36f}, {r * 0.78f, r * 1.12f}, {0, r * 1.16f}, 10);
    shell.cubicTo({-r * 0.78f, r * 1.12f}, {-r * 0.76f, r * 0.36f}, {-r * 0.40f, 0.0f}, 10);
    shell.cubicTo({-r * 0.68f, -r * 0.34f}, {-r * 0.72f, -r * 1.05f}, {0, -r * 1.10f}, 10);
    shell.closePath();

    if (withHalo) {
        canvas.strokePath(shell, std::max(5.5f, r * 0.34f), stickerWhite(alpha), true, true);
    }

    canvas.fillPathRadial(shell, {{-r * 0.22f, -r * 0.44f}, r * 1.65f,
                                  ColorF::fromHex(0xF6CF8C, alpha), ColorF::fromHex(0xB87E40, alpha)});

    canvas.pushClip(shell);
    ColorF ridgeCol = ColorF::fromHex(0x8D5A2A, 0.36f * alpha);
    for (int i = -3; i <= 3; ++i) {
        float yOff = i * r * 0.26f;
        canvas.drawLine({-r * 0.85f, yOff - r * 0.22f}, {r * 0.85f, yOff + r * 0.22f}, std::max(1.0f, r * 0.06f), ridgeCol);
        canvas.drawLine({-r * 0.85f, yOff + r * 0.22f}, {r * 0.85f, yOff - r * 0.22f}, std::max(1.0f, r * 0.06f), ridgeCol);
    }
    canvas.fillEllipse({-r * 0.22f, -r * 0.56f}, r * 0.16f, r * 0.24f, ColorF{1, 1, 1, 0.34f * alpha});
    canvas.fillEllipse({-r * 0.24f, r * 0.48f}, r * 0.18f, r * 0.28f, ColorF{1, 1, 1, 0.28f * alpha});
    canvas.popClip();

    canvas.strokePath(shell, std::max(1.8f, r * 0.11f), ColorF::fromHex(0x4E3024, alpha), true, true);
    canvas.popTransform();
}

} // namespace

void drawHumanoidProp(Canvas2D& canvas, HumanoidPropKind kind, Vec2 center,
                      float radius, float rotation, ColorF inkColor,
                      float timeSec, float alpha, bool withHalo, bool showSteam) {
    if (kind == HumanoidPropKind::WafflePeanut) {
        drawWafflePeanut(canvas, center, radius, rotation, alpha, withHalo);
        return;
    }

    canvas.pushTransform();
    canvas.concatTransform(Mat2D::translate(center.x, center.y));

    if (kind == HumanoidPropKind::GeminiStar) {
        float rot = std::sin(timeSec * 2.2f) * 0.20f;
        if (withHalo) {
            drawFourPointStar(canvas, {0, 0}, radius * 1.18f, radius * 0.44f, rot,
                              stickerWhite(alpha), stickerWhite(alpha), 10.0f);
        }
        drawIridescentStar(canvas, {0, 0}, radius, radius * 0.35f, rot, inkColor.withAlpha(alpha), 2.0f);
        const uint32_t gCols[4] = {0x4285F4, 0xEA4335, 0xFBBC05, 0x34A853};
        for (int i = 0; i < 4; ++i) {
            float ang = timeSec * 1.8f + i * (kTau * 0.25f);
            Vec2 sp{std::cos(ang) * radius * 0.96f, std::sin(ang) * radius * 0.72f};
            if (withHalo) canvas.fillCircle(sp, radius * 0.22f, stickerWhite(alpha));
            canvas.fillCircle(sp, radius * 0.13f, ColorF::fromHex(gCols[i], alpha));
        }
    } else if (kind == HumanoidPropKind::ClaudeCrab) {
        float r = radius;
        Path2D body;
        body.addRoundedRect({-r * 0.88f, -r * 0.56f, r * 0.88f, r * 0.38f}, r * 0.18f);
        Path2D legs;
        const float legX[4] = {-0.62f, -0.22f, 0.22f, 0.62f};
        for (int i = 0; i < 4; ++i) {
            float lift = ((i + static_cast<int>(timeSec * 5.0f)) % 2 == 0) ? 0.0f : (r * 0.06f);
            legs.addRoundedRect({(legX[i] - 0.11f) * r, r * 0.30f,
                                 (legX[i] + 0.11f) * r, r * 0.76f - lift}, r * 0.08f);
        }
        Path2D claws;
        claws.addRoundedRect({-r * 1.15f, -r * 0.24f, -r * 0.78f, r * 0.10f}, r * 0.09f);
        claws.addRoundedRect({r * 0.78f, -r * 0.24f, r * 1.15f, r * 0.10f}, r * 0.09f);

        if (withHalo) {
            canvas.strokePath(legs, 8.8f, stickerWhite(alpha), true, true);
            canvas.strokePath(claws, 8.8f, stickerWhite(alpha), true, true);
            canvas.strokePath(body, 9.2f, stickerWhite(alpha), true, true);
        }
        canvas.fillPath(legs, ColorF::fromHex(0xD26945, alpha));
        canvas.strokePath(legs, 1.65f, inkColor.withAlpha(alpha), true, true);
        canvas.fillPath(claws, ColorF::fromHex(0xE07A54, alpha));
        canvas.strokePath(claws, 1.65f, inkColor.withAlpha(alpha), true, true);
        canvas.fillPathLinear(body, {{0, -r * 0.56f}, {0, r * 0.38f},
                                     ColorF::fromHex(0xF08B64, alpha), ColorF::fromHex(0xD26842, alpha)});
        canvas.strokePath(body, 1.9f, inkColor.withAlpha(alpha), true, true);
        canvas.fillRoundedRect({-r * 0.44f, -r * 0.26f, -r * 0.22f, r * 0.06f}, 1.0f, 1.0f, ColorF::fromHex(0x281B17, alpha));
        canvas.fillRoundedRect({r * 0.22f, -r * 0.26f, r * 0.44f, r * 0.06f}, 1.0f, 1.0f, ColorF::fromHex(0x281B17, alpha));
    } else if (kind == HumanoidPropKind::CodexBadge) {
        float r = radius;
        Path2D box;
        box.addRoundedRect({-r * 0.88f, -r * 0.68f, r * 0.88f, r * 0.68f}, r * 0.20f);
        if (withHalo) canvas.strokePath(box, 11.2f, stickerWhite(alpha), true, true);
        canvas.fillPathLinear(box, {{0, -r * 0.68f}, {0, r * 0.68f},
                                    ColorF::fromHex(0x1E2A38, alpha), ColorF::fromHex(0x111722, alpha)});
        canvas.strokePath(box, 2.2f, ColorF::fromHex(0x47F5B8, alpha), true, true);
        Path2D code;
        code.moveTo({-r * 0.28f, -r * 0.26f}); code.lineTo({-r * 0.56f, 0.0f}); code.lineTo({-r * 0.28f, r * 0.26f});
        code.moveTo({r * 0.14f, -r * 0.30f});  code.lineTo({-r * 0.14f, r * 0.30f});
        code.moveTo({r * 0.28f, -r * 0.26f});  code.lineTo({r * 0.56f, 0.0f});  code.lineTo({r * 0.28f, r * 0.26f});
        canvas.strokePath(code, std::max(1.8f, r * 0.14f), ColorF::fromHex(0x47F5B8, alpha), true, true);
    } else {
        float r = radius;
        Path2D rice;
        rice.moveTo({-r * 0.80f, -r * 0.08f});
        rice.cubicTo({-r * 0.64f, -r * 0.82f}, {r * 0.64f, -r * 0.82f}, {r * 0.80f, -r * 0.08f}, 12);
        rice.closePath();

        Path2D basin;
        basin.moveTo({-r * 0.96f, -r * 0.08f});
        basin.lineTo({r * 0.96f, -r * 0.08f});
        basin.cubicTo({r * 0.86f, r * 0.74f}, {-r * 0.86f, r * 0.74f}, {-r * 0.96f, -r * 0.08f}, 14);
        basin.closePath();

        Path2D rim;
        rim.addRoundedRect({-r * 1.04f, -r * 0.17f, r * 1.04f, r * 0.04f}, r * 0.09f);

        Path2D chop1, chop2;
        chop1.moveTo({r * 0.05f, -r * 0.35f}); chop1.lineTo({r * 0.90f, -r * 0.90f});
        chop2.moveTo({r * 0.16f, -r * 0.24f}); chop2.lineTo({r * 1.04f, -r * 0.72f});

        Path2D steam;
        for (float sx : {-0.34f, 0.04f}) {
            float ph = std::sin(timeSec * 3.5f + sx * 8.0f) * r * 0.08f;
            steam.moveTo({sx * r, -r * 0.82f});
            steam.quadTo({sx * r + ph, -r * 1.05f}, {sx * r - ph * 0.5f, -r * 1.24f}, 6);
        }

        if (withHalo) {
            if (showSteam) canvas.strokePath(steam, 6.2f, stickerWhite(alpha), true, true);
            canvas.strokePath(chop1, 8.0f, stickerWhite(alpha), true, true);
            canvas.strokePath(chop2, 8.0f, stickerWhite(alpha), true, true);
            canvas.strokePath(rice, 8.6f, stickerWhite(alpha), true, true);
            canvas.strokePath(basin, 9.0f, stickerWhite(alpha), true, true);
            canvas.strokePath(rim, 8.8f, stickerWhite(alpha), true, true);
        }

        if (showSteam) canvas.strokePath(steam, 2.1f, ColorF::fromHex(0x94B0CE, alpha * 0.85f), true, true);
        canvas.strokePath(chop1, 3.8f, ColorF::fromHex(0x4D3422, alpha), true, true);
        canvas.strokePath(chop1, 2.0f, ColorF::fromHex(0xCFA06A, alpha), true, true);
        canvas.strokePath(chop2, 3.8f, ColorF::fromHex(0x4D3422, alpha), true, true);
        canvas.strokePath(chop2, 2.0f, ColorF::fromHex(0xCFA06A, alpha), true, true);

        canvas.fillPathLinear(rice, {{0, -r * 0.75f}, {0, -r * 0.05f},
                                     ColorF::fromHex(0xFFFFFF, alpha), ColorF::fromHex(0xE8EEF5, alpha)});
        canvas.strokePath(rice, 1.7f, inkColor.withAlpha(alpha), true, true);

        canvas.fillPathLinear(basin, {{-r * 0.85f, 0}, {r * 0.85f, r * 0.55f},
                                      ColorF::fromHex(0xF0F5FC, alpha), ColorF::fromHex(0x6C7B94, alpha),
                                      true, 0.44f, ColorF::fromHex(0xB4C2D6, alpha)});
        canvas.pushClip(basin);
        Path2D sheen;
        sheen.moveTo({-r * 0.46f, -r * 0.05f});
        sheen.lineTo({-r * 0.14f, -r * 0.05f});
        sheen.lineTo({-r * 0.28f, r * 0.65f});
        sheen.lineTo({-r * 0.58f, r * 0.65f});
        sheen.closePath();
        canvas.fillPath(sheen, ColorF{1, 1, 1, 0.55f * alpha});
        canvas.popClip();
        canvas.strokePath(basin, 1.85f, ColorF::fromHex(0x2B3445, alpha), true, true);
        canvas.fillPathLinear(rim, {{0, -r * 0.16f}, {0, r * 0.04f},
                                    ColorF::fromHex(0xE6ECF4, alpha), ColorF::fromHex(0x8290A6, alpha)});
        canvas.strokePath(rim, 1.70f, ColorF::fromHex(0x2B3445, alpha), true, true);
        drawTinyWhaleIcon(canvas, {r * 0.08f, r * 0.30f}, r * 0.068f, ColorF::fromHex(0x293D78, alpha));
    }

    canvas.popTransform();
}

} // namespace ac
