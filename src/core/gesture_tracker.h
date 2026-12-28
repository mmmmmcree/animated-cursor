#pragma once

#include "math_utils.h"
#include "types.h"
#include <algorithm>
#include <cmath>
#include <deque>
#include <vector>

namespace ac {

enum class GestureKind {
    None = 0,
    SoftPet = 1,
    HardShake = 2
};

struct GestureResult {
    GestureKind kind = GestureKind::None;
    int strokes = 0;
    Vec2 center{};
    float maxLen = 0.0f;
};

// Port of CatCursor/Resources/cat.js Shake gesture tracker (class Wq).
// Distinguishes rapid wide hard shakes (dizzy spinFall) from localized gentle
// back-and-forth petting strokes (purr360 / happy giggle).
class GestureTracker {
public:
    struct Stroke {
        float len = 0.0f;
        float durSec = 0.0f;
        float path = 0.0f;
        float ux = 0.0f;
        float uy = 0.0f;
        double t0Ms = 0.0;
        double tMs = 0.0;
        float mx = 0.0f;
        float my = 0.0f;
    };

    void reset() {
        strokes_.clear();
        hasLast_ = false;
        hasCurr_ = false;
    }

    bool add(Vec2 pos, double timeMs) {
        if (!hasLast_) {
            last_ = {pos.x, pos.y, timeMs};
            hasLast_ = true;
            curr_ = {pos.x, pos.y, timeMs, pos.x, pos.y, timeMs, 0.0f, 0.0f};
            hasCurr_ = true;
            return false;
        }
        float step = std::hypot(pos.x - last_.x, pos.y - last_.y);
        if (step < 2.5f) {
            if (std::hypot(curr_.ex - curr_.px, curr_.ey - curr_.py) < 4.0f) {
                curr_.pt = timeMs;
            }
            return false;
        }
        last_ = {pos.x, pos.y, timeMs};
        curr_.path += step;
        float dx = curr_.ex - curr_.px;
        float dy = curr_.ey - curr_.py;
        float segLen = std::hypot(dx, dy);
        if (segLen < 4.0f) {
            curr_.ex = pos.x;
            curr_.ey = pos.y;
            curr_.et = timeMs;
            curr_.pathE = curr_.path;
            return false;
        }
        float proj = ((pos.x - curr_.ex) * dx + (pos.y - curr_.ey) * dy) / segLen;
        if (proj >= 0.0f) {
            curr_.ex = pos.x;
            curr_.ey = pos.y;
            curr_.et = timeMs;
            curr_.pathE = curr_.path;
            return false;
        }
        if (-proj < std::max(5.0f, 0.1f * segLen)) {
            return false;
        }

        Stroke s;
        s.len = segLen;
        s.durSec = std::max(0.004f, static_cast<float>((curr_.et - curr_.pt) / 1000.0));
        s.path = curr_.pathE;
        s.ux = dx / segLen;
        s.uy = dy / segLen;
        s.t0Ms = curr_.pt;
        s.tMs = curr_.et;
        s.mx = (curr_.ex + curr_.px) * 0.5f;
        s.my = (curr_.ey + curr_.py) * 0.5f;
        strokes_.push_back(s);
        if (strokes_.size() > 24) strokes_.pop_front();

        float nextDist = std::hypot(pos.x - curr_.ex, pos.y - curr_.ey);
        curr_ = {curr_.ex, curr_.ey, curr_.et, pos.x, pos.y, timeMs, nextDist, nextDist};
        return true;
    }

