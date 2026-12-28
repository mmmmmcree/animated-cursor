#include "cat_clips.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace ac::cat_clips {

namespace {

inline float ssin(float turns) { return std::sin(turns * kTau); }
inline float scos(float turns) { return std::cos(turns * kTau); }
inline float frac(float x) { return x - std::floor(x); }

inline float bump(float t, float center, float halfW) {
    float d = std::abs(t - center) / halfW;
    return (d >= 1.0f) ? 0.0f : ((1.0f + std::cos(d * kPi)) * 0.5f);
}

inline float win(float t, float a, float b, float fade) {
    return smoothstep(a, a + fade, t) * (1.0f - smoothstep(b - fade, b, t));
}

struct Keyframe {
    float t = 0.0f;
    CatPose pose{};
    bool hit = false;
};

// Monotone cubic Hermite spline evaluator (exact port of CatClips seq / Iq).
class PoseSequence {
public:
    PoseSequence(std::vector<Keyframe> keys, float lagTail = 0.0f, float lagEar = 0.0f, float lagHead = 0.0f)
        : lagTail_(lagTail), lagEar_(lagEar), lagHead_(lagHead) {
        size_t n = keys.size();
        times_.resize(n);
        vals_.resize(n);
        mIn_.resize(n);
        mOut_.resize(n);
        for (size_t i = 0; i < n; ++i) {
            times_[i] = keys[i].t;
            packCatBlend(keys[i].pose, vals_[i]);
            mIn_[i].fill(0.0f);
            mOut_[i].fill(0.0f);
        }
        if (n < 2) return;
        std::vector<std::array<float, kCatBlendFields>> slopes(n - 1);
        for (size_t i = 0; i + 1 < n; ++i) {
            float dt = std::max(1e-5f, times_[i + 1] - times_[i]);
            for (size_t k = 0; k < kCatBlendFields; ++k) {
                slopes[i][k] = (vals_[i + 1][k] - vals_[i][k]) / dt;
            }
        }
        for (size_t i = 1; i + 1 < n; ++i) {
            if (keys[i].hit) {
                for (size_t k = 0; k < kCatBlendFields; ++k) {
                    mIn_[i][k] = 2.0f * slopes[i - 1][k];
                    mOut_[i][k] = 0.0f;
                }
                continue;
            }
            float h0 = times_[i] - times_[i - 1];
            float h1 = times_[i + 1] - times_[i];
            float w1 = 2.0f * h1 + h0;
            float w2 = h1 + 2.0f * h0;
            for (size_t k = 0; k < kCatBlendFields; ++k) {
                if (slopes[i - 1][k] * slopes[i][k] > 0.0f) {
                    float m = (w1 + w2) / (w1 / slopes[i - 1][k] + w2 / slopes[i][k]);
                    mIn_[i][k] = mOut_[i][k] = m;
                }
            }
        }
    }

