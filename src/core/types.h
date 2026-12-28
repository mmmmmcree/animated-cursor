#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace ac {

inline std::filesystem::path pathFromUtf8(std::string_view utf8) {
    if (utf8.empty()) return {};
    std::u8string u8(reinterpret_cast<const char8_t*>(utf8.data()), utf8.size());
    return std::filesystem::path(u8);
}

inline std::string pathToUtf8(const std::filesystem::path& p) {
    auto u8 = p.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

struct Vec2 {
    float x = 0.0f;
    float y = 0.0f;

    constexpr Vec2() = default;
    constexpr Vec2(float x_, float y_) : x(x_), y(y_) {}

    constexpr Vec2 operator+(const Vec2& o) const { return {x + o.x, y + o.y}; }
    constexpr Vec2 operator-(const Vec2& o) const { return {x - o.x, y - o.y}; }
    constexpr Vec2 operator*(float s) const { return {x * s, y * s}; }
    constexpr Vec2 operator/(float s) const { return {x / s, y / s}; }
    Vec2& operator+=(const Vec2& o) { x += o.x; y += o.y; return *this; }
    Vec2& operator-=(const Vec2& o) { x -= o.x; y -= o.y; return *this; }
    Vec2& operator*=(float s) { x *= s; y *= s; return *this; }
};

struct ColorF {
    float r = 1.0f;
    float g = 1.0f;
    float b = 1.0f;
    float a = 1.0f;

    static constexpr ColorF fromHex(uint32_t rgb, float alpha = 1.0f) {
        return {
            ((rgb >> 16) & 0xFF) / 255.0f,
            ((rgb >> 8) & 0xFF) / 255.0f,
            (rgb & 0xFF) / 255.0f,
            alpha
        };
    }

    constexpr ColorF withAlpha(float alpha) const { return {r, g, b, alpha}; }
};

inline ColorF parseHexColor(std::string_view hex, ColorF fallback = ColorF::fromHex(0xFF8FAB)) {
    std::string_view s = hex;
    if (!s.empty() && s.front() == '#') s.remove_prefix(1);
    if (s.size() != 6 && s.size() != 8) return fallback;
    uint32_t val = 0;
    for (char c : s) {
        val <<= 4;
        if (c >= '0' && c <= '9') val |= static_cast<uint32_t>(c - '0');
        else if (c >= 'a' && c <= 'f') val |= static_cast<uint32_t>(10 + c - 'a');
        else if (c >= 'A' && c <= 'F') val |= static_cast<uint32_t>(10 + c - 'A');
        else return fallback;
    }
    if (s.size() == 6) return ColorF::fromHex(val, 1.0f);
    return {
        ((val >> 24) & 0xFF) / 255.0f,
        ((val >> 16) & 0xFF) / 255.0f,
        ((val >> 8) & 0xFF) / 255.0f,
        (val & 0xFF) / 255.0f
    };
}

struct RectI {
    int left = 0;
    int top = 0;
    int right = 1920;
    int bottom = 1080;

    int width() const { return right - left; }
    int height() const { return bottom - top; }
};

struct RectF {
    float left = 0.0f;
    float top = 0.0f;
    float right = 0.0f;
    float bottom = 0.0f;

    float width() const { return right - left; }
    float height() const { return bottom - top; }
};

struct IntRect {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
};

enum class CursorSemantic {
    Arrow,
    Hand,
    IBeam,
    Wait,
    AppStarting,
    Cross,
    Help,
    No,
    Resize,
    Unknown
};

enum class PointerMode {
    AccentDot = 0,
    MiniArrow = 1,
    KeepSystem = 2
};

enum class FollowMode {
    Chase = 0,
    Direct = 1
};

enum class RenderBackend : uint8_t {
    Gpu = 0,
    Cpu = 1
};

enum class BodyType : uint8_t {
    Standard = 0, // 标准原版比例
    Chibi    = 1, // 幼态小短腿 (默认推荐)
    Mini     = 2  // 超Q豆丁
};

struct InputSnapshot {
    Vec2 cursorPos{};
    Vec2 delta{};
    Vec2 velocity{};
    float speed = 0.0f;
    RectI monitorRect{0, 0, 1920, 1080};
    float dpiScale = 1.0f;
    double time = 0.0;
    double quietSeconds = 0.0;

    bool leftHeld = false;
    bool dragging = false;
    Vec2 dragStartPos{};
    bool dragReleasedJustNow = false;
    double dragReleaseTime = -10.0;

    bool leftClicked = false;
    bool rightClicked = false;
    bool middleClicked = false;
    int clickCombo = 0;

    int wheelDelta = 0;   // Legacy vertical alias (+up / -down)
    int wheelDeltaY = 0;  // Vertical scroll (+up / -down, 120 per notch)
    int wheelDeltaX = 0;  // Horizontal scroll (+right / -left, 120 per notch)
    bool shakeTriggered = false;
    bool systemCursorVisible = true;
    CursorSemantic semanticCursor = CursorSemantic::Arrow;

    // Intentional: ignore legacy wheelDelta when horizontal-only wheelDeltaX is populated.
    int effectiveWheelY() const { return (wheelDeltaY != 0) ? wheelDeltaY : ((wheelDeltaX == 0) ? wheelDelta : 0); }
    int effectiveWheelX() const { return wheelDeltaX; }
};

struct LayerRequest {
    bool visible = false;
    int width = 0;            // Logical DIP width (scaled by dpiScale for pixel buffer)
    int height = 0;           // Logical DIP height
    int screenX = 0;          // Top-left screen X in global top-left coordinates (floored physical px)
    int screenY = 0;          // Top-left screen Y in global top-left coordinates (floored physical px)
    float subpixelX = 0.0f;   // Residual fractional logical offset X in [0, 1/dpiScale)
    float subpixelY = 0.0f;   // Residual fractional logical offset Y in [0, 1/dpiScale)
    uint8_t alpha = 255;
    bool pixelsDirty = true;  // False skips clear/render/memcpy when only position or nothing changed
};

} // namespace ac
