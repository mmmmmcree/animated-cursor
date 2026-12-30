#include "chase_physics.h"
#include "sdf_rig.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace ac {

namespace {

inline float wrap0ToTau(float a) {
    float r = std::fmod(a, kTau);
    return (r < 0.0f) ? (r + kTau) : r;
}

inline void exactCriticallyDampedScalar(float& x, float& v, float target, float omega, float dt) {
    float w = std::max(0.5f, omega);
    float e = std::exp(-w * dt);
    float err = x - target;
    float c2 = v + w * err;
    x = target + e * (err + c2 * dt);
    v = e * (v - w * c2 * dt);
}

inline Vec2 clampLen(Vec2 v, float maxLen) {
    float l = length2(v);
    if (l > maxLen && l > 1e-5f) return v * (maxLen / l);
    return v;
}

inline float l4SoftCap(float a, float cap) {
    if (cap <= 1e-4f || a <= 1e-4f) return 0.0f;
    float a2 = a * a;
    float c2 = cap * cap;
    return (a * cap) / std::sqrt(std::sqrt(std::max(1e-12f, a2 * a2 + c2 * c2)));
}

inline Vec2 softCapVec(Vec2 v, float cap) {
    float len = length2(v);
    if (len <= 1e-4f) return {};
    return v * (l4SoftCap(len, cap) / len);
}

inline float signedBoxClearance(Vec2 p, Vec2 boxMin, Vec2 boxMax) {
    return std::min({p.x - boxMin.x, boxMax.x - p.x, p.y - boxMin.y, boxMax.y - p.y});
}

inline float arcSignedClearance(float tStart, float arcDelta, float radius,
                                Vec2 boxMin, Vec2 boxMax) {
    constexpr float kSamples[3] = {0.25f, 0.50f, 0.75f};
    float minClear = 1e9f;
    for (float u : kSamples) {
        float ang = tStart + arcDelta * u;
        Vec2 pt{radius * std::cos(ang), radius * std::sin(ang)};
        minClear = std::min(minClear, signedBoxClearance(pt, boxMin, boxMax));
    }
    return minClear;
}

inline float closestPointOnSegmentDist(Vec2 a, Vec2 b) {
    Vec2 seg = b - a;
    float lenSq = seg.x * seg.x + seg.y * seg.y;
    if (lenSq <= 1e-6f) return length2(a);
    float t = clampf(-(a.x * seg.x + a.y * seg.y) / lenSq, 0.0f, 1.0f);
    return length2(a + seg * t);
}

inline float tangentArcLength(float r1, float r2, float R, float& outArcAbs) {
    float l1 = std::sqrt(std::max(0.0f, r1 * r1 - R * R));
    float l2 = std::sqrt(std::max(0.0f, r2 * r2 - R * R));
    return l1 + R * outArcAbs + l2;
}

} // namespace

ChaseController::ChaseController(ChaseProfile profile)
    : profile_(profile), facingYaw3D_(profile.restYaw3D) {
    out_.facingYaw3D = profile_.restYaw3D;
}

void ChaseController::setProfile(const ChaseProfile& profile) {
    profile_ = profile;
}

bool ChaseController::isInsideMonitor(Vec2 p, const RectI& rect, float s) const {
    float minX = rect.left + profile_.marginX * s;
    float maxX = rect.right - profile_.marginX * s;
    float minY = rect.top + profile_.marginTop * s;
    float maxY = rect.bottom - profile_.marginBottom * s;
    if (minX > maxX || minY > maxY) return true;
    return p.x >= minX && p.x <= maxX && p.y >= minY && p.y <= maxY;
}

Vec2 ChaseController::clampToMonitor(Vec2 p, const RectI& rect, float s) const {
    float minX = rect.left + profile_.marginX * s;
    float maxX = rect.right - profile_.marginX * s;
    float minY = rect.top + profile_.marginTop * s;
    float maxY = rect.bottom - profile_.marginBottom * s;
    if (minX > maxX) minX = maxX = (rect.left + rect.right) * 0.5f;
    if (minY > maxY) minY = maxY = (rect.top + rect.bottom) * 0.5f;
    return {clampf(p.x, minX, maxX), clampf(p.y, minY, maxY)};
}

Vec2 ChaseController::clampPosForMotion(Vec2 p, const RectI& rect, float s) const {
    if (!crossingMonitor_) return clampToMonitor(p, rect, s);
    Vec2 pPrev{
        clampf(p.x, static_cast<float>(prevMonitorRect_.left), static_cast<float>(prevMonitorRect_.right)),
        clampf(p.y, static_cast<float>(prevMonitorRect_.top), static_cast<float>(prevMonitorRect_.bottom))
    };
    Vec2 pCurr{
        clampf(p.x, static_cast<float>(rect.left), static_cast<float>(rect.right)),
        clampf(p.y, static_cast<float>(rect.top), static_cast<float>(rect.bottom))
    };
    return (length2(p - pPrev) <= length2(p - pCurr)) ? pPrev : pCurr;
}

Vec2 ChaseController::toQ(Vec2 footPos, Vec2 cursorPos, const FrameMetrics& fm) const {
    return {
        (footPos.x - cursorPos.x) / fm.rx,
        (footPos.y + profile_.bodyCenterOffsetY * fm.sCur - cursorPos.y) / fm.ry
    };
}

Vec2 ChaseController::fromQ(Vec2 q, Vec2 cursorPos, const FrameMetrics& fm) const {
    return {
        cursorPos.x + q.x * fm.rx,
        cursorPos.y + q.y * fm.ry - profile_.bodyCenterOffsetY * fm.sCur
    };
}

void ChaseController::computeMonitorBoxQ(const RectI& rect, Vec2 cursorPos, const FrameMetrics& fm,
                                         Vec2& outMinQ, Vec2& outMaxQ) const {
    float minX = rect.left + profile_.marginX * fm.sCur;
    float maxX = rect.right - profile_.marginX * fm.sCur;
    float minY = rect.top + profile_.marginTop * fm.sCur;
    float maxY = rect.bottom - profile_.marginBottom * fm.sCur;
    if (minX > maxX) minX = maxX = (rect.left + rect.right) * 0.5f;
    if (minY > maxY) minY = maxY = (rect.top + rect.bottom) * 0.5f;
    outMinQ = toQ({minX, minY}, cursorPos, fm);
    outMaxQ = toQ({maxX, maxY}, cursorPos, fm);
}

// Exact circle-box feasible anchor projection: zero snap discontinuity, angle-continuous tiebreak.
Vec2 ChaseController::projectOutsideDiskInBox(Vec2 qDes, float radius, Vec2 boxMin, Vec2 boxMax,
                                              float prevTheta, bool hasPrev, float& outTheta) const {
    if (boxMin.x > boxMax.x || boxMin.y > boxMax.y) {
        Vec2 center{(boxMin.x + boxMax.x) * 0.5f, (boxMin.y + boxMax.y) * 0.5f};
        outTheta = std::atan2(center.y, center.x);
        return center;
    }

    Vec2 clamped{clampf(qDes.x, boxMin.x, boxMax.x), clampf(qDes.y, boxMin.y, boxMax.y)};
    if (radius <= 0.01f || length2(clamped) >= radius) {
        outTheta = (length2(clamped) > 1e-4f) ? std::atan2(clamped.y, clamped.x) : prevTheta;
        return clamped;
    }

    std::array<Vec2, 16> cands{};
    size_t count = 0;
    auto pushIfInBox = [&](Vec2 p) {
        constexpr float kEps = 1e-3f;
        if (count >= cands.size()) return;
        if (p.x >= boxMin.x - kEps && p.x <= boxMax.x + kEps &&
            p.y >= boxMin.y - kEps && p.y <= boxMax.y + kEps) {
            cands[count++] = {clampf(p.x, boxMin.x, boxMax.x), clampf(p.y, boxMin.y, boxMax.y)};
        }
    };

    float rLen = length2(clamped);
    Vec2 radDir = (rLen > 0.05f) ? (clamped / rLen) : Vec2{std::cos(prevTheta), std::sin(prevTheta)};
    pushIfInBox(radDir * radius);

    const float r2 = radius * radius;
    const float xs[2] = {boxMin.x, boxMax.x};
    for (float x : xs) {
        float rem = r2 - x * x;
        if (rem >= 0.0f) {
            float y = std::sqrt(rem);
            pushIfInBox({x, y});
            if (y > 1e-4f) pushIfInBox({x, -y});
        }
    }
    const float ys[2] = {boxMin.y, boxMax.y};
    for (float y : ys) {
        float rem = r2 - y * y;
        if (rem >= 0.0f) {
            float x = std::sqrt(rem);
            pushIfInBox({x, y});
            if (x > 1e-4f) pushIfInBox({-x, y});
        }
    }

    if (count > 0) {
        Vec2 best = cands[0];
        float bestCost = 1e9f;
        for (size_t i = 0; i < count; ++i) {
            float th = std::atan2(cands[i].y, cands[i].x);
            float angCost = hasPrev ? (0.12f * std::abs(angleWrap(th - prevTheta))) : 0.0f;
            float cost = length2(cands[i] - qDes) + angCost;
            if (cost < bestCost) {
                bestCost = cost;
                best = cands[i];
            }
        }
        outTheta = std::atan2(best.y, best.x);
        return best;
    }

    // Corner-pinch fallback when entire disk exceeds remaining monitor space.
    const Vec2 corners[4] = {
        {boxMax.x, boxMax.y}, {boxMin.x, boxMax.y}, {boxMax.x, boxMin.y}, {boxMin.x, boxMin.y}
    };
    Vec2 best = corners[0];
    float bestR = -1.0f;
    for (Vec2 c : corners) {
        float r = length2(c);
        if (r > bestR) {
            bestR = r;
            best = c;
        }
    }
    outTheta = (bestR > 1e-4f) ? std::atan2(best.y, best.x) : prevTheta;
    return best;
}