    CatPose eval(float t) const {
        t = clampf(t, 0.0f, 1.0f);
        CatPose out = CatPose::rest();
        if (times_.empty()) return out;
        std::array<float, kCatBlendFields> res{};
        auto evalField = [&](size_t k, float u) -> float {
            size_t n = times_.size();
            if (n == 1) return vals_[0][k];
            size_t seg = 0;
            while (seg + 2 < n && u >= times_[seg + 1]) ++seg;
            float h = std::max(1e-5f, times_[seg + 1] - times_[seg]);
            float s = clampf((u - times_[seg]) / h, 0.0f, 1.0f);
            float s2 = s * s;
            float s3 = s2 * s;
            return (2.0f * s3 - 3.0f * s2 + 1.0f) * vals_[seg][k] +
                   (s3 - 2.0f * s2 + s) * h * mOut_[seg][k] +
                   (-2.0f * s3 + 3.0f * s2) * vals_[seg + 1][k] +
                   (s3 - s2) * h * mIn_[seg + 1][k];
        };
        auto lagTime = [&](float lag) -> float {
            if (lag <= 0.0f) return t;
            return clampf(t - lag * smoothstep(0.0f, 3.0f * lag, t) * (1.0f - smoothstep(1.0f - 3.0f * lag, 1.0f, t)), 0.0f, 1.0f);
        };
        float tTail = lagTime(lagTail_);
        float tEar = lagTime(lagEar_);
        float tHead = lagTime(lagHead_);
        for (size_t k = 0; k < kCatBlendFields; ++k) {
            float u = t;
            if (isTailBlendField(k)) u = tTail;
            else if (isEarBlendField(k)) u = tEar;
            else if (isHeadBlendField(k)) u = tHead;
            res[k] = evalField(k, u);
        }
        unpackCatBlend(res, out);
        return out;
    }

private:
    std::vector<float> times_;
    std::vector<std::array<float, kCatBlendFields>> vals_;
    std::vector<std::array<float, kCatBlendFields>> mIn_;
    std::vector<std::array<float, kCatBlendFields>> mOut_;
    float lagTail_ = 0.0f;
    float lagEar_ = 0.0f;
    float lagHead_ = 0.0f;
};

struct StepOut {
    float z = 0.0f;
    float y = 0.0f;
    float curl = 0.0f;
    float swing = 0.0f;
};

StepOut gaitLeg(float phase, float stride, float duty, float lift) {
    phase = frac(phase);
    float half = stride * duty * 0.5f;
    if (phase < duty) {
        return {half - stride * phase, 0.0f, 0.0f, 0.0f};
    }
    float u = (phase - duty) / (1.0f - duty);
    float span = 1.0f - duty;
    float vel = -stride * span;
    float u2 = u * u;
    float u3 = u2 * u;
    float z = (2.0f * u3 - 3.0f * u2 + 1.0f) * (-half) +
              (u3 - 2.0f * u2 + u) * vel +
              (-2.0f * u3 + 3.0f * u2) * half +
              (u3 - u2) * vel;
    float y = lift * std::pow(std::sin(kPi * std::pow(u, 0.85f)), 1.25f);
    float c = std::pow(std::sin(kPi * std::pow(u, 0.7f)), 2.0f);
    return {z, y, c, std::sin(kPi * u)};
}

CatPose sitBase() {
    CatPose p = CatPose::rest();
    p.pelvis = {0.0f, 14.0f, -6.0f, 0.0f};
    p.chest = {0.0f, 33.0f, 3.5f, 0.0f};
    p.head = {0.0f, 62.5f, 12.0f, 0.47f, -0.04f, 0.15f};
    p.legFL = {7.5f, 0.0f, 18.0f, 0.0f};
    p.legFR = {-7.5f, 0.0f, 18.0f, 0.0f};
    p.legBL = {16.0f, 0.0f, 8.0f, 0.0f};
    p.legBR = {-16.0f, 0.0f, 8.0f, 0.0f};
    p.tail = {0.0f, 2.35f, 0.0f, -2.1f, 0.0f, 0.0f, 1.0f};
    return p;
}

CatPose sleepBase() {
    CatPose p = CatPose::rest();
    p.pelvis = {6.0f, 12.0f, -15.0f, 0.0f};
    p.chest = {-2.0f, 12.0f, 5.0f, 0.0f};
    p.head = {4.0f, 14.0f, 22.0f, 52.0f * kDeg, 10.0f * kDeg, 14.0f * kDeg};
    p.earL = {8.0f * kDeg, 6.0f * kDeg};
    p.earR = {8.0f * kDeg, 4.0f * kDeg};
    p.legFL = {13.0f, 0.0f, 9.0f, 1.0f};
    p.legFR = {-4.0f, 0.0f, 16.0f, 1.0f};
    p.legBL = {17.0f, 0.0f, 1.0f, 0.6f};
    p.legBR = {-9.0f, 0.0f, -10.0f, 0.6f};
    p.tail = {-10.0f * kDeg, 84.0f * kDeg, 0.0f, 140.0f * kDeg, 0.0f, 0.0f, 1.0f};
    p.eyes.open = 0.0f;
    p.shadow.scale = 1.05f;
    return p;
}

void applyHeadShake(CatPose& p, float t, float a, float b, float turns) {
    if (t <= a || t >= b) return;
    float u = (t - a) / (b - a);
    float env = std::pow(std::sin(kPi * u), 1.2f);
    float w = ssin(turns * u);
    float w2 = ssin(turns * u - 0.16f);
    p.head.roll += 15.0f * kDeg * env * w;
    p.head.yaw += 13.0f * kDeg * env * w;
    p.earL.splay += 20.0f * kDeg * env * (0.6f - w2);
    p.earR.splay += 20.0f * kDeg * env * (0.6f + w2);
    p.chest.roll += 4.0f * kDeg * env * ssin(turns * u - 0.1f);
    p.tail.curlSide -= 14.0f * kDeg * env * ssin(turns * u - 0.3f);
    p.eyes.open *= 1.0f - 0.95f * smoothstep(0.0f, 0.2f, u) * (1.0f - smoothstep(0.8f, 1.0f, u));
}

void applyTurnFeet(CatPose& p, float angle, float strideArc, float duty, float lift,
                   float blend, const std::array<float, 4>& offsets) {
    CatPose::Leg* legs[4] = {&p.legFL, &p.legFR, &p.legBL, &p.legBR};
    for (int i = 0; i < 4; ++i) {
        float u = frac(angle / strideArc - offsets[i]);
        float rot = 0.0f, liftSin = 0.0f, curl = 0.0f;
        if (u < duty) {
            rot = strideArc * (duty * 0.5f - u);
        } else {
            float w = (u - duty) / (1.0f - duty);
            rot = strideArc * duty * (smoothstep(0.0f, 1.0f, w) - 0.5f);
            liftSin = std::sin(kPi * w);
            curl = liftSin * liftSin;
        }
        rot *= blend;
        float c = std::cos(rot), s = std::sin(rot);
        float lx = legs[i]->x, lz = legs[i]->z;
        legs[i]->x = lx * c + lz * s;
        legs[i]->z = lz * c - lx * s;
        legs[i]->y += lift * blend * liftSin;
        legs[i]->curl = std::max(legs[i]->curl, 0.9f * blend * curl);
    }
}

CatPose evalIdle(float t) {
    CatPose p = CatPose::idleBase();
    float breath = 0.5f - 0.5f * scos(2.0f * t);
    p.chest.y += 0.9f * breath;
    p.pelvis.y += 0.5f * breath;
    p.head.y += 1.4f * (0.5f - 0.5f * scos(2.0f * t - 0.08f));
    p.head.x += 0.9f * ssin(t);
    p.head.yaw += 6.0f * kDeg * bump(t, 0.62f, 0.2f);
    p.head.roll += 4.0f * kDeg * bump(t, 0.62f, 0.22f);
    p.pelvis.x += 0.7f * ssin(t);
    p.chest.x += 0.7f * ssin(t);
    p.tail.side += 14.0f * kDeg * ssin(t);
    p.tail.curlSide += 30.0f * kDeg * ssin(t - 0.14f);
    p.tail.curlUp += 8.0f * kDeg * ssin(2.0f * t - 0.2f);
    p.eyes.open = 1.0f - bump(t, 0.3f, 0.035f);
    float twitch = bump(t, 0.545f, 0.022f) + 0.7f * bump(t, 0.6f, 0.022f);
    p.earL.splay += 24.0f * kDeg * twitch;
    p.earL.pitch += 14.0f * kDeg * twitch;
    return p;
}

CatPose evalWalk(float t) {
    CatPose p = CatPose::standingBase();
    const struct { CatPose::Leg* leg; float ph; float side; bool front; } spec[4] = {
        {&p.legBL, 0.00f,  1.0f, false},
        {&p.legFL, 0.25f,  1.0f, true},
        {&p.legBR, 0.50f, -1.0f, false},
        {&p.legFR, 0.75f, -1.0f, true}
    };
    for (const auto& s : spec) {
        StepOut g = gaitLeg(t - s.ph, kWalkStride, 0.62f, s.front ? 10.5f : 9.0f);
        s.leg->z += g.z;
        s.leg->y = g.y;
        s.leg->curl = 0.8f * g.curl;
        s.leg->x = s.side * (8.6f - 1.4f * g.swing);
    }
    p.pelvis.y = 27.4f + 1.3f * scos(2.0f * t - 0.62f);
    p.chest.y = 29.0f + 1.3f * scos(2.0f * t - 1.12f);
    p.pelvis.x = 1.6f * scos(t - 0.31f);
    p.chest.x = 1.4f * scos(t - 0.56f);
    p.pelvis.roll = 6.0f * kDeg * scos(t - 0.31f);
    p.chest.roll = 5.0f * kDeg * scos(t - 0.56f);
    p.head.y = 52.0f + 1.2f * scos(2.0f * t - 1.28f);
    p.head.z = 24.5f + 0.8f * scos(2.0f * t - 0.3f);
    p.head.x = 1.0f * scos(t - 0.62f);
    p.head.pitch = 3.0f * kDeg + 2.2f * kDeg * scos(2.0f * t - 0.2f);
    p.head.roll = -2.0f * kDeg * scos(t - 0.6f);
    p.earL.pitch = p.earR.pitch = 5.0f * kDeg + 3.0f * kDeg * scos(2.0f * t - 0.45f);
    p.tail.lift = 48.0f * kDeg + 4.0f * kDeg * scos(2.0f * t - 0.8f);
    p.tail.curlUp = 62.0f * kDeg + 9.0f * kDeg * scos(2.0f * t - 1.05f);
    p.tail.side = 12.0f * kDeg * scos(t - 0.45f);
    p.tail.curlSide = 30.0f * kDeg * scos(t - 0.68f);
    return p;
}

CatPose evalRun(float t) {
    CatPose p = CatPose::standingBase();
    float stretch = scos(t - 0.36f);
    float air = 0.5f + 0.5f * scos(2.0f * t - 0.74f);
    const struct { CatPose::Leg* leg; float ph; float side; bool front; } spec[4] = {
        {&p.legBL, 0.00f,  1.0f, false},
        {&p.legBR, 0.07f, -1.0f, false},
        {&p.legFR, 0.43f, -1.0f, true},
        {&p.legFL, 0.51f,  1.0f, true}
    };
    for (const auto& s : spec) {
        StepOut g = gaitLeg(t - s.ph, kRunStride, 0.27f, s.front ? 13.0f : 12.0f);
        s.leg->z = (s.front ? 22.0f : -16.0f) + g.z;
        s.leg->y = g.y;
        s.leg->curl = 0.9f * g.curl;
        s.leg->x = s.side * (s.front ? 7.5f : 9.0f);
    }
    p.pelvis.y = 26.0f + 4.0f * air + 4.5f * scos(t - 0.86f);
    p.chest.y = 27.0f + 4.0f * air + 4.0f * scos(t - 0.3f);
    p.pelvis.z = -16.0f - 4.5f * stretch;
    p.chest.z = 14.0f + 5.0f * stretch;
    p.head.y = 47.0f + 4.0f * air + 2.6f * scos(t - 0.36f);
    p.head.z = 27.0f + 5.0f * stretch;
    p.head.pitch = 7.0f * kDeg - 6.0f * kDeg * scos(t - 0.42f);
    p.earL.pitch = p.earR.pitch = 18.0f * kDeg + 7.0f * kDeg * scos(t - 0.62f);
    p.earL.splay = p.earR.splay = 6.0f * kDeg;
    p.tail.lift = 20.0f * kDeg + 13.0f * kDeg * scos(t - 0.16f);
    p.tail.curlUp = 12.0f * kDeg + 28.0f * kDeg * scos(t - 0.42f);
    p.tail.side = 5.0f * kDeg * ssin(t);
    p.tail.curlSide = 10.0f * kDeg * ssin(t - 0.15f);
    p.tail.wave = 0.10f;
    p.tail.phase = -kTau * t;
    p.shadow.scale = 1.0f - 0.10f * air;
    p.shadow.alpha = 1.0f - 0.15f * air;
    return p;
}

CatPose evalSit(float t) {
    CatPose p = sitBase();
    float breath = 0.5f - 0.5f * scos(2.0f * t);
    p.chest.y += 0.9f * breath;
    p.head.y += 1.3f * (0.5f - 0.5f * scos(2.0f * t - 0.08f));
    p.head.x += 0.5f * ssin(t);
    p.head.roll += 3.0f * kDeg * ssin(t);
    p.tail.curlSide += 16.0f * kDeg * ssin(t - 0.1f);
    p.tail.side += 4.0f * kDeg * ssin(t);
    p.tail.curlUp += 14.0f * kDeg * bump(t, 0.55f, 0.13f);
    p.eyes.open = 1.0f - bump(t, 0.4f, 0.035f);
    float tw = bump(t, 0.7f, 0.025f);
    p.earR.splay += 22.0f * kDeg * tw;
    p.earR.pitch += 12.0f * kDeg * tw;
    return p;
}

CatPose evalLoading(float t) {
    CatPose p = sitBase();
    float breath = 0.5f - 0.5f * scos(2.0f * t);
    p.chest.y += 0.8f * breath;
    p.head.y += 1.3f * (0.5f - 0.5f * scos(2.0f * t - 0.08f));
    float lTilt = win(t, 0.12f, 0.46f, 0.09f);
    float rTilt = win(t, 0.58f, 0.92f, 0.09f);
    p.head.roll += 9.0f * kDeg * lTilt - 8.0f * kDeg * rTilt;
    p.head.x += 1.6f * lTilt - 1.4f * rTilt;
    p.earL.splay += 5.0f * kDeg * lTilt;
    p.earR.splay += 5.0f * kDeg * rTilt;
    p.eyes.open = 1.0f - bump(t, 0.53f, 0.03f);
    p.tail.curlSide += 16.0f * kDeg * ssin(t - 0.1f);
    p.tail.side += 4.0f * kDeg * ssin(t);
    p.spinner.alpha = 1.0f;
    p.spinner.phase = frac(0.75f + 4.0f * t);
    return p;
}

CatPose evalSleep(float t) {
    CatPose p = sleepBase();
    float breath = 0.5f - 0.5f * scos(t);
    p.root.squash = 1.0f + 0.035f * breath;
    p.chest.y += 1.3f * breath;
    p.pelvis.y += 1.0f * breath;
    p.head.y += 0.7f * (0.5f - 0.5f * scos(t - 0.08f));
    p.tail.curlSide += 5.0f * kDeg * breath;
    float tw = bump(t, 0.72f, 0.03f) + 0.6f * bump(t, 0.79f, 0.03f);
    p.earL.splay += 14.0f * kDeg * tw;
    p.fx.zzz = 1.0f;
    p.fx.phase = t;
    return p;
}

const PoseSequence& lieDownSeq() {
    static const PoseSequence seq = []() {
        CatPose idle0 = evalIdle(0.0f);
        CatPose sleep0 = evalSleep(0.0f);
        CatPose k1 = sitBase(); k1.head.pitch = 3.0f * kDeg;
        CatPose k2 = k1; k2.head.y = 61.0f;
        CatPose k3 = sitBase();
        k3.pelvis.y = 11.0f; k3.pelvis.z = -12.0f;
        k3.chest.y = 12.0f; k3.chest.z = 6.0f;
        k3.head.y = 32.0f; k3.head.z = 16.0f; k3.head.pitch = 6.0f * kDeg; k3.head.yaw = 8.0f * kDeg;
        k3.legFL.x = 8.0f; k3.legFL.z = 24.0f; k3.legFR.x = -8.0f; k3.legFR.z = 24.0f;
        k3.legBL.x = 13.0f; k3.legBL.z = -5.0f; k3.legBR.x = -12.0f; k3.legBR.z = -6.0f;
        k3.tail.side = 112.0f * kDeg; k3.tail.curlSide = 0.0f; k3.eyes.open = 0.78f;
        CatPose k4 = sleepBase();
        k4.pelvis.y = 13.0f; k4.chest.y = 13.0f;
        k4.head.x = 5.0f; k4.head.y = 22.0f; k4.head.z = 21.0f;
        k4.head.yaw = 36.0f * kDeg; k4.head.roll = 5.0f * kDeg; k4.head.pitch = 2.0f * kDeg;
        k4.legFL.z = 19.0f; k4.legFL.curl = 0.6f; k4.legFR.z = 19.0f; k4.legFR.curl = 0.6f;
        k4.tail.curlSide = 100.0f * kDeg; k4.eyes.open = 0.08f;
        CatPose k5 = sleep0; k5.root.squash = 0.95f; k5.head.y = 13.2f; k5.fx.zzz = 0.0f;
        return PoseSequence({
            {0.00f, idle0}, {0.26f, k1}, {0.36f, k2}, {0.58f, k3},
            {0.78f, k4}, {0.90f, k5}, {1.00f, sleep0}
        }, 0.05f, 0.03f, 0.02f);
    }();
    return seq;
}

CatPose evalLieDown(float t) {
    CatPose p = lieDownSeq().eval(t);
    p.eyes.open *= 1.0f - bump(t, 0.33f, 0.045f);
    p.legBL.y += 3.5f * bump(t, 0.12f, 0.07f);
    p.legBR.y += 3.5f * bump(t, 0.19f, 0.07f);
    p.legFL.y += 3.0f * bump(t, 0.43f, 0.05f);
    p.legFR.y += 3.0f * bump(t, 0.50f, 0.05f);
    p.fx.zzz = smoothstep(0.92f, 1.0f, t);
    p.fx.phase = 0.0f;
    return p;
}

const PoseSequence& wakeSeq() {
    static const PoseSequence seq = []() {
        CatPose sleep0 = evalSleep(0.0f);
        CatPose idle0 = evalIdle(0.0f);
        CatPose k1 = sleepBase();
        k1.head.y = 24.0f; k1.head.x = 8.0f; k1.head.yaw = 26.0f * kDeg; k1.head.roll = 4.0f * kDeg; k1.head.pitch = 0.0f;
        k1.eyes.open = 0.55f; k1.fx.zzz = 0.0f;
        CatPose k1b = k1; k1b.head.y = 24.6f;
        CatPose k2 = idle0;
        k2.pelvis.y = 21.0f; k2.pelvis.z = -14.0f; k2.chest.y = 19.0f; k2.chest.z = 7.0f;
        k2.head.y = 40.0f; k2.head.z = 18.0f; k2.head.pitch = 4.0f * kDeg;
        k2.legFL.z = 20.0f; k2.legFR.z = 20.0f;
        k2.tail.lift = 30.0f * kDeg; k2.tail.side = 20.0f * kDeg; k2.tail.curlSide = 30.0f * kDeg;
        k2.eyes.open = 0.6f;
        CatPose k3 = idle0;
        k3.pelvis.y = 32.0f; k3.pelvis.z = -18.0f; k3.chest.y = 13.0f; k3.chest.z = 7.0f;
        k3.head.y = 27.0f; k3.head.z = 21.0f; k3.head.pitch = -8.0f * kDeg;
        k3.legFL = {11.0f, 0.0f, 38.0f, 0.0f}; k3.legFR = {-11.0f, 0.0f, 38.0f, 0.0f};
        k3.legBL = {11.0f, 0.0f, -18.0f, 0.0f}; k3.legBR = {-11.0f, 0.0f, -18.0f, 0.0f};
        k3.earL = {13.0f * kDeg, 10.0f * kDeg}; k3.earR = {13.0f * kDeg, 10.0f * kDeg};
        k3.tail.lift = 88.0f * kDeg; k3.tail.curlUp = 55.0f * kDeg; k3.eyes.open = 0.0f;
        CatPose k4 = k3;
        k4.pelvis.y = 33.5f; k4.pelvis.z = -19.0f; k4.chest.y = 11.5f;
        k4.head.y = 25.0f; k4.head.pitch = -14.0f * kDeg;
        k4.legFL.z = 40.0f; k4.legFR.z = 40.0f;
        k4.tail.lift = 96.0f * kDeg; k4.tail.curlUp = 40.0f * kDeg;
        CatPose k5 = idle0;
        k5.pelvis.y = 27.0f; k5.chest.y = 31.0f; k5.chest.z = 15.0f;
        k5.head.y = 55.0f; k5.head.z = 24.0f; k5.head.pitch = -3.0f * kDeg;
        k5.eyes.open = 0.35f;
        return PoseSequence({
            {0.00f, sleep0}, {0.13f, k1}, {0.20f, k1b}, {0.34f, k2},
            {0.46f, k3}, {0.60f, k4}, {0.74f, k5}, {0.90f, idle0}, {1.00f, idle0}
        }, 0.035f, 0.025f, 0.0f);
    }();
    return seq;
}

CatPose evalWake(float t) {
    CatPose p = wakeSeq().eval(t);
    p.fx.zzz = 1.0f - smoothstep(0.0f, 0.09f, t);
    p.fx.phase = 0.0f;
    p.legFL.y += 4.0f * bump(t, 0.27f, 0.05f) + 3.0f * bump(t, 0.40f, 0.05f) + 5.0f * bump(t, 0.66f, 0.05f);
    p.legFR.y += 4.0f * bump(t, 0.31f, 0.05f) + 3.0f * bump(t, 0.43f, 0.05f) + 5.0f * bump(t, 0.70f, 0.05f);
    float tailShiver = win(t, 0.44f, 0.62f, 0.05f) * std::sin(t * 230.0f);
    p.tail.curlSide += 8.0f * kDeg * tailShiver;
    applyHeadShake(p, t, 0.76f, 0.93f, 3.5f);
    p.eyes.open *= 1.0f - bump(t, 0.17f, 0.03f);
    return p;
}

PoseSequence makePawLeftSeq(bool high) {
    CatPose base = evalIdle(0.0f);
    CatPose wind = base;
    if (high) {
        wind.root.yaw = 24.0f * kDeg;
        wind.pelvis = {0.0f, 21.0f, -13.0f, 0.0f};
        wind.chest = {-4.0f, 36.0f, 7.0f, 10.0f * kDeg};
        wind.head = {-9.0f, 57.0f, 14.0f, 2.0f * kDeg, 2.0f * kDeg, -16.0f * kDeg};
        wind.legFL = {38.0f, 55.0f, 10.0f, 0.1f};
    } else {
        wind.pelvis = {0.0f, 21.0f, -15.0f, 0.0f};
        wind.chest = {-4.0f, 36.0f, 2.0f, 10.0f * kDeg};
        wind.head = {-9.0f, 57.0f, 6.0f, 4.0f * kDeg, 2.0f * kDeg, -14.0f * kDeg};
        wind.legFL = {27.0f, 47.0f, 26.0f, 0.15f};
    }
    wind.legFR.z = 16.0f;
    wind.earL.pitch = 10.0f * kDeg;
    wind.earR.pitch = 10.0f * kDeg;
    wind.tail.side = -10.0f * kDeg;
    wind.tail.curlSide = -24.0f * kDeg;

    CatPose hit = base;
    hit.pelvis = {0.0f, 26.5f, -12.0f, 0.0f};
    hit.chest = {2.0f, 20.5f, 18.0f, 7.0f * kDeg};
    hit.head = {0.0f, 39.0f, 25.0f, 6.0f * kDeg, 14.0f * kDeg, 5.0f * kDeg};
    hit.legFL = {kPawReachX, 0.0f, kPawReachZ, 0.0f};
    hit.legFR.z = 16.0f;
    hit.earL = {24.0f * kDeg, 6.0f * kDeg};
    hit.earR = {24.0f * kDeg, 6.0f * kDeg};
    hit.tail.lift = 60.0f * kDeg;
    hit.tail.side = 4.0f * kDeg;
    hit.tail.curlSide = 4.0f * kDeg;

    CatPose follow = hit;
    follow.chest.y = 19.8f;
    follow.head.y = 38.0f;
    follow.legFL.z = kPawReachZ + 0.6f;

    CatPose recover = base;
    recover.chest.y = 28.0f; recover.chest.z = 14.5f;
    recover.head.y = 50.0f; recover.head.z = 23.5f; recover.head.pitch = 4.0f * kDeg;
    recover.legFL = {9.0f, 7.0f, 25.0f, 0.5f};

    return PoseSequence({
        {0.00f, base}, {0.24f, wind}, {kPawHitFrac, hit, true},
        {0.55f, follow}, {0.76f, recover}, {1.00f, base}
    }, 0.07f, 0.03f, 0.0f);
}

CatPose evalPawOne(float t, float yaw, float sideSign) {
    static const PoseSequence seqHigh = makePawLeftSeq(true);
    static const PoseSequence seqLow = makePawLeftSeq(false);
    float blend = std::max(smoothstep(-0.6f, 0.6f, -sideSign * std::sin(yaw)),
                           smoothstep(-0.1f, 0.6f, -std::cos(yaw)));
    CatPose p = lerpCatPose(seqLow.eval(t), seqHigh.eval(t), blend);
    float c = std::cos(p.root.yaw), s = std::sin(p.root.yaw);
    CatPose::Leg* others[3] = {&p.legFR, &p.legBL, &p.legBR};
    for (auto* leg : others) {
        float lx = leg->x, lz = leg->z;
        leg->x = lx * c - lz * s;
        leg->z = lz * c + lx * s;
    }
    p.fx.impactL = (t < kPawHitFrac) ? 0.0f : std::pow(clampf(1.0f - (t - kPawHitFrac) / 0.36f, 0.0f, 1.0f), 1.4f);
    p.fx.phase = (t >= kPawHitFrac && t < 1.0f) ? clampf((t - kPawHitFrac) / 0.36f, 0.0f, 1.0f) : 0.0f;
    return (sideSign > 0.0f) ? p : mirrorCatPose(p);
}

const PoseSequence& pawBothSeq() {
    static const PoseSequence seq = []() {
        CatPose base = evalIdle(0.0f);
        auto both = [&](CatPose p, CatPose::Leg fl) {
            p.legFL = fl;
            p.legFR = {-fl.x, fl.y, fl.z, fl.curl};
            return p;
        };
        CatPose crouch = base;
        crouch.pelvis.y = 22.0f; crouch.pelvis.z = -15.0f;
        crouch.chest.y = 25.0f; crouch.chest.z = 9.0f;
        crouch.head = {0.0f, 46.0f, 19.0f, 0.0f, 6.0f * kDeg, 0.0f};
        crouch.earL.pitch = crouch.earR.pitch = 8.0f * kDeg;
        crouch = both(crouch, {11.0f, 4.0f, 19.0f, 0.5f});

        CatPose wind = base;
        wind.pelvis = {0.0f, 21.0f, -13.0f, 0.0f};
        wind.chest = {0.0f, 43.0f, 0.0f, 0.0f};
        wind.head = {0.0f, 65.0f, 6.0f, 0.0f, -4.0f * kDeg, 0.0f};
        wind.earL = wind.earR = {10.0f * kDeg, 8.0f * kDeg};
        wind.tail = {25.0f * kDeg, 0.0f, 50.0f * kDeg, 0.0f, 0.0f, 0.0f, 1.0f};
        wind.eyes.open = 1.12f;
        wind = both(wind, {39.0f, 58.0f, 9.0f, 0.1f});

        CatPose hit = base;
        hit.pelvis = {0.0f, 28.0f, -11.0f, 0.0f};
        hit.chest = {0.0f, 19.5f, 18.0f, 0.0f};
        hit.head = {0.0f, 37.0f, 26.0f, 0.0f, 16.0f * kDeg, 0.0f};
        hit.earL = hit.earR = {28.0f * kDeg, 10.0f * kDeg};
        hit.tail = {72.0f * kDeg, 0.0f, 40.0f * kDeg, 0.0f, 0.0f, 0.0f, 1.0f};
        hit = both(hit, {7.5f, 0.0f, kPawReachZ, 0.0f});

        CatPose follow = hit;
        follow.chest.y = 18.6f; follow.head.y = 35.5f;

        CatPose rec = base;
        rec.chest.y = 28.0f; rec.chest.z = 14.5f;
        rec.head = {0.0f, 50.0f, 23.5f, 0.0f, 4.0f * kDeg, 0.0f};
        rec = both(rec, {9.5f, 6.0f, 25.0f, 0.5f});

        return PoseSequence({
            {0.00f, base}, {0.07f, crouch}, {0.27f, wind}, {kPawHitFrac, hit, true},
            {0.56f, follow}, {0.78f, rec}, {1.00f, base}
        }, 0.07f, 0.03f, 0.0f);
    }();
    return seq;
}

CatPose evalPawBoth(float t, float yaw) {
    CatPose p = pawBothSeq().eval(t);
    float dyaw = -38.0f * kDeg * std::sin(yaw) * smoothstep(0.04f, 0.24f, t) * (1.0f - smoothstep(0.28f, kPawHitFrac, t));
    p.root.yaw += dyaw;
    float c = std::cos(dyaw), s = std::sin(dyaw);
    for (auto* leg : {&p.legBL, &p.legBR}) {
        float lx = leg->x, lz = leg->z;
        leg->x = lx * c - lz * s;
        leg->z = lz * c + lx * s;
    }
    float imp = (t < kPawHitFrac) ? 0.0f : std::pow(clampf(1.0f - (t - kPawHitFrac) / 0.36f, 0.0f, 1.0f), 1.4f);
    p.fx.impactL = p.fx.impactR = imp;
    p.fx.phase = (t >= kPawHitFrac && t < 1.0f) ? clampf((t - kPawHitFrac) / 0.36f, 0.0f, 1.0f) : 0.0f;
    return p;
}

const PoseSequence& purrSeq() {
    static const PoseSequence seq = []() {
        CatPose base = evalIdle(0.0f);
        CatPose k1 = base;
        k1.chest.y = 27.0f; k1.head.y = 49.0f; k1.head.pitch = 6.0f * kDeg;
        k1.pelvis.y = 26.0f; k1.tail.lift = 60.0f * kDeg;
        CatPose k2 = base;
        k2.chest.y = 32.0f; k2.chest.z = 14.0f; k2.pelvis.y = 29.5f;
        k2.head.y = 57.0f; k2.head.z = 22.0f; k2.head.pitch = -7.0f * kDeg;
        k2.tail.lift = 90.0f * kDeg; k2.tail.curlUp = 6.0f * kDeg;
        CatPose k3 = base; k3.chest.y = 28.5f; k3.head.y = 51.0f;
        return PoseSequence({
            {0.00f, base}, {0.07f, k1}, {0.17f, k2}, {0.84f, k2}, {0.93f, k3}, {1.00f, base}
        }, 0.03f, 0.02f, 0.0f);
    }();
    return seq;
}

CatPose evalPurr360(float t) {
    CatPose p = purrSeq().eval(t);
    float env = win(t, 0.07f, 0.95f, 0.1f);
    float g = clampf((t - 0.09f) / 0.8f, 0.0f, 1.0f);
    constexpr float c = 0.16f;
    float spin = kTau * (g < c ? (g * g / (2.0f * c))
                       : g > 1.0f - c ? (1.0f - c - (1.0f - g) * (1.0f - g) / (2.0f * c))
                       : (g - c * 0.5f)) / (1.0f - c);
    p.root.yaw = (t >= 0.89f) ? kTau : spin;
    float ph = p.root.yaw / kTau * 6.0f;
    applyTurnFeet(p, p.root.yaw, kTau / 6.0f, 0.56f, 12.0f, win(t, 0.08f, 0.92f, 0.07f),
                  {0.0f, 0.5f, 0.54f, 0.04f});
    float bob = 0.5f - 0.5f * scos(2.0f * ph - 0.05f);
    p.chest.y += 1.9f * env * bob;
    p.pelvis.y += 1.6f * env * (0.5f - 0.5f * scos(2.0f * ph - 0.12f));
    p.head.y += 2.0f * env * (0.5f - 0.5f * scos(2.0f * ph - 0.16f));
    p.head.roll += 7.0f * kDeg * env * ssin(ph - 0.1f);
    p.head.yaw += 14.0f * kDeg * env;
    p.chest.roll += 4.0f * kDeg * env * ssin(ph);
    p.pelvis.roll -= 4.0f * kDeg * env * ssin(ph);
    p.tail.wave += 0.10f * env;
    p.tail.phase = -kTau * 9.0f * t;
    p.tail.curlSide += 9.0f * kDeg * env * std::sin(kTau * 17.0f * t) - 10.0f * kDeg * env * win(t, 0.1f, 0.9f, 0.15f);
    p.eyes.happy = smoothstep(0.09f, 0.14f, t) * (1.0f - smoothstep(0.90f, 0.95f, t));
    p.fx.purr = env;
    p.fx.hearts = win(t, 0.16f, 0.97f, 0.1f);
    p.fx.phase = (t < 1.0f) ? frac(t * 2.0f) : 0.0f;
    return p;
}

float spinAngleCurve(float t) {
    static const std::array<float, 201> table = []() {
        std::array<float, 201> r{};
        for (int i = 0; i < 200; ++i) {
            float g = (static_cast<float>(i) + 0.5f) / 200.0f;
            r[i + 1] = r[i] + std::min(1.0f, g / 0.14f) * std::pow(1.0f - g, 0.75f);
        }
        return r;
    }();
    float c = clampf((t - 0.05f) / 0.35f, 0.0f, 1.0f) * 200.0f;
    int i = std::min(199, static_cast<int>(std::floor(c)));
    return 3.0f * kTau * lerpf(table[i], table[i + 1], c - static_cast<float>(i)) / table[200];
}

const PoseSequence& spinFallSeq() {
    static const PoseSequence seq = []() {
        CatPose base = evalIdle(0.0f);
        auto wideLegs = [](CatPose p) {
            p.legFL = {14.0f, 0.0f, 19.0f, 0.0f}; p.legFR = {-14.0f, 0.0f, 19.0f, 0.0f};
            p.legBL = {14.0f, 0.0f, -19.0f, 0.0f}; p.legBR = {-14.0f, 0.0f, -19.0f, 0.0f};
            return p;
        };
        CatPose k1 = base;
        k1.root.yaw = -26.0f * kDeg; k1.chest.y = 22.0f; k1.pelvis.y = 21.0f;
        k1.head.y = 42.0f; k1.head.yaw = -14.0f * kDeg;
        k1.tail.side = 20.0f * kDeg; k1.tail.curlSide = 40.0f * kDeg;
        k1.earL.pitch = k1.earR.pitch = 8.0f * kDeg;

        CatPose k2 = wideLegs(base);
        k2.chest.y = 26.0f; k2.pelvis.y = 24.0f; k2.head.y = 48.0f; k2.head.pitch = -2.0f * kDeg;
        k2.earL = k2.earR = {8.0f * kDeg, 14.0f * kDeg};
        k2.tail = {30.0f * kDeg, -25.0f * kDeg, 10.0f * kDeg, -95.0f * kDeg, 0.0f, 0.0f, 1.0f};
        k2.eyes.dizzy = 0.7f;

        CatPose k3 = wideLegs(base);
        k3.root.roll = -10.0f * kDeg; k3.chest.x = 6.0f; k3.chest.y = 24.0f;
        k3.pelvis.x = 3.0f; k3.pelvis.y = 22.0f;
        k3.head.x = 12.0f; k3.head.y = 44.0f; k3.head.roll = -18.0f * kDeg; k3.head.pitch = 4.0f * kDeg;
        k3.tail.lift = 45.0f * kDeg; k3.tail.side = 25.0f * kDeg; k3.tail.curlSide = 60.0f * kDeg;
        k3.eyes.dizzy = 1.0f; k3.legFR = {-14.0f, 9.0f, 21.0f, 0.3f}; k3.legBR.y = 4.0f;

        CatPose k4 = wideLegs(base);
        k4.root.roll = 13.0f * kDeg; k4.root.yaw = -10.0f * kDeg;
        k4.chest.x = -6.0f; k4.chest.y = 25.0f; k4.pelvis.x = -4.0f; k4.pelvis.y = 22.0f;
        k4.head.x = -14.0f; k4.head.y = 45.0f; k4.head.roll = 20.0f * kDeg; k4.head.pitch = -6.0f * kDeg;
        k4.tail.lift = 60.0f * kDeg; k4.tail.side = -20.0f * kDeg; k4.tail.curlSide = -50.0f * kDeg;
        k4.eyes.dizzy = 1.0f; k4.legFL = {18.0f, 17.0f, 22.0f, 0.2f}; k4.legBL = {17.0f, 9.0f, -19.0f, 0.0f};

        CatPose k5 = base;
        k5.root = {24.0f, 7.0f, 6.0f, -30.0f * kDeg, 0.0f, 90.0f * kDeg, 0.0f, 1.0f};
        k5.chest.y = 25.0f; k5.chest.z = 11.0f; k5.pelvis.y = 25.0f;
        k5.head = {-2.0f, 38.0f, 27.0f, 8.0f * kDeg, 40.0f * kDeg, 0.0f};
        k5.legFL = {12.0f, -6.0f, 18.0f, 0.0f}; k5.legFR = {-6.0f, -8.0f, 23.0f, 0.0f};
        k5.legBL = {12.0f, -6.0f, -18.0f, 0.0f}; k5.legBR = {-6.0f, -8.0f, -23.0f, 0.0f};
        k5.tail = {25.0f * kDeg, -10.0f * kDeg, 25.0f * kDeg, 0.0f, 0.0f, 0.0f, 1.0f};
        k5.eyes.dizzy = 1.0f;

        CatPose k6 = k5;
        k6.root = {12.0f, 9.0f, 9.0f, -35.0f * kDeg, 0.0f, 150.0f * kDeg, 0.0f, 1.0f};
        k6.head.y = 34.0f; k6.head.yaw = -25.0f * kDeg; k6.head.pitch = 62.0f * kDeg;
        k6.legFL = {24.0f, -13.0f, 13.0f, 0.0f}; k6.legFR = {-24.0f, -9.0f, 12.0f, 0.0f};
        k6.legBL = {26.0f, -8.0f, -22.0f, 0.0f}; k6.legBR = {-18.0f, -13.0f, -22.0f, 0.0f};
        k6.tail.side = 0.0f; k6.tail.curlUp = -20.0f * kDeg; k6.tail.curlSide = -55.0f * kDeg;

        CatPose k7 = k6;
        k7.root.roll = 162.0f * kDeg; k7.root.y = 13.0f; k7.head.pitch = 50.0f * kDeg;
        k7.legFL = {28.0f, -14.0f, 18.0f, 0.0f}; k7.legBL = {30.0f, -8.0f, -28.0f, 0.0f};
        k7.legFR.x = -23.0f; k7.legFR.y = -10.0f; k7.legBR.x = -21.0f; k7.legBR.y = -14.0f;
        k7.tail.curlUp = 20.0f * kDeg;

        CatPose k8 = base;
        k8.root = {8.0f, 3.0f, 0.0f, -14.0f * kDeg, 0.0f, 34.0f * kDeg, 0.0f, 1.0f};
        k8.chest.y = 18.0f; k8.pelvis.y = 17.0f;
        k8.head = {5.0f, 37.0f, 21.0f, 0.0f, 14.0f * kDeg, -16.0f * kDeg};
        k8.eyes.dizzy = 0.5f;
        k8.legFL = {15.0f, 0.0f, 20.0f, 0.0f}; k8.legFR = {-6.0f, 0.0f, 17.0f, 0.0f};
        k8.legBL.x = 14.0f; k8.legBR.x = -7.0f;

        CatPose k9 = wideLegs(base);
        k9.chest.y = 25.0f; k9.pelvis.y = 23.5f; k9.head.y = 46.0f; k9.head.pitch = 5.0f * kDeg;

        return PoseSequence({
            {0.00f, base}, {0.05f, k1}, {0.13f, k2}, {0.34f, k2}, {0.43f, k3},
            {0.51f, k4}, {0.57f, k5, true}, {0.61f, k7}, {0.65f, k6},
            {0.82f, k6}, {0.885f, k8}, {0.925f, k9}, {1.00f, base}
        }, 0.02f, 0.012f, 0.0f);
    }();
    return seq;
}

CatPose evalSpinFall(float t) {
    CatPose p = spinFallSeq().eval(t);
    // Transfer root lateral offset into body parts rotated by root roll (matches lV in cat.js).
    float rx = p.root.x, rz = p.root.z;
    float c = std::cos(p.root.roll), s = std::sin(p.root.roll);
    p.root.x = p.root.z = 0.0f;
    p.pelvis.x += rx * c; p.pelvis.y -= rx * s; p.pelvis.z += rz;
    p.chest.x += rx * c; p.chest.y -= rx * s; p.chest.z += rz;
    p.head.x += rx * c; p.head.y -= rx * s; p.head.z += rz;
    for (auto* leg : {&p.legFL, &p.legFR, &p.legBL, &p.legBR}) {
        leg->x += rx * c; leg->y -= rx * s; leg->z += rz;
    }

    float r = clampf((t - 0.05f) / 0.35f, 0.0f, 1.0f);
    float ang = spinAngleCurve(t);
    float spinEnv = win(t, 0.07f, 0.43f, 0.05f);
    p.root.yaw += ang;
    applyTurnFeet(p, ang, kTau * 0.42f, 0.5f, 12.0f, spinEnv, {0.0f, 0.5f, 0.54f, 0.04f});
    p.root.x += 3.5f * spinEnv * ssin(ang / kTau);
    p.root.z += 3.5f * spinEnv * scos(ang / kTau);
    p.root.roll += 6.0f * kDeg * spinEnv * ssin(r * 3.0f);
    p.head.roll += 9.0f * kDeg * spinEnv * ssin(r * 3.0f - 0.12f);

    float kick = win(t, 0.64f, 0.85f, 0.05f);
    float ku = (t - 0.64f) / 0.115f;
    p.legFL.z += 3.5f * kick * ssin(ku);
    p.legBL.z += 3.0f * kick * ssin(ku - 0.3f);
    p.legFR.z += 2.0f * kick * ssin(ku - 0.5f);
    p.legBR.y += 2.0f * kick * ssin(ku - 0.2f);
    p.head.roll += 7.0f * kDeg * kick * ssin(ku * 0.5f);
    p.tail.curlUp += 40.0f * kDeg * bump(t, 0.745f, 0.05f);
    p.eyes.dizzy = smoothstep(0.12f, 0.20f, t) * (1.0f - smoothstep(0.885f, 0.90f, t));
    applyHeadShake(p, t, 0.885f, 0.985f, 3.0f);
    p.eyes.phase = (t < 0.92f) ? (3.0f * t * kTau) : 0.0f;
    p.fx.stars = smoothstep(0.52f, 0.60f, t) * (1.0f - smoothstep(0.85f, 0.90f, t));
    p.fx.phase = (t < 0.95f) ? frac(t * 3.0f) : 0.0f;
    return p;
}

CatPose evalRoll(float t) {
    CatPose p = CatPose::rest();
    p.root.pivotY = 22.0f;
    p.pelvis = {0.0f, 18.0f, -10.0f, 0.0f};
    p.chest = {0.0f, 26.0f, 0.0f, 0.0f};
    p.head = {0.0f, 21.0f, 14.0f, 0.0f, 32.0f * kDeg, 0.0f};
    p.legFL = {7.0f, 3.0f, 6.0f, 1.0f};
    p.legFR = {-7.0f, 3.0f, 6.0f, 1.0f};
    p.legBL = {9.0f, 2.0f, -2.0f, 1.0f};
    p.legBR = {-9.0f, 2.0f, -2.0f, 1.0f};
    p.tail = {-115.0f * kDeg, 0.0f, -120.0f * kDeg, 0.0f, 0.0f, 0.0f, 0.0f};
    float r = kTau * t;
    p.root.pitch = r;
    float g = std::pow(0.5f + 0.5f * std::cos(r - 130.0f * kDeg), 1.5f);
    p.earL.pitch = p.earR.pitch = (10.0f + 85.0f * g) * kDeg;
    p.root.y = 2.0f * g;
    p.shadow.scale = 1.0f - 0.06f * g;
    return p;
}

CatPose evalPouncePrep(float t) {
    t = clampf(t, 0.0f, 1.0f);
    float e = smoothstep(0.0f, 1.0f, t);
    CatPose p = CatPose::standingBase();
    // Hunter crouch with eager butt-wiggle before leap!
    float wiggle = std::sin(t * 20.0f) * 1.6f * e;
    p.root.squash = lerpf(1.0f, 0.88f, e);
    p.pelvis = {wiggle, lerpf(27.0f, 27.5f, e), lerpf(-16.0f, -15.0f, e), 0.0f};
    p.chest = {0.0f, lerpf(28.0f, 19.5f, e), lerpf(13.0f, 10.0f, e), 0.0f};
    p.head = {0.0f, lerpf(51.0f, 38.0f, e), lerpf(22.0f, 22.0f, e), 0.0f, 10.0f * kDeg * e, 0.0f};
    p.earL = p.earR = {24.0f * kDeg * e, 10.0f * kDeg * e};
    p.legFL = {10.5f, 0.0f, lerpf(17.0f, 15.0f, e), 0.35f * e};
    p.legFR = {-10.5f, 0.0f, lerpf(17.0f, 15.0f, e), 0.35f * e};
    p.legBL = {10.5f, 0.0f, -19.5f, 0.25f * e};
    p.legBR = {-10.5f, 0.0f, -19.5f, 0.25f * e};
    p.tail = {lerpf(40.0f, 12.0f, e) * kDeg, 18.0f * kDeg * std::sin(t * 16.0f),
              lerpf(45.0f, 16.0f, e) * kDeg, 26.0f * kDeg * std::sin(t * 16.0f - 0.8f), 0.0f, 0.0f, 1.0f};
    p.eyes.open = 1.12f;
    p.shadow.scale = lerpf(1.0f, 1.08f, e);
    return p;
}

CatPose evalPounceAir(float t) {
    t = clampf(t, 0.0f, 1.0f);
    CatPose p = CatPose::standingBase();
    // Full aerial arc: nose-up takeoff -> sleek level glide -> nose-down dive!
    p.root.pivotY = 24.0f;
    p.root.pitch = lerpf(-16.0f * kDeg, 18.0f * kDeg, smoothstep(0.0f, 1.0f, t));
    p.root.squash = 1.0f + 0.14f * std::sin(kPi * t);
    p.pelvis = {0.0f, 25.0f, -18.5f, 0.0f};
    p.chest = {0.0f, 27.5f, 17.5f, 0.0f};
    p.head = {0.0f, 44.0f, 28.5f, 0.0f, lerpf(-10.0f * kDeg, 12.0f * kDeg, t), 0.0f};
    p.earL = p.earR = {26.0f * kDeg, 8.0f * kDeg};
    p.legFL = {8.5f, lerpf(12.0f, 4.0f, t), 31.5f, 0.12f};
    p.legFR = {-8.5f, lerpf(12.0f, 4.0f, t), 31.5f, 0.12f};
    p.legBL = {9.0f, lerpf(10.0f, 2.0f, t), -33.0f, 0.15f};
    p.legBR = {-9.0f, lerpf(10.0f, 2.0f, t), -33.0f, 0.15f};
    p.tail = {lerpf(8.0f, 22.0f, t) * kDeg, 0.0f, 12.0f * kDeg, 0.0f, 0.0f, 0.0f, 0.0f};
    p.eyes.open = 1.08f;
    return p;
}

CatPose evalPounceLand(float t) {
    t = clampf(t, 0.0f, 1.0f);
    float dip = std::sin(kPi * std::min(1.0f, t / 0.55f)) * (t < 0.55f ? 1.0f : 0.0f);
    float rec = smoothstep(0.25f, 1.0f, t);
    CatPose p = CatPose::standingBase();
    // Cushioned impact squash and recovery
    p.root.squash = lerpf(1.0f, 0.78f, t < 0.25f ? (t / 0.25f) : (1.0f - smoothstep(0.25f, 1.0f, t)));
    p.pelvis = {0.0f, lerpf(24.0f, 28.0f, rec), -15.5f, 0.0f};
    p.chest = {0.0f, lerpf(21.0f, 29.5f, rec), lerpf(16.0f, 14.0f, rec), 0.0f};
    p.head = {0.0f, lerpf(40.0f, 52.0f, rec), lerpf(24.5f, 23.0f, rec), 0.0f, 12.0f * kDeg * dip, 0.0f};
    p.earL = p.earR = {18.0f * kDeg * (1.0f - rec), 8.0f * kDeg * (1.0f - rec)};
    p.legFL = {10.0f, 0.0f, lerpf(24.0f, 17.0f, rec), 0.0f};
    p.legFR = {-10.0f, 0.0f, lerpf(24.0f, 17.0f, rec), 0.0f};
    p.legBL = {10.5f, 0.0f, -18.5f, 0.0f};
    p.legBR = {-10.5f, 0.0f, -18.5f, 0.0f};
    p.tail = {lerpf(56.0f, 48.0f, rec) * kDeg, 0.0f, 40.0f * kDeg, 0.0f, 0.0f, 0.0f, 1.0f};
    p.fx.impactL = p.fx.impactR = (t < 0.45f) ? ((1.0f - t / 0.45f) * 0.65f) : 0.0f;
    p.fx.phase = (t < 0.45f) ? (t / 0.45f) : 0.0f;
    p.shadow.scale = lerpf(1.12f, 1.0f, rec);
    return p;
}

} // namespace

