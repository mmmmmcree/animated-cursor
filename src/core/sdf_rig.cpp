#include "sdf_rig.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace ac {

namespace {

constexpr float kSdfMargin = 7.0f;
constexpr float kSdfFar = 30.0f;
constexpr float kShX = 0.34f;
constexpr float kShZ = 0.13f;
constexpr float kShH = 34.0f;

float hashNoise(float v) {
    float s = std::sin(v * 127.1f + 3.7f) * 43758.5453f;
    return (s - std::floor(s)) * 2.0f - 1.0f;
}

void fillTaperedInkLine(Canvas2D& canvas, const std::vector<Vec2>& pts,
                        const std::vector<float>& widths, ColorF color) {
    if (pts.size() < 2 || pts.size() != widths.size()) return;
    size_t n = pts.size();
    std::vector<Vec2> sideA(n), sideB(n);
    for (size_t i = 0; i < n; ++i) {
        Vec2 prev = pts[i > 0 ? i - 1 : 0];
        Vec2 next = pts[i + 1 < n ? i + 1 : n - 1];
        Vec2 d = next - prev;
        float l = std::max(1.0f, length2(d));
        float hw = widths[i] * 0.5f;
        Vec2 perp{-d.y / l * hw, d.x / l * hw};
        sideA[i] = pts[i] + perp;
        sideB[i] = pts[i] - perp;
    }
    Path2D p;
    p.moveTo(sideA[0]);
    for (size_t i = 1; i < n; ++i) p.lineTo(sideA[i]);
    for (int i = static_cast<int>(n) - 1; i >= 0; --i) p.lineTo(sideB[static_cast<size_t>(i)]);
    p.closePath();
    p.addCircle(pts.front(), widths.front() * 0.5f, 10);
    p.addCircle(pts.back(), widths.back() * 0.5f, 10);
    canvas.fillPath(p, color);
}

struct StrokeGlyph {
    float advance = 0.0f;
    struct Poly {
        std::vector<Vec2> pts;
    };
    std::vector<Poly> strokes;
};

StrokeGlyph lookupGlyph(char ch) {
    switch (ch) {
    case 'M': return {10.6f, {{{{0.2f, 10.3f}, {0.9f, 0.1f}, {4.7f, 6.6f}, {8.5f, -0.3f}, {9.5f, 10.0f}}}}};
    case 'E': return {6.6f, {{{{6.3f, 0.2f}, {0.5f, 0.0f}, {0.0f, 9.8f}, {6.6f, 10.1f}}}, {{{-0.3f, 5.1f}, {5.3f, 4.6f}}}}};
    case 'F': return {6.4f, {{{{6.1f, 0.2f}, {0.5f, 0.0f}, {0.1f, 10.1f}}}, {{{-0.2f, 5.1f}, {5.0f, 4.7f}}}}};
    case 'O': return {9.4f, {{{{5.4f, -0.2f}, {1.5f, 0.9f}, {-0.1f, 5.2f}, {1.8f, 9.4f}, {5.2f, 10.1f}, {8.8f, 8.0f}, {9.3f, 4.0f}, {7.3f, 0.6f}, {4.0f, 0.1f}}}}};
    case 'W': return {12.0f, {{{{0.0f, -0.2f}, {2.8f, 10.1f}, {6.0f, 2.6f}, {8.9f, 9.8f}, {12.1f, -0.6f}}}}};
    case '!': return {1.2f, {{{{0.9f, -0.9f}, {0.4f, 6.3f}}}, {{{0.1f, 9.7f}, {0.4f, 10.0f}}}}};
    case 'A': return {8.6f, {{{{-0.2f, 10.2f}, {4.4f, -0.3f}, {8.7f, 9.9f}}}, {{{1.9f, 6.7f}, {6.9f, 6.3f}}}}};
    case 'K': return {7.4f, {{{{0.4f, -0.3f}, {0.2f, 10.2f}}}, {{{7.0f, -0.2f}, {0.6f, 5.6f}}}, {{{2.5f, 4.2f}, {7.6f, 10.2f}}}}};
    case 'U': return {8.4f, {{{{0.1f, -0.2f}, {0.0f, 4.2f}, {0.5f, 7.6f}, {1.9f, 9.6f}, {4.1f, 10.2f}, {6.3f, 9.6f}, {7.8f, 7.5f}, {8.2f, 4.0f}, {8.3f, -0.4f}}}}};
    case 'H': return {8.2f, {{{{0.3f, -0.3f}, {0.1f, 10.2f}}}, {{{8.0f, -0.2f}, {8.1f, 10.0f}}}, {{{0.2f, 5.2f}, {8.0f, 4.8f}}}}};
    case 'R': return {7.0f, {{{{0.3f, 10.3f}, {0.2f, 0.1f}}}, {{{-0.3f, 0.3f}, {4.4f, -0.2f}, {6.4f, 2.4f}, {4.2f, 5.1f}, {0.4f, 5.5f}}}, {{{2.9f, 5.4f}, {7.1f, 10.2f}}}}};
    case 'G': return {8.8f, {{{{7.6f, 1.8f}, {5.0f, 0.0f}, {1.6f, 1.2f}, {0.1f, 5.2f}, {1.8f, 9.3f}, {5.5f, 10.1f}, {8.0f, 7.6f}, {7.9f, 5.2f}, {4.8f, 5.2f}}}}};
    case 'P': return {7.0f, {{{{0.4f, 10.3f}, {0.2f, 0.0f}}}, {{{0.1f, 0.2f}, {4.4f, -0.1f}, {6.6f, 1.2f}, {6.8f, 3.4f}, {5.2f, 5.2f}, {0.4f, 5.8f}}}}};
    case 'Y': return {7.8f, {{{{0.1f, -0.2f}, {3.9f, 5.0f}, {7.7f, -0.2f}}}, {{{3.9f, 5.0f}, {3.8f, 10.3f}}}}};
    case 'S': return {7.0f, {{{{6.9f, 1.6f}, {5.4f, 0.1f}, {2.6f, -0.1f}, {0.5f, 1.7f}, {1.1f, 3.9f}, {3.6f, 5.0f}, {6.1f, 6.3f}, {6.6f, 8.3f}, {4.7f, 10.0f}, {2.0f, 10.0f}, {-0.2f, 8.3f}}}}};
    case 'N': return {8.2f, {{{{0.3f, 10.2f}, {0.4f, 0.0f}, {7.8f, 10.0f}, {7.9f, 0.0f}}}}};
    default:  return {4.0f, {}};
    }
}

} // namespace

// ---------- 2-Bone Analytical 3D IK ----------

IK2BoneResult solve2BoneIK(const Vec3& hip, const Vec3& target, float l1, float l2, const Vec3& pole) {
    Vec3 diff = target - hip;
    float dist = len3(diff);
    float maxReach = (l1 + l2) * 0.985f;
    Vec3 paw = target;
    if (dist > maxReach) {
        float stretch = std::min(dist / maxReach, 1.7f);
        l1 *= stretch;
        l2 *= stretch;
        if (dist > maxReach * 1.7f) {
            paw = hip + diff * (maxReach * 1.7f / dist);
            diff = paw - hip;
            dist = maxReach * 1.7f;
        }
    }
    Vec3 dir = norm3(diff, {0.0f, -1.0f, 0.0f});
    float c = std::max(dist, std::abs(l1 - l2) + 0.5f);
    Vec3 bend = pole - dir * dot3(pole, dir);
    if (len3(bend) < 0.05f) {
        bend = Vec3{0.0f, 1.0f, 0.0f} - dir * dir.y;
    }
    bend = norm3(bend, {0.0f, 1.0f, 0.0f});
    float along = clampf((l1 * l1 - l2 * l2 + c * c) / (2.0f * c), -l1, l1);
    float perp = std::sqrt(std::max(0.0f, l1 * l1 - along * along));
    Vec3 knee = hip + dir * along + bend * perp;
    return {knee, paw};
}

// ---------- SdfRigEngine ----------

void SdfRigEngine::clear() {
    if (!dirsInit_) {
        for (int i = 0; i < kDirs; ++i) {
            float a = static_cast<float>(i) / static_cast<float>(kDirs) * kTau;
            cosD_[i] = std::cos(a);
            sinD_[i] = std::sin(a);
        }
        dirsInit_ = true;
    }
    count_ = 0;
    groups_.clear();
    partUsed_.fill(false);
}

