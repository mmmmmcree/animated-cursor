#include "canvas2d.h"

#include "ani_loader.h"
#include "math_utils.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>

namespace ac {

namespace {

inline float maxTransformScale(const Mat2D& m) {
    float sx = std::hypot(m.a, m.b);
    float sy = std::hypot(m.c, m.d);
    return std::max(0.001f, std::max(sx, sy));
}

inline float minTransformScale(const Mat2D& m) {
    float sx = std::hypot(m.a, m.b);
    float sy = std::hypot(m.c, m.d);
    return std::max(0.001f, std::min(sx, sy));
}

float distToSegment(Vec2 p, Vec2 a, Vec2 b) {
    Vec2 ab = b - a;
    float denom = ab.x * ab.x + ab.y * ab.y;
    if (denom <= 1e-8f) return length2(p - a);
    float t = clampf(((p.x - a.x) * ab.x + (p.y - a.y) * ab.y) / denom, 0.0f, 1.0f);
    Vec2 proj{a.x + ab.x * t, a.y + ab.y * t};
    return length2(p - proj);
}

// Fast exact ellipse SDF approximation in local coordinates (center at origin, radii rx, ry).
float ellipseSignedDistance(Vec2 p, float rx, float ry) {
    if (rx <= 0.0f || ry <= 0.0f) return 1e6f;
    float nx = p.x / rx;
    float ny = p.y / ry;
    float k0 = std::hypot(nx, ny);
    if (k0 < 1e-6f) return -std::min(rx, ry);
    float gx = nx / rx;
    float gy = ny / ry;
    float grad = std::hypot(gx, gy);
    if (grad < 1e-6f) return -std::min(rx, ry);
    return (k0 - 1.0f) * k0 / grad;
}

uint32_t crc32Update(uint32_t crc, const uint8_t* data, size_t len) {
    static uint32_t table[256];
    static bool initialized = false;
    if (!initialized) {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) {
                c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            }
            table[i] = c;
        }
        initialized = true;
    }
    crc = ~crc;
    for (size_t i = 0; i < len; ++i) {
        crc = table[(crc ^ data[i]) & 0xFFu] ^ (crc >> 8);
    }
    return ~crc;
}

void appendBe32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>(v & 0xFF));
}

void appendPngChunk(std::vector<uint8_t>& out, const char tag[4], const uint8_t* data, size_t len) {
    appendBe32(out, static_cast<uint32_t>(len));
    size_t tagPos = out.size();
    out.insert(out.end(), tag, tag + 4);
    if (len > 0 && data) out.insert(out.end(), data, data + len);
    uint32_t crc = crc32Update(0, out.data() + tagPos, 4 + len);
    appendBe32(out, crc);
}

std::vector<uint8_t> zlibStore(const uint8_t* raw, size_t len) {
    std::vector<uint8_t> z;
    z.reserve(len + (len / 65535 + 1) * 5 + 6);
    // Zlib header (CM=8, CINFO=7, no dict, fastest)
    z.push_back(0x78);
    z.push_back(0x01);

    size_t pos = 0;
    while (pos < len || len == 0) {
        size_t chunk = std::min<size_t>(65535, len - pos);
        uint8_t bfinal = (pos + chunk >= len) ? 1 : 0;
        z.push_back(bfinal);
        uint16_t clen = static_cast<uint16_t>(chunk);
        uint16_t nlen = static_cast<uint16_t>(~clen);
        z.push_back(static_cast<uint8_t>(clen & 0xFF));
        z.push_back(static_cast<uint8_t>((clen >> 8) & 0xFF));
        z.push_back(static_cast<uint8_t>(nlen & 0xFF));
        z.push_back(static_cast<uint8_t>((nlen >> 8) & 0xFF));
        if (chunk > 0) z.insert(z.end(), raw + pos, raw + pos + chunk);
        pos += chunk;
        if (len == 0) break;
    }

    uint32_t s1 = 1, s2 = 0;
    for (size_t i = 0; i < len; ++i) {
        s1 = (s1 + raw[i]) % 65521u;
        s2 = (s2 + s1) % 65521u;
    }
    appendBe32(z, (s2 << 16) | s1);
    return z;
}

} // namespace