    GestureResult read(double timeMs) const {
        constexpr float kStraight = 1.27f;
        constexpr int kHardStrokes = 4;
        constexpr float kHardWithin = 1.0f;
        constexpr float kHardLen = 55.0f;
        constexpr float kHardSpeed = 1100.0f;
        constexpr float kHardEach = 420.0f;
        constexpr float kHardEven = 0.25f;

        constexpr int kSoftStrokes = 3;
        constexpr float kSoftMin = 0.45f;
        constexpr float kSoftWithin = 2.6f;
        constexpr float kSoftLenMin = 7.0f;
        constexpr float kSoftLenMax = 200.0f;
        constexpr float kSoftDurMin = 0.06f;
        constexpr float kSoftDur = 0.36f;
        constexpr float kSoftSpeedMin = 40.0f;
        constexpr float kSoftSpeedMax = 1100.0f;
        constexpr float kSoftEven = 0.30f;
        constexpr float kSoftGrow = 1.5f;

        std::vector<const Stroke*> chain;
        for (int i = static_cast<int>(strokes_.size()) - 1; i >= 0; --i) {
            const Stroke& g = strokes_[static_cast<size_t>(i)];
            const Stroke* prev = chain.empty() ? nullptr : chain.back();
            if (g.len < kSoftLenMin || g.durSec > 0.6f) break;
            if (g.path / g.len > kStraight + (g.len < 32.0f ? 4.5f : 1.5f) / g.len) break;
            if (prev && ((g.ux * prev->ux + g.uy * prev->uy > -0.78f) || (prev->t0Ms - g.tMs > 60.0))) {
                break;
            }
            chain.push_back(&g);
        }

        GestureResult res;
        if (chain.empty() || timeMs - chain[0]->tMs >= 420.0) return res;

        res.strokes = static_cast<int>(chain.size());
        size_t avgN = std::min<size_t>(2, chain.size());
        for (size_t i = 0; i < avgN; ++i) {
            res.center.x += chain[i]->mx / static_cast<float>(avgN);
            res.center.y += chain[i]->my / static_cast<float>(avgN);
            res.maxLen = std::max(res.maxLen, chain[i]->len);
        }

        auto evenness = [](const std::vector<const Stroke*>& list, size_t count) {
            float mn = list[0]->len, mx = list[0]->len;
            for (size_t i = 1; i < count; ++i) {
                mn = std::min(mn, list[i]->len);
                mx = std::max(mx, list[i]->len);
            }
            return (mx > 1e-5f) ? (mn / mx) : 0.0f;
        };

        if (chain.size() >= kHardStrokes) {
            float sumLen = 0.0f, sumDur = 0.0f;
            bool allFast = true;
            for (size_t i = 0; i < kHardStrokes; ++i) {
                sumLen += chain[i]->len;
                sumDur += chain[i]->durSec;
                if (chain[i]->len / chain[i]->durSec < kHardEach) allFast = false;
            }
            if (sumDur <= kHardWithin &&
                (sumLen / kHardStrokes) >= kHardLen &&
                (sumLen / sumDur) >= kHardSpeed &&
                allFast &&
                evenness(chain, kHardStrokes) >= kHardEven) {
                res.kind = GestureKind::HardShake;
                return res;
            }
        }

        std::vector<const Stroke*> soft;
        for (size_t i = 0; i < chain.size(); ++i) {
            const Stroke* b = chain[i];
            if (timeMs - b->t0Ms < kSoftWithin * 1000.0 && b->len <= kSoftLenMax && b->durSec >= kSoftDurMin) {
                if (soft.size() == i) soft.push_back(b);
            }
        }
        if (soft.size() >= kSoftStrokes && hasCurr_) {
            float sumLen = 0.0f, sumDur = 0.0f;
            for (const Stroke* b : soft) {
                sumLen += b->len;
                sumDur += b->durSec;
            }
            float rateTop = (soft[0]->len + soft[1]->len) / (soft[0]->durSec + soft[1]->durSec);
            float tailLen = 0.0f, tailDur = 0.0f;
            for (size_t i = 2; i < soft.size(); ++i) {
                tailLen += soft[i]->len;
                tailDur += soft[i]->durSec;
            }
            float rateRest = (tailDur > 1e-5f) ? (tailLen / tailDur) : 0.0f;
            float spanDist = std::hypot(soft[0]->mx - soft[kSoftStrokes - 1]->mx,
                                        soft[0]->my - soft[kSoftStrokes - 1]->my);
            float curDur = std::max(0.03f, static_cast<float>((curr_.et - curr_.pt) / 1000.0));
            float curLen = std::hypot(curr_.ex - curr_.px, curr_.ey - curr_.py);
            float avgSpd = sumLen / sumDur;
            bool growing = (rateRest > 1e-5f && rateTop > kSoftGrow * rateRest) ||
                           (curLen > 0.6f * soft[0]->len && (curLen / curDur) > kSoftGrow * 1.25f * avgSpd);

            float totalSpanSec = static_cast<float>((timeMs - soft.back()->t0Ms) / 1000.0);
            float avgLen = sumLen / static_cast<float>(soft.size());
            float avgDur = sumDur / static_cast<float>(soft.size());
            if (totalSpanSec >= kSoftMin &&
                avgDur <= kSoftDur &&
                avgSpd >= kSoftSpeedMin &&
                avgSpd < kSoftSpeedMax &&
                rateTop < kSoftSpeedMax &&
                evenness(soft, kSoftStrokes) >= kSoftEven &&
                spanDist < 1.1f * avgLen &&
                !growing) {
                res.kind = GestureKind::SoftPet;
                return res;
            }
        }
        return res;
    }

private:
    struct Sample {
        float x = 0.0f;
        float y = 0.0f;
        double t = 0.0;
    };
    struct CurrStroke {
        float px = 0.0f, py = 0.0f;
        double pt = 0.0;
        float ex = 0.0f, ey = 0.0f;
        double et = 0.0;
        float path = 0.0f;
        float pathE = 0.0f;
    };

    std::deque<Stroke> strokes_;
    Sample last_{};
    bool hasLast_ = false;
    CurrStroke curr_{};
    bool hasCurr_ = false;
};

} // namespace ac