CatClipMeta meta(CatClipId id) {
    switch (id) {
    case CatClipId::Idle:       return {4.00f, true, 0.0f};
    case CatClipId::Walk:       return {0.72f, true, kWalkStride};
    case CatClipId::Run:        return {0.44f, true, kRunStride};
    case CatClipId::Sit:        return {4.00f, true, 0.0f};
    case CatClipId::Loading:    return {3.20f, true, 0.0f};
    case CatClipId::LieDown:    return {2.10f, false, 0.0f};
    case CatClipId::Sleep:      return {3.60f, true, 0.0f};
    case CatClipId::Wake:       return {2.80f, false, 0.0f};
    case CatClipId::PawLeft:    return {0.42f, false, 0.0f};
    case CatClipId::PawRight:   return {0.42f, false, 0.0f};
    case CatClipId::PawBoth:    return {0.52f, false, 0.0f};
    case CatClipId::SpinFall:   return {3.60f, false, 0.0f};
    case CatClipId::Purr360:    return {2.60f, false, 0.0f};
    case CatClipId::Stretch:    return {2.80f, true, 0.0f};
    case CatClipId::Meow:       return {1.10f, false, 0.0f};
    case CatClipId::Roll:       return {0.64f, true, 0.0f};
    case CatClipId::PouncePrep: return {0.10f, false, 0.0f};
    case CatClipId::PounceAir:  return {0.34f, false, 0.0f};
    case CatClipId::PounceLand: return {0.13f, false, 0.0f};
    }
    return {4.0f, true, 0.0f};
}