int SdfRigEngine::addCovEllipsoid(uint8_t part, const Vec3& pos,
                                  float cxx, float cxy, float cxz, float cyy, float cyz, float czz,
                                  float floorY, bool hasFloor) {
    if (count_ >= kMaxAtoms) return kMaxAtoms - 1;
    int a = count_++;
    if (hasFloor) {
        float ry = std::sqrt(std::max(1e-6f, cyy));
        float dist = pos.y - floorY;
        if (dist < ry) {
            float u = std::max(0.3f, dist / ry);
            float m = std::pow(u, -0.22f);
            cxy *= u * m;
            cyz *= u * m;
            cyy *= u * u;
            cxx *= m * m;
            cxz *= m * m;
            czz *= m * m;
        }
    }

    part_[a] = part;
    worldY_[a] = pos.y;
    sx_[a] = pos.x;
    sy_[a] = pos.z * kRigSE - pos.y * kRigCE;
    sz_[a] = pos.z * kRigCE + pos.y * kRigSE;

    float exx = cxx;
    float exy = cxz * kRigSE - cxy * kRigCE;
    float eyy = czz * kRigSE * kRigSE - 2.0f * cyz * kRigSE * kRigCE + cyy * kRigCE * kRigCE;
    float tx = cxz * kRigCE + cxy * kRigSE;
    float ty = czz * kRigSE * kRigCE + cyz * (kRigCE * kRigCE - kRigSE * kRigSE) - cyy * kRigSE * kRigCE;
    float tz = czz * kRigCE * kRigCE + 2.0f * cyz * kRigSE * kRigCE + cyy * kRigSE * kRigSE;

    eXX_[a] = exx;
    eXY_[a] = exy;
    eYY_[a] = eyy;
    tX_[a] = tx;
    tY_[a] = ty;

    float det = std::max(exx * eyy - exy * exy, 1e-6f);
    iXX_[a] = eyy / det;
    iXY_[a] = -exy / det;
    iYY_[a] = exx / det;
    dKX_[a] = iXX_[a] * tx + iXY_[a] * ty;
    dKY_[a] = iXY_[a] * tx + iYY_[a] * ty;
    dC_[a] = std::max(0.0f, tz - (dKX_[a] * tx + dKY_[a] * ty));
    sumR_[a] = exx + eyy;
    radAvg_[a] = std::sqrt(std::max(0.0f, sumR_[a] * 0.5f));
    maxR2_[a] = std::max(exx, eyy) + std::abs(exy) + 0.01f;

    float shFade = std::exp(-std::max(0.0f, pos.y) / kShH);
    float kx = kShX * shFade;
    float kz = kShZ * shFade;
    float lift = kShH * (1.0f - shFade);
    shX_[a] = pos.x + kShX * lift;
    shZ_[a] = pos.z + kShZ * lift;
    shXX_[a] = cxx + 2.0f * kx * cxy + kx * kx * cyy;
    shXZ_[a] = cxz + kx * cyz + kz * cxy + kx * kz * cyy;
    shZZ_[a] = czz + 2.0f * kz * cyz + kz * kz * cyy;
    float mid = (shXX_[a] + shZZ_[a]) * 0.5f;
    float disc = std::hypot((shXX_[a] - shZZ_[a]) * 0.5f, shXZ_[a]);
    shRad_[a] = std::sqrt(std::max(0.0f, part >= kPartEarL ? (mid + disc) : (mid - disc)));
    return a;
}

int SdfRigEngine::addSphere(uint8_t part, const Vec3& pos, float r, float floorY, bool hasFloor) {
    float r2 = r * r;
    return addCovEllipsoid(part, pos, r2, 0.0f, 0.0f, r2, 0.0f, r2, floorY, hasFloor);
}

int SdfRigEngine::addEllipsoid(uint8_t part, const Vec3& pos,
                               const Vec3& axX, const Vec3& axY, const Vec3& axZ,
                               float rx, float ry, float rz,
                               float floorY, bool hasFloor) {
    float x2 = rx * rx, y2 = ry * ry, z2 = rz * rz;
    float cxx = axX.x * axX.x * x2 + axY.x * axY.x * y2 + axZ.x * axZ.x * z2;
    float cxy = axX.x * axX.y * x2 + axY.x * axY.y * y2 + axZ.x * axZ.y * z2;
    float cxz = axX.x * axX.z * x2 + axY.x * axY.z * y2 + axZ.x * axZ.z * z2;
    float cyy = axX.y * axX.y * x2 + axY.y * axY.y * y2 + axZ.y * axZ.y * z2;
    float cyz = axX.y * axX.z * x2 + axY.y * axY.z * y2 + axZ.y * axZ.z * z2;
    float czz = axX.z * axX.z * x2 + axY.z * axY.z * y2 + axZ.z * axZ.z * z2;
    return addCovEllipsoid(part, pos, cxx, cxy, cxz, cyy, cyz, czz, floorY, hasFloor);
}

void SdfRigEngine::addPartGroup(uint8_t part, int first, int last, int rimMode, float blendK) {
    if (part >= kPartCount || first < 0 || last < first || last >= count_) return;
    groups_.push_back({part, first, last, rimMode, blendK});
}

void SdfRigEngine::computeSupport(int dirStep) {
    size_t need = static_cast<size_t>(count_) * kDirs;
    if (supX_.size() < need) {
        supX_.resize(need);
        supY_.resize(need);
        supD_.resize(need);
        supSh_.resize(need);
    }
    for (int a = 0; a < count_; ++a) {
        float ex = eXX_[a], exy = eXY_[a], ey = eYY_[a];
        float gx = sx_[a], gy = sy_[a];
        size_t base = static_cast<size_t>(a) * kDirs;
        for (int d = 0; d < kDirs; d += dirStep) {
            float c = cosD_[d], s = sinD_[d];
            float hx = ex * c + exy * s;
            float hy = exy * c + ey * s;
            float t = std::sqrt(std::max(1e-8f, hx * c + hy * s));
            supX_[base + d] = gx + hx / t;
            supY_[base + d] = gy + hy / t;
            supD_[base + d] = gx * c + gy * s + t;
        }
    }
}

void SdfRigEngine::initGrid(float scale) {
    float minX = 1e9f, minY = 1e9f, maxX = -1e9f, maxY = -1e9f;
    for (int a = 0; a < count_; ++a) {
        float rx = std::sqrt(std::max(0.0f, eXX_[a]));
        float ry = std::sqrt(std::max(0.0f, eYY_[a]));
        minX = std::min(minX, sx_[a] - rx);
        maxX = std::max(maxX, sx_[a] + rx);
        minY = std::min(minY, sy_[a] - ry);
        maxY = std::max(maxY, sy_[a] + ry);
    }
    // Cell size balances silhouette precision and real-time 120 FPS performance.
    cellSize_ = (scale > 2.6f) ? 0.65f : clampf(3.2f / std::max(0.4f, scale), 1.0f, 1.35f);
    originX_ = std::floor((minX - kSdfMargin) / cellSize_) * cellSize_;
    originY_ = std::floor((minY - kSdfMargin) / cellSize_) * cellSize_;
    gridW_ = std::max(4, static_cast<int>(std::ceil((maxX + kSdfMargin - originX_) / cellSize_)) + 1);
    gridH_ = std::max(4, static_cast<int>(std::ceil((maxY + kSdfMargin - originY_) / cellSize_)) + 1);

    size_t sz = static_cast<size_t>(gridW_) * gridH_;
    for (uint8_t p = 0; p < kPartCount; ++p) {
        if (parts_[p].size() < sz) parts_[p].resize(sz);
        partUsed_[p] = false;
    }
    if (combined_.size() < sz) combined_.resize(sz);
    if (combinedRaw_.size() < sz) combinedRaw_.resize(sz);
    if (smoothTmp_.size() < sz) smoothTmp_.resize(sz);
    if (msNext_.size() < sz * 2) msNext_.resize(sz * 2);
}

