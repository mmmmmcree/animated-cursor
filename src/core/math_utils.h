#pragma once

#include "types.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace ac {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTau = 6.28318530717958647692f;

inline float clampf(float v, float lo, float hi) {
    return std::max(lo, std::min(hi, v));
}

inline float lerpf(float a, float b, float t) {
    return a + (b - a) * t;
}

inline Vec2 lerp2(const Vec2& a, const Vec2& b, float t) {
    return {lerpf(a.x, b.x, t), lerpf(a.y, b.y, t)};
}

inline float length2(const Vec2& v) {
    return std::sqrt(v.x * v.x + v.y * v.y);
}

inline float smoothstep(float edge0, float edge1, float x) {
    float t = clampf((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

inline float easeOutBack(float t) {
    constexpr float c1 = 1.70158f;
    constexpr float c3 = c1 + 1.0f;
    float u = clampf(t, 0.0f, 1.0f) - 1.0f;
    return 1.0f + c3 * u * u * u + c1 * u * u;
}

inline float angleWrap(float rad) {
    float r = std::fmod(rad + kPi, kTau);
    if (r < 0.0f) r += kTau;
    return r - kPi;
}

inline float expSmoothing(float rate, double dt) {
    return 1.0f - std::exp(-rate * static_cast<float>(std::max(0.0, dt)));
}

// Semi-implicit 2nd-order damped harmonic spring with sub-stepping for unconditional stability.
struct Spring1D {
    float value = 0.0f;
    float velocity = 0.0f;
    float stiffness = 240.0f;
    float damping = 22.0f;

    Spring1D() = default;
    Spring1D(float initial, float k, float c)
        : value(initial), velocity(0.0f), stiffness(k), damping(c) {}

    void reset(float v) {
        value = v;
        velocity = 0.0f;
    }

    void impulse(float dv) {
        velocity += dv;
    }

    float step(float target, double dt) {
        float clampedDt = clampf(static_cast<float>(dt), 0.0f, 0.1f);
        if (clampedDt <= 0.0f) return value;
        const int substeps = std::max(1, static_cast<int>(std::ceil(clampedDt / 0.004f)));
        const float h = clampedDt / static_cast<float>(substeps);
        for (int i = 0; i < substeps; ++i) {
            float accel = -stiffness * (value - target) - damping * velocity;
            velocity += accel * h;
            value += velocity * h;
        }
        if (!std::isfinite(value) || !std::isfinite(velocity)) {
            value = target;
            velocity = 0.0f;
        }
        return value;
    }
};

struct Spring2D {
    Spring1D x;
    Spring1D y;

    Spring2D() = default;
    Spring2D(Vec2 initial, float k, float c)
        : x(initial.x, k, c), y(initial.y, k, c) {}

    void setParams(float k, float c) {
        x.stiffness = y.stiffness = k;
        x.damping = y.damping = c;
    }

    void reset(Vec2 pos) {
        x.reset(pos.x);
        y.reset(pos.y);
    }

    void impulse(Vec2 dv) {
        x.impulse(dv.x);
        y.impulse(dv.y);
    }

    Vec2 position() const { return {x.value, y.value}; }
    Vec2 velocity() const { return {x.velocity, y.velocity}; }

    Vec2 step(Vec2 target, double dt) {
        return {x.step(target.x, dt), y.step(target.y, dt)};
    }
};

struct Rng {
    uint32_t state = 0x9E3779B9u;

    explicit Rng(uint32_t seed = 0x9E3779B9u) : state(seed ? seed : 0x12345678u) {}

    uint32_t nextU32() {
        uint32_t x = state;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        state = x;
        return x;
    }

    float nextFloat() {
        return (nextU32() & 0x00FFFFFFu) / 16777216.0f;
    }

    float range(float lo, float hi) {
        return lo + (hi - lo) * nextFloat();
    }
};

} // namespace ac