CatPose sampleStretch(float t, float frontLiftHeight) {
    float r = clampf(frontLiftHeight / 34.0f, 0.0f, 1.0f);
    float b2 = 0.5f - 0.5f * scos(2.0f * t);
    float b1 = 0.5f - 0.5f * scos(t);
    CatPose p = CatPose::idleBase();
    p.pelvis = {0.0f, 32.0f - 2.0f * r, -20.0f - 1.5f * b1, 0.0f};
    p.chest = {0.0f, 15.5f + 8.0f * r + 0.6f * b2, 11.0f - b1, 0.0f};
    p.head = {0.0f, 32.0f + 27.0f * r + 0.8f * b2, 21.0f - 9.0f * r - b1,
              0.0f, (4.0f - 2.0f * r) * kDeg, 3.0f * kDeg * ssin(t)};
    p.earL = p.earR = {14.0f * kDeg, 8.0f * kDeg};
    p.tail = {74.0f * kDeg, 12.0f * kDeg * ssin(t), 34.0f * kDeg, 34.0f * kDeg * ssin(t - 0.14f), 0.0f, 0.0f, 1.0f};
    p.legFL = {6.5f - r, frontLiftHeight, kPawReachZ, 0.0f};
    p.legFR = {-(6.5f - r), frontLiftHeight, kPawReachZ, 0.0f};
    p.legBL.z = -22.0f;
    p.legBR.z = -22.0f;
    p.eyes.open = 1.0f - bump(t, 0.5f, 0.05f);
    return p;
}

