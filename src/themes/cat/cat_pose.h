#pragma once

#include "core/math_utils.h"
#include "core/sdf_rig.h"
#include <array>
#include <cmath>
#include <cstddef>

namespace ac {

constexpr float kDeg = kPi / 180.0f;

// Complete 3D articulated pose matching SpaceX-Vision/CatCursor (CatPose.rest).
struct CatPose {
    struct Root {
        float x = 0.0f, y = 0.0f, z = 0.0f;
        float yaw = 0.0f, pitch = 0.0f, roll = 0.0f;
        float pivotY = 0.0f;
        float squash = 1.0f;
    } root;

    struct Torso {
        float x = 0.0f, y = 25.0f, z = -15.0f;
        float roll = 0.0f;
    } pelvis{0.0f, 25.0f, -15.0f, 0.0f}, chest{0.0f, 27.0f, 13.0f, 0.0f};

    struct Head {
        float x = 0.0f, y = 50.0f, z = 22.0f;
        float yaw = 0.0f, pitch = 0.0f, roll = 0.0f;
    } head;

    struct Ear {
        float pitch = 0.0f;
        float splay = 0.0f;
    } earL, earR;

    struct Leg {
        float x = 0.0f, y = 0.0f, z = 0.0f;
        float curl = 0.0f;
    } legFL{10.0f, 0.0f, 17.0f, 0.0f},
      legFR{-10.0f, 0.0f, 17.0f, 0.0f},
      legBL{10.0f, 0.0f, -17.0f, 0.0f},
      legBR{-10.0f, 0.0f, -17.0f, 0.0f};

    struct Tail {
        float lift = 35.0f * kDeg;
        float side = 0.0f;
        float curlUp = 40.0f * kDeg;
        float curlSide = 0.0f;
        float wave = 0.0f;
        float phase = 0.0f;
        float ground = 1.0f;
    } tail;

    struct Eyes {
        float open = 1.0f;
        float lookX = 0.0f;
        float lookY = 0.0f;
        float happy = 0.0f;
        float dizzy = 0.0f;
        float phase = 0.0f;
    } eyes;

    struct Mouth {
        float open = 0.0f;
    } mouth;

    struct Spinner {
        float alpha = 0.0f;
        float phase = 0.0f;
    } spinner;

    struct Shadow {
        float alpha = 1.0f;
        float scale = 1.0f;
    } shadow;

    struct Fx {
        float zzz = 0.0f;
        float hearts = 0.0f;
        float stars = 0.0f;
        float impactL = 0.0f;
        float impactR = 0.0f;
        float purr = 0.0f;
        float meow = 0.0f;
        float loud = 1.0f;
        float boil = 0.0f;
        float phase = 0.0f;
    } fx;

    static CatPose rest() { return CatPose{}; }

    static CatPose standingBase() {
        CatPose p;
        p.pelvis = {0.0f, 28.0f, -16.5f, 0.0f};
        p.chest = {0.0f, 29.5f, 14.0f, 0.0f};
        p.head = {0.0f, 53.0f, 23.0f, 0.0f, 0.0f, 0.0f};
        return p;
    }