// Analytic tangent-arc geodesic around the cursor focus ellipse with corner-pinch relaxation.
ChaseController::GeodesicPlan ChaseController::planGeodesicAroundDisk(
    Vec2 q, Vec2 qGoal, float radius, Vec2 boxMin, Vec2 boxMax,
    float& detourSide, bool& detourLatched, const FrameMetrics& fm) const {
    GeodesicPlan plan{};
    plan.effectiveR = radius;

    Vec2 seg = qGoal - q;
    Vec2 segPx{seg.x * fm.rx, seg.y * fm.ry};
    float segPxLen = length2(segPx);
    if (radius <= 0.01f || segPxLen <= 1e-3f) {
        plan.dirPx = (segPxLen > 1e-3f) ? (segPx / segPxLen) : lastMoveDir_;
        plan.distPx = segPxLen;
        if (radius <= 0.01f) detourLatched = false;
        return plan;
    }

    float dMin = closestPointOnSegmentDist(q, qGoal);
    if (dMin >= radius - 1e-3f) {
        if (detourLatched && dMin >= radius + 0.12f) {
            detourLatched = false;
        }
        plan.dirPx = segPx / segPxLen;
        plan.distPx = segPxLen;
        return plan;
    }

    plan.obstructed = true;
    float r1 = std::max(radius, length2(q));
    float r2 = std::max(radius, length2(qGoal));
    float th1 = (length2(q) > 1e-4f) ? std::atan2(q.y, q.x) : (detourSide > 0.0f ? 0.7854f : -2.3562f);
    float th2 = (length2(qGoal) > 1e-4f) ? std::atan2(qGoal.y, qGoal.x) : 0.7854f;
    float alpha = std::acos(clampf(radius / r1, 0.0f, 1.0f));
    float beta = std::acos(clampf(radius / r2, 0.0f, 1.0f));

    struct ArcCandidate {
        float t1 = 0.0f;
        float arcDelta = 0.0f;
        float clearance = 0.0f;
        float length = 0.0f;
        float midSin = 0.0f;
    };
    auto evalSide = [&](float side, float rEff) -> ArcCandidate {
        float t1 = th1 + side * alpha;
        float t2 = th2 - side * beta;
        float arcAbs = (side > 0.0f) ? wrap0ToTau(t2 - t1) : wrap0ToTau(t1 - t2);
        if (arcAbs > kPi + 0.55f) arcAbs = 0.0f;
        float arcDelta = side * arcAbs;
        float clear = arcSignedClearance(t1, arcDelta, rEff, boxMin, boxMax);
        float len = tangentArcLength(r1, r2, rEff, arcAbs);
        float midAng = t1 + arcDelta * 0.5f;
        return ArcCandidate{t1, arcDelta, clear, len, std::sin(midAng)};
    };

    ArcCandidate pos = evalSide(1.0f, radius);
    ArcCandidate neg = evalSide(-1.0f, radius);
    float bestClear = std::max(pos.clearance, neg.clearance);
    if (bestClear < 0.0f) {
        plan.effectiveR = clampf(radius + bestClear - 0.06f, 0.35f * radius, radius);
        alpha = std::acos(clampf(plan.effectiveR / std::max(plan.effectiveR, length2(q)), 0.0f, 1.0f));
        beta = std::acos(clampf(plan.effectiveR / std::max(plan.effectiveR, length2(qGoal)), 0.0f, 1.0f));
        pos = evalSide(1.0f, plan.effectiveR);
        neg = evalSide(-1.0f, plan.effectiveR);
    }

    if (detourLatched) {
        const ArcCandidate& cur = (detourSide > 0.0f) ? pos : neg;
        const ArcCandidate& oth = (detourSide > 0.0f) ? neg : pos;
        if (cur.clearance < -0.02f && oth.clearance > cur.clearance + 0.10f) {
            detourSide = -detourSide;
        }
    } else {
        if (pos.clearance >= 0.0f && neg.clearance < 0.0f) {
            detourSide = 1.0f;
        } else if (neg.clearance >= 0.0f && pos.clearance < 0.0f) {
            detourSide = -1.0f;
        } else if (pos.clearance < 0.0f && neg.clearance < 0.0f) {
            detourSide = (pos.clearance >= neg.clearance) ? 1.0f : -1.0f;
        } else if (std::abs(pos.length - neg.length) < 0.08f) {
            detourSide = (pos.midSin >= neg.midSin) ? 1.0f : -1.0f;
        } else {
            detourSide = (pos.length <= neg.length) ? 1.0f : -1.0f;
        }
        detourLatched = true;
    }

    const ArcCandidate& chosen = (detourSide > 0.0f) ? pos : neg;
    float t1 = chosen.t1;
    float arcAbs = std::abs(chosen.arcDelta);
    float rEff = plan.effectiveR;
    Vec2 pT1{rEff * std::cos(t1), rEff * std::sin(t1)};
    Vec2 toT1 = pT1 - q;
    float dT1 = length2(toT1);
    Vec2 uToT1 = (dT1 > 1e-4f) ? (toT1 / dT1) : Vec2{-detourSide * std::sin(th1), detourSide * std::cos(th1)};
    Vec2 uTang{-detourSide * std::sin(th1), detourSide * std::cos(th1)};
    Vec2 uGoal = seg / std::max(1e-4f, length2(seg));

    float tangBlend = 1.0f - smoothstep(0.08f, 0.42f, dT1);
    float exitBlend = 1.0f - smoothstep(0.05f, 0.35f, arcAbs);
    Vec2 uQ = lerp2(uToT1, uTang, tangBlend);
    uQ = lerp2(uQ, uGoal, exitBlend * (1.0f - smoothstep(rEff, rEff + 0.25f, length2(q))));

    Vec2 uPx{uQ.x * fm.rx, uQ.y * fm.ry};
    float uLen = length2(uPx);
    plan.dirPx = (uLen > 1e-4f) ? (uPx / uLen) : (segPx / segPxLen);

    // Approximate geodesic arc length in pixel units for accurate arrival envelope.
    float dT1Px = length2({toT1.x * fm.rx, toT1.y * fm.ry});
    Vec2 pT2{rEff * std::cos(th2 - detourSide * beta), rEff * std::sin(th2 - detourSide * beta)};
    Vec2 toGoalFromT2 = qGoal - pT2;
    float dT2Px = length2({toGoalFromT2.x * fm.rx, toGoalFromT2.y * fm.ry});
    float avgR = 0.5f * (fm.rx + fm.ry);
    plan.distPx = std::max(segPxLen, dT1Px + rEff * arcAbs * avgR + dT2Px);
    return plan;
}

Vec2 ChaseController::computeRestTarget(const ChaseInput& in, const FrameMetrics& fm, bool updateHysteresis) {
    Vec2 baseRest = fm.customOffset ? in.userOffset : profile_.defaultRestOffset;
    float magX = std::abs(baseRest.x) * fm.sCur;
    float magY = std::abs(baseRest.y) * fm.sCur;
    float prefSignX = (baseRest.x >= 0.0f) ? 1.0f : -1.0f;
    float prefSignY = (baseRest.y >= 0.0f) ? 1.0f : -1.0f;
    float hyst = profile_.restFlipHyst * fm.sCur;
    float minX = in.monitorRect.left + profile_.marginX * fm.sCur;
    float maxX = in.monitorRect.right - profile_.marginX * fm.sCur;
    float minY = in.monitorRect.top + profile_.marginTop * fm.sCur;
    float maxY = in.monitorRect.bottom - profile_.marginBottom * fm.sCur;

    if (updateHysteresis) {
        if (prefSignX > 0.0f) {
            if (restFlipX_ >= 0 && in.cursorPos.x + magX > maxX) restFlipX_ = -1;
            else if (restFlipX_ < 0 && in.cursorPos.x + magX < maxX - hyst) restFlipX_ = 1;
        } else {
            if (restFlipX_ <= 0 && in.cursorPos.x - magX < minX) restFlipX_ = 1;
            else if (restFlipX_ > 0 && in.cursorPos.x - magX > minX + hyst) restFlipX_ = -1;
        }
        if (prefSignY > 0.0f) {
            if (restFlipY_ >= 0 && in.cursorPos.y + magY > maxY) restFlipY_ = -1;
            else if (restFlipY_ < 0 && in.cursorPos.y + magY < maxY - hyst) restFlipY_ = 1;
        } else {
            if (restFlipY_ <= 0 && in.cursorPos.y - magY < minY) restFlipY_ = 1;
            else if (restFlipY_ > 0 && in.cursorPos.y - magY > minY + hyst) restFlipY_ = -1;
        }
    }

    float effX = static_cast<float>(restFlipX_) * magX;
    float effY = static_cast<float>(restFlipY_) * magY * (restFlipY_ < 0 && prefSignY > 0.0f ? 0.55f : 1.0f);
    if (!restOffsetInit_) {
        restOffsetSmooth_ = {effX, effY};
        restOffsetInit_ = true;
    } else if (updateHysteresis) {
        restOffsetSmooth_ = lerp2(restOffsetSmooth_, {effX, effY}, expSmoothing(10.0f, fm.dt));
    }

    Vec2 effRest = updateHysteresis ? restOffsetSmooth_ : Vec2{effX, effY};
    Vec2 qDes = toQ(in.cursorPos + effRest, in.cursorPos, fm);
    float outTh = lastAnchorTheta_;
    Vec2 qProj = projectOutsideDiskInBox(qDes, fm.focusScale * 1.08f, fm.boxMinQ, fm.boxMaxQ,
                                         lastAnchorTheta_, hasLastAnchorTheta_, outTh);
    if (updateHysteresis) {
        lastAnchorTheta_ = outTh;
        hasLastAnchorTheta_ = true;
    }
    return fromQ(qProj, in.cursorPos, fm);
}