Mat2D Mat2D::rotate(float rad) {
    float c = std::cos(rad);
    float s = std::sin(rad);
    return {c, s, -s, c, 0.0f, 0.0f};
}

Mat2D Mat2D::multiply(const Mat2D& lhs, const Mat2D& rhs) {
    return {
        lhs.a * rhs.a + lhs.c * rhs.b,
        lhs.b * rhs.a + lhs.d * rhs.b,
        lhs.a * rhs.c + lhs.c * rhs.d,
        lhs.b * rhs.c + lhs.d * rhs.d,
        lhs.a * rhs.tx + lhs.c * rhs.ty + lhs.tx,
        lhs.b * rhs.tx + lhs.d * rhs.ty + lhs.ty
    };
}

bool Mat2D::invert(Mat2D& out) const {
    float det = a * d - b * c;
    if (std::abs(det) < 1e-8f) return false;
    float inv = 1.0f / det;
    out.a = d * inv;
    out.b = -b * inv;
    out.c = -c * inv;
    out.d = a * inv;
    out.tx = (c * ty - d * tx) * inv;
    out.ty = (b * tx - a * ty) * inv;
    return true;
}

void Canvas2D::resize(int w, int h) {
    w = std::max(1, w);
    h = std::max(1, h);
    width_ = w;
    height_ = h;
    pixels_.assign(static_cast<size_t>(w) * h * 4, 0);
    current_ = Mat2D::identity();
    stack_.clear();
}

void Canvas2D::clear() {
    std::memset(pixels_.data(), 0, pixels_.size());
    current_ = Mat2D::identity();
    stack_.clear();
}

void Canvas2D::popTransform() {
    if (!stack_.empty()) {
        current_ = stack_.back();
        stack_.pop_back();
    }
}

bool Canvas2D::computeScreenBounds(float x0, float y0, float x1, float y1,
                                   int& outX0, int& outY0, int& outX1, int& outY1) const {
    if (width_ <= 0 || height_ <= 0) return false;
    Vec2 p0 = current_.transformPoint({x0, y0});
    Vec2 p1 = current_.transformPoint({x1, y0});
    Vec2 p2 = current_.transformPoint({x1, y1});
    Vec2 p3 = current_.transformPoint({x0, y1});

    float minX = std::min({p0.x, p1.x, p2.x, p3.x}) - 2.0f;
    float minY = std::min({p0.y, p1.y, p2.y, p3.y}) - 2.0f;
    float maxX = std::max({p0.x, p1.x, p2.x, p3.x}) + 2.0f;
    float maxY = std::max({p0.y, p1.y, p2.y, p3.y}) + 2.0f;

    outX0 = std::max(0, static_cast<int>(std::floor(minX)));
    outY0 = std::max(0, static_cast<int>(std::floor(minY)));
    outX1 = std::min(width_ - 1, static_cast<int>(std::ceil(maxX)));
    outY1 = std::min(height_ - 1, static_cast<int>(std::ceil(maxY)));
    return (outX0 <= outX1 && outY0 <= outY1);
}

