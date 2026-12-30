// Auto-extracted single source of truth for the 3D soft-clay dog SDF raymarcher.

struct VSOut {
    float4 pos : SV_POSITION;
};
VSOut vsMain(uint id : SV_VertexID) {
    float2 uv = float2((id << 1) & 2, id & 2);
    VSOut o;
    o.pos = float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0);
    return o;
}

cbuffer DogSdfCB : register(b0) {
    float4 viewInfo;      // viewW, viewH, originX, originY
    float4 camInfo;       // effScale, floorY, shadowAlpha, shadowScale
    float4 miscInfo;      // stickerBorderW, globalAlpha, breedId, headScale

    float4 allBound;      // cx, cy, cz, r
    float4 headBound;
    float4 bodyBound;
    float4 legsBound;
    float4 tailBound;

    float4 pelvis;        // xyz + r
    float4 midPt;
    float4 chest;
    float4 neckEnd;
    float4 bx;
    float4 by;
    float4 bz;
    float4 ruffCenter;
    float4 ruffSideL;
    float4 ruffSideR;
    float4 rumpL;
    float4 rumpR;

    float4 legHip[4];
    float4 legKnee[4];
    float4 legPaw[4];
    float4 legFoot[4];
    float4 legFlags;      // sockHeight, pawRadius, legRTopFront, legRTopRear

    float4 tailPts[7];    // xyz + r
    float4 tailInfo;      // tailSegCount, tailTipStartSeg, hasTailTip, hasRumpPatch

    float4 headPos;
    float4 hx;
    float4 hy;
    float4 hz;
    float4 craniumR;      // rx, ry, rz, skullBlendK
    float4 snoutOff;      // ox, oy, oz, snoutPitch
    float4 snoutR;        // rx, ry, rz, snoutRoundness
    float4 snoutTaper;    // taperX, taperY, earMelt, hasChestBib
    float4 cheekOff;      // ox, oy, oz, earKind
    float4 cheekR;        // rx, ry, rz, earPitch
    float4 earBase;       // baseX, baseY, baseZ, rBase
    float4 earTip;        // tipX, tipY, tipZ, rTip
    float4 earExtra;      // earSplay, earFlop, earThRatio, accessoryKind
    float4 flopBase;      // x, y, z, rBase
    float4 flopMid;       // x, y, z, rMid
    float4 flopTip;       // x, y, z, rTip

    float4 collarPos;     // xyz + majorR
    float4 collarAxis;    // xyz + tubeR
    float4 collarFwd;     // xyz + faceMaskKind
    float4 collarCol;
    float4 accAccentCol;
    float4 accPatternCol;

    float4 furCol;
    float4 shadowTintCol;
    float4 markingCol;    // rgb + markingAlpha
    float4 innerEarCol;
    float4 floppyEarCol;

    float4 eyeGeom;       // eyeAz, eyeEl, eyeRx, eyeRy
    float4 eyeState;      // eyeSlant, eyeOpen, eyeHappy, eyeDizzy
    float4 eyeExtra;      // irisMode, eyeRimW, pupilScale, fxPhase
    float4 eyeFillCol;
    float4 eyeRimCol;
    float4 irisOuterCol;
    float4 irisInnerCol;

    float4 browGeom;      // browAz, browEl, browRx, browRy
    float4 browInfo;      // browKind, hasPawSocks, noseShape, lipCornerDots
    float4 browCol;

    float4 noseGeom;      // noseEl, noseRx, noseRy, mouthEl
    float4 noseCol;
    float4 mouthGeom;     // mouthOpen, tongueOut, smileHalfW, smileDip
    float4 mouthExtra;    // smileLift, smileLineW, tongueWScale, rootY
    float4 mouthCol;
    float4 blushGeom;     // blushAz, blushEl, blushRx, blushRy
    float4 blushCol;

    float4 furStyle;      // bodyFurAmp, ruffTailFurAmp, furFreq, furVelvet
    float4 cheekFluff;    // upperCheekX, upperCheekY, upperCheekR, earScoopScale
    float4 maneLowL;      // xyz + r
    float4 maneLowR;      // xyz + r
};

static const float kPi = 3.14159265359;
static const float kTau = 6.28318530718;
static const float kRigSE = 0.3746065934; // sin(22 deg)
static const float kRigCE = 0.9271838546; // cos(22 deg)
static const float3 kStickerCol = float3(246.0/255.0, 246.0/255.0, 243.0/255.0);

static const int PART_BODY      = 0;
static const int PART_LEG0      = 1;
static const int PART_TAIL      = 5;
static const int PART_HEAD      = 6;
static const int PART_INNER_EAR = 7;
static const int PART_FLOPPY    = 8;
static const int PART_EYE_L     = 9;
static const int PART_EYE_R     = 10;
static const int PART_NOSE      = 11;
static const int PART_TONGUE    = 12;
static const int PART_MOUTH_CAV = 13;
static const int PART_COLLAR    = 14;
static const int PART_ACC_METAL = 15;
static const int PART_ACC_CLOTH = 16;

float sgnf(float x) { return (x < 0.0) ? -1.0 : 1.0; }

float furWave(float3 lp, float freq) {
    return sin(lp.x * freq) * cos(lp.y * freq * 0.92) +
           0.55 * sin((lp.y + lp.z) * freq * 1.15);
}

float smin(float a, float b, float k) {
    if (k <= 1e-4) return min(a, b);
    float h = saturate(0.5 + 0.5 * (b - a) / k);
    return lerp(b, a, h) - k * h * (1.0 - h);
}

float smax(float a, float b, float k) {
    return -smin(-a, -b, k);
}

float3 safeNorm(float3 v, float3 fb) {
    float l2 = dot(v, v);
    return (l2 > 1e-10) ? (v * rsqrt(l2)) : fb;
}

float sdEllipsoid(float3 p, float3 r) {
    float3 rr = max(r, float3(0.2, 0.2, 0.2));
    float k0 = length(p / rr);
    float k1 = length(p / (rr * rr));
    return k0 * (k0 - 1.0) / max(1e-5, k1);
}

float sdRoundCone(float3 p, float3 a, float3 b, float r1, float r2) {
    float3 ba = b - a;
    float l2 = dot(ba, ba);
    if (l2 < 1e-4) return length(p - a) - max(r1, r2);
    float l = sqrt(l2);
    float rr = clamp(r1 - r2, -l * 0.90, l * 0.90);
    float r1Eff = r2 + rr;
    float a2 = max(1e-4, l2 - rr * rr);
    float il2 = 1.0 / l2;
    float3 pa = p - a;
    float y = dot(pa, ba);
    float z = y - l2;
    float3 xv = pa * l2 - ba * y;
    float x2 = dot(xv, xv);
    float y2 = y * y * l2;
    float z2 = z * z * l2;
    float k = sgnf(rr) * rr * rr * x2;
    if (sgnf(z) * a2 * z2 > k) return sqrt(x2 + z2) * il2 - r2;
    if (sgnf(y) * a2 * y2 < k) return sqrt(x2 + y2) * il2 - r1Eff;
    return (sqrt(max(0.0, x2 * a2 * il2)) + y * rr) * il2 - r1Eff;
}

float sdTorus(float3 p, float majorR, float minorR) {
    float qx = length(p.xz) - majorR;
    return length(float2(qx, p.y)) - minorR;
}

float sdTaperedSnout(float3 p, float3 r, float taperX, float taperY, float roundness) {
    float u = saturate((p.z / max(0.5, r.z)) * 0.5 + 0.5);
    float su = u * u * (3.0 - 2.0 * u);
    float sx = lerp(1.0, taperX, su);
    float sy = lerp(1.0, taperY, u);
    float pyShift = -u * u * 0.9;
    float3 q = float3(abs(p.x), p.y - pyShift, p.z);
    float rn = min(roundness, min(r.x * sx, min(r.y * sy, r.z)) * 0.72);
    float3 b = max(float3(r.x * sx, r.y * sy, r.z) - rn, float3(0.4, 0.4, 0.4));
    float3 d = float3(q.x - b.x, abs(q.y) - b.y, abs(q.z) - b.z);
    float outside = length(max(d, float3(0.0, 0.0, 0.0)));
    float inside = min(max(d.x, max(d.y, d.z)), 0.0);
    return (outside + inside - rn) * 0.85;
}