// Non-retreating anchor: monotonic home blend once cursor settles (eliminates ~3.8 Hz limit cycle).
Vec2 ChaseController::computeGoalAnchor(const ChaseInput& in, const FrameMetrics& fm, Vec2 restTarget) {
    if (in.hasOverrideTarget) {
        homeBlend_ = 0.0f;
        return clampToMonitor(in.overrideTarget, in.monitorRect, fm.sCur);
    }

    float cvSpeed = length2(cursorVel_);
    Vec2 toCursor = in.cursorPos - pos_;
    float distCur = length2(toCursor);
    bool movingAhead = false;
    if (cvSpeed > 150.0f * fm.safeDpi && distCur > 1e-3f) {
        float aheadDot = (toCursor.x * cursorVel_.x + toCursor.y * cursorVel_.y) / cvSpeed;
        movingAhead = (aheadDot > 0.15f * distCur);
    }
    bool trailActive = in.dragging || (cursorStillTimer_ < fm.restSettleSec && movingAhead);
    float wantHome = trailActive ? 0.0f : 1.0f;
    float blendRate = trailActive ? (16.0f * fm.k) : (12.0f * fm.k);
    homeBlend_ = lerpf(homeBlend_, wantHome, expSmoothing(blendRate, fm.dt));

    Vec2 qTrail = toQ(restTarget, in.cursorPos, fm);
    if (cvSpeed > 40.0f * fm.safeDpi) {
        Vec2 vDir = cursorVel_ / cvSpeed;
        float trailPx = profile_.chaseTrailDist * (in.dragging ? 0.80f : 1.0f) * fm.sCur;
        Vec2 trailFoot = in.cursorPos - vDir * trailPx;
        qTrail = toQ(trailFoot, in.cursorPos, fm);
        float tLen = length2(qTrail);
        float minTrailRho = std::max(1.16f * fm.focusScale, trailPx / std::min(fm.rx, fm.ry));
        if (tLen < minTrailRho && tLen > 1e-4f) {
            qTrail = qTrail * (minTrailRho / tLen);
        }
        float dummyTh = 0.0f;
        qTrail = projectOutsideDiskInBox(qTrail, fm.focusScale * 1.08f, fm.boxMinQ, fm.boxMaxQ,
                                         lastAnchorTheta_, hasLastAnchorTheta_, dummyTh);
    }

    Vec2 restFoot = restTarget;
    Vec2 trailFoot = fromQ(qTrail, in.cursorPos, fm);
    Vec2 blendedFoot = lerp2(trailFoot, restFoot, homeBlend_);
    float outTh = lastAnchorTheta_;
    Vec2 qFinal = projectOutsideDiskInBox(toQ(blendedFoot, in.cursorPos, fm), fm.focusScale * 1.08f,
                                          fm.boxMinQ, fm.boxMaxQ, lastAnchorTheta_, hasLastAnchorTheta_, outTh);
    return fromQ(qFinal, in.cursorPos, fm);
}

void ChaseController::steerYawExact(float desiredYaw, float omega, float dt) {
    float err = angleWrap(facingYaw3D_ - desiredYaw);
    float w = std::max(0.5f, omega);
    float e = std::exp(-w * dt);
    float c2 = yawVel3D_ + w * err;
    facingYaw3D_ = angleWrap(desiredYaw + e * (err + c2 * dt));
    yawVel3D_ = e * (yawVel3D_ - w * c2 * dt);
}

void ChaseController::updateGaitAndOrientation(const ChaseInput& in, const FrameMetrics& fm,
                                               Vec2 goalTarget, float runMax, float walkMax, float pounceMaxSp,
                                               bool atHome, bool allowTargetAim) {
    float curSpeed = length2(vel_);
    float targetGait = 0.0f;
    if (state_ == ChaseState::AccelerateRun) targetGait = clampf(curSpeed / std::max(1.0f, walkMax * 1.6f), 0.55f, 1.0f);
    else if (state_ == ChaseState::Walk) targetGait = clampf(curSpeed / std::max(1.0f, walkMax), 0.20f, 0.58f);
    else if (state_ == ChaseState::PounceAir) targetGait = 1.0f;
    else if (state_ == ChaseState::PouncePrep || state_ == ChaseState::PounceLand) targetGait = 0.50f;
    exactCriticallyDampedScalar(gaitWeight_, gaitVel_, targetGait, 13.0f * fm.k, fm.dt);
    gaitWeight_ = clampf(gaitWeight_, 0.0f, 1.0f);

    if (state_ == ChaseState::Walk || state_ == ChaseState::AccelerateRun || gaitWeight_ > 0.14f) {
        float strideHz = clampf(curSpeed / std::max(24.0f, profile_.strideLength * fm.sEff),
                                fm.minStrideHzEff, fm.maxStrideHzEff);
        if (curSpeed < 30.0f * fm.k * fm.sEff) strideHz *= (curSpeed / (30.0f * fm.k * fm.sEff));
        stridePhase_ = std::fmod(stridePhase_ + strideHz * kTau * fm.dt, kTau * 100.0f);
    }

    Vec2 toGoal = goalTarget - pos_;
    float goalDist = length2(toGoal);
    bool useVelAim = (state_ == ChaseState::Walk || state_ == ChaseState::AccelerateRun ||
                      state_ == ChaseState::PounceAir) && curSpeed > 22.0f * fm.k * fm.sEff;
    bool useTargetAim = allowTargetAim && (state_ == ChaseState::PouncePrep || state_ == ChaseState::SkidTurn) && goalDist > 4.0f;

    if (useVelAim) {
        steerYawExact(std::atan2(vel_.x, vel_.y / kRigSE), fm.omegaYawEff, fm.dt);
    } else if (useTargetAim) {
        float mul = (state_ == ChaseState::SkidTurn) ? 1.4f : 1.2f;
        steerYawExact(std::atan2(toGoal.x, toGoal.y / kRigSE), fm.omegaYawEff * mul, fm.dt);
    } else if (state_ == ChaseState::Idle && atHome) {
        steerYawExact(profile_.restYaw3D, 7.5f * fm.k, fm.dt);
    } else if (allowTargetAim && goalDist > 12.0f * fm.sCur && !atHome) {
        steerYawExact(std::atan2(toGoal.x, toGoal.y / kRigSE), 9.0f * fm.k, fm.dt);
    } else {
        yawVel3D_ *= std::exp(-12.0f * fm.k * fm.dt);
    }

    float desiredFacingX = facingX_;
    if (allowTargetAim && (state_ == ChaseState::PouncePrep || state_ == ChaseState::SkidTurn) && std::abs(toGoal.x) > 4.0f) {
        desiredFacingX = clampf(toGoal.x / (42.0f * fm.sCur), -1.0f, 1.0f);
    } else if (std::abs(vel_.x) > 35.0f * fm.k * fm.sEff) {
        desiredFacingX = (vel_.x >= 0.0f) ? 1.0f : -1.0f;
    } else if (state_ == ChaseState::Idle && atHome) {
        desiredFacingX = clampf((in.cursorPos.x - pos_.x) / (80.0f * fm.sCur), -0.6f, 0.6f);
    }
    facingX_ = lerpf(facingX_, desiredFacingX, expSmoothing(14.0f * fm.k, fm.dt));

    float flipDb = profile_.facingFlipDeadband * fm.k * fm.sEff;
    if (facingFlipCooldown_ <= 0.0f && std::abs(vel_.x) > flipDb && std::abs(vel_.x) > 0.35f * std::abs(vel_.y)) {
        int wantDir = (vel_.x >= 0.0f) ? 1 : -1;
        if (wantDir != facingDirTarget_) {
            facingDirTarget_ = wantDir;
            facingFlipCooldown_ = 0.10f / fm.k;
        }
    } else if (state_ == ChaseState::Idle && atHome && facingFlipCooldown_ <= 0.0f) {
        float dxCur = in.cursorPos.x - pos_.x;
        if (std::abs(dxCur) > 36.0f * fm.sCur) {
            int wantDir = (dxCur >= 0.0f) ? 1 : -1;
            if (wantDir != facingDirTarget_) {
                facingDirTarget_ = wantDir;
                facingFlipCooldown_ = 0.18f / fm.k;
            }
        }
    }
    exactCriticallyDampedScalar(facingDirSmooth_, facingDirVel_, static_cast<float>(facingDirTarget_),
                                (in.directFollow ? 22.0f : 16.0f) * fm.k, fm.dt);
    facingDirSmooth_ = clampf(facingDirSmooth_, -1.0f, 1.0f);

    float desiredLean = 0.0f;
    if (state_ == ChaseState::SkidTurn) desiredLean = -0.85f * (vel_.x >= 0.0f ? 1.0f : -1.0f);
    else if (state_ == ChaseState::PounceAir) desiredLean = clampf(vel_.x / std::max(1.0f, pounceMaxSp), -1.0f, 1.0f) * 0.45f;
    else if (state_ == ChaseState::Walk || state_ == ChaseState::AccelerateRun) {
        desiredLean = clampf(vel_.x / std::max(1.0f, runMax), -1.0f, 1.0f) * 0.25f;
    }
    bodyLean_ = lerpf(bodyLean_, desiredLean, expSmoothing(13.0f * fm.k, fm.dt));
}

