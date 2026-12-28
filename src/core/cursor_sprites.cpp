#include "cursor_sprites.h"

#include "canvas2d.h"
#include "math_utils.h"
#include <algorithm>
#include <cmath>

namespace ac {

namespace {

const ColorF kSticker = ColorF::fromHex(0xF6F6F3);
const ColorF kDropHalo{0.08f, 0.07f, 0.11f, 0.28f}; // Soft dual-background edge readability!
const ColorF kHairInk = ColorF::fromHex(0x201D28, 0.88f);
const ColorF kNoRose = ColorF::fromHex(0xF2566B);
const ColorF kWhite{1.0f, 1.0f, 1.0f, 1.0f};

void addArcPolyline(Path2D& path, Vec2 center, float r, float a0, float a1, int segs) {
    for (int i = 0; i <= segs; ++i) {
        float u = static_cast<float>(i) / static_cast<float>(segs);
        float a = lerpf(a0, a1, u);
        Vec2 p{center.x + std::cos(a) * r, center.y + std::sin(a) * r};
        if (i == 0) path.moveTo(p);
        else path.lineTo(p);
    }
}

void strokeDual(Canvas2D& c, const Path2D& path, float coreW, float s, bool isDotMode, ColorF coreCol) {
    if (isDotMode) {
        c.strokePath(path, coreW + 3.6f * s, kDropHalo, true, true);
        c.strokePath(path, coreW + 2.0f * s, kSticker, true, true);
        c.strokePath(path, coreW, coreCol, true, true);
    } else {
        c.strokePath(path, coreW + 3.6f * s, kSticker, true, true);
        c.strokePath(path, coreW + 1.4f * s, kHairInk, true, true);
        c.strokePath(path, coreW, coreCol, true, true);
    }
}

void strokeCircleDual(Canvas2D& c, Vec2 center, float r, float coreW, float s, bool isDotMode, ColorF coreCol) {
    if (isDotMode) {
        c.strokeCircle(center, r, coreW + 3.6f * s, kDropHalo);
        c.strokeCircle(center, r, coreW + 2.0f * s, kSticker);
        c.strokeCircle(center, r, coreW, coreCol);
    } else {
        c.strokeCircle(center, r, coreW + 3.6f * s, kSticker);
        c.strokeCircle(center, r, coreW + 1.4f * s, kHairInk);
        c.strokeCircle(center, r, coreW, coreCol);
    }
}

void drawAnchorBead(Canvas2D& c, Vec2 center, float s, bool isDotMode, ColorF accent) {
    if (isDotMode) {
        c.fillCircle(center, 4.3f * s, kDropHalo);
        c.fillCircle(center, 3.3f * s, kSticker);
        c.fillCircle(center, 2.2f * s, accent);
        c.fillCircle(center, 0.95f * s, kWhite);
    } else {
        c.fillCircle(center, 3.4f * s, kSticker);
        c.fillCircle(center, 2.5f * s, kHairInk);
        c.fillCircle(center, 1.8f * s, accent);
        c.fillCircle(center, 0.7f * s, kWhite);
    }
}

void drawChevronPair(Canvas2D& c, float s, float angleRad, bool isDotMode, ColorF accent) {
    c.pushTransform();
    c.concatTransform(Mat2D::translate(16.0f * s, 16.0f * s));
    c.concatTransform(Mat2D::rotate(angleRad));

    Path2D chevs;
    // Left floating chevron '<'
    chevs.moveTo({-6.5f * s, -4.0f * s});
    chevs.lineTo({-10.2f * s, 0.0f});
    chevs.lineTo({-6.5f * s,  4.0f * s});
    // Right floating chevron '>'
    chevs.moveTo({ 6.5f * s, -4.0f * s});
    chevs.lineTo({ 10.2f * s, 0.0f});
    chevs.lineTo({ 6.5f * s,  4.0f * s});

    strokeDual(c, chevs, 2.0f * s, s, isDotMode, accent);
    c.popTransform();

    drawAnchorBead(c, {16.0f * s, 16.0f * s}, s, isDotMode, accent);
}

void drawMiniPrimary(Canvas2D& c, PointerMode baseMode, float s, ColorF accent, int& hotX, int& hotY) {
    if (baseMode == PointerMode::AccentDot) {
        Vec2 pt{10.0f * s, 10.0f * s};
        hotX = static_cast<int>(std::round(pt.x));
        hotY = static_cast<int>(std::round(pt.y));
        c.fillCircle(pt, 7.6f * s, accent.withAlpha(0.24f));
        c.fillCircle(pt, 5.4f * s, kDropHalo);
        c.fillCircle(pt, 4.4f * s, kSticker);
        c.fillCircle(pt, 3.2f * s, accent);
        c.fillCircle(pt, 1.3f * s, kWhite);
    } else {
        hotX = std::max(0, static_cast<int>(std::round(s)));
        hotY = std::max(0, static_cast<int>(std::round(s)));
        Path2D st, out, in;
        st.moveTo({0.5f * s, 0.5f * s}); st.lineTo({1.0f * s, 17.5f * s}); st.lineTo({6.6f * s, 13.0f * s}); st.lineTo({14.8f * s, 12.2f * s}); st.closePath();
        out.moveTo({1.3f * s, 1.4f * s}); out.lineTo({1.7f * s, 15.8f * s}); out.lineTo({6.4f * s, 12.0f * s}); out.lineTo({13.0f * s, 11.4f * s}); out.closePath();
        in.moveTo({2.6f * s, 3.0f * s}); in.lineTo({2.9f * s, 13.1f * s}); in.lineTo({6.0f * s, 10.4f * s}); in.lineTo({10.6f * s, 10.0f * s}); in.closePath();
        c.fillPath(st, kSticker);
        c.fillPath(out, kHairInk);
        c.fillPath(in, accent);
    }
}

void drawCometRing(Canvas2D& c, Vec2 center, float r, float strokeW, float s, bool isDotMode, ColorF accent) {
    // Slim #F6F6F3-backed orbital comet arc tying directly back to the core bead!
    strokeCircleDual(c, center, r, strokeW, s, isDotMode, ColorF{accent.r, accent.g, accent.b, 0.22f});
    Path2D arc;
    addArcPolyline(arc, center, r, -kPi * 0.45f, kPi * 1.02f, 24);
    c.strokePath(arc, strokeW, accent, true, true);
    Vec2 head{center.x + std::cos(-kPi * 0.45f) * r, center.y + std::sin(-kPi * 0.45f) * r};
    c.fillCircle(head, strokeW * 0.72f, kWhite);
}

void drawSleekDart(Canvas2D& c, float s, bool isDotMode, ColorF accent, float hotYRef, int& outHotX, int& outHotY) {
    outHotX = static_cast<int>(std::round(16.0f * s));
    outHotY = std::max(0, static_cast<int>(std::round(hotYRef * s)));
    Path2D dart;
    dart.moveTo({16.0f * s, 3.5f * s});
    dart.lineTo({22.8f * s, 21.8f * s});
    dart.lineTo({16.0f * s, 17.6f * s});
    dart.lineTo({9.2f * s, 21.8f * s});
    dart.closePath();
    if (isDotMode) {
        c.strokePath(dart, 4.4f * s, kDropHalo, true, true);
        c.strokePath(dart, 2.8f * s, kSticker, true, true);
    } else {
        c.strokePath(dart, 4.0f * s, kSticker, true, true);
        c.strokePath(dart, 1.8f * s, kHairInk, true, true);
    }
    c.fillPath(dart, accent);
    Path2D glint;
    glint.moveTo({16.0f * s, 6.2f * s});
    glint.lineTo({18.0f * s, 14.5f * s});
    glint.lineTo({16.0f * s, 13.5f * s});
    glint.closePath();
    c.fillPath(glint, kWhite.withAlpha(0.75f));
}

} // namespace

const char* cursorSlotName(SystemCursorSlot slot) {
    switch (slot) {
    case SystemCursorSlot::Normal:      return "Normal";
    case SystemCursorSlot::IBeam:       return "IBeam";
    case SystemCursorSlot::Wait:        return "Wait";
    case SystemCursorSlot::Cross:       return "Cross";
    case SystemCursorSlot::UpArrow:     return "UpArrow";
    case SystemCursorSlot::SizeNWSE:    return "SizeNWSE";
    case SystemCursorSlot::SizeNESW:    return "SizeNESW";
    case SystemCursorSlot::SizeWE:      return "SizeWE";
    case SystemCursorSlot::SizeNS:      return "SizeNS";
    case SystemCursorSlot::SizeAll:     return "SizeAll";
    case SystemCursorSlot::No:          return "No";
    case SystemCursorSlot::Hand:        return "Hand";
    case SystemCursorSlot::AppStarting: return "AppStarting";
    case SystemCursorSlot::Help:        return "Help";
    default:                            return "Unknown";
    }
}

int computeRecommendedCursorSize(int monitorWidthPx, int monitorHeightPx, float dpiScale, int osCursorMetricPx, float pointerScale) {
    float dpi = clampf(dpiScale, 0.75f, 3.5f);
    float basePx = (osCursorMetricPx >= 16) ? static_cast<float>(osCursorMetricPx) : (32.0f * dpi);
    float resFactor = std::min(std::max(640, monitorWidthPx) / 1920.0f,
                               std::max(480, monitorHeightPx) / 1080.0f);
    if ((osCursorMetricPx < 16 || dpi < 1.15f) && resFactor > dpi * 1.10f) {
        float resBoost = 1.0f + clampf((resFactor / dpi) - 1.0f, 0.0f, 1.0f) * 0.45f;
        basePx *= resBoost;
    }
    basePx *= clampf(pointerScale, 0.5f, 2.5f);
    int rounded = static_cast<int>(std::round(basePx / 4.0f)) * 4;
    return std::clamp(rounded, 16, 128);
}

CursorSprite renderSemanticCursorSprite(SystemCursorSlot slot, PointerMode baseMode, int size, ColorF accent) {
    size = std::clamp(size, 16, 128);
    accent = accent.withAlpha(1.0f);
    const float s = static_cast<float>(size) / 32.0f;
    const bool isDotMode = (baseMode != PointerMode::MiniArrow);

    CursorSprite out;
    out.size = size;
    out.hotX = size / 2;
    out.hotY = size / 2;

    if (slot == SystemCursorSlot::Normal) {
        if (baseMode == PointerMode::MiniArrow) {
            out.pbgra = Canvas2D::renderMiniArrowPixels(size, accent);
            int tip = std::max(0, static_cast<int>(std::round(s)));
            out.hotX = tip;
            out.hotY = tip;
        } else {
            out.pbgra = Canvas2D::renderAccentDotPixels(size, accent);
            out.hotX = size / 2;
            out.hotY = size / 2;
        }
        return out;
    }

    Canvas2D c(size, size);
    const Vec2 center{16.0f * s, 16.0f * s};

    switch (slot) {
    case SystemCursorSlot::IBeam: {
        // Slim luminous pill-bar with gentle flared micro-caps & center focus pinpoint!
        Path2D bar;
        bar.moveTo({16.0f * s, 6.2f * s});
        bar.lineTo({16.0f * s, 25.8f * s});
        Path2D caps;
        caps.moveTo({12.2f * s, 5.5f * s});
        caps.quadTo({16.0f * s, 7.0f * s}, {19.8f * s, 5.5f * s}, 6);
        caps.moveTo({12.2f * s, 26.5f * s});
        caps.quadTo({16.0f * s, 25.0f * s}, {19.8f * s, 26.5f * s}, 6);
        if (isDotMode) {
            c.strokePath(bar, 5.6f * s, kDropHalo, true, true);
            c.strokePath(caps, 5.0f * s, kDropHalo, true, true);
            c.strokePath(bar, 3.9f * s, kSticker, true, true);
            c.strokePath(caps, 3.4f * s, kSticker, true, true);
            c.strokePath(bar, 1.9f * s, accent, true, true);
            c.strokePath(caps, 1.6f * s, accent, true, true);
        } else {
            c.strokePath(bar, 5.5f * s, kSticker, true, true);
            c.strokePath(caps, 5.0f * s, kSticker, true, true);
            c.strokePath(bar, 3.1f * s, kHairInk, true, true);
            c.strokePath(caps, 2.7f * s, kHairInk, true, true);
            c.strokePath(bar, 1.7f * s, accent, true, true);
            c.strokePath(caps, 1.4f * s, accent, true, true);
        }
        c.fillCircle(center, 1.3f * s, kWhite);
        break;
    }
    case SystemCursorSlot::Wait: {
        drawCometRing(c, center, 7.8f * s, 2.3f * s, s, isDotMode, accent);
        break;
    }
    case SystemCursorSlot::Cross: {
        // Minimalist precision reticle: detached slim capsule ticks + central glowing bead!
        Path2D ticks;
        ticks.moveTo({16.0f * s, 4.5f * s});  ticks.lineTo({16.0f * s, 11.2f * s});
        ticks.moveTo({16.0f * s, 20.8f * s}); ticks.lineTo({16.0f * s, 27.5f * s});
        ticks.moveTo({4.5f * s, 16.0f * s});  ticks.lineTo({11.2f * s, 16.0f * s});
        ticks.moveTo({20.8f * s, 16.0f * s}); ticks.lineTo({27.5f * s, 16.0f * s});
        strokeDual(c, ticks, 1.8f * s, s, isDotMode, accent);
        drawAnchorBead(c, center, s, isDotMode, accent);
        break;
    }
    case SystemCursorSlot::UpArrow: {
        drawSleekDart(c, s, isDotMode, accent, 2.5f, out.hotX, out.hotY);
        break;
    }
    case SystemCursorSlot::SizeWE:   drawChevronPair(c, s, 0.0f, isDotMode, accent); break;
    case SystemCursorSlot::SizeNS:   drawChevronPair(c, s, kPi * 0.5f, isDotMode, accent); break;
    case SystemCursorSlot::SizeNWSE: drawChevronPair(c, s, kPi * 0.25f, isDotMode, accent); break;
    case SystemCursorSlot::SizeNESW: drawChevronPair(c, s, -kPi * 0.25f, isDotMode, accent); break;
    case SystemCursorSlot::SizeAll: {
        Path2D chevs;
        for (int i = 0; i < 4; ++i) {
            float a = static_cast<float>(i) * kPi * 0.5f;
            float ca = std::cos(a), sa = std::sin(a);
            Vec2 tip{center.x + ca * 11.2f * s, center.y + sa * 11.2f * s};
            Vec2 base{center.x + ca * 7.6f * s, center.y + sa * 7.6f * s};
            Vec2 perp{-sa * 3.5f * s, ca * 3.5f * s};
            chevs.moveTo(base + perp);
            chevs.lineTo(tip);
            chevs.lineTo(base - perp);
        }
        strokeDual(c, chevs, 1.9f * s, s, isDotMode, accent);
        drawAnchorBead(c, center, s, isDotMode, accent);
        break;
    }
    case SystemCursorSlot::No: {
        Path2D slash;
        slash.moveTo({9.8f * s, 9.8f * s});
        slash.lineTo({22.2f * s, 22.2f * s});
        strokeCircleDual(c, center, 8.8f * s, 2.2f * s, s, isDotMode, kNoRose);
        strokeDual(c, slash, 2.2f * s, s, isDotMode, kNoRose);
        break;
    }
    case SystemCursorSlot::Hand: {
        if (isDotMode) {
            // Interactive Focus Ring + Glowing Diamond Core (NO cartoon gloved hand!)
            c.fillCircle(center, 12.2f * s, accent.withAlpha(0.28f));
            strokeCircleDual(c, center, 6.8f * s, 1.85f * s, s, true, accent);
            Path2D gem;
            gem.moveTo({center.x, center.y - 3.0f * s});
            gem.lineTo({center.x + 3.0f * s, center.y});
            gem.lineTo({center.x, center.y + 3.0f * s});
            gem.lineTo({center.x - 3.0f * s, center.y});
            gem.closePath();
            c.fillPath(gem, kSticker);
            Path2D gemIn;
            gemIn.moveTo({center.x, center.y - 1.9f * s});
            gemIn.lineTo({center.x + 1.9f * s, center.y});
            gemIn.lineTo({center.x, center.y + 1.9f * s});
            gemIn.lineTo({center.x - 1.9f * s, center.y});
            gemIn.closePath();
            c.fillPath(gemIn, accent);
            c.fillCircle(center, 0.85f * s, kWhite);
        } else {
            // Sleek elevated dart + concentric click-ripple ring around tip (NO cartoon gloved hand!)
            int tip = std::max(0, static_cast<int>(std::round(s)));
            out.hotX = tip;
            out.hotY = tip;
            Path2D ripple;
            addArcPolyline(ripple, {6.0f * s, 6.0f * s}, 7.6f * s, -0.30f, kPi * 0.62f, 20);
            c.strokePath(ripple, 3.0f * s, kSticker.withAlpha(0.85f), true, true);
            c.strokePath(ripple, 1.6f * s, accent.withAlpha(0.90f), true, true);

            // Sleek primary dart on top
            Path2D st, outP, inP;
            st.moveTo({0.2f * s, 0.2f * s}); st.lineTo({0.8f * s, 21.8f * s}); st.lineTo({8.4f * s, 16.0f * s}); st.lineTo({19.8f * s, 15.2f * s}); st.closePath();
            outP.moveTo({1.3f * s, 1.4f * s}); outP.lineTo({1.8f * s, 19.6f * s}); outP.lineTo({8.2f * s, 14.6f * s}); outP.lineTo({17.4f * s, 13.9f * s}); outP.closePath();
            inP.moveTo({2.9f * s, 3.2f * s}); inP.lineTo({3.3f * s, 16.5f * s}); inP.lineTo({7.8f * s, 12.8f * s}); inP.lineTo({14.2f * s, 12.3f * s}); inP.closePath();
            c.fillPath(st, kSticker);
            c.fillPath(outP, kHairInk);
            c.fillPath(inP, accent);
            c.fillCircle({5.8f * s, 6.2f * s}, 1.3f * s, kWhite.withAlpha(0.85f));
        }
        break;
    }
    case SystemCursorSlot::AppStarting: {
        drawMiniPrimary(c, baseMode, s, accent, out.hotX, out.hotY);
        drawCometRing(c, {21.0f * s, 21.0f * s}, 4.4f * s, 1.8f * s, s * 0.80f, isDotMode, accent);
        break;
    }
    case SystemCursorSlot::Help: {
        drawMiniPrimary(c, baseMode, s, accent, out.hotX, out.hotY);
        Vec2 bc{21.0f * s, 21.0f * s};
        if (isDotMode) {
            c.fillCircle(bc, 7.0f * s, kDropHalo);
            c.fillCircle(bc, 6.0f * s, kSticker);
            c.fillCircle(bc, 4.8f * s, accent);
        } else {
            c.fillCircle(bc, 6.6f * s, kSticker);
            c.fillCircle(bc, 5.6f * s, kHairInk);
            c.fillCircle(bc, 4.5f * s, accent);
        }
        Path2D q;
        q.moveTo({bc.x - 1.7f * s, bc.y - 1.5f * s});
        q.cubicTo({bc.x - 1.7f * s, bc.y - 3.3f * s}, {bc.x + 1.8f * s, bc.y - 3.3f * s}, {bc.x + 1.7f * s, bc.y - 1.3f * s}, 6);
        q.cubicTo({bc.x + 1.6f * s, bc.y - 0.1f * s}, {bc.x, bc.y + 0.0f * s}, {bc.x, bc.y + 1.2f * s}, 6);
        c.strokePath(q, 1.4f * s, kWhite, true, true);
        c.fillCircle({bc.x, bc.y + 2.7f * s}, 0.82f * s, kWhite);
        break;
    }
    default:
        break;
    }

    out.pbgra.assign(c.data(), c.data() + c.byteSize());
    return out;
}

} // namespace ac
