#pragma once

#include "math_utils.h"
#include <algorithm>
#include <cmath>

namespace ac {

// C1-continuous cubic Hermite revolution animator for scroll-wheel somersaults and spins.
// Accumulates clean integer revolutions on rapid scroll ticks without mid-flip snapping.
struct WheelAxisAnimator {
    float angle = 0.0f;
    float vel = 0.0f;
    float startAngle = 0.0f;
    float startVel = 0.0f;
    float targetAngle = 0.0f;
    float dir = 1.0f;
    float elapsed = 0.0f;
    float duration = 0.54f;
    bool active = false;

    void reset() {
        angle = 0.0f;
        vel = 0.0f;
        startAngle = 0.0f;
        startVel = 0.0f;
        targetAngle = 0.0f;
        dir = 1.0f;
        elapsed = 0.0f;
        active = false;
    }

    bool isActive() const { return active; }

    float progress() const {
        return active ? clampf(elapsed / std::max(0.01f, duration), 0.0f, 1.0f) : 0.0f;
    }

    float hopArc() const {
        return active ? std::sin(progress() * kPi) : 0.0f;
    }

    void trigger(int delta, float revDur = 0.54f) {
        if (delta == 0) return;
        const float d = (delta >= 0) ? 1.0f : -1.0f;
        dir = d;
        if (!active) {
            angle = 0.0f;
            vel = 0.0f;
            targetAngle = d * kTau;
        } else {
            const float baseRev = (d > 0.0f) ? std::ceil(angle / kTau - 0.15f)
                                             : std::floor(angle / kTau + 0.15f);
            const float nextTarget = (baseRev + d) * kTau;
            targetAngle = clampf(nextTarget, angle - 2.0f * kTau, angle + 2.0f * kTau);
        }
        startAngle = angle;
        startVel = vel;
        elapsed = 0.0f;
        duration = clampf(std::abs(targetAngle - angle) / kTau * revDur, 0.34f, 0.90f);
        active = true;
    }

    // Advances the animation; returns true on the tick the revolution finishes.
    bool step(float dt) {
        if (!active) return false;
        elapsed += dt;
        const float safeDur = std::max(0.01f, duration);
        const float u = clampf(elapsed / safeDur, 0.0f, 1.0f);
        const float u2 = u * u;
        const float u3 = u2 * u;
        const float h00 = 2.0f * u3 - 3.0f * u2 + 1.0f;
        const float h10 = u3 - 2.0f * u2 + u;
        const float h01 = -2.0f * u3 + 3.0f * u2;
        angle = h00 * startAngle + h10 * (startVel * safeDur) + h01 * targetAngle;
        vel = ((6.0f * u2 - 6.0f * u) * (startAngle - targetAngle) / safeDur) +
              (3.0f * u2 - 4.0f * u + 1.0f) * startVel;
        if (u >= 1.0f) {
            reset();
            return true;
        }
        return false;
    }
};

} // namespace ac