ChaseOutput ChaseController::finalizeOutput(const ChaseInput& in, const FrameMetrics& fm,
                                            Vec2 goalTarget, float runMax, const OutputEvents& ev) {
    float speed = length2(vel_);
    float speedNorm = clampf(speed / std::max(1.0f, runMax), 0.0f, 1.8f);
    float strideBounce = 0.5f * (1.0f - std::cos(stridePhase_)) * gaitWeight_;
    bool settled = ev.atHome && state_ == ChaseState::Idle &&
                   speed < 3.0f * fm.k * fm.sEff &&
                   gaitWeight_ < 0.015f &&
                   std::abs(facingDirSmooth_ - static_cast<float>(facingDirTarget_)) < 0.02f &&
                   (in.directFollow ? (std::abs(directThetaVel_) < 0.08f)
                                    : (length2(accel_) < 18.0f * fm.k2 * fm.sEff));

    out_.state = state_;
    out_.position = pos_;
    out_.velocity = vel_;
    out_.acceleration = accel_;
    out_.speed = speed;
    out_.speedNorm = speedNorm;
    out_.airHeight = airHeight_;
    out_.stateTime = stateTime_;
    out_.stateProgress = ev.stateProgress;
    out_.stridePhase = stridePhase_;
    out_.strideBounce = strideBounce;
    out_.gaitWeight = gaitWeight_;
    out_.facingYaw3D = facingYaw3D_;
    out_.yawVel3D = yawVel3D_;
    out_.facingX = facingX_;
    out_.facingDirSmooth = facingDirSmooth_;
    out_.bodyLean = bodyLean_;
    out_.squashY = ev.squashY;
    out_.shadowScale = ev.shadowScale;
    out_.shadowAlpha = ev.shadowAlpha;
    out_.homeBlend = homeBlend_;
    out_.subpixelOffset = {pos_.x - std::floor(pos_.x), pos_.y - std::floor(pos_.y)};
    out_.atHome = ev.atHome;
    out_.settled = settled;
    out_.justStartedPounce = ev.justStartedPounce;
    out_.justLaunchedAir = ev.justLaunchedAir;
    out_.justLanded = ev.justLanded;
    out_.justSkidded = ev.justSkidded;
    out_.desiredTarget = goalTarget;
    out_.moveDir = lastMoveDir_;
    return out_;
}

void ChaseController::reset(Vec2 cursorPos, const RectI& monitorRect, float scale, float dpiScale, Vec2 userOffset) {
    float safeDpi = std::max(0.5f, dpiScale);
    float s = std::max(0.25f, scale * safeDpi);
    FrameMetrics fm{};
    fm.dt = 1.0f / 60.0f;
    fm.safeDpi = safeDpi;
    fm.sCur = s;
    fm.sEff = s;
    fm.sResp = s;
    fm.rx = std::max(1.0f, profile_.focusAvoidRadiusX * s);
    fm.ry = std::max(1.0f, profile_.focusAvoidRadiusY * s);
    fm.customOffset = (std::abs(userOffset.x) >= 0.5f || std::abs(userOffset.y) >= 0.5f);
    fm.focusScale = fm.customOffset ? 0.60f : 1.0f;
    computeMonitorBoxQ(monitorRect, cursorPos, fm, fm.boxMinQ, fm.boxMaxQ);

    ChaseInput dummy{};
    dummy.cursorPos = cursorPos;
    dummy.monitorRect = monitorRect;
    dummy.scale = scale;
    dummy.dpiScale = safeDpi;
    dummy.userOffset = userOffset;

    restFlipX_ = (std::abs(userOffset.x) >= 0.5f && userOffset.x < 0.0f) ? -1 : 1;
    restFlipY_ = (std::abs(userOffset.y) >= 0.5f && userOffset.y < 0.0f) ? -1 : 1;
    restOffsetInit_ = false;
    hasLastAnchorTheta_ = false;
    pos_ = computeRestTarget(dummy, fm, true);
    vel_ = {};
    accel_ = {};
    prevCursorPos_ = cursorPos;
    hasPrevCursorPos_ = true;
    cursorVel_ = {};
    stillAnchor_ = cursorPos;
    lastMoveDir_ = {-0.7071f, -0.7071f};
    cursorStillTimer_ = profile_.restSettleSec + 1.0f;
    homeBlend_ = 1.0f;
    dpiScaleSmooth_ = safeDpi;

    detourSide_ = 1.0f;
    detourLatched_ = false;

    state_ = ChaseState::Idle;
    stateTime_ = 0.0f;
    runTimer_ = 0.0f;
    runDistAccum_ = 0.0f;
    tripPeakDist_ = 0.0f;
    pounceUsedInChase_ = false;
    pounceCooldownTimer_ = 0.0f;
    stridePhase_ = 0.0f;
    gaitWeight_ = 0.0f;
    gaitVel_ = 0.0f;
    facingYaw3D_ = profile_.restYaw3D;
    yawVel3D_ = 0.0f;
    facingX_ = -0.35f;
    facingDirTarget_ = 1;
    facingDirSmooth_ = 1.0f;
    facingDirVel_ = 0.0f;
    facingFlipCooldown_ = 0.0f;
    bodyLean_ = 0.0f;
    airHeight_ = 0.0f;

    Vec2 rel = toQ(pos_, cursorPos, fm);
    directTheta_ = std::atan2(rel.y, rel.x);
    directRho_ = std::max(1.14f * fm.focusScale, length2(rel));
    directThetaVel_ = 0.0f;
    directRhoVel_ = 0.0f;
    directAvoidSide_ = 1.0f;
    directOrbitLatched_ = false;
    lastDirectGoalTheta_ = directTheta_;
    directTrailActive_ = false;
    wasDirectFollow_ = false;

    pounceStart_ = pos_;
    pounceStartVel_ = {};
    pounceEnd_ = pos_;
    pounceBaseEnd_ = pos_;
    pounceEndVel_ = {};
    pounceArcOffset_ = {};
    pounceActualDist_ = 0.0f;
    initialized_ = true;

    currentMonitorRect_ = monitorRect;
    prevMonitorRect_ = monitorRect;
    crossingMonitor_ = false;

    out_ = {};
    out_.state = ChaseState::Idle;
    out_.position = pos_;
    out_.facingYaw3D = facingYaw3D_;
    out_.facingX = facingX_;
    out_.facingDirSmooth = facingDirSmooth_;
    out_.homeBlend = 1.0f;
    out_.atHome = true;
    out_.settled = true;
    out_.desiredTarget = pos_;
    out_.moveDir = lastMoveDir_;
}

void ChaseController::onMonitorSwitched(const RectI& newMonitorRect, float dpiScale) {
    (void)dpiScale;
    if (!initialized_) return;
    if (newMonitorRect.left != currentMonitorRect_.left ||
        newMonitorRect.top != currentMonitorRect_.top ||
        newMonitorRect.right != currentMonitorRect_.right ||
        newMonitorRect.bottom != currentMonitorRect_.bottom) {
        prevMonitorRect_ = currentMonitorRect_;
        currentMonitorRect_ = newMonitorRect;
        crossingMonitor_ = true;
        pounceUsedInChase_ = false;
        detourLatched_ = false;
    }
}

void ChaseController::onScaleChanged(float oldScale, float newScale, float dpiScale) {
    if (!initialized_ || std::abs(newScale - oldScale) < 1e-4f) return;
    (void)dpiScale;
}