float3 rotEarLocal(float3 rel, float pitchRad, float splayRad) {
    float cs = cos(splayRad), ss = sin(splayRad);
    float x1 = rel.x * cs + rel.y * ss;
    float y1 = -rel.x * ss + rel.y * cs;
    float cp = cos(pitchRad), sp = sin(pitchRad);
    float y2 = y1 * cp + rel.z * sp;
    float z2 = -y1 * sp + rel.z * cp;
    return float3(x1, y2, z2);
}

float3 craniumSurfacePoint(float3 cr, float az, float el) {
    float3 d = float3(sin(az) * cos(el), sin(el), cos(az) * cos(el));
    float s = rsqrt(dot(d / cr, d / cr));
    return d * s;
}

float3 craniumNormal(float3 p, float3 cr) {
    return safeNorm(p / (cr * cr), float3(0.0, 0.0, 1.0));
}

struct HitInfo {
    float d;
    int part;
    float3 localPos;
    float segU;
};

struct FrameData {
    float3 cRight;
    float3 eyeLC, eyeLN, eyeLU, eyeLV;
    float3 eyeRC, eyeRN, eyeRU, eyeRV;
    float3 noseC, noseN, noseU, noseV;
    float3 mouthC;
};

FrameData initFrame() {
    FrameData f;
    f.cRight = safeNorm(cross(collarAxis.xyz, collarFwd.xyz), float3(1.0, 0.0, 0.0));
    float3 cr = craniumR.xyz;
    f.eyeLC = craniumSurfacePoint(cr,  eyeGeom.x, eyeGeom.y);
    f.eyeLN = craniumNormal(f.eyeLC, cr);
    f.eyeLU = safeNorm(cross(float3(0.0, 1.0, 0.0), f.eyeLN), float3(1.0, 0.0, 0.0));
    f.eyeLV = safeNorm(cross(f.eyeLN, f.eyeLU), float3(0.0, 1.0, 0.0));

    f.eyeRC = craniumSurfacePoint(cr, -eyeGeom.x, eyeGeom.y);
    f.eyeRN = craniumNormal(f.eyeRC, cr);
    f.eyeRU = safeNorm(cross(float3(0.0, 1.0, 0.0), f.eyeRN), float3(1.0, 0.0, 0.0));
    f.eyeRV = safeNorm(cross(f.eyeRN, f.eyeRU), float3(0.0, 1.0, 0.0));

    float sp = snoutOff.w;
    float csp = cos(sp), ssp = sin(sp);
    float3 sr = snoutR.xyz;
    float syTip = sr.y * lerp(1.0, snoutTaper.y, 1.0);
    float3 nLocal = float3(0.0, syTip * sin(noseGeom.x) * 0.55 + 1.05 - 0.9, sr.z - 0.65);
    f.noseC = snoutOff.xyz + float3(nLocal.x, nLocal.y * csp + nLocal.z * ssp, nLocal.z * csp - nLocal.y * ssp);
    f.noseN = safeNorm(float3(0.0, 0.14 * csp + ssp, csp - 0.14 * ssp), float3(0.0, 0.0, 1.0));
    f.noseU = float3(1.0, 0.0, 0.0);
    f.noseV = safeNorm(cross(f.noseN, f.noseU), float3(0.0, 1.0, 0.0));

    float3 mLocal = float3(0.0, -syTip * 0.48 - 0.9, sr.z - 1.5);
    f.mouthC = snoutOff.xyz + float3(mLocal.x, mLocal.y * csp + mLocal.z * ssp, mLocal.z * csp - mLocal.y * ssp);
    return f;
}

float evalBody(float3 p) {
    float d = sdRoundCone(p, pelvis.xyz, midPt.xyz, pelvis.w, midPt.w);
    d = smin(d, sdRoundCone(p, midPt.xyz, chest.xyz, midPt.w, chest.w), 3.0);
    d = smin(d, sdRoundCone(p, chest.xyz, neckEnd.xyz, chest.w, neckEnd.w), 3.0);
    if (ruffCenter.w > 0.0) d = smin(d, length(p - ruffCenter.xyz) - ruffCenter.w, 3.8);
    if (ruffSideL.w > 0.0) {
        d = smin(d, length(p - ruffSideL.xyz) - ruffSideL.w, 3.5);
        d = smin(d, length(p - ruffSideR.xyz) - ruffSideR.w, 3.5);
    }
    if (maneLowL.w > 0.0) {
        d = smin(d, length(p - maneLowL.xyz) - maneLowL.w, 3.6);
        d = smin(d, length(p - maneLowR.xyz) - maneLowR.w, 3.6);
    }
    if (rumpL.w > 0.0) {
        d = smin(d, length(p - rumpL.xyz) - rumpL.w, 3.6);
        d = smin(d, length(p - rumpR.xyz) - rumpR.w, 3.6);
    }
    if (d < 4.5 && (furStyle.x > 0.01 || furStyle.y > 0.01)) {
        float3 rel = p - chest.xyz;
        float3 bp = float3(dot(rel, bx.xyz), dot(rel, by.xyz), dot(rel, bz.xyz));
        float ruffZone = smoothstep(0.0, 7.5, bp.z) * (1.0 - smoothstep(6.0, 14.0, bp.y));
        float rumpZone = (rumpL.w > 0.0) ? (1.0 - smoothstep(-20.0, -10.0, bp.z)) : 0.0;
        float amp = lerp(furStyle.x, furStyle.y * 0.72, max(ruffZone, rumpZone * 0.65));
        d += furWave(bp, furStyle.z) * amp * 0.65;
    }
    return d;
}

float evalLeg(float3 p, int i) {
    float rTop = (i < 2) ? legFlags.z : legFlags.w;
    float rPaw = legFlags.y;
    float rKnee = lerp(rTop, rPaw, 0.48);
    float d = sdRoundCone(p, legHip[i].xyz, legKnee[i].xyz, rTop, rKnee);
    d = smin(d, sdRoundCone(p, legKnee[i].xyz, legPaw[i].xyz, rKnee, rPaw), 1.8);
    float dPaw = sdEllipsoid(p - legFoot[i].xyz, float3(rPaw * 1.04, rPaw * 0.88, rPaw * 1.18));
    d = smin(d, dPaw, 1.4);
    if (d < 4.5 && furStyle.x > 0.01) {
        float thighW = smoothstep(legFlags.x + 1.5, legFlags.x + 10.5, p.y - mouthExtra.w);
        if (thighW > 0.01) {
            d += furWave(p - legHip[i].xyz, furStyle.z * 1.05) * (furStyle.x * 0.58) * thighW;
        }
    }
    return d;
}

float evalTailDist(float3 p) {
    int segs = (int)tailInfo.x;
    float best = 1e9;
    [loop]
    for (int i = 0; i < 6; ++i) {
        if (i >= segs) break;
        best = min(best, sdRoundCone(p, tailPts[i].xyz, tailPts[i + 1].xyz, tailPts[i].w, tailPts[i + 1].w));
    }
    if (best < 4.5 && furStyle.y > 0.01) {
        float3 rel = p - tailPts[0].xyz;
        float3 tp = float3(dot(rel, bx.xyz), dot(rel, by.xyz), dot(rel, bz.xyz));
        best += furWave(tp, furStyle.z * 0.92) * (furStyle.y * 0.62);
    }
    return best;
}

