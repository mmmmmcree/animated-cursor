#pragma once

#include "math_utils.h"
#include "types.h"
#include <cstdint>
#include <filesystem>
#include <vector>

namespace ac {

struct SpriteFrame;

// 2D affine matrix: x' = a*x + c*y + tx, y' = b*x + d*y + ty
struct Mat2D {
    float a = 1.0f, b = 0.0f;
    float c = 0.0f, d = 1.0f;
    float tx = 0.0f, ty = 0.0f;

    static constexpr Mat2D identity() { return {1, 0, 0, 1, 0, 0}; }
    static constexpr Mat2D translate(float x, float y) { return {1, 0, 0, 1, x, y}; }
    static constexpr Mat2D scale(float sx, float sy) { return {sx, 0, 0, sy, 0, 0}; }
    static constexpr Mat2D skewX(float tanAngle) { return {1, 0, tanAngle, 1, 0, 0}; }
    static Mat2D rotate(float rad);

    // Returns lhs * rhs (apply rhs first, then lhs).
    static Mat2D multiply(const Mat2D& lhs, const Mat2D& rhs);
    bool invert(Mat2D& out) const;
    Vec2 transformPoint(Vec2 p) const { return {a * p.x + c * p.y + tx, b * p.x + d * p.y + ty}; }
};

struct Path2D {
    struct Subpath {
        std::vector<Vec2> pts;
        bool closed = false;
    };

    std::vector<Subpath> subpaths;

    void clear() { subpaths.clear(); }
    bool empty() const { return subpaths.empty(); }

    void moveTo(Vec2 p);
    void lineTo(Vec2 p);
    void quadTo(Vec2 c, Vec2 p, int segs = 10);
    void cubicTo(Vec2 c1, Vec2 c2, Vec2 p, int segs = 14);
    void arc(Vec2 c, float r, float a0, float a1, int segs = 24);
    void ellipse(Vec2 c, float rx, float ry, float rot = 0.0f, float a0 = 0.0f, float a1 = kTau, int segs = 28);
    void addCircle(Vec2 c, float r, int segs = 28);
    void addRoundedRect(RectF rc, float r, int cornerSegs = 6);
    void closePath();
};

struct LinearGradient {
    Vec2 p0{};
    Vec2 p1{};
    ColorF c0{};
    ColorF c1{};
    bool hasMid = false;
    float midT = 0.5f;
    ColorF cMid{};

    ColorF sample(float t) const;
};

struct RadialGradient {
    Vec2 center{};
    float radius = 1.0f;
    ColorF cInner{};
    ColorF cOuter{};

    ColorF sample(float t) const;
};

struct PixelStats {
    size_t opaqueCount = 0;
    int minX = 0, minY = 0, maxX = 0, maxY = 0;
    uint32_t avgR = 0, avgG = 0, avgB = 0, avgA = 0;
};

enum class SpriteFilterMode : uint8_t {
    Bilinear = 0,
    Nearest = 1,
    SharpBilinear = 2
};

struct SpriteRowWarp {
    float dxLocal = 0.0f;
    float scaleX = 1.0f;
};

struct SpriteSurfaceMap {
    static constexpr int kDim = 64;
    // Packed per-texel [nx, ny, nz, depth] (16 KB, L1-resident):
    // nx, ny in [-1,1] -> [0..255]; nz, depth in [0,1] -> [0..255].
    std::vector<uint8_t> data;
    // Conservative extent of the source alpha mask, in full-sprite coordinates.
    RectF colorUv{0, 0, 1, 1};
    bool valid() const { return data.size() == static_cast<size_t>(kDim * kDim * 4); }
    void buildFromPbgra(int w, int h, const uint8_t* pbgra);
};

struct SpriteVolumetricParams {
    const SpriteSurfaceMap* surface = nullptr;
    float headYawRad = 0.0f;       // [-0.75, +0.75] screen-space horizontal turn of head zone
    float bodyYawRad = 0.0f;       // [-0.75, +0.75] screen-space horizontal turn of torso zone
    float headPitchRad = 0.0f;     // [-0.45, +0.45] + = look up / tilt back, - = look down / dive
    float bodyPitchRad = 0.0f;     // [-0.45, +0.45]
    float neckV = 0.54f;           // Normalized V dividing head (< neckV) and body (> neckV)
    float parallaxStrength = 1.0f; // 1.0 for HD, ~0.38 for Pixel
    float shadeStrength = 1.0f;    // 1.0 for HD, ~0.22 for Pixel
    float rimStrength = 1.0f;      // 1.0 for HD, ~0.28 for Pixel
    float groundAo = 1.0f;         // 1 on ground -> 0 when airborne
    ColorF rimColor = ColorF{1.0f, 0.98f, 0.95f, 1.0f};
    float flipSignX = 1.0f;        // +1 normal, -1 when sprite transform mirrors X
    float bodyMode = 0.0f;         // 0 = Standard, 1 = Chibi (short-legged), 2 = Mini
    float bodyWidthPad = 1.0f;     // Horizontal canvas expansion factor (1.0, 1.18, 1.28)
};

struct SpriteBlitOptions {
    float alpha = 1.0f;
    SpriteFilterMode filter = SpriteFilterMode::Bilinear;
    float desaturate = 0.0f;
    const SpriteRowWarp* rowWarps = nullptr;
    int rowWarpCount = 0;
    SpriteVolumetricParams volumetric{};
};

// 3-level premultiplied mip pyramid (1x, 1/2x, 1/4x) preventing downscale shimmer.
struct SpriteMipChain {
    struct Level {
        int width = 0;
        int height = 0;
        std::vector<uint8_t> pbgra;
    };