void Canvas2D::blendPixel(int x, int y, float sr, float sg, float sb, float sa) {
    if (sa <= 0.001f) return;
    sa = std::min(1.0f, sa);
    uint8_t* p = pixels_.data() + (static_cast<size_t>(y) * width_ + x) * 4;
    float invA = 1.0f - sa;
    float db = p[0] * (1.0f / 255.0f);
    float dg = p[1] * (1.0f / 255.0f);
    float dr = p[2] * (1.0f / 255.0f);
    float da = p[3] * (1.0f / 255.0f);

    float ob = sb * sa + db * invA;
    float og = sg * sa + dg * invA;
    float or_ = sr * sa + dr * invA;
    float oa = sa + da * invA;

    p[0] = static_cast<uint8_t>(clampf(ob, 0.0f, 1.0f) * 255.0f + 0.5f);
    p[1] = static_cast<uint8_t>(clampf(og, 0.0f, 1.0f) * 255.0f + 0.5f);
    p[2] = static_cast<uint8_t>(clampf(or_, 0.0f, 1.0f) * 255.0f + 0.5f);
    p[3] = static_cast<uint8_t>(clampf(oa, 0.0f, 1.0f) * 255.0f + 0.5f);
}

void Canvas2D::fillCircle(Vec2 center, float radius, ColorF color) {
    fillEllipse(center, radius, radius, color);
}

void Canvas2D::strokeCircle(Vec2 center, float radius, float strokeWidth, ColorF color) {
    strokeEllipse(center, radius, radius, strokeWidth, color);
}

void Canvas2D::fillEllipse(Vec2 center, float rx, float ry, ColorF color) {
    if (rx <= 0.0f || ry <= 0.0f || color.a <= 0.001f) return;
    Mat2D inv;
    if (!current_.invert(inv)) return;
    float aaLocal = 1.0f / minTransformScale(current_);
    int x0, y0, x1, y1;
    if (!computeScreenBounds(center.x - rx - aaLocal, center.y - ry - aaLocal,
                             center.x + rx + aaLocal, center.y + ry + aaLocal,
                             x0, y0, x1, y1)) return;
    float pxToLocal = 1.0f / maxTransformScale(current_);
    float feather = std::max(0.55f, 1.15f * pxToLocal);

    for (int y = y0; y <= y1; ++y) {
        float sy = static_cast<float>(y) + 0.5f;
        for (int x = x0; x <= x1; ++x) {
            Vec2 lp = inv.transformPoint({static_cast<float>(x) + 0.5f, sy});
            float d = ellipseSignedDistance(lp - center, rx, ry);
            float cov = clampf(0.5f - d / feather, 0.0f, 1.0f);
            if (cov > 0.001f) blendPixel(x, y, color.r, color.g, color.b, color.a * cov);
        }
    }
}

void Canvas2D::strokeEllipse(Vec2 center, float rx, float ry, float strokeWidth, ColorF color) {
    if (rx <= 0.0f || ry <= 0.0f || strokeWidth <= 0.0f || color.a <= 0.001f) return;
    Mat2D inv;
    if (!current_.invert(inv)) return;
    float half = strokeWidth * 0.5f;
    float aaLocal = 1.0f / minTransformScale(current_);
    int x0, y0, x1, y1;
    if (!computeScreenBounds(center.x - rx - half - aaLocal, center.y - ry - half - aaLocal,
                             center.x + rx + half + aaLocal, center.y + ry + half + aaLocal,
                             x0, y0, x1, y1)) return;
    float feather = std::max(0.55f, 1.15f / maxTransformScale(current_));

    for (int y = y0; y <= y1; ++y) {
        float sy = static_cast<float>(y) + 0.5f;
        for (int x = x0; x <= x1; ++x) {
            Vec2 lp = inv.transformPoint({static_cast<float>(x) + 0.5f, sy});
            float d = std::abs(ellipseSignedDistance(lp - center, rx, ry)) - half;
            float cov = clampf(0.5f - d / feather, 0.0f, 1.0f);
            if (cov > 0.001f) blendPixel(x, y, color.r, color.g, color.b, color.a * cov);
        }
    }
}