float evalTail(float3 p, out float outU) {
    int segs = (int)tailInfo.x;
    float best = 1e9;
    outU = 0.0;
    [loop]
    for (int i = 0; i < 6; ++i) {
        if (i >= segs) break;
        float3 a = tailPts[i].xyz;
        float3 b = tailPts[i + 1].xyz;
        float d = sdRoundCone(p, a, b, tailPts[i].w, tailPts[i + 1].w);
        if (d < best) {
            best = d;
            float3 ba = b - a;
            float l2 = max(1e-4, dot(ba, ba));
            float t = saturate(dot(p - a, ba) / l2);
            outU = ((float)i + t) / max(1.0, (float)segs);
        }
    }
    if (best < 4.5 && furStyle.y > 0.01) {
        float3 rel = p - tailPts[0].xyz;
        float3 tp = float3(dot(rel, bx.xyz), dot(rel, by.xyz), dot(rel, bz.xyz));
        best += furWave(tp, furStyle.z * 0.92) * (furStyle.y * 0.62);
    }
    return best;
}

float evalUprightEarDist(float3 q) {
    float hs = miscInfo.w;
    float3 eb = earBase.xyz;
    float3 et = earTip.xyz;
    float rB = earBase.w;
    float rT = earTip.w;
    float thR = earExtra.z;
    float3 symQ = float3(abs(q.x), q.y, q.z);
    float3 eLocal = rotEarLocal(symQ - eb, -cheekR.w, -earExtra.x);
    float3 tipRel = et - eb;
    float len = max(1.0, length(tipRel));
    float3 axis = tipRel / len;
    float3 sideN = safeNorm(cross(float3(0.0, 0.0, 1.0), axis), float3(1.0, 0.0, 0.0));
    float3 fwdN = safeNorm(cross(axis, sideN), float3(0.0, 0.0, 1.0));
    float ex = dot(eLocal, sideN);
    float ey = dot(eLocal, axis);
    float ez = dot(eLocal, fwdN);
    float dOuter = sdRoundCone(float3(ex, ey, ez / max(0.28, thR)), float3(0.0, 0.0, 0.0), float3(0.0, len, 0.0), rB, rT) * min(1.0, thR) * 0.90;
    float sc = max(0.35, cheekFluff.w);
    float scoopLen = len * (0.48 + 0.24 * sc);
    float scoopZ = rB * thR * lerp(0.76, 0.56, saturate(sc));
    float scoopOff = len * (0.24 - 0.10 * sc);
    float dScoop = sdRoundCone(float3(ex, ey - scoopOff, (ez - scoopZ) / 0.50), float3(0.0, 0.0, 0.0), float3(0.0, scoopLen, 0.0), rB * 0.58 * sc, rT * 0.55 * sc) * 0.50;
    return smax(dOuter, -dScoop, 0.55) * hs;
}

void evalUprightEarPair(float3 q, out float outEar, out float outInner) {
    float hs = miscInfo.w;
    float3 eb = earBase.xyz;
    float3 et = earTip.xyz;
    float rB = earBase.w;
    float rT = earTip.w;
    float thR = earExtra.z;
    float3 symQ = float3(abs(q.x), q.y, q.z);
    float3 eLocal = rotEarLocal(symQ - eb, -cheekR.w, -earExtra.x);
    float3 tipRel = et - eb;
    float len = max(1.0, length(tipRel));
    float3 axis = tipRel / len;
    float3 sideN = safeNorm(cross(float3(0.0, 0.0, 1.0), axis), float3(1.0, 0.0, 0.0));
    float3 fwdN = safeNorm(cross(axis, sideN), float3(0.0, 0.0, 1.0));
    float ex = dot(eLocal, sideN);
    float ey = dot(eLocal, axis);
    float ez = dot(eLocal, fwdN);
    float dOuter = sdRoundCone(float3(ex, ey, ez / max(0.28, thR)), float3(0.0, 0.0, 0.0), float3(0.0, len, 0.0), rB, rT) * min(1.0, thR) * 0.90;
    float sc = max(0.35, cheekFluff.w);
    float scoopLen = len * (0.48 + 0.24 * sc);
    float scoopZ = rB * thR * lerp(0.76, 0.56, saturate(sc));
    float scoopOff = len * (0.24 - 0.10 * sc);
    float dScoop = sdRoundCone(float3(ex, ey - scoopOff, (ez - scoopZ) / 0.50), float3(0.0, 0.0, 0.0), float3(0.0, scoopLen, 0.0), rB * 0.58 * sc, rT * 0.55 * sc) * 0.50;
    outEar = smax(dOuter, -dScoop, 0.55) * hs;
    outInner = (dScoop < 0.35 && ez > -0.2 && ey > scoopOff && ey < scoopOff + scoopLen * 1.02) ? 1.0 : 0.0;
}

float evalFloppyEarPair(float3 q) {
    float hs = miscInfo.w;
    float3 symQ = float3(abs(q.x), q.y, q.z);
    float3 fb = flopBase.xyz;
    float3 fm = flopMid.xyz;
    float3 ft = flopTip.xyz;
    float3 p1 = float3((symQ.x - fb.x) * 1.65 + fb.x, symQ.y, symQ.z);
    float3 m1 = float3((fm.x - fb.x) * 1.65 + fb.x, fm.y, fm.z);
    float3 t1 = float3((ft.x - fb.x) * 1.65 + fb.x, ft.y, ft.z);
    float d = sdRoundCone(p1, fb, m1, flopBase.w, flopMid.w);
    d = smin(d, sdRoundCone(p1, m1, t1, flopMid.w, flopTip.w), 1.8);
    return d * 0.62 * hs;
}