void SdfRigEngine::capsuleMinTo(std::vector<float>& field, int a, int b, int dirStep, float smoothK, float shrink) {
    size_t baseA = static_cast<size_t>(a) * kDirs;
    size_t baseB = static_cast<size_t>(b) * kDirs;
    for (int d = 0; d < kDirs; d += dirStep) {
        supSh_[d] = std::max(supD_[baseA + d], supD_[baseB + d]) - shrink;
    }
    constexpr int kOct = kDirs / 8;
    int gx0 = std::max(0, static_cast<int>(std::floor((-supSh_[kDirs / 2] - kSdfMargin - originX_) / cellSize_)));
    int gx1 = std::min(gridW_ - 1, static_cast<int>(std::ceil((supSh_[0] + kSdfMargin - originX_) / cellSize_)));
    int gy0 = std::max(0, static_cast<int>(std::floor((-supSh_[kDirs * 3 / 4] - kSdfMargin - originY_) / cellSize_)));
    int gy1 = std::min(gridH_ - 1, static_cast<int>(std::ceil((supSh_[kDirs / 4] + kSdfMargin - originY_) / cellSize_)));
    if (gx0 > gx1 || gy0 > gy1) return;

    float d0 = supSh_[0], d1 = supSh_[kOct], d2 = supSh_[2 * kOct], d3 = supSh_[3 * kOct];
    float d4 = supSh_[4 * kOct], d5 = supSh_[5 * kOct], d6 = supSh_[6 * kOct], d7 = supSh_[7 * kOct];

    float midX = (sx_[a] + sx_[b]) * 0.5f;
    float midY = (sy_[a] + sy_[b]) * 0.5f;
    float boundR = std::max(
        std::sqrt(std::max(0.0f, std::max(eXX_[a], eYY_[a]) + std::abs(eXY_[a]))),
        std::sqrt(std::max(0.0f, std::max(eXX_[b], eYY_[b]) + std::abs(eXY_[b])))) +
        std::hypot(sx_[a] - sx_[b], sy_[a] - sy_[b]) * 0.5f - shrink;

    constexpr float kInvSqrt2 = 0.7071067811865475244f;
    for (int gy = gy0; gy <= gy1; ++gy) {
        float y = originY_ + static_cast<float>(gy) * cellSize_;
        float dy2 = (y - midY) * (y - midY);
        size_t row = static_cast<size_t>(gy) * gridW_;
        for (int gx = gx0; gx <= gx1; ++gx) {
            size_t idx = row + gx;
            float cur = field[idx];
            if (cur < -7.0f) continue;
            float x = originX_ + static_cast<float>(gx) * cellSize_;
            float limit = boundR + std::min(cur + smoothK, kSdfMargin);
            if (limit < 0.0f || (x - midX) * (x - midX) + dy2 > limit * limit) continue;

            float diag1 = (x + y) * kInvSqrt2;
            float diag2 = (y - x) * kInvSqrt2;
            float best = x - d0;
            int bestD = 0;
            float cand;
            if ((cand = diag1 - d1) > best) { best = cand; bestD = kOct; }
            if ((cand = y - d2) > best) { best = cand; bestD = 2 * kOct; }
            if ((cand = diag2 - d3) > best) { best = cand; bestD = 3 * kOct; }
            if ((cand = -x - d4) > best) { best = cand; bestD = 4 * kOct; }
            if ((cand = -diag1 - d5) > best) { best = cand; bestD = 5 * kOct; }
            if ((cand = -y - d6) > best) { best = cand; bestD = 6 * kOct; }
            if ((cand = -diag2 - d7) > best) { best = cand; bestD = 7 * kOct; }
            if (best > cur + smoothK || best > kSdfMargin) continue;

            int nNext = bestD + dirStep;
            if (nNext >= kDirs) nNext -= kDirs;
            int nPrev = bestD - dirStep;
            if (nPrev < 0) nPrev += kDirs;

            float vNext = x * cosD_[nNext] + y * sinD_[nNext] - supSh_[nNext];
            float vPrev = x * cosD_[nPrev] + y * sinD_[nPrev] - supSh_[nPrev];
            if (vNext > best) {
                while (vNext > best) {
                    vPrev = best;
                    best = vNext;
                    bestD = nNext;
                    nNext += dirStep;
                    if (nNext >= kDirs) nNext -= kDirs;
                    vNext = x * cosD_[nNext] + y * sinD_[nNext] - supSh_[nNext];
                }
            } else {
                while (vPrev > best) {
                    vNext = best;
                    best = vPrev;
                    bestD = nPrev;
                    nPrev -= dirStep;
                    if (nPrev < 0) nPrev += kDirs;
                    vPrev = x * cosD_[nPrev] + y * sinD_[nPrev] - supSh_[nPrev];
                }
            }
            float curv = 2.0f * best - vPrev - vNext;
            if (curv > 1e-6f) {
                best += (vNext - vPrev) * (vNext - vPrev) / (8.0f * curv);
            }
            if (smoothK > 0.0f) {
                float h = std::max(0.0f, smoothK - std::abs(best - cur)) / smoothK;
                field[idx] = std::min(best, cur) - h * h * smoothK * 0.25f;
            } else if (best < cur) {
                field[idx] = best;
            }
        }
    }
}

void SdfRigEngine::boxSmooth(std::vector<float>& field, int passes, const std::array<int, 4>* bbox) {
    int x0 = bbox ? (*bbox)[0] : 0;
    int y0 = bbox ? (*bbox)[1] : 0;
    int x1 = bbox ? (*bbox)[2] : (gridW_ - 1);
    int y1 = bbox ? (*bbox)[3] : (gridH_ - 1);
    for (int pass = 0; pass < passes; ++pass) {
        for (int y = y0; y <= y1; ++y) {
            size_t row = static_cast<size_t>(y) * gridW_;
            smoothTmp_[row + x0] = field[row + x0];
            smoothTmp_[row + x1] = field[row + x1];
            for (int x = x0 + 1; x < x1; ++x) {
                smoothTmp_[row + x] = (field[row + x - 1] + 2.0f * field[row + x] + field[row + x + 1]) * 0.25f;
            }
        }
        for (int y = y0 + 1; y < y1; ++y) {
            size_t row = static_cast<size_t>(y) * gridW_;
            for (int x = x0; x <= x1; ++x) {
                field[row + x] = (smoothTmp_[row - gridW_ + x] + 2.0f * smoothTmp_[row + x] + smoothTmp_[row + gridW_ + x]) * 0.25f;
            }
        }
    }
}

std::array<int, 4> SdfRigEngine::partBBox(uint8_t part) const {
    float minX = 1e9f, minY = 1e9f, maxX = -1e9f, maxY = -1e9f;
    bool found = false;
    for (int a = 0; a < count_; ++a) {
        if (part_[a] == part || (part >= kPartEarL && part_[a] == kPartSkull)) {
            float r = radAvg_[a] * 1.5f + 4.0f;
            minX = std::min(minX, sx_[a] - r);
            maxX = std::max(maxX, sx_[a] + r);
            minY = std::min(minY, sy_[a] - r);
            maxY = std::max(maxY, sy_[a] + r);
            found = true;
        }
    }
    if (!found) return {0, 0, gridW_ - 1, gridH_ - 1};
    return {
        std::max(0, static_cast<int>(std::floor((minX - originX_) / cellSize_))),
        std::max(0, static_cast<int>(std::floor((minY - originY_) / cellSize_))),
        std::min(gridW_ - 1, static_cast<int>(std::ceil((maxX - originX_) / cellSize_))),
        std::min(gridH_ - 1, static_cast<int>(std::ceil((maxY - originY_) / cellSize_)))
    };
}