float meowEnvelope(float t) {
    return smoothstep(0.03f, 0.17f, t) * (1.0f - smoothstep(0.72f, 0.95f, t)) - 0.16f * bump(t, 0.03f, 0.05f);
}

void applyMeow(CatPose& p, float amount, float loud, float clockSec) {
    float c = amount * (0.6f + 0.4f * loud);
    float w = clampf(amount, 0.0f, 1.0f);
    float l = std::max(0.0f, amount) * loud;
    p.pelvis.y += -1.5f * c;
    p.chest.y += 3.0f * c;
    p.chest.z += 1.5f * c;
    p.head.y += 6.0f * c;
    p.head.z += 3.0f * c;
    p.head.pitch += -19.0f * kDeg * c;
    p.earL.pitch += 20.0f * kDeg * c;
    p.earL.splay += 16.0f * kDeg * c;
    p.earR.pitch += 20.0f * kDeg * c;
    p.earR.splay += 16.0f * kDeg * c;
    p.tail.lift += 16.0f * kDeg * c;
    p.tail.curlUp += -22.0f * kDeg * c;
    p.mouth.open = std::max(p.mouth.open, w * (0.62f + 0.38f * loud) * (1.0f + 0.07f * std::sin(clockSec * 41.0f)));
    p.head.x += 0.5f * l * std::sin(clockSec * 67.0f);
    p.head.roll += 1.6f * kDeg * l * std::sin(clockSec * 53.0f);
    p.eyes.happy = std::max(p.eyes.happy, smoothstep(0.3f, 0.7f, amount));
    p.fx.meow = std::max(p.fx.meow, w);
    p.fx.loud = loud;
    p.fx.boil = static_cast<float>(static_cast<int>(std::floor(clockSec * 7.0f)) % 3);
}