float evalHead(float3 p, FrameData fd, out float3 outQ, out int outPart) {
    float hs = miscInfo.w;
    float3 dPos = p - headPos.xyz;
    float invS = 1.0 / max(0.1, hs);
    float3 q = float3(dot(dPos, hx.xyz), dot(dPos, hy.xyz), dot(dPos, hz.xyz)) * invS;
    outQ = q;
    outPart = PART_HEAD;

    float dSkull = sdEllipsoid(q, craniumR.xyz);
    float sp = snoutOff.w;
    float csp = cos(sp), ssp = sin(sp);
    float3 srRel = q - snoutOff.xyz;
    float3 qSnout = float3(srRel.x, srRel.y * csp - srRel.z * ssp, srRel.y * ssp + srRel.z * csp);
    float dSnout = sdTaperedSnout(qSnout, snoutR.xyz, snoutTaper.x, snoutTaper.y, snoutR.w);
    dSkull = smin(dSkull, dSnout, craniumR.w);

    if (cheekR.x > 0.0) {
        float3 qc = float3(abs(q.x) - cheekOff.x, q.y - cheekOff.y, q.z - cheekOff.z);
        dSkull = smin(dSkull, sdEllipsoid(qc, cheekR.xyz), 3.2);
    }
    if (cheekFluff.z > 0.0) {
        float3 qu = float3(abs(q.x) - cheekFluff.x, q.y - cheekFluff.y, q.z + 2.2);
        dSkull = smin(dSkull, sdEllipsoid(qu, float3(cheekFluff.z, cheekFluff.z * 0.88, cheekFluff.z * 0.84)), 3.4);
    }
    if (dSkull < 4.5 && furStyle.y > 0.01) {
        float facePlate = smoothstep(3.5, 12.0, q.z) *
                          (1.0 - smoothstep(10.0, 16.0, abs(q.x))) *
                          (1.0 - smoothstep(10.5, 17.0, q.y));
        dSkull += furWave(q, furStyle.z * 0.96) * (furStyle.y * 0.52) * (1.0 - facePlate);
    }

    float mOpen = max(mouthGeom.x, mouthGeom.y * 0.85);
    if (mOpen > 0.14) {
        float cavRx = lerp(4.0, mouthGeom.z * 0.92, saturate(mOpen));
        float cavRy = lerp(2.2, 4.6, saturate(mOpen));
        float3 qCav = q - (fd.mouthC + float3(0.0, 0.2, 0.8));
        float dCav = sdEllipsoid(qCav, float3(cavRx, cavRy, 4.8));
        dSkull = smax(dSkull, -dCav, 0.55);
        if (dCav < 0.35 && abs(dSkull + dCav) < 1.2 && qCav.z < 1.5) {
            outPart = PART_MOUTH_CAV;
        }
    }

    float dHead = dSkull * hs;
    if ((int)cheekOff.w == 2) {
        float dFlop = evalFloppyEarPair(q);
        float dBlended = smin(dHead, dFlop, (q.y > 4.0) ? snoutTaper.z : 0.0);
        if (dFlop < dHead + 0.05 && q.y < 6.5) outPart = PART_FLOPPY;
        dHead = dBlended;
    } else {
        float dEar, inFlag;
        evalUprightEarPair(q, dEar, inFlag);
        float dBlended = smin(dHead, dEar, snoutTaper.z);
        if (inFlag > 0.5 && dEar < dHead + 0.35) outPart = PART_INNER_EAR;
        dHead = dBlended;
    }

    if (mouthGeom.y > 0.14) {
        float tAmt = saturate(mouthGeom.y);
        float3 t0 = fd.mouthC + float3(0.0, 0.0, -0.4);
        float3 t1 = fd.mouthC + float3(0.0, -lerp(2.8, 6.2, tAmt), lerp(2.8, 5.8, tAmt));
        float tW = 2.6 * mouthExtra.z;
        float dTongue = (sdRoundCone(float3(q.x * 0.72, q.y * 1.45, q.z),
                                     float3(t0.x * 0.72, t0.y * 1.45, t0.z),
                                     float3(t1.x * 0.72, t1.y * 1.45, t1.z),
                                     tW * 0.78, tW * 0.90) * 0.68) * hs;
        if (dTongue < dHead) {
            dHead = dTongue;
            outPart = PART_TONGUE;
        }
    }

    if (eyeState.y >= 0.35 && eyeState.z <= 0.35 && eyeState.w <= 0.5) {
        float openT = smoothstep(0.35, 1.0, saturate(eyeState.y));
        float eRy = eyeGeom.w * lerp(0.60, 1.0, openT);
        // Left eye
        {
            float3 rel = q - fd.eyeLC;
            float lx = dot(rel, fd.eyeLU), ly = dot(rel, fd.eyeLV), lz = dot(rel, fd.eyeLN);
            float ca = cos(eyeState.x), sa = sin(eyeState.x);
            float dEye = sdEllipsoid(float3(lx * ca - ly * sa, lx * sa + ly * ca, lz + 0.55), float3(eyeGeom.z, eRy, 1.95)) * hs;
            if (dEye < dHead) { dHead = dEye; outPart = PART_EYE_L; }
        }
        // Right eye
        {
            float3 rel = q - fd.eyeRC;
            float lx = dot(rel, fd.eyeRU), ly = dot(rel, fd.eyeRV), lz = dot(rel, fd.eyeRN);
            float ca = cos(-eyeState.x), sa = sin(-eyeState.x);
            float dEye = sdEllipsoid(float3(lx * ca - ly * sa, lx * sa + ly * ca, lz + 0.55), float3(eyeGeom.z, eRy, 1.95)) * hs;
            if (dEye < dHead) { dHead = dEye; outPart = PART_EYE_R; }
        }
    }

    {
        float3 rel = q - fd.noseC;
        float lx = dot(rel, fd.noseU), ly = dot(rel, fd.noseV), lz = dot(rel, fd.noseN);
        float s = (ly >= 0.0) ? 1.0 : lerp(1.0, 0.62, saturate(-ly / max(0.5, noseGeom.z)));
        float dNose = sdEllipsoid(float3(lx / s, ly, lz + 0.35), float3(noseGeom.y, noseGeom.z, 2.3)) * 0.85 * hs;
        if (dNose < dHead) { dHead = dNose; outPart = PART_NOSE; }
    }
    return dHead;
}

float evalHeadDist(float3 p, FrameData fd) {
    float hs = miscInfo.w;
    float3 dPos = p - headPos.xyz;
    float invS = 1.0 / max(0.1, hs);
    float3 q = float3(dot(dPos, hx.xyz), dot(dPos, hy.xyz), dot(dPos, hz.xyz)) * invS;

    float dSkull = sdEllipsoid(q, craniumR.xyz);
    float sp = snoutOff.w;
    float csp = cos(sp), ssp = sin(sp);
    float3 srRel = q - snoutOff.xyz;
    float3 qSnout = float3(srRel.x, srRel.y * csp - srRel.z * ssp, srRel.y * ssp + srRel.z * csp);
    dSkull = smin(dSkull, sdTaperedSnout(qSnout, snoutR.xyz, snoutTaper.x, snoutTaper.y, snoutR.w), craniumR.w);

    if (cheekR.x > 0.0) {
        float3 qc = float3(abs(q.x) - cheekOff.x, q.y - cheekOff.y, q.z - cheekOff.z);
        dSkull = smin(dSkull, sdEllipsoid(qc, cheekR.xyz), 3.2);
    }
    if (cheekFluff.z > 0.0) {
        float3 qu = float3(abs(q.x) - cheekFluff.x, q.y - cheekFluff.y, q.z + 2.2);
        dSkull = smin(dSkull, sdEllipsoid(qu, float3(cheekFluff.z, cheekFluff.z * 0.88, cheekFluff.z * 0.84)), 3.4);
    }
    if (dSkull < 4.5 && furStyle.y > 0.01) {
        float facePlate = smoothstep(3.5, 12.0, q.z) *
                          (1.0 - smoothstep(10.0, 16.0, abs(q.x))) *
                          (1.0 - smoothstep(10.5, 17.0, q.y));
        dSkull += furWave(q, furStyle.z * 0.96) * (furStyle.y * 0.52) * (1.0 - facePlate);
    }

    float mOpen = max(mouthGeom.x, mouthGeom.y * 0.85);
    if (mOpen > 0.14) {
        float cavRx = lerp(4.0, mouthGeom.z * 0.92, saturate(mOpen));
        float cavRy = lerp(2.2, 4.6, saturate(mOpen));
        float3 qCav = q - (fd.mouthC + float3(0.0, 0.2, 0.8));
        dSkull = smax(dSkull, -sdEllipsoid(qCav, float3(cavRx, cavRy, 4.8)), 0.55);
    }

    float dHead = dSkull * hs;
    if ((int)cheekOff.w == 2) {
        dHead = smin(dHead, evalFloppyEarPair(q), (q.y > 4.0) ? snoutTaper.z : 0.0);
    } else {
        dHead = smin(dHead, evalUprightEarDist(q), snoutTaper.z);
    }

    if (mouthGeom.y > 0.14) {
        float tAmt = saturate(mouthGeom.y);
        float3 t0 = fd.mouthC + float3(0.0, 0.0, -0.4);
        float3 t1 = fd.mouthC + float3(0.0, -lerp(2.8, 6.2, tAmt), lerp(2.8, 5.8, tAmt));
        float tW = 2.6 * mouthExtra.z;
        float dTongue = (sdRoundCone(float3(q.x * 0.72, q.y * 1.45, q.z),
                                     float3(t0.x * 0.72, t0.y * 1.45, t0.z),
                                     float3(t1.x * 0.72, t1.y * 1.45, t1.z),
                                     tW * 0.78, tW * 0.90) * 0.68) * hs;
        dHead = min(dHead, dTongue);
    }

    if (eyeState.y >= 0.35 && eyeState.z <= 0.35 && eyeState.w <= 0.5) {
        float openT = smoothstep(0.35, 1.0, saturate(eyeState.y));
        float eRy = eyeGeom.w * lerp(0.60, 1.0, openT);
        {
            float3 rel = q - fd.eyeLC;
            float lx = dot(rel, fd.eyeLU), ly = dot(rel, fd.eyeLV), lz = dot(rel, fd.eyeLN);
            float ca = cos(eyeState.x), sa = sin(eyeState.x);
            dHead = min(dHead, sdEllipsoid(float3(lx * ca - ly * sa, lx * sa + ly * ca, lz + 0.55), float3(eyeGeom.z, eRy, 1.95)) * hs);
        }
        {
            float3 rel = q - fd.eyeRC;
            float lx = dot(rel, fd.eyeRU), ly = dot(rel, fd.eyeRV), lz = dot(rel, fd.eyeRN);
            float ca = cos(-eyeState.x), sa = sin(-eyeState.x);
            dHead = min(dHead, sdEllipsoid(float3(lx * ca - ly * sa, lx * sa + ly * ca, lz + 0.55), float3(eyeGeom.z, eRy, 1.95)) * hs);
        }
    }

    {
        float3 rel = q - fd.noseC;
        float lx = dot(rel, fd.noseU), ly = dot(rel, fd.noseV), lz = dot(rel, fd.noseN);
        float s = (ly >= 0.0) ? 1.0 : lerp(1.0, 0.62, saturate(-ly / max(0.5, noseGeom.z)));
        dHead = min(dHead, sdEllipsoid(float3(lx / s, ly, lz + 0.35), float3(noseGeom.y, noseGeom.z, 2.3)) * 0.85 * hs);
    }
    return dHead;
}