void SdfRigEngine::buildField(float scale, int dirStep, float rootY, float upFactor,
                              float pelvisY, float rootRoll, float earMelt,
                              Vec2 earTipL2D, Vec2 earTipR2D, int chestAtomIdx,
                              bool enableCrouchBlend) {
    initGrid(scale);
    size_t total = static_cast<size_t>(gridW_) * gridH_;

    for (const auto& g : groups_) {
        auto& f = parts_[g.part];
        if (!partUsed_[g.part]) {
            partUsed_[g.part] = true;
            std::fill_n(f.data(), total, kSdfFar);
        }
        if (g.blendK > 0.0f) {
            for (int u = g.first; u <= g.last; ++u) {
                capsuleMinTo(f, u, u, dirStep, g.blendK, 0.0f);
            }
            continue;
        }
        int end = std::max(g.last, g.first + 1);
        bool isLimb = (g.rimMode == 1 && g.part != kPartTail);
        for (int u = g.first; u < end; ++u) {
            int v = std::min(u + 1, g.last);
            float k = (isLimb && u == end - 1) ? 2.5f : 0.0f;
            capsuleMinTo(f, u, v, dirStep, k, 0.0f);
        }
    }

    float crouch = 0.0f;
    if (enableCrouchBlend) {
        crouch = (1.0f - smoothstep(17.0f, 24.0f, pelvisY - rootY)) *
                 (1.0f - smoothstep(0.2f, 0.6f, std::abs(rootRoll)));
        if (crouch > 0.02f) {
            struct LimbEnd { int idx; float up; };
            std::vector<LimbEnd> ends;
            for (const auto& g : groups_) {
                if (g.rimMode == 1 && g.part != kPartTail) {
                    ends.push_back({g.last, std::max(0.0f, worldY_[g.last] - rootY - 5.0f)});
                }
            }
            for (size_t i = 0; i < ends.size(); ++i) {
                for (size_t j = i + 1; j < ends.size(); ++j) {
                    float sh = 14.0f * (1.0f - crouch) + 1.2f * std::max(ends[i].up, ends[j].up);
                    capsuleMinTo(parts_[kPartBody], ends[i].idx, ends[j].idx, dirStep, 0.0f, sh);
                }
                if (i < 2 && upFactor > 0.05f && chestAtomIdx >= 0 && chestAtomIdx < count_) {
                    float sh = 14.0f * (1.0f - crouch * upFactor) + 1.2f * ends[i].up;
                    capsuleMinTo(parts_[kPartBody], chestAtomIdx, ends[i].idx, dirStep, 0.0f, sh);
                }
            }
        }
    }

    float limbBlend = 0.5f + 4.5f * (1.0f - crouch);
    auto smoothMin = [](float a, float b, float k) -> float {
        float h = k - std::abs(a - b);
        float m = std::min(a, b);
        return (h > 0.0f) ? (m - h * h / (k * 4.0f)) : m;
    };
    auto blurPasses = [&](float radius) -> int {
        return static_cast<int>(std::round(2.0f * radius * radius / (cellSize_ * cellSize_)));
    };

    for (uint8_t p = 1; p <= 4; ++p) {
        if (partUsed_[p]) {
            auto bb = partBBox(p);
            boxSmooth(parts_[p], blurPasses(1.1f), &bb);
        }
    }

    for (uint8_t p = 0; p < kPartCount; ++p) {
        if (!partUsed_[p]) {
            std::fill_n(parts_[p].data(), total, kSdfFar);
        }
    }

    const float* body = parts_[kPartBody].data();
    const float* skull = parts_[kPartSkull].data();
    const float* earL = parts_[kPartEarL].data();
    const float* earR = parts_[kPartEarR].data();
    const float* tail = parts_[kPartTail].data();
    for (size_t i = 0; i < total; ++i) {
        float e = smoothMin(body[i], skull[i], 4.0f);
        for (uint8_t p = 1; p <= 4; ++p) {
            float l = smoothMin(body[i], parts_[p][i], limbBlend);
            if (l < e) e = l;
        }
        float headEar = smoothMin(skull[i], std::min(earL[i], earR[i]), earMelt);
        combined_[i] = std::min(e, headEar);
    }

    std::copy_n(combined_.data(), total, combinedRaw_.data());
    boxSmooth(combined_, std::max(1, blurPasses(1.7f)), nullptr);

    // Keep pointed ear tips crisp without over-rounding from smoothing.
    size_t idx = 0;
    for (int gy = 0; gy < gridH_; ++gy) {
        float wy = originY_ + static_cast<float>(gy) * cellSize_;
        for (int gx = 0; gx < gridW_; ++gx, ++idx) {
            float wx = originX_ + static_cast<float>(gx) * cellSize_;
            float dl = (wx - earTipL2D.x) * (wx - earTipL2D.x) + (wy - earTipL2D.y) * (wy - earTipL2D.y);
            float dr = (wx - earTipR2D.x) * (wx - earTipR2D.x) + (wy - earTipR2D.y) * (wy - earTipR2D.y);
            float d2 = std::min(dl, dr);
            if (d2 < 144.0f) {
                combined_[idx] = lerpf(combinedRaw_[idx], combined_[idx], smoothstep(4.0f, 12.0f, std::sqrt(d2)));
            }
            combined_[idx] = smoothMin(combined_[idx], tail[idx], 5.0f);
        }
    }
    boxSmooth(combined_, 1, nullptr);
}

void SdfRigEngine::extractLoops(const std::vector<float>& field, float isoLevel, int smoothPasses,
                                std::vector<std::vector<Vec2>>& outLoops,
                                const std::array<int, 4>* bbox) const {
    outLoops.clear();
    size_t total = static_cast<size_t>(gridW_) * gridH_;
    std::fill_n(msNext_.data(), total * 2, -1);

    int x0 = bbox ? (*bbox)[0] : 0;
    int y0 = bbox ? (*bbox)[1] : 0;
    int x1 = bbox ? (*bbox)[2] : (gridW_ - 1);
    int y1 = bbox ? (*bbox)[3] : (gridH_ - 1);

    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            int h = y * gridW_ + x;
            int mask = (field[h] < isoLevel ? 1 : 0) |
                       (field[h + 1] < isoLevel ? 2 : 0) |
                       (field[h + gridW_ + 1] < isoLevel ? 4 : 0) |
                       (field[h + gridW_] < isoLevel ? 8 : 0);
            if (mask == 0 || mask == 15) continue;
            int topE = h * 2;
            int rightE = (h + 1) * 2 + 1;
            int botE = (h + gridW_) * 2;
            int leftE = h * 2 + 1;
            switch (mask) {
            case 1:  msNext_[leftE] = topE; break;
            case 2:  msNext_[topE] = rightE; break;
            case 3:  msNext_[leftE] = rightE; break;
            case 4:  msNext_[rightE] = botE; break;
            case 6:  msNext_[topE] = botE; break;
            case 7:  msNext_[leftE] = botE; break;
            case 8:  msNext_[botE] = leftE; break;
            case 9:  msNext_[botE] = topE; break;
            case 11: msNext_[botE] = rightE; break;
            case 12: msNext_[rightE] = leftE; break;
            case 13: msNext_[rightE] = topE; break;
            case 14: msNext_[topE] = leftE; break;
            case 5:  msNext_[leftE] = topE; msNext_[rightE] = botE; break;
            case 10: msNext_[topE] = rightE; msNext_[botE] = leftE; break;
            default: break;
            }
        }
    }

    int startLim = y0 * gridW_ * 2;
    int endLim = std::min(static_cast<int>(total), (y1 + 1) * gridW_) * 2;
    std::vector<Vec2> tmp;
    for (int e0 = startLim; e0 < endLim; ++e0) {
        if (msNext_[e0] < 0) continue;
        std::vector<Vec2> loop;
        int e = e0;
        while (e >= 0 && msNext_[e] >= 0) {
            int cell = e >> 1;
            int vert = e & 1;
            float vA = field[cell];
            float vB = field[vert ? (cell + gridW_) : (cell + 1)];
            float denom = vB - vA;
            float frac = (std::abs(denom) > 1e-6f) ? clampf((isoLevel - vA) / denom, 0.0f, 1.0f) : 0.5f;
            int cx = cell % gridW_;
            int cy = (cell - cx) / gridW_;
            loop.push_back({
                originX_ + (static_cast<float>(cx) + (vert ? 0.0f : frac)) * cellSize_,
                originY_ + (static_cast<float>(cy) + (vert ? frac : 0.0f)) * cellSize_
            });
            int nxt = msNext_[e];
            msNext_[e] = -1;
            e = nxt;
        }
        if (loop.size() < 6) continue;
        for (int p = 0; p < smoothPasses; ++p) {
            size_t n = loop.size();
            tmp.resize(n);
            for (size_t i = 0; i < n; ++i) {
                tmp[i] = (loop[(i + n - 1) % n] + loop[i] * 2.0f + loop[(i + 1) % n]) * 0.25f;
            }
            loop.swap(tmp);
        }
        outLoops.push_back(std::move(loop));
    }
}

void SdfRigEngine::extractContours(const std::vector<float>& field, float isoLevel,
                                   int smoothPasses, Path2D& outPath,
                                   const std::array<int, 4>* bbox) const {
    outPath.clear();
    std::vector<std::vector<Vec2>> loops;
    extractLoops(field, isoLevel, smoothPasses, loops, bbox);
    for (const auto& loop : loops) {
        size_t n = loop.size();
        if (n < 3) continue;
        outPath.moveTo((loop[n - 1] + loop[0]) * 0.5f);
        for (size_t i = 0; i < n; ++i) {
            size_t j = (i + 1) % n;
            outPath.quadTo(loop[i], (loop[i] + loop[j]) * 0.5f, 3);
        }
        outPath.closePath();
    }
}