ChaseOutput ChaseController::stepDirectFollow(const ChaseInput& in, const FrameMetrics& fm) {
    crossingMonitor_ = false;
    airHeight_ = 0.0f;
    pounceUsedInChase_ = false;
    detourLatched_ = false;
    pounceArcOffset_ = {};
    runTimer_ = 0.0f;
    runDistAccum_ = 0.0f;
    tripPeakDist_ = 0.0f;
    pounceCooldownTimer_ = std::max(0.0f, pounceCooldownTimer_ - fm.dt);
    facingFlipCooldown_ = std::max(0.0f, facingFlipCooldown_ - fm.dt);

    auto polarToFoot = [&](float theta, float rho) -> Vec2 {
        return fromQ({rho * std::cos(theta), rho * std::sin(theta)}, in.cursorPos, fm);
    };

    (void)computeRestTarget(in, fm, true);
    const Vec2 rawRest = computeRestTarget(in, fm, false);
    const Vec2 restRel = toQ(rawRest, in.cursorPos, fm);
    const float restRho = std::max(1.12f * fm.focusScale, length2(restRel));
    const float restTheta = std::atan2(restRel.y, restRel.x);

    if (!wasDirectFollow_) {
        const Vec2 curRel = toQ(pos_, in.cursorPos, fm);
        const float curRho = length2(curRel);
        if (curRho > 2.5f * fm.focusScale || curRho < 0.05f ||
            length2(pos_ - rawRest) < 1.0f * fm.sCur) {
            directTheta_ = restTheta;
            directRho_ = restRho;
        } else {
            directTheta_ = std::atan2(curRel.y, curRel.x);
            directRho_ = std::max(1.06f * fm.focusScale, curRho);
        }
        directThetaVel_ = 0.0f;
        directRhoVel_ = 0.0f;
        directAvoidSide_ = 1.0f;
        directOrbitLatched_ = false;
        lastDirectGoalTheta_ = directTheta_;
        directTrailActive_ = false;
        wasDirectFollow_ = true;
    }

    const bool crispFlick = length2(in.cursorDelta) > 25.0f * fm.safeDpi;
    const float cvSpeed = length2(cursorVel_);
    const float gateLo = in.dragging ? (32.0f * fm.safeDpi) : (55.0f * fm.safeDpi);
    const float gateHi = in.dragging ? (105.0f * fm.safeDpi) : (145.0f * fm.safeDpi);
    const float trailVelGate = smoothstep(gateLo, gateHi, cvSpeed);
    if (crispFlick) {
        lastDirectGoalTheta_ = std::atan2(-in.cursorDelta.y / fm.ry, -in.cursorDelta.x / fm.rx);
    } else if (trailVelGate > 1e-3f) {
        const float desiredTrail = std::atan2(-cursorVel_.y / fm.ry, -cursorVel_.x / fm.rx);
        lastDirectGoalTheta_ = angleWrap(lastDirectGoalTheta_ + angleWrap(desiredTrail - lastDirectGoalTheta_) *
                                                                    expSmoothing(26.0f * trailVelGate, fm.dt));
    }

    const float trailRho = fm.customOffset
        ? clampf(restRho * (in.dragging ? 0.78f : 0.88f), 1.14f * fm.focusScale, restRho)
        : std::max(1.14f * fm.focusScale,
                   (profile_.chaseTrailDist * (in.dragging ? 0.80f : 1.0f) * fm.sCur) / std::min(fm.rx, fm.ry));

    const float directRestSettle = clampf(profile_.restSettleSec * 1.15f, 0.16f, 0.24f);
    if (in.dragging || crispFlick || cvSpeed > 125.0f * fm.safeDpi) {
        directTrailActive_ = true;
    } else if (cursorStillTimer_ >= directRestSettle && cvSpeed < 60.0f * fm.safeDpi) {
        directTrailActive_ = false;
    }
    const float wantHome = directTrailActive_ ? 0.0f : 1.0f;
    homeBlend_ = lerpf(homeBlend_, wantHome, expSmoothing(wantHome < homeBlend_ ? 18.0f : 14.0f, fm.dt));

    float goalTheta = restTheta;
    float goalRho = restRho;
    Vec2 goalTarget = rawRest;
    if (directTrailActive_) {
        Vec2 qDes{trailRho * std::cos(lastDirectGoalTheta_), trailRho * std::sin(lastDirectGoalTheta_)};
        float projTh = lastDirectGoalTheta_;
        Vec2 qProj = projectOutsideDiskInBox(qDes, fm.focusScale * 1.08f, fm.boxMinQ, fm.boxMaxQ,
                                             lastDirectGoalTheta_, true, projTh);
        goalTarget = fromQ(qProj, in.cursorPos, fm);
        goalRho = std::max(1.08f * fm.focusScale, length2(qProj));
        goalTheta = projTh;
    }

    // Signed-clearance arc check with +10*sCur inward hysteresis prevents top-edge flicker.
    const float rawDiff = angleWrap(goalTheta - directTheta_);
    const float midRho = 0.5f * (directRho_ + goalRho);
    const float avgR = 0.5f * (fm.rx + fm.ry);
    const float hystQ = (10.0f * fm.sCur) / std::max(1.0f, avgR);
    auto directedDelta = [&](float side) -> float {
        if (side > 0.0f) return (rawDiff < 0.0f) ? (rawDiff + kTau) : rawDiff;
        return (rawDiff > 0.0f) ? (rawDiff - kTau) : rawDiff;
    };
    float rawClear = arcSignedClearance(directTheta_, rawDiff, midRho, fm.boxMinQ, fm.boxMaxQ);
    if (directOrbitLatched_ && std::abs(rawDiff) < 2.00f &&
        (std::abs(rawDiff) < 0.25f || rawClear >= hystQ)) {
        directOrbitLatched_ = false;
    }
    if (!directOrbitLatched_ &&
        (std::abs(rawDiff) > 2.55f || (std::abs(rawDiff) >= 0.25f && rawClear < 0.0f))) {
        float side = (std::abs(rawDiff) >= 2.90f)
            ? ((std::sin(directTheta_ + kPi * 0.5f) >= 0.0f) ? 1.0f : -1.0f)
            : ((rawDiff >= 0.0f) ? 1.0f : -1.0f);
        float cSide = arcSignedClearance(directTheta_, directedDelta(side), midRho, fm.boxMinQ, fm.boxMaxQ);
        float cOpp = arcSignedClearance(directTheta_, directedDelta(-side), midRho, fm.boxMinQ, fm.boxMaxQ);
        if (cOpp > cSide) side = -side;
        directAvoidSide_ = side;
        directOrbitLatched_ = true;
    }
    const float dTheta = directOrbitLatched_ ? directedDelta(directAvoidSide_) : rawDiff;

    const float wTheta = directTrailActive_ ? 18.0f : 20.0f;
    const float eT = std::exp(-wTheta * fm.dt);
    const float thetaErr = -dTheta;
    const float c2T = directThetaVel_ + wTheta * thetaErr;
    directTheta_ = angleWrap((directTheta_ + dTheta) + eT * (thetaErr + c2T * fm.dt));
    directThetaVel_ = clampf(eT * (directThetaVel_ - wTheta * c2T * fm.dt), -24.0f, 24.0f);

    const float detourExtraRho = 0.06f * fm.focusScale * smoothstep(0.45f, 2.2f, std::abs(dTheta));
    exactCriticallyDampedScalar(directRho_, directRhoVel_,
                                std::max(1.12f * fm.focusScale, goalRho + detourExtraRho), 20.0f, fm.dt);
    directRho_ = std::max(1.04f * fm.focusScale, directRho_);

    Vec2 posCandidate = clampToMonitor(polarToFoot(directTheta_, directRho_), in.monitorRect, fm.sCur);
    if (length2(toQ(posCandidate, in.cursorPos, fm)) < 0.985f * fm.focusScale) {
        float projTh = directTheta_;
        Vec2 qSafe = projectOutsideDiskInBox(toQ(posCandidate, in.cursorPos, fm), fm.focusScale * 1.02f,
                                             fm.boxMinQ, fm.boxMaxQ, directTheta_, true, projTh);
        posCandidate = fromQ(qSafe, in.cursorPos, fm);
    }
    pos_ = posCandidate;

    const float runMax = profile_.runSpeed * fm.sEff;
    const float walkMax = profile_.walkSpeed * fm.sEff;
    const float cosT = std::cos(directTheta_);
    const float sinT = std::sin(directTheta_);
    Vec2 vDetour{
        fm.rx * (directRhoVel_ * cosT - directRho_ * directThetaVel_ * sinT),
        fm.ry * (directRhoVel_ * sinT + directRho_ * directThetaVel_ * cosT)
    };
    vDetour = clampLen(vDetour, runMax * 0.95f);
    const float detourSpeed = length2(vDetour);
    const Vec2 vCursor = fm.cursorMoving ? clampLen(cursorVel_, runMax * 1.45f) : Vec2{};
    const Vec2 targetVel = clampLen(vCursor + vDetour, runMax * 1.45f);
    const Vec2 prevVel = vel_;
    const bool motionActive = fm.cursorMoving || detourSpeed > 30.0f * fm.sEff;
    vel_ = lerp2(vel_, targetVel, expSmoothing(motionActive ? 22.0f : 18.0f, fm.dt));
    accel_ = clampLen((vel_ - prevVel) / fm.dt, 18000.0f * fm.sEff);

    const float curSpeed = length2(vel_);
    ChaseState nextState = ChaseState::Idle;
    if (fm.cursorMoving || curSpeed >= 35.0f * fm.safeDpi || detourSpeed > 30.0f * fm.sEff) {
        if (curSpeed > walkMax * 1.35f) nextState = ChaseState::AccelerateRun;
        else if (curSpeed > 42.0f * fm.safeDpi) nextState = ChaseState::Walk;
    }
    if (nextState != state_) {
        state_ = nextState;
        stateTime_ = 0.0f;
    } else {
        stateTime_ += fm.dt;
    }

    const bool nearRest = !directTrailActive_ &&
                          std::abs(angleWrap(directTheta_ - restTheta)) < 0.25f &&
                          std::abs(directRho_ - restRho) < 0.22f;
    const bool atHome = (state_ == ChaseState::Idle && nearRest);

    updateGaitAndOrientation(in, fm, goalTarget, runMax, walkMax, profile_.pounceMaxSpeed * fm.sEff, atHome, false);
    OutputEvents ev{};
    ev.atHome = atHome;
    return finalizeOutput(in, fm, goalTarget, runMax, ev);
}