void Canvas2D::fillRoundedRect(RectF rect, float rx, float ry, ColorF color) {
    if (color.a <= 0.001f) return;
    Mat2D inv;
    if (!current_.invert(inv)) return;
    float r = std::max(0.0f, std::min({(rx + ry) * 0.5f, rect.width() * 0.5f, rect.height() * 0.5f}));
    Vec2 center{(rect.left + rect.right) * 0.5f, (rect.top + rect.bottom) * 0.5f};
    Vec2 halfExt{rect.width() * 0.5f - r, rect.height() * 0.5f - r};
    float aaLocal = 1.0f / minTransformScale(current_);
    int x0, y0, x1, y1;
    if (!computeScreenBounds(rect.left - aaLocal, rect.top - aaLocal,
                             rect.right + aaLocal, rect.bottom + aaLocal,
                             x0, y0, x1, y1)) return;
    float feather = std::max(0.55f, 1.15f / maxTransformScale(current_));

    for (int y = y0; y <= y1; ++y) {
        float sy = static_cast<float>(y) + 0.5f;
        for (int x = x0; x <= x1; ++x) {
            Vec2 lp = inv.transformPoint({static_cast<float>(x) + 0.5f, sy}) - center;
            float qx = std::abs(lp.x) - halfExt.x;
            float qy = std::abs(lp.y) - halfExt.y;
            float outD = std::hypot(std::max(qx, 0.0f), std::max(qy, 0.0f));
            float inD = std::min(std::max(qx, qy), 0.0f);
            float d = outD + inD - r;
            float cov = clampf(0.5f - d / feather, 0.0f, 1.0f);
            if (cov > 0.001f) blendPixel(x, y, color.r, color.g, color.b, color.a * cov);
        }
    }
}

void Canvas2D::drawLine(Vec2 a, Vec2 b, float width, ColorF color) {
    if (width <= 0.0f || color.a <= 0.001f) return;
    Mat2D inv;
    if (!current_.invert(inv)) return;
    float half = width * 0.5f;
    float pad = half + 1.5f / minTransformScale(current_);
    int x0, y0, x1, y1;
    if (!computeScreenBounds(std::min(a.x, b.x) - pad, std::min(a.y, b.y) - pad,
                             std::max(a.x, b.x) + pad, std::max(a.y, b.y) + pad,
                             x0, y0, x1, y1)) return;
    float feather = std::max(0.55f, 1.15f / maxTransformScale(current_));

    for (int y = y0; y <= y1; ++y) {
        float sy = static_cast<float>(y) + 0.5f;
        for (int x = x0; x <= x1; ++x) {
            Vec2 lp = inv.transformPoint({static_cast<float>(x) + 0.5f, sy});
            float d = distToSegment(lp, a, b) - half;
            float cov = clampf(0.5f - d / feather, 0.0f, 1.0f);
            if (cov > 0.001f) blendPixel(x, y, color.r, color.g, color.b, color.a * cov);
        }
    }
}

void Canvas2D::drawCubicBezier(Vec2 p0, Vec2 p1, Vec2 p2, Vec2 p3, float width, ColorF color, int segments) {
    if (segments < 2 || width <= 0.0f || color.a <= 0.001f) return;
    std::vector<Vec2> pts;
    pts.reserve(static_cast<size_t>(segments) + 1);
    for (int i = 0; i <= segments; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(segments);
        float u = 1.0f - t;
        Vec2 p = p0 * (u * u * u) + p1 * (3.0f * u * u * t) + p2 * (3.0f * u * t * t) + p3 * (t * t * t);
        pts.push_back(p);
    }
    strokePolygon(pts.data(), pts.size(), width, color, false);
}