    std::vector<Level> levels;

    void build(int w, int h, std::vector<uint8_t> basePbgra);
    const Level& selectForScale(float dstOverSrc) const;
    bool valid() const { return !levels.empty() && levels[0].width > 0 && levels[0].height > 0 && !levels[0].pbgra.empty(); }
};

// Zero-dependency portable premultiplied BGRA software renderer.
// Byte order [B, G, R, A] matches Win32 DIBSection, Linux X11 32-bit ARGB ZPixmap,
// and macOS CGImage (kCGBitmapByteOrder32Little | kCGImageAlphaPremultipliedFirst).
class Canvas2D {
public:
    Canvas2D() = default;
    Canvas2D(int w, int h) { resize(w, h); }

    void resize(int w, int h);
    void clear();
    void release();

    int width() const { return width_; }
    int height() const { return height_; }
    int stride() const { return width_ * 4; }
    const uint8_t* data() const { return pixels_.data(); }
    uint8_t* data() { return pixels_.data(); }
    size_t byteSize() const { return pixels_.size(); }

    void setTransform(const Mat2D& m) { current_ = m; }
    const Mat2D& transform() const { return current_; }
    void concatTransform(const Mat2D& m) { current_ = Mat2D::multiply(current_, m); }
    void pushTransform() { stack_.push_back(current_); }
    void popTransform();

    void pushClip(const Path2D& path);
    void popClip();

    void fillPath(const Path2D& path, ColorF color);
    void fillPathLinear(const Path2D& path, const LinearGradient& grad);
    void fillPathRadial(const Path2D& path, const RadialGradient& grad);
    void strokePath(const Path2D& path, float width, ColorF color, bool roundCap = true, bool roundJoin = true);

    void fillCircle(Vec2 center, float radius, ColorF color);
    void strokeCircle(Vec2 center, float radius, float strokeWidth, ColorF color);
    void fillEllipse(Vec2 center, float rx, float ry, ColorF color);
    void fillSoftShadowEllipse(Vec2 center, float rx, float ry, ColorF color);
    void strokeEllipse(Vec2 center, float rx, float ry, float strokeWidth, ColorF color);
    void fillRoundedRect(RectF rect, float rx, float ry, ColorF color);
    void drawLine(Vec2 a, Vec2 b, float width, ColorF color);
    void drawCubicBezier(Vec2 p0, Vec2 p1, Vec2 p2, Vec2 p3, float width, ColorF color, int segments = 16);
    void fillPolygon(const Vec2* pts, size_t count, ColorF color);
    void strokePolygon(const Vec2* pts, size_t count, float width, ColorF color, bool closed = true);
    void drawSprite(const SpriteFrame& frame, RectF dstLocal, float alpha = 1.0f, bool nearestNeighbor = false);
    void drawPbgra(const uint8_t* pbgra, int srcW, int srcH, RectF dstLocal, float alpha = 1.0f, bool nearestNeighbor = false);
    void drawPbgraBlit(const uint8_t* pbgra, int srcW, int srcH, RectF dstLocal, const SpriteBlitOptions& opts);

    bool hasAnyOpaquePixel(uint8_t threshold = 10) const;
    PixelStats computeStats(uint8_t threshold = 10) const;
    uint64_t pixelHash() const;
    bool savePng(const std::filesystem::path& path) const;

    // Shared icon/cursor pixel generators (premultiplied BGRA).
    static std::vector<uint8_t> renderIconPixels(int size, ColorF accent);
    static std::vector<uint8_t> renderAccentDotPixels(int size, ColorF accent);
    static std::vector<uint8_t> renderMiniArrowPixels(int size, ColorF accent);

    // Pure C++ PNG encoder from arbitrary premultiplied BGRA buffer.
    static bool writePngFromPbgra(const std::filesystem::path& path, int w, int h, const uint8_t* pbgra);

private:
    struct ScanEdge {
        float y0 = 0.0f;
        float y1 = 0.0f;
        float x0 = 0.0f;
        float invSlope = 0.0f;
        int dir = 1;
    };

    struct Crossing {
        float x = 0.0f;
        int dir = 1;
    };

    bool buildScanEdges(const Path2D& path, int& outMinX, int& outMinY, int& outMaxX, int& outMaxY);
    void computeRowCoverage(int y, int minX, int spanW);
    bool computeScreenBounds(float x0, float y0, float x1, float y1, int& outX0, int& outY0, int& outX1, int& outY1) const;
    void blendPixel(int x, int y, float sr, float sg, float sb, float sa);
    void blendPixelNoClip(int x, int y, float sr, float sg, float sb, float sa);

    int width_ = 0;
    int height_ = 0;
    std::vector<uint8_t> pixels_;
    Mat2D current_ = Mat2D::identity();
    std::vector<Mat2D> stack_;

    // Reusable scratch buffers for near-zero per-draw allocation.
    std::vector<ScanEdge> edges_;
    std::vector<Crossing> crossings_;
    std::vector<float> rowCov_;
    std::vector<float> strokeCov_;
    std::vector<std::vector<uint8_t>> clipStack_;
    std::vector<std::vector<uint8_t>> clipPool_;
};

} // namespace ac