    static CatPose idleBase() {
        CatPose p = standingBase();
        p.tail.lift = 50.0f * kDeg;
        p.tail.curlUp = 55.0f * kDeg;
        return p;
    }
};

// Mirror a pose left <-> right (used for pawRight from pawLeft).
inline CatPose mirrorCatPose(const CatPose& src) {
    CatPose p = src;
    std::swap(p.earL, p.earR);
    std::swap(p.legFL, p.legFR);
    std::swap(p.legBL, p.legBR);
    p.root.x = -p.root.x;
    p.root.yaw = -p.root.yaw;
    p.root.roll = -p.root.roll;
    p.pelvis.x = -p.pelvis.x;
    p.pelvis.roll = -p.pelvis.roll;
    p.chest.x = -p.chest.x;
    p.chest.roll = -p.chest.roll;
    p.head.x = -p.head.x;
    p.head.yaw = -p.head.yaw;
    p.head.roll = -p.head.roll;
    p.legFL.x = -p.legFL.x;
    p.legFR.x = -p.legFR.x;
    p.legBL.x = -p.legBL.x;
    p.legBR.x = -p.legBR.x;
    p.tail.side = -p.tail.side;
    p.tail.curlSide = -p.tail.curlSide;
    p.eyes.lookX = -p.eyes.lookX;
    std::swap(p.fx.impactL, p.fx.impactR);
    return p;
}

// Flat accessor table for quintic pose blending and Hermite spline interpolation.
// Layout matches CatController's blendable scalar array (excluding spinner & phase fields).
constexpr size_t kCatBlendFields = 57;

inline void packCatBlend(const CatPose& p, std::array<float, kCatBlendFields>& out) {
    size_t i = 0;
    out[i++] = p.root.x; out[i++] = p.root.y; out[i++] = p.root.z;
    out[i++] = p.root.yaw; out[i++] = p.root.pitch; out[i++] = p.root.roll;
    out[i++] = p.root.pivotY; out[i++] = p.root.squash;
    out[i++] = p.pelvis.x; out[i++] = p.pelvis.y; out[i++] = p.pelvis.z; out[i++] = p.pelvis.roll;
    out[i++] = p.chest.x; out[i++] = p.chest.y; out[i++] = p.chest.z; out[i++] = p.chest.roll;
    out[i++] = p.head.x; out[i++] = p.head.y; out[i++] = p.head.z;
    out[i++] = p.head.yaw; out[i++] = p.head.pitch; out[i++] = p.head.roll;
    out[i++] = p.earL.pitch; out[i++] = p.earL.splay;
    out[i++] = p.earR.pitch; out[i++] = p.earR.splay;
    out[i++] = p.legFL.x; out[i++] = p.legFL.y; out[i++] = p.legFL.z; out[i++] = p.legFL.curl;
    out[i++] = p.legFR.x; out[i++] = p.legFR.y; out[i++] = p.legFR.z; out[i++] = p.legFR.curl;
    out[i++] = p.legBL.x; out[i++] = p.legBL.y; out[i++] = p.legBL.z; out[i++] = p.legBL.curl;
    out[i++] = p.legBR.x; out[i++] = p.legBR.y; out[i++] = p.legBR.z; out[i++] = p.legBR.curl;
    out[i++] = p.tail.lift; out[i++] = p.tail.side; out[i++] = p.tail.curlUp;
    out[i++] = p.tail.curlSide; out[i++] = p.tail.wave; out[i++] = p.tail.ground;
    out[i++] = p.eyes.open; out[i++] = p.eyes.lookX; out[i++] = p.eyes.lookY;
    out[i++] = p.eyes.happy; out[i++] = p.eyes.dizzy;
    out[i++] = p.mouth.open;
    out[i++] = p.shadow.alpha; out[i++] = p.shadow.scale;
    out[i++] = p.fx.zzz;
}

inline void unpackCatBlend(const std::array<float, kCatBlendFields>& in, CatPose& p) {
    size_t i = 0;
    p.root.x = in[i++]; p.root.y = in[i++]; p.root.z = in[i++];
    p.root.yaw = in[i++]; p.root.pitch = in[i++]; p.root.roll = in[i++];
    p.root.pivotY = in[i++]; p.root.squash = in[i++];
    p.pelvis.x = in[i++]; p.pelvis.y = in[i++]; p.pelvis.z = in[i++]; p.pelvis.roll = in[i++];
    p.chest.x = in[i++]; p.chest.y = in[i++]; p.chest.z = in[i++]; p.chest.roll = in[i++];
    p.head.x = in[i++]; p.head.y = in[i++]; p.head.z = in[i++];
    p.head.yaw = in[i++]; p.head.pitch = in[i++]; p.head.roll = in[i++];
    p.earL.pitch = in[i++]; p.earL.splay = in[i++];
    p.earR.pitch = in[i++]; p.earR.splay = in[i++];
    p.legFL.x = in[i++]; p.legFL.y = in[i++]; p.legFL.z = in[i++]; p.legFL.curl = in[i++];
    p.legFR.x = in[i++]; p.legFR.y = in[i++]; p.legFR.z = in[i++]; p.legFR.curl = in[i++];
    p.legBL.x = in[i++]; p.legBL.y = in[i++]; p.legBL.z = in[i++]; p.legBL.curl = in[i++];
    p.legBR.x = in[i++]; p.legBR.y = in[i++]; p.legBR.z = in[i++]; p.legBR.curl = in[i++];
    p.tail.lift = in[i++]; p.tail.side = in[i++]; p.tail.curlUp = in[i++];
    p.tail.curlSide = in[i++]; p.tail.wave = in[i++]; p.tail.ground = in[i++];
    p.eyes.open = in[i++]; p.eyes.lookX = in[i++]; p.eyes.lookY = in[i++];
    p.eyes.happy = in[i++]; p.eyes.dizzy = in[i++];
    p.mouth.open = in[i++];
    p.shadow.alpha = in[i++]; p.shadow.scale = in[i++];
    p.fx.zzz = in[i++];
}

inline bool isAngleBlendField(size_t idx) {
    // root.yaw(3), root.pitch(4), root.roll(5), head.yaw(19)
    return idx == 3 || idx == 4 || idx == 5 || idx == 19;
}

inline bool isTailBlendField(size_t idx) {
    return idx >= 42 && idx <= 47;
}

inline bool isEarBlendField(size_t idx) {
    return idx >= 22 && idx <= 25;
}

inline bool isHeadBlendField(size_t idx) {
    return idx >= 16 && idx <= 21;
}

inline CatPose lerpCatPose(const CatPose& a, const CatPose& b, float t) {
    std::array<float, kCatBlendFields> va{}, vb{}, vr{};
    packCatBlend(a, va);
    packCatBlend(b, vb);
    for (size_t i = 0; i < kCatBlendFields; ++i) {
        if (isAngleBlendField(i)) vr[i] = va[i] + angleWrap(vb[i] - va[i]) * t;
        else vr[i] = lerpf(va[i], vb[i], t);
    }
    CatPose out = a;
    unpackCatBlend(vr, out);
    out.tail.phase = a.tail.phase + angleWrap(b.tail.phase - a.tail.phase) * t;
    out.eyes.phase = lerpf(a.eyes.phase, b.eyes.phase, t);
    out.spinner.alpha = lerpf(a.spinner.alpha, b.spinner.alpha, t);
    out.spinner.phase = lerpf(a.spinner.phase, b.spinner.phase, t);
    out.fx.hearts = lerpf(a.fx.hearts, b.fx.hearts, t);
    out.fx.stars = lerpf(a.fx.stars, b.fx.stars, t);
    out.fx.impactL = lerpf(a.fx.impactL, b.fx.impactL, t);
    out.fx.impactR = lerpf(a.fx.impactR, b.fx.impactR, t);
    out.fx.purr = lerpf(a.fx.purr, b.fx.purr, t);
    out.fx.meow = lerpf(a.fx.meow, b.fx.meow, t);
    out.fx.loud = lerpf(a.fx.loud, b.fx.loud, t);
    out.fx.boil = lerpf(a.fx.boil, b.fx.boil, t);
    out.fx.phase = lerpf(a.fx.phase, b.fx.phase, t);
    return out;
}

// 3D solved skeleton output for rendering, decals, and foot locking.
struct CatSolvedLeg {
    Vec3 hip{};
    Vec3 knee{};
    Vec3 paw{};
    Vec3 foot{};
    Vec3 toe{};
    Vec3 dir{};
    float side = 1.0f;
    bool front = true;
};

struct CatSolvedRig {
    Vec3 root{};
    Vec3 pelvis{};
    Vec3 spine{};
    Vec3 chest{};
    Vec3 neck{};
    Vec3 neckCtl{};
    Vec3 mid{};
    Vec3 back{};
    Vec3 head{};
    Vec3 headAxX{1, 0, 0};
    Vec3 headAxY{0, 1, 0};
    Vec3 headAxZ{0, 0, 1};
    Vec3 earLBase{}, earLTip{};
    Vec3 earRBase{}, earRTip{};
    CatSolvedLeg legFL, legFR, legBL, legBR;
    std::vector<Vec3> tail;
    float upFactor = 0.0f;
    float spineLen = 28.0f;
    int chestAtomIdx = 0;

    // Frame transform helpers
    Vec3 rootVec(const Vec3& v) const { return rootBasisX * (v.x * kx) + rootBasisY * (v.y * sq) + rootBasisZ * (v.z * kx); }
    Vec3 rootDir(const Vec3& v) const { return rootBasisX * v.x + rootBasisY * v.y + rootBasisZ * v.z; }
    Vec3 headPt(float x, float y, float z) const { return head + headAxX * x + headAxY * y + headAxZ * z; }

    Vec3 rootBasisX{1, 0, 0};
    Vec3 rootBasisY{0, 1, 0};
    Vec3 rootBasisZ{0, 0, 1};
    float kx = 1.0f;
    float sq = 1.0f;
};

} // namespace ac
