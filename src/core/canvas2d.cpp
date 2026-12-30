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

inline float avgTransformScale(const Mat2D& m) {
    float sx = std::hypot(m.a, m.b);
    float sy = std::hypot(m.c, m.d);
    return std::max(0.001f, std::sqrt(std::max(1e-6f, sx * sy)));
}

inline ColorF lerpColor(const ColorF& a, const ColorF& b, float t) {
    return {
        lerpf(a.r, b.r, t),
        lerpf(a.g, b.g, t),
        lerpf(a.b, b.b, t),
        lerpf(a.a, b.a, t)
    };
}

float distToSegment(Vec2 p, Vec2 a, Vec2 b) {
    Vec2 ab = b - a;
    float denom = ab.x * ab.x + ab.y * ab.y;
    if (denom <= 1e-8f) return length2(p - a);
    float t = clampf(((p.x - a.x) * ab.x + (p.y - a.y) * ab.y) / denom, 0.0f, 1.0f);
    Vec2 proj{a.x + ab.x * t, a.y + ab.y * t};
    return length2(p - proj);
}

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

float warpBodyV(float vIn, float bodyMode) {
    constexpr float kSrcNeck = 0.54f;
    constexpr float kSrcKnee = 0.81f;
    const bool isMini = (bodyMode >= 1.5f);
    const float dstNeck = isMini ? 0.69f : 0.63f;
    const float dstKnee = isMini ? 0.89f : 0.86f;

    const float sHead = vIn * (kSrcNeck / dstNeck);
    const float sTorso = kSrcNeck + (vIn - dstNeck) * ((kSrcKnee - kSrcNeck) / (dstKnee - dstNeck));
    const float sLeg = kSrcKnee + (vIn - dstKnee) * ((1.0f - kSrcKnee) / (1.0f - dstKnee));

    const float b1 = smoothstep(dstNeck - 0.055f, dstNeck + 0.055f, vIn);
    const float b2 = smoothstep(dstKnee - 0.045f, dstKnee + 0.045f, vIn);
    return clampf(lerpf(lerpf(sHead, sTorso, b1), sLeg, b2), 0.0f, 0.9999f);
}

void warpBodyCoords(float uIn, float vIn, float uPivot, float bodyMode, float bodyWidthPad,
                    float& outU, float& outV) {
    const bool isMini = (bodyMode >= 1.5f);
    const float dstNeck = isMini ? 0.69f : 0.63f;
    const float dstKnee = isMini ? 0.89f : 0.86f;
    const float headSx = isMini ? 1.26f : 1.16f;
    const float torsoSx = isMini ? 0.95f : 1.00f;
    const float legSx = isMini ? 0.92f : 0.96f;
    const float cheekBoost = isMini ? 0.045f : 0.032f;

    const float sv = warpBodyV(vIn, bodyMode);
    const float wNeck = smoothstep(dstNeck - 0.07f, dstNeck + 0.07f, vIn);
    const float wKnee = smoothstep(dstKnee - 0.05f, dstKnee + 0.05f, vIn);
    const float cheek = std::sin(clampf((sv - 0.34f) / 0.20f, 0.0f, 1.0f) * kPi) * cheekBoost;
    const float rowBodySx = lerpf(lerpf(headSx + cheek, torsoSx, wNeck), legSx, wKnee);
    outU = uPivot + (uIn - uPivot) * (bodyWidthPad / std::max(0.4f, rowBodySx));
    outV = sv;
}

} // namespace

// ---------- Mat2D ----------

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

// ---------- Path2D ----------

void Path2D::moveTo(Vec2 p) {
    Subpath sp;
    sp.pts.push_back(p);
    subpaths.push_back(std::move(sp));
}

void Path2D::lineTo(Vec2 p) {
    if (subpaths.empty()) moveTo(p);
    else subpaths.back().pts.push_back(p);
}

void Path2D::quadTo(Vec2 c, Vec2 p, int segs) {
    if (subpaths.empty() || subpaths.back().pts.empty()) {
        moveTo(p);
        return;
    }
    segs = std::max(2, segs);
    Vec2 p0 = subpaths.back().pts.back();
    auto& pts = subpaths.back().pts;
    pts.reserve(pts.size() + static_cast<size_t>(segs));
    for (int i = 1; i <= segs; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(segs);
        float u = 1.0f - t;
        pts.push_back(p0 * (u * u) + c * (2.0f * u * t) + p * (t * t));
    }
}

void Path2D::cubicTo(Vec2 c1, Vec2 c2, Vec2 p, int segs) {
    if (subpaths.empty() || subpaths.back().pts.empty()) {
        moveTo(p);
        return;
    }
    segs = std::max(3, segs);
    Vec2 p0 = subpaths.back().pts.back();
    auto& pts = subpaths.back().pts;
    pts.reserve(pts.size() + static_cast<size_t>(segs));
    for (int i = 1; i <= segs; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(segs);
        float u = 1.0f - t;
        pts.push_back(p0 * (u * u * u) + c1 * (3.0f * u * u * t) +
                      c2 * (3.0f * u * t * t) + p * (t * t * t));
    }
}

void Path2D::arc(Vec2 c, float r, float a0, float a1, int segs) {
    if (r <= 0.0f) return;
    segs = std::max(3, segs);
    for (int i = 0; i <= segs; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(segs);
        float a = lerpf(a0, a1, t);
        Vec2 p{c.x + std::cos(a) * r, c.y + std::sin(a) * r};
        if (i == 0 && (subpaths.empty() || subpaths.back().closed || subpaths.back().pts.empty())) {
            moveTo(p);
        } else {
            lineTo(p);
        }
    }
}

void Path2D::ellipse(Vec2 c, float rx, float ry, float rot, float a0, float a1, int segs) {
    if (rx <= 0.0f || ry <= 0.0f) return;
    segs = std::max(4, segs);
    float cr = std::cos(rot);
    float sr = std::sin(rot);
    bool fullLoop = (std::abs((a1 - a0) - kTau) < 1e-3f || std::abs((a0 - a1) - kTau) < 1e-3f);
    int limit = fullLoop ? (segs - 1) : segs;
    for (int i = 0; i <= limit; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(segs);
        float a = lerpf(a0, a1, t);
        float lx = std::cos(a) * rx;
        float ly = std::sin(a) * ry;
        Vec2 p{c.x + lx * cr - ly * sr, c.y + lx * sr + ly * cr};
        if (i == 0) moveTo(p);
        else lineTo(p);
    }
    if (fullLoop) closePath();
}

void Path2D::addCircle(Vec2 c, float r, int segs) {
    ellipse(c, r, r, 0.0f, 0.0f, kTau, segs);
}

void Path2D::addRoundedRect(RectF rc, float r, int cornerSegs) {
    float w = rc.width();
    float h = rc.height();
    if (w <= 0.0f || h <= 0.0f) return;
    r = clampf(r, 0.0f, std::min(w, h) * 0.5f);
    if (r <= 0.01f) {
        moveTo({rc.left, rc.top});
        lineTo({rc.right, rc.top});
        lineTo({rc.right, rc.bottom});
        lineTo({rc.left, rc.bottom});
        closePath();
        return;
    }
    cornerSegs = std::max(2, cornerSegs);
    auto appendCorner = [&](Vec2 cc, float a0, float a1, bool first) {
        for (int i = 0; i <= cornerSegs; ++i) {
            float t = static_cast<float>(i) / static_cast<float>(cornerSegs);
            float a = lerpf(a0, a1, t);
            Vec2 p{cc.x + std::cos(a) * r, cc.y + std::sin(a) * r};
            if (first && i == 0) moveTo(p);
            else lineTo(p);
        }
    };
    appendCorner({rc.right - r, rc.top + r}, -kPi * 0.5f, 0.0f, true);
    appendCorner({rc.right - r, rc.bottom - r}, 0.0f, kPi * 0.5f, false);
    appendCorner({rc.left + r, rc.bottom - r}, kPi * 0.5f, kPi, false);
    appendCorner({rc.left + r, rc.top + r}, kPi, kPi * 1.5f, false);
    closePath();
}

void Path2D::closePath() {
    if (!subpaths.empty()) subpaths.back().closed = true;
}

// ---------- Gradients ----------