void Canvas2D::fillPolygon(const Vec2* pts, size_t count, ColorF color) {
    if (!pts || count < 3 || color.a <= 0.001f) return;
    Mat2D inv;
    if (!current_.invert(inv)) return;

    float lminX = pts[0].x, lmaxX = pts[0].x;
    float lminY = pts[0].y, lmaxY = pts[0].y;
    for (size_t i = 1; i < count; ++i) {
        lminX = std::min(lminX, pts[i].x);
        lmaxX = std::max(lmaxX, pts[i].x);
        lminY = std::min(lminY, pts[i].y);
        lmaxY = std::max(lmaxY, pts[i].y);
    }

    float pad = 1.5f / minTransformScale(current_);
    int x0, y0, x1, y1;
    if (!computeScreenBounds(lminX - pad, lminY - pad, lmaxX + pad, lmaxY + pad, x0, y0, x1, y1)) return;
    float feather = std::max(0.55f, 1.15f / maxTransformScale(current_));

    for (int y = y0; y <= y1; ++y) {
        float sy = static_cast<float>(y) + 0.5f;
        for (int x = x0; x <= x1; ++x) {
            Vec2 lp = inv.transformPoint({static_cast<float>(x) + 0.5f, sy});
            bool inside = false;
            float minDist = std::numeric_limits<float>::max();
            for (size_t i = 0, j = count - 1; i < count; j = i++) {
                const Vec2& a = pts[i];
                const Vec2& b = pts[j];
                if (((a.y > lp.y) != (b.y > lp.y)) &&
                    (lp.x < (b.x - a.x) * (lp.y - a.y) / ((b.y - a.y) + 1e-12f) + a.x)) {
                    inside = !inside;
                }
                float ed = distToSegment(lp, a, b);
                if (ed < minDist) minDist = ed;
            }
            float sd = inside ? -minDist : minDist;
            float cov = clampf(0.5f - sd / feather, 0.0f, 1.0f);
            if (cov > 0.001f) blendPixel(x, y, color.r, color.g, color.b, color.a * cov);
        }
    }
}

void Canvas2D::strokePolygon(const Vec2* pts, size_t count, float width, ColorF color, bool closed) {
    if (!pts || count < 2 || width <= 0.0f || color.a <= 0.001f) return;
    Mat2D inv;
    if (!current_.invert(inv)) return;

    float lminX = pts[0].x, lmaxX = pts[0].x;
    float lminY = pts[0].y, lmaxY = pts[0].y;
    for (size_t i = 1; i < count; ++i) {
        lminX = std::min(lminX, pts[i].x);
        lmaxX = std::max(lmaxX, pts[i].x);
        lminY = std::min(lminY, pts[i].y);
        lmaxY = std::max(lmaxY, pts[i].y);
    }

    float half = width * 0.5f;
    float pad = half + 1.5f / minTransformScale(current_);
    int x0, y0, x1, y1;
    if (!computeScreenBounds(lminX - pad, lminY - pad, lmaxX + pad, lmaxY + pad, x0, y0, x1, y1)) return;
    float feather = std::max(0.55f, 1.15f / maxTransformScale(current_));

    size_t segCount = closed ? count : (count - 1);
    for (int y = y0; y <= y1; ++y) {
        float sy = static_cast<float>(y) + 0.5f;
        for (int x = x0; x <= x1; ++x) {
            Vec2 lp = inv.transformPoint({static_cast<float>(x) + 0.5f, sy});
            float minDist = std::numeric_limits<float>::max();
            for (size_t i = 0; i < segCount; ++i) {
                const Vec2& a = pts[i];
                const Vec2& b = pts[(i + 1) % count];
                float d = distToSegment(lp, a, b);
                if (d < minDist) minDist = d;
            }
            float sd = minDist - half;
            float cov = clampf(0.5f - sd / feather, 0.0f, 1.0f);
            if (cov > 0.001f) blendPixel(x, y, color.r, color.g, color.b, color.a * cov);
        }
    }
}

