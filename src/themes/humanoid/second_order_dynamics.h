#pragma once

#include "core/math_utils.h"
#include "core/types.h"
#include <algorithm>
#include <cmath>

namespace ac {

// t3ssel8r Second-Order Dynamics solver parameterized by natural frequency (f Hz),
// damping ratio (zeta), and initial response (r). Unconditionally stable across
// variable frame rates via k2_stable clamping.
class SecondOrderDynamics1D {
public:
    SecondOrderDynamics1D() = default;
    SecondOrderDynamics1D(float f, float zeta, float r, float x0 = 0.0f) {
        configure(f, zeta, r);
        reset(x0);
    }

    void configure(float f, float zeta, float r) {
        f_ = std::max(0.1f, f);
        zeta_ = std::max(0.0f, zeta);
        r_ = r;
        const float w = kTau * f_;
        k1_ = zeta_ / (kPi * f_);
        k2_ = 1.0f / (w * w);
        k3_ = (r_ * zeta_) / w;
    }

    void reset(float x0 = 0.0f) {
        xp_ = y_ = x0;
        yd_ = 0.0f;
    }

    void impulse(float dv) { yd_ += dv; }

    float step(float x, float dtRaw) {
        float dt = clampf(dtRaw, 0.0005f, 0.05f);
        float xd = (x - xp_) / dt;
        xp_ = x;
        float k2Stable = std::max({k2_, 0.5f * dt * dt + 0.5f * dt * k1_, dt * k1_});
        y_ += dt * yd_;
        yd_ += dt * (x + k3_ * xd - y_ - k1_ * yd_) / k2Stable;
        if (!std::isfinite(y_) || !std::isfinite(yd_)) reset(x);
        return y_;
    }

    float value() const { return y_; }
    float velocity() const { return yd_; }
    bool isSettled(float target, float posEps = 0.004f, float velEps = 0.02f) const {
        return std::abs(y_ - target) <= posEps && std::abs(yd_) <= velEps;
    }

private:
    float f_ = 3.0f;
    float zeta_ = 0.7f;
    float r_ = 0.0f;
    float k1_ = 0.07f;
    float k2_ = 0.0028f;
    float k3_ = 0.0f;
    float xp_ = 0.0f;
    float y_ = 0.0f;
    float yd_ = 0.0f;
};

class SecondOrderDynamics2D {
public:
    SecondOrderDynamics2D() = default;
    SecondOrderDynamics2D(float f, float zeta, float r, Vec2 x0 = {})
        : x_(f, zeta, r, x0.x), y_(f, zeta, r, x0.y) {}

    void configure(float f, float zeta, float r) {
        x_.configure(f, zeta, r);
        y_.configure(f, zeta, r);
    }

    void reset(Vec2 x0 = {}) {
        x_.reset(x0.x);
        y_.reset(x0.y);
    }

    Vec2 step(Vec2 target, float dt) {
        return {x_.step(target.x, dt), y_.step(target.y, dt)};
    }

    Vec2 value() const { return {x_.value(), y_.value()}; }
    Vec2 velocity() const { return {x_.velocity(), y_.velocity()}; }
    bool isSettled(Vec2 target, float posEps = 0.01f, float velEps = 0.05f) const {
        return x_.isSettled(target.x, posEps, velEps) && y_.isSettled(target.y, posEps, velEps);
    }

private:
    SecondOrderDynamics1D x_;
    SecondOrderDynamics1D y_;
};

} // namespace ac
