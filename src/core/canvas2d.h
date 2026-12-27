#pragma once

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

struct PixelStats {
    size_t opaqueCount = 0;
    int minX = 0, minY = 0, maxX = 0, maxY = 0;
    uint32_t avgR = 0, avgG = 0, avgB = 0, avgA = 0;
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

    void fillCircle(Vec2 center, float radius, ColorF color);
    void strokeCircle(Vec2 center, float radius, float strokeWidth, ColorF color);
    void fillEllipse(Vec2 center, float rx, float ry, ColorF color);
    void strokeEllipse(Vec2 center, float rx, float ry, float strokeWidth, ColorF color);
    void fillRoundedRect(RectF rect, float rx, float ry, ColorF color);
    void drawLine(Vec2 a, Vec2 b, float width, ColorF color);
    void drawCubicBezier(Vec2 p0, Vec2 p1, Vec2 p2, Vec2 p3, float width, ColorF color, int segments = 16);
    void fillPolygon(const Vec2* pts, size_t count, ColorF color);
    void strokePolygon(const Vec2* pts, size_t count, float width, ColorF color, bool closed = true);
    void drawSprite(const SpriteFrame& frame, RectF dstLocal, float alpha = 1.0f, bool nearestNeighbor = false);

    bool hasAnyOpaquePixel(uint8_t threshold = 10) const;
    PixelStats computeStats(uint8_t threshold = 10) const;
    uint64_t pixelHash() const;
    bool savePng(const std::filesystem::path& path) const;

    // Shared icon/cursor pixel generators (premultiplied BGRA).
    static std::vector<uint8_t> renderIconPixels(int size, ColorF accent);
    static std::vector<uint8_t> renderAccentDotPixels(int size, ColorF accent);
    static std::vector<uint8_t> renderMiniArrowPixels(int size, ColorF accent);

    // Pure C++ PNG encoder from arbitrary straight RGBA or premultiplied BGRA buffer.
    static bool writePngFromPbgra(const std::filesystem::path& path, int w, int h, const uint8_t* pbgra);

private:
    bool computeScreenBounds(float x0, float y0, float x1, float y1, int& outX0, int& outY0, int& outX1, int& outY1) const;
    void blendPixel(int x, int y, float sr, float sg, float sb, float sa);

    int width_ = 0;
    int height_ = 0;
    std::vector<uint8_t> pixels_;
    Mat2D current_ = Mat2D::identity();
    std::vector<Mat2D> stack_;
};

} // namespace ac