float evalCollarDist(float3 p, FrameData fd) {
    float3 rel = p - collarPos.xyz;
    float cx = dot(rel, fd.cRight);
    float cy = dot(rel, collarAxis.xyz);
    float cz = dot(rel, collarFwd.xyz);
    float majR = collarPos.w;
    float tubeR = collarAxis.w;
    float dCol = sdTorus(float3(cx, cy, cz), majR, tubeR);

    int kind = (int)earExtra.w;
    if (kind == 0) {
        dCol = min(dCol, length(float3(cx, cy + 2.6, cz - (majR + tubeR + 2.4))) - 3.75);
    } else if (kind == 1) {
        if (cz > majR * 0.30) {
            float frontDist = cz - (majR + tubeR * 0.72 + 0.35);
            float dy = -cy;
            float t = saturate(dy / 12.6);
            float hw = lerp(10.6, 1.2, t);
            float curveZ = frontDist + 1.25 * (cx * cx) / 132.0 - 0.55 * t;
            float dTri = max(max(abs(cx) - hw, -dy - 0.6), dy - 12.6);
            float dCloth = length(float2(max(0.0, dTri), max(0.0, abs(curveZ) - 0.55))) + min(0.0, dTri) - 0.38;
            dCol = min(dCol, dCloth);
        }
    } else if (kind == 2) {
        float3 bp = float3(cx, cy + 0.8, cz - (majR + tubeR + 2.4));
        float wingT = saturate(abs(bp.x) / 6.6);
        float dWing = sdEllipsoid(float3(abs(bp.x) - 3.6, bp.y, bp.z), float3(3.5, lerp(1.5, 3.2, wingT), 1.65));
        dCol = min(dCol, min(dWing, sdEllipsoid(bp, float3(1.70, 1.80, 2.05))));
    } else if (kind == 3) {
        dCol = min(dCol, sdEllipsoid(float3(cx, cy + 2.8, cz - (majR + tubeR + 2.6)), float3(3.7, 4.0, 1.35)));
    }
    return dCol;
}

float evalCollar(float3 p, FrameData fd, out int outPart, out float3 outLocal) {
    float3 rel = p - collarPos.xyz;
    float cx = dot(rel, fd.cRight);
    float cy = dot(rel, collarAxis.xyz);
    float cz = dot(rel, collarFwd.xyz);
    outLocal = float3(cx, cy, cz);
    float majR = collarPos.w;
    float tubeR = collarAxis.w;
    float dCol = sdTorus(outLocal, majR, tubeR);
    outPart = PART_COLLAR;

    int kind = (int)earExtra.w;
    if (kind == 0) {
        float3 bp = float3(cx, cy + 2.6, cz - (majR + tubeR + 2.4));
        float dBell = length(bp) - 3.75;
        if (dBell < dCol) { dCol = dBell; outPart = PART_ACC_METAL; outLocal = bp; }
    } else if (kind == 1) {
        float frontDist = cz - (majR + tubeR * 0.72 + 0.35);
        if (cz > majR * 0.30) {
            float dy = -cy;
            float t = saturate(dy / 12.6);
            float hw = lerp(10.6, 1.2, t);
            float curveZ = frontDist + 1.25 * (cx * cx) / 132.0 - 0.55 * t;
            float dTri = max(max(abs(cx) - hw, -dy - 0.6), dy - 12.6);
            float dCloth = length(float2(max(0.0, dTri), max(0.0, abs(curveZ) - 0.55))) + min(0.0, dTri) - 0.38;
            if (dCloth < dCol) { dCol = dCloth; outPart = PART_ACC_CLOTH; outLocal = float3(cx, dy, curveZ); }
        }
    } else if (kind == 2) {
        float3 bp = float3(cx, cy + 0.8, cz - (majR + tubeR + 2.4));
        float wingT = saturate(abs(bp.x) / 6.6);
        float dWing = sdEllipsoid(float3(abs(bp.x) - 3.6, bp.y, bp.z), float3(3.5, lerp(1.5, 3.2, wingT), 1.65));
        float dKnot = sdEllipsoid(bp, float3(1.70, 1.80, 2.05));
        float dBow = min(dWing, dKnot);
        if (dBow < dCol) { dCol = dBow; outPart = PART_ACC_CLOTH; outLocal = bp; }
    } else if (kind == 3) {
        float3 tp = float3(cx, cy + 2.8, cz - (majR + tubeR + 2.6));
        float dDisc = sdEllipsoid(tp, float3(3.7, 4.0, 1.35));
        if (dDisc < dCol) { dCol = dDisc; outPart = PART_ACC_METAL; outLocal = tp; }
    }
    return dCol;
}

HitInfo mapScene(float3 p, FrameData fd) {
    float bBody = length(p - bodyBound.xyz) - bodyBound.w;
    float bLegs = length(p - legsBound.xyz) - legsBound.w;
    float bTail = length(p - tailBound.xyz) - tailBound.w;
    float bHead = length(p - headBound.xyz) - headBound.w;

    float d = 1e9;
    int part = PART_BODY;
    float3 loc = float3(0.0, 0.0, 0.0);
    float segU = 0.0;

    if (bBody < d + 4.0) {
        d = evalBody(p);
        part = PART_BODY;
        loc = p - chest.xyz;
    }
    if (bLegs < d + 4.0) {
        [loop]
        for (int i = 0; i < 4; ++i) {
            float dl = evalLeg(p, i);
            float blended = smin(d, dl, 2.0);
            if (dl < d + 0.15) { part = PART_LEG0 + i; loc = p - legFoot[i].xyz; }
            d = blended;
        }
    }
    if (bTail < d + 4.0) {
        float tu;
        float dt = evalTail(p, tu);
        float blended = smin(d, dt, 1.8);
        if (dt < d + 0.10) { part = PART_TAIL; segU = tu; loc = p; }
        d = blended;
    }
    if (bHead < d + 4.5) {
        float3 q;
        int hp;
        float dh = evalHead(p, fd, q, hp);
        if (hp >= PART_EYE_L) {
            if (dh < d) { d = dh; part = hp; loc = q; }
        } else {
            float blended = smin(d, dh, 2.2);
            if (dh < d + 0.12) { part = hp; loc = q; }
            d = blended;
        }
    }
    if (bBody < d + 8.0 || bHead < d + 8.0) {
        int cp;
        float3 cl;
        float dc = evalCollar(p, fd, cp, cl);
        if (dc < d) { d = dc; part = cp; loc = cl; }
    }
    HitInfo h;
    h.d = d; h.part = part; h.localPos = loc; h.segU = segU;
    return h;
}

static const float3 kNormDirs[4] = {
    float3( 1.0, -1.0, -1.0),
    float3(-1.0, -1.0,  1.0),
    float3(-1.0,  1.0, -1.0),
    float3( 1.0,  1.0,  1.0)
};
static const float kAoRadii[2] = { 2.2, 5.2 };
static const float kAoWeights[2] = { 0.20, 0.08 };

