#include "dog_sdf3d_scene.h"

#include <algorithm>
#include <cmath>
#include <future>
#include <vector>

namespace ac {

namespace {

using gpu::GpuFloat4;

constexpr float kHeadScale = 0.80f;
constexpr float kStickerR = 246.0f / 255.0f;
constexpr float kStickerG = 246.0f / 255.0f;
constexpr float kStickerB = 243.0f / 255.0f;

// Material / Part IDs (mirrored verbatim in src/gpu/d3d12/shaders/dog_sdf3d.hlsl)
constexpr int kPartBodyId     = 0;
constexpr int kPartLegBase    = 1; // 1..4
constexpr int kPartTailId     = 5;
constexpr int kPartHeadId     = 6;
constexpr int kPartInnerEarId = 7;
constexpr int kPartFloppyId   = 8;
constexpr int kPartEyeLId     = 9;
constexpr int kPartEyeRId     = 10;
constexpr int kPartNoseId     = 11;
constexpr int kPartTongueId   = 12;
constexpr int kPartMouthCavId = 13;
constexpr int kPartCollarId   = 14;
constexpr int kPartAccMetalId = 15;
constexpr int kPartAccClothId = 16;

inline GpuFloat4 f4(const Vec3& v, float w = 0.0f) { return {v.x, v.y, v.z, w}; }
inline GpuFloat4 f4c(const ColorF& c) { return {c.r, c.g, c.b, c.a}; }
inline Vec3 v3(const GpuFloat4& a) { return {a.x, a.y, a.z}; }
inline Vec3 c3(const GpuFloat4& a) { return {a.x, a.y, a.z}; }

inline float clamp01(float x) { return std::clamp(x, 0.0f, 1.0f); }
inline float sgnf(float x) { return (x < 0.0f) ? -1.0f : 1.0f; }
inline Vec3 mul3(const Vec3& a, const Vec3& b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
inline Vec3 div3(const Vec3& a, const Vec3& b) { return {a.x / b.x, a.y / b.y, a.z / b.z}; }
inline Vec3 max3f(const Vec3& a, float s) { return {std::max(a.x, s), std::max(a.y, s), std::max(a.z, s)}; }
inline Vec3 lerpColor(const Vec3& a, const Vec3& b, float t) {
    return {lerpf(a.x, b.x, t), lerpf(a.y, b.y, t), lerpf(a.z, b.z, t)};
}
inline Vec3 sat3(const Vec3& c) { return {clamp01(c.x), clamp01(c.y), clamp01(c.z)}; }

inline float smin(float a, float b, float k) {
    if (k <= 1e-4f) return std::min(a, b);
    const float h = clamp01(0.5f + 0.5f * (b - a) / k);
    return lerpf(b, a, h) - k * h * (1.0f - h);
}

inline float smax(float a, float b, float k) {
    return -smin(-a, -b, k);
}

inline float sdEllipsoid(const Vec3& p, const Vec3& r) {
    const Vec3 rr{std::max(0.2f, r.x), std::max(0.2f, r.y), std::max(0.2f, r.z)};
    const float k0 = len3(div3(p, rr));
    const float k1 = len3(div3(p, mul3(rr, rr)));
    return k0 * (k0 - 1.0f) / std::max(1e-5f, k1);
}

inline float sdRoundCone(const Vec3& p, const Vec3& a, const Vec3& b, float r1, float r2) {
    const Vec3 ba = b - a;
    const float l2 = dot3(ba, ba);
    if (l2 < 1e-4f) return len3(p - a) - std::max(r1, r2);
    const float l = std::sqrt(l2);
    const float rr = std::clamp(r1 - r2, -l * 0.90f, l * 0.90f);
    const float r1Eff = r2 + rr;
    const float a2 = std::max(1e-4f, l2 - rr * rr);
    const float il2 = 1.0f / l2;
    const Vec3 pa = p - a;
    const float y = dot3(pa, ba);
    const float z = y - l2;
    const Vec3 xv = pa * l2 - ba * y;
    const float x2 = dot3(xv, xv);
    const float y2 = y * y * l2;
    const float z2 = z * z * l2;
    const float k = sgnf(rr) * rr * rr * x2;
    if (sgnf(z) * a2 * z2 > k) return std::sqrt(x2 + z2) * il2 - r2;
    if (sgnf(y) * a2 * y2 < k) return std::sqrt(x2 + y2) * il2 - r1Eff;
    return (std::sqrt(std::max(0.0f, x2 * a2 * il2)) + y * rr) * il2 - r1Eff;
}

inline float sdTorus(const Vec3& p, float majorR, float minorR) {
    const float qx = std::hypot(p.x, p.z) - majorR;
    return std::hypot(qx, p.y) - minorR;
}

inline float sdTaperedSnout(const Vec3& p, const Vec3& r, float taperX, float taperY, float roundness) {
    const float u = clamp01((p.z / std::max(0.5f, r.z)) * 0.5f + 0.5f);
    const float su = u * u * (3.0f - 2.0f * u);
    const float sx = lerpf(1.0f, taperX, su);
    const float sy = lerpf(1.0f, taperY, u);
    const float pyShift = -u * u * 0.9f;
    const Vec3 q{std::abs(p.x), p.y - pyShift, p.z};
    const float rn = std::min(roundness, std::min(r.x * sx, std::min(r.y * sy, r.z)) * 0.72f);
    const Vec3 b{std::max(0.4f, r.x * sx - rn),
                 std::max(0.4f, r.y * sy - rn),
                 std::max(0.4f, r.z - rn)};
    const Vec3 d{q.x - b.x, std::abs(q.y) - b.y, std::abs(q.z) - b.z};
    const float outside = len3(max3f(d, 0.0f));
    const float inside = std::min(std::max(d.x, std::max(d.y, d.z)), 0.0f);
    return (outside + inside - rn) * 0.85f;
}

inline Vec3 rotEarLocal(const Vec3& rel, float pitchRad, float splayRad) {
    // Inverse rotation (maps point into rest ear frame).
    const float cs = std::cos(splayRad), ss = std::sin(splayRad);
    const float x1 = rel.x * cs + rel.y * ss;
    const float y1 = -rel.x * ss + rel.y * cs;
    const float cp = std::cos(pitchRad), sp = std::sin(pitchRad);
    const float y2 = y1 * cp + rel.z * sp;
    const float z2 = -y1 * sp + rel.z * cp;
    return {x1, y2, z2};
}

inline Vec3 craniumSurfacePoint(const Vec3& cr, float az, float el) {
    const Vec3 d{std::sin(az) * std::cos(el), std::sin(el), std::cos(az) * std::cos(el)};
    const float s = 1.0f / std::sqrt((d.x / cr.x) * (d.x / cr.x) +
                                     (d.y / cr.y) * (d.y / cr.y) +
                                     (d.z / cr.z) * (d.z / cr.z));
    return d * s;
}

inline Vec3 craniumNormal(const Vec3& p, const Vec3& cr) {
    return norm3({p.x / (cr.x * cr.x), p.y / (cr.y * cr.y), p.z / (cr.z * cr.z)}, {0, 0, 1});
}

inline float dogTailRadius(const DogBreedSpec& spec, float u) {
    const float inv = 1.0f - u;
    return inv * inv * spec.tailR0 + 2.0f * inv * u * spec.tailRMid + u * u * spec.tailR1;
}

inline Vec3 sampleTailPolyline(const std::vector<Vec3>& pts, float u) {
    if (pts.empty()) return {};
    if (pts.size() == 1) return pts[0];
    const float f = clamp01(u) * static_cast<float>(pts.size() - 1);
    const size_t i0 = std::min(pts.size() - 2, static_cast<size_t>(std::floor(f)));
    return lerp3(pts[i0], pts[i0 + 1], f - static_cast<float>(i0));
}

inline void expandSphere(Vec3& c, float& r, const Vec3& p, float pr) {
    const Vec3 d = p - c;
    const float dist = len3(d);
    if (dist + pr <= r) return;
    if (dist + r <= pr) { c = p; r = pr; return; }
    const float nr = 0.5f * (r + dist + pr);
    c = c + d * ((nr - r) / std::max(1e-5f, dist));
    r = nr;
}

inline float sphereDistBound(const Vec3& p, const GpuFloat4& s) {
    return len3(p - v3(s)) - s.w;
}

inline float furWave(const Vec3& lp, float freq) {
    return std::sin(lp.x * freq) * std::cos(lp.y * freq * 0.92f) +
           0.55f * std::sin((lp.y + lp.z) * freq * 1.15f);
}

struct HitInfo {
    float d = 1e9f;
    int part = kPartBodyId;
    Vec3 localPos{};
    float segU = 0.0f;
};

struct DogEvalCtx {
    const gpu::GpuDogSdf3DCmd& c;
    Vec3 hx{}, hy{}, hz{}, headPos{};
    Vec3 cPos{}, cAxis{}, cRight{}, cFwd{};
    Vec3 eyeLC{}, eyeLN{}, eyeLU{}, eyeLV{};
    Vec3 eyeRC{}, eyeRN{}, eyeRU{}, eyeRV{};
    Vec3 noseC{}, noseN{}, noseU{}, noseV{};
    Vec3 mouthC{};

    explicit DogEvalCtx(const gpu::GpuDogSdf3DCmd& cmd) : c(cmd) {
        headPos = v3(c.headPos);
        hx = v3(c.hx);
        hy = v3(c.hy);
        hz = v3(c.hz);
        cPos = v3(c.collarPos);
        cAxis = v3(c.collarAxis);
        cFwd = v3(c.collarFwd);
        cRight = norm3(cross3(cAxis, cFwd), {1, 0, 0});

        const Vec3 cr = v3(c.craniumR);
        auto initEye = [&](float side, Vec3& ec, Vec3& en, Vec3& eu, Vec3& ev) {
            ec = craniumSurfacePoint(cr, side * c.eyeGeom.x, c.eyeGeom.y);
            en = craniumNormal(ec, cr);
            eu = norm3(cross3({0, 1, 0}, en), {1, 0, 0});
            ev = norm3(cross3(en, eu), {0, 1, 0});
        };
        initEye(1.0f, eyeLC, eyeLN, eyeLU, eyeLV);
        initEye(-1.0f, eyeRC, eyeRN, eyeRU, eyeRV);

        const float sp = c.snoutOff.w;
        const float csp = std::cos(sp), ssp = std::sin(sp);
        const Vec3 sr = v3(c.snoutR);
        const float uTip = 1.0f;
        const float syTip = sr.y * lerpf(1.0f, c.snoutTaper.y, uTip);
        const float nEl = c.noseGeom.x;
        const Vec3 nLocal{0.0f, syTip * std::sin(nEl) * 0.55f + 1.05f - 0.9f, sr.z - 0.65f};
        noseC = v3(c.snoutOff) + Vec3{nLocal.x, nLocal.y * csp + nLocal.z * ssp, nLocal.z * csp - nLocal.y * ssp};
        noseN = norm3({0.0f, 0.14f * csp + ssp, csp - 0.14f * ssp}, {0, 0, 1});
        noseU = {1.0f, 0.0f, 0.0f};
        noseV = norm3(cross3(noseN, noseU), {0, 1, 0});

        const Vec3 mLocal{0.0f, -syTip * 0.48f - 0.9f, sr.z - 1.5f};
        mouthC = v3(c.snoutOff) + Vec3{mLocal.x, mLocal.y * csp + mLocal.z * ssp, mLocal.z * csp - mLocal.y * ssp};
    }

    inline Vec3 toHeadLocal(const Vec3& p) const {
        const Vec3 d = p - headPos;
        const float invS = 1.0f / std::max(0.1f, c.miscInfo.w);
        return {dot3(d, hx) * invS, dot3(d, hy) * invS, dot3(d, hz) * invS};
    }

    inline float evalBody(const Vec3& p) const {
        float d = sdRoundCone(p, v3(c.pelvis), v3(c.mid), c.pelvis.w, c.mid.w);
        d = smin(d, sdRoundCone(p, v3(c.mid), v3(c.chest), c.mid.w, c.chest.w), 3.0f);
        d = smin(d, sdRoundCone(p, v3(c.chest), v3(c.neckEnd), c.chest.w, c.neckEnd.w), 3.0f);
        if (c.ruffCenter.w > 0.0f) {
            d = smin(d, len3(p - v3(c.ruffCenter)) - c.ruffCenter.w, 3.8f);
        }
        if (c.ruffSideL.w > 0.0f) {
            d = smin(d, len3(p - v3(c.ruffSideL)) - c.ruffSideL.w, 3.5f);
            d = smin(d, len3(p - v3(c.ruffSideR)) - c.ruffSideR.w, 3.5f);
        }
        if (c.maneLowL.w > 0.0f) {
            d = smin(d, len3(p - v3(c.maneLowL)) - c.maneLowL.w, 3.6f);
            d = smin(d, len3(p - v3(c.maneLowR)) - c.maneLowR.w, 3.6f);
        }
        if (c.rumpL.w > 0.0f) {
            d = smin(d, len3(p - v3(c.rumpL)) - c.rumpL.w, 3.6f);
            d = smin(d, len3(p - v3(c.rumpR)) - c.rumpR.w, 3.6f);
        }
        if (d < 4.5f && (c.furStyle.x > 0.01f || c.furStyle.y > 0.01f)) {
            const Vec3 rel = p - v3(c.chest);
            const Vec3 bp{dot3(rel, v3(c.bx)), dot3(rel, v3(c.by)), dot3(rel, v3(c.bz))};
            const float ruffZone = smoothstep(0.0f, 7.5f, bp.z) * (1.0f - smoothstep(6.0f, 14.0f, bp.y));
            const float rumpZone = (c.rumpL.w > 0.0f) ? (1.0f - smoothstep(-20.0f, -10.0f, bp.z)) : 0.0f;
            const float amp = lerpf(c.furStyle.x, c.furStyle.y * 0.72f, std::max(ruffZone, rumpZone * 0.65f));
            d += furWave(bp, c.furStyle.z) * amp * 0.65f;
        }
        return d;
    }

    inline float evalLeg(const Vec3& p, int i) const {
        const float rTop = (i < 2) ? c.legFlags.z : c.legFlags.w;
        const float rPaw = c.legFlags.y;
        const float rKnee = lerpf(rTop, rPaw, 0.48f);
        float d = sdRoundCone(p, v3(c.legHip[i]), v3(c.legKnee[i]), rTop, rKnee);
        d = smin(d, sdRoundCone(p, v3(c.legKnee[i]), v3(c.legPaw[i]), rKnee, rPaw), 1.8f);
        // Cute rounded bean paw pad slightly squashed at floor
        const Vec3 pf = p - v3(c.legFoot[i]);
        const float dPaw = sdEllipsoid(pf, {rPaw * 1.04f, rPaw * 0.88f, rPaw * 1.18f});
        d = smin(d, dPaw, 1.4f);
        if (d < 4.5f && c.furStyle.x > 0.01f) {
            const float thighW = smoothstep(c.legFlags.x + 1.5f, c.legFlags.x + 10.5f, p.y - c.mouthExtra.w);
            if (thighW > 0.01f) {
                d += furWave(p - v3(c.legHip[i]), c.furStyle.z * 1.05f) * (c.furStyle.x * 0.58f) * thighW;
            }
        }
        return d;
    }

    inline float evalTailDist(const Vec3& p) const {
        const int segs = std::clamp(static_cast<int>(c.tailInfo.x), 0, 6);
        float best = 1e9f;
        for (int i = 0; i < segs; ++i) {
            const float d = sdRoundCone(p, v3(c.tailPts[i]), v3(c.tailPts[i + 1]),
                                        c.tailPts[i].w, c.tailPts[i + 1].w);
            best = std::min(best, d);
        }
        if (best < 4.5f && c.furStyle.y > 0.01f) {
            const Vec3 rel = p - v3(c.tailPts[0]);
            const Vec3 tp{dot3(rel, v3(c.bx)), dot3(rel, v3(c.by)), dot3(rel, v3(c.bz))};
            best += furWave(tp, c.furStyle.z * 0.92f) * (c.furStyle.y * 0.62f);
        }
        return best;
    }

    inline float evalTail(const Vec3& p, float& outU) const {
        const int segs = std::clamp(static_cast<int>(c.tailInfo.x), 0, 6);
        float best = 1e9f;
        outU = 0.0f;
        for (int i = 0; i < segs; ++i) {
            const float d = sdRoundCone(p, v3(c.tailPts[i]), v3(c.tailPts[i + 1]),
                                        c.tailPts[i].w, c.tailPts[i + 1].w);
            if (d < best) {
                best = d;
                const Vec3 a = v3(c.tailPts[i]);
                const Vec3 ba = v3(c.tailPts[i + 1]) - a;
                const float l2 = std::max(1e-4f, dot3(ba, ba));
                const float t = clamp01(dot3(p - a, ba) / l2);
                outU = (static_cast<float>(i) + t) / static_cast<float>(std::max(1, segs));
            }
        }
        if (best < 4.5f && c.furStyle.y > 0.01f) {
            const Vec3 rel = p - v3(c.tailPts[0]);
            const Vec3 tp{dot3(rel, v3(c.bx)), dot3(rel, v3(c.by)), dot3(rel, v3(c.bz))};
            best += furWave(tp, c.furStyle.z * 0.92f) * (c.furStyle.y * 0.62f);
        }
        return best;
    }

    inline float evalUprightEarDist(const Vec3& q) const {
        const float hs = c.miscInfo.w;
        const Vec3 eb = v3(c.earBase);
        const Vec3 et = v3(c.earTip);
        const float rB = c.earBase.w;
        const float rT = c.earTip.w;
        const float thR = c.earExtra.z;
        const float pitch = -c.cheekR.w;
        const float splay = -c.earExtra.x;

        const Vec3 symQ{std::abs(q.x), q.y, q.z};
        const Vec3 eLocal = rotEarLocal(symQ - eb, pitch, splay);
        const Vec3 tipRel = et - eb;
        const float len = std::max(1.0f, len3(tipRel));
        const Vec3 axis = tipRel / len;
        const Vec3 sideN = norm3(cross3({0, 0, 1}, axis), {1, 0, 0});
        const Vec3 fwdN = norm3(cross3(axis, sideN), {0, 0, 1});

        const float ex = dot3(eLocal, sideN);
        const float ey = dot3(eLocal, axis);
        const float ez = dot3(eLocal, fwdN);

        const Vec3 pScaled{ex, ey, ez / std::max(0.28f, thR)};
        const float dOuter = sdRoundCone(pScaled, {0, 0, 0}, {0, len, 0}, rB, rT) * std::min(1.0f, thR) * 0.90f;

        const float sc = std::max(0.35f, c.cheekFluff.w);
        const float scoopLen = len * (0.48f + 0.24f * sc);
        const float scoopZ = rB * thR * lerpf(0.76f, 0.56f, clamp01(sc));
        const Vec3 pScoop{ex, ey - len * (0.24f - 0.10f * sc), (ez - scoopZ) / 0.50f};
        const float dScoop = sdRoundCone(pScoop, {0, 0, 0}, {0, scoopLen, 0}, rB * 0.58f * sc, rT * 0.55f * sc) * 0.50f;
        return smax(dOuter, -dScoop, 0.55f) * hs;
    }

    inline void evalUprightEarPair(const Vec3& q, float& outEar, float& outInner) const {
        const float hs = c.miscInfo.w;
        const Vec3 eb = v3(c.earBase);
        const Vec3 et = v3(c.earTip);
        const float rB = c.earBase.w;
        const float rT = c.earTip.w;
        const float thR = c.earExtra.z;
        const float pitch = -c.cheekR.w;
        const float splay = -c.earExtra.x;

        // Symmetric ear mirror in head-local X
        const Vec3 symQ{std::abs(q.x), q.y, q.z};
        const Vec3 eLocal = rotEarLocal(symQ - eb, pitch, splay);
        const Vec3 tipRel = et - eb;
        const float len = std::max(1.0f, len3(tipRel));
        const Vec3 axis = tipRel / len;
        const Vec3 sideN = norm3(cross3({0, 0, 1}, axis), {1, 0, 0});
        const Vec3 fwdN = norm3(cross3(axis, sideN), {0, 0, 1});

        // Project into ear-aligned frame: ex=width, ey=along ear, ez=thickness (front=+ez)
        const float ex = dot3(eLocal, sideN);
        const float ey = dot3(eLocal, axis);
        const float ez = dot3(eLocal, fwdN);

        // Anisotropic flattened ear cone (rounded triangular ear!)
        const Vec3 pScaled{ex, ey, ez / std::max(0.28f, thR)};
        float dOuter = sdRoundCone(pScaled, {0, 0, 0}, {0, len, 0}, rB, rT) * std::min(1.0f, thR) * 0.90f;

        // Real 3D concave inner-ear scoop scaled per breed (subtle blush on fluffy Samoyed!)
        const float sc = std::max(0.35f, c.cheekFluff.w);
        const float scoopLen = len * (0.48f + 0.24f * sc);
        const float scoopZ = rB * thR * lerpf(0.76f, 0.56f, clamp01(sc));
        const float scoopOff = len * (0.24f - 0.10f * sc);
        const Vec3 pScoop{ex, ey - scoopOff, (ez - scoopZ) / 0.50f};
        const float dScoop = sdRoundCone(pScoop, {0, 0, 0}, {0, scoopLen, 0}, rB * 0.58f * sc, rT * 0.55f * sc) * 0.50f;
        const float dCarved = smax(dOuter, -dScoop, 0.55f);

        // Material switches cleanly to innerEar inside the concave cup wall
        outEar = dCarved * hs;
        outInner = (dScoop < 0.35f && ez > -0.2f && ey > scoopOff && ey < scoopOff + scoopLen * 1.02f) ? 1.0f : 0.0f;
    }

    inline float evalFloppyEarPair(const Vec3& q) const {
        const float hs = c.miscInfo.w;
        const Vec3 symQ{std::abs(q.x), q.y, q.z};
        const Vec3 fb = v3(c.flopBase);
        const Vec3 fm = v3(c.flopMid);
        const Vec3 ft = v3(c.flopTip);
        // Squash gently across cheek-outward X normal for velvety retriever ear paddles
        const Vec3 p1{(symQ.x - fb.x) * 1.65f + fb.x, symQ.y, symQ.z};
        const Vec3 m1{(fm.x - fb.x) * 1.65f + fb.x, fm.y, fm.z};
        const Vec3 t1{(ft.x - fb.x) * 1.65f + fb.x, ft.y, ft.z};
        float d = sdRoundCone(p1, fb, m1, c.flopBase.w, c.flopMid.w);
        d = smin(d, sdRoundCone(p1, m1, t1, c.flopMid.w, c.flopTip.w), 1.8f);
        return d * 0.62f * hs;
    }

    inline float evalHead(const Vec3& p, Vec3& outQ, int& outPart) const {
        const float hs = c.miscInfo.w;
        const Vec3 q = toHeadLocal(p);
        outQ = q;
        outPart = kPartHeadId;

        const Vec3 cr = v3(c.craniumR);
        float dSkull = sdEllipsoid(q, cr);

        const float sp = c.snoutOff.w;
        const float csp = std::cos(sp), ssp = std::sin(sp);
        const Vec3 srRel = q - v3(c.snoutOff);
        const Vec3 qSnout{srRel.x, srRel.y * csp - srRel.z * ssp, srRel.y * ssp + srRel.z * csp};
        const float dSnout = sdTaperedSnout(qSnout, v3(c.snoutR), c.snoutTaper.x, c.snoutTaper.y, c.snoutR.w);
        dSkull = smin(dSkull, dSnout, c.craniumR.w);

        if (c.cheekR.x > 0.0f) {
            const Vec3 qc{std::abs(q.x) - c.cheekOff.x, q.y - c.cheekOff.y, q.z - c.cheekOff.z};
            dSkull = smin(dSkull, sdEllipsoid(qc, v3(c.cheekR)), 3.2f);
        }
        if (c.cheekFluff.z > 0.0f) {
            const Vec3 qu{std::abs(q.x) - c.cheekFluff.x, q.y - c.cheekFluff.y, q.z + 2.2f};
            dSkull = smin(dSkull, sdEllipsoid(qu, {c.cheekFluff.z, c.cheekFluff.z * 0.88f, c.cheekFluff.z * 0.84f}), 3.4f);
        }
        if (dSkull < 4.5f && c.furStyle.y > 0.01f) {
            const float facePlate = smoothstep(3.5f, 12.0f, q.z) *
                                    (1.0f - smoothstep(10.0f, 16.0f, std::abs(q.x))) *
                                    (1.0f - smoothstep(10.5f, 17.0f, q.y));
            dSkull += furWave(q, c.furStyle.z * 0.96f) * (c.furStyle.y * 0.52f) * (1.0f - facePlate);
        }

        // Open mouth recessed cavity carved out cleanly under nose tip
        const float mOpen = std::max(c.mouthGeom.x, c.mouthGeom.y * 0.85f);
        if (mOpen > 0.14f) {
            const float cavRx = lerpf(4.0f, c.mouthGeom.z * 0.92f, clamp01(mOpen));
            const float cavRy = lerpf(2.2f, 4.6f, clamp01(mOpen));
            const Vec3 qCav = q - (mouthC + Vec3{0.0f, 0.2f, 0.8f});
            const float dCav = sdEllipsoid(qCav, {cavRx, cavRy, 4.8f});
            dSkull = smax(dSkull, -dCav, 0.55f);
            if (dCav < 0.35f && std::abs(dSkull + dCav) < 1.2f && qCav.z < 1.5f) {
                outPart = kPartMouthCavId;
            }
        }

        float dHead = dSkull * hs;
        if (static_cast<int>(c.cheekOff.w) == static_cast<int>(DogEarKind::FloppyDrop)) {
            const float dFlop = evalFloppyEarPair(q);
            // Tiny upper hinge melt ONLY — drapes cleanly over cheeks with zero clipping!
            const float dBlended = smin(dHead, dFlop, (q.y > 4.0f) ? c.snoutTaper.z : 0.0f);
            if (dFlop < dHead + 0.05f && q.y < 6.5f) outPart = kPartFloppyId;
            dHead = dBlended;
        } else {
            float dEar = 1e9f, inFlag = 0.0f;
            evalUprightEarPair(q, dEar, inFlag);
            const float dBlended = smin(dHead, dEar, c.snoutTaper.z);
            if (inFlag > 0.5f && dEar < dHead + 0.35f) outPart = kPartInnerEarId;
            dHead = dBlended;
        }

        // Protruding 3D pink tongue when panting/barking/happy
        if (c.mouthGeom.y > 0.14f) {
            const float tAmt = clamp01(c.mouthGeom.y);
            const Vec3 t0 = mouthC + Vec3{0.0f, 0.0f, -0.4f};
            const Vec3 t1 = mouthC + Vec3{0.0f, -lerpf(2.8f, 6.2f, tAmt), lerpf(2.8f, 5.8f, tAmt)};
            const float tW = 2.6f * c.mouthExtra.z;
            const float dTongue = (sdRoundCone({q.x * 0.72f, q.y * 1.45f, q.z},
                                               {t0.x * 0.72f, t0.y * 1.45f, t0.z},
                                               {t1.x * 0.72f, t1.y * 1.45f, t1.z},
                                               tW * 0.78f, tW * 0.90f) * 0.68f) * hs;
            if (dTongue < dHead) {
                dHead = dTongue;
                outPart = kPartTongueId;
            }
        }

        // Real 3D glossy eye domes (occluded automatically by 3D snout in side profile!)
        if (c.eyeState.y >= 0.35f && c.eyeState.z <= 0.35f && c.eyeState.w <= 0.5f) {
            auto checkEye = [&](const Vec3& ec, const Vec3& en, const Vec3& eu, const Vec3& ev,
                                float side, int id) {
                const Vec3 rel = q - ec;
                const float lx = dot3(rel, eu);
                const float ly = dot3(rel, ev);
                const float lz = dot3(rel, en);
                const float ang = side * c.eyeState.x;
                const float ca = std::cos(ang), sa = std::sin(ang);
                const float rx = lx * ca - ly * sa;
                const float ry = lx * sa + ly * ca;
                const float openT = smoothstep(0.35f, 1.0f, clamp01(c.eyeState.y));
                const float eRy = c.eyeGeom.w * lerpf(0.60f, 1.0f, openT);
                const float dEye = sdEllipsoid({rx, ry, lz + 0.55f}, {c.eyeGeom.z, eRy, 1.95f}) * hs;
                if (dEye < dHead) {
                    dHead = dEye;
                    outPart = id;
                }
            };
            checkEye(eyeLC, eyeLN, eyeLU, eyeLV, 1.0f, kPartEyeLId);
            checkEye(eyeRC, eyeRN, eyeRU, eyeRV, -1.0f, kPartEyeRId);
        }

        // Real 3D sculpted wet-gloss nose button perched at snout tip
        {
            const Vec3 rel = q - noseC;
            const float lx = dot3(rel, noseU);
            const float ly = dot3(rel, noseV);
            const float lz = dot3(rel, noseN);
            const float s = (ly >= 0.0f) ? 1.0f : lerpf(1.0f, 0.62f, clamp01(-ly / std::max(0.5f, c.noseGeom.z)));
            const float dNose = sdEllipsoid({lx / s, ly, lz + 0.35f},
                                            {c.noseGeom.y, c.noseGeom.z, 2.3f}) * 0.85f * hs;
            if (dNose < dHead) {
                dHead = dNose;
                outPart = kPartNoseId;
            }
        }
        return dHead;
    }

    inline float evalHeadDist(const Vec3& p) const {
        const float hs = c.miscInfo.w;
        const Vec3 q = toHeadLocal(p);

        const Vec3 cr = v3(c.craniumR);
        float dSkull = sdEllipsoid(q, cr);

        const float sp = c.snoutOff.w;
        const float csp = std::cos(sp), ssp = std::sin(sp);
        const Vec3 srRel = q - v3(c.snoutOff);
        const Vec3 qSnout{srRel.x, srRel.y * csp - srRel.z * ssp, srRel.y * ssp + srRel.z * csp};
        const float dSnout = sdTaperedSnout(qSnout, v3(c.snoutR), c.snoutTaper.x, c.snoutTaper.y, c.snoutR.w);
        dSkull = smin(dSkull, dSnout, c.craniumR.w);

        if (c.cheekR.x > 0.0f) {
            const Vec3 qc{std::abs(q.x) - c.cheekOff.x, q.y - c.cheekOff.y, q.z - c.cheekOff.z};
            dSkull = smin(dSkull, sdEllipsoid(qc, v3(c.cheekR)), 3.2f);
        }
        if (c.cheekFluff.z > 0.0f) {
            const Vec3 qu{std::abs(q.x) - c.cheekFluff.x, q.y - c.cheekFluff.y, q.z + 2.2f};
            dSkull = smin(dSkull, sdEllipsoid(qu, {c.cheekFluff.z, c.cheekFluff.z * 0.88f, c.cheekFluff.z * 0.84f}), 3.4f);
        }
        if (dSkull < 4.5f && c.furStyle.y > 0.01f) {
            const float facePlate = smoothstep(3.5f, 12.0f, q.z) *
                                    (1.0f - smoothstep(10.0f, 16.0f, std::abs(q.x))) *
                                    (1.0f - smoothstep(10.5f, 17.0f, q.y));
            dSkull += furWave(q, c.furStyle.z * 0.96f) * (c.furStyle.y * 0.52f) * (1.0f - facePlate);
        }

        const float mOpen = std::max(c.mouthGeom.x, c.mouthGeom.y * 0.85f);
        if (mOpen > 0.14f) {
            const float cavRx = lerpf(4.0f, c.mouthGeom.z * 0.92f, clamp01(mOpen));
            const float cavRy = lerpf(2.2f, 4.6f, clamp01(mOpen));
            const Vec3 qCav = q - (mouthC + Vec3{0.0f, 0.2f, 0.8f});
            dSkull = smax(dSkull, -sdEllipsoid(qCav, {cavRx, cavRy, 4.8f}), 0.55f);
        }

        float dHead = dSkull * hs;
        if (static_cast<int>(c.cheekOff.w) == static_cast<int>(DogEarKind::FloppyDrop)) {
            dHead = smin(dHead, evalFloppyEarPair(q), (q.y > 4.0f) ? c.snoutTaper.z : 0.0f);
        } else {
            dHead = smin(dHead, evalUprightEarDist(q), c.snoutTaper.z);
        }

        if (c.mouthGeom.y > 0.14f) {
            const float tAmt = clamp01(c.mouthGeom.y);
            const Vec3 t0 = mouthC + Vec3{0.0f, 0.0f, -0.4f};
            const Vec3 t1 = mouthC + Vec3{0.0f, -lerpf(2.8f, 6.2f, tAmt), lerpf(2.8f, 5.8f, tAmt)};
            const float tW = 2.6f * c.mouthExtra.z;
            const float dTongue = (sdRoundCone({q.x * 0.72f, q.y * 1.45f, q.z},
                                               {t0.x * 0.72f, t0.y * 1.45f, t0.z},
                                               {t1.x * 0.72f, t1.y * 1.45f, t1.z},
                                               tW * 0.78f, tW * 0.90f) * 0.68f) * hs;
            dHead = std::min(dHead, dTongue);
        }

        if (c.eyeState.y >= 0.35f && c.eyeState.z <= 0.35f && c.eyeState.w <= 0.5f) {
            const float openT = smoothstep(0.35f, 1.0f, clamp01(c.eyeState.y));
            const float eRy = c.eyeGeom.w * lerpf(0.60f, 1.0f, openT);
            auto eyeDist = [&](const Vec3& ec, const Vec3& en, const Vec3& eu, const Vec3& ev, float side) {
                const Vec3 rel = q - ec;
                const float lx = dot3(rel, eu), ly = dot3(rel, ev), lz = dot3(rel, en);
                const float ang = side * c.eyeState.x;
                const float ca = std::cos(ang), sa = std::sin(ang);
                return sdEllipsoid({lx * ca - ly * sa, lx * sa + ly * ca, lz + 0.55f}, {c.eyeGeom.z, eRy, 1.95f}) * hs;
            };
            dHead = std::min(dHead, eyeDist(eyeLC, eyeLN, eyeLU, eyeLV, 1.0f));
            dHead = std::min(dHead, eyeDist(eyeRC, eyeRN, eyeRU, eyeRV, -1.0f));
        }

        {
            const Vec3 rel = q - noseC;
            const float lx = dot3(rel, noseU), ly = dot3(rel, noseV), lz = dot3(rel, noseN);
            const float s = (ly >= 0.0f) ? 1.0f : lerpf(1.0f, 0.62f, clamp01(-ly / std::max(0.5f, c.noseGeom.z)));
            const float dNose = sdEllipsoid({lx / s, ly, lz + 0.35f}, {c.noseGeom.y, c.noseGeom.z, 2.3f}) * 0.85f * hs;
            dHead = std::min(dHead, dNose);
        }
        return dHead;
    }

    inline float evalCollarDist(const Vec3& p) const {
        const Vec3 rel = p - cPos;
        const float cx = dot3(rel, cRight);
        const float cy = dot3(rel, cAxis);
        const float cz = dot3(rel, cFwd);
        const float majR = c.collarPos.w;
        const float tubeR = c.collarAxis.w;
        float dCol = sdTorus({cx, cy, cz}, majR, tubeR);
        const int kind = static_cast<int>(c.earExtra.w);
        if (kind == static_cast<int>(DogAccessoryKind::CollarBell)) {
            dCol = std::min(dCol, len3({cx, cy + 2.6f, cz - (majR + tubeR + 2.4f)}) - 3.75f);
        } else if (kind == static_cast<int>(DogAccessoryKind::Bandana)) {
            if (cz > majR * 0.30f) {
                const float frontDist = cz - (majR + tubeR * 0.72f + 0.35f);
                const float dy = -cy;
                const float t = clamp01(dy / 12.6f);
                const float hw = lerpf(10.6f, 1.2f, t);
                const float curveZ = frontDist + 1.25f * (cx * cx) / 132.0f - 0.55f * t;
                const float dTri = std::max(std::max(std::abs(cx) - hw, -dy - 0.6f), dy - 12.6f);
                const float dCloth = std::hypot(std::max(0.0f, dTri), std::max(0.0f, std::abs(curveZ) - 0.55f))
                                   + std::min(0.0f, dTri) - 0.38f;
                dCol = std::min(dCol, dCloth);
            }
        } else if (kind == static_cast<int>(DogAccessoryKind::BowtieCollar)) {
            const Vec3 bp{cx, cy + 0.8f, cz - (majR + tubeR + 2.4f)};
            const float wingT = clamp01(std::abs(bp.x) / 6.6f);
            const float dWing = sdEllipsoid({std::abs(bp.x) - 3.6f, bp.y, bp.z},
                                            {3.5f, lerpf(1.5f, 3.2f, wingT), 1.65f});
            dCol = std::min(dCol, std::min(dWing, sdEllipsoid(bp, {1.70f, 1.80f, 2.05f})));
        } else if (kind == static_cast<int>(DogAccessoryKind::ExpeditionTag)) {
            dCol = std::min(dCol, sdEllipsoid({cx, cy + 2.8f, cz - (majR + tubeR + 2.6f)}, {3.7f, 4.0f, 1.35f}));
        }
        return dCol;
    }

    inline float evalCollar(const Vec3& p, int& outPart, Vec3& outLocal) const {
        const Vec3 rel = p - cPos;
        const float cx = dot3(rel, cRight);
        const float cy = dot3(rel, cAxis);
        const float cz = dot3(rel, cFwd);
        outLocal = {cx, cy, cz};
        const float majR = c.collarPos.w;
        const float tubeR = c.collarAxis.w;
        float dCol = sdTorus({cx, cy, cz}, majR, tubeR);
        outPart = kPartCollarId;

        const int kind = static_cast<int>(c.earExtra.w);
        if (kind == static_cast<int>(DogAccessoryKind::CollarBell)) {
            // Shiny golden spherical bell hanging right in front of neck!
            const Vec3 bp{cx, cy + 2.6f, cz - (majR + tubeR + 2.4f)};
            const float dBell = len3(bp) - 3.75f;
            if (dBell < dCol) {
                dCol = dBell;
                outPart = kPartAccMetalId;
                outLocal = bp;
            }
        } else if (kind == static_cast<int>(DogAccessoryKind::Bandana)) {
            // Sleek draped 3D triangular cloth bandana curving tightly across chest front
            const float frontDist = cz - (majR + tubeR * 0.72f + 0.35f);
            if (cz > majR * 0.30f) {
                const float dy = -cy; // grows downward along chest
                const float t = clamp01(dy / 12.6f);
                const float hw = lerpf(10.6f, 1.2f, t);
                const float curveZ = frontDist + 1.25f * (cx * cx) / 132.0f - 0.55f * t;
                const float dTri = std::max(std::max(std::abs(cx) - hw, -dy - 0.6f), dy - 12.6f);
                const float dCloth = std::hypot(std::max(0.0f, dTri), std::max(0.0f, std::abs(curveZ) - 0.55f))
                                   + std::min(0.0f, dTri) - 0.38f;
                if (dCloth < dCol) {
                    dCol = dCloth;
                    outPart = kPartAccClothId;
                    outLocal = {cx, dy, curveZ};
                }
            }
        } else if (kind == static_cast<int>(DogAccessoryKind::BowtieCollar)) {
            // Twin pinched 3D bowtie wings + central knot sitting proudly on chest front!
            const Vec3 bp{cx, cy + 0.8f, cz - (majR + tubeR + 2.4f)};
            const float wingT = clamp01(std::abs(bp.x) / 6.6f);
            const float dWing = sdEllipsoid({std::abs(bp.x) - 3.6f, bp.y, bp.z},
                                            {3.5f, lerpf(1.5f, 3.2f, wingT), 1.65f});
            const float dKnot = sdEllipsoid(bp, {1.70f, 1.80f, 2.05f});
            const float dBow = std::min(dWing, dKnot);
            if (dBow < dCol) {
                dCol = dBow;
                outPart = kPartAccClothId;
                outLocal = bp;
            }
        } else if (kind == static_cast<int>(DogAccessoryKind::ExpeditionTag)) {
            // Sleek metallic gold expedition disc tag dangling clearly outside chest fur
            const Vec3 tp{cx, cy + 2.8f, cz - (majR + tubeR + 2.6f)};
            const float dDisc = sdEllipsoid(tp, {3.7f, 4.0f, 1.35f});
            if (dDisc < dCol) {
                dCol = dDisc;
                outPart = kPartAccMetalId;
                outLocal = tp;
            }
        }
        return dCol;
    }

    HitInfo mapScene(const Vec3& p) const {
        HitInfo h;
        const float bBody = sphereDistBound(p, c.bodyBound);
        const float bLegs = sphereDistBound(p, c.legsBound);
        const float bTail = sphereDistBound(p, c.tailBound);
        const float bHead = sphereDistBound(p, c.headBound);

        float d = 1e9f;
        int part = kPartBodyId;
        Vec3 loc{};
        float segU = 0.0f;

        if (bBody < d + 4.0f) {
            d = evalBody(p);
            part = kPartBodyId;
            loc = p - v3(c.chest);
        }

        if (bLegs < d + 4.0f) {
            for (int i = 0; i < 4; ++i) {
                const float dl = evalLeg(p, i);
                const float blended = smin(d, dl, 2.0f);
                if (dl < d + 0.15f) {
                    part = kPartLegBase + i;
                    loc = p - v3(c.legFoot[i]);
                }
                d = blended;
            }
        }

        if (bTail < d + 4.0f) {
            float tu = 0.0f;
            const float dt = evalTail(p, tu);
            // Tiny 3D join at pelvis root ONLY — never melts into head/ears!
            const float blended = smin(d, dt, 1.8f);
            if (dt < d + 0.10f) {
                part = kPartTailId;
                segU = tu;
                loc = p;
            }
            d = blended;
        }

        if (bHead < d + 4.5f) {
            Vec3 q{};
            int hp = kPartHeadId;
            const float dh = evalHead(p, q, hp);
            if (hp >= kPartEyeLId) {
                if (dh < d) {
                    d = dh;
                    part = hp;
                    loc = q;
                }
            } else {
                const float blended = smin(d, dh, 2.2f);
                if (dh < d + 0.12f) {
                    part = hp;
                    loc = q;
                }
                d = blended;
            }
        }

        // Real 3D neck collar & pendant (hard min for crisp contact crease!)
        if (bBody < d + 8.0f || bHead < d + 8.0f) {
            int cp = kPartCollarId;
            Vec3 cl{};
            const float dc = evalCollar(p, cp, cl);
            if (dc < d) {
                d = dc;
                part = cp;
                loc = cl;
            }
        }

        h.d = d;
        h.part = part;
        h.localPos = loc;
        h.segU = segU;
        return h;
    }

    float mapDistOnly(const Vec3& p) const {
        const float bBody = sphereDistBound(p, c.bodyBound);
        const float bLegs = sphereDistBound(p, c.legsBound);
        const float bTail = sphereDistBound(p, c.tailBound);
        const float bHead = sphereDistBound(p, c.headBound);

        float d = 1e9f;
        if (bBody < d + 4.0f) d = evalBody(p);
        if (bLegs < d + 4.0f) {
            for (int i = 0; i < 4; ++i) d = smin(d, evalLeg(p, i), 2.0f);
        }
        if (bTail < d + 4.0f) d = smin(d, evalTailDist(p), 1.8f);
        if (bHead < d + 4.5f) {
            const float dh = evalHeadDist(p);
            d = smin(d, dh, 2.2f);
        }
        if (bBody < d + 8.0f || bHead < d + 8.0f) d = std::min(d, evalCollarDist(p));
        return d;
    }

    Vec3 calcNormal(const Vec3& p) const {
        constexpr float e = 0.22f;
        const Vec3 k1{ 1, -1, -1};
        const Vec3 k2{-1, -1,  1};
        const Vec3 k3{-1,  1, -1};
        const Vec3 k4{ 1,  1,  1};
        return norm3(k1 * mapDistOnly(p + k1 * e) +
                     k2 * mapDistOnly(p + k2 * e) +
                     k3 * mapDistOnly(p + k3 * e) +
                     k4 * mapDistOnly(p + k4 * e), {0, 1, 0});
    }

    float calcShadowAtGround(const Vec3& pg) const {
        // Ultra-fast soft 3D shadow directly beneath body/head/legs/tail shifted toward light
        const Vec3 shift{0.34f, 0.0f, 0.13f};
        auto shDist = [&](const Vec3& center, float rad) {
            const float h = std::max(0.0f, center.y - c.camInfo.y);
            const Vec2 sc{center.x + shift.x * h, center.z + shift.z * h};
            const float rScaled = (rad + h * 0.12f) * c.camInfo.w;
            return (std::hypot(pg.x - sc.x, pg.z - sc.y) - rScaled) / (10.0f + h * 0.22f);
        };
        float m = shDist(v3(c.pelvis), c.pelvis.w * 1.05f);
        m = std::min(m, shDist(v3(c.chest), c.chest.w * 1.08f));
        m = std::min(m, shDist(headPos, c.craniumR.x * c.miscInfo.w * 0.90f));
        for (int i = 0; i < 4; ++i) m = std::min(m, shDist(v3(c.legFoot[i]), c.legFlags.y * 1.15f));
        m = std::min(m, shDist(v3(c.tailPts[3]), c.tailPts[3].w * 1.2f));
        return (1.0f - smoothstep(-0.35f, 0.95f, m)) * clamp01(c.camInfo.z) * 0.22f;
    }

    Vec3 evalHeadFurColor(const Vec3& q, const Vec3& fur, const Vec3& mk) const {
        Vec3 col = fur;
        const int maskKind = static_cast<int>(c.collarFwd.w);
        const float ma = c.markingCol.w;

        if (maskKind == static_cast<int>(DogFaceMaskKind::ShibaUrajiroM)) {
            const float cheekW = 1.0f - smoothstep(10.0f, 12.6f, std::hypot(std::abs(q.x) - 10.6f, (q.y + 5.6f) * 1.25f));
            const float chinW = 1.0f - smoothstep(8.2f, 10.8f, std::hypot(q.x * 0.85f, q.y + 11.4f));
            const float snoutBotW = smoothstep(-2.0f, 0.6f, (q.z - 12.0f) * 0.35f) *
                                    (1.0f - smoothstep(-2.2f, 0.8f, q.y + 2.8f));
            if (q.z > 2.0f) col = lerpColor(col, mk, clamp01(std::max(std::max(cheekW, chinW), snoutBotW)) * ma);
        } else if (maskKind == static_cast<int>(DogFaceMaskKind::GoldenSoftMuzzle)) {
            const float snoutGlow = (1.0f - smoothstep(7.2f, 12.2f, len3(q - (v3(c.snoutOff) + Vec3{0, -1.8f, 3.0f})))) *
                                    smoothstep(10.5f, 14.5f, q.z);
            col = lerpColor(col, mk, snoutGlow * ma);
        } else if (maskKind == static_cast<int>(DogFaceMaskKind::CorgiBlazeWrap)) {
            const float cheekW = 1.0f - smoothstep(10.2f, 12.2f, std::hypot(std::abs(q.x) - 10.0f, (q.y + 6.4f) * 1.22f));
            const float snoutW = smoothstep(8.8f, 11.8f, q.z) * (1.0f - smoothstep(0.5f, 2.5f, q.y + 1.0f));
            // Smooth T-blaze forehead stripe narrowing gracefully toward crown
            const float blazeHalfW = lerpf(4.8f, 1.8f, smoothstep(-1.0f, 14.5f, q.y));
            const float blazeW = (1.0f - smoothstep(blazeHalfW - 0.8f, blazeHalfW + 0.8f, std::abs(q.x))) *
                                 smoothstep(5.5f, 8.5f, q.z) * (1.0f - smoothstep(13.5f, 16.5f, q.y));
            if (q.z > 1.5f) col = lerpColor(col, mk, clamp01(std::max(std::max(cheekW, snoutW), blazeW)) * ma);
        } else if (maskKind == static_cast<int>(DogFaceMaskKind::HuskyTridentMask)) {
            const float cheekW = 1.0f - smoothstep(10.2f, 12.4f, std::hypot(std::abs(q.x) - 9.4f, (q.y + 5.2f) * 1.15f));
            const float snoutW = smoothstep(7.5f, 11.0f, q.z) * (1.0f - smoothstep(1.2f, 3.0f, q.y + 0.5f));
            // Twin eye spectacles centered straight on eyeLC/eyeRC!
            const float dEyeL = std::hypot((q.x - eyeLC.x) / 7.8f, (q.y - (eyeLC.y + 0.8f)) / 6.6f);
            const float dEyeR = std::hypot((q.x - eyeRC.x) / 7.8f, (q.y - (eyeRC.y + 0.8f)) / 6.6f);
            const float specW = (1.0f - smoothstep(0.90f, 1.08f, std::min(dEyeL, dEyeR))) * smoothstep(7.0f, 10.5f, q.z);
            float mW = clamp01(std::max(std::max(cheekW, snoutW), specW));
            // Crisp dark widow's peak / "三把火" dipping cleanly between eyes
            const float peakHW = lerpf(0.8f, 8.6f, smoothstep(2.0f, 15.5f, q.y));
            const float inPeak = (1.0f - smoothstep(peakHW - 0.8f, peakHW + 0.8f, std::abs(q.x))) *
                                 smoothstep(1.2f, 3.0f, q.y) * smoothstep(8.5f, 12.0f, q.z);
            mW *= (1.0f - inPeak);
            if (q.z > 1.5f) col = lerpColor(col, mk, mW * ma);
        }

        // Brows (on forehead, locked strictly to head-local frame!)
        const int browKind = static_cast<int>(c.browInfo.x);
        if (browKind > 0 && c.eyeState.w <= 0.5f && q.z > 8.0f) {
            const Vec3 cr = v3(c.craniumR);
            for (float side : {1.0f, -1.0f}) {
                const Vec3 bc = craniumSurfacePoint(cr, side * c.browGeom.x, c.browGeom.y);
                const Vec3 bn = craniumNormal(bc, cr);
                const Vec3 bu = norm3(cross3({0, 1, 0}, bn), {1, 0, 0});
                const Vec3 bv = norm3(cross3(bn, bu), {0, 1, 0});
                const Vec3 rel = q - bc;
                const float lx = dot3(rel, bu);
                const float ly = dot3(rel, bv);
                if (dot3(rel, bn) < -2.5f) continue;
                const float rx = std::max(0.5f, c.browGeom.z);
                if (browKind == static_cast<int>(DogBrowKind::MaroDots)) {
                    const float ry = std::max(0.5f, c.browGeom.w);
                    const float d = std::hypot(lx / rx, ly / ry);
                    col = lerpColor(col, c3(c.browCol), (1.0f - smoothstep(0.82f, 1.08f, d)) * c.browCol.w);
                } else if (browKind == static_cast<int>(DogBrowKind::GentleArc)) {
                    const float tx = lx / rx;
                    if (std::abs(tx) <= 1.15f) {
                        const float arcY = 0.8f * (1.0f - tx * tx) - 0.35f * tx * side;
                        const float d = std::abs(ly - arcY);
                        col = lerpColor(col, c3(c.browCol), (1.0f - smoothstep(0.50f, 0.90f, d)) * c.browCol.w);
                    }
                } else if (browKind == static_cast<int>(DogBrowKind::CoolSlant)) {
                    const float tx = lx / rx;
                    if (std::abs(tx) <= 1.12f) {
                        const float lineY = 0.72f * tx * side;
                        const float d = std::abs(ly - lineY);
                        col = lerpColor(col, c3(c.browCol), (1.0f - smoothstep(0.55f, 0.95f, d)) * c.browCol.w);
                    }
                }
            }
        }

        // Soft cheek blush
        if (c.blushCol.w > 0.01f && c.eyeState.w <= 0.5f && q.z > 4.0f) {
            const Vec3 cr = v3(c.craniumR);
            for (float side : {1.0f, -1.0f}) {
                const Vec3 bc = craniumSurfacePoint(cr, side * c.blushGeom.x, c.blushGeom.y);
                const Vec3 bn = craniumNormal(bc, cr);
                const Vec3 bu = norm3(cross3({0, 1, 0}, bn), {1, 0, 0});
                const Vec3 bv = norm3(cross3(bn, bu), {0, 1, 0});
                const Vec3 rel = q - bc;
                const float d = std::hypot(dot3(rel, bu) / std::max(0.5f, c.blushGeom.z),
                                           dot3(rel, bv) / std::max(0.5f, c.blushGeom.w));
                col = lerpColor(col, c3(c.blushCol), (1.0f - smoothstep(0.0f, 1.0f, d)) * c.blushCol.w);
            }
        }

        // Closed happy/sleep/dizzy curved eyes projected cleanly on cranium surface
        if (c.eyeState.w > 0.5f || c.eyeState.z > 0.35f || c.eyeState.y < 0.35f) {
            const bool happy = (c.eyeState.z > 0.35f);
            const float halfW = c.eyeGeom.z * 0.92f;
            const Vec3 lidCol = c3(c.eyeRimCol.w > 0.1f ? c.eyeRimCol : c.mouthCol);
            auto paintArc = [&](const Vec3& ec, const Vec3& en, const Vec3& eu, const Vec3& ev, float side) {
                const Vec3 rel = q - ec;
                if (dot3(rel, en) < -3.0f) return;
                const float lx = dot3(rel, eu);
                const float ly = dot3(rel, ev);
                if (c.eyeState.w > 0.5f) {
                    const float r = std::hypot(lx, ly);
                    const float a = std::atan2(ly, lx * side) + c.eyeExtra.w * kTau * 2.0f;
                    const float sw = std::abs(std::sin(r * 1.45f - a));
                    if (r < halfW * 1.05f && sw < 0.42f) col = lerpColor(col, lidCol, 0.92f);
                } else {
                    const float t = lx / std::max(0.5f, halfW);
                    if (std::abs(t) <= 1.05f) {
                        const float arcY = happy ? (2.6f * (1.0f - t * t) - 0.8f) : (-1.6f * (1.0f - t * t) + 0.6f);
                        const float d = std::abs(ly - arcY);
                        col = lerpColor(col, lidCol, 1.0f - smoothstep(0.65f, 1.15f, d));
                    }
                }
            };
            paintArc(eyeLC, eyeLN, eyeLU, eyeLV, 1.0f);
            paintArc(eyeRC, eyeRN, eyeRU, eyeRV, -1.0f);
        }

        // Closed crisp smile / Sammy Smile + philtrum projected directly on snout front!
        const float mOpen = std::max(c.mouthGeom.x, c.mouthGeom.y * 0.85f);
        if (mOpen <= 0.14f && q.z > c.snoutOff.z + c.snoutR.z * 0.45f) {
            const float hw = std::max(1.0f, c.mouthGeom.z);
            const float mx = q.x;
            const float my = q.y - (mouthC.y + 0.8f);
            if (std::abs(mx) <= hw + 1.4f) {
                const float u = clamp01(mx / hw * 0.5f + 0.5f);
                const float arch = -std::abs(std::sin(kPi * 2.0f * u)) * c.mouthGeom.w;
                const float lift = std::pow(std::abs(u * 2.0f - 1.0f), 2.1f) * c.mouthExtra.x;
                const float smileY = arch + lift;
                const float stroke = 1.0f - smoothstep(c.mouthExtra.y * 0.42f, c.mouthExtra.y * 0.80f, std::abs(my - smileY));
                if (stroke > 0.0f) col = lerpColor(col, c3(c.mouthCol), stroke * 0.95f);
                if (c.browInfo.w > 0.5f) {
                    const float dDot = std::hypot(std::abs(mx) - hw, my - c.mouthExtra.x);
                    col = lerpColor(col, c3(c.mouthCol), (1.0f - smoothstep(0.75f, 1.25f, dDot)) * 0.94f);
                }
            }
            // Philtrum vertical tick connecting nose to smile center
            if (q.y > mouthC.y + 0.7f && q.y < noseC.y - 0.5f) {
                const float dPhil = std::abs(mx);
                col = lerpColor(col, c3(c.mouthCol), (1.0f - smoothstep(0.45f, 0.88f, dPhil)) * 0.88f);
            }
        }
        return col;
    }

    Vec3 shadeHit(const Vec3& p, const Vec3& n, const HitInfo& hit, const Vec3& rd) const {
        const Vec3 fur = c3(c.furCol);
        const Vec3 shTint = c3(c.shadowTintCol);
        const Vec3 mk = c3(c.markingCol);
        Vec3 albedo = fur;
        float gloss = 0.08f; // matte soft-clay vinyl base!
        float specPow = 22.0f;
        float rimStr = 0.24f;
        bool isMetallic = false;

        switch (hit.part) {
        case kPartBodyId: {
            if (c.snoutTaper.w > 0.5f) {
                const Vec3 rel = p - v3(c.chest);
                const float lx = dot3(rel, v3(c.bx));
                const float ly = dot3(rel, v3(c.by));
                const float lz = dot3(rel, v3(c.bz));
                if (lz > 3.0f) {
                    const float bibD = std::hypot(lx / 10.5f, (ly + 1.0f) / 11.5f);
                    albedo = lerpColor(albedo, mk, (1.0f - smoothstep(0.75f, 1.05f, bibD)) * c.markingCol.w);
                }
            }
            if (c.tailInfo.w > 0.5f) {
                const Vec3 rel = p - v3(c.pelvis);
                const float lz = dot3(rel, v3(c.bz));
                if (lz < -2.0f) {
                    const float lx = dot3(rel, v3(c.bx));
                    const float ly = dot3(rel, v3(c.by));
                    const float rd2 = std::hypot(lx / 11.5f, (ly + 1.5f) / 8.8f);
                    albedo = lerpColor(albedo, {1.0f, 0.97f, 0.93f}, 1.0f - smoothstep(0.78f, 1.05f, rd2));
                }
            }
            break;
        }
        case kPartLegBase + 0:
        case kPartLegBase + 1:
        case kPartLegBase + 2:
        case kPartLegBase + 3: {
            if (c.browInfo.y > 0.5f) {
                const float sockH = c.legFlags.x;
                const float py = p.y - c.mouthExtra.w; // relative to pose.root.y so socks stay on paws mid-air!
                albedo = lerpColor(albedo, mk, 1.0f - smoothstep(sockH - 1.2f, sockH + 1.2f, py));
            }
            break;
        }
        case kPartTailId: {
            if (c.tailInfo.z > 0.5f) {
                albedo = lerpColor(albedo, mk, smoothstep(c.tailInfo.y - 0.08f, c.tailInfo.y + 0.08f, hit.segU));
            }
            break;
        }
        case kPartHeadId:
            albedo = evalHeadFurColor(hit.localPos, fur, mk);
            break;
        case kPartInnerEarId:
            albedo = c3(c.innerEarCol);
            break;
        case kPartFloppyId:
            albedo = lerpColor(fur, c3(c.floppyEarCol), 1.0f - smoothstep(-8.0f, 6.0f, hit.localPos.y));
            break;
        case kPartEyeLId:
        case kPartEyeRId: {
            const bool isL = (hit.part == kPartEyeLId);
            const Vec3 ec = isL ? eyeLC : eyeRC;
            const Vec3 eu = isL ? eyeLU : eyeRU;
            const Vec3 ev = isL ? eyeLV : eyeRV;
            const Vec3 rel = hit.localPos - ec;
            const float lx0 = dot3(rel, eu);
            const float ly0 = dot3(rel, ev);
            const float ang = (isL ? 1.0f : -1.0f) * c.eyeState.x;
            const float ca = std::cos(ang), sa = std::sin(ang);
            const float lx = lx0 * ca - ly0 * sa;
            const float ly = lx0 * sa + ly0 * ca;
            const float rx = std::max(0.5f, c.eyeGeom.z);
            const float ry = std::max(0.5f, c.eyeGeom.w);
            const float rNorm = std::hypot(lx / rx, ly / ry);
            const int irisMode = static_cast<int>(c.eyeExtra.x);
            if (irisMode == static_cast<int>(DogIrisMode::FullRing)) {
                albedo = lerpColor(c3(c.irisOuterCol), c3(c.irisInnerCol), smoothstep(0.35f, 0.90f, rNorm));
                const float pr = c.eyeExtra.z;
                if (rNorm < pr) albedo = c3(c.eyeFillCol);
            } else {
                albedo = c3(c.eyeFillCol);
                if (irisMode == static_cast<int>(DogIrisMode::LowerCrescent)) {
                    const float cD = std::hypot(lx / (rx * 0.72f), (ly + ry * 0.25f) / (ry * 0.50f));
                    albedo = lerpColor(albedo, c3(c.irisInnerCol), (1.0f - smoothstep(0.65f, 1.0f, cD)) * c.irisInnerCol.w);
                    const float pD = std::hypot(lx / (rx * 0.60f), (ly - ry * 0.08f) / (ry * 0.58f));
                    if (pD < 0.92f) albedo = c3(c.eyeFillCol);
                }
            }
            if (c.eyeRimCol.w > 0.1f && rNorm > 0.80f) {
                albedo = lerpColor(albedo, c3(c.eyeRimCol), smoothstep(0.80f, 0.98f, rNorm));
            }
            // Crisp un-mirrored anime key catchlight + lower-right glint!
            const float sp1 = std::hypot((lx + rx * 0.30f) / 1.45f, (ly - ry * 0.30f) / 1.45f);
            const float sp2 = std::hypot((lx - rx * 0.28f) / 0.65f, (ly + ry * 0.26f) / 0.65f);
            albedo = lerpColor(albedo, {1, 1, 1}, clamp01((1.0f - smoothstep(0.6f, 1.05f, sp1)) * 0.98f +
                                                         (1.0f - smoothstep(0.6f, 1.05f, sp2)) * 0.78f));
            gloss = 0.85f;
            specPow = 64.0f;
            rimStr = 0.10f;
            break;
        }
        case kPartNoseId:
            albedo = c3(c.noseCol);
            gloss = 0.62f;
            specPow = 44.0f;
            rimStr = 0.14f;
            break;
        case kPartTongueId: {
            albedo = {0.96f, 0.51f, 0.60f};
            const float crease = 1.0f - smoothstep(0.25f, 0.75f, std::abs(hit.localPos.x));
            albedo = lerpColor(albedo, {0.82f, 0.34f, 0.44f}, crease * 0.55f);
            gloss = 0.32f;
            specPow = 28.0f;
            break;
        }
        case kPartMouthCavId:
            albedo = {0.42f, 0.13f, 0.20f};
            gloss = 0.04f;
            rimStr = 0.05f;
            break;
        case kPartCollarId:
            albedo = c3(c.collarCol);
            gloss = 0.22f;
            specPow = 26.0f;
            break;
        case kPartAccMetalId: {
            albedo = c3(c.accAccentCol);
            // Tiny crisp bell slot on bottom front
            if (static_cast<int>(c.earExtra.w) == static_cast<int>(DogAccessoryKind::CollarBell) &&
                hit.localPos.y < -1.0f && std::abs(hit.localPos.x) < 0.75f && hit.localPos.z < -2.2f) {
                albedo = {0.22f, 0.16f, 0.08f};
            }
            gloss = 0.90f;
            specPow = 54.0f;
            isMetallic = true;
            break;
        }
        case kPartAccClothId: {
            albedo = c3(c.collarCol);
            const int kind = static_cast<int>(c.earExtra.w);
            if (kind == static_cast<int>(DogAccessoryKind::BowtieCollar)) {
                albedo = c3(c.accAccentCol);
            } else if (kind == static_cast<int>(DogAccessoryKind::Bandana)) {
                // Smooth anti-aliased cream border trim + soft polka dots
                const float dy = hit.localPos.y;
                const float t = clamp01(dy / 12.6f);
                const float hw = lerpf(10.6f, 1.2f, t);
                const float edgeD = hw - std::abs(hit.localPos.x);
                const float trimW = 1.0f - smoothstep(1.15f, 1.75f, edgeD);
                albedo = lerpColor(albedo, c3(c.accAccentCol), trimW);
                const float dotU = std::fmod(std::abs(hit.localPos.x + 20.0f), 4.6f) - 2.3f;
                const float dotV = std::fmod(std::abs(dy + 20.0f), 4.2f) - 2.1f;
                const float dotW = (1.0f - smoothstep(0.65f, 1.02f, std::hypot(dotU, dotV))) *
                                   smoothstep(1.8f, 2.5f, dy) * (1.0f - smoothstep(9.2f, 10.2f, dy)) *
                                   smoothstep(1.6f, 2.3f, edgeD);
                albedo = lerpColor(albedo, c3(c.accPatternCol), dotW * 0.80f);
            }
            gloss = 0.10f;
            break;
        }
        }

        // 3-tap 3D SDF ambient occlusion — softly shades chin, ear base, leg seams & collar!
        float ao = 1.0f;
        const float ao1 = mapDistOnly(p + n * 2.2f);
        const float ao2 = mapDistOnly(p + n * 5.2f);
        ao = clamp01(1.0f - (std::max(0.0f, 2.2f - ao1) * 0.20f + std::max(0.0f, 5.2f - ao2) * 0.08f));
        ao = lerpf(0.60f, 1.0f, ao);

        // Soft studio clay lighting (inspired by Fluent Emoji 3D / vinyl toys)
        const Vec3 L = norm3({-0.38f, 0.72f, 0.58f});
        const Vec3 V = rd * -1.0f;
        const float ndl = dot3(n, L);
        const float wrapDiff = clamp01((ndl + 0.42f) / 1.42f);
        const float celStep = smoothstep(0.02f, 0.42f, ndl);
        const float hemi = clamp01(n.y * 0.5f + 0.5f);

        const Vec3 keyLight{1.04f, 1.02f, 0.99f};
        Vec3 lightMix = lerpColor(shTint * 0.92f + Vec3{0.08f, 0.08f, 0.10f},
                                  keyLight,
                                  wrapDiff * 0.58f + celStep * 0.42f);
        // Gentle hemisphere sky lift keeps pure-white Samoyed luminous & crisp
        lightMix = lightMix + Vec3{0.07f, 0.08f, 0.11f} * hemi;
        lightMix = lightMix * ao;

        Vec3 lit = isMetallic ? (mul3(albedo, lightMix) * 1.08f) : mul3(albedo, lightMix);

        // Velvety fresnel rim light separating fur & dark Husky coat against desktop backgrounds
        const float ndv = clamp01(dot3(n, V));
        const float rim = std::pow(1.0f - ndv, 2.6f) * rimStr * (0.45f + 0.55f * hemi);
        lit = lit + lerpColor({1.0f, 1.0f, 1.0f}, albedo, 0.25f) * rim;

        const bool isFurPart = (hit.part == kPartBodyId ||
                                (hit.part >= kPartLegBase && hit.part < kPartTailId) ||
                                hit.part == kPartTailId ||
                                hit.part == kPartHeadId);
        if (isFurPart && c.furStyle.w > 0.01f) {
            const float velvet = std::pow(1.0f - ndv, 1.8f) * c.furStyle.w * (0.5f + 0.5f * hemi);
            lit = lit + lerpColor({1.0f, 1.0f, 1.0f}, albedo, 0.35f) * velvet;
        }

        // Soft specular highlight (matte vinyl vs glossy eyes/wet nose/gold bell)
        const Vec3 H = norm3(L + V, L);
        const float spec = std::pow(clamp01(dot3(n, H)), specPow) * gloss;
        lit = lit + Vec3{1.0f, 1.0f, 1.0f} * spec;

        return sat3(lit);
    }
};

} // namespace

void packDogSdf3DCmd(const DogBreedSpec& spec, const DogPose& pose, const SolvedDog& rig,
                     const DogSdfPackOptions& opts, gpu::GpuDogSdf3DCmd& out) {
    out = {};
    const float effScale = std::max(0.15f, opts.scale * opts.dpiScale);
    out.viewInfo = {static_cast<float>(opts.viewW), static_cast<float>(opts.viewH), opts.origin.x, opts.origin.y};
    out.camInfo = {effScale, 0.0f, pose.shadowAlpha, pose.shadowScale}; // floorY stays grounded at y=0
    out.miscInfo = {opts.stickerBorderW, clamp01(opts.globalAlpha), 0.0f, kHeadScale};

    const float rs = spec.bodyRadiusScale;
    const Vec3 neckEnd = lerp3(rig.chest, rig.head, 0.72f);
    out.pelvis = f4(rig.pelvis, 13.8f * rs);
    out.mid = f4(rig.mid, 14.4f * rs);
    out.chest = f4(rig.chest, 14.2f * rs);
    out.neckEnd = f4(neckEnd, 11.0f * rs);
    out.bx = f4(norm3(rig.bx, {1, 0, 0}));
    out.by = f4(norm3(rig.by, {0, 1, 0}));
    out.bz = f4(norm3(rig.bz, {0, 0, 1}));

    const DogHeadSculpt& sc = spec.sculpt;
    if (sc.ruffCenterR > 0.0f) {
        out.ruffCenter = f4(rig.chest + v3(out.by) * sc.ruffOffset.y + v3(out.bz) * sc.ruffOffset.z, sc.ruffCenterR);
    }
    if (sc.ruffSideR > 0.0f) {
        out.ruffSideL = f4(rig.chest + v3(out.bx) * sc.ruffSideX + v3(out.by) * (sc.ruffOffset.y - 0.5f) +
                           v3(out.bz) * (sc.ruffOffset.z - 1.2f), sc.ruffSideR);
        out.ruffSideR = f4(rig.chest - v3(out.bx) * sc.ruffSideX + v3(out.by) * (sc.ruffOffset.y - 0.5f) +
                           v3(out.bz) * (sc.ruffOffset.z - 1.2f), sc.ruffSideR);
    }
    if (sc.maneLowR > 0.0f) {
        out.maneLowL = f4(rig.chest + v3(out.bx) * sc.maneLowOffset.x + v3(out.by) * sc.maneLowOffset.y +
                          v3(out.bz) * sc.maneLowOffset.z, sc.maneLowR);
        out.maneLowR = f4(rig.chest - v3(out.bx) * sc.maneLowOffset.x + v3(out.by) * sc.maneLowOffset.y +
                          v3(out.bz) * sc.maneLowOffset.z, sc.maneLowR);
    }
    if (sc.rumpPuffR > 0.0f) {
        out.rumpL = f4(rig.pelvis - v3(out.bz) * 5.2f + v3(out.bx) * 6.0f, sc.rumpPuffR);
        out.rumpR = f4(rig.pelvis - v3(out.bz) * 5.2f - v3(out.bx) * 6.0f, sc.rumpPuffR);
    }

    for (int i = 0; i < 4; ++i) {
        out.legHip[i] = f4(rig.legHip[i], i < 2 ? spec.legRTopFront : spec.legRTopRear);
        out.legKnee[i] = f4(rig.legKnee[i], lerpf(i < 2 ? spec.legRTopFront : spec.legRTopRear, spec.legRPaw, 0.5f));
        out.legPaw[i] = f4(rig.legPaw[i], spec.legRPaw);
        out.legFoot[i] = f4(rig.legFoot[i], spec.legRPaw);
    }
    out.legFlags = {spec.pawOffsetY + 2.8f, spec.legRPaw, spec.legRTopFront, spec.legRTopRear};

    const int segCount = (spec.tailKind == DogTailKind::BobtailNub) ? 3 : 6;
    for (int i = 0; i <= segCount; ++i) {
        const float u = static_cast<float>(i) / static_cast<float>(segCount);
        out.tailPts[i] = f4(sampleTailPolyline(rig.tail, u), dogTailRadius(spec, u));
    }
    out.tailInfo = {static_cast<float>(segCount), 0.72f,
                    spec.marking.hasLightTailTip ? 1.0f : 0.0f,
                    spec.marking.hasRumpPatch ? 1.0f : 0.0f};

    out.headPos = f4(rig.head);
    out.hx = f4(norm3(rig.hx, {1, 0, 0}));
    out.hy = f4(norm3(rig.hy, {0, 1, 0}));
    out.hz = f4(norm3(rig.hz, {0, 0, 1}));
    out.craniumR = f4(sc.craniumR, sc.skullBlendK);
    out.snoutOff = f4(sc.snoutOffset, sc.snoutPitch);
    out.snoutR = f4(sc.snoutR, sc.snoutRoundness);
    out.snoutTaper = {sc.snoutTaperX, sc.snoutTaperY, sc.earMelt, spec.marking.hasChestBib ? 1.0f : 0.0f};
    out.cheekOff = f4(sc.cheekOffset, static_cast<float>(spec.earKind));
    out.cheekR = f4(sc.cheekR, pose.earPitch);

    // Upright ear anchor / tip parameters matching breed silhouette
    float bX = 12.6f, bY = 12.2f, bZ = -0.8f, rB = 7.4f;
    float tX = 18.6f, tY = 30.8f, tZ = 2.0f, rT = 1.9f, thR = 0.60f;
    switch (spec.earKind) {
    case DogEarKind::FluffyUpright: // Samoyed thick plush rounded-triangle wide-set ears
        bX = 13.8f; bY = 13.0f; bZ = -1.1f; rB = 8.2f;
        tX = 19.0f; tY = 28.4f; tZ = 0.5f;  rT = 2.8f; thR = 0.80f;
        break;
    case DogEarKind::CorgiRadar:
        bX = 14.0f; bY = 10.6f; bZ = -1.6f; rB = 9.2f;
        tX = 27.6f; tY = 34.4f; tZ = 0.8f;  rT = 3.6f; thR = 0.56f;
        break;
    case DogEarKind::WolfHighUpright:
        bX = 10.6f; bY = 13.6f; bZ = -0.6f; rB = 7.0f;
        tX = 14.2f; tY = 33.4f; tZ = 1.6f;  rT = 1.8f; thR = 0.62f;
        break;
    default:
        break;
    }
    out.earBase = {bX, bY, bZ, rB};
    out.earTip = {tX, tY, tZ, rT};
    out.earExtra = {pose.earSplay, pose.earFlop, thR, static_cast<float>(spec.accessory.kind)};

    const float flopOut = clampf(pose.earFlop, -0.4f, 1.2f) * 5.8f;
    const float flopLift = clampf(pose.earFlop, -0.4f, 1.2f) * 6.8f;
    out.flopBase = {17.6f, 12.4f, -1.0f, 4.8f};
    out.flopMid = {21.2f + flopOut * 0.45f, -0.5f + flopLift * 0.45f, 1.8f, 6.2f};
    out.flopTip = {23.2f + flopOut, -12.6f + flopLift, 4.2f, 4.8f};

    // 3D neck collar frame placed cleanly between chest ruff and head (proud enough to show color band!)
    const Vec3 cPos = lerp3(rig.chest, rig.head, 0.56f) + v3(out.by) * 1.6f;
    const Vec3 cAxis = norm3(rig.head - rig.chest, v3(out.by));
    Vec3 cFwd = v3(out.bz) - cAxis * dot3(v3(out.bz), cAxis);
    cFwd = norm3(cFwd, v3(out.hz));
    out.collarPos = f4(cPos, (12.6f + sc.collarRadiusPad) * rs);
    out.collarAxis = f4(cAxis, 2.55f);
    out.collarFwd = f4(cFwd, static_cast<float>(spec.marking.faceMask));
    out.collarCol = f4c(spec.accessory.primary);
    out.accAccentCol = f4c(spec.accessory.accent);
    out.accPatternCol = f4c(spec.accessory.pattern);

    out.furCol = f4c(spec.fur);
    out.shadowTintCol = f4c(spec.shadowTint);
    out.markingCol = {spec.marking.primary.r, spec.marking.primary.g, spec.marking.primary.b, spec.marking.muzzleAlpha};
    out.innerEarCol = f4c(spec.innerEar);
    out.floppyEarCol = f4c(spec.floppyEarFill);

    const DogFaceSpec& fc = spec.face;
    out.eyeGeom = {fc.eyeAz, fc.eyeEl, fc.eyeRx, fc.eyeRy};
    out.eyeState = {fc.eyeSlantRad, pose.eyeOpen, pose.eyeHappy, pose.eyeDizzy};
    out.eyeExtra = {static_cast<float>(fc.irisMode), fc.eyeRimW, fc.pupilScale, pose.fxPhase};
    out.eyeFillCol = f4c(fc.eyeFill);
    out.eyeRimCol = f4c(fc.eyeRim);
    out.irisOuterCol = f4c(fc.irisOuter);
    out.irisInnerCol = f4c(fc.irisInner);

    out.browGeom = {fc.browAz, fc.browEl, fc.browRx, fc.browRy};
    out.browInfo = {static_cast<float>(fc.browKind), spec.marking.hasPawSocks ? 1.0f : 0.0f,
                    static_cast<float>(fc.noseShape), fc.lipCornerDots ? 1.0f : 0.0f};
    out.browCol = f4c(fc.browColor);

    out.noseGeom = {fc.noseEl, fc.noseRx, fc.noseRy, fc.mouthEl};
    out.noseCol = f4c(fc.noseColor);
    out.mouthGeom = {pose.mouthOpen, pose.tongueOut, fc.smileHalfW, fc.smileDip};
    out.mouthExtra = {fc.smileCornerLift, fc.smileLineW, fc.tongueWidthScale, pose.root.y}; // .w = rootY for paw socks
    out.mouthCol = f4c(fc.mouthLine);
    out.blushGeom = {fc.blushAz, fc.blushEl, fc.blushRx, fc.blushRy};
    out.blushCol = f4c(fc.blush);
    out.furStyle = {sc.bodyFurAmp, sc.ruffTailFurAmp, sc.furFreq, sc.furVelvet};
    out.cheekFluff = {sc.upperCheekOffset.x, sc.upperCheekOffset.y, sc.upperCheekR, sc.earScoopScale};

    // Tight group bounding spheres for super fast CPU & GPU culling
    Vec3 bodyC = rig.chest;
    float bodyR = 16.0f * rs;
    expandSphere(bodyC, bodyR, rig.pelvis, 15.0f * rs);
    expandSphere(bodyC, bodyR, rig.mid, 15.5f * rs);
    expandSphere(bodyC, bodyR, neckEnd, 12.5f * rs);
    if (sc.ruffCenterR > 0.0f) expandSphere(bodyC, bodyR, v3(out.ruffCenter), sc.ruffCenterR + 2.0f);
    if (sc.ruffSideR > 0.0f) {
        expandSphere(bodyC, bodyR, v3(out.ruffSideL), sc.ruffSideR + 2.0f);
        expandSphere(bodyC, bodyR, v3(out.ruffSideR), sc.ruffSideR + 2.0f);
    }
    if (sc.maneLowR > 0.0f) {
        expandSphere(bodyC, bodyR, v3(out.maneLowL), sc.maneLowR + 2.0f);
        expandSphere(bodyC, bodyR, v3(out.maneLowR), sc.maneLowR + 2.0f);
    }
    if (sc.rumpPuffR > 0.0f) {
        expandSphere(bodyC, bodyR, v3(out.rumpL), sc.rumpPuffR + 2.0f);
        expandSphere(bodyC, bodyR, v3(out.rumpR), sc.rumpPuffR + 2.0f);
    }
    out.bodyBound = f4(bodyC, bodyR + sc.ruffTailFurAmp + 2.5f);

    Vec3 legsC = rig.legFoot[0];
    float legsR = spec.legRPaw + 2.0f;
    for (int i = 0; i < 4; ++i) {
        expandSphere(legsC, legsR, rig.legHip[i], out.legHip[i].w + 2.0f);
        expandSphere(legsC, legsR, rig.legKnee[i], out.legKnee[i].w + 2.0f);
        expandSphere(legsC, legsR, rig.legPaw[i], spec.legRPaw + 2.0f);
        expandSphere(legsC, legsR, rig.legFoot[i], spec.legRPaw + 2.5f);
    }
    out.legsBound = f4(legsC, legsR + sc.bodyFurAmp + 2.0f);

    Vec3 tailC = v3(out.tailPts[0]);
    float tailR = out.tailPts[0].w + 2.0f;
    for (int i = 1; i <= segCount; ++i) {
        expandSphere(tailC, tailR, v3(out.tailPts[i]), out.tailPts[i].w + 2.0f);
    }
    out.tailBound = f4(tailC, tailR + sc.ruffTailFurAmp + 2.5f);

    Vec3 headC = rig.head;
    float headR = std::max(sc.craniumR.x, std::max(sc.craniumR.y, sc.craniumR.z)) * kHeadScale + 4.0f;
    expandSphere(headC, headR, rig.snoutPos, 14.0f * kHeadScale);
    if (sc.cheekR.x > 0.0f) {
        expandSphere(headC, headR, rig.head + v3(out.hx) * sc.cheekOffset.x + v3(out.hy) * sc.cheekOffset.y,
                     std::max(sc.cheekR.x, sc.cheekR.y) + 2.0f);
        expandSphere(headC, headR, rig.head - v3(out.hx) * sc.cheekOffset.x + v3(out.hy) * sc.cheekOffset.y,
                     std::max(sc.cheekR.x, sc.cheekR.y) + 2.0f);
    }
    if (sc.upperCheekR > 0.0f) {
        expandSphere(headC, headR, rig.head + v3(out.hx) * sc.upperCheekOffset.x + v3(out.hy) * sc.upperCheekOffset.y,
                     sc.upperCheekR + 2.0f);
        expandSphere(headC, headR, rig.head - v3(out.hx) * sc.upperCheekOffset.x + v3(out.hy) * sc.upperCheekOffset.y,
                     sc.upperCheekR + 2.0f);
    }
    expandSphere(headC, headR, rig.earLTip, 8.0f);
    expandSphere(headC, headR, rig.earRTip, 8.0f);
    out.headBound = f4(headC, headR + sc.ruffTailFurAmp + 2.5f);

    Vec3 allC = bodyC;
    float allR = out.bodyBound.w;
    expandSphere(allC, allR, legsC, out.legsBound.w);
    expandSphere(allC, allR, tailC, out.tailBound.w);
    expandSphere(allC, allR, headC, out.headBound.w);
    out.allBound = f4(allC, allR + 3.0f);
}

void renderDogSdf3DCpu(Canvas2D& canvas, const gpu::GpuDogSdf3DCmd& cmd) {
    const int cw = canvas.width();
    const int ch = canvas.height();
    if (cw <= 0 || ch <= 0) return;

    const float effScale = std::max(0.15f, cmd.camInfo.x);
    const float borderW = cmd.miscInfo.x;
    const float gAlpha = clamp01(cmd.miscInfo.y);
    const float pxWorld = 1.0f / effScale;

    // Tight screen-space bounding box of dog + border + airborne-expanded ground shadow
    const ProjPt ab = project22(v3(cmd.allBound));
    const float airPad = std::max(0.0f, cmd.mouthExtra.w) * 1.15f;
    const float padR = (cmd.allBound.w + borderW + 18.0f + airPad) * effScale;
    const int x0 = std::clamp(static_cast<int>(std::floor(cmd.viewInfo.z + ab.x * effScale - padR)), 0, cw);
    const int x1 = std::clamp(static_cast<int>(std::ceil(cmd.viewInfo.z + ab.x * effScale + padR)), 0, cw);
    const int y0 = std::clamp(static_cast<int>(std::floor(cmd.viewInfo.w + ab.y * effScale - padR)), 0, ch);
    const int y1 = std::clamp(static_cast<int>(std::ceil(cmd.viewInfo.w + ab.y * effScale + padR)), 0, ch);
    if (x0 >= x1 || y0 >= y1) return;

    const DogEvalCtx ctx(cmd);
    const Vec3 rd{0.0f, -kRigSE, -kRigCE};
    const Vec3 allC = v3(cmd.allBound);
    const float boundR = cmd.allBound.w + borderW + 1.5f;
    const float boundR2 = boundR * boundR;
    uint8_t* dst = canvas.data();

    auto renderRows = [&](int rowBegin, int rowEnd) {
        for (int py = rowBegin; py < rowEnd; ++py) {
            const float v = (static_cast<float>(py) + 0.5f - cmd.viewInfo.w) / effScale;
            const float roy = -v * kRigCE;
            const float roz =  v * kRigSE;
            uint8_t* rowPtr = dst + static_cast<size_t>(py * cw + x0) * 4;

            for (int px = x0; px < x1; ++px, rowPtr += 4) {
                const float u = (static_cast<float>(px) + 0.5f - cmd.viewInfo.z) / effScale;
                const Vec3 ro{u, roy, roz};

                // Composite soft 3D ground contact shadow underneath dog & sticker border
                float shA = 0.0f;
                const float tFloor = (ro.y - cmd.camInfo.y) / kRigSE;
                if (tFloor > -200.0f && tFloor < 400.0f) {
                    const Vec3 pg{ro.x, cmd.camInfo.y, ro.z + rd.z * tFloor};
                    shA = ctx.calcShadowAtGround(pg);
                }

                float outR = 0.0f, outG = 0.0f, outB = 0.0f, outA = shA;

                const Vec3 oc = ro - allC;
                const float b = dot3(oc, rd);
                const float hSq = b * b - (dot3(oc, oc) - boundR2);
                if (hSq >= 0.0f) {
                    const float hs = std::sqrt(hSq);
                    float t = -b - hs;
                    const float tEnd = -b + hs;
                    float minDist = 1e9f;
                    bool hit = false;

                    float tHit = t;
                    float closestT = t;
                    for (int step = 0; step < 54 && t <= tEnd; ++step) {
                        const Vec3 p = ro + rd * t;
                        const float cd = ctx.mapDistOnly(p);
                        if (cd < minDist) {
                            minDist = cd;
                            closestT = t;
                        }
                        if (cd < 0.04f) {
                            hit = true;
                            tHit = t;
                            break;
                        }
                        const float stepMul = ((cmd.furStyle.y > 0.05f || cmd.furStyle.x > 0.05f) && cd < 4.5f) ? 0.78f : 0.92f;
                        t += std::max(cd * stepMul, 0.14f);
                    }

                    // Crisp anti-aliased #F6F6F3 die-cut white sticker halo
                    const float haloCov = 1.0f - smoothstep(borderW - pxWorld * 0.85f, borderW + pxWorld * 0.85f, minDist);
                    if (haloCov > 0.002f) {
                        outR = kStickerR * haloCov + outR * (1.0f - haloCov);
                        outG = kStickerG * haloCov + outG * (1.0f - haloCov);
                        outB = kStickerB * haloCov + outB * (1.0f - haloCov);
                        outA = haloCov + outA * (1.0f - haloCov);
                    }

                    const float silCov = hit ? 1.0f : (1.0f - smoothstep(0.0f, pxWorld * 0.85f, minDist));
                    if (silCov > 0.01f) {
                        const Vec3 p = ro + rd * (hit ? tHit : closestT);
                        const HitInfo hitInfo = ctx.mapScene(p);
                        const Vec3 n = ctx.calcNormal(p);
                        const Vec3 col = ctx.shadeHit(p, n, hitInfo, rd);
                        outR = col.x * silCov + outR * (1.0f - silCov);
                        outG = col.y * silCov + outG * (1.0f - silCov);
                        outB = col.z * silCov + outB * (1.0f - silCov);
                        outA = silCov + outA * (1.0f - silCov);
                    }
                }

                outA *= gAlpha;
                if (outA <= 0.002f) continue;
                outR *= gAlpha;
                outG *= gAlpha;
                outB *= gAlpha;

                // Premultiplied src-over onto existing canvas pixel (preserves rear FX!)
                const float invA = 1.0f - outA;
                const float dB = rowPtr[0] * (1.0f / 255.0f);
                const float dG = rowPtr[1] * (1.0f / 255.0f);
                const float dR = rowPtr[2] * (1.0f / 255.0f);
                const float dA = rowPtr[3] * (1.0f / 255.0f);
                const float fA = clamp01(outA + dA * invA);
                const float fR = std::min(fA, clamp01(outR + dR * invA));
                const float fG = std::min(fA, clamp01(outG + dG * invA));
                const float fB = std::min(fA, clamp01(outB + dB * invA));
                rowPtr[0] = static_cast<uint8_t>(std::lround(fB * 255.0f));
                rowPtr[1] = static_cast<uint8_t>(std::lround(fG * 255.0f));
                rowPtr[2] = static_cast<uint8_t>(std::lround(fR * 255.0f));
                rowPtr[3] = static_cast<uint8_t>(std::lround(fA * 255.0f));
            }
        }
    };

    const int activeArea = (x1 - x0) * (y1 - y0);
    if (activeArea > 20000 && (y1 - y0) >= 64) {
        constexpr int kThreads = 4;
        std::vector<std::future<void>> futs;
        futs.reserve(kThreads - 1);
        const int span = y1 - y0;
        for (int ti = 0; ti < kThreads - 1; ++ti) {
            const int rb = y0 + (span * ti) / kThreads;
            const int re = y0 + (span * (ti + 1)) / kThreads;
            futs.push_back(std::async(std::launch::async, [&, rb, re]() { renderRows(rb, re); }));
        }
        renderRows(y0 + (span * (kThreads - 1)) / kThreads, y1);
        for (auto& f : futs) f.get();
    } else {
        renderRows(y0, y1);
    }
}

} // namespace ac