CatPose sample(CatClipId id, float t, float yaw) {
    switch (id) {
    case CatClipId::Idle:     return evalIdle(t);
    case CatClipId::Walk:     return evalWalk(t);
    case CatClipId::Run:      return evalRun(t);
    case CatClipId::Sit:      return evalSit(t);
    case CatClipId::Loading:  return evalLoading(t);
    case CatClipId::LieDown:  return evalLieDown(t);
    case CatClipId::Sleep:    return evalSleep(t);
    case CatClipId::Wake:     return evalWake(t);
    case CatClipId::PawLeft:  return evalPawOne(t, yaw, 1.0f);
    case CatClipId::PawRight: return evalPawOne(t, yaw, -1.0f);
    case CatClipId::PawBoth:  return evalPawBoth(t, yaw);
    case CatClipId::SpinFall: return evalSpinFall(t);
    case CatClipId::Purr360:  return evalPurr360(t);
    case CatClipId::Stretch:  return sampleStretch(t, 0.0f);
    case CatClipId::Meow: {
        CatPose p = evalIdle(0.0f);
        applyMeow(p, meowEnvelope(t), 1.0f, t * 1.1f);
        return p;
    }
    case CatClipId::Roll:       return evalRoll(t);
    case CatClipId::PouncePrep: return evalPouncePrep(t);
    case CatClipId::PounceAir:  return evalPounceAir(t);
    case CatClipId::PounceLand: return evalPounceLand(t);
    }
    return evalIdle(0.0f);
}