float SdfRigEngine::depthAt(float x, float y, uint32_t excludePartMask) const {
    float best = -1e9f;
    for (int a = 0; a < count_; ++a) {
        if ((excludePartMask >> part_[a]) & 1u) continue;
        const float z = atomDepthAt(a, x, y);
        if (z > best) best = z;
    }
    return best;
}

float SdfRigEngine::atomDepthAt(int atomIdx, float x, float y) const {
    if (atomIdx < 0 || atomIdx >= count_) return -1e9f;
    const float dx = x - sx_[atomIdx];
    const float dy = y - sy_[atomIdx];
    if (dx * dx + dy * dy > maxR2_[atomIdx]) return -1e9f;
    const float u = 1.0f - (dx * dx * iXX_[atomIdx] + 2.0f * dx * dy * iXY_[atomIdx] + dy * dy * iYY_[atomIdx]);
    if (u <= 0.0f) return -1e9f;
    return sz_[atomIdx] + dKX_[atomIdx] * dx + dKY_[atomIdx] * dy + std::sqrt(u * dC_[atomIdx]);
}

void SdfRigEngine::drawShadow(Canvas2D& canvas, float shadowAlpha, float shadowScale,
                              const Vec3& rootPos, bool hiRes) const {
    float alpha = clampf(shadowAlpha, 0.0f, 1.0f) * 0.16f;
    if (alpha <= 0.002f) return;
    int layers = hiRes ? 10 : 8;
    constexpr int step = 4;

    // Precompute scaled shadow support profiles.
    size_t need = static_cast<size_t>(count_) * kDirs;
    std::vector<float> shPX(need), shPY(need), shPD(need), shPW(need);
    for (int a = 0; a < count_; ++a) {
        size_t base = static_cast<size_t>(a) * kDirs;
        float cx = rootPos.x + (shX_[a] - rootPos.x) * shadowScale;
        float cz = rootPos.z + (shZ_[a] - rootPos.z) * shadowScale;
        float xx = shXX_[a] * shadowScale * shadowScale;
        float xz = shXZ_[a] * shadowScale * shadowScale;
        float zz = shZZ_[a] * shadowScale * shadowScale;
        for (int d = 0; d < kDirs; d += step) {
            float c = cosD_[d], s = sinD_[d];
            float hx = xx * c + xz * s;
            float hz = xz * c + zz * s;
            float t = std::sqrt(std::max(1e-8f, hx * c + hz * s));
            shPX[base + d] = cx + hx / t;
            shPY[base + d] = cz + hz / t;
            shPD[base + d] = cx * c + cz * s + t;
            shPW[base + d] = t * 0.95f;
        }
    }

    float perLayerA = 1.0f - std::pow(1.0f - alpha, 1.0f / static_cast<float>(layers));
    canvas.pushTransform();
    Mat2D squashY = Mat2D::scale(1.0f, kRigSE);
    canvas.concatTransform(squashY);

    Path2D path;
    for (int l = 0; l < layers; ++l) {
        float off = lerpf(-4.5f, 4.5f, static_cast<float>(l) / static_cast<float>(layers - 1));
        path.clear();
        for (const auto& g : groups_) {
            const bool solo = (g.blendK > 0.0f);
            int pStep = solo ? 1
                        : (g.part >= kPartEarL && g.last > g.first) ? (g.last - g.first)
                        : (g.first == g.last) ? 1
                        : (g.part == kPartTail) ? 2 : 1;
            int end = solo ? (g.last + 1) : std::max(g.last, g.first + 1);
            for (int r = g.first; r < end; r += pStep) {
                int r2 = solo ? r : std::min(r + pStep, g.last);
                size_t b1 = static_cast<size_t>(r) * kDirs;
                size_t b2 = static_cast<size_t>(r2) * kDirs;
                float o1 = off * (0.55f + std::max(0.0f, worldY_[r]) / 38.0f);
                float o2 = off * (0.55f + std::max(0.0f, worldY_[r2]) / 38.0f);
                if (o1 < -shRad_[r] && o2 < -shRad_[r2]) continue;
                for (int d = 0; d < kDirs; d += step) {
                    float c = cosD_[d], s = sinD_[d];
                    float e1 = std::max(o1, -shPW[b1 + d]);
                    float e2 = std::max(o2, -shPW[b2 + d]);
                    bool use1 = (shPD[b1 + d] + e1 >= shPD[b2 + d] + e2);
                    size_t idx = (use1 ? b1 : b2) + d;
                    float ev = use1 ? e1 : e2;
                    Vec2 pt{shPX[idx] + c * ev, shPY[idx] + s * ev};
                    if (d == 0) path.moveTo(pt);
                    else path.lineTo(pt);
                }
                path.closePath();
            }
        }
        canvas.fillPath(path, ColorF{0.0f, 0.0f, 0.0f, perLayerA});
    }
    canvas.popTransform();
}

void SdfRigEngine::drawRim(Canvas2D& canvas, ColorF rimColor, float scale,
                           Vec2 earTipL2D, Vec2 earTipR2D) const {
    float maxThick = std::max(0.85f, 1.0f / std::max(0.35f, scale));
    Path2D path;
    std::vector<std::vector<Vec2>> loops;

    for (const auto& g : groups_) {
        if (g.rimMode == 0) continue;
        uint32_t excl = 1u << g.part;
        if (g.rimMode == 2) excl |= (1u << kPartEarL) | (1u << kPartEarR);
        else if (g.rimMode == 3) excl |= (1u << kPartSkull);

        float dMin = (g.rimMode == 3) ? 5.0f : (g.rimMode == 2) ? 0.8f : 0.6f;
        float dMax = (g.rimMode == 3) ? 14.0f : (g.rimMode == 2) ? 5.0f : 3.6f;
        Vec2 earTip = (g.part == kPartEarL) ? earTipL2D : earTipR2D;
        bool isEar = (g.rimMode == 3);

        auto bb = partBBox(g.part);
        extractLoops(parts_[g.part], 0.0f, 3, loops, &bb);
        for (const auto& loop : loops) {
            int n = static_cast<int>(loop.size());
            if (n < 6) continue;
            std::vector<float> str(static_cast<size_t>(n), 0.0f);
            std::vector<float> nx(static_cast<size_t>(n), 0.0f);
            std::vector<float> ny(static_cast<size_t>(n), 0.0f);
            bool any = false;

            for (int i = 0; i < n; ++i) {
                const Vec2& pPrev = loop[(i + n - 2) % n];
                const Vec2& pNext = loop[(i + 2) % n];
                float dx = pNext.x - pPrev.x;
                float dy = pNext.y - pPrev.y;
                float dl = std::max(1e-5f, std::hypot(dx, dy));
                nx[i] = dy / dl;
                ny[i] = -dx / dl;

                const Vec2& pt = loop[i];
                float zSum = 0.0f, wSum = 0.0f;
                for (int a = g.first; a <= g.last; ++a) {
                    float rx = pt.x - sx_[a];
                    float ry = pt.y - sy_[a];
                    float dist = std::hypot(rx, ry) - radAvg_[a];
                    if (dist > 12.0f) continue;
                    float w = (dist > 0.0f) ? std::exp(-dist / 1.5f) : 1.0f;
                    zSum += w * (sz_[a] + dKX_[a] * rx + dKY_[a] * ry);
                    wSum += w;
                }
                if (wSum < 1e-6f) continue;
                float zPart = zSum / wSum;
                float zOut = depthAt(pt.x + nx[i] * 0.6f, pt.y + ny[i] * 0.6f, excl);
                if (zOut > -1e8f && zOut < zPart + 0.4f) {
                    int gx = std::clamp(static_cast<int>(std::round((pt.x - originX_) / cellSize_)), 0, gridW_ - 1);
                    int gy = std::clamp(static_cast<int>(std::round((pt.y - originY_) / cellSize_)), 0, gridH_ - 1);
                    float sdfIn = -combined_[static_cast<size_t>(gy) * gridW_ + gx];
                    float s = smoothstep(dMin, dMax, zPart - zOut) * smoothstep(0.8f, 2.6f, sdfIn);
                    if (isEar) {
                        s *= (1.0f - smoothstep(7.0f, 15.0f, length2(pt - earTip)));
                    }
                    str[i] = s;
                    if (s > 0.0f) any = true;
                }
            }
            if (!any) continue;

            int win = std::max(1, static_cast<int>(std::round(2.6f / cellSize_)));
            std::vector<float> tmp(static_cast<size_t>(n));
            auto morph = [&](bool isMax) {
                for (int i = 0; i < n; ++i) {
                    float v = str[i];
                    for (int k = -win; k <= win; ++k) {
                        float cand = str[(i + k + n) % n];
                        v = isMax ? std::max(v, cand) : std::min(v, cand);
                    }
                    tmp[i] = v;
                }
                str.swap(tmp);
            };
            morph(true); morph(false); morph(false); morph(true);
            for (int pass = 0; pass < 2; ++pass) {
                for (int i = 0; i < n; ++i) {
                    float sum = 0.0f;
                    for (int k = -win; k <= win; ++k) sum += str[(i + k + n) % n];
                    tmp[i] = sum / static_cast<float>(2 * win + 1);
                }
                str.swap(tmp);
            }

            int start = 0;
            while (start < n && str[start] > 0.04f) ++start;
            if (start == n) start = 0;

            for (int i = 0; i < n; ) {
                if (str[(start + i) % n] <= 0.04f) { ++i; continue; }
                int j = i;
                float arcLen = 0.0f, peak = 0.0f;
                while (j < n && str[(start + j) % n] > 0.04f) {
                    int idx0 = (start + j) % n;
                    int idx1 = (idx0 + 1) % n;
                    arcLen += length2(loop[idx1] - loop[idx0]);
                    peak = std::max(peak, str[idx0]);
                    ++j;
                }
                if (arcLen > 9.0f && peak > 0.45f) {
                    for (int k = i; k < j; ++k) {
                        int idx0 = (start + k) % n;
                        if (k == i) path.moveTo(loop[idx0]);
                        else path.lineTo(loop[idx0]);
                    }
                    for (int k = j - 1; k >= i; --k) {
                        int idx0 = (start + k) % n;
                        float w = str[idx0] * maxThick;
                        path.lineTo({loop[idx0].x - nx[idx0] * w, loop[idx0].y - ny[idx0] * w});
                    }
                    path.closePath();
                }
                i = j;
            }
        }
    }
    if (!path.empty()) canvas.fillPath(path, rimColor);
}