ColorF LinearGradient::sample(float t) const {
    t = clampf(t, 0.0f, 1.0f);
    if (!hasMid) return lerpColor(c0, c1, t);
    float m = clampf(midT, 0.001f, 0.999f);
    if (t <= m) return lerpColor(c0, cMid, t / m);
    return lerpColor(cMid, c1, (t - m) / (1.0f - m));
}

ColorF RadialGradient::sample(float t) const {
    return lerpColor(cInner, cOuter, clampf(t, 0.0f, 1.0f));
}

// ---------- Canvas2D ----------

void Canvas2D::resize(int w, int h) {
    w = std::max(1, w);
    h = std::max(1, h);
    width_ = w;
    height_ = h;
    pixels_.assign(static_cast<size_t>(w) * h * 4, 0);
    current_ = Mat2D::identity();
    stack_.clear();
    clipStack_.clear();
}

void Canvas2D::release() {
    width_ = 0;
    height_ = 0;
    pixels_.clear();
    pixels_.shrink_to_fit();
    stack_.clear();
    stack_.shrink_to_fit();
    edges_.clear();
    edges_.shrink_to_fit();
    crossings_.clear();
    crossings_.shrink_to_fit();
    rowCov_.clear();
    rowCov_.shrink_to_fit();
    strokeCov_.clear();
    strokeCov_.shrink_to_fit();
    clipStack_.clear();
    clipStack_.shrink_to_fit();
    clipPool_.clear();
    clipPool_.shrink_to_fit();
}

