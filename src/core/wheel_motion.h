#pragma once

#include "math_utils.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace ac {

// Reverses vertical wheel polarity so scrolling down (wy < 0) triggers a forward somersault
// (+pitch / +angle) and scrolling up (wy > 0) triggers a backward somersault (-pitch / -angle).
inline int somersaultDeltaFromWheelY(int wy) {
    return -wy;
}

enum class WheelDominantAxis {
    None,
    Vertical,
    Horizontal
};

// Unified tilt-wheel crosstalk & tie-break policy across all themes:
// vertical wins ties (|wy| >= |wx|); horizontal wins only when strictly larger.
inline WheelDominantAxis resolveWheelAxis(int wy, int wx) {
    if (wy == 0 && wx == 0) return WheelDominantAxis::None;
    return (std::abs(wy) >= std::abs(wx)) ? WheelDominantAxis::Vertical : WheelDominantAxis::Horizontal;
}

// Bidirectional FIFO deduplicator for horizontal wheel events received via both WH_MOUSE_LL
// (WM_MOUSEHWHEEL) and WM_INPUT (RI_MOUSE_HWHEEL) within a short matching window.
struct HorizontalWheelDedup {
    static constexpr double kWindowSec = 0.030;
    static constexpr size_t kMaxPending = 16;

    struct PendingEvent {
        double timeSec = 0.0;
        int delta = 0;
    };

    struct PendingQueue {
        std::array<PendingEvent, kMaxPending> items{};
        size_t count = 0;

        void clear() { count = 0; }

        void prune(double nowSec) {
            size_t keep = 0;
            for (size_t i = 0; i < count; ++i) {
                if (items[i].timeSec > nowSec || (nowSec - items[i].timeSec) <= kWindowSec) {
                    items[keep++] = items[i];
                }
            }
            count = keep;
        }

        bool consumeExact(int delta, double nowSec) {
            for (size_t i = 0; i < count; ++i) {
                const bool withinWindow = (nowSec >= items[i].timeSec)
                    ? ((nowSec - items[i].timeSec) <= kWindowSec)
                    : ((items[i].timeSec - nowSec) <= kWindowSec);
                if (withinWindow && items[i].delta == delta) {
                    for (size_t j = i + 1; j < count; ++j) items[j - 1] = items[j];
                    --count;
                    return true;
                }
            }
            return false;
        }

        void push(int delta, double nowSec) {
            if (count == kMaxPending) {
                for (size_t j = 1; j < count; ++j) items[j - 1] = items[j];
                --count;
            }
            items[count++] = PendingEvent{nowSec, delta};
        }
    };

    PendingQueue rawQueue;
    PendingQueue hookQueue;

    void reset() {
        rawQueue.clear();
        hookQueue.clear();
    }

    int acceptFromHook(int delta, bool injected, double nowSec) {
        if (injected) return (delta != 0) ? delta : 0; // Software-injected hwheel never reaches WM_INPUT.
        return acceptFrom(hookQueue, rawQueue, delta, nowSec);
    }

    int acceptFromRaw(int delta, double nowSec) {
        return acceptFrom(rawQueue, hookQueue, delta, nowSec);
    }

private:
    static int acceptFrom(PendingQueue& self, PendingQueue& partner, int delta, double nowSec) {
        if (delta == 0) return 0;
        self.prune(nowSec);
        partner.prune(nowSec);
        if (partner.consumeExact(delta, nowSec)) {
            return 0;
        }
        self.push(delta, nowSec);
        return delta;
    }
};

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

// Cat-grade velocity-coupled continuous wheel drive: smooth momentum on rapid scroll bursts,
// then coasts down to land squarely on an exact 2*pi multiple.
struct ContinuousWheelDrive {
    float angle = 0.0f;
    float vel = 0.0f;
    float dir = 1.0f;
    float accum = 0.0f;
    float targetAngle = 0.0f;
    float holdTimer = 0.0f;
    bool active = false;
    bool settling = false;

    void reset() {
        angle = 0.0f;
        vel = 0.0f;
        dir = 1.0f;
        accum = 0.0f;
        targetAngle = 0.0f;
        holdTimer = 0.0f;
        active = false;
        settling = false;
    }

    bool isActive() const { return active; }

    float hopArc() const {
        if (!active) return 0.0f;
        float frac = std::fmod(std::abs(angle), kTau) / kTau;
        return std::sin(frac * kPi);
    }

    void impulse(int delta, float baseRate = 9.5f, float holdDur = 0.22f) {
        if (delta == 0) return;
        const float d = (delta >= 0) ? 1.0f : -1.0f;
        if (!active) {
            angle = 0.0f;
            vel = 0.0f;
            accum = 0.0f;
        }
        dir = d;
        const float notches = std::max(0.5f, std::abs(static_cast<float>(delta)) / 120.0f);
        accum = clampf(accum + notches, 0.5f, 5.0f);
        vel = lerpf(vel, d * clampf(baseRate + accum * 1.4f, baseRate, baseRate * 1.85f), 0.72f);
        holdTimer = holdDur;
        active = true;
        settling = false;
    }

    // Advances drive; returns true on the tick the wheel finishes landing cleanly at k*2pi.
    bool step(float dt) {
        if (!active) return false;
        if (holdTimer > 0.0f) {
            holdTimer -= dt;
            angle += vel * dt;
            if (holdTimer <= 0.0f) {
                float rev = (dir > 0.0f) ? std::ceil(angle / kTau - 0.08f)
                                         : std::floor(angle / kTau + 0.08f);
                if (std::abs(rev * kTau - angle) < 0.22f) rev += dir;
                targetAngle = rev * kTau;
                settling = true;
            }
            return false;
        }
        if (!settling) settling = true;
        const float err = targetAngle - angle;
        const float w = 13.5f;
        const float e = std::exp(-w * dt);
        const float x0 = -err;
        const float c2 = vel + w * x0;
        angle = targetAngle + e * (x0 + c2 * dt);
        vel = e * (vel - w * c2 * dt);
        if (std::abs(err) < 0.015f && std::abs(vel) < 0.14f) {
            reset();
            return true;
        }
        return false;
    }
};

} // namespace ac