// ---------- SkullDecalProjector ----------

void SkullDecalProjector::setup(const SdfRigEngine& engine, const Vec3& head,
                                const Vec3& hx, const Vec3& hy, const Vec3& hz,
                                const Vec3& radii, float headSc, float az, float el, float bias) {
    rig = &engine;
    headPos = head;
    axX = hx; axY = hy; axZ = hz;
    skullR = radii;
    headScale = headSc;
    depthBias = bias;
    occluderAtom = -1;
    occluderBias = 1.2f;

    Vec3 d{std::sin(az) * std::cos(el), std::sin(el), std::cos(az) * std::cos(el)};
    float s = 1.0f / std::sqrt((d.x / radii.x) * (d.x / radii.x) +
                               (d.y / radii.y) * (d.y / radii.y) +
                               (d.z / radii.z) * (d.z / radii.z));
    originLocal = d * s;
    Vec3 n = norm3({originLocal.x / (radii.x * radii.x),
                    originLocal.y / (radii.y * radii.y),
                    originLocal.z / (radii.z * radii.z)});
    tangentU = norm3({n.z, 0.0f, -n.x}, {1.0f, 0.0f, 0.0f});
    tangentV = cross3(n, tangentU);
}

SkullDecalPt SkullDecalProjector::map(float dx, float dy) const {
    Vec3 p = originLocal + tangentU * dx + tangentV * dy;
    float s = 1.0f / std::sqrt((p.x / skullR.x) * (p.x / skullR.x) +
                               (p.y / skullR.y) * (p.y / skullR.y) +
                               (p.z / skullR.z) * (p.z / skullR.z));
    p = p * s;
    float nx = p.x / (skullR.x * skullR.x);
    float ny = p.y / (skullR.y * skullR.y);
    float nz = p.z / (skullR.z * skullR.z);
    float nl = std::max(1e-6f, std::sqrt(nx * nx + ny * ny + nz * nz));
    float wy = axX.y * nx + axY.y * ny + axZ.y * nz;
    float wz = axX.z * nx + axY.z * ny + axZ.z * nz;
    float facing = (wy * kRigSE + wz * kRigCE) / nl / std::max(0.01f, headScale);

    Vec3 wp = headPos + axX * p.x + axY * p.y + axZ * p.z;
    ProjPt q = project22(wp);
    bool ok = (facing > 0.06f) && (rig->depthAt(q.x, q.y, 1u << kPartSkull) < q.depth + depthBias);
    if (ok && occluderAtom >= 0 && rig->atomDepthAt(occluderAtom, q.x, q.y) > q.depth + occluderBias) {
        ok = false;
    }
    return {q.x, q.y, facing, ok};
}

void drawDecalCurve(Canvas2D& canvas, const std::vector<SkullDecalPt>& pts,
                    bool closed, float width, float minWidth, ColorF color) {
    size_t n = pts.size();
    if (n < 2) return;
    float fSum = 0.0f;
    size_t okCount = 0;
    for (const auto& pt : pts) {
        if (pt.ok) { fSum += pt.facing; ++okCount; }
    }
    if (okCount < 2) return;
    float w = std::max(minWidth, width * (0.45f + 0.55f * clampf((fSum / okCount) * 1.15f, 0.0f, 1.0f)));
    Path2D path;
    if (closed && okCount == n) {
        path.moveTo({pts[0].u, pts[0].v});
        for (size_t i = 1; i < n; ++i) path.lineTo({pts[i].u, pts[i].v});
        path.closePath();
    } else {
        size_t start = 0;
        if (closed) {
            while (start < n && pts[start].ok) ++start;
            if (start == n) start = 0;
        }
        bool drawing = false;
        for (size_t i = 0; i < n; ++i) {
            const auto& pt = pts[(start + i) % n];
            if (pt.ok) {
                if (drawing) path.lineTo({pt.u, pt.v});
                else { path.moveTo({pt.u, pt.v}); drawing = true; }
            } else {
                drawing = false;
            }
        }
    }
    canvas.strokePath(path, w, color, true, true);
}

// ---------- Shared Die-Cut Sticker Comic FX ----------

void drawStickerShape(Canvas2D& canvas, const Path2D& path, ColorF fill,
                      ColorF stroke, float strokeW, float haloPad) {
    float sw = (stroke.a > 0.001f) ? strokeW : 0.0f;
    canvas.strokePath(path, sw + haloPad, stickerWhite(std::max(fill.a, stroke.a)), true, true);
    if (fill.a > 0.001f) canvas.fillPath(path, fill);
    if (stroke.a > 0.001f && strokeW > 0.0f) canvas.strokePath(path, strokeW, stroke, true, true);
}

void drawStickerZzz(Canvas2D& canvas, Vec2 head2D, float phase, float alpha, ColorF color, float scale) {
    if (alpha <= 0.01f) return;
    float p = std::fmod(std::fmod(phase, 1.0f) + 1.0f, 1.0f);
    for (int i = 0; i < 3; ++i) {
        float u = std::fmod(p + static_cast<float>(i) / 3.0f, 1.0f);
        float a = smoothstep(0.0f, 0.18f, u) * (1.0f - smoothstep(0.72f, 1.0f, u)) * alpha;
        if (a <= 0.02f) continue;
        float sz = lerpf(2.4f, 5.4f, u) * scale;
        float x = head2D.x + (17.0f + u * 17.0f + std::sin(u * 7.0f) * 2.2f) * scale;
        float y = head2D.y - (20.0f + u * 30.0f) * scale;
        float rot = -0.14f + 0.1f * std::sin(u * 6.0f);
        float sw = lerpf(1.5f, 2.2f, u) * scale;
        Path2D z;
        z.moveTo({-sz * 0.8f, -sz});
        z.lineTo({sz * 0.8f, -sz});
        z.lineTo({-sz * 0.8f, sz});
        z.lineTo({sz * 0.8f, sz});
        canvas.pushTransform();
        canvas.concatTransform(Mat2D::translate(x, y));
        canvas.concatTransform(Mat2D::rotate(rot));
        drawStickerShape(canvas, z, {0, 0, 0, 0}, color.withAlpha(a), sw, 2.6f * scale);
        canvas.popTransform();
    }
}