void Canvas2D::drawSprite(const SpriteFrame& frame, RectF dstLocal, float alpha, bool nearestNeighbor) {
    if (frame.width <= 0 || frame.height <= 0 || frame.pbgra.empty() || alpha <= 0.001f) return;
    float dstW = dstLocal.width();
    float dstH = dstLocal.height();
    if (dstW <= 0.0f || dstH <= 0.0f) return;

    Mat2D inv;
    if (!current_.invert(inv)) return;

    int x0, y0, x1, y1;
    if (!computeScreenBounds(dstLocal.left, dstLocal.top, dstLocal.right, dstLocal.bottom,
                             x0, y0, x1, y1)) return;

    const int sw = frame.width;
    const int sh = frame.height;
    const uint8_t* src = frame.pbgra.data();

    for (int y = y0; y <= y1; ++y) {
        float sy = static_cast<float>(y) + 0.5f;
        for (int x = x0; x <= x1; ++x) {
            Vec2 lp = inv.transformPoint({static_cast<float>(x) + 0.5f, sy});
            float u = (lp.x - dstLocal.left) / dstW;
            float v = (lp.y - dstLocal.top) / dstH;
            if (u < 0.0f || u >= 1.0f || v < 0.0f || v >= 1.0f) continue;

            float sb = 0, sg = 0, sr = 0, sa = 0;
            if (nearestNeighbor) {
                int ix = std::clamp(static_cast<int>(u * sw), 0, sw - 1);
                int iy = std::clamp(static_cast<int>(v * sh), 0, sh - 1);
                const uint8_t* p = src + (static_cast<size_t>(iy) * sw + ix) * 4;
                sb = p[0] * (1.0f / 255.0f);
                sg = p[1] * (1.0f / 255.0f);
                sr = p[2] * (1.0f / 255.0f);
                sa = p[3] * (1.0f / 255.0f);
            } else {
                float fx = u * sw - 0.5f;
                float fy = v * sh - 0.5f;
                int ix0 = static_cast<int>(std::floor(fx));
                int iy0 = static_cast<int>(std::floor(fy));
                float tx = fx - ix0;
                float ty = fy - iy0;
                int ix1 = ix0 + 1;
                int iy1 = iy0 + 1;

                auto sample = [&](int sx, int sy_, float wgt) {
                    if (sx < 0 || sy_ < 0 || sx >= sw || sy_ >= sh) return;
                    const uint8_t* p = src + (static_cast<size_t>(sy_) * sw + sx) * 4;
                    sb += (p[0] * (1.0f / 255.0f)) * wgt;
                    sg += (p[1] * (1.0f / 255.0f)) * wgt;
                    sr += (p[2] * (1.0f / 255.0f)) * wgt;
                    sa += (p[3] * (1.0f / 255.0f)) * wgt;
                };
                sample(ix0, iy0, (1.0f - tx) * (1.0f - ty));
                sample(ix1, iy0, tx * (1.0f - ty));
                sample(ix0, iy1, (1.0f - tx) * ty);
                sample(ix1, iy1, tx * ty);
            }

            sa *= alpha;
            if (sa <= 0.002f) continue;
            // Source is premultiplied BGRA; multiply RGB by external alpha directly.
            sb *= alpha;
            sg *= alpha;
            sr *= alpha;
            float invA = 1.0f - sa;
            uint8_t* dp = pixels_.data() + (static_cast<size_t>(y) * width_ + x) * 4;
            float db = dp[0] * (1.0f / 255.0f);
            float dg = dp[1] * (1.0f / 255.0f);
            float dr = dp[2] * (1.0f / 255.0f);
            float da = dp[3] * (1.0f / 255.0f);
            dp[0] = static_cast<uint8_t>(clampf(sb + db * invA, 0.0f, 1.0f) * 255.0f + 0.5f);
            dp[1] = static_cast<uint8_t>(clampf(sg + dg * invA, 0.0f, 1.0f) * 255.0f + 0.5f);
            dp[2] = static_cast<uint8_t>(clampf(sr + dr * invA, 0.0f, 1.0f) * 255.0f + 0.5f);
            dp[3] = static_cast<uint8_t>(clampf(sa + da * invA, 0.0f, 1.0f) * 255.0f + 0.5f);
        }
    }
}

