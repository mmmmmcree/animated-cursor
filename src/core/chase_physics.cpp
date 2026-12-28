#include "chase_physics.h"

#include <algorithm>
#include <cmath>

namespace ac {

namespace {

inline float quinticSmoothstep(float u) {
    float t = clampf(u, 0.0f, 1.0f);
    return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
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
    if (cap <= 1e-4f) return 0.0f;
    if (a <= 1e-4f) return 0.0f;
    float a2 = a * a;
    float c2 = cap * cap;
    float a4 = a2 * a2;
    float c4 = c2 * c2;
    return (a * cap) / std::sqrt(std::sqrt(std::max(1e-12f, a4 + c4)));
}

inline float oneEuroAlpha(float cutoffHz, float dt) {
    return 1.0f - std::exp(-kTau * std::max(0.1f, cutoffHz) * dt);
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

// Union-of-monitors projection prevents entering dead off-screen void rectangles
// on staggered or mixed-resolution multi-monitor layouts.
Vec2 ChaseController::clampPosForMotion(Vec2 p, const RectI& rect, float s) const {
    if (!crossingMonitor_) {
        return clampToMonitor(p, rect, s);
    }
    // Project onto raw monitor rectangles WITHOUT marginX/Y so the character can glide
    // smoothly across the shared interior seam instead of pinning at prev.right - marginX!
    Vec2 pPrev{
        clampf(p.x, static_cast<float>(prevMonitorRect_.left), static_cast<float>(prevMonitorRect_.right)),
        clampf(p.y, static_cast<float>(prevMonitorRect_.top), static_cast<float>(prevMonitorRect_.bottom))
    };
    Vec2 pCurr{
        clampf(p.x, static_cast<float>(rect.left), static_cast<float>(rect.right)),
        clampf(p.y, static_cast<float>(rect.top), static_cast<float>(rect.bottom))
    };
    float dPrev = length2(p - pPrev);
    float dCurr = length2(p - pCurr);
    return (dPrev <= dCurr) ? pPrev : pCurr;
}

float ChaseController::normalizedFocusDist(Vec2 footPos, Vec2 cursorPos, float s) const {
    float rx = std::max(1.0f, profile_.focusAvoidRadiusX * s);
    float ry = std::max(1.0f, profile_.focusAvoidRadiusY * s);
    Vec2 bc{footPos.x, footPos.y + profile_.bodyCenterOffsetY * s};
    return std::hypot((bc.x - cursorPos.x) / rx, (bc.y - cursorPos.y) / ry);
}

Vec2 ChaseController::pushOutsideFocusZone(Vec2 footPos, Vec2 cursorPos, const RectI& rect,
                                           float s, float radiusScale, float preferSide) const {
    Vec2 clamped = clampToMonitor(footPos, rect, s);
    if (radiusScale <= 0.01f) return clamped;

    float rx = std::max(1.0f, profile_.focusAvoidRadiusX * s);
    float ry = std::max(1.0f, profile_.focusAvoidRadiusY * s);
    Vec2 bc{clamped.x, clamped.y + profile_.bodyCenterOffsetY * s};
    float nx = (bc.x - cursorPos.x) / rx;
    float ny = (bc.y - cursorPos.y) / ry;
    float r = std::hypot(nx, ny);
    if (r >= radiusScale * 1.12f) return clamped;

    if (r < 0.08f) {
        nx = preferSide * 0.80f;
        ny = 0.60f;
    } else {
        nx /= r;
        ny /= r;
    }
    Vec2 pushedBc{
        cursorPos.x + nx * rx * radiusScale * 1.14f,
        cursorPos.y + ny * ry * radiusScale * 1.14f
    };
    Vec2 candidate = clampToMonitor({pushedBc.x, pushedBc.y - profile_.bodyCenterOffsetY * s}, rect, s);
    if (normalizedFocusDist(candidate, cursorPos, s) >= radiusScale * 0.92f) {
        return candidate;
    }

    const Vec2 quads[4] = {{1.18f, 1.18f}, {-1.18f, 1.18f}, {1.18f, -1.18f}, {-1.18f, -1.18f}};
    Vec2 best = candidate;
    float bestScore = -1.0f;
    for (int i = 0; i < 4; ++i) {
        Vec2 qbc{cursorPos.x + quads[i].x * rx * radiusScale,
                 cursorPos.y + quads[i].y * ry * radiusScale};
        Vec2 qfoot = clampToMonitor({qbc.x, qbc.y - profile_.bodyCenterOffsetY * s}, rect, s);
        float score = normalizedFocusDist(qfoot, cursorPos, s) + ((i == 0) ? 0.02f : 0.0f);
        if (score > bestScore) {
            bestScore = score;
            best = qfoot;
        }
    }
    return best;
}

Vec2 ChaseController::computeRestTarget(const ChaseInput& in, float sCur, float dt, bool updateHysteresis) {
    bool customOffset = (std::abs(in.userOffset.x) >= 0.5f || std::abs(in.userOffset.y) >= 0.5f);
    Vec2 baseRest = customOffset ? in.userOffset : profile_.defaultRestOffset;
    float magX = std::abs(baseRest.x) * sCur;
    float magY = std::abs(baseRest.y) * sCur;
    float prefSignX = (baseRest.x >= 0.0f) ? 1.0f : -1.0f;
    float prefSignY = (baseRest.y >= 0.0f) ? 1.0f : -1.0f;
    float hyst = profile_.restFlipHyst * sCur;
    float minX = in.monitorRect.left + profile_.marginX * sCur;
    float maxX = in.monitorRect.right - profile_.marginX * sCur;
    float minY = in.monitorRect.top + profile_.marginTop * sCur;
    float maxY = in.monitorRect.bottom - profile_.marginBottom * sCur;

    if (updateHysteresis) {
        if (prefSignX > 0.0f) {
            if (restFlipX_ >= 0) {
                if (in.cursorPos.x + magX > maxX) restFlipX_ = -1;
            } else {
                if (in.cursorPos.x + magX < maxX - hyst) restFlipX_ = 1;
            }
        } else {
            if (restFlipX_ <= 0) {
                if (in.cursorPos.x - magX < minX) restFlipX_ = 1;
            } else {
                if (in.cursorPos.x - magX > minX + hyst) restFlipX_ = -1;
            }
        }
        if (prefSignY > 0.0f) {
            if (restFlipY_ >= 0) {
                if (in.cursorPos.y + magY > maxY) restFlipY_ = -1;
            } else {
                if (in.cursorPos.y + magY < maxY - hyst) restFlipY_ = 1;
            }
        } else {
            if (restFlipY_ <= 0) {
                if (in.cursorPos.y - magY < minY) restFlipY_ = 1;
            } else {
                if (in.cursorPos.y - magY > minY + hyst) restFlipY_ = -1;
            }
        }
    }

    float effX = static_cast<float>(restFlipX_) * magX;
    float effY = static_cast<float>(restFlipY_) * magY * (restFlipY_ < 0 && prefSignY > 0.0f ? 0.55f : 1.0f);
    if (!restOffsetInit_) {
        restOffsetSmooth_ = {effX, effY};
        restOffsetInit_ = true;
    } else if (updateHysteresis) {
        restOffsetSmooth_ = lerp2(restOffsetSmooth_, {effX, effY}, expSmoothing(8.5f, dt));
    }

    Vec2 effRest = updateHysteresis ? restOffsetSmooth_ : Vec2{effX, effY};
    float radiusScale = customOffset ? 0.60f : 1.0f;
    return pushOutsideFocusZone(in.cursorPos + effRest, in.cursorPos, in.monitorRect, sCur, radiusScale,
                                effRest.x >= 0.0f ? 1.0f : -1.0f);
}

// C2 obstruction-gated elliptical curl barrier: smoothly deflects inward velocity
// around the cursor focus ellipse while zeroing tangential curl once the chord clears.
Vec2 ChaseController::applyCurlBarrier(Vec2 vCmd, Vec2 curVel, Vec2 pos, Vec2 goal, Vec2 cursorPos,
                                       float sCur, float focusScale, float speedScale) {
    if (focusScale <= 0.01f) {
        orbitLatched_ = false;
        return vCmd;
    }
    float rx = std::max(1.0f, profile_.focusAvoidRadiusX * sCur);
    float ry = std::max(1.0f, profile_.focusAvoidRadiusY * sCur);

    Vec2 q{(pos.x - cursorPos.x) / rx,
           (pos.y + profile_.bodyCenterOffsetY * sCur - cursorPos.y) / ry};
    Vec2 qTgt{(goal.x - cursorPos.x) / rx,
              (goal.y + profile_.bodyCenterOffsetY * sCur - cursorPos.y) / ry};
    float rho = length2(q);
    Vec2 n = (rho > 1e-4f) ? (q / rho) : Vec2{avoidSide_ * 0.7071f, 0.7071f};

    const Vec2 seg = qTgt - q;
    const float segLen = length2(seg);
    float cDist = rho;
    if (segLen > 1e-4f) {
        float tCl = clampf(-(q.x * seg.x + q.y * seg.y) / (segLen * segLen), 0.0f, 1.0f);
        cDist = length2(q + seg * tCl);
    }

    // 1.0 when straight segment enters <= 0.86*focusScale; 0.0 when segment clears >= 1.08*focusScale.
    const float obsW = 1.0f - quinticSmoothstep((cDist - 0.86f * focusScale) / (0.22f * focusScale));

    const float rSafe = profile_.avoidBandSafe * focusScale;
    const float rInf = profile_.avoidBandInf * focusScale;
    const float wProx = 1.0f - quinticSmoothstep((rho - rSafe) / std::max(0.05f, rInf - rSafe));

    // Latch detour side cleanly across the barrier band so fast cursor sweeps remain framerate-invariant.
    if (wProx > 0.05f) {
        if (!orbitLatched_) {
            float cross = q.x * seg.y - q.y * seg.x;
            if (std::abs(cross) > 0.22f) {
                avoidSide_ = (cross >= 0.0f) ? 1.0f : -1.0f;
            } else {
                Vec2 tangPos{-n.y, n.x};
                avoidSide_ = (tangPos.y >= -0.05f) ? 1.0f : -1.0f;
            }
            Vec2 testP = {cursorPos.x + (q.x - n.y * avoidSide_ * 0.85f) * rx,
                          cursorPos.y + (q.y + n.x * avoidSide_ * 0.85f) * ry - profile_.bodyCenterOffsetY * sCur};
            if (!isInsideMonitor(testP, currentMonitorRect_, sCur)) {
                avoidSide_ = -avoidSide_;
            }
            orbitLatched_ = true;
        }
    } else {
        orbitLatched_ = false;
        if (obsW > 0.05f && segLen > 0.1f) {
            float cross = q.x * seg.y - q.y * seg.x;
            if (std::abs(cross) > 0.22f) {
                avoidSide_ = (cross >= 0.0f) ? 1.0f : -1.0f;
            } else {
                Vec2 tangPos{-n.y, n.x};
                avoidSide_ = (tangPos.y >= -0.05f) ? 1.0f : -1.0f;
            }
        }
    }

    Vec2 vNorm{vCmd.x / rx, vCmd.y / ry};
    float vn = vNorm.x * n.x + vNorm.y * n.y;
    Vec2 vt = vNorm - n * vn;
    float curVn = (curVel.x / rx) * n.x + (curVel.y / ry) * n.y;

    // Radial repulsion strictly inside pushOutsideFocusZone's 1.12*focusScale -> zero radial tug-of-war.
    const float repulse = profile_.kRepulse * speedScale * std::max(0.0f, 1.05f * focusScale - rho);
    float vnOut = (vn < 0.0f) ? ((1.0f - wProx) * vn) : vn;
    vnOut += repulse + wProx * 0.55f * std::max(0.0f, -curVn);

    // Gate tangential curl strictly by chord obstruction so unobstructed approaches never orbit.
    const float proxGate = smoothstep(2.9f * focusScale, 1.75f * focusScale, rho);
    const float curlW = std::max(wProx, 0.65f * proxGate) * obsW;
    Vec2 tangent{-n.y * avoidSide_, n.x * avoidSide_};
    float curlMag = curlW * std::max(0.0f, -vn) * profile_.gammaCurl;
    Vec2 vtOut = vt + tangent * curlMag;

    Vec2 vOutNorm = n * vnOut + vtOut;
    Vec2 vOut{vOutNorm.x * rx, vOutNorm.y * ry};
    float cmdLen = length2(vCmd);
    float outLen = length2(vOut);
    if (obsW > 0.20f && segLen > 0.85f * focusScale &&
        rho >= 1.00f * focusScale && vn < 0.0f &&
        outLen > 1e-4f && cmdLen > 1e-4f && outLen < cmdLen * 0.92f) {
        vOut *= std::min(1.12f, (cmdLen * 0.95f) / outLen);
    }
    return vOut;
}

void ChaseController::integrateExactVelocity(Vec2 vDes, float omega, float dt,
                                             const RectI& rect, float sCur) {
    float w = std::max(0.5f, omega);
    const int substeps = std::max(1, static_cast<int>(std::ceil(dt * std::max(1.0f, w / 14.0f) / 0.0083333f)));
    const float h = dt / static_cast<float>(substeps);
    const float e = std::exp(-w * h);
    const float invW = 1.0f / w;
    const float invW2 = invW * invW;
    const float kPosEv = (1.0f - e) * invW;
    const float kPosC2 = (1.0f - e * (1.0f + w * h)) * invW2;

    for (int i = 0; i < substeps; ++i) {
        Vec2 ev = vel_ - vDes;
        Vec2 c2 = accel_ + ev * w;
        pos_ += vDes * h + ev * kPosEv + c2 * kPosC2;
        vel_ = vDes + (ev + c2 * h) * e;
        accel_ = (accel_ - c2 * (w * h)) * e;
    }

    if (!std::isfinite(pos_.x) || !std::isfinite(pos_.y) ||
        !std::isfinite(vel_.x) || !std::isfinite(vel_.y)) {
        pos_ = clampPosForMotion(pos_, rect, sCur);
        vel_ = {};
        accel_ = {};
        return;
    }
    pos_ = clampPosForMotion(pos_, rect, sCur);
}

void ChaseController::steerYawExact(float desiredYaw, float omega, float dt) {
    float err = angleWrap(facingYaw3D_ - desiredYaw);
    float w = std::max(0.5f, omega);
    float e = std::exp(-w * dt);
    float c2 = yawVel3D_ + w * err;
    facingYaw3D_ = angleWrap(desiredYaw + e * (err + c2 * dt));
    yawVel3D_ = e * (yawVel3D_ - w * c2 * dt);
}

void ChaseController::reset(Vec2 cursorPos, const RectI& monitorRect, float scale, float dpiScale, Vec2 userOffset) {
    float safeDpi = std::max(0.5f, dpiScale);
    float s = std::max(0.25f, scale * safeDpi);
    ChaseInput dummy{};
    dummy.cursorPos = cursorPos;
    dummy.monitorRect = monitorRect;
    dummy.scale = scale;
    dummy.dpiScale = safeDpi;
    dummy.userOffset = userOffset;

    restFlipX_ = (std::abs(userOffset.x) >= 0.5f && userOffset.x < 0.0f) ? -1 : 1;
    restFlipY_ = (std::abs(userOffset.y) >= 0.5f && userOffset.y < 0.0f) ? -1 : 1;
    restOffsetInit_ = false;
    pos_ = computeRestTarget(dummy, s, 1.0f / 60.0f, true);
    vel_ = {};
    accel_ = {};
    cursorVelSmooth_ = {};
    cursorVelDeriv_ = {};
    prevCursorVelRaw_ = {};
    stillAnchor_ = cursorPos;
    lastMoveDir_ = {-0.7071f, -0.7071f};
    cursorStillTimer_ = profile_.restSettleSec + 1.0f;
    homeBlend_ = 1.0f;
    dpiScaleSmooth_ = safeDpi;
    trailAngle_ = std::atan2(0.7071f, 0.7071f);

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
    avoidSide_ = 1.0f;
    orbitLatched_ = false;
    prevRho_ = normalizedFocusDist(pos_, cursorPos, s);

    const float rx = std::max(1.0f, profile_.focusAvoidRadiusX * s);
    const float ry = std::max(1.0f, profile_.focusAvoidRadiusY * s);
    const Vec2 rel{(pos_.x - cursorPos.x) / rx,
                   (pos_.y + profile_.bodyCenterOffsetY * s - cursorPos.y) / ry};
    directTheta_ = std::atan2(rel.y, rel.x);
    directRho_ = std::max(1.14f, length2(rel));
    directThetaVel_ = 0.0f;
    directRhoVel_ = 0.0f;
    directAvoidSide_ = 1.0f;
    directOrbitLatched_ = false;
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
        orbitLatched_ = false;
    }
}

void ChaseController::onScaleChanged(float oldScale, float newScale, float dpiScale) {
    if (!initialized_ || std::abs(newScale - oldScale) < 1e-4f) return;
    (void)dpiScale;
}

ChaseOutput ChaseController::stepDirectFollow(const ChaseInput& in, const DirectFollowParams& params) {
    // Cursor-relative elliptical polar direct-follow: stays attached through flicks/locks/DPI jumps
    // while orbiting smoothly around the cursor focus ellipse to trail motion direction.
    crossingMonitor_ = false;
    airHeight_ = 0.0f;
    pounceUsedInChase_ = false;
    orbitLatched_ = false;
    pounceArcOffset_ = {};
    runTimer_ = 0.0f;
    runDistAccum_ = 0.0f;
    tripPeakDist_ = 0.0f;
    pounceCooldownTimer_ = std::max(0.0f, pounceCooldownTimer_ - params.dt);
    facingFlipCooldown_ = std::max(0.0f, facingFlipCooldown_ - params.dt);

    const float rx = std::max(1.0f, profile_.focusAvoidRadiusX * params.sCur);
    const float ry = std::max(1.0f, profile_.focusAvoidRadiusY * params.sCur);
    auto polarToFoot = [&](float theta, float rho) -> Vec2 {
        return {
            in.cursorPos.x + rx * rho * std::cos(theta),
            in.cursorPos.y + ry * rho * std::sin(theta) - profile_.bodyCenterOffsetY * params.sCur
        };
    };

    // Update border hysteresis once, then read unsmoothed flipped rest target so quadrant flips orbit cleanly.
    (void)computeRestTarget(in, params.sCur, params.dt, true);
    const Vec2 rawRest = computeRestTarget(in, params.sCur, params.dt, false);
    const Vec2 restRel{(rawRest.x - in.cursorPos.x) / rx,
                       (rawRest.y + profile_.bodyCenterOffsetY * params.sCur - in.cursorPos.y) / ry};
    const float restRho = std::max(1.14f * params.focusScale, length2(restRel));
    const float restTheta = std::atan2(restRel.y, restRel.x);

    if (!wasDirectFollow_) {
        const Vec2 curRel{(pos_.x - in.cursorPos.x) / rx,
                          (pos_.y + profile_.bodyCenterOffsetY * params.sCur - in.cursorPos.y) / ry};
        const float curRho = length2(curRel);
        if (curRho > 2.5f * params.focusScale || curRho < 0.05f ||
            length2(pos_ - rawRest) < 1.0f * params.sCur) {
            directTheta_ = restTheta;
            directRho_ = restRho;
        } else {
            directTheta_ = std::atan2(curRel.y, curRel.x);
            directRho_ = std::max(1.06f * params.focusScale, curRho);
        }
        directThetaVel_ = 0.0f;
        directRhoVel_ = 0.0f;
        directAvoidSide_ = 1.0f;
        directOrbitLatched_ = false;
        directTrailActive_ = false;
        wasDirectFollow_ = true;
    }

    // Directional trailing angle opposite cursor motion (react immediately on crisp single-frame flicks).
    const bool crispFlick = length2(in.cursorDelta) > 25.0f * params.safeDpi;
    const float cvSpeed = length2(cursorVelSmooth_);
    const float gateLo = in.dragging ? (32.0f * params.safeDpi) : (55.0f * params.safeDpi);
    const float gateHi = in.dragging ? (105.0f * params.safeDpi) : (145.0f * params.safeDpi);
    const float trailVelGate = smoothstep(gateLo, gateHi, cvSpeed);
    if (crispFlick) {
        trailAngle_ = std::atan2(-in.cursorDelta.y / ry, -in.cursorDelta.x / rx);
    } else if (trailVelGate > 1e-3f) {
        const float desiredTrail = std::atan2(-cursorVelSmooth_.y / ry, -cursorVelSmooth_.x / rx);
        trailAngle_ = angleWrap(trailAngle_ + angleWrap(desiredTrail - trailAngle_) *
                                            expSmoothing(26.0f * trailVelGate, params.dt));
    }

    const float trailRho = params.customOffset
        ? clampf(restRho * (in.dragging ? 0.78f : 0.88f), 1.16f * params.focusScale, restRho)
        : std::max(1.16f * params.focusScale,
                   (profile_.chaseTrailDist * (in.dragging ? 0.80f : 1.0f) * params.sCur) / std::min(rx, ry));

    const float directRestSettle = clampf(profile_.restSettleSec * 1.15f, 0.16f, 0.24f);
    if (in.dragging || crispFlick || cvSpeed > 125.0f * params.safeDpi) {
        directTrailActive_ = true;
    } else if (cursorStillTimer_ >= directRestSettle && cvSpeed < 60.0f * params.safeDpi) {
        directTrailActive_ = false;
    }
    const float wantHome = directTrailActive_ ? 0.0f : 1.0f;
    homeBlend_ = lerpf(homeBlend_, wantHome, expSmoothing(wantHome < homeBlend_ ? 18.0f : 14.0f, params.dt));

    float goalTheta = directTrailActive_ ? trailAngle_ : restTheta;
    float goalRho = directTrailActive_ ? trailRho : restRho;
    const Vec2 goalTarget = directTrailActive_
        ? pushOutsideFocusZone(polarToFoot(goalTheta, goalRho), in.cursorPos, in.monitorRect,
                               params.sCur, params.focusScale, std::cos(goalTheta) >= 0.0f ? 1.0f : -1.0f)
        : rawRest;
    if (directTrailActive_) {
        const Vec2 goalRel{(goalTarget.x - in.cursorPos.x) / rx,
                           (goalTarget.y + profile_.bodyCenterOffsetY * params.sCur - in.cursorPos.y) / ry};
        goalRho = std::max(1.14f * params.focusScale, length2(goalRel));
        goalTheta = std::atan2(goalRel.y, goalRel.x);
    }

    // Monitor-aware detour side selection and latching around the cursor focus ellipse.
    const float rawDiff = angleWrap(goalTheta - directTheta_);
    auto arcInsideMonitor = [&](float delta) -> bool {
        const float midRho = 0.5f * (directRho_ + goalRho);
        constexpr float kSamples[3] = {0.33f, 0.50f, 0.67f};
        for (float u : kSamples) {
            if (!isInsideMonitor(polarToFoot(directTheta_ + delta * u, midRho), in.monitorRect, params.sCur)) {
                return false;
            }
        }
        return true;
    };
    auto directedDelta = [&](float side) -> float {
        if (side > 0.0f) return (rawDiff < 0.0f) ? (rawDiff + kTau) : rawDiff;
        return (rawDiff > 0.0f) ? (rawDiff - kTau) : rawDiff;
    };

    if (directOrbitLatched_ && std::abs(rawDiff) < 2.00f &&
        (std::abs(rawDiff) < 0.25f || arcInsideMonitor(rawDiff))) {
        directOrbitLatched_ = false;
    }
    if (!directOrbitLatched_ &&
        (std::abs(rawDiff) > 2.55f || (std::abs(rawDiff) >= 0.25f && !arcInsideMonitor(rawDiff)))) {
        // Near-180 reversals prefer the lower arc underneath the cursor (+Y is downward).
        float side = (std::abs(rawDiff) >= 2.90f)
            ? ((std::sin(directTheta_ + kPi * 0.5f) >= 0.0f) ? 1.0f : -1.0f)
            : ((rawDiff >= 0.0f) ? 1.0f : -1.0f);
        if (!arcInsideMonitor(directedDelta(side)) && arcInsideMonitor(directedDelta(-side))) {
            side = -side;
        }
        directAvoidSide_ = side;
        directOrbitLatched_ = true;
    }
    const float dTheta = directOrbitLatched_ ? directedDelta(directAvoidSide_) : rawDiff;

    const float wTheta = directTrailActive_ ? 18.0f : 20.0f;
    const float eT = std::exp(-wTheta * params.dt);
    const float thetaErr = -dTheta;
    const float c2T = directThetaVel_ + wTheta * thetaErr;
    directTheta_ = angleWrap((directTheta_ + dTheta) + eT * (thetaErr + c2T * params.dt));
    directThetaVel_ = clampf(eT * (directThetaVel_ - wTheta * c2T * params.dt), -24.0f, 24.0f);

    const float detourExtraRho = 0.06f * params.focusScale * smoothstep(0.45f, 2.2f, std::abs(dTheta));
    const float targetRho = std::max(1.14f * params.focusScale, goalRho + detourExtraRho);
    exactCriticallyDampedScalar(directRho_, directRhoVel_, targetRho, 20.0f, params.dt);
    directRho_ = std::max(1.06f * params.focusScale, directRho_);

    Vec2 posCandidate = clampToMonitor(polarToFoot(directTheta_, directRho_), in.monitorRect, params.sCur);
    if (normalizedFocusDist(posCandidate, in.cursorPos, params.sCur) < 0.98f * params.focusScale) {
        posCandidate = pushOutsideFocusZone(posCandidate, in.cursorPos, in.monitorRect, params.sCur,
                                            params.focusScale, std::cos(directTheta_) >= 0.0f ? 1.0f : -1.0f);
    }
    pos_ = posCandidate;
    prevRho_ = normalizedFocusDist(pos_, in.cursorPos, params.sCur);

    const float runMax = profile_.runSpeed * params.sEff;
    const float walkMax = profile_.walkSpeed * params.sEff;
    const float cosT = std::cos(directTheta_);
    const float sinT = std::sin(directTheta_);
    Vec2 vDetour{
        rx * (directRhoVel_ * cosT - directRho_ * directThetaVel_ * sinT),
        ry * (directRhoVel_ * sinT + directRho_ * directThetaVel_ * cosT)
    };
    vDetour = clampLen(vDetour, runMax * 0.95f);
    const float detourSpeed = length2(vDetour);
    const Vec2 vCursor = params.cursorMoving ? clampLen(cursorVelSmooth_, runMax * 1.45f) : Vec2{};
    const Vec2 targetVel = clampLen(vCursor + vDetour, runMax * 1.45f);
    const Vec2 prevVel = vel_;
    const bool motionActive = params.cursorMoving || detourSpeed > 30.0f * params.sEff;
    vel_ = lerp2(vel_, targetVel, expSmoothing(motionActive ? 22.0f : 18.0f, params.dt));
    accel_ = clampLen((vel_ - prevVel) / params.dt, 18000.0f * params.sEff);

    const float curSpeed = length2(vel_);
    ChaseState nextState = ChaseState::Idle;
    if (params.cursorMoving || curSpeed >= 35.0f * params.safeDpi || detourSpeed > 30.0f * params.sEff) {
        if (curSpeed > walkMax * 1.35f) nextState = ChaseState::AccelerateRun;
        else if (curSpeed > 42.0f * params.safeDpi) nextState = ChaseState::Walk;
    }
    if (nextState != state_) {
        state_ = nextState;
        stateTime_ = 0.0f;
    } else {
        stateTime_ += params.dt;
    }

    float targetGait = 0.0f;
    if (state_ == ChaseState::AccelerateRun) targetGait = clampf(curSpeed / std::max(1.0f, walkMax * 1.6f), 0.55f, 1.0f);
    else if (state_ == ChaseState::Walk) targetGait = clampf(curSpeed / std::max(1.0f, walkMax), 0.20f, 0.58f);
    exactCriticallyDampedScalar(gaitWeight_, gaitVel_, targetGait, 15.0f, params.dt);
    gaitWeight_ = clampf(gaitWeight_, 0.0f, 1.0f);

    if (state_ == ChaseState::Walk || state_ == ChaseState::AccelerateRun || gaitWeight_ > 0.14f) {
        float strideHz = clampf(curSpeed / std::max(24.0f, profile_.strideLength * params.sEff),
                                profile_.minStrideHz, profile_.maxStrideHz);
        if (curSpeed < 30.0f * params.sEff) strideHz *= (curSpeed / (30.0f * params.sEff));
        stridePhase_ = std::fmod(stridePhase_ + strideHz * kTau * params.dt, kTau * 100.0f);
    }

    const bool nearRest = !directTrailActive_ &&
                          std::abs(angleWrap(directTheta_ - restTheta)) < 0.25f &&
                          std::abs(directRho_ - restRho) < 0.22f;
    const bool atHome = (state_ == ChaseState::Idle && nearRest);

    if (curSpeed > 32.0f * params.sEff) {
        const float desiredYaw = std::atan2(vel_.x, vel_.y / kRigSE);
        steerYawExact(desiredYaw, profile_.omegaYaw * 1.15f, params.dt);
    } else if (state_ == ChaseState::Idle && atHome) {
        steerYawExact(profile_.restYaw3D, 8.5f, params.dt);
    } else {
        yawVel3D_ *= std::exp(-12.0f * params.dt);
    }

    float desiredFacingX = facingX_;
    if (std::abs(vel_.x) > 35.0f * params.sEff) {
        desiredFacingX = (vel_.x >= 0.0f) ? 1.0f : -1.0f;
    } else if (state_ == ChaseState::Idle && atHome) {
        desiredFacingX = clampf((in.cursorPos.x - pos_.x) / (80.0f * params.sCur), -0.6f, 0.6f);
    }
    facingX_ = lerpf(facingX_, desiredFacingX, expSmoothing(14.0f, params.dt));

    const float flipDb = profile_.facingFlipDeadband * params.sEff;
    if (facingFlipCooldown_ <= 0.0f &&
        std::abs(vel_.x) > flipDb &&
        std::abs(vel_.x) > 0.35f * std::abs(vel_.y)) {
        const int wantDir = (vel_.x >= 0.0f) ? 1 : -1;
        if (wantDir != facingDirTarget_) {
            facingDirTarget_ = wantDir;
            facingFlipCooldown_ = 0.10f;
        }
    } else if (state_ == ChaseState::Idle && atHome && facingFlipCooldown_ <= 0.0f) {
        const float dxCur = in.cursorPos.x - pos_.x;
        if (std::abs(dxCur) > 36.0f * params.sCur) {
            const int wantDir = (dxCur >= 0.0f) ? 1 : -1;
            if (wantDir != facingDirTarget_) {
                facingDirTarget_ = wantDir;
                facingFlipCooldown_ = 0.18f;
            }
        }
    }
    exactCriticallyDampedScalar(facingDirSmooth_, facingDirVel_, static_cast<float>(facingDirTarget_), 22.0f, params.dt);
    facingDirSmooth_ = clampf(facingDirSmooth_, -1.0f, 1.0f);

    const float desiredLean = clampf(vel_.x / std::max(1.0f, runMax), -1.0f, 1.0f) * 0.24f;
    bodyLean_ = lerpf(bodyLean_, desiredLean, expSmoothing(14.0f, params.dt));

    const float speedNorm = clampf(curSpeed / std::max(1.0f, runMax), 0.0f, 1.8f);
    const float strideBounce = 0.5f * (1.0f - std::cos(stridePhase_)) * gaitWeight_;
    const bool settled = atHome &&
                         curSpeed < 3.0f * params.sEff &&
                         gaitWeight_ < 0.015f &&
                         std::abs(directThetaVel_) < 0.08f &&
                         std::abs(facingDirSmooth_ - static_cast<float>(facingDirTarget_)) < 0.02f;

    out_ = {};
    out_.state = state_;
    out_.position = pos_;
    out_.velocity = vel_;
    out_.acceleration = accel_;
    out_.speed = curSpeed;
    out_.speedNorm = speedNorm;
    out_.airHeight = 0.0f;
    out_.stateTime = stateTime_;
    out_.stateProgress = 0.0f;
    out_.stridePhase = stridePhase_;
    out_.strideBounce = strideBounce;
    out_.gaitWeight = gaitWeight_;
    out_.facingYaw3D = facingYaw3D_;
    out_.yawVel3D = yawVel3D_;
    out_.facingX = facingX_;
    out_.facingDirSmooth = facingDirSmooth_;
    out_.bodyLean = bodyLean_;
    out_.squashY = 1.0f;
    out_.shadowScale = 1.0f;
    out_.shadowAlpha = 1.0f;
    out_.homeBlend = homeBlend_;
    out_.subpixelOffset = {pos_.x - std::floor(pos_.x), pos_.y - std::floor(pos_.y)};
    out_.atHome = atHome;
    out_.settled = settled;
    out_.desiredTarget = goalTarget;
    out_.moveDir = lastMoveDir_;
    return out_;
}

ChaseOutput ChaseController::step(const ChaseInput& in, float dtRaw) {
    float dt = clampf(dtRaw, 0.001f, 0.05f);
    float safeDpi = std::max(0.5f, in.dpiScale);
    const float k = clampf(in.speedScale, 0.40f, 2.50f);
    const float k2 = k * k;
    const float restSettleSec = clampf(profile_.restSettleSec / k, 0.14f, 0.65f);
    const float pounceMinRunSec = profile_.pounceMinRunSec / k;
    const float pouncePrepDur = std::max(0.040f, profile_.pouncePrepDur / k);
    const float pounceAirMinDur = std::max(0.105f, profile_.pounceAirMinDur / k);
    const float pounceAirMaxDur = std::max(0.165f, std::max(profile_.pounceAirMaxDur, 0.34f) / k);
    const float pounceLandDur = std::max(0.055f, profile_.pounceLandDur / k);
    const float pounceCooldown = profile_.pounceCooldown / k;
    const float skidDur = std::max(0.065f, profile_.skidDur / k);
    const float omegaVelBase = profile_.omegaVel * k;
    const float omegaSettleEff = profile_.omegaSettle * k;
    const float omegaYawEff = profile_.omegaYaw * k;
    const float minStrideHzEff = std::min(5.5f, profile_.minStrideHz * k);
    const float maxStrideHzEff = std::min(7.2f, profile_.maxStrideHz * k);

    if (!initialized_) {
        reset(in.cursorPos, in.monitorRect, in.scale, safeDpi, in.userOffset);
    } else if (in.monitorRect.left != currentMonitorRect_.left ||
               in.monitorRect.top != currentMonitorRect_.top ||
               in.monitorRect.right != currentMonitorRect_.right ||
               in.monitorRect.bottom != currentMonitorRect_.bottom) {
        onMonitorSwitched(in.monitorRect, safeDpi);
    }

    // Separate instantaneous cursor DPI (margins & focus ellipse) from smoothed character DPI (speeds).
    dpiScaleSmooth_ = lerpf(dpiScaleSmooth_, safeDpi, expSmoothing(1.0f / std::max(0.02f, profile_.dpiSmoothTau), dt));
    const float sCur = std::max(0.25f, in.scale * safeDpi);
    const float sEff = std::max(0.25f, in.scale * dpiScaleSmooth_);
    const float sResp = safeDpi * clampf(in.scale, 0.75f, 1.15f);

    if (crossingMonitor_ && isInsideMonitor(pos_, in.monitorRect, sCur)) {
        crossingMonitor_ = false;
    }

    // One-Euro dt-invariant cursor velocity filter (suppress synthetic single-frame teleport spikes).
    const bool isTeleportDelta = (length2(in.cursorDelta) > 220.0f * safeDpi);
    Vec2 vRaw = isTeleportDelta ? Vec2{} : clampLen(in.cursorDelta / dt, 4800.0f * safeDpi);
    Vec2 dvRaw = (vRaw - prevCursorVelRaw_) / dt;
    prevCursorVelRaw_ = vRaw;
    cursorVelDeriv_ = lerp2(cursorVelDeriv_, dvRaw, oneEuroAlpha(8.0f, dt));
    float cutoff = 2.5f + 0.004f * length2(cursorVelDeriv_);
    cursorVelSmooth_ = lerp2(cursorVelSmooth_, vRaw, oneEuroAlpha(cutoff, dt));

    bool cursorMoving = in.dragging ||
                        length2(cursorVelSmooth_) > 32.0f * safeDpi ||
                        in.cursorSpeed > 40.0f * safeDpi ||
                        length2(in.cursorPos - stillAnchor_) > 3.0f * safeDpi;
    if (cursorMoving) {
        cursorStillTimer_ = 0.0f;
        stillAnchor_ = in.cursorPos;
        Vec2 dSrc = (length2(in.cursorDelta) > 1.5f * safeDpi) ? in.cursorDelta : cursorVelSmooth_;
        float dLen = length2(dSrc);
        if (dLen > 1e-3f) {
            Vec2 dir = dSrc / dLen;
            lastMoveDir_ = lerp2(lastMoveDir_, dir, expSmoothing(10.0f, dt));
            float ml = length2(lastMoveDir_);
            lastMoveDir_ = (ml > 1e-3f) ? (lastMoveDir_ / ml) : dir;
        }
    } else {
        cursorStillTimer_ += dt;
        float q = static_cast<float>(in.quietSeconds);
        if (q > cursorStillTimer_) cursorStillTimer_ = q;
    }

    bool customOffset = (std::abs(in.userOffset.x) >= 0.5f || std::abs(in.userOffset.y) >= 0.5f);
    float focusScale = customOffset ? 0.60f : 1.0f;

    if (in.directFollow) {
        return stepDirectFollow(in, DirectFollowParams{
            .dt = dt,
            .sCur = sCur,
            .sEff = sEff,
            .safeDpi = safeDpi,
            .focusScale = focusScale,
            .cursorMoving = cursorMoving,
            .customOffset = customOffset
        });
    }
    wasDirectFollow_ = false;
    Vec2 restTarget = computeRestTarget(in, sCur, dt, true);

    float rx = std::max(1.0f, profile_.focusAvoidRadiusX * sCur);
    float ry = std::max(1.0f, profile_.focusAvoidRadiusY * sCur);

    // Border-hysteretic elliptical polar target anchor: smoothly orbits around cursor hotspot!
    Vec2 restRel{(restTarget.x - in.cursorPos.x) / rx,
                 (restTarget.y + profile_.bodyCenterOffsetY * sCur - in.cursorPos.y) / ry};
    float restRho = std::max(1.14f * focusScale, length2(restRel));
    float restTheta = std::atan2(restRel.y, restRel.x);

    const float cvSpeed = length2(cursorVelSmooth_);
    const float trailVelGate = smoothstep(90.0f * safeDpi, 220.0f * safeDpi, cvSpeed);
    if (trailVelGate > 1e-3f) {
        float desiredTrail = std::atan2(-cursorVelSmooth_.y / ry, -cursorVelSmooth_.x / rx);
        trailAngle_ = angleWrap(trailAngle_ + angleWrap(desiredTrail - trailAngle_) * expSmoothing(10.0f * trailVelGate, dt));
    } else if (homeBlend_ > 0.94f) {
        trailAngle_ = angleWrap(trailAngle_ + angleWrap(restTheta - trailAngle_) * expSmoothing(8.0f, dt));
    }
    float trailRho = std::max(1.22f * focusScale,
                              (profile_.chaseTrailDist * (in.dragging ? 0.80f : 1.0f) * sCur) / std::min(rx, ry));

    float distToRest = length2(restTarget - pos_);
    float fDist = smoothstep(110.0f * sResp, 210.0f * sResp, distToRest);
    float fVel = smoothstep(180.0f * safeDpi, 340.0f * safeDpi, cvSpeed);
    float fStill = 1.0f - smoothstep(restSettleSec * 0.55f, restSettleSec, cursorStillTimer_);
    float trailWeight = in.hasOverrideTarget
        ? 0.0f
        : (in.dragging ? 1.0f : (std::max(fDist, fVel) * fStill));
    bool committedLongChase = in.allowPounce && !pounceUsedInChase_ &&
                              (state_ == ChaseState::AccelerateRun ||
                               state_ == ChaseState::PouncePrep ||
                               (state_ == ChaseState::PounceAir && cursorStillTimer_ < restSettleSec)) &&
                              distToRest > profile_.pounceMinDist * sCur;
    float wantHome = (!committedLongChase && !in.hasOverrideTarget) ? (1.0f - trailWeight) : 0.0f;
    float blendRate = (wantHome < homeBlend_) ? (14.0f * k) : (9.5f * k);
    homeBlend_ = lerpf(homeBlend_, wantHome, expSmoothing(blendRate, dt));

    float tgtTheta = angleWrap(trailAngle_ + homeBlend_ * angleWrap(restTheta - trailAngle_));
    float tgtRho = lerpf(trailRho, restRho, homeBlend_);
    Vec2 polarTarget = {
        in.cursorPos.x + rx * tgtRho * std::cos(tgtTheta),
        in.cursorPos.y + ry * tgtRho * std::sin(tgtTheta) - profile_.bodyCenterOffsetY * sCur
    };
    Vec2 target = in.hasOverrideTarget
        ? clampToMonitor(in.overrideTarget, in.monitorRect, sCur)
        : pushOutsideFocusZone(polarTarget, in.cursorPos, in.monitorRect, sCur, focusScale,
                               std::cos(tgtTheta) >= 0.0f ? 1.0f : -1.0f);

    // Extreme multi-monitor teleport safety guard (preserves forward momentum).
    Vec2 rawDiff = target - pos_;
    float rawDist = length2(rawDiff);
    if (rawDist > 2600.0f * safeDpi && !in.movementLocked && state_ != ChaseState::PounceAir) {
        Vec2 dir = rawDiff / rawDist;
        float entryDist = clampf(rawDist * 0.45f, 520.0f * sEff, 820.0f * sEff);
        pos_ = clampPosForMotion(target - dir * entryDist, in.monitorRect, sCur);
        float sp = std::max(length2(vel_), profile_.runSpeed * 0.55f * k * sEff);
        vel_ = dir * sp;
        accel_ = {};
    }

    bool justStartedPounce = false;
    bool justLaunchedAir = false;
    bool justLanded = false;
    bool justSkidded = false;

    float squashY = 1.0f;
    float shadowScale = 1.0f;
    float shadowAlpha = 1.0f;
    float stateProgress = 0.0f;
    bool atHome = false;

    pounceCooldownTimer_ = std::max(0.0f, pounceCooldownTimer_ - dt);
    facingFlipCooldown_ = std::max(0.0f, facingFlipCooldown_ - dt);

    const float runMax = profile_.runSpeed * k * sEff;
    const float walkMax = profile_.walkSpeed * k * sEff;
    const float pounceMaxSp = profile_.pounceMaxSpeed * k * sEff;
    Vec2 toTarget = target - pos_;
    float dist = length2(toTarget);
    Vec2 toTargetDir = (dist > 1e-4f) ? (toTarget / dist) : lastMoveDir_;

    if (state_ == ChaseState::Idle || dist < 160.0f * sEff) {
        tripPeakDist_ = 0.0f;
    } else if (dist > profile_.farBoostStart * sEff) {
        tripPeakDist_ = std::max(tripPeakDist_, dist);
    }

    auto computeDesiredVel = [&](float speedMul = 1.0f) -> Vec2 {
        // Pole-zero velocity lead compensation cancels 2nd-order velocity-tracker lag
        // (3rd-order alpha = wSettle/wVel ~ 0.7 -> critically damped, zero arrival spiral).
        const float tauLead = 1.25f / std::max(0.5f, omegaVelBase);
        const Vec2 leadVec = toTarget - vel_ * tauLead;
        const float leadDist = length2(leadVec);
        if (leadDist <= 1e-3f) return {};
        const Vec2 leadDir = leadVec / leadDist;

        float boostSpan = std::max(dist, tripPeakDist_ * smoothstep(140.0f * sEff, 340.0f * sEff, dist));
        float boostU = smoothstep(profile_.farBoostStart * sEff, profile_.farBoostEnd * sEff, boostSpan);
        float vCap = runMax * (1.0f + profile_.farBoostMax * boostU) * speedMul;

        // C1-exact linear-to-parabolic arrival velocity envelope on lead-compensated vector.
        float aBrake = profile_.aBrake * k2 * sEff;
        float wSettle = omegaSettleEff;
        float vb = aBrake / std::max(0.5f, wSettle);
        float db = vb / std::max(0.5f, wSettle);
        float vArrive = (leadDist <= db)
            ? (wSettle * leadDist)
            : std::sqrt(vb * vb + 2.0f * aBrake * (leadDist - db));

        float vMag = l4SoftCap(vArrive, vCap);
        Vec2 vCmd = leadDir * vMag;

        if (!in.hasOverrideTarget && cvSpeed > 25.0f * safeDpi && dist > 1e-3f) {
            const float cvAlign = (cursorVelSmooth_.x * toTargetDir.x + cursorVelSmooth_.y * toTargetDir.y) / cvSpeed;
            const float ffAlignGate = smoothstep(0.15f, 0.70f, cvAlign);
            const float ffDistMask = smoothstep(10.0f * sResp, 50.0f * sResp, dist);
            const float ffHomeMask = 1.0f - homeBlend_ * 0.50f;
            const float ffVelGate = smoothstep(25.0f * safeDpi, 110.0f * safeDpi, cvSpeed);
            const float ffMask = std::max(ffDistMask, 0.45f * ffVelGate) * ffHomeMask * ffAlignGate;
            if (ffMask > 1e-3f) {
                vCmd += cursorVelSmooth_ * (profile_.kFeedForward * ffMask);
                float cmdLen = length2(vCmd);
                float ffCap = vCap * 1.06f;
                if (cmdLen > 1e-4f) {
                    vCmd *= (l4SoftCap(cmdLen, ffCap) / cmdLen);
                }
            }
        }

        if (!in.hasOverrideTarget) {
            vCmd = applyCurlBarrier(vCmd, vel_, pos_, target, in.cursorPos, sCur, focusScale, k);
        }
        return vCmd;
    };

    auto applyTunnelGuard = [&]() {
        if (in.hasOverrideTarget) return;
        float rho = normalizedFocusDist(pos_, in.cursorPos, sCur);
        // Position-only emergency safety guard: never snap velocity in a single tick.
        if (rho < 0.965f * focusScale && prevRho_ >= 0.965f * focusScale) {
            Vec2 bc{(pos_.x - in.cursorPos.x) / rx,
                    (pos_.y + profile_.bodyCenterOffsetY * sCur - in.cursorPos.y) / ry};
            float r = length2(bc);
            Vec2 n = (r > 0.05f) ? (bc / r) : Vec2{avoidSide_ * 0.7071f, 0.7071f};
            Vec2 pushed = {in.cursorPos.x + n.x * rx * focusScale * 1.005f,
                           in.cursorPos.y + n.y * ry * focusScale * 1.005f - profile_.bodyCenterOffsetY * sCur};
            pos_ = clampPosForMotion(pushed, in.monitorRect, sCur);
            rho = normalizedFocusDist(pos_, in.cursorPos, sCur);
        }
        prevRho_ = rho;
    };

    if (in.movementLocked) {
        integrateExactVelocity({}, omegaVelBase * 1.15f, dt, in.monitorRect, sCur);
        airHeight_ = lerpf(airHeight_, 0.0f, expSmoothing(18.0f * k, dt));
        bodyLean_ = lerpf(bodyLean_, 0.0f, expSmoothing(12.0f * k, dt));
        state_ = ChaseState::Idle;
        stateTime_ += dt;
        runTimer_ = 0.0f;
        runDistAccum_ = 0.0f;
        orbitLatched_ = false;
        yawVel3D_ *= std::exp(-12.0f * k * dt);
        float d = length2(target - pos_);
        atHome = (homeBlend_ > 0.75f && d < profile_.stopDist * 3.0f * sCur);
    } else {
        auto enterState = [&](ChaseState next) {
            if (state_ != next) {
                state_ = next;
                stateTime_ = 0.0f;
            }
        };

        stateTime_ += dt;

        if (state_ == ChaseState::PounceAir) {
            float u = clampf(stateTime_ / std::max(0.01f, pounceAirDur_), 0.0f, 1.0f);
            stateProgress = u;

            // Gentle capped mid-air landing adjustment.
            Vec2 desiredEnd = (cursorStillTimer_ >= restSettleSec && !in.hasOverrideTarget)
                ? restTarget
                : target;
            Vec2 shift = clampLen(desiredEnd - pounceBaseEnd_, 0.22f * std::max(1.0f, pounceActualDist_));
            desiredEnd = pounceBaseEnd_ + shift;
            if (!in.hasOverrideTarget) {
                desiredEnd = pushOutsideFocusZone(desiredEnd, in.cursorPos, in.monitorRect, sCur,
                                                  focusScale, (desiredEnd.x >= in.cursorPos.x) ? 1.0f : -1.0f);
            }
            pounceEnd_ = lerp2(pounceEnd_, clampToMonitor(desiredEnd, in.monitorRect, sCur), expSmoothing(3.5f * k, dt));

            // C1-matched Cubic Hermite + sin^2 curved avoidance bump (exact zero value & slope at u=0,1, bounded curvature!).
            float u2 = u * u;
            float u3 = u2 * u;
            float h00 = 2.0f * u3 - 3.0f * u2 + 1.0f;
            float h10 = u3 - 2.0f * u2 + u;
            float h01 = -2.0f * u3 + 3.0f * u2;
            float h11 = u3 - u2;
            float om = 1.0f - u;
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

            pos_ = clampPosForMotion(pNew, in.monitorRect, sCur);
            vel_ = clampLen(vNew, pounceMaxSp * 1.45f);
            accel_ = {};
            applyTunnelGuard();

            float arc01 = 4.0f * u * om;
            airHeight_ = profile_.pounceArcHeight * in.scale * arc01;
            shadowScale = 1.0f - 0.34f * arc01;
            shadowAlpha = 1.0f - 0.45f * arc01;
            squashY = 1.0f + 0.16f * std::sin(kPi * u);

            if (u >= 1.0f) {
                airHeight_ = 0.0f;
                pounceArcOffset_ = {};
                // Seamless velocity handoff back to Layer 2 (no hard *= 0.42 snap!).
                vel_ = pounceEndVel_;
                accel_ = {};
                enterState(ChaseState::PounceLand);
                justLanded = true;
            }
        } else {
            // Unified continuous Layer 2 steering drives Idle/Walk/Run/SkidTurn/PouncePrep/PounceLand!
            float speedMul = 1.0f;
            float omega = omegaVelBase;
            if (state_ == ChaseState::PouncePrep) {
                speedMul = 0.78f;
                omega = omegaVelBase * 0.85f;
            } else if (state_ == ChaseState::PounceLand) {
                omega = omegaVelBase * 1.10f;
            } else if (state_ == ChaseState::SkidTurn) {
                omega = omegaVelBase * 0.92f;
            }

            Vec2 vDes = computeDesiredVel(speedMul);
            integrateExactVelocity(vDes, omega, dt, in.monitorRect, sCur);
            applyTunnelGuard();

            float curSpeed = length2(vel_);
            float vHat = curSpeed / std::max(1.0f, runMax);
            Vec2 velDir = (curSpeed > 1e-4f) ? (vel_ / curSpeed) : toTargetDir;
            float align = velDir.x * toTargetDir.x + velDir.y * toTargetDir.y;
            float rho = normalizedFocusDist(pos_, in.cursorPos, sCur);
            bool insideFocus = !in.hasOverrideTarget && rho < 0.96f * focusScale;

            airHeight_ = lerpf(airHeight_, 0.0f, expSmoothing(18.0f * k, dt));

            switch (state_) {
            case ChaseState::Idle: {
                runTimer_ = 0.0f;
                runDistAccum_ = 0.0f;
                atHome = (homeBlend_ > 0.75f && dist < profile_.stopDist * 2.5f * sResp);
                if (atHome || (homeBlend_ > 0.85f && dist < profile_.stopDist * 3.0f * sResp)) {
                    pounceUsedInChase_ = false;
                }
                if (insideFocus || dist > profile_.wakeDist * sResp || vHat > 0.08f) {
                    if (!insideFocus && dist > profile_.runTriggerDist * sResp) {
                        if (dist > profile_.pounceTriggerDist * 1.2f * sCur && pounceCooldownTimer_ <= 0.0f) {
                            pounceUsedInChase_ = false;
                        }
                        enterState(ChaseState::AccelerateRun);
                    } else {
                        enterState(ChaseState::Walk);
                    }
                }
                break;
            }
            case ChaseState::Walk: {
                runTimer_ = 0.0f;
                runDistAccum_ = 0.0f;
                if (stateTime_ >= 0.10f / k &&
                    ((dist > profile_.runTriggerDist * 1.08f * sResp && vHat > 0.24f) || vHat > 0.42f)) {
                    if (dist > profile_.pounceTriggerDist * 1.2f * sCur && pounceCooldownTimer_ <= 0.0f) {
                        pounceUsedInChase_ = false;
                    }
                    enterState(ChaseState::AccelerateRun);
                } else if (stateTime_ >= 0.10f / k &&
                           dist <= profile_.stopDist * 2.0f * sResp &&
                           vHat < 0.085f &&
                           !insideFocus) {
                    enterState(ChaseState::Idle);
                }
                break;
            }
            case ChaseState::AccelerateRun: {
                runTimer_ += dt;
                runDistAccum_ += curSpeed * dt;
                if (pounceCooldownTimer_ <= 0.0f && in.cursorSpeed > runMax * 0.60f &&
                    dist > profile_.pounceTriggerDist * 1.4f * sCur) {
                    pounceUsedInChase_ = false;
                }

                if (stateTime_ >= 0.09f / k && vHat > 0.62f && dist > 65.0f * sCur && align < -0.45f) {
                    enterState(ChaseState::SkidTurn);
                    justSkidded = true;
                } else if (in.allowPounce &&
                           pounceCooldownTimer_ <= 0.0f &&
                           !pounceUsedInChase_ &&
                           runTimer_ >= pounceMinRunSec &&
                           runDistAccum_ >= profile_.pounceMinRunDist * sEff &&
                           curSpeed >= profile_.pounceMinSpeedFrac * runMax &&
                           dist >= profile_.pounceMinDist * sCur &&
                           dist <= profile_.pounceTriggerDist * sCur &&
                           align > 0.70f) {
                    enterState(ChaseState::PouncePrep);
                    justStartedPounce = true;
                } else if (stateTime_ >= 0.14f / k &&
                           dist <= profile_.stopDist * 2.0f * sResp &&
                           vHat < 0.085f &&
                           !insideFocus) {
                    enterState(ChaseState::Idle);
                } else if (stateTime_ >= 0.14f / k &&
                           dist < profile_.runTriggerDist * 0.62f * sResp &&
                           curSpeed < walkMax * 1.15f) {
                    enterState(ChaseState::Walk);
                }
                break;
            }
            case ChaseState::SkidTurn: {
                runTimer_ = 0.0f;
                runDistAccum_ = 0.0f;
                stateProgress = clampf(stateTime_ / std::max(0.01f, skidDur), 0.0f, 1.0f);
                squashY = lerpf(0.84f, 1.0f, stateProgress);
                if (stateTime_ >= 0.09f / k && (stateTime_ >= skidDur || align > 0.10f || vHat < 0.25f)) {
                    if (dist > profile_.runTriggerDist * sCur) enterState(ChaseState::AccelerateRun);
                    else if (dist > profile_.stopDist * 2.0f * sCur) enterState(ChaseState::Walk);
                    else enterState(ChaseState::Idle);
                }
                break;
            }
            case ChaseState::PouncePrep: {
                stateProgress = clampf(stateTime_ / std::max(0.01f, pouncePrepDur), 0.0f, 1.0f);
                squashY = lerpf(1.0f, 0.76f, std::sin(stateProgress * kPi * 0.5f));
                if (stateTime_ >= pouncePrepDur) {
                    Vec2 rawGoal = target;
                    if (!in.hasOverrideTarget) {
                        if (cursorStillTimer_ >= restSettleSec) {
                            rawGoal = restTarget;
                            homeBlend_ = std::max(homeBlend_, 0.85f);
                        } else {
                            Vec2 lead = clampLen(cursorVelSmooth_ * 0.07f, 100.0f * sCur);
                            rawGoal = pushOutsideFocusZone(target + lead, in.cursorPos, in.monitorRect, sCur,
                                                           focusScale, (target.x >= in.cursorPos.x) ? 1.0f : -1.0f);
                        }
                    }
                    Vec2 toLead = rawGoal - pos_;
                    float distToLead = length2(toLead);
                    Vec2 dir = (distToLead > 1e-4f) ? (toLead / distToLead) : lastMoveDir_;
                    bool homingLeap = (!in.hasOverrideTarget && cursorStillTimer_ >= restSettleSec);
                    float maxLeap = profile_.pounceMaxDist * (homingLeap ? 1.25f : 1.0f) * sEff;
                    float leapDist = std::min(distToLead, maxLeap);

                    pounceStart_ = pos_;
                    pounceStartVel_ = clampLen(vel_, pounceMaxSp * 0.92f);
                    pounceEnd_ = clampToMonitor(pos_ + dir * leapDist, in.monitorRect, sCur);
                    if (!in.hasOverrideTarget) {
                        pounceEnd_ = pushOutsideFocusZone(pounceEnd_, in.cursorPos, in.monitorRect, sCur,
                                                          focusScale, (pounceEnd_.x >= in.cursorPos.x) ? 1.0f : -1.0f);
                    }
                    pounceActualDist_ = length2(pounceEnd_ - pounceStart_);
                    if (pounceActualDist_ < 50.0f * sCur) {
                        enterState(ChaseState::Walk);
                    } else {
                        // Compute zero-slope-at-endpoints curved detour offset if chord clips focus ellipse.
                        pounceArcOffset_ = {};
                        if (!in.hasOverrideTarget) {
                            Vec2 a{(pounceStart_.x - in.cursorPos.x) / rx,
                                   (pounceStart_.y + profile_.bodyCenterOffsetY * sCur - in.cursorPos.y) / ry};
                            Vec2 b{(pounceEnd_.x - in.cursorPos.x) / rx,
                                   (pounceEnd_.y + profile_.bodyCenterOffsetY * sCur - in.cursorPos.y) / ry};
                            Vec2 ab = b - a;
                            float lenAB = length2(ab);
                            if (lenAB > 0.1f) {
                                float tSeg = clampf(-(a.x * ab.x + a.y * ab.y) / (lenAB * lenAB), 0.0f, 1.0f);
                                Vec2 cSeg = a + ab * tSeg;
                                if (length2(cSeg) < focusScale * 1.15f) {
                                    Vec2 pDir = ab / lenAB;
                                    Vec2 perpPos{-pDir.y, pDir.x};
                                    float dDot = perpPos.x * cSeg.x + perpPos.y * cSeg.y;
                                    float side = (std::abs(dDot) > 0.06f) ? ((dDot >= 0.0f) ? 1.0f : -1.0f)
                                                                          : ((perpPos.y >= 0.0f) ? 1.0f : -1.0f);
                                    Vec2 midWant = Vec2{-pDir.y * side, pDir.x * side} * (focusScale * 1.28f);
                                    Vec2 chordMid = (a + b) * 0.5f;
                                    Vec2 offNorm = clampLen(midWant - chordMid, std::max(1.8f, lenAB * 1.15f));
                                    pounceArcOffset_ = clampLen({offNorm.x * rx, offNorm.y * ry},
                                                                std::min(115.0f * sCur, pounceActualDist_ * 0.35f));
                                    avoidSide_ = side;
                                    pounceActualDist_ = std::min(profile_.pounceMaxDist * 1.55f * sEff,
                                                                 pounceActualDist_ + length2(pounceArcOffset_) * 0.9f);
                                }
                            }
                        }
                        Vec2 landDir = pounceEnd_ - pounceStart_;
                        float lLen = length2(landDir);
                        landDir = (lLen > 1e-4f) ? (landDir / lLen) : dir;
                        float landFrac = (cursorStillTimer_ >= restSettleSec && !in.hasOverrideTarget) ? 0.14f : 0.46f;
                        float landSp = clampf(length2(pounceStartVel_) * landFrac, 30.0f * k * sEff,
                                              (landFrac < 0.25f ? 105.0f : 420.0f) * k * sEff);
                        pounceEndVel_ = landDir * landSp;
                        pounceBaseEnd_ = pounceEnd_;
                        float avgSp = std::max(450.0f * k * sEff, 0.5f * (length2(pounceStartVel_) + length2(pounceEndVel_)));
                        float arcDur = std::sqrt(20.0f * length2(pounceArcOffset_) / std::max(1.0f, 3600.0f * k2 * sEff));
                        float maxDur = (length2(pounceArcOffset_) > 1.0f)
                            ? std::max(pounceAirMaxDur, std::min(0.42f / k, arcDur))
                            : pounceAirMaxDur;
                        pounceAirDur_ = clampf(std::max(pounceActualDist_ / avgSp, arcDur),
                                               pounceAirMinDur, maxDur);
                        pounceUsedInChase_ = true;
                        enterState(ChaseState::PounceAir);
                        justLaunchedAir = true;
                    }
                }
                break;
            }
            case ChaseState::PounceLand: {
                runTimer_ = 0.0f;
                runDistAccum_ = 0.0f;
                stateProgress = clampf(stateTime_ / std::max(0.01f, pounceLandDur), 0.0f, 1.0f);
                float dip = (profile_.pounceArcHeight >= 60.0f) ? 0.64f : 0.76f;
                squashY = lerpf(dip, 1.0f, smoothstep(0.0f, 1.0f, stateProgress));
                if (stateTime_ >= pounceLandDur) {
                    pounceCooldownTimer_ = pounceCooldown;
                    if (dist > profile_.runTriggerDist * sResp) enterState(ChaseState::AccelerateRun);
                    else if (dist > profile_.stopDist * 2.0f * sResp) enterState(ChaseState::Walk);
                    else enterState(ChaseState::Idle);
                }
                break;
            }
            case ChaseState::PounceAir:
                break;
            }
        }

        // Smooth gait weight & velocity-clamped stride integration (fixes 17-36 Hz strobing!).
        float curSpeed = length2(vel_);
        float targetGait = 0.0f;
        if (state_ == ChaseState::AccelerateRun) targetGait = clampf(curSpeed / std::max(1.0f, walkMax * 1.6f), 0.55f, 1.0f);
        else if (state_ == ChaseState::Walk) targetGait = clampf(curSpeed / std::max(1.0f, walkMax), 0.20f, 0.58f);
        else if (state_ == ChaseState::PounceAir) targetGait = 1.0f;
        else if (state_ == ChaseState::PouncePrep || state_ == ChaseState::PounceLand) targetGait = 0.50f;
        exactCriticallyDampedScalar(gaitWeight_, gaitVel_, targetGait, 13.0f * k, dt);
        gaitWeight_ = clampf(gaitWeight_, 0.0f, 1.0f);

        if (state_ == ChaseState::Walk || state_ == ChaseState::AccelerateRun || gaitWeight_ > 0.14f) {
            float strideHz = clampf(curSpeed / std::max(24.0f, profile_.strideLength * sEff),
                                    minStrideHzEff, maxStrideHzEff);
            if (curSpeed < 30.0f * k * sEff) strideHz *= (curSpeed / (30.0f * k * sEff));
            stridePhase_ = std::fmod(stridePhase_ + strideHz * kTau * dt, kTau * 100.0f);
        }

        // Closed-form yaw spring (stable across 30-240Hz!).
        Vec2 finalToTarget = target - pos_;
        float finalDist = length2(finalToTarget);
        bool useVelocityAim = (state_ == ChaseState::Walk ||
                               state_ == ChaseState::AccelerateRun ||
                               state_ == ChaseState::PounceAir) && curSpeed > 22.0f * k * sEff;
        bool useTargetAim = (state_ == ChaseState::PouncePrep || state_ == ChaseState::SkidTurn) && finalDist > 4.0f;

        if (useVelocityAim) {
            float desiredYaw = std::atan2(vel_.x, vel_.y / kRigSE);
            steerYawExact(desiredYaw, omegaYawEff, dt);
        } else if (useTargetAim) {
            float desiredYaw = std::atan2(finalToTarget.x, finalToTarget.y / kRigSE);
            steerYawExact(desiredYaw, (state_ == ChaseState::SkidTurn) ? (omegaYawEff * 1.4f) : (omegaYawEff * 1.2f), dt);
        } else if (state_ == ChaseState::Idle && atHome) {
            steerYawExact(profile_.restYaw3D, 7.5f * k, dt);
        } else if (finalDist > 12.0f * sCur && !atHome) {
            float desiredYaw = std::atan2(finalToTarget.x, finalToTarget.y / kRigSE);
            steerYawExact(desiredYaw, 9.0f * k, dt);
        } else {
            yawVel3D_ *= std::exp(-12.0f * k * dt);
        }

        // Legacy continuous facingX_ (for Cat/Toothless 3D rigs) + deadband-hysteretic facingDirSmooth_ (for sprites).
        float desiredFacingX = facingX_;
        if ((state_ == ChaseState::PouncePrep || state_ == ChaseState::SkidTurn) && std::abs(finalToTarget.x) > 4.0f) {
            desiredFacingX = clampf(finalToTarget.x / (42.0f * sCur), -1.0f, 1.0f);
        } else if (std::abs(vel_.x) > 35.0f * k * sEff) {
            desiredFacingX = (vel_.x >= 0.0f) ? 1.0f : -1.0f;
        } else if (state_ == ChaseState::Idle && atHome) {
            desiredFacingX = clampf((in.cursorPos.x - pos_.x) / (80.0f * sCur), -0.6f, 0.6f);
        }
        facingX_ = lerpf(facingX_, desiredFacingX, expSmoothing(14.0f * k, dt));

        float flipDb = profile_.facingFlipDeadband * k * sEff;
        if (facingFlipCooldown_ <= 0.0f &&
            std::abs(vel_.x) > flipDb &&
            std::abs(vel_.x) > 0.35f * std::abs(vel_.y)) {
            int wantDir = (vel_.x >= 0.0f) ? 1 : -1;
            if (wantDir != facingDirTarget_) {
                facingDirTarget_ = wantDir;
                facingFlipCooldown_ = 0.10f / k;
            }
        } else if (state_ == ChaseState::Idle && atHome && facingFlipCooldown_ <= 0.0f) {
            float dxCur = in.cursorPos.x - pos_.x;
            if (std::abs(dxCur) > 36.0f * sCur) {
                int wantDir = (dxCur >= 0.0f) ? 1 : -1;
                if (wantDir != facingDirTarget_) {
                    facingDirTarget_ = wantDir;
                    facingFlipCooldown_ = 0.18f / k;
                }
            }
        }
        exactCriticallyDampedScalar(facingDirSmooth_, facingDirVel_, static_cast<float>(facingDirTarget_), 16.0f * k, dt);
        facingDirSmooth_ = clampf(facingDirSmooth_, -1.0f, 1.0f);

        float desiredLean = 0.0f;
        if (state_ == ChaseState::SkidTurn) {
            desiredLean = -0.85f * (vel_.x >= 0.0f ? 1.0f : -1.0f);
        } else if (state_ == ChaseState::PounceAir) {
            desiredLean = clampf(vel_.x / std::max(1.0f, pounceMaxSp), -1.0f, 1.0f) * 0.45f;
        } else if (state_ == ChaseState::Walk || state_ == ChaseState::AccelerateRun) {
            desiredLean = clampf(vel_.x / std::max(1.0f, runMax), -1.0f, 1.0f) * 0.25f;
        }
        bodyLean_ = lerpf(bodyLean_, desiredLean, expSmoothing(13.0f * k, dt));
    }

    float speed = length2(vel_);
    float speedNorm = clampf(speed / std::max(1.0f, runMax), 0.0f, 1.8f);
    float strideBounce = 0.5f * (1.0f - std::cos(stridePhase_)) * gaitWeight_;
    bool settled = (state_ == ChaseState::Idle &&
                    speed < 3.0f * k * sEff &&
                    length2(accel_) < 18.0f * k2 * sEff &&
                    gaitWeight_ < 0.015f &&
                    std::abs(facingDirSmooth_ - static_cast<float>(facingDirTarget_)) < 0.02f);

    out_.state = state_;
    out_.position = pos_;
    out_.velocity = vel_;
    out_.acceleration = accel_;
    out_.speed = speed;
    out_.speedNorm = speedNorm;
    out_.airHeight = airHeight_;
    out_.stateTime = stateTime_;
    out_.stateProgress = stateProgress;
    out_.stridePhase = stridePhase_;
    out_.strideBounce = strideBounce;
    out_.gaitWeight = gaitWeight_;
    out_.facingYaw3D = facingYaw3D_;
    out_.yawVel3D = yawVel3D_;
    out_.facingX = facingX_;
    out_.facingDirSmooth = facingDirSmooth_;
    out_.bodyLean = bodyLean_;
    out_.squashY = squashY;
    out_.shadowScale = shadowScale;
    out_.shadowAlpha = shadowAlpha;
    out_.homeBlend = homeBlend_;
    out_.subpixelOffset = {pos_.x - std::floor(pos_.x), pos_.y - std::floor(pos_.y)};
    out_.atHome = atHome;
    out_.settled = settled;
    out_.justStartedPounce = justStartedPounce;
    out_.justLaunchedAir = justLaunchedAir;
    out_.justLanded = justLanded;
    out_.justSkidded = justSkidded;
    out_.desiredTarget = target;
    out_.moveDir = lastMoveDir_;
    return out_;
}

} // namespace ac