void drawStickerHearts(Canvas2D& canvas, Vec2 head2D, float phase, float amount, ColorF color, float scale) {
    if (amount <= 0.01f) return;
    float p = std::fmod(std::fmod(phase, 1.0f) + 1.0f, 1.0f);
    for (int i = 0; i < 3; ++i) {
        float u = std::fmod(p + static_cast<float>(i) / 3.0f, 1.0f);
        float a = smoothstep(0.0f, 0.15f, u) * (1.0f - smoothstep(0.7f, 1.0f, u)) * amount;
        if (a <= 0.02f) continue;
        float side = (i == 1) ? -1.0f : 1.0f;
        float sc = lerpf(2.6f, 4.8f, smoothstep(0.0f, 0.5f, u)) * scale;
        float x = head2D.x + side * (22.0f + 9.0f * u + 2.5f * std::sin(u * 9.0f + i)) * scale;
        float y = head2D.y - (14.0f + u * 32.0f) * scale;
        float rot = 0.16f * std::sin(u * 8.0f + i);
        Path2D h;
        h.moveTo({0.0f, 1.0f});
        h.cubicTo({-1.5f, -0.05f}, {-1.15f, -1.15f}, {-0.5f, -1.05f}, 10);
        h.cubicTo({-0.2f, -1.0f}, {0.0f, -0.75f}, {0.0f, -0.5f}, 8);
        h.cubicTo({0.0f, -0.75f}, {0.2f, -1.0f}, {0.5f, -1.05f}, 8);
        h.cubicTo({1.15f, -1.15f}, {1.5f, -0.05f}, {0.0f, 1.0f}, 10);
        h.closePath();
        canvas.pushTransform();
        canvas.concatTransform(Mat2D::translate(x, y));
        canvas.concatTransform(Mat2D::rotate(rot));
        canvas.concatTransform(Mat2D::scale(sc, sc));
        canvas.strokePath(h, 2.6f * scale / sc, stickerWhite(a), true, true);
        canvas.fillPath(h, color.withAlpha(a));
        canvas.popTransform();
    }
}

void drawStickerMusicNotes(Canvas2D& canvas, Vec2 head2D, float phase, float amount, ColorF color) {
    if (amount <= 0.01f) return;
    float p = std::fmod(std::fmod(phase, 1.0f) + 1.0f, 1.0f);
    for (int i = 0; i < 3; ++i) {
        float u = std::fmod(p + static_cast<float>(i) / 3.0f, 1.0f);
        float a = smoothstep(0.0f, 0.16f, u) * (1.0f - smoothstep(0.72f, 1.0f, u)) * amount;
        if (a <= 0.02f) continue;
        float side = (i % 2 == 0) ? 1.0f : -1.0f;
        float sz = lerpf(4.8f, 7.6f, smoothstep(0.0f, 0.45f, u));
        float x = head2D.x + side * (22.0f + 12.0f * u + 3.0f * std::sin(u * 8.0f + i));
        float y = head2D.y - 18.0f - u * 30.0f;
        Path2D n;
        n.ellipse({-sz * 0.25f, sz * 0.35f}, sz * 0.36f, sz * 0.26f, -0.35f);
        Path2D stem;
        stem.moveTo({sz * 0.08f, sz * 0.30f});
        stem.lineTo({sz * 0.08f, -sz * 0.62f});
        stem.cubicTo({sz * 0.62f, -sz * 0.48f}, {sz * 0.62f, -sz * 0.05f}, {sz * 0.32f, sz * 0.06f}, 8);
        canvas.pushTransform();
        canvas.concatTransform(Mat2D::translate(x, y));
        canvas.concatTransform(Mat2D::rotate(0.18f * std::sin(u * 6.0f + i)));
        canvas.strokePath(n, 2.8f, stickerWhite(a), true, true);
        canvas.strokePath(stem, 4.2f, stickerWhite(a), true, true);
        canvas.fillPath(n, color.withAlpha(a));
        canvas.strokePath(stem, 1.8f, color.withAlpha(a), true, true);
        canvas.popTransform();
    }
}

void drawOrbiting3DStars(Canvas2D& canvas, const Vec3& headPos3D, float phase,
                         float amount, bool frontLayer, ColorF color) {
    if (amount <= 0.01f) return;
    float p = std::fmod(std::fmod(phase, 1.0f) + 1.0f, 1.0f);
    float orbitR = 24.0f * (0.7f + 0.3f * amount);
    float y = headPos3D.y + 40.0f;
    std::array<Vec3, 5> stars;
    for (int i = 0; i < 5; ++i) {
        float ang = (static_cast<float>(i) / 5.0f + p) * kTau;
        stars[i] = {headPos3D.x + std::cos(ang) * orbitR,
                    y + 1.5f * std::sin(ang * 2.0f),
                    headPos3D.z + std::sin(ang) * orbitR};
    }
    std::sort(stars.begin(), stars.end(), [](const Vec3& a, const Vec3& b) { return a.z < b.z; });
    float alpha = clampf(amount * 1.5f, 0.0f, 1.0f);
    for (const auto& st : stars) {
        bool isFront = (st.z >= headPos3D.z);
        if (isFront != frontLayer) continue;
        ProjPt q = project22(st);
        float r = 4.1f * (0.85f + 0.15f * (st.z - headPos3D.z) / orbitR) * lerpf(0.4f, 1.0f, amount);
        Path2D starPath;
        for (int k = 0; k < 10; ++k) {
            float a = -kPi * 0.5f + static_cast<float>(k) * kPi / 5.0f;
            float rad = (k & 1) ? (r * 0.52f) : r;
            Vec2 pt{q.x + std::cos(a) * rad, q.y + std::sin(a) * rad};
            if (k == 0) starPath.moveTo(pt);
            else starPath.lineTo(pt);
        }
        starPath.closePath();
        canvas.strokePath(starPath, 2.6f, stickerWhite(alpha), true, true);
        canvas.fillPath(starPath, color.withAlpha(alpha));
    }
}

void drawPurrArcs(Canvas2D& canvas, Vec2 center2D, float spreadX, float phase,
                  float amount, ColorF color) {
    if (amount <= 0.01f) return;
    float p = std::fmod(std::fmod(phase, 1.0f) + 1.0f, 1.0f);
    for (float side : {-1.0f, 1.0f}) {
        for (int i = 0; i < 3; ++i) {
            float u = std::fmod(p * 2.0f + static_cast<float>(i) / 3.0f, 1.0f);
            float a = smoothstep(0.0f, 0.25f, u) * (1.0f - smoothstep(0.55f, 1.0f, u)) * amount;
            if (a <= 0.02f) continue;
            float rad = 29.0f + u * 11.0f;
            Vec2 c{center2D.x + side * (spreadX - 24.0f), center2D.y};
            Path2D arc;
            float a0 = (side > 0.0f) ? -0.3f : (kPi - 0.3f);
            float a1 = (side > 0.0f) ? 0.3f : (kPi + 0.3f);
            arc.arc(c, rad, a0, a1, 10);
            canvas.strokePath(arc, 1.5f, color.withAlpha(a), true, true);
        }
    }
}

void drawPawImpactRays(Canvas2D& canvas, Vec2 foot2D, float yawRad, float intensity) {
    if (intensity <= 0.01f) return;
    float r0 = 12.0f + (1.0f - intensity) * 7.0f;
    float r1 = 3.0f + 5.0f * intensity;
    float a = clampf(intensity * 1.8f, 0.0f, 1.0f);
    Path2D rays;
    for (int i = -2; i <= 2; ++i) {
        float ang = yawRad + static_cast<float>(i) * 0.62f;
        float k = (i & 1) ? 0.6f : 1.0f;
        float sx = std::sin(ang);
        float cz = std::cos(ang);
        rays.moveTo({foot2D.x + sx * r0, foot2D.y + cz * r0 * kRigSE});
        rays.lineTo({foot2D.x + sx * (r0 + r1 * k), foot2D.y + cz * (r0 + r1 * k) * kRigSE});
    }
    canvas.strokePath(rays, 4.4f, stickerWhite(a), true, true);
    canvas.strokePath(rays, 2.0f, ColorF::fromHex(0x2B2B2B, a), true, true);
}