bool Canvas2D::hasAnyOpaquePixel(uint8_t threshold) const {
    const size_t total = static_cast<size_t>(width_) * height_;
    for (size_t i = 0; i < total; ++i) {
        if (pixels_[i * 4 + 3] > threshold) return true;
    }
    return false;
}

PixelStats Canvas2D::computeStats(uint8_t threshold) const {
    PixelStats st{};
    if (width_ <= 0 || height_ <= 0) return st;
    st.minX = width_;
    st.minY = height_;
    st.maxX = -1;
    st.maxY = -1;
    uint64_t sr = 0, sg = 0, sb = 0, sa = 0;
    for (int y = 0; y < height_; ++y) {
        for (int x = 0; x < width_; ++x) {
            const uint8_t* p = pixels_.data() + (static_cast<size_t>(y) * width_ + x) * 4;
            if (p[3] > threshold) {
                ++st.opaqueCount;
                st.minX = std::min(st.minX, x);
                st.minY = std::min(st.minY, y);
                st.maxX = std::max(st.maxX, x);
                st.maxY = std::max(st.maxY, y);
                sb += p[0];
                sg += p[1];
                sr += p[2];
                sa += p[3];
            }
        }
    }
    if (st.opaqueCount > 0) {
        st.avgR = static_cast<uint32_t>(sr / st.opaqueCount);
        st.avgG = static_cast<uint32_t>(sg / st.opaqueCount);
        st.avgB = static_cast<uint32_t>(sb / st.opaqueCount);
        st.avgA = static_cast<uint32_t>(sa / st.opaqueCount);
    } else {
        st.minX = st.minY = st.maxX = st.maxY = 0;
    }
    return st;
}

uint64_t Canvas2D::pixelHash() const {
    uint64_t h = 14695981039346656037ULL;
    auto feed = [&](uint8_t b) {
        h ^= b;
        h *= 1099511628211ULL;
    };
    uint32_t w = static_cast<uint32_t>(width_);
    uint32_t ht = static_cast<uint32_t>(height_);
    for (int i = 0; i < 4; ++i) feed(static_cast<uint8_t>((w >> (i * 8)) & 0xFF));
    for (int i = 0; i < 4; ++i) feed(static_cast<uint8_t>((ht >> (i * 8)) & 0xFF));
    for (uint8_t b : pixels_) feed(b);
    return h;
}

bool Canvas2D::writePngFromPbgra(const std::filesystem::path& path, int w, int h, const uint8_t* pbgra) {
    if (w <= 0 || h <= 0 || !pbgra) return false;
    std::error_code ec;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
    }

    std::vector<uint8_t> raw;
    raw.reserve(static_cast<size_t>(h) * (1 + static_cast<size_t>(w) * 4));
    for (int y = 0; y < h; ++y) {
        raw.push_back(0); // PNG filter type 0 (None)
        const uint8_t* row = pbgra + static_cast<size_t>(y) * w * 4;
        for (int x = 0; x < w; ++x) {
            uint8_t b = row[x * 4 + 0];
            uint8_t g = row[x * 4 + 1];
            uint8_t r = row[x * 4 + 2];
            uint8_t a = row[x * 4 + 3];
            if (a == 0) {
                raw.push_back(0); raw.push_back(0); raw.push_back(0); raw.push_back(0);
            } else if (a == 255) {
                raw.push_back(r); raw.push_back(g); raw.push_back(b); raw.push_back(a);
            } else {
                raw.push_back(static_cast<uint8_t>(std::min(255u, (static_cast<uint32_t>(r) * 255u + a / 2) / a)));
                raw.push_back(static_cast<uint8_t>(std::min(255u, (static_cast<uint32_t>(g) * 255u + a / 2) / a)));
                raw.push_back(static_cast<uint8_t>(std::min(255u, (static_cast<uint32_t>(b) * 255u + a / 2) / a)));
                raw.push_back(a);
            }
        }
    }

    std::vector<uint8_t> png;
    static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    png.insert(png.end(), sig, sig + 8);

    std::vector<uint8_t> ihdr;
    appendBe32(ihdr, static_cast<uint32_t>(w));
    appendBe32(ihdr, static_cast<uint32_t>(h));
    ihdr.push_back(8); // bit depth
    ihdr.push_back(6); // RGBA
    ihdr.push_back(0); // compression
    ihdr.push_back(0); // filter
    ihdr.push_back(0); // interlace
    appendPngChunk(png, "IHDR", ihdr.data(), ihdr.size());

    auto idat = zlibStore(raw.data(), raw.size());
    appendPngChunk(png, "IDAT", idat.data(), idat.size());
    appendPngChunk(png, "IEND", nullptr, 0);

    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) return false;
    ofs.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
    return ofs.good();
}