ChaseOutput ChaseController::step(const ChaseInput& in, float dtRaw) {
    FrameMetrics fm{};
    fm.dt = clampf(dtRaw, 0.001f, 0.05f);
    fm.safeDpi = std::max(0.5f, in.dpiScale);
    fm.k = clampf(in.speedScale, 0.40f, 2.50f);
    fm.k2 = fm.k * fm.k;
    fm.restSettleSec = clampf(profile_.restSettleSec / fm.k, 0.14f, 0.65f);
    fm.omegaSettleEff = profile_.omegaSettle * fm.k;
    fm.omegaYawEff = profile_.omegaYaw * fm.k;
    fm.minStrideHzEff = std::min(5.5f, profile_.minStrideHz * fm.k);
    fm.maxStrideHzEff = std::min(7.2f, profile_.maxStrideHz * fm.k);

    const float pounceMinRunSec = profile_.pounceMinRunSec / fm.k;
    const float pouncePrepDur = std::max(0.040f, profile_.pouncePrepDur / fm.k);
    const float pounceAirMinDur = std::max(0.105f, profile_.pounceAirMinDur / fm.k);
    const float pounceAirMaxDur = std::max(pounceAirMinDur, profile_.pounceAirMaxDur / fm.k);
    const float pounceLandDur = std::max(0.055f, profile_.pounceLandDur / fm.k);
    const float pounceCooldown = profile_.pounceCooldown / fm.k;
    const float skidDur = std::max(0.065f, profile_.skidDur / fm.k);

    if (!initialized_) {
        reset(in.cursorPos, in.monitorRect, in.scale, fm.safeDpi, in.userOffset);
    } else if (in.monitorRect.left != currentMonitorRect_.left ||
               in.monitorRect.top != currentMonitorRect_.top ||
               in.monitorRect.right != currentMonitorRect_.right ||
               in.monitorRect.bottom != currentMonitorRect_.bottom) {
        onMonitorSwitched(in.monitorRect, fm.safeDpi);
    }

    dpiScaleSmooth_ = lerpf(dpiScaleSmooth_, fm.safeDpi, expSmoothing(1.0f / std::max(0.02f, profile_.dpiSmoothTau), fm.dt));
    fm.sCur = std::max(0.25f, in.scale * fm.safeDpi);
    fm.sEff = std::max(0.25f, in.scale * dpiScaleSmooth_);
    fm.sResp = fm.safeDpi * clampf(in.scale, 0.75f, 1.15f);
    fm.rx = std::max(1.0f, profile_.focusAvoidRadiusX * fm.sCur);
    fm.ry = std::max(1.0f, profile_.focusAvoidRadiusY * fm.sCur);
    fm.customOffset = (std::abs(in.userOffset.x) >= 0.5f || std::abs(in.userOffset.y) >= 0.5f);
    fm.focusScale = fm.customOffset ? 0.60f : 1.0f;
    computeMonitorBoxQ(in.monitorRect, in.cursorPos, fm, fm.boxMinQ, fm.boxMaxQ);

    if (crossingMonitor_ && isInsideMonitor(pos_, in.monitorRect, fm.sCur)) {
        crossingMonitor_ = false;
    }

    // Fast exponential cursor velocity estimator; zero spikes only on synthetic teleports.
    const Vec2 posJump = hasPrevCursorPos_ ? (in.cursorPos - prevCursorPos_) : Vec2{};
    fm.isTeleportDelta = (length2(in.cursorDelta) > 220.0f * fm.safeDpi) ||
                         (length2(in.cursorDelta) < 1e-2f && length2(posJump) > 2.0f * fm.safeDpi);
    Vec2 vRaw = fm.isTeleportDelta ? Vec2{} : clampLen(in.cursorDelta / fm.dt, 4800.0f * fm.safeDpi);
    cursorVel_ = lerp2(cursorVel_, vRaw, expSmoothing(20.0f * fm.k, fm.dt));
    Vec2 startCursorPos = (hasPrevCursorPos_ && !fm.isTeleportDelta) ? prevCursorPos_ : in.cursorPos;
    prevCursorPos_ = in.cursorPos;
    hasPrevCursorPos_ = true;

    fm.cursorMoving = in.dragging ||
                      length2(cursorVel_) > 32.0f * fm.safeDpi ||
                      in.cursorSpeed > 40.0f * fm.safeDpi ||
                      length2(in.cursorPos - stillAnchor_) > 3.0f * fm.safeDpi;
    if (fm.cursorMoving) {
        cursorStillTimer_ = 0.0f;
        stillAnchor_ = in.cursorPos;
        Vec2 dSrc = (length2(in.cursorDelta) > 1.5f * fm.safeDpi) ? in.cursorDelta : cursorVel_;
        float dLen = length2(dSrc);
        if (dLen > 1e-3f) {
            Vec2 dir = dSrc / dLen;
            lastMoveDir_ = lerp2(lastMoveDir_, dir, expSmoothing(10.0f, fm.dt));
            float ml = length2(lastMoveDir_);
            lastMoveDir_ = (ml > 1e-3f) ? (lastMoveDir_ / ml) : dir;
        }
    } else {
        cursorStillTimer_ = std::max(cursorStillTimer_ + fm.dt, static_cast<float>(in.quietSeconds));
    }

    if (in.directFollow) {
        return stepDirectFollow(in, fm);
    }
    wasDirectFollow_ = false;

    const Vec2 restTarget = computeRestTarget(in, fm, true);
    const Vec2 target = computeGoalAnchor(in, fm, restTarget);

    // Extreme multi-monitor teleport safety guard (preserves forward momentum).
    Vec2 rawDiff = target - pos_;
    float rawDist = length2(rawDiff);
    if (rawDist > 2600.0f * fm.safeDpi && !in.movementLocked && state_ != ChaseState::PounceAir) {
        Vec2 dir = rawDiff / rawDist;
        float entryDist = clampf(rawDist * 0.45f, 520.0f * fm.sEff, 820.0f * fm.sEff);
        pos_ = clampPosForMotion(target - dir * entryDist, in.monitorRect, fm.sCur);
        float sp = std::max(length2(vel_), profile_.runSpeed * 0.55f * fm.k * fm.sEff);
        vel_ = dir * sp;
        accel_ = {};
    }

    OutputEvents ev{};
    pounceCooldownTimer_ = std::max(0.0f, pounceCooldownTimer_ - fm.dt);
    facingFlipCooldown_ = std::max(0.0f, facingFlipCooldown_ - fm.dt);

    const float runMax = profile_.runSpeed * fm.k * fm.sEff;
    const float walkMax = profile_.walkSpeed * fm.k * fm.sEff;
    const float pounceMaxSp = profile_.pounceMaxSpeed * fm.k * fm.sEff;
    Vec2 toTarget = target - pos_;
    float dist = length2(toTarget);
    Vec2 toTargetDir = (dist > 1e-4f) ? (toTarget / dist) : lastMoveDir_;

    if (state_ == ChaseState::Idle || dist < 160.0f * fm.sEff) {
        tripPeakDist_ = 0.0f;
    } else if (dist > profile_.farBoostStart * fm.sEff) {
        tripPeakDist_ = std::max(tripPeakDist_, dist);
    }

    auto integrateGroundSubstepped = [&](float speedMul, float dtStep) {
        const int substeps = std::max(1, static_cast<int>(std::ceil(dtStep / 0.004f)));
        const float h = dtStep / static_cast<float>(substeps);
        const float aAccelCap = 5200.0f * fm.k2 * fm.sEff;
        const float aBrakeCap = 7200.0f * fm.k2 * fm.sEff;
        const float aBrakeEnv = profile_.aBrake * fm.k2 * fm.sEff;
        const float wSettle = fm.omegaSettleEff;
        const float vb = aBrakeEnv / std::max(0.5f, wSettle);
        const float db = vb / std::max(0.5f, wSettle);
        const float wVel = 3.8f * wSettle;
        const float cvSpeed = length2(cursorVel_);

        for (int si = 0; si < substeps; ++si) {
            float u = static_cast<float>(si + 1) / static_cast<float>(substeps);
            Vec2 curSub = fm.isTeleportDelta ? in.cursorPos : lerp2(startCursorPos, in.cursorPos, u);
            Vec2 tgtSub = in.hasOverrideTarget
                ? clampToMonitor(in.overrideTarget, in.monitorRect, fm.sCur)
                : clampToMonitor(target - (in.cursorPos - curSub), in.monitorRect, fm.sCur);

            Vec2 boxMinQ{}, boxMaxQ{};
            computeMonitorBoxQ(in.monitorRect, curSub, fm, boxMinQ, boxMaxQ);
            Vec2 q = toQ(pos_, curSub, fm);
            Vec2 qGoal = toQ(tgtSub, curSub, fm);

            GeodesicPlan geo = in.hasOverrideTarget
                ? GeodesicPlan{(length2(tgtSub - pos_) > 1e-3f ? (tgtSub - pos_) / length2(tgtSub - pos_) : lastMoveDir_),
                               length2(tgtSub - pos_), 0.0f, false}
                : planGeodesicAroundDisk(q, qGoal, fm.focusScale, boxMinQ, boxMaxQ, detourSide_, detourLatched_, fm);

            float boostSpan = std::max(geo.distPx, tripPeakDist_ * smoothstep(140.0f * fm.sEff, 340.0f * fm.sEff, geo.distPx));
            float boostU = smoothstep(profile_.farBoostStart * fm.sEff, profile_.farBoostEnd * fm.sEff, boostSpan);
            float vCap = runMax * (1.0f + profile_.farBoostMax * boostU) * speedMul;

            float vArrive = (geo.distPx <= db)
                ? (wSettle * geo.distPx)
                : std::sqrt(vb * vb + 2.0f * aBrakeEnv * (geo.distPx - db));
            Vec2 vDes = geo.dirPx * l4SoftCap(vArrive, vCap);

            if (!in.hasOverrideTarget && cvSpeed > 25.0f * fm.safeDpi && geo.distPx > 1e-3f) {
                float align = (cursorVel_.x * geo.dirPx.x + cursorVel_.y * geo.dirPx.y) / cvSpeed;
                float ffGate = smoothstep(-0.05f, 0.55f, align) * smoothstep(20.0f * fm.safeDpi, 110.0f * fm.safeDpi, cvSpeed);
                vDes = softCapVec(vDes + cursorVel_ * (profile_.kFeedForward * ffGate), vCap * 1.06f);
            }

            // Zero-curl radial CBF shield when inside 1.35 * R_eff.
            float rho = length2(q);
            if (!in.hasOverrideTarget && geo.effectiveR > 0.01f && rho < 1.35f * geo.effectiveR) {
                Vec2 n = (rho > 1e-4f) ? (q / rho) : Vec2{detourSide_ * 0.7071f, 0.7071f};
                Vec2 vRel = vDes - cursorVel_;
                Vec2 qDotRel{vRel.x / fm.rx, vRel.y / fm.ry};
                float qDotN = qDotRel.x * n.x + qDotRel.y * n.y;
                float cbfMin = -14.0f * fm.k * (rho - geo.effectiveR);
                if (qDotN < cbfMin) {
                    float boost = cbfMin - qDotN;
                    qDotRel += n * boost;
                    Vec2 curRelQ{(cursorVel_.x) / fm.rx, (cursorVel_.y) / fm.ry};
                    if ((curRelQ.x * n.x + curRelQ.y * n.y) > 0.25f) {
                        Vec2 tang{-detourSide_ * n.y, detourSide_ * n.x};
                        qDotRel += tang * (0.45f * length2(curRelQ));
                    }
                    vDes = cursorVel_ + Vec2{qDotRel.x * fm.rx, qDotRel.y * fm.ry};
                    vDes = softCapVec(vDes, vCap * 1.12f);
                }
            }

            // Critically damped soft-capped acceleration (bounded jerk & zero arrival spiral).
            Vec2 aCmd = (vDes - vel_) * wVel;
            float spNow = length2(vel_);
            bool braking = (spNow > 1.0f && (aCmd.x * vel_.x + aCmd.y * vel_.y) < 0.0f);
            Vec2 aApplied = softCapVec(aCmd, braking ? aBrakeCap : aAccelCap);
            vel_ += aApplied * h;
            accel_ = aApplied;
            pos_ = clampPosForMotion(pos_ + vel_ * h, in.monitorRect, fm.sCur);

            // Continuous safety projection preserving tangential velocity.
            if (!in.hasOverrideTarget && geo.effectiveR > 0.01f) {
                Vec2 qAfter = toQ(pos_, curSub, fm);
                float rhoAfter = length2(qAfter);
                if (rhoAfter < 0.975f * geo.effectiveR) {
                    float outTh = 0.0f;
                    Vec2 qSafe = projectOutsideDiskInBox(qAfter, 0.985f * geo.effectiveR, boxMinQ, boxMaxQ,
                                                         std::atan2(qAfter.y, qAfter.x), rhoAfter > 1e-3f, outTh);
                    pos_ = clampPosForMotion(fromQ(qSafe, curSub, fm), in.monitorRect, fm.sCur);
                    Vec2 n = (length2(qSafe) > 1e-4f) ? (qSafe / length2(qSafe)) : Vec2{0.7071f, 0.7071f};
                    Vec2 vQ{vel_.x / fm.rx, vel_.y / fm.ry};
                    float vn = vQ.x * n.x + vQ.y * n.y;
                    if (vn < 0.0f) {
                        vQ -= n * vn;
                        vel_ = {vQ.x * fm.rx, vQ.y * fm.ry};
                    }
                }
            }
        }
    };

    if (in.movementLocked) {
        Vec2 aStop = softCapVec(vel_ * (-3.8f * fm.omegaSettleEff), 7200.0f * fm.k2 * fm.sEff);
        vel_ += aStop * fm.dt;
        accel_ = aStop;
        pos_ = clampPosForMotion(pos_ + vel_ * fm.dt, in.monitorRect, fm.sCur);
        airHeight_ = lerpf(airHeight_, 0.0f, expSmoothing(18.0f * fm.k, fm.dt));
        bodyLean_ = lerpf(bodyLean_, 0.0f, expSmoothing(12.0f * fm.k, fm.dt));
        state_ = ChaseState::Idle;
        stateTime_ += fm.dt;
        runTimer_ = 0.0f;
        runDistAccum_ = 0.0f;
        detourLatched_ = false;
        yawVel3D_ *= std::exp(-12.0f * fm.k * fm.dt);
        ev.atHome = (homeBlend_ > 0.75f && length2(target - pos_) < profile_.stopDist * 3.0f * fm.sCur);
    } else {
        auto enterState = [&](ChaseState next) {
            if (state_ != next) {
                state_ = next;
                stateTime_ = 0.0f;
            }
        };

        stateTime_ += fm.dt;

        if (state_ == ChaseState::PounceAir) {
            float u = clampf(stateTime_ / std::max(0.01f, pounceAirDur_), 0.0f, 1.0f);
            ev.stateProgress = u;

            Vec2 desiredEnd = (cursorStillTimer_ >= fm.restSettleSec && !in.hasOverrideTarget) ? restTarget : target;
            Vec2 shift = clampLen(desiredEnd - pounceBaseEnd_, 0.22f * std::max(1.0f, pounceActualDist_));
            desiredEnd = pounceBaseEnd_ + shift;
            if (!in.hasOverrideTarget) {
                float dummyTh = 0.0f;
                Vec2 qEnd = projectOutsideDiskInBox(toQ(desiredEnd, in.cursorPos, fm), fm.focusScale * 1.05f,
                                                    fm.boxMinQ, fm.boxMaxQ, lastAnchorTheta_, hasLastAnchorTheta_, dummyTh);
                desiredEnd = fromQ(qEnd, in.cursorPos, fm);
            }
            pounceEnd_ = lerp2(pounceEnd_, clampToMonitor(desiredEnd, in.monitorRect, fm.sCur), expSmoothing(3.5f * fm.k, fm.dt));

            float u2 = u * u;
            float u3 = u2 * u;
            float h00 = 2.0f * u3 - 3.0f * u2 + 1.0f;
            float h10 = u3 - 2.0f * u2 + u;
            float h01 = -2.0f * u3 + 3.0f * u2;
            float h11 = u3 - u2;
            float sPi = std::sin(kPi * u);
            float bump = sPi * sPi;
            float dBump = kPi * std::sin(kTau * u);

            Vec2 m0 = pounceStartVel_ * pounceAirDur_;
            Vec2 m1 = pounceEndVel_ * pounceAirDur_;
            Vec2 pNew = pounceStart_ * h00 + m0 * h10 + pounceEnd_ * h01 + m1 * h11 + pounceArcOffset_ * bump;

            float dh00 = 6.0f * u2 - 6.0f * u;
            float dh10 = 3.0f * u2 - 4.0f * u + 1.0f;
            float dh01 = -6.0f * u2 + 6.0f * u;
            float dh11 = 3.0f * u2 - 2.0f * u;
            Vec2 vNew = (pounceStart_ * dh00 + m0 * dh10 + pounceEnd_ * dh01 + m1 * dh11 + pounceArcOffset_ * dBump)
                        / std::max(0.01f, pounceAirDur_);

            pos_ = clampPosForMotion(pNew, in.monitorRect, fm.sCur);
            vel_ = clampLen(vNew, pounceMaxSp * 1.45f);
            accel_ = {};

            if (!in.hasOverrideTarget) {
                Vec2 qAfter = toQ(pos_, in.cursorPos, fm);
                if (length2(qAfter) < 0.975f * fm.focusScale) {
                    float outTh = 0.0f;
                    Vec2 qSafe = projectOutsideDiskInBox(qAfter, 0.99f * fm.focusScale, fm.boxMinQ, fm.boxMaxQ,
                                                         std::atan2(qAfter.y, qAfter.x), length2(qAfter) > 1e-3f, outTh);
                    pos_ = clampPosForMotion(fromQ(qSafe, in.cursorPos, fm), in.monitorRect, fm.sCur);
                }
            }

            float arc01 = 4.0f * u * (1.0f - u);
            airHeight_ = profile_.pounceArcHeight * in.scale * arc01;
            ev.shadowScale = 1.0f - 0.34f * arc01;
            ev.shadowAlpha = 1.0f - 0.45f * arc01;
            ev.squashY = 1.0f + 0.16f * std::sin(kPi * u);

            if (u >= 1.0f) {
                airHeight_ = 0.0f;
                pounceArcOffset_ = {};
                vel_ = pounceEndVel_;
                accel_ = {};
                enterState(ChaseState::PounceLand);
                ev.justLanded = true;
            }
        } else {
            float speedMul = (state_ == ChaseState::PouncePrep) ? 0.78f : 1.0f;
            integrateGroundSubstepped(speedMul, fm.dt);

            float curSpeed = length2(vel_);
            float vHat = curSpeed / std::max(1.0f, runMax);
            Vec2 velDir = (curSpeed > 1e-4f) ? (vel_ / curSpeed) : toTargetDir;
            float align = velDir.x * toTargetDir.x + velDir.y * toTargetDir.y;
            bool insideFocus = !in.hasOverrideTarget && length2(toQ(pos_, in.cursorPos, fm)) < 0.96f * fm.focusScale;
            airHeight_ = lerpf(airHeight_, 0.0f, expSmoothing(18.0f * fm.k, fm.dt));

            switch (state_) {
            case ChaseState::Idle:
                runTimer_ = 0.0f;
                runDistAccum_ = 0.0f;
                ev.atHome = (homeBlend_ > 0.75f && dist < profile_.stopDist * 2.5f * fm.sResp);
                if (ev.atHome || (homeBlend_ > 0.85f && dist < profile_.stopDist * 3.0f * fm.sResp)) {
                    pounceUsedInChase_ = false;
                }
                if (insideFocus || dist > profile_.wakeDist * fm.sResp || vHat > 0.08f) {
                    if (!insideFocus && dist > profile_.runTriggerDist * fm.sResp) {
                        if (dist > profile_.pounceTriggerDist * 1.2f * fm.sCur && pounceCooldownTimer_ <= 0.0f) {
                            pounceUsedInChase_ = false;
                        }
                        enterState(ChaseState::AccelerateRun);
                    } else {
                        enterState(ChaseState::Walk);
                    }
                }
                break;

            case ChaseState::Walk:
                runTimer_ = 0.0f;
                runDistAccum_ = 0.0f;
                if (stateTime_ >= 0.10f / fm.k &&
                    ((dist > profile_.runTriggerDist * 1.08f * fm.sResp && vHat > 0.24f) || vHat > 0.42f)) {
                    if (dist > profile_.pounceTriggerDist * 1.2f * fm.sCur && pounceCooldownTimer_ <= 0.0f) {
                        pounceUsedInChase_ = false;
                    }
                    enterState(ChaseState::AccelerateRun);
                } else if (stateTime_ >= 0.10f / fm.k && dist <= profile_.stopDist * 2.0f * fm.sResp &&
                           vHat < 0.085f && !insideFocus) {
                    enterState(ChaseState::Idle);
                }
                break;

            case ChaseState::AccelerateRun:
                runTimer_ += fm.dt;
                runDistAccum_ += curSpeed * fm.dt;
                if (pounceCooldownTimer_ <= 0.0f && in.cursorSpeed > runMax * 0.60f &&
                    dist > profile_.pounceTriggerDist * 1.4f * fm.sCur) {
                    pounceUsedInChase_ = false;
                }
                if (stateTime_ >= 0.09f / fm.k && vHat > 0.62f && dist > 65.0f * fm.sCur && align < -0.45f) {
                    enterState(ChaseState::SkidTurn);
                    ev.justSkidded = true;
                } else if (in.allowPounce && pounceCooldownTimer_ <= 0.0f && !pounceUsedInChase_ &&
                           runTimer_ >= pounceMinRunSec &&
                           runDistAccum_ >= profile_.pounceMinRunDist * fm.sEff &&
                           curSpeed >= profile_.pounceMinSpeedFrac * runMax &&
                           dist >= profile_.pounceMinDist * fm.sCur &&
                           dist <= profile_.pounceTriggerDist * fm.sCur &&
                           align > 0.70f) {
                    enterState(ChaseState::PouncePrep);
                    ev.justStartedPounce = true;
                } else if (stateTime_ >= 0.14f / fm.k && dist <= profile_.stopDist * 2.0f * fm.sResp &&
                           vHat < 0.085f && !insideFocus) {
                    enterState(ChaseState::Idle);
                } else if (stateTime_ >= 0.14f / fm.k && dist < profile_.runTriggerDist * 0.62f * fm.sResp &&
                           curSpeed < walkMax * 1.15f) {
                    enterState(ChaseState::Walk);
                }
                break;

            case ChaseState::SkidTurn:
                runTimer_ = 0.0f;
                runDistAccum_ = 0.0f;
                ev.stateProgress = clampf(stateTime_ / std::max(0.01f, skidDur), 0.0f, 1.0f);
                ev.squashY = lerpf(0.84f, 1.0f, ev.stateProgress);
                if (stateTime_ >= 0.09f / fm.k && (stateTime_ >= skidDur || align > 0.10f || vHat < 0.25f)) {
                    if (dist > profile_.runTriggerDist * fm.sCur) enterState(ChaseState::AccelerateRun);
                    else if (dist > profile_.stopDist * 2.0f * fm.sCur) enterState(ChaseState::Walk);
                    else enterState(ChaseState::Idle);
                }
                break;

            case ChaseState::PouncePrep: {
                ev.stateProgress = clampf(stateTime_ / std::max(0.01f, pouncePrepDur), 0.0f, 1.0f);
                ev.squashY = lerpf(1.0f, 0.76f, std::sin(ev.stateProgress * kPi * 0.5f));
                if (stateTime_ >= pouncePrepDur) {
                    Vec2 rawGoal = target;
                    if (!in.hasOverrideTarget) {
                        if (cursorStillTimer_ >= fm.restSettleSec) {
                            rawGoal = restTarget;
                            homeBlend_ = std::max(homeBlend_, 0.85f);
                        } else {
                            Vec2 lead = clampLen(cursorVel_ * 0.07f, 100.0f * fm.sCur);
                            float dummyTh = 0.0f;
                            Vec2 qLead = projectOutsideDiskInBox(toQ(target + lead, in.cursorPos, fm), fm.focusScale * 1.05f,
                                                                 fm.boxMinQ, fm.boxMaxQ, lastAnchorTheta_, hasLastAnchorTheta_, dummyTh);
                            rawGoal = fromQ(qLead, in.cursorPos, fm);
                        }
                    }
                    Vec2 toLead = rawGoal - pos_;
                    float distToLead = length2(toLead);
                    Vec2 dir = (distToLead > 1e-4f) ? (toLead / distToLead) : lastMoveDir_;
                    bool homingLeap = (!in.hasOverrideTarget && cursorStillTimer_ >= fm.restSettleSec);
                    float leapDist = std::min(distToLead, profile_.pounceMaxDist * (homingLeap ? 1.25f : 1.0f) * fm.sEff);

                    pounceStart_ = pos_;
                    pounceStartVel_ = clampLen(vel_, pounceMaxSp * 0.92f);
                    pounceEnd_ = clampToMonitor(pos_ + dir * leapDist, in.monitorRect, fm.sCur);
                    if (!in.hasOverrideTarget) {
                        float dummyTh = 0.0f;
                        Vec2 qEnd = projectOutsideDiskInBox(toQ(pounceEnd_, in.cursorPos, fm), fm.focusScale * 1.05f,
                                                            fm.boxMinQ, fm.boxMaxQ, lastAnchorTheta_, hasLastAnchorTheta_, dummyTh);
                        pounceEnd_ = fromQ(qEnd, in.cursorPos, fm);
                    }
                    pounceActualDist_ = length2(pounceEnd_ - pounceStart_);
                    if (pounceActualDist_ < 50.0f * fm.sCur) {
                        enterState(ChaseState::Walk);
                        break;
                    }

                    pounceArcOffset_ = {};
                    if (!in.hasOverrideTarget) {
                        Vec2 a = toQ(pounceStart_, in.cursorPos, fm);
                        Vec2 b = toQ(pounceEnd_, in.cursorPos, fm);
                        Vec2 ab = b - a;
                        float lenAB = length2(ab);
                        if (lenAB > 0.1f && closestPointOnSegmentDist(a, b) < fm.focusScale * 1.15f) {
                            Vec2 pDir = ab / lenAB;
                            float tSeg = clampf(-(a.x * ab.x + a.y * ab.y) / (lenAB * lenAB), 0.0f, 1.0f);
                            Vec2 cSeg = a + ab * tSeg;
                            Vec2 perpPos{-pDir.y, pDir.x};
                            float dDot = perpPos.x * cSeg.x + perpPos.y * cSeg.y;
                            // Consistent detour sign: CCW (+1) matches positive perpPos side.
                            float side = (std::abs(dDot) > 0.06f) ? ((dDot >= 0.0f) ? 1.0f : -1.0f)
                                                                  : ((perpPos.y >= 0.0f) ? 1.0f : -1.0f);
                            Vec2 midWant = Vec2{-pDir.y * side, pDir.x * side} * (fm.focusScale * 1.28f);
                            Vec2 offNorm = clampLen(midWant - (a + b) * 0.5f, std::max(1.8f, lenAB * 1.15f));
                            pounceArcOffset_ = clampLen({offNorm.x * fm.rx, offNorm.y * fm.ry},
                                                        std::min(115.0f * fm.sCur, pounceActualDist_ * 0.35f));
                            detourSide_ = -side;
                            pounceActualDist_ = std::min(profile_.pounceMaxDist * 1.55f * fm.sEff,
                                                         pounceActualDist_ + length2(pounceArcOffset_) * 0.9f);
                        }
                    }

                    Vec2 landDir = pounceEnd_ - pounceStart_;
                    float lLen = length2(landDir);
                    landDir = (lLen > 1e-4f) ? (landDir / lLen) : dir;
                    float landFrac = (cursorStillTimer_ >= fm.restSettleSec && !in.hasOverrideTarget) ? 0.14f : 0.46f;
                    float landSp = clampf(length2(pounceStartVel_) * landFrac, 30.0f * fm.k * fm.sEff,
                                          (landFrac < 0.25f ? 105.0f : 420.0f) * fm.k * fm.sEff);
                    pounceEndVel_ = landDir * landSp;
                    pounceBaseEnd_ = pounceEnd_;
                    float avgSp = std::max(450.0f * fm.k * fm.sEff, 0.5f * (length2(pounceStartVel_) + length2(pounceEndVel_)));
                    float arcDur = std::sqrt(20.0f * length2(pounceArcOffset_) / std::max(1.0f, 3600.0f * fm.k2 * fm.sEff));
                    float maxDur = (length2(pounceArcOffset_) > 1.0f)
                        ? std::max(pounceAirMaxDur, std::min(0.42f / fm.k, arcDur))
                        : pounceAirMaxDur;
                    pounceAirDur_ = clampf(std::max(pounceActualDist_ / avgSp, arcDur), pounceAirMinDur, maxDur);
                    pounceUsedInChase_ = true;
                    enterState(ChaseState::PounceAir);
                    ev.justLaunchedAir = true;
                }
                break;
            }

            case ChaseState::PounceLand:
                runTimer_ = 0.0f;
                runDistAccum_ = 0.0f;
                ev.stateProgress = clampf(stateTime_ / std::max(0.01f, pounceLandDur), 0.0f, 1.0f);
                ev.squashY = lerpf((profile_.pounceArcHeight >= 60.0f) ? 0.64f : 0.76f, 1.0f,
                                   smoothstep(0.0f, 1.0f, ev.stateProgress));
                if (stateTime_ >= pounceLandDur) {
                    pounceCooldownTimer_ = pounceCooldown;
                    if (dist > profile_.runTriggerDist * fm.sResp) enterState(ChaseState::AccelerateRun);
                    else if (dist > profile_.stopDist * 2.0f * fm.sResp) enterState(ChaseState::Walk);
                    else enterState(ChaseState::Idle);
                }
                break;

            case ChaseState::PounceAir:
                break;
            }
        }

        updateGaitAndOrientation(in, fm, target, runMax, walkMax, pounceMaxSp, ev.atHome, true);
    }

    return finalizeOutput(in, fm, target, runMax, ev);
}

} // namespace ac