void drawSpeechBubble(Canvas2D& canvas, Vec2 head2D, float headFacingX,
                      std::string_view word, float amount, float loud, int boilFrame,
                      float extraOffsetY, float scale) {
    if (amount <= 0.01f || word.empty()) return;
    float l = clampf(loud, 0.0f, 1.0f);
    float a = smoothstep(0.05f, 0.4f, amount);
    if (a <= 0.01f) return;

    float boil = static_cast<float>(boilFrame) * 31.0f;
    float sc = lerpf(0.72f, 1.0f, l) * lerpf(0.35f, 1.0f, amount) * scale;
    constexpr float kLetterGap = 3.1f;

    float wordW = -kLetterGap;
    std::vector<StrokeGlyph> glyphs;
    glyphs.reserve(word.size());
    for (char ch : word) {
        StrokeGlyph g = lookupGlyph(ch);
        wordW += g.advance + kLetterGap;
        glyphs.push_back(std::move(g));
    }

    float rx = (wordW * 0.5f + 10.5f) * sc;
    float ry = 13.6f * sc;
    float bx = head2D.x + clampf(headFacingX, -1.0f, 1.0f) * 20.0f * scale;
    float by = head2D.y - (52.0f + 4.0f * l) * scale - extraOffsetY;

    auto wobblePt = [&](float cx, float cy, float erx, float ery, float ang, float seed, float wAmp) -> Vec2 {
        float ca = std::cos(ang), sa = std::sin(ang);
        float mult = 1.0f + wAmp * (std::sin(2.0f * ang + seed) * 0.5f +
                                    std::sin(3.0f * ang + seed * 1.7f) * 0.35f +
                                    std::sin(5.0f * ang + seed * 2.3f) * 0.18f);
        float powE = (erx > 9.0f * sc) ? 0.86f : 1.0f;
        float sx = (ca >= 0.0f ? 1.0f : -1.0f) * std::pow(std::abs(ca), powE) * erx * mult;
        float sy = (sa >= 0.0f ? 1.0f : -1.0f) * std::pow(std::abs(sa), powE) * ery * mult;
        return {cx + sx, cy + sy};
    };

    auto drawBlob = [&](float cx, float cy, float erx, float ery, float seed, float wAmp, float extraArc, float inkW) {
        int segs = (erx > 9.0f * sc) ? 56 : 24;
        float a0 = -2.2f;
        Path2D fillP;
        for (int i = 0; i < segs; ++i) {
            Vec2 p = wobblePt(cx, cy, erx, ery, a0 + static_cast<float>(i) / segs * kTau, seed, wAmp);
            if (i == 0) fillP.moveTo(p);
            else fillP.lineTo(p);
        }
        fillP.closePath();
        if (erx < 9.0f * sc) {
            canvas.strokePath(fillP, inkW + 3.0f * sc, ColorF{1.0f, 1.0f, 1.0f, a}, true, true);
        }
        canvas.fillPath(fillP, ColorF{1.0f, 1.0f, 1.0f, a});

        std::vector<Vec2> linePts;
        std::vector<float> lineW;
        linePts.reserve(static_cast<size_t>(segs) + 1);
        lineW.reserve(static_cast<size_t>(segs) + 1);
        for (int i = 0; i <= segs; ++i) {
            float u = static_cast<float>(i) / static_cast<float>(segs);
            float ang = a0 + u * (kTau + extraArc);
            Vec2 p = wobblePt(cx, cy, erx, ery, ang, seed, wAmp);
            float fl = 1.0f + wAmp * 1.5f * (smoothstep(0.8f, 1.0f, u) - smoothstep(0.86f, 1.0f, 1.0f - u) * 0.5f);
            linePts.push_back({cx + (p.x - cx) * fl, cy + (p.y - cy) * fl});
            float w = inkW * (0.8f + 0.3f * std::sin(u * 9.0f + seed) * std::sin(u * 4.0f + 1.0f)) *
                      (0.45f + 0.55f * smoothstep(0.0f, 0.09f, std::min(u, 1.0f - u)));
            lineW.push_back(w);
        }
        fillTaperedInkLine(canvas, linePts, lineW, ColorF::fromHex(0x050505, a));
    };

    float tailRootX = head2D.x + clampf(headFacingX, -1.0f, 1.0f) * 5.0f;
    float ex = bx + clampf((tailRootX - bx) * 0.55f, -rx * 0.62f, rx * 0.62f);
    float rxNorm = (ex - bx) / std::max(1.0f, rx);
    float ey = ry * std::sqrt(std::max(0.0f, 1.0f - rxNorm * rxNorm)) + 1.2f * sc;
    float dx = clampf(tailRootX - ex, -8.0f, 8.0f) * sc;
    drawBlob(ex + dx * 0.35f, by + ey + 4.6f * sc, 3.9f * sc, 3.0f * sc, 1.3f + boil, 0.10f, 0.4f, 1.7f * sc);
    drawBlob(ex + dx, by + ey + 11.2f * sc, 2.2f * sc, 1.8f * sc, 4.1f + boil, 0.10f, 0.4f, 1.4f * sc);
    drawBlob(bx, by, rx, ry, 0.6f + boil * 0.4f, 0.045f, 0.3f, 3.0f * sc);

    static const float kTilt[5] = {-7.0f, 4.0f, -3.0f, 6.0f, 9.0f};
    static const float kYOff[5] = {0.7f, -0.8f, 0.5f, -0.3f, -0.9f};
    float cursorX = bx - wordW * 0.5f * sc;
    for (size_t gi = 0; gi < glyphs.size(); ++gi) {
        const auto& g = glyphs[gi];
        float ang = (kTilt[gi % 5] + 1.6f * hashNoise(static_cast<float>(gi) + boil)) * (kPi / 180.0f);
        float ca = std::cos(ang), sa = std::sin(ang);
        float baseY = by + kYOff[gi % 5] * sc;
        for (size_t si = 0; si < g.strokes.size(); ++si) {
            const auto& poly = g.strokes[si].pts;
            if (poly.size() < 2) continue;
            Path2D lp;
            for (size_t pi = 0; pi < poly.size(); ++pi) {
                float seed = static_cast<float>(gi * 40 + si * 9 + pi) + boil;
                float lx = (poly[pi].x - g.advance * 0.5f + hashNoise(seed) * 0.32f) * sc;
                float ly = (poly[pi].y - 5.0f + hashNoise(seed + 0.5f) * 0.32f) * sc;
                Vec2 wp{cursorX + g.advance * 0.5f * sc + lx * ca - ly * sa,
                        baseY + lx * sa + ly * ca};
                if (pi == 0) lp.moveTo(wp);
                else lp.lineTo(wp);
            }
            float lw = (2.45f + 0.35f * hashNoise(static_cast<float>(gi * 3 + si))) * sc;
            canvas.strokePath(lp, lw, ColorF::fromHex(0x050505, a), true, true);
        }
        cursorX += (g.advance + kLetterGap) * sc;
    }
}

void drawForeheadSpinner(Canvas2D& canvas, const SkullDecalProjector& proj,
                         float phase, float alpha, ColorF brightCol, ColorF darkCol,
                         float spinR, float spokeL, float spokeW) {
    if (alpha <= 0.01f) return;
    float p = std::fmod(std::fmod(phase, 1.0f) + 1.0f, 1.0f);
    float b = (spokeL - spokeW) * 0.5f;
    float r = spokeW * 0.5f;
    for (int i = 0; i < 8; ++i) {
        float ang = static_cast<float>(i) / 8.0f * kTau;
        float s = std::sin(ang), c = std::cos(ang);
        auto mapSpoke = [&](float lx, float ly) -> SkullDecalPt {
            return proj.map(-(s * lx) - c * ly, c * lx - s * ly);
        };
        SkullDecalPt mid = mapSpoke(spinR, 0.0f);
        float vis = mid.ok ? smoothstep(0.16f, 0.42f, mid.facing) : 0.0f;
        if (vis <= 0.02f) continue;
        float k = std::fmod(std::fmod(p - static_cast<float>(i) / 8.0f, 1.0f) + 1.0f, 1.0f);
        float f = smoothstep(0.12f, 0.98f, k);
        ColorF col{
            lerpf(brightCol.r, darkCol.r, f),
            lerpf(brightCol.g, darkCol.g, f),
            lerpf(brightCol.b, darkCol.b, f),
            alpha * vis
        };
        Path2D cap;
        for (int j = 0; j < 14; ++j) {
            float sign = (j < 7) ? 1.0f : -1.0f;
            float a = static_cast<float>(j % 7) / 6.0f * kPi - kPi * 0.5f + (sign < 0.0f ? kPi : 0.0f);
            SkullDecalPt pt = mapSpoke(spinR + sign * b + std::cos(a) * r, std::sin(a) * r);
            if (j == 0) cap.moveTo({pt.u, pt.v});
            else cap.lineTo({pt.u, pt.v});
        }
        cap.closePath();
        canvas.fillPath(cap, col);
    }
}

} // namespace ac