float mapDist(float3 p, FrameData fd) {
    float bBody = length(p - bodyBound.xyz) - bodyBound.w;
    float bLegs = length(p - legsBound.xyz) - legsBound.w;
    float bTail = length(p - tailBound.xyz) - tailBound.w;
    float bHead = length(p - headBound.xyz) - headBound.w;

    float d = 1e9;
    if (bBody < d + 4.0) d = evalBody(p);
    if (bLegs < d + 4.0) {
        [loop]
        for (int i = 0; i < 4; ++i) d = smin(d, evalLeg(p, i), 2.0);
    }
    if (bTail < d + 4.0) d = smin(d, evalTailDist(p), 1.8);
    if (bHead < d + 4.5) d = smin(d, evalHeadDist(p, fd), 2.2);
    if (bBody < d + 8.0 || bHead < d + 8.0) d = min(d, evalCollarDist(p, fd));
    return d;
}

float3 calcNormal(float3 p, FrameData fd) {
    const float e = 0.22;
    float3 acc = float3(0.0, 0.0, 0.0);
    [loop]
    for (int i = 0; i < 4; ++i) {
        acc += kNormDirs[i] * mapDist(p + kNormDirs[i] * e, fd);
    }
    return safeNorm(acc, float3(0.0, 1.0, 0.0));
}

float shDist(float3 pg, float3 center, float rad) {
    float h = max(0.0, center.y - camInfo.y);
    float2 sc = float2(center.x + 0.34 * h, center.z + 0.13 * h);
    float rScaled = (rad + h * 0.12) * camInfo.w;
    return (length(pg.xz - sc) - rScaled) / (10.0 + h * 0.22);
}

float calcShadowAtGround(float3 pg) {
    float m = shDist(pg, pelvis.xyz, pelvis.w * 1.05);
    m = min(m, shDist(pg, chest.xyz, chest.w * 1.08));
    m = min(m, shDist(pg, headPos.xyz, craniumR.x * miscInfo.w * 0.90));
    [unroll]
    for (int i = 0; i < 4; ++i) m = min(m, shDist(pg, legFoot[i].xyz, legFlags.y * 1.15));
    m = min(m, shDist(pg, tailPts[3].xyz, tailPts[3].w * 1.2));
    return (1.0 - smoothstep(-0.35, 0.95, m)) * saturate(camInfo.z) * 0.22;
}

float3 evalHeadFurColor(float3 q, FrameData fd, float3 fur, float3 mk) {
    float3 col = fur;
    int maskKind = (int)collarFwd.w;
    float ma = markingCol.w;

    if (maskKind == 1) {
        float cheekW = 1.0 - smoothstep(10.0, 12.6, length(float2(abs(q.x) - 10.6, (q.y + 5.6) * 1.25)));
        float chinW = 1.0 - smoothstep(8.2, 10.8, length(float2(q.x * 0.85, q.y + 11.4)));
        float snoutBotW = smoothstep(-2.0, 0.6, (q.z - 12.0) * 0.35) * (1.0 - smoothstep(-2.2, 0.8, q.y + 2.8));
        if (q.z > 2.0) col = lerp(col, mk, saturate(max(max(cheekW, chinW), snoutBotW)) * ma);
    } else if (maskKind == 2) {
        float snoutGlow = (1.0 - smoothstep(7.2, 12.2, length(q - (snoutOff.xyz + float3(0.0, -1.8, 3.0))))) *
                          smoothstep(10.5, 14.5, q.z);
        col = lerp(col, mk, snoutGlow * ma);
    } else if (maskKind == 3) {
        float cheekW = 1.0 - smoothstep(10.2, 12.2, length(float2(abs(q.x) - 10.0, (q.y + 6.4) * 1.22)));
        float snoutW = smoothstep(8.8, 11.8, q.z) * (1.0 - smoothstep(0.5, 2.5, q.y + 1.0));
        float blazeHalfW = lerp(4.8, 1.8, smoothstep(-1.0, 14.5, q.y));
        float blazeW = (1.0 - smoothstep(blazeHalfW - 0.8, blazeHalfW + 0.8, abs(q.x))) *
                       smoothstep(5.5, 8.5, q.z) * (1.0 - smoothstep(13.5, 16.5, q.y));
        if (q.z > 1.5) col = lerp(col, mk, saturate(max(max(cheekW, snoutW), blazeW)) * ma);
    } else if (maskKind == 4) {
        float cheekW = 1.0 - smoothstep(10.2, 12.4, length(float2(abs(q.x) - 9.4, (q.y + 5.2) * 1.15)));
        float snoutW = smoothstep(7.5, 11.0, q.z) * (1.0 - smoothstep(1.2, 3.0, q.y + 0.5));
        float dEyeL = length(float2((q.x - fd.eyeLC.x) / 7.8, (q.y - (fd.eyeLC.y + 0.8)) / 6.6));
        float dEyeR = length(float2((q.x - fd.eyeRC.x) / 7.8, (q.y - (fd.eyeRC.y + 0.8)) / 6.6));
        float specW = (1.0 - smoothstep(0.90, 1.08, min(dEyeL, dEyeR))) * smoothstep(7.0, 10.5, q.z);
        float mW = saturate(max(max(cheekW, snoutW), specW));
        float peakHW = lerp(0.8, 8.6, smoothstep(2.0, 15.5, q.y));
        float inPeak = (1.0 - smoothstep(peakHW - 0.8, peakHW + 0.8, abs(q.x))) *
                       smoothstep(1.2, 3.0, q.y) * smoothstep(8.5, 12.0, q.z);
        mW *= (1.0 - inPeak);
        if (q.z > 1.5) col = lerp(col, mk, mW * ma);
    }

    int browKind = (int)browInfo.x;
    if (browKind > 0 && eyeState.w <= 0.5 && q.z > 8.0) {
        float3 cr = craniumR.xyz;
        [unroll]
        for (int sIdx = 0; sIdx < 2; ++sIdx) {
            float side = (sIdx == 0) ? 1.0 : -1.0;
            float3 bc = craniumSurfacePoint(cr, side * browGeom.x, browGeom.y);
            float3 bn = craniumNormal(bc, cr);
            float3 bu = safeNorm(cross(float3(0.0, 1.0, 0.0), bn), float3(1.0, 0.0, 0.0));
            float3 bv = safeNorm(cross(bn, bu), float3(0.0, 1.0, 0.0));
            float3 rel = q - bc;
            if (dot(rel, bn) < -2.5) continue;
            float lx = dot(rel, bu), ly = dot(rel, bv);
            float rx = max(0.5, browGeom.z);
            if (browKind == 1) {
                float d = length(float2(lx / rx, ly / max(0.5, browGeom.w)));
                col = lerp(col, browCol.rgb, (1.0 - smoothstep(0.82, 1.08, d)) * browCol.a);
            } else if (browKind == 2) {
                float tx = lx / rx;
                if (abs(tx) <= 1.15) {
                    float d = abs(ly - (0.8 * (1.0 - tx * tx) - 0.35 * tx * side));
                    col = lerp(col, browCol.rgb, (1.0 - smoothstep(0.50, 0.90, d)) * browCol.a);
                }
            } else if (browKind == 3) {
                float tx = lx / rx;
                if (abs(tx) <= 1.12) {
                    float d = abs(ly - 0.72 * tx * side);
                    col = lerp(col, browCol.rgb, (1.0 - smoothstep(0.55, 0.95, d)) * browCol.a);
                }
            }
        }
    }

    if (blushCol.a > 0.01 && eyeState.w <= 0.5 && q.z > 4.0) {
        float3 cr = craniumR.xyz;
        [unroll]
        for (int sIdx = 0; sIdx < 2; ++sIdx) {
            float side = (sIdx == 0) ? 1.0 : -1.0;
            float3 bc = craniumSurfacePoint(cr, side * blushGeom.x, blushGeom.y);
            float3 bn = craniumNormal(bc, cr);
            float3 bu = safeNorm(cross(float3(0.0, 1.0, 0.0), bn), float3(1.0, 0.0, 0.0));
            float3 bv = safeNorm(cross(bn, bu), float3(0.0, 1.0, 0.0));
            float3 rel = q - bc;
            float d = length(float2(dot(rel, bu) / max(0.5, blushGeom.z), dot(rel, bv) / max(0.5, blushGeom.w)));
            col = lerp(col, blushCol.rgb, (1.0 - smoothstep(0.0, 1.0, d)) * blushCol.a);
        }
    }

    if (eyeState.w > 0.5 || eyeState.z > 0.35 || eyeState.y < 0.35) {
        bool happy = (eyeState.z > 0.35);
        float halfW = eyeGeom.z * 0.92;
        float3 lidCol = (eyeRimCol.a > 0.1) ? eyeRimCol.rgb : mouthCol.rgb;
        [unroll]
        for (int sIdx = 0; sIdx < 2; ++sIdx) {
            float side = (sIdx == 0) ? 1.0 : -1.0;
            float3 ec = (sIdx == 0) ? fd.eyeLC : fd.eyeRC;
            float3 en = (sIdx == 0) ? fd.eyeLN : fd.eyeRN;
            float3 eu = (sIdx == 0) ? fd.eyeLU : fd.eyeRU;
            float3 ev = (sIdx == 0) ? fd.eyeLV : fd.eyeRV;
            float3 rel = q - ec;
            if (dot(rel, en) < -3.0) continue;
            float lx = dot(rel, eu), ly = dot(rel, ev);
            if (eyeState.w > 0.5) {
                float r = length(float2(lx, ly));
                float a = atan2(ly, lx * side) + eyeExtra.w * kTau * 2.0;
                if (r < halfW * 1.05 && abs(sin(r * 1.45 - a)) < 0.42) col = lerp(col, lidCol, 0.92);
            } else {
                float t = lx / max(0.5, halfW);
                if (abs(t) <= 1.05) {
                    float arcY = happy ? (2.6 * (1.0 - t * t) - 0.8) : (-1.6 * (1.0 - t * t) + 0.6);
                    col = lerp(col, lidCol, 1.0 - smoothstep(0.65, 1.15, abs(ly - arcY)));
                }
            }
        }
    }

    float mOpen = max(mouthGeom.x, mouthGeom.y * 0.85);
    if (mOpen <= 0.14 && q.z > snoutOff.z + snoutR.z * 0.45) {
        float hw = max(1.0, mouthGeom.z);
        float mx = q.x;
        float my = q.y - (fd.mouthC.y + 0.8);
        if (abs(mx) <= hw + 1.4) {
            float u = saturate(mx / hw * 0.5 + 0.5);
            float arch = -abs(sin(kPi * 2.0 * u)) * mouthGeom.w;
            float lift = pow(abs(u * 2.0 - 1.0), 2.1) * mouthExtra.x;
            float stroke = 1.0 - smoothstep(mouthExtra.y * 0.42, mouthExtra.y * 0.80, abs(my - (arch + lift)));
            if (stroke > 0.0) col = lerp(col, mouthCol.rgb, stroke * 0.95);
            if (browInfo.w > 0.5) {
                float dDot = length(float2(abs(mx) - hw, my - mouthExtra.x));
                col = lerp(col, mouthCol.rgb, (1.0 - smoothstep(0.75, 1.25, dDot)) * 0.94);
            }
        }
        if (q.y > fd.mouthC.y + 0.7 && q.y < fd.noseC.y - 0.5) {
            col = lerp(col, mouthCol.rgb, (1.0 - smoothstep(0.45, 0.88, abs(mx))) * 0.88);
        }
    }
    return col;
}