bool Canvas2D::savePng(const std::filesystem::path& path) const {
    return writePngFromPbgra(path, width_, height_, pixels_.data());
}

std::vector<uint8_t> Canvas2D::renderIconPixels(int size, ColorF accent) {
    Canvas2D c(size, size);
    float s = size / 32.0f;
    c.fillCircle({16.0f * s, 16.0f * s}, 14.5f * s, ColorF{0.20f, 0.12f, 0.16f, 1.0f});
    c.fillCircle({16.0f * s, 16.0f * s}, 12.6f * s, accent.withAlpha(1.0f));
    c.fillEllipse({12.5f * s, 10.5f * s}, 5.5f * s, 2.8f * s, ColorF{1.0f, 1.0f, 1.0f, 0.35f});
    const Vec2 star[8] = {
        {16.0f * s, 6.2f * s}, {18.6f * s, 13.4f * s},
        {25.8f * s, 16.0f * s}, {18.6f * s, 18.6f * s},
        {16.0f * s, 25.8f * s}, {13.4f * s, 18.6f * s},
        {6.2f * s, 16.0f * s}, {13.4f * s, 13.4f * s}
    };
    c.fillPolygon(star, 8, ColorF{1.0f, 1.0f, 0.96f, 1.0f});
    return c.pixels_;
}

std::vector<uint8_t> Canvas2D::renderAccentDotPixels(int size, ColorF accent) {
    Canvas2D c(size, size);
    float s = size / 32.0f;
    Vec2 center{size * 0.5f, size * 0.5f};
    c.fillCircle(center, 11.2f * s, accent.withAlpha(0.24f));
    c.fillCircle(center, 8.2f * s, accent.withAlpha(0.36f));
    c.fillCircle(center, 6.2f * s, ColorF{0.16f, 0.10f, 0.14f, 0.90f});
    c.fillCircle(center, 4.9f * s, accent.withAlpha(1.0f));
    c.fillCircle(center, 2.4f * s, ColorF{1.0f, 1.0f, 1.0f, 1.0f});
    return c.pixels_;
}

std::vector<uint8_t> Canvas2D::renderMiniArrowPixels(int size, ColorF accent) {
    Canvas2D c(size, size);
    float s = size / 32.0f;
    const Vec2 outer[4] = {
        {0.6f * s, 0.6f * s},
        {1.2f * s, 19.6f * s},
        {8.2f * s, 14.5f * s},
        {17.8f * s, 13.8f * s}
    };
    const Vec2 inner[4] = {
        {2.2f * s, 2.4f * s},
        {2.8f * s, 16.5f * s},
        {7.8f * s, 12.6f * s},
        {14.8f * s, 12.1f * s}
    };
    c.fillPolygon(outer, 4, ColorF{0.15f, 0.10f, 0.14f, 0.95f});
    c.fillPolygon(inner, 4, accent.withAlpha(1.0f));
    return c.pixels_;
}

} // namespace ac