void Canvas2D::clear() {
    std::memset(pixels_.data(), 0, pixels_.size());
    current_ = Mat2D::identity();
    stack_.clear();
    clipStack_.clear();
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

void Canvas2D::blendPixelNoClip(int x, int y, float sr, float sg, float sb, float sa) {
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

void Canvas2D::blendPixel(int x, int y, float sr, float sg, float sb, float sa) {
    if (!clipStack_.empty()) {
        uint8_t m = clipStack_.back()[static_cast<size_t>(y) * width_ + x];
        if (m == 0) return;
        sa *= (m * (1.0f / 255.0f));
    }
    blendPixelNoClip(x, y, sr, sg, sb, sa);
}

bool Canvas2D::buildScanEdges(const Path2D& path, int& outMinX, int& outMinY, int& outMaxX, int& outMaxY) {
    edges_.clear();
    if (width_ <= 0 || height_ <= 0 || path.empty()) return false;

    float minX = std::numeric_limits<float>::max();
    float minY = std::numeric_limits<float>::max();
    float maxX = std::numeric_limits<float>::lowest();
    float maxY = std::numeric_limits<float>::lowest();

    for (const auto& sp : path.subpaths) {
        size_t n = sp.pts.size();
        if (n < 3) continue;
        Vec2 prev = current_.transformPoint(sp.pts[n - 1]);
        for (size_t i = 0; i < n; ++i) {
            Vec2 cur = current_.transformPoint(sp.pts[i]);
            minX = std::min(minX, cur.x);
            minY = std::min(minY, cur.y);
            maxX = std::max(maxX, cur.x);
            maxY = std::max(maxY, cur.y);

            float dy = cur.y - prev.y;
            if (std::abs(dy) > 1e-5f) {
                ScanEdge e;
                if (dy > 0.0f) {
                    e.y0 = prev.y;
                    e.y1 = cur.y;
                    e.x0 = prev.x;
                    e.invSlope = (cur.x - prev.x) / dy;
                    e.dir = 1;
                } else {
                    e.y0 = cur.y;
                    e.y1 = prev.y;
                    e.x0 = cur.x;
                    e.invSlope = (prev.x - cur.x) / (-dy);
                    e.dir = -1;
                }
                if (e.y1 > 0.0f && e.y0 < static_cast<float>(height_)) {
                    edges_.push_back(e);
                }
            }
            prev = cur;
        }
    }

    if (edges_.empty()) return false;
    outMinX = std::max(0, static_cast<int>(std::floor(minX)));
    outMinY = std::max(0, static_cast<int>(std::floor(minY)));
    outMaxX = std::min(width_ - 1, static_cast<int>(std::ceil(maxX)));
    outMaxY = std::min(height_ - 1, static_cast<int>(std::ceil(maxY)));
    return (outMinX <= outMaxX && outMinY <= outMaxY);
}

void Canvas2D::computeRowCoverage(int y, int minX, int spanW) {
    constexpr int kSubSamples = 8;
    constexpr float kInvSub = 1.0f / static_cast<float>(kSubSamples);

    if (rowCov_.size() < static_cast<size_t>(spanW)) {
        rowCov_.resize(static_cast<size_t>(spanW));
    }
    std::fill_n(rowCov_.data(), spanW, 0.0f);

    float maxXf = static_cast<float>(minX + spanW);
    float minXf = static_cast<float>(minX);

    for (int s = 0; s < kSubSamples; ++s) {
        float sy = static_cast<float>(y) + (static_cast<float>(s) + 0.5f) * kInvSub;
        crossings_.clear();
        for (const auto& e : edges_) {
            if (e.y0 <= sy && e.y1 > sy) {
                crossings_.push_back({e.x0 + (sy - e.y0) * e.invSlope, e.dir});
            }
        }
        if (crossings_.size() < 2) continue;
        std::sort(crossings_.begin(), crossings_.end(),
                  [](const Crossing& a, const Crossing& b) { return a.x < b.x; });

        int winding = 0;
        float spanStart = 0.0f;
        for (const auto& c : crossings_) {
            bool wasIn = (winding != 0);
            winding += c.dir;
            bool nowIn = (winding != 0);
            if (!wasIn && nowIn) {
                spanStart = c.x;
            } else if (wasIn && !nowIn) {
                float xa = std::max(minXf, spanStart);
                float xb = std::min(maxXf, c.x);
                if (xb <= xa) continue;
                int ix0 = static_cast<int>(std::floor(xa)) - minX;
                int ix1 = static_cast<int>(std::floor(xb)) - minX;
                if (ix0 < 0) ix0 = 0;
                if (ix1 >= spanW) ix1 = spanW - 1;
                if (ix0 == ix1) {
                    rowCov_[ix0] += (xb - xa) * kInvSub;
                } else {
                    float leftEnd = static_cast<float>(minX + ix0 + 1);
                    rowCov_[ix0] += (leftEnd - xa) * kInvSub;
                    for (int ix = ix0 + 1; ix < ix1; ++ix) {
                        rowCov_[ix] += kInvSub;
                    }
                    float rightStart = static_cast<float>(minX + ix1);
                    rowCov_[ix1] += (xb - rightStart) * kInvSub;
                }
            }
        }
    }
}

void Canvas2D::pushClip(const Path2D& path) {
    const size_t total = static_cast<size_t>(width_) * height_;
    std::vector<uint8_t> mask;
    if (!clipPool_.empty()) {
        mask = std::move(clipPool_.back());
        clipPool_.pop_back();
        mask.resize(total);
        std::fill_n(mask.data(), total, static_cast<uint8_t>(0));
    } else {
        mask.assign(total, 0);
    }
    int minX, minY, maxX, maxY;
    if (buildScanEdges(path, minX, minY, maxX, maxY)) {
        int spanW = maxX - minX + 1;
        for (int y = minY; y <= maxY; ++y) {
            computeRowCoverage(y, minX, spanW);
            uint8_t* dst = mask.data() + static_cast<size_t>(y) * width_ + minX;
            for (int i = 0; i < spanW; ++i) {
                float c = clampf(rowCov_[i], 0.0f, 1.0f);
                dst[i] = static_cast<uint8_t>(c * 255.0f + 0.5f);
            }
        }
    }
    if (!clipStack_.empty()) {
        const auto& prev = clipStack_.back();
        for (size_t i = 0; i < total; ++i) {
            mask[i] = static_cast<uint8_t>((static_cast<uint32_t>(mask[i]) * prev[i] + 127u) / 255u);
        }
    }
    clipStack_.push_back(std::move(mask));
}

void Canvas2D::popClip() {
    if (!clipStack_.empty()) {
        if (clipPool_.empty()) {
            clipPool_.push_back(std::move(clipStack_.back()));
        }
        clipStack_.pop_back();
    }
}

void Canvas2D::fillPath(const Path2D& path, ColorF color) {
    if (color.a <= 0.001f) return;
    int minX, minY, maxX, maxY;
    if (!buildScanEdges(path, minX, minY, maxX, maxY)) return;
    int spanW = maxX - minX + 1;
    const uint8_t* clip = clipStack_.empty() ? nullptr : clipStack_.back().data();

    for (int y = minY; y <= maxY; ++y) {
        computeRowCoverage(y, minX, spanW);
        size_t rowOff = static_cast<size_t>(y) * width_;
        for (int i = 0; i < spanW; ++i) {
            float cov = rowCov_[i];
            if (cov <= 0.001f) continue;
            float sa = color.a * std::min(1.0f, cov);
            if (clip) {
                uint8_t m = clip[rowOff + minX + i];
                if (m == 0) continue;
                sa *= (m * (1.0f / 255.0f));
            }
            blendPixelNoClip(minX + i, y, color.r, color.g, color.b, sa);
        }
    }
}

void Canvas2D::fillPathLinear(const Path2D& path, const LinearGradient& grad) {
    int minX, minY, maxX, maxY;
    if (!buildScanEdges(path, minX, minY, maxX, maxY)) return;
    int spanW = maxX - minX + 1;
    const uint8_t* clip = clipStack_.empty() ? nullptr : clipStack_.back().data();

    Mat2D inv;
    bool useInv = current_.invert(inv);
    Vec2 gp0 = useInv ? grad.p0 : current_.transformPoint(grad.p0);
    Vec2 gp1 = useInv ? grad.p1 : current_.transformPoint(grad.p1);
    Vec2 gd = gp1 - gp0;
    float denom = gd.x * gd.x + gd.y * gd.y;
    if (denom <= 1e-6f) {
        fillPath(path, grad.c0);
        return;
    }
    float invDenom = 1.0f / denom;

    for (int y = minY; y <= maxY; ++y) {
        computeRowCoverage(y, minX, spanW);
        size_t rowOff = static_cast<size_t>(y) * width_;
        float sy = static_cast<float>(y) + 0.5f;
        for (int i = 0; i < spanW; ++i) {
            float cov = rowCov_[i];
            if (cov <= 0.001f) continue;
            int px = minX + i;
            float mFac = 1.0f;
            if (clip) {
                uint8_t m = clip[rowOff + px];
                if (m == 0) continue;
                mFac = m * (1.0f / 255.0f);
            }
            Vec2 sp{static_cast<float>(px) + 0.5f, sy};
            Vec2 pt = useInv ? inv.transformPoint(sp) : sp;
            float t = ((pt.x - gp0.x) * gd.x + (pt.y - gp0.y) * gd.y) * invDenom;
            ColorF col = grad.sample(t);
            blendPixelNoClip(px, y, col.r, col.g, col.b, col.a * std::min(1.0f, cov) * mFac);
        }
    }
}

void Canvas2D::fillPathRadial(const Path2D& path, const RadialGradient& grad) {
    int minX, minY, maxX, maxY;
    if (!buildScanEdges(path, minX, minY, maxX, maxY)) return;
    int spanW = maxX - minX + 1;
    const uint8_t* clip = clipStack_.empty() ? nullptr : clipStack_.back().data();

    Mat2D inv;
    bool useInv = current_.invert(inv);
    Vec2 gc = useInv ? grad.center : current_.transformPoint(grad.center);
    float r = std::max(0.001f, useInv ? grad.radius : (grad.radius * maxTransformScale(current_)));
    float invR = 1.0f / r;

    for (int y = minY; y <= maxY; ++y) {
        computeRowCoverage(y, minX, spanW);
        size_t rowOff = static_cast<size_t>(y) * width_;
        float sy = static_cast<float>(y) + 0.5f;
        for (int i = 0; i < spanW; ++i) {
            float cov = rowCov_[i];
            if (cov <= 0.001f) continue;
            int px = minX + i;
            float mFac = 1.0f;
            if (clip) {
                uint8_t m = clip[rowOff + px];
                if (m == 0) continue;
                mFac = m * (1.0f / 255.0f);
            }
            Vec2 sp{static_cast<float>(px) + 0.5f, sy};
            Vec2 pt = useInv ? inv.transformPoint(sp) : sp;
            float t = length2(pt - gc) * invR;
            ColorF col = grad.sample(t);
            blendPixelNoClip(px, y, col.r, col.g, col.b, col.a * std::min(1.0f, cov) * mFac);
        }
    }
}

void Canvas2D::strokePath(const Path2D& path, float width, ColorF color, bool roundCap, bool /*roundJoin*/) {
    if (width <= 0.0f || color.a <= 0.001f || width_ <= 0 || height_ <= 0 || path.empty()) return;

    float scale = avgTransformScale(current_);
    float half = width * scale * 0.5f;
    float feather = 1.1f;
    float pad = half + feather + 1.0f;

    float minX = std::numeric_limits<float>::max();
    float minY = std::numeric_limits<float>::max();
    float maxX = std::numeric_limits<float>::lowest();
    float maxY = std::numeric_limits<float>::lowest();

    bool anySeg = false;
    for (const auto& sp : path.subpaths) {
        if (sp.pts.size() < 2) continue;
        anySeg = true;
        for (const auto& lp : sp.pts) {
            Vec2 p = current_.transformPoint(lp);
            minX = std::min(minX, p.x);
            minY = std::min(minY, p.y);
            maxX = std::max(maxX, p.x);
            maxY = std::max(maxY, p.y);
        }
    }
    if (!anySeg) return;

    int bx0 = std::max(0, static_cast<int>(std::floor(minX - pad)));
    int by0 = std::max(0, static_cast<int>(std::floor(minY - pad)));
    int bx1 = std::min(width_ - 1, static_cast<int>(std::ceil(maxX + pad)));
    int by1 = std::min(height_ - 1, static_cast<int>(std::ceil(maxY + pad)));
    if (bx0 > bx1 || by0 > by1) return;

    int bw = bx1 - bx0 + 1;
    int bh = by1 - by0 + 1;
    size_t bufSz = static_cast<size_t>(bw) * bh;
    if (strokeCov_.size() < bufSz) strokeCov_.resize(bufSz);
    std::fill_n(strokeCov_.data(), bufSz, 0.0f);

    const float invFeather = 1.0f / feather;
    auto rasterSeg = [&](Vec2 a, Vec2 b, bool capA, bool capB) {
        int sx0 = std::max(bx0, static_cast<int>(std::floor(std::min(a.x, b.x) - pad)));
        int sy0 = std::max(by0, static_cast<int>(std::floor(std::min(a.y, b.y) - pad)));
        int sx1 = std::min(bx1, static_cast<int>(std::ceil(std::max(a.x, b.x) + pad)));
        int sy1 = std::min(by1, static_cast<int>(std::ceil(std::max(a.y, b.y) + pad)));
        Vec2 ab = b - a;
        float denom = ab.x * ab.x + ab.y * ab.y;
        bool degen = (denom <= 1e-6f);
        float segLen = degen ? 0.0f : std::sqrt(denom);
        float invLen = degen ? 0.0f : (1.0f / segLen);

        for (int y = sy0; y <= sy1; ++y) {
            float py = static_cast<float>(y) + 0.5f;
            size_t row = static_cast<size_t>(y - by0) * bw;
            for (int x = sx0; x <= sx1; ++x) {
                float px = static_cast<float>(x) + 0.5f;
                float d;
                if (degen) {
                    if (!roundCap) continue;
                    d = std::hypot(px - a.x, py - a.y) - half;
                } else {
                    float rx = px - a.x;
                    float ry = py - a.y;
                    float proj = (rx * ab.x + ry * ab.y) * invLen;
                    if (!roundCap && ((!capA && proj < 0.0f) || (!capB && proj > segLen))) {
                        continue;
                    }
                    float t = clampf(proj * invLen, 0.0f, 1.0f);
                    float dx = rx - ab.x * t;
                    float dy = ry - ab.y * t;
                    d = std::hypot(dx, dy) - half;
                }
                float cov = clampf(0.5f - d * invFeather, 0.0f, 1.0f);
                if (cov > strokeCov_[row + (x - bx0)]) {
                    strokeCov_[row + (x - bx0)] = cov;
                }
            }
        }
    };

    for (const auto& sp : path.subpaths) {
        size_t n = sp.pts.size();
        if (n < 2) continue;
        size_t segCount = sp.closed ? n : (n - 1);
        for (size_t i = 0; i < segCount; ++i) {
            Vec2 a = current_.transformPoint(sp.pts[i]);
            Vec2 b = current_.transformPoint(sp.pts[(i + 1) % n]);
            rasterSeg(a, b, sp.closed || roundCap || i > 0, sp.closed || roundCap || i + 1 < segCount);
        }
    }

    const uint8_t* clip = clipStack_.empty() ? nullptr : clipStack_.back().data();
    for (int y = by0; y <= by1; ++y) {
        size_t covRow = static_cast<size_t>(y - by0) * bw;
        size_t pixRow = static_cast<size_t>(y) * width_;
        for (int x = bx0; x <= bx1; ++x) {
            float cov = strokeCov_[covRow + (x - bx0)];
            if (cov <= 0.001f) continue;
            float sa = color.a * cov;
            if (clip) {
                uint8_t m = clip[pixRow + x];
                if (m == 0) continue;
                sa *= (m * (1.0f / 255.0f));
            }
            blendPixelNoClip(x, y, color.r, color.g, color.b, sa);
        }
    }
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

void Canvas2D::fillSoftShadowEllipse(Vec2 center, float rx, float ry, ColorF color) {
    if (rx <= 0.0f || ry <= 0.0f || color.a <= 0.001f) return;
    Mat2D inv;
    if (!current_.invert(inv)) return;
    int x0, y0, x1, y1;
    if (!computeScreenBounds(center.x - rx, center.y - ry,
                             center.x + rx, center.y + ry,
                             x0, y0, x1, y1)) return;
    const float invRx = 1.0f / rx;
    const float invRy = 1.0f / ry;
    const uint8_t* clip = clipStack_.empty() ? nullptr : clipStack_.back().data();
    const float da = inv.a * invRx;
    const float db = inv.b * invRy;
    const float premR = color.r;
    const float premG = color.g;
    const float premB = color.b;

    for (int y = y0; y <= y1; ++y) {
        Vec2 lp = inv.transformPoint({static_cast<float>(x0) + 0.5f, static_cast<float>(y) + 0.5f});
        float nx = (lp.x - center.x) * invRx;
        float ny = (lp.y - center.y) * invRy;
        size_t rowOff = static_cast<size_t>(y) * width_;
        for (int x = x0; x <= x1; ++x) {
            float r2 = nx * nx + ny * ny;
            if (r2 < 1.0f) {
                float fall = 1.0f - r2;
                float sa = color.a * fall * fall;
                if (sa > 0.002f) {
                    if (clip) {
                        uint8_t m = clip[rowOff + x];
                        if (m == 0) { nx += da; ny += db; continue; }
                        sa *= (m * (1.0f / 255.0f));
                    }
                    blendPixelNoClip(x, y, premR, premG, premB, sa);
                }
            }
            nx += da;
            ny += db;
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
    Path2D path;
    path.moveTo(p0);
    path.cubicTo(p1, p2, p3, segments);
    strokePath(path, width, color, true, true);
}

void Canvas2D::fillPolygon(const Vec2* pts, size_t count, ColorF color) {
    if (!pts || count < 3 || color.a <= 0.001f) return;
    Path2D path;
    path.moveTo(pts[0]);
    for (size_t i = 1; i < count; ++i) path.lineTo(pts[i]);
    path.closePath();
    fillPath(path, color);
}

void Canvas2D::strokePolygon(const Vec2* pts, size_t count, float width, ColorF color, bool closed) {
    if (!pts || count < 2 || width <= 0.0f || color.a <= 0.001f) return;
    Path2D path;
    path.moveTo(pts[0]);
    for (size_t i = 1; i < count; ++i) path.lineTo(pts[i]);
    if (closed) path.closePath();
    strokePath(path, width, color, true, true);
}

void edt1dSquared(const float* f, int n, float* d, int* v, float* z) {
    int k = 0;
    v[0] = 0;
    z[0] = -1e20f;
    z[1] = 1e20f;
    for (int q = 1; q < n; ++q) {
        float fq = f[q] + static_cast<float>(q * q);
        float s = 0.0f;
        while (true) {
            int vk = v[k];
            float fvk = f[vk] + static_cast<float>(vk * vk);
            s = (fq - fvk) / static_cast<float>(2 * q - 2 * vk);
            if (s <= z[k]) {
                --k;
            } else {
                break;
            }
        }
        ++k;
        v[k] = q;
        z[k] = s;
        z[k + 1] = 1e20f;
    }
    k = 0;
    for (int q = 0; q < n; ++q) {
        while (z[k + 1] < static_cast<float>(q)) ++k;
        float diff = static_cast<float>(q - v[k]);
        d[q] = diff * diff + f[v[k]];
    }
}

void SpriteSurfaceMap::buildFromPbgra(int w, int h, const uint8_t* pbgra) {
    data.clear();
    colorUv = {0, 0, 1, 1};
    if (w <= 0 || h <= 0 || !pbgra) return;
    constexpr int D = kDim;
    constexpr int N = D * D;
    float alpha64[N]{};
    int left = w, top = h, right = 0, bottom = 0;

    for (int y = 0; y < D; ++y) {
        int sy0 = (y * h) / D;
        int sy1 = std::max(sy0 + 1, ((y + 1) * h) / D);
        sy1 = std::min(sy1, h);
        for (int x = 0; x < D; ++x) {
            int sx0 = (x * w) / D;
            int sx1 = std::max(sx0 + 1, ((x + 1) * w) / D);
            sx1 = std::min(sx1, w);
            uint32_t sumA = 0;
            uint32_t cnt = 0;
            for (int sy = sy0; sy < sy1; ++sy) {
                const uint8_t* row = pbgra + static_cast<size_t>(sy) * w * 4;
                for (int sx = sx0; sx < sx1; ++sx) {
                    sumA += row[sx * 4 + 3];
                    ++cnt;
                }
            }
            if (sumA) {
                left = std::min(left, sx0);
                right = std::max(right, sx1);
                top = std::min(top, sy0);
                bottom = std::max(bottom, sy1);
            }
            alpha64[y * D + x] = (cnt > 0) ? (static_cast<float>(sumA) / (255.0f * static_cast<float>(cnt))) : 0.0f;
        }
    }
    if (right > left && bottom > top) {
        colorUv = {float(left) / w, float(top) / h, float(right) / w, float(bottom) / h};
    }

    float fGrid[N]{};
    float dTemp[N]{};
    float d2[N]{};
    int minY = D, maxY = -1;
    for (int y = 0; y < D; ++y) {
        for (int x = 0; x < D; ++x) {
            float a = alpha64[y * D + x];
            if (a >= 0.14f) {
                fGrid[y * D + x] = 1e9f;
                if (y < minY) minY = y;
                if (y > maxY) maxY = y;
            } else {
                fGrid[y * D + x] = 0.0f;
            }
        }
    }
    if (maxY < minY) return;

    float fBuf[D]{}, dBuf[D]{}, zBuf[D + 1]{};
    int vBuf[D]{};
    // Column pass
    for (int x = 0; x < D; ++x) {
        for (int y = 0; y < D; ++y) fBuf[y] = fGrid[y * D + x];
        edt1dSquared(fBuf, D, dBuf, vBuf, zBuf);
        for (int y = 0; y < D; ++y) dTemp[y * D + x] = dBuf[y];
    }
    // Row pass
    float dMax = 4.0f;
    for (int y = 0; y < D; ++y) {
        for (int x = 0; x < D; ++x) fBuf[x] = dTemp[y * D + x];
        edt1dSquared(fBuf, D, dBuf, vBuf, zBuf);
        for (int x = 0; x < D; ++x) {
            float dist = std::sqrt(std::min(dBuf[x], static_cast<float>(D * D)));
            if (fGrid[y * D + x] <= 0.0f) dist = 0.0f;
            d2[y * D + x] = dist;
            if (dist > dMax) dMax = dist;
        }
    }

    float hRaw[N]{};
    float hTmp[N]{};
    float hSmooth[N]{};
    const float invDNorm = 1.0f / std::max(4.0f, dMax * 0.82f);
    const float spanY = static_cast<float>(std::max(1, maxY - minY));
    auto rowFullness = [&](int y) -> float {
        float vNorm = clampf(static_cast<float>(y - minY) / spanY, 0.0f, 1.0f);
        if (vNorm <= 0.54f) return 1.0f;
        float t = clampf((vNorm - 0.54f) / 0.34f, 0.0f, 1.0f);
        return (t < 0.5f) ? lerpf(1.00f, 0.88f, t * 2.0f) : lerpf(0.88f, 0.50f, (t - 0.5f) * 2.0f);
    };
    for (int y = 0; y < D; ++y) {
        float fullness = rowFullness(y);
        for (int x = 0; x < D; ++x) {
            int idx = y * D + x;
            float dn = clampf(d2[idx] * invDNorm, 0.0f, 1.0f);
            float dome = std::sqrt(std::max(0.0f, dn * (2.0f - dn)));
            hRaw[idx] = dome * fullness * smoothstep(0.08f, 0.45f, alpha64[idx]);
        }
    }

    static constexpr float kKern[5] = {1.0f / 16.0f, 4.0f / 16.0f, 6.0f / 16.0f, 4.0f / 16.0f, 1.0f / 16.0f};
    std::memcpy(hSmooth, hRaw, sizeof(hRaw));
    for (int pass = 0; pass < 2; ++pass) {
        for (int y = 0; y < D; ++y) {
            for (int x = 0; x < D; ++x) {
                float acc = 0.0f;
                for (int k = -2; k <= 2; ++k) {
                    int sx = std::clamp(x + k, 0, D - 1);
                    acc += hSmooth[y * D + sx] * kKern[k + 2];
                }
                hTmp[y * D + x] = acc;
            }
        }
        for (int y = 0; y < D; ++y) {
            for (int x = 0; x < D; ++x) {
                float acc = 0.0f;
                for (int k = -2; k <= 2; ++k) {
                    int sy = std::clamp(y + k, 0, D - 1);
                    acc += hTmp[sy * D + x] * kKern[k + 2];
                }
                hSmooth[y * D + x] = acc;
            }
        }
    }

    data.resize(static_cast<size_t>(N * 4));
    for (int y = 0; y < D; ++y) {
        int ym = std::max(0, y - 1);
        int yp = std::min(D - 1, y + 1);
        float fullness = rowFullness(y);
        for (int x = 0; x < D; ++x) {
            int xm = std::max(0, x - 1);
            int xp = std::min(D - 1, x + 1);
            int idx = y * D + x;
            float gx = (hSmooth[y * D + xp] - hSmooth[y * D + xm]) * 3.6f;
            float gy = (hSmooth[yp * D + x] - hSmooth[ym * D + x]) * 3.6f;
            float nx = -gx;
            float ny = -gy;
            float nz = 1.0f;
            float invLen = 1.0f / std::max(1e-5f, std::sqrt(nx * nx + ny * ny + nz * nz));
            nx *= invLen;
            ny *= invLen;
            nz *= invLen;
            // Bounded-slope curve avoids infinite d(depth)/du at silhouette edges;
            // normals still come from smoothed dome hSmooth.
            float dn = clampf(d2[idx] * invDNorm, 0.0f, 1.0f);
            float depth = dn * (2.0f - dn) * fullness * smoothstep(0.10f, 0.50f, alpha64[idx]);

            uint8_t* dst = data.data() + static_cast<size_t>(idx) * 4;
            dst[0] = static_cast<uint8_t>(std::clamp(static_cast<int>(std::round((nx * 0.5f + 0.5f) * 255.0f)), 0, 255));
            dst[1] = static_cast<uint8_t>(std::clamp(static_cast<int>(std::round((ny * 0.5f + 0.5f) * 255.0f)), 0, 255));
            dst[2] = static_cast<uint8_t>(std::clamp(static_cast<int>(std::round(clampf(nz, 0.0f, 1.0f) * 255.0f)), 0, 255));
            dst[3] = static_cast<uint8_t>(std::clamp(static_cast<int>(std::round(clampf(depth, 0.0f, 1.0f) * 255.0f)), 0, 255));
        }
    }
}

void SpriteMipChain::build(int w, int h, std::vector<uint8_t> basePbgra) {
    levels.clear();
    if (w <= 0 || h <= 0 || basePbgra.size() < static_cast<size_t>(w) * h * 4) return;
    levels.push_back(Level{w, h, std::move(basePbgra)});
    for (int lvl = 0; lvl < 2; ++lvl) {
        const Level& prev = levels.back();
        if (prev.width < 24 || prev.height < 24) break;
        int nw = std::max(1, (prev.width + 1) / 2);
        int nh = std::max(1, (prev.height + 1) / 2);
        std::vector<uint8_t> next(static_cast<size_t>(nw) * nh * 4, 0);
        for (int y = 0; y < nh; ++y) {
            int sy0 = y * 2;
            int sy1 = std::min(prev.height - 1, sy0 + 1);
            for (int x = 0; x < nw; ++x) {
                int sx0 = x * 2;
                int sx1 = std::min(prev.width - 1, sx0 + 1);
                uint32_t sb = 0, sg = 0, sr = 0, sa = 0;
                const int cnt = 4;
                const int coords[4][2] = {{sx0, sy0}, {sx1, sy0}, {sx0, sy1}, {sx1, sy1}};
                for (int k = 0; k < cnt; ++k) {
                    const uint8_t* p = prev.pbgra.data() + (static_cast<size_t>(coords[k][1]) * prev.width + coords[k][0]) * 4;
                    sb += p[0]; sg += p[1]; sr += p[2]; sa += p[3];
                }
                uint8_t* dp = next.data() + (static_cast<size_t>(y) * nw + x) * 4;
                dp[0] = static_cast<uint8_t>((sb + 2) >> 2);
                dp[1] = static_cast<uint8_t>((sg + 2) >> 2);
                dp[2] = static_cast<uint8_t>((sr + 2) >> 2);
                dp[3] = static_cast<uint8_t>((sa + 2) >> 2);
            }
        }
        levels.push_back(Level{nw, nh, std::move(next)});
    }
}

const SpriteMipChain::Level& SpriteMipChain::selectForScale(float dstOverSrc) const {
    if (levels.size() <= 1 || dstOverSrc >= 0.58f) return levels[0];
    if (levels.size() >= 3 && dstOverSrc < 0.30f) return levels[2];
    return levels[1];
}

void Canvas2D::drawSprite(const SpriteFrame& frame, RectF dstLocal, float alpha, bool nearestNeighbor) {
    if (frame.pbgra.empty()) return;
    drawPbgra(frame.pbgra.data(), frame.width, frame.height, dstLocal, alpha, nearestNeighbor);
}

void Canvas2D::drawPbgra(const uint8_t* src, int sw, int sh, RectF dstLocal, float alpha, bool nearestNeighbor) {
    SpriteBlitOptions opts{};
    opts.alpha = alpha;
    opts.filter = nearestNeighbor ? SpriteFilterMode::Nearest : SpriteFilterMode::Bilinear;
    drawPbgraBlit(src, sw, sh, dstLocal, opts);
}

void Canvas2D::drawPbgraBlit(const uint8_t* src, int sw, int sh, RectF dstLocal, const SpriteBlitOptions& opts) {
    if (!src || sw <= 0 || sh <= 0 || opts.alpha <= 0.002f) return;
    float dstW = dstLocal.width();
    float dstH = dstLocal.height();
    if (dstW <= 0.0f || dstH <= 0.0f) return;

    Mat2D inv;
    if (!current_.invert(inv)) return;

    const SpriteVolumetricParams& vol = opts.volumetric;
    const bool hasBodyWarp = (vol.bodyMode > 0.5f);
    float padX = 0.0f;
    if (opts.rowWarps && opts.rowWarpCount > 0) {
        for (int i = 0; i < opts.rowWarpCount; ++i) {
            padX = std::max(padX, std::abs(opts.rowWarps[i].dxLocal) + dstW * std::abs(opts.rowWarps[i].scaleX - 1.0f) * 0.55f);
        }
    }
    if (hasBodyWarp) {
        const float maxBodySx = (vol.bodyMode >= 1.5f) ? 1.31f : 1.20f;
        const float ratio = maxBodySx / std::max(0.4f, vol.bodyWidthPad);
        if (ratio > 1.0f) {
            padX += dstW * (ratio - 1.0f) * 0.75f;
        }
    }

    int x0, y0, x1, y1;
    if (!computeScreenBounds(dstLocal.left - padX, dstLocal.top, dstLocal.right + padX, dstLocal.bottom,
                             x0, y0, x1, y1)) return;
    const float lightCenterX = 0.5f * float(x0 + x1);
    // Keep the warp and lighting in the body's coordinate system. Only reduce
    // the raster work for sparse layers, especially hair and tails.
    if (vol.surface && vol.surface->valid()) {
        const RectF uv = vol.surface->colorUv;
        if (uv.width() * uv.height() < 0.75f) {
            // Allow for bilinear taps, odd mip dimensions and depth parallax.
            const float du = 2.0f / sw + std::min(0.155f, 0.185f * std::abs(vol.parallaxStrength));
            const float dv = 2.0f / sh + std::min(0.100f, 0.115f * std::abs(vol.parallaxStrength));
            float u0 = uv.left - du - padX / dstW, u1 = uv.right + du + padX / dstW;
            float v0 = uv.top - dv, v1 = uv.bottom + dv;
            if (hasBodyWarp) {
                const float pivot = clampf(-dstLocal.left / dstW, 0.25f, 0.75f);
                const float widthPad = std::max(0.4f, vol.bodyWidthPad);
                // The width curve blends leg, torso and head widths plus cheek boost.
                u0 = pivot + (u0 - pivot) * (u0 < pivot ? 1.31f : 0.92f) / widthPad;
                u1 = pivot + (u1 - pivot) * (u1 > pivot ? 1.31f : 0.92f) / widthPad;
                auto inverseV = [&](float v, bool upper) {
                    if (v <= 0 || v >= 0.9999f) return v <= 0 ? 0.0f : 1.0f;
                    float lo = 0.0f, hi = 1.0f;
                    for (int i = 0; i < 10; ++i) {
                        const float mid = 0.5f * (lo + hi);
                        if (warpBodyV(mid, vol.bodyMode) < v) lo = mid;
                        else hi = mid;
                    }
                    return upper ? hi : lo;
                };
                v0 = inverseV(v0, false);
                v1 = inverseV(v1, true);
            }
            int l, t, r, b;
            if (!computeScreenBounds(dstLocal.left + u0 * dstW, dstLocal.top + v0 * dstH,
                                     dstLocal.left + u1 * dstW, dstLocal.top + v1 * dstH, l, t, r, b)) return;
            x0 = std::max(x0, l); x1 = std::min(x1, r);
            y0 = std::max(y0, t); y1 = std::min(y1, b);
            if (x0 > x1 || y0 > y1) return;
        }
    }

    const uint8_t* clip = clipStack_.empty() ? nullptr : clipStack_.back().data();
    const float invDstW = 1.0f / dstW;
    const float invDstH = 1.0f / dstH;
    const float duDx = inv.a * invDstW;
    const float dvDx = inv.b * invDstH;
    const float effScale = maxTransformScale(current_);
    const float dstPxPerSrcX = std::max(1.0f, (dstW * effScale) / static_cast<float>(sw));
    const float dstPxPerSrcY = std::max(1.0f, (dstH * effScale) / static_cast<float>(sh));
    const int alphaQ = std::clamp(static_cast<int>(std::round(clampf(opts.alpha, 0.0f, 1.0f) * 255.0f)), 0, 255);
    if (alphaQ <= 0) return;
    const int desatQ = std::clamp(static_cast<int>(std::round(clampf(opts.desaturate, 0.0f, 1.0f) * 255.0f)), 0, 255);
    const bool hasWarp = (opts.rowWarps && opts.rowWarpCount > 0);
    const bool hasVol = (vol.surface && vol.surface->valid());
    const uint8_t* surfData = hasVol ? vol.surface->data.data() : nullptr;
    const float centerLocalX = (dstLocal.left + dstLocal.right) * 0.5f;
    const float uPivot = clampf(-dstLocal.left * invDstW, 0.25f, 0.75f);

    auto sharpFrac = [](float f, float sharpness) -> float {
        return clampf((f - 0.5f) * sharpness + 0.5f, 0.0f, 1.0f);
    };

    auto sampleSurfDepth = [&](float sampleU, float sampleV) -> float {
        constexpr int kDim = SpriteSurfaceMap::kDim;
        constexpr int kMaxIdx = kDim - 1;
        constexpr float kDimF = static_cast<float>(kDim);
        float fx = sampleU * kDimF - 0.5f;
        float fy = sampleV * kDimF - 0.5f;
        int ix0 = static_cast<int>(std::floor(fx));
        int iy0 = static_cast<int>(std::floor(fy));
        float tx = fx - static_cast<float>(ix0);
        float ty = fy - static_cast<float>(iy0);
        int xA = std::clamp(ix0, 0, kMaxIdx);
        int xB = std::clamp(ix0 + 1, 0, kMaxIdx);
        int yA = std::clamp(iy0, 0, kMaxIdx);
        int yB = std::clamp(iy0 + 1, 0, kMaxIdx);
        float d00 = static_cast<float>(surfData[(static_cast<size_t>(yA) * kDim + xA) * 4 + 3]);
        float d10 = static_cast<float>(surfData[(static_cast<size_t>(yA) * kDim + xB) * 4 + 3]);
        float d01 = static_cast<float>(surfData[(static_cast<size_t>(yB) * kDim + xA) * 4 + 3]);
        float d11 = static_cast<float>(surfData[(static_cast<size_t>(yB) * kDim + xB) * 4 + 3]);
        return lerpf(lerpf(d00, d10, tx), lerpf(d01, d11, tx), ty) * (1.0f / 255.0f);
    };

    auto sampleColor = [&](float sampleU, float sampleV,
                           uint32_t& outB, uint32_t& outG, uint32_t& outR, uint32_t& outA) {
        outB = 0; outG = 0; outR = 0; outA = 0;
        if (opts.filter == SpriteFilterMode::Nearest) {
            int ix = std::clamp(static_cast<int>(sampleU * sw), 0, sw - 1);
            int iy = std::clamp(static_cast<int>(sampleV * sh), 0, sh - 1);
            const uint8_t* p = src + (static_cast<size_t>(iy) * sw + ix) * 4;
            outB = p[0]; outG = p[1]; outR = p[2]; outA = p[3];
            return;
        }
        float fx = sampleU * sw - 0.5f;
        float fy = sampleV * sh - 0.5f;
        int ix0 = static_cast<int>(fx + 1024.0f) - 1024;
        int iy0 = static_cast<int>(fy + 1024.0f) - 1024;
        float tx = fx - static_cast<float>(ix0);
        float ty = fy - static_cast<float>(iy0);
        if (opts.filter == SpriteFilterMode::SharpBilinear) {
            tx = sharpFrac(tx, dstPxPerSrcX);
            ty = sharpFrac(ty, dstPxPerSrcY);
        }
        int txQ = static_cast<int>(tx * 256.0f + 0.5f);
        int tyQ = static_cast<int>(ty * 256.0f + 0.5f);
        int invTx = 256 - txQ;
        int invTy = 256 - tyQ;
        int w00 = (invTx * invTy) >> 8;
        int w10 = (txQ * invTy) >> 8;
        int w01 = (invTx * tyQ) >> 8;
        int w11 = 256 - w00 - w10 - w01;

        const int ix1 = ix0 + 1;
        const int iy1 = iy0 + 1;
        if (ix0 >= 0 && iy0 >= 0 && ix1 < sw && iy1 < sh) {
            const uint8_t* p00 = src + (static_cast<size_t>(iy0) * sw + ix0) * 4;
            const uint8_t* p10 = p00 + 4;
            const uint8_t* p01 = p00 + static_cast<size_t>(sw) * 4;
            const uint8_t* p11 = p01 + 4;
            outB = (p00[0] * w00 + p10[0] * w10 + p01[0] * w01 + p11[0] * w11 + 128) >> 8;
            outG = (p00[1] * w00 + p10[1] * w10 + p01[1] * w01 + p11[1] * w11 + 128) >> 8;
            outR = (p00[2] * w00 + p10[2] * w10 + p01[2] * w01 + p11[2] * w11 + 128) >> 8;
            outA = (p00[3] * w00 + p10[3] * w10 + p01[3] * w01 + p11[3] * w11 + 128) >> 8;
            return;
        }
        auto addTap = [&](int sx, int sy_, int wgt) {
            if (wgt <= 0 || sx < 0 || sy_ < 0 || sx >= sw || sy_ >= sh) return;
            const uint8_t* p = src + (static_cast<size_t>(sy_) * sw + sx) * 4;
            outB += p[0] * wgt; outG += p[1] * wgt; outR += p[2] * wgt; outA += p[3] * wgt;
        };
        addTap(ix0, iy0, w00);
        addTap(ix1, iy0, w10);
        addTap(ix0, iy1, w01);
        addTap(ix1, iy1, w11);
        outB = (outB + 128) >> 8;
        outG = (outG + 128) >> 8;
        outR = (outR + 128) >> 8;
        outA = (outA + 128) >> 8;
    };

    // Base world-space key light (upper-left-front).
    constexpr float kKeyLenInv = 1.0f / 0.998448797f; // hypot(-0.46, -0.58, 0.67)
    const float keyX0 = -0.46f * kKeyLenInv;
    const float keyY0 = -0.58f * kKeyLenInv;
    const float keyZ0 =  0.67f * kKeyLenInv;

    auto invRotateLight = [](float x, float y, float z, float cosY, float sinY,
                             float cosP, float sinP, float flipX,
                             float& ox, float& oy, float& oz) {
        // Inverse yaw (around +Y) then inverse pitch (around +X; +pitch tilts nose toward -Y).
        float tx = x * cosY - z * sinY;
        float tz = x * sinY + z * cosY;
        oy = y * cosP + tz * sinP;
        oz = -y * sinP + tz * cosP;
        ox = tx * flipX;
    };

    const uint32_t rimCR = hasVol ? static_cast<uint32_t>(clampf(vol.rimColor.r, 0.0f, 1.0f) * 255.0f) : 0u;
    const uint32_t rimCG = hasVol ? static_cast<uint32_t>(clampf(vol.rimColor.g, 0.0f, 1.0f) * 255.0f) : 0u;
    const uint32_t rimCB = hasVol ? static_cast<uint32_t>(clampf(vol.rimColor.b, 0.0f, 1.0f) * 255.0f) : 0u;
    const int32_t shadeGainQ = hasVol ? static_cast<int32_t>(0.26f * vol.shadeStrength * 256.0f) : 0;
    const int32_t rimGainQ = hasVol ? static_cast<int32_t>(0.22f * vol.rimStrength * 256.0f) : 0;

    for (int y = y0; y <= y1; ++y) {
        Vec2 lp0 = inv.transformPoint({static_cast<float>(x0) + 0.5f, static_cast<float>(y) + 0.5f});
        float u = (lp0.x - dstLocal.left) * invDstW;
        float v = (lp0.y - dstLocal.top) * invDstH;
        size_t rowOff = static_cast<size_t>(y) * width_;
        uint8_t* dp = pixels_.data() + (rowOff + x0) * 4;

        // Per-row volumetric parameters pre-converted to Q8 integer math ONCE per scanline!
        float rowPU = 0.0f, rowPV = 0.0f;
        int32_t lkxQ = 0, lkyQ = 0, lkzQ = 256;
        int32_t lrxQ = 0, lryQ = 0, lrzQ = 0;
        int32_t vxQ = 0, vyQ = 0, vzQ = 256;
        int32_t rowAoQ = 256;
        if (hasVol) {
            float vRow = clampf(v + (lightCenterX - x0) * dvDx, 0.0f, 1.0f);
            if (hasBodyWarp) {
                vRow = warpBodyV(vRow, vol.bodyMode);
            }
            float headW = 1.0f - smoothstep(vol.neckV - 0.11f, vol.neckV + 0.11f, vRow);
            float footAnchor = 1.0f - smoothstep(0.84f, 0.98f, vRow);
            float rowYaw = clampf(lerpf(vol.bodyYawRad, vol.headYawRad, headW) * footAnchor, -0.75f, 0.75f);
            float rowPitch = clampf(lerpf(vol.bodyPitchRad, vol.headPitchRad, headW) * footAnchor, -0.45f, 0.45f);
            float cosY = std::cos(rowYaw);
            float sinY = std::sin(rowYaw);
            float cosP = std::cos(rowPitch);
            float sinP = std::sin(rowPitch);
            float flipX = (vol.flipSignX >= 0.0f) ? 1.0f : -1.0f;
            rowPU = clampf(sinY * 0.185f * vol.parallaxStrength, -0.155f, 0.155f) * flipX;
            rowPV = clampf(sinP * 0.115f * vol.parallaxStrength, -0.100f, 0.100f);
            float lkx = 0.0f, lky = 0.0f, lkz = 1.0f;
            float lrx = 0.0f, lry = 0.0f, lrz = 0.0f;
            float vx = 0.0f, vy = 0.0f, vz = 1.0f;
            invRotateLight(keyX0, keyY0, keyZ0, cosY, sinY, cosP, sinP, flipX, lkx, lky, lkz);
            float rimSide = clampf(rowYaw * 2.4f, -1.0f, 1.0f);
            float rx0 = 0.55f * rimSide - 0.25f;
            float ry0 = -0.52f;
            float rz0 = 0.42f;
            float rInv = 1.0f / std::max(1e-5f, std::sqrt(rx0 * rx0 + ry0 * ry0 + rz0 * rz0));
            invRotateLight(rx0 * rInv, ry0 * rInv, rz0 * rInv, cosY, sinY, cosP, sinP, flipX, lrx, lry, lrz);
            invRotateLight(0.0f, 0.0f, 1.0f, cosY, sinY, cosP, sinP, flipX, vx, vy, vz);
            lkxQ = static_cast<int32_t>(lkx * 256.0f);
            lkyQ = static_cast<int32_t>(lky * 256.0f);
            lkzQ = static_cast<int32_t>(lkz * 256.0f);
            lrxQ = static_cast<int32_t>(lrx * 256.0f);
            lryQ = static_cast<int32_t>(lry * 256.0f);
            lrzQ = static_cast<int32_t>(lrz * 256.0f);
            vxQ = static_cast<int32_t>(vx * 256.0f);
            vyQ = static_cast<int32_t>(vy * 256.0f);
            vzQ = static_cast<int32_t>(vz * 256.0f);
            float rowAoMul = 1.0f - 0.055f * vol.groundAo * smoothstep(0.88f, 0.99f, vRow);
            rowAoQ = static_cast<int32_t>(rowAoMul * 256.0f);
        }

        for (int x = x0; x <= x1; ++x, dp += 4, u += duDx, v += dvDx) {
            if (v < 0.0f || v >= 1.0f) continue;

            float bu = u;
            float bv = v;
            if (hasBodyWarp) {
                warpBodyCoords(u, v, uPivot, vol.bodyMode, vol.bodyWidthPad, bu, bv);
                if (bu < 0.0f || bu >= 1.0f) continue;
            }

            float su = bu;
            if (hasWarp) {
                int wIdx = std::clamp(static_cast<int>(bv * opts.rowWarpCount), 0, opts.rowWarpCount - 1);
                const SpriteRowWarp& rw = opts.rowWarps[wIdx];
                float lx = dstLocal.left + bu * dstW - rw.dxLocal;
                float invSx = 1.0f / std::max(0.25f, rw.scaleX);
                su = ((centerLocalX + (lx - centerLocalX) * invSx) - dstLocal.left) * invDstW;
            }
            if (su < 0.0f || su >= 1.0f) continue;

            const float u0 = su;
            const float v0 = bv;
            float sv = v0;
            float dNorm = 0.0f;
            if (hasVol) {
                dNorm = sampleSurfDepth(u0, v0);
                if (dNorm > 0.0f) {
                    su = clampf(u0 - dNorm * rowPU, 0.0005f, 0.9995f);
                    sv = clampf(v0 + dNorm * rowPV, 0.0005f, 0.9995f);
                }
            }

            uint32_t mQ = 255u;
            if (clip) {
                mQ = clip[rowOff + x];
                if (mQ == 0) continue;
            }
            const uint32_t ea = (mQ == 255u) ? static_cast<uint32_t>(alphaQ) : ((static_cast<uint32_t>(alphaQ) * mQ + 127u) / 255u);

            uint32_t sb = 0, sg = 0, sr = 0, sa = 0;
            sampleColor(su, sv, sb, sg, sr, sa);
            if (hasVol && dNorm > 0.0f && sa < 235u) {
                uint32_t bb = 0, bg = 0, br = 0, ba = 0;
                sampleColor(u0, v0, bb, bg, br, ba);
                const uint32_t invCa = 255u - sa;
                sb = std::min(255u, sb + ((bb * invCa + 127u) / 255u));
                sg = std::min(255u, sg + ((bg * invCa + 127u) / 255u));
                sr = std::min(255u, sr + ((br * invCa + 127u) / 255u));
                sa = std::min(255u, sa + ((ba * invCa + 127u) / 255u));
            }

            if (sa == 0) continue;

            if (hasVol) {
                int nsx = static_cast<int>(su * 64.0f) & 63;
                int nsy = static_cast<int>(sv * 64.0f) & 63;
                const uint8_t* np = surfData + ((static_cast<size_t>(nsy) << 6) + nsx) * 4;
                int nx = static_cast<int>(np[0]) * 2 - 255;
                int ny = static_cast<int>(np[1]) * 2 - 255;
                int nz = static_cast<int>(np[2]);
                int ndotl = (nx * lkxQ + ny * lkyQ + nz * lkzQ) >> 8;
                int shadeDelta = std::clamp(((ndotl - 112) * shadeGainQ) >> 8, -31, 33);
                uint32_t lightQ = static_cast<uint32_t>(std::clamp(((256 + shadeDelta) * rowAoQ) >> 8, 190, 315));
                int ndotv = std::clamp((nx * vxQ + ny * vyQ + nz * vzQ) >> 8, 0, 255);
                int fres = 255 - ndotv;
                int rimDot = (nx * lrxQ + ny * lryQ + nz * lrzQ) >> 8;
                uint32_t rimQ = (rimDot > 0)
                    ? static_cast<uint32_t>(std::min(68, (((((fres * fres) >> 8) * rimDot) >> 8) * rimGainQ) >> 8))
                    : 0u;
                uint32_t rimAdd = (rimQ * sa) >> 8;
                sr = std::min(sa, ((sr * lightQ + 128u) >> 8) + ((rimAdd * rimCR) >> 8));
                sg = std::min(sa, ((sg * lightQ + 128u) >> 8) + ((rimAdd * rimCG) >> 8));
                sb = std::min(sa, ((sb * lightQ + 128u) >> 8) + ((rimAdd * rimCB) >> 8));
            }

            if (desatQ > 0) {
                uint32_t lum = (sr * 77u + sg * 150u + sb * 29u) >> 8;
                uint32_t stone = std::min(sa, (lum * 218u + sa * 31u) >> 8);
                sr = (sr * (255u - desatQ) + stone * desatQ + 127u) / 255u;
                sg = (sg * (255u - desatQ) + stone * desatQ + 127u) / 255u;
                sb = (sb * (255u - desatQ) + stone * desatQ + 127u) / 255u;
            }

            if (ea == 255u && sa == 255u) {
                dp[0] = static_cast<uint8_t>(sb);
                dp[1] = static_cast<uint8_t>(sg);
                dp[2] = static_cast<uint8_t>(sr);
                dp[3] = 255;
                continue;
            }

            if (ea != 255u) {
                sb = (sb * ea + 127u) / 255u;
                sg = (sg * ea + 127u) / 255u;
                sr = (sr * ea + 127u) / 255u;
                sa = (sa * ea + 127u) / 255u;
                if (sa == 0) continue;
            }
            const uint32_t invA = 255u - sa;
            dp[0] = static_cast<uint8_t>(std::min(255u, sb + ((dp[0] * invA + 127u) / 255u)));
            dp[1] = static_cast<uint8_t>(std::min(255u, sg + ((dp[1] * invA + 127u) / 255u)));
            dp[2] = static_cast<uint8_t>(std::min(255u, sr + ((dp[2] * invA + 127u) / 255u)));
            dp[3] = static_cast<uint8_t>(std::min(255u, sa + ((dp[3] * invA + 127u) / 255u)));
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
        raw.push_back(0);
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
    ihdr.push_back(8);
    ihdr.push_back(6);
    ihdr.push_back(0);
    ihdr.push_back(0);
    ihdr.push_back(0);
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
    c.fillCircle({16.0f * s, 16.0f * s}, 15.0f * s, ColorF::fromHex(0xF6F6F3));
    c.fillCircle({16.0f * s, 16.0f * s}, 13.0f * s, ColorF{0.10f, 0.10f, 0.12f, 1.0f});
    c.fillCircle({16.0f * s, 16.0f * s}, 11.4f * s, accent.withAlpha(1.0f));
    c.fillEllipse({12.5f * s, 10.5f * s}, 5.2f * s, 2.5f * s, ColorF{1.0f, 1.0f, 1.0f, 0.35f});
    const Vec2 star[8] = {
        {16.0f * s, 6.8f * s}, {18.4f * s, 13.6f * s},
        {25.2f * s, 16.0f * s}, {18.4f * s, 18.4f * s},
        {16.0f * s, 25.2f * s}, {13.6f * s, 18.4f * s},
        {6.8f * s, 16.0f * s}, {13.6f * s, 13.6f * s}
    };
    c.fillPolygon(star, 8, ColorF{1.0f, 1.0f, 0.96f, 1.0f});
    return c.pixels_;
}

std::vector<uint8_t> Canvas2D::renderAccentDotPixels(int size, ColorF accent) {
    // Matches CatCursor/Windows/native/laser.h: radial glow (r=5..12),
    // crisp white outer ring (r=3.5..5), vivid theme ring (r=1.1..3.5), white center (r<1.1).
    Canvas2D c(size, size);
    const float half = size * 0.5f;
    const float toRef = 32.0f / static_cast<float>(size);
    const ColorF white = ColorF::fromHex(0xF6F6F3);
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            float r = std::hypot(static_cast<float>(x) + 0.5f - half,
                                 static_cast<float>(y) + 0.5f - half) * toRef;
            if (r >= 12.0f) continue;
            float a = (r <= 5.0f) ? 1.0f : clampf((12.0f - r) / 7.0f * 0.80f, 0.0f, 1.0f);
            ColorF col = accent;
            if (r < 1.1f) {
                col = ColorF{1.0f, 1.0f, 1.0f, 1.0f};
            } else if (r < 1.6f) {
                float t = (r - 1.1f) / 0.5f;
                col = lerpColor(ColorF{1.0f, 1.0f, 1.0f, 1.0f}, accent, t);
            } else if (r > 3.5f && r <= 5.0f) {
                float t = clampf((r - 3.5f) / 0.55f, 0.0f, 1.0f);
                col = lerpColor(accent, white, t);
            }
            c.blendPixelNoClip(x, y, col.r, col.g, col.b, a);
        }
    }
    return c.pixels_;
}

std::vector<uint8_t> Canvas2D::renderMiniArrowPixels(int size, ColorF accent) {
    Canvas2D c(size, size);
    float s = size / 32.0f;
    const Vec2 sticker[4] = {
        {0.2f * s, 0.2f * s},
        {0.8f * s, 21.8f * s},
        {8.4f * s, 16.0f * s},
        {19.8f * s, 15.2f * s}
    };
    const Vec2 outer[4] = {
        {1.3f * s, 1.4f * s},
        {1.8f * s, 19.6f * s},
        {8.2f * s, 14.6f * s},
        {17.4f * s, 13.9f * s}
    };
    const Vec2 inner[4] = {
        {2.9f * s, 3.2f * s},
        {3.3f * s, 16.5f * s},
        {7.8f * s, 12.8f * s},
        {14.2f * s, 12.3f * s}
    };
    c.fillPolygon(sticker, 4, ColorF::fromHex(0xF6F6F3));
    c.fillPolygon(outer, 4, ColorF{0.12f, 0.10f, 0.14f, 0.96f});
    c.fillPolygon(inner, 4, accent.withAlpha(1.0f));
    return c.pixels_;
}

} // namespace ac