float3 shadeHit(float3 p, float3 n, HitInfo hit, float3 rd, FrameData fd) {
    float3 fur = furCol.rgb;
    float3 shTint = shadowTintCol.rgb;
    float3 mk = markingCol.rgb;
    float3 albedo = fur;
    float gloss = 0.08;
    float specPow = 22.0;
    float rimStr = 0.24;
    bool isMetallic = false;

    if (hit.part == PART_BODY) {
        if (snoutTaper.w > 0.5) {
            float3 rel = p - chest.xyz;
            if (dot(rel, bz.xyz) > 3.0) {
                float bibD = length(float2(dot(rel, bx.xyz) / 10.5, (dot(rel, by.xyz) + 1.0) / 11.5));
                albedo = lerp(albedo, mk, (1.0 - smoothstep(0.75, 1.05, bibD)) * markingCol.w);
            }
        }
        if (tailInfo.w > 0.5) {
            float3 rel = p - pelvis.xyz;
            if (dot(rel, bz.xyz) < -2.0) {
                float rd2 = length(float2(dot(rel, bx.xyz) / 11.5, (dot(rel, by.xyz) + 1.5) / 8.8));
                albedo = lerp(albedo, float3(1.0, 0.97, 0.93), 1.0 - smoothstep(0.78, 1.05, rd2));
            }
        }
    } else if (hit.part >= PART_LEG0 && hit.part < PART_TAIL) {
        if (browInfo.y > 0.5) {
            float sockH = legFlags.x;
            albedo = lerp(albedo, mk, 1.0 - smoothstep(sockH - 1.2, sockH + 1.2, p.y - mouthExtra.w));
        }
    } else if (hit.part == PART_TAIL) {
        if (tailInfo.z > 0.5) albedo = lerp(albedo, mk, smoothstep(tailInfo.y - 0.08, tailInfo.y + 0.08, hit.segU));
    } else if (hit.part == PART_HEAD) {
        albedo = evalHeadFurColor(hit.localPos, fd, fur, mk);
    } else if (hit.part == PART_INNER_EAR) {
        albedo = innerEarCol.rgb;
    } else if (hit.part == PART_FLOPPY) {
        albedo = lerp(fur, floppyEarCol.rgb, 1.0 - smoothstep(-8.0, 6.0, hit.localPos.y));
    } else if (hit.part == PART_EYE_L || hit.part == PART_EYE_R) {
        bool isL = (hit.part == PART_EYE_L);
        float3 ec = isL ? fd.eyeLC : fd.eyeRC;
        float3 eu = isL ? fd.eyeLU : fd.eyeRU;
        float3 ev = isL ? fd.eyeLV : fd.eyeRV;
        float3 rel = hit.localPos - ec;
        float lx0 = dot(rel, eu), ly0 = dot(rel, ev);
        float ang = (isL ? 1.0 : -1.0) * eyeState.x;
        float ca = cos(ang), sa = sin(ang);
        float lx = lx0 * ca - ly0 * sa;
        float ly = lx0 * sa + ly0 * ca;
        float rx = max(0.5, eyeGeom.z), ry = max(0.5, eyeGeom.w);
        float rNorm = length(float2(lx / rx, ly / ry));
        int irisMode = (int)eyeExtra.x;
        if (irisMode == 2) {
            albedo = lerp(irisOuterCol.rgb, irisInnerCol.rgb, smoothstep(0.35, 0.90, rNorm));
            if (rNorm < eyeExtra.z) albedo = eyeFillCol.rgb;
        } else {
            albedo = eyeFillCol.rgb;
            if (irisMode == 1) {
                float cD = length(float2(lx / (rx * 0.72), (ly + ry * 0.25) / (ry * 0.50)));
                albedo = lerp(albedo, irisInnerCol.rgb, (1.0 - smoothstep(0.65, 1.0, cD)) * irisInnerCol.a);
                float pD = length(float2(lx / (rx * 0.60), (ly - ry * 0.08) / (ry * 0.58)));
                if (pD < 0.92) albedo = eyeFillCol.rgb;
            }
        }
        if (eyeRimCol.a > 0.1 && rNorm > 0.80) albedo = lerp(albedo, eyeRimCol.rgb, smoothstep(0.80, 0.98, rNorm));
        float sp1 = length(float2((lx + rx * 0.30) / 1.45, (ly - ry * 0.30) / 1.45));
        float sp2 = length(float2((lx - rx * 0.28) / 0.65, (ly + ry * 0.26) / 0.65));
        albedo = lerp(albedo, float3(1.0, 1.0, 1.0), saturate((1.0 - smoothstep(0.6, 1.05, sp1)) * 0.98 + (1.0 - smoothstep(0.6, 1.05, sp2)) * 0.78));
        gloss = 0.85; specPow = 64.0; rimStr = 0.10;
    } else if (hit.part == PART_NOSE) {
        albedo = noseCol.rgb; gloss = 0.62; specPow = 44.0; rimStr = 0.14;
    } else if (hit.part == PART_TONGUE) {
        albedo = float3(0.96, 0.51, 0.60);
        albedo = lerp(albedo, float3(0.82, 0.34, 0.44), (1.0 - smoothstep(0.25, 0.75, abs(hit.localPos.x))) * 0.55);
        gloss = 0.32; specPow = 28.0;
    } else if (hit.part == PART_MOUTH_CAV) {
        albedo = float3(0.42, 0.13, 0.20); gloss = 0.04; rimStr = 0.05;
    } else if (hit.part == PART_COLLAR) {
        albedo = collarCol.rgb; gloss = 0.22; specPow = 26.0;
    } else if (hit.part == PART_ACC_METAL) {
        albedo = accAccentCol.rgb;
        if ((int)earExtra.w == 0 && hit.localPos.y < -1.0 && abs(hit.localPos.x) < 0.75 && hit.localPos.z < -2.2) {
            albedo = float3(0.22, 0.16, 0.08);
        }
        gloss = 0.90; specPow = 54.0; isMetallic = true;
    } else if (hit.part == PART_ACC_CLOTH) {
        int kind = (int)earExtra.w;
        albedo = (kind == 2) ? accAccentCol.rgb : collarCol.rgb;
        if (kind == 1) {
            float dy = hit.localPos.y;
            float hw = lerp(10.6, 1.2, saturate(dy / 12.6));
            float edgeD = hw - abs(hit.localPos.x);
            float trimW = 1.0 - smoothstep(1.15, 1.75, edgeD);
            albedo = lerp(albedo, accAccentCol.rgb, trimW);
            float dotU = fmod(abs(hit.localPos.x + 20.0), 4.6) - 2.3;
            float dotV = fmod(abs(dy + 20.0), 4.2) - 2.1;
            float dotW = (1.0 - smoothstep(0.65, 1.02, length(float2(dotU, dotV)))) *
                         smoothstep(1.8, 2.5, dy) * (1.0 - smoothstep(9.2, 10.2, dy)) *
                         smoothstep(1.6, 2.3, edgeD);
            albedo = lerp(albedo, accPatternCol.rgb, dotW * 0.80);
        }
        gloss = 0.10;
    }

    float aoAccum = 0.0;
    [loop]
    for (int ai = 0; ai < 2; ++ai) {
        float aod = mapDist(p + n * kAoRadii[ai], fd);
        aoAccum += max(0.0, kAoRadii[ai] - aod) * kAoWeights[ai];
    }
    float ao = lerp(0.60, 1.0, saturate(1.0 - aoAccum));

    float3 L = normalize(float3(-0.38, 0.72, 0.58));
    float3 V = -rd;
    float ndl = dot(n, L);
    float wrapDiff = saturate((ndl + 0.42) / 1.42);
    float celStep = smoothstep(0.02, 0.42, ndl);
    float hemi = saturate(n.y * 0.5 + 0.5);

    float3 lightMix = lerp(shTint * 0.92 + float3(0.08, 0.08, 0.10), float3(1.04, 1.02, 0.99),
                           wrapDiff * 0.58 + celStep * 0.42);
    lightMix = (lightMix + float3(0.07, 0.08, 0.11) * hemi) * ao;
    float3 lit = isMetallic ? (albedo * lightMix * 1.08) : (albedo * lightMix);

    float ndv = saturate(dot(n, V));
    float rim = pow(1.0 - ndv, 2.6) * rimStr * (0.45 + 0.55 * hemi);
    lit += lerp(float3(1.0, 1.0, 1.0), albedo, 0.25) * rim;

    bool isFurPart = (hit.part == PART_BODY ||
                      (hit.part >= PART_LEG0 && hit.part < PART_TAIL) ||
                      hit.part == PART_TAIL ||
                      hit.part == PART_HEAD);
    if (isFurPart && furStyle.w > 0.01) {
        float velvet = pow(1.0 - ndv, 1.8) * furStyle.w * (0.5 + 0.5 * hemi);
        lit += lerp(float3(1.0, 1.0, 1.0), albedo, 0.35) * velvet;
    }

    float3 H = safeNorm(L + V, L);
    lit += float3(1.0, 1.0, 1.0) * (pow(saturate(dot(n, H)), specPow) * gloss);
    return saturate(lit);
}

