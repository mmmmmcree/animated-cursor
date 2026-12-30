#pragma once

#include "canvas2d.h"
#include "math_utils.h"
#include "types.h"
#include <array>
#include <cmath>
#include <cstdint>
#include <string_view>
#include <vector>

namespace ac {

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;

    constexpr Vec3() = default;
    constexpr Vec3(float x_, float y_, float z_) : x(x_), y(y_), z(z_) {}

    constexpr Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    constexpr Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    constexpr Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
    constexpr Vec3 operator/(float s) const { return {x / s, y / s, z / s}; }
    Vec3& operator+=(const Vec3& o) { x += o.x; y += o.y; z += o.z; return *this; }
    Vec3& operator-=(const Vec3& o) { x -= o.x; y -= o.y; z -= o.z; return *this; }
};

inline float dot3(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

inline Vec3 cross3(const Vec3& a, const Vec3& b) {
    return {
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x
    };
}

inline float len3(const Vec3& v) {
    return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
}

inline Vec3 norm3(const Vec3& v, const Vec3& fallback = {0.0f, 0.0f, 1.0f}) {
    float l = len3(v);
    return (l > 1e-6f) ? (v / l) : fallback;
}

inline Vec3 lerp3(const Vec3& a, const Vec3& b, float t) {
    return {lerpf(a.x, b.x, t), lerpf(a.y, b.y, t), lerpf(a.z, b.z, t)};
}

inline Vec3 quadBez3(const Vec3& p0, const Vec3& p1, const Vec3& p2, float t) {
    float u = 1.0f - t;
    return p0 * (u * u) + p1 * (2.0f * u * t) + p2 * (t * t);
}

inline Vec3 rotateAroundAxis3(const Vec3& v, const Vec3& axis, float angle) {
    float c = std::cos(angle);
    float s = std::sin(angle);
    float k = dot3(v, axis) * (1.0f - c);
    Vec3 cr = cross3(axis, v);
    return v * c + cr * s + axis * k;
}

// 22-degree elevated orthographic projection (matches CatCursor CatRig).
constexpr float kRigElevRad = 22.0f * 3.14159265358979323846f / 180.0f;
inline const float kRigSE = std::sin(kRigElevRad);
inline const float kRigCE = std::cos(kRigElevRad);

struct ProjPt {
    float x = 0.0f;
    float y = 0.0f;
    float depth = 0.0f;
};

inline ProjPt project22(const Vec3& p) {
    return {p.x, p.z * kRigSE - p.y * kRigCE, p.z * kRigCE + p.y * kRigSE};
}

struct IK2BoneResult {
    Vec3 knee{};
    Vec3 paw{};
};

IK2BoneResult solve2BoneIK(const Vec3& hip, const Vec3& target, float l1, float l2, const Vec3& pole);

// Canonical 9 part channels used by smooth-min SDF rigs.
enum RigPart : uint8_t {
    kPartBody  = 0,
    kPartLegFL = 1,
    kPartLegFR = 2,
    kPartLegBL = 3,
    kPartLegBR = 4,
    kPartTail  = 5,
    kPartSkull = 6,
    kPartEarL  = 7,
    kPartEarR  = 8,
    kPartCount = 9
};

struct RigPartGroup {
    uint8_t part = 0;
    int first = 0;
    int last = 0;
    int rimMode = 0; // 0=none, 1=limb/tail, 2=skull, 3=ear
    float blendK = 0.0f; // >0 stamps each atom solo with smooth-min instead of chaining convex hulls
};

// Reusable smooth-min SDF ellipsoid rig engine with Marching Squares contours,
// soft multi-layer projected contact shadow, and 3D depth-tested internal rim lines.
class SdfRigEngine {
public:
    static constexpr int kMaxAtoms = 160;
    static constexpr int kDirs = 48;

    void clear();

    int addCovEllipsoid(uint8_t part, const Vec3& pos,
                        float cxx, float cxy, float cxz, float cyy, float cyz, float czz,
                        float floorY = 0.0f, bool hasFloor = false);

    int addSphere(uint8_t part, const Vec3& pos, float r, float floorY = 0.0f, bool hasFloor = false);

    int addEllipsoid(uint8_t part, const Vec3& pos,
                     const Vec3& axX, const Vec3& axY, const Vec3& axZ,
                     float rx, float ry, float rz,
                     float floorY = 0.0f, bool hasFloor = false);

    void addPartGroup(uint8_t part, int first, int last, int rimMode, float blendK = 0.0f);

    void computeSupport(int dirStep);

    void buildField(float scale, int dirStep, float rootY, float upFactor,
                    float pelvisY, float rootRoll, float earMelt,
                    Vec2 earTipL2D, Vec2 earTipR2D, int chestAtomIdx,
                    bool enableCrouchBlend = true);

    void extractContours(const std::vector<float>& field, float isoLevel,
                         int smoothPasses, Path2D& outPath,
                         const std::array<int, 4>* bbox = nullptr) const;

    void extractLoops(const std::vector<float>& field, float isoLevel, int smoothPasses,
                      std::vector<std::vector<Vec2>>& outLoops,
                      const std::array<int, 4>* bbox = nullptr) const;

    void drawShadow(Canvas2D& canvas, float shadowAlpha, float shadowScale,
                    const Vec3& rootPos, bool hiRes) const;

    void drawRim(Canvas2D& canvas, ColorF rimColor, float scale,
                 Vec2 earTipL2D, Vec2 earTipR2D) const;

    float depthAt(float x, float y, uint32_t excludePartMask) const;
    float atomDepthAt(int atomIdx, float x, float y) const;

    int atomCount() const { return count_; }
    const std::vector<float>& combinedField() const { return combined_; }
    const std::vector<float>& partField(uint8_t part) const { return parts_[part]; }
    int gridW() const { return gridW_; }
    int gridH() const { return gridH_; }
    float originX() const { return originX_; }
    float originY() const { return originY_; }
    float cellSize() const { return cellSize_; }

private:
    void initGrid(float scale);
    void capsuleMinTo(std::vector<float>& field, int a, int b, int dirStep, float smoothK, float shrink = 0.0f);
    void boxSmooth(std::vector<float>& field, int passes, const std::array<int, 4>* bbox = nullptr);
    std::array<int, 4> partBBox(uint8_t part) const;

    int count_ = 0;
    std::vector<RigPartGroup> groups_;

    std::array<uint8_t, kMaxAtoms> part_{};
    std::array<float, kMaxAtoms> sx_{}, sy_{}, sz_{}, worldY_{};
    std::array<float, kMaxAtoms> eXX_{}, eXY_{}, eYY_{};
    std::array<float, kMaxAtoms> tX_{}, tY_{};
    std::array<float, kMaxAtoms> iXX_{}, iXY_{}, iYY_{};
    std::array<float, kMaxAtoms> dKX_{}, dKY_{}, dC_{};
    std::array<float, kMaxAtoms> maxR2_{}, sumR_{}, radAvg_{};
    // Shadow projection params
    std::array<float, kMaxAtoms> shX_{}, shZ_{};
    std::array<float, kMaxAtoms> shXX_{}, shXZ_{}, shZZ_{}, shRad_{};

    // Support tables (count_ * kDirs)
    std::vector<float> supX_, supY_, supD_, supSh_;
    std::array<float, kDirs> cosD_{}, sinD_{};
    bool dirsInit_ = false;

    // Marching squares grid
    int gridW_ = 0, gridH_ = 0;
    float originX_ = 0.0f, originY_ = 0.0f, cellSize_ = 1.0f;
    std::array<std::vector<float>, kPartCount> parts_{};
    std::array<bool, kPartCount> partUsed_{};
    std::vector<float> combined_;
    std::vector<float> combinedRaw_;
    mutable std::vector<float> smoothTmp_;
    mutable std::vector<int> msNext_;
};

// Projects 2D decal coordinates onto a 3D ellipsoid skull with depth occlusion.
struct SkullDecalPt {
    float u = 0.0f;
    float v = 0.0f;
    float facing = 0.0f;
    bool ok = false;
};

struct SkullDecalProjector {
    const SdfRigEngine* rig = nullptr;
    Vec3 headPos{};
    Vec3 axX{1, 0, 0};
    Vec3 axY{0, 1, 0};
    Vec3 axZ{0, 0, 1};
    Vec3 skullR{26, 20, 21.5f};
    float headScale = 0.8f;
    float depthBias = 0.3f;
    int occluderAtom = -1;
    float occluderBias = 1.2f;
    Vec3 originLocal{};
    Vec3 tangentU{};
    Vec3 tangentV{};

    void setup(const SdfRigEngine& engine, const Vec3& head,
               const Vec3& hx, const Vec3& hy, const Vec3& hz,
               const Vec3& radii, float headSc, float az, float el, float bias = 0.3f);

    SkullDecalPt map(float dx, float dy) const;
};

void drawDecalCurve(Canvas2D& canvas, const std::vector<SkullDecalPt>& pts,
                    bool closed, float width, float minWidth, ColorF color);

// Draws a 3D surface-projected curved ribbon band across an ellipsoid/tube (for tabby stripes, markings).
template <typename SampleFn>
inline void appendProjectedBand(Path2D& path, const SdfRigEngine& rig,
                                SampleFn sampleFn, float halfWidth,
                                int segments, float depthBias, bool taper = true) {
    struct BandSample {
        float k = 0.0f;
        Vec3 p{};
        Vec3 n{};
        Vec3 t{};
        ProjPt q{};
        int rejected = 0; // 0=ok, 1=backface, 2=occluded
    };
    auto eval = [&](float k) -> BandSample {
        auto [p, n, t] = sampleFn(k);
        ProjPt q = project22(p);
        int rej = 0;
        if (n.y * kRigSE + n.z * kRigCE < -0.12f) rej = 1;
        else if (rig.depthAt(q.x, q.y, 0u) > q.depth + depthBias) rej = 2;
        return {k, p, n, t, q, rej};
    };
    auto bisectEdge = [&](BandSample okS, BandSample badS) -> std::pair<BandSample, bool> {
        for (int i = 0; i < 4; ++i) {
            BandSample mid = eval((okS.k + badS.k) * 0.5f);
            if (mid.rejected) badS = mid;
            else okS = mid;
        }
        return {okS, badS.rejected == 2};
    };

    std::vector<BandSample> run;
    bool cutStart = false;
    auto flush = [&](bool cutEnd) {
        size_t n = run.size();
        if (n < 2) { run.clear(); return; }
        std::vector<float> arc(n, 0.0f);
        for (size_t i = 1; i < n; ++i) {
            arc[i] = arc[i - 1] + std::hypot(run[i].q.x - run[i - 1].q.x, run[i].q.y - run[i - 1].q.y);
        }
        float total = arc.back();
        float fade = smoothstep(halfWidth * 1.4f, halfWidth * 4.0f, total);
        float tipLen = halfWidth * 4.0f;
        if (fade > 0.05f) {
            std::vector<Vec2> sideA(n), sideB(n);
            for (size_t i = 0; i < n; ++i) {
                float w = halfWidth * fade;
                if (taper) {
                    w *= std::pow(std::max(0.0f, 1.0f - run[i].k * run[i].k), 0.6f);
                    if (cutStart) w *= std::sqrt(std::min(1.0f, arc[i] / tipLen));
                    if (cutEnd) w *= std::sqrt(std::min(1.0f, (total - arc[i]) / tipLen));
                }
                ProjPt a = project22(run[i].p + run[i].t * w);
                ProjPt b = project22(run[i].p - run[i].t * w);
                sideA[i] = {a.x, a.y};
                sideB[i] = {b.x, b.y};
            }
            path.moveTo(sideA[0]);
            for (size_t i = 1; i < n; ++i) {
                Vec2 mid = (sideA[i - 1] + sideA[i]) * 0.5f;
                path.quadTo(sideA[i - 1], mid, 2);
            }
            path.lineTo(sideA.back());
            path.lineTo(sideB.back());
            for (int i = static_cast<int>(n) - 2; i >= 0; --i) {
                Vec2 mid = (sideB[i + 1] + sideB[i]) * 0.5f;
                path.quadTo(sideB[i + 1], mid, 2);
            }
            path.lineTo(sideB[0]);
            path.closePath();
        }
        run.clear();
    };

    bool hasPrev = false;
    BandSample prev{};
    for (int i = 0; i <= segments; ++i) {
        float k = static_cast<float>(i) / static_cast<float>(segments) * 2.0f - 1.0f;
        BandSample cur = eval(k);
        if (cur.rejected) {
            if (hasPrev && !prev.rejected) {
                auto [edge, cut] = bisectEdge(prev, cur);
                if (edge.k != prev.k) run.push_back(edge);
                flush(cut);
            }
        } else {
            if (hasPrev && prev.rejected) {
                auto [edge, cut] = bisectEdge(cur, prev);
                cutStart = cut;
                if (edge.k != cur.k) run.push_back(edge);
            } else if (!hasPrev) {
                cutStart = false;
            }
            run.push_back(cur);
        }
        prev = cur;
        hasPrev = true;
    }
    flush(false);
}

// ---------- Shared Die-Cut Sticker Comic FX (matching CatCursor aesthetic) ----------

constexpr uint32_t kStickerHex = 0xF6F6F3u;
inline ColorF stickerWhite(float a = 1.0f) { return ColorF::fromHex(kStickerHex, a); }

void drawStickerShape(Canvas2D& canvas, const Path2D& path, ColorF fill,
                      ColorF stroke, float strokeW, float haloPad = 2.6f);

void drawStickerZzz(Canvas2D& canvas, Vec2 head2D, float phase, float alpha,
                    ColorF color = ColorF{0.23f, 0.23f, 0.23f, 1.0f}, float scale = 1.0f);

void drawStickerHearts(Canvas2D& canvas, Vec2 head2D, float phase, float amount,
                       ColorF color = ColorF::fromHex(0xEAB73C), float scale = 1.0f);

void drawStickerMusicNotes(Canvas2D& canvas, Vec2 head2D, float phase, float amount,
                           ColorF color);

void drawOrbiting3DStars(Canvas2D& canvas, const Vec3& headPos3D, float phase,
                         float amount, bool frontLayer, ColorF color = ColorF::fromHex(0xEAB73C));

void drawPurrArcs(Canvas2D& canvas, Vec2 center2D, float spreadX, float phase,
                  float amount, ColorF color = ColorF::fromHex(0x8D8D8D));

void drawPawImpactRays(Canvas2D& canvas, Vec2 foot2D, float yawRad, float intensity);

void drawSpeechBubble(Canvas2D& canvas, Vec2 head2D, float headFacingX,
                      std::string_view word, float amount, float loud, int boilFrame,
                      float extraOffsetY = 0.0f, float scale = 1.0f);

void drawForeheadSpinner(Canvas2D& canvas, const SkullDecalProjector& proj,
                         float phase, float alpha, ColorF brightCol, ColorF darkCol,
                         float spinR = 7.4f, float spokeL = 5.4f, float spokeW = 3.5f);

} // namespace ac