float sitMatchFracInLieDown() {
    static const float cached = []() {
        CatPose sit0 = evalSit(0.0f);
        float bestT = 0.0f, bestErr = 1e9f;
        for (int i = 0; i <= 80; ++i) {
            float u = static_cast<float>(i) / 80.0f * 0.6f;
            CatPose q = evalLieDown(u);
            float err = (q.pelvis.x - sit0.pelvis.x) * (q.pelvis.x - sit0.pelvis.x) +
                        (q.pelvis.y - sit0.pelvis.y) * (q.pelvis.y - sit0.pelvis.y) +
                        (q.pelvis.z - sit0.pelvis.z) * (q.pelvis.z - sit0.pelvis.z) +
                        (q.chest.x - sit0.chest.x) * (q.chest.x - sit0.chest.x) +
                        (q.chest.y - sit0.chest.y) * (q.chest.y - sit0.chest.y) +
                        (q.chest.z - sit0.chest.z) * (q.chest.z - sit0.chest.z) +
                        (q.head.x - sit0.head.x) * (q.head.x - sit0.head.x) +
                        (q.head.y - sit0.head.y) * (q.head.y - sit0.head.y) +
                        (q.head.z - sit0.head.z) * (q.head.z - sit0.head.z);
            if (err < bestErr) { bestErr = err; bestT = u; }
        }
        return bestT;
    }();
    return cached;
}

float wakeRiseFrac() {
    static const float cached = []() {
        CatPose idle0 = evalIdle(0.0f);
        for (int i = 0; i <= 100; ++i) {
            float u = static_cast<float>(i) / 100.0f;
            if (evalWake(u).pelvis.y > 0.8f * idle0.pelvis.y) return u;
        }
        return 0.35f;
    }();
    return cached;
}

} // namespace ac::cat_clips