float4 psMain(float4 svPos : SV_POSITION) : SV_TARGET {
    float effScale = max(0.15, camInfo.x);
    float borderW = miscInfo.x;
    float gAlpha = saturate(miscInfo.y);
    float pxWorld = 1.0 / effScale;

    float u = (svPos.x - viewInfo.z) / effScale;
    float v = (svPos.y - viewInfo.w) / effScale;
    float3 ro = float3(u, -v * kRigCE, v * kRigSE);
    float3 rd = float3(0.0, -kRigSE, -kRigCE);

    float shA = 0.0;
    float tFloor = (ro.y - camInfo.y) / kRigSE;
    if (tFloor > -200.0 && tFloor < 400.0) {
        shA = calcShadowAtGround(float3(ro.x, camInfo.y, ro.z + rd.z * tFloor));
    }

    float3 outCol = float3(0.0, 0.0, 0.0);
    float outA = shA;

    float3 oc = ro - allBound.xyz;
    float boundR = allBound.w + borderW + 1.5;
    float b = dot(oc, rd);
    float hSq = b * b - (dot(oc, oc) - boundR * boundR);
    if (hSq >= 0.0) {
        FrameData fd = initFrame();
        float halfChord = sqrt(hSq);
        float t = -b - halfChord;
        float tEnd = -b + halfChord;
        float minDist = 1e9;
        float tHit = t;
        float closestT = t;
        bool hit = false;

        // Adaptive stepMul evaluated per march iteration below.
        [loop]
        for (int step = 0; step < 54; ++step) {
            if (t > tEnd) break;
            float cd = mapDist(ro + rd * t, fd);
            if (cd < minDist) {
                minDist = cd;
                closestT = t;
            }
            if (cd < 0.04) {
                hit = true;
                tHit = t;
                break;
            }
            float stepMul = ((furStyle.y > 0.05 || furStyle.x > 0.05) && cd < 4.5) ? 0.78 : 0.92;
            t += max(cd * stepMul, 0.14);
        }

        float haloCov = 1.0 - smoothstep(borderW - pxWorld * 0.85, borderW + pxWorld * 0.85, minDist);
        if (haloCov > 0.002) {
            outCol = kStickerCol * haloCov + outCol * (1.0 - haloCov);
            outA = haloCov + outA * (1.0 - haloCov);
        }
        float silCov = hit ? 1.0 : (1.0 - smoothstep(0.0, pxWorld * 0.85, minDist));
        if (silCov > 0.01) {
            float3 p = ro + rd * (hit ? tHit : closestT);
            HitInfo shInfo = mapScene(p, fd);
            float3 n = calcNormal(p, fd);
            float3 col = shadeHit(p, n, shInfo, rd, fd);
            outCol = col * silCov + outCol * (1.0 - silCov);
            outA = silCov + outA * (1.0 - silCov);
        }
    }

    outA *= gAlpha;
    if (outA <= 0.002) discard;
    outCol = min(outCol * gAlpha, float3(outA, outA, outA));
    return float4(outCol, outA);
}
