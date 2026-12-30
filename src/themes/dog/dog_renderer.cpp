#include "dog_renderer.h"
#include "dog_sdf3d_scene.h"

#include <algorithm>
#include <atomic>
#include <cmath>

namespace ac {

namespace {

constexpr float kHeadScale = 0.80f;
std::atomic<uint64_t> gNextDogFxTexPair{0};

struct DogEarSlice {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float hw = 3.0f;
    float hh = 3.0f;
    float th = 3.0f;
};

inline float dogTailRadius(const DogBreedSpec& spec, float segIdx) {
    const float denom = std::max(1.0f, static_cast<float>(spec.tailSegs));
    const float u = clampf(segIdx / denom, 0.0f, 1.0f);
    const float inv = 1.0f - u;
    return inv * inv * spec.tailR0 + 2.0f * inv * u * spec.tailRMid + u * u * spec.tailR1;
}

DogEarSlice evalDogEar(const DogBreedSpec& spec, const DogPose& pose, float side, float yNorm) {
    const float t = 1.0f - clampf(yNorm, 0.0f, 1.0f);
    const float bend = smoothstep(0.05f, 0.90f, t);

    if (spec.earKind == DogEarKind::FloppyDrop) {
        const float flopOut = clampf(pose.earFlop, -0.4f, 1.2f) * 5.8f * bend;
        const float flopLift = clampf(pose.earFlop, -0.4f, 1.2f) * 6.8f * bend;
        const float x = lerpf(17.6f, 23.2f, t) + flopOut;
        const float y = lerpf(12.4f, -12.6f, t) + flopLift;
        const float z = lerpf(-1.0f, 4.2f, t);
        return {side * x, y, z, 5.2f, 4.4f, 4.0f};
    }

    float baseX = 12.6f, baseY = 12.2f, baseZ = -0.8f;
    float tipX = 18.6f, tipY = 30.8f, tipZ = 2.0f;
    float baseHw = 7.4f, tipHw = 1.9f;

    switch (spec.earKind) {
    case DogEarKind::FluffyUpright: // Samoyed thick plush rounded-triangle wide-set ears
        baseX = 13.8f; baseY = 13.0f; baseZ = -1.1f;
        tipX = 19.0f;  tipY = 28.4f;  tipZ = 0.5f;
        baseHw = 8.2f; tipHw = 2.8f;
        break;
    case DogEarKind::CorgiRadar:
        baseX = 14.0f; baseY = 10.6f; baseZ = -1.6f;
        tipX = 27.6f;  tipY = 34.4f;  tipZ = 0.8f;
        baseHw = 9.2f; tipHw = 3.6f;
        break;
    case DogEarKind::WolfHighUpright:
        baseX = 10.6f; baseY = 13.6f; baseZ = -0.6f;
        tipX = 14.2f;  tipY = 33.4f;  tipZ = 1.6f;
        baseHw = 7.0f; tipHw = 1.8f;
        break;
    default:
        break;
    }

    const float lx = lerpf(baseX, tipX, t);
    const float ly = lerpf(baseY, tipY, t);
    const float lz = lerpf(baseZ, tipZ, t);
    const float rx = lx - baseX, ry = ly - baseY, rz = lz - baseZ;

    const float pitchRad = -pose.earPitch * bend;
    const float splayRad = -pose.earSplay * bend;
    const float cp = std::cos(pitchRad), sp = std::sin(pitchRad);
    const float y1 = ry * cp - rz * sp;
    const float z1 = ry * sp + rz * cp;
    const float cs = std::cos(splayRad), ss = std::sin(splayRad);
    const float x2 = rx * cs - y1 * ss;
    const float y2 = rx * ss + y1 * cs;

    return {
        side * (baseX + x2),
        baseY + y2,
        baseZ + z1,
        lerpf(baseHw, tipHw, t),
        4.2f,
        4.0f
    };
}

void drawLoadingSpinner3D(Canvas2D& canvas, const DogBreedSpec& spec, const SolvedDog& rig,
                          float phase, float alpha) {
    if (alpha <= 0.01f) return;
    const Vec3 hxN = norm3(rig.hx, {1, 0, 0});
    const Vec3 hyN = norm3(rig.hy, {0, 1, 0});
    const Vec3 hzN = norm3(rig.hz, {0, 0, 1});
    const Vec3 crown = rig.head + hyN * (spec.sculpt.craniumR.y * kHeadScale * 0.90f) +
                       hzN * (spec.sculpt.craniumR.z * kHeadScale * 0.35f);
    const ProjPt c = project22(crown);
    const float rad = 7.4f;
    for (int i = 0; i < 8; ++i) {
        const float u = static_cast<float>(i) / 8.0f;
        const float a = (u + phase) * kTau;
        const float fade = 0.25f + 0.75f * std::fmod(u - phase + 2.0f, 1.0f);
        const Vec2 dir{std::cos(a), std::sin(a) * 0.78f};
        const Vec2 p0{c.x + dir.x * (rad * 0.55f), c.y + dir.y * (rad * 0.55f)};
        const Vec2 p1{c.x + dir.x * (rad * 1.15f), c.y + dir.y * (rad * 1.15f)};
        const ColorF spokeCol = (i == 0) ? spec.accentColor : ColorF{1.0f, 1.0f, 1.0f, 1.0f};
        canvas.drawLine(p0, p1, 4.4f, stickerWhite(alpha * 0.9f));
        canvas.drawLine(p0, p1, 2.5f, spokeCol.withAlpha(alpha * fade));
    }
}

void addFullscreenFxQuad(gpu::GpuFrameScene& outScene, const Canvas2D& fxCanvas,
                         uint64_t texKey, uint8_t layerPass, int pxW, int pxH) {
    gpu::GpuMesh2DCmd cmd{};
    cmd.colorTexId = texKey;
    cmd.colorPbgra = fxCanvas.data();
    cmd.colorW = fxCanvas.width();
    cmd.colorH = fxCanvas.height();
    cmd.layerPass = layerPass;
    cmd.dynamicTexture = true;
    cmd.alpha = 1.0f;
    const float fw = static_cast<float>(pxW);
    const float fh = static_cast<float>(pxH);
    cmd.vertices = {
        {0.0f, 0.0f, 0.0f, 0.0f},
        {fw,   0.0f, 1.0f, 0.0f},
        {fw,   fh,   1.0f, 1.0f},
        {0.0f, fh,   0.0f, 1.0f}
    };
    cmd.indices = {0, 1, 2, 0, 2, 3};
    outScene.meshes2D.push_back(std::move(cmd));
}

} // namespace

DogRenderer::DogRenderer() {
    // Unique per-instance texture keys avoid cross-renderer cache collisions on shared D3D12 devices.
    const uint64_t pairId = gNextDogFxTexPair.fetch_add(1u, std::memory_order_relaxed);
    const uint64_t base = 0x20D00000ULL + (pairId << 1);
    fxBackTexId_ = base;
    fxFrontTexId_ = base | 1ULL;
}

void DogRenderer::ensureBallSeam() {
    if (hasBallSeam_) return;
    hasBallSeam_ = true;
    ballSeam_.clear();
    constexpr int kSamples = 72;
    ballSeam_.reserve(kSamples + 1);
    for (int i = 0; i <= kSamples; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSamples) * kTau;
        ballSeam_.push_back(norm3({
            std::cos(t) + 0.42f * std::cos(3.0f * t),
            std::sin(t) - 0.42f * std::sin(3.0f * t),
            0.88f * std::sin(2.0f * t)
        }));
    }
}

void DogRenderer::solveDog(const DogBreedSpec& spec, const DogPose& pose, SolvedDog& out) const {
    const float sq = clampf(pose.squash, 0.45f, 1.8f);
    const float kx = 1.0f / std::sqrt(sq);
    const float cy = std::cos(pose.yaw), sy = std::sin(pose.yaw);
    const float cp = std::cos(pose.pitch), sp = std::sin(pose.pitch);
    const float cr = std::cos(pose.roll), sr = std::sin(pose.roll);

    auto rotR = [&](Vec3 v) -> Vec3 {
        const float x1 = v.x * cr - v.y * sr;
        const float y1 = v.x * sr + v.y * cr;
        const float y2 = y1 * cp - v.z * sp;
        const float z2 = y1 * sp + v.z * cp;
        return {x1 * cy + z2 * sy, y2, -x1 * sy + z2 * cy};
    };

    out.bx = rotR({1, 0, 0});
    out.by = rotR({0, 1, 0});
    out.bz = rotR({0, 0, 1});
    out.kx = kx;
    out.sq = sq;
    out.root = pose.root;

    const float pivotY = spec.standPelvisY * 0.78f;
    auto pt = [&](Vec3 v) -> Vec3 {
        Vec3 r = rotR({v.x * kx, v.y * sq - pivotY, v.z * kx});
        return {r.x + pose.root.x, r.y + pivotY + pose.root.y, r.z + pose.root.z};
    };

    const Vec3 spineDiff = pose.chest - pose.pelvis;
    const Vec3 spineU = norm3(spineDiff, {0, 0, 1});
    const float up = smoothstep(0.05f, 0.85f, spineU.y);
    const Vec3 fwd = norm3({spineDiff.x, 0.0f, std::max(spineDiff.z, -6.0f) + 9.0f + 6.0f * up}, {0, 0, 1});
    const Vec3 sideAx{fwd.z, 0.0f, -fwd.x};
    const Vec3 backRaw{-fwd.x * up, 1.0f - up, -fwd.z * up};
    const Vec3 back = norm3(backRaw - spineU * dot3(backRaw, spineU), {0, 1, 0});

    out.pelvis = pt(pose.pelvis);
    out.chest = pt(pose.chest);
    out.mid = pt(lerp3(pose.pelvis, pose.chest, 0.5f) + back * 2.2f);
    out.neckCtl = pt(pose.chest + spineU * 6.5f);
    out.back = rotR(back);
    out.up = up;

    const float chy = std::cos(pose.headYaw), shy = std::sin(pose.headYaw);
    const float chp = std::cos(pose.headPitch), shp = std::sin(pose.headPitch);
    const float chr = std::cos(pose.headRoll), shr = std::sin(pose.headRoll);
    auto rotH = [&](Vec3 v) -> Vec3 {
        const float x1 = v.x * chr - v.y * shr;
        const float y1 = v.x * shr + v.y * chr;
        const float y2 = y1 * chp - v.z * shp;
        const float z2 = y1 * shp + v.z * chp;
        return {x1 * chy + z2 * shy, y2, -x1 * shy + z2 * chy};
    };
    out.hx = rotR(rotH({kHeadScale, 0, 0}));
    out.hy = rotR(rotH({0, kHeadScale, 0}));
    out.hz = rotR(rotH({0, 0, kHeadScale}));
    out.head = pt(lerp3(pose.chest, pose.head, 0.86f));

    const DogHeadSculpt& sc = spec.sculpt;
    const float csp = std::cos(sc.snoutPitch), ssp = std::sin(sc.snoutPitch);
    out.sx = out.hx;
    out.sy = out.hy * csp + out.hz * ssp;
    out.sz = out.hz * csp - out.hy * ssp;
    out.snoutPos = out.head + out.hy * sc.snoutOffset.y + out.hz * sc.snoutOffset.z;

    const Vec3 targets[4] = {pose.legFL, pose.legFR, pose.legBL, pose.legBR};
    for (int i = 0; i < 4; ++i) {
        const bool front = (i < 2);
        const float side = (i % 2 == 0) ? 1.0f : -1.0f;
        const Vec3 base = front ? pose.chest : pose.pelvis;
        const float hipOffX = front ? (spec.frontLegX - 1.2f) : (spec.rearLegX - 0.8f);
        const Vec3 hipL = base + sideAx * (side * hipOffX) + Vec3{0.0f, -4.4f, 0.0f};
        const Vec3 tgt{targets[i].x, targets[i].y + spec.pawOffsetY, targets[i].z};
        const Vec3 diff = norm3(tgt - hipL, {0, -1, 0});
        const Vec3 pole = cross3(diff, sideAx) * (front ? -1.0f : 1.0f) + sideAx * (0.24f * side);
        const IK2BoneResult ik = solve2BoneIK(hipL, tgt, spec.legBoneLen, spec.legBoneLen, pole);
        const Vec3 dir = norm3(fwd * 0.72f + Vec3{0.08f * side, 0.0f, 0.58f}, {0, 0, 1});
        out.legHip[i] = pt(hipL);
        out.legKnee[i] = pt(ik.knee);
        out.legPaw[i] = pt(ik.paw);
        out.legFoot[i] = pt(ik.paw + dir * 2.0f);
    }

    const float segDenom = std::max(1.0f, static_cast<float>(spec.tailSegs));
    const float segLen = spec.tailLen / segDenom;
    const float totalLift = clampf(spec.tailBaseLift + pose.tailLift, -0.4f, 1.48f);
    Vec3 td = norm3(rotR(rotateAroundAxis3(
        {-fwd.x * std::cos(totalLift), std::sin(totalLift), -fwd.z * std::cos(totalLift)},
        {0, 1, 0}, -pose.tailSide)));
    Vec3 tu = norm3(rotR(rotateAroundAxis3(
        {fwd.x * std::sin(totalLift), std::cos(totalLift), fwd.z * std::sin(totalLift)},
        {0, 1, 0}, -pose.tailSide)));
    out.tail.clear();
    out.tail.reserve(static_cast<size_t>(spec.tailSegs + 1));
    const bool highCurl = (spec.tailKind == DogTailKind::PlumeCurl || spec.tailKind == DogTailKind::DonutCurl);
    const Vec3 tailRootLocal = highCurl
        ? (pose.pelvis - spineU * 6.5f + back * 3.6f - fwd * 2.5f)
        : (pose.pelvis - spineU * 7.5f - fwd * 4.0f);
    out.tail.push_back(pt(tailRootLocal));

    const float baseDUp = (spec.tailCurlUp + pose.tailCurlUp) / segDenom;
    float prevWave = 0.0f;
    for (int i = 1; i <= spec.tailSegs; ++i) {
        const float u = static_cast<float>(i) / segDenom;
        const float dUp = (spec.tailKind == DogTailKind::DonutCurl) ? (baseDUp * lerpf(0.72f, 1.38f, u)) : baseDUp;
        const float cUp = std::cos(dUp), sUp = std::sin(dUp);
        const Vec3 tdOld = td;
        td = norm3(tdOld * cUp + tu * sUp);
        tu = norm3(tu * cUp - tdOld * sUp);

        const Vec3 right = norm3(cross3(tu, td), {1, 0, 0});
        const float wave = pose.tailWave * spec.tailWagAmp * std::sin(pose.tailPhase - 3.2f * u) * u;
        const float dSide = pose.tailCurlSide / segDenom + (wave - prevWave);
        prevWave = wave;
        td = norm3(td - right * std::tan(clampf(dSide, -0.7f, 0.7f)));

        Vec3 nxt = out.tail.back() + td * segLen;
        const float fy = pose.root.y + dogTailRadius(spec, static_cast<float>(i));
        if (nxt.y < fy) {
            nxt.y = fy;
            td = norm3(nxt - out.tail.back(), td);
        }
        out.tail.push_back(nxt);
    }

    auto earPt = [&](float side, float yNorm) -> Vec3 {
        const DogEarSlice es = evalDogEar(spec, pose, side, yNorm);
        return out.head + out.hx * es.x + out.hy * es.y + out.hz * es.z;
    };
    out.earLTip = earPt(1.0f, 0.0f);
    out.earRTip = earPt(-1.0f, 0.0f);
    out.earLBase = earPt(1.0f, 1.0f);
    out.earRBase = earPt(-1.0f, 1.0f);
    out.earLMid = earPt(1.0f, 0.50f);
    out.earRMid = earPt(-1.0f, 0.50f);
}

bool DogRenderer::hasDogFx(const DogPose& pose, bool frontLayer) const {
    if (!frontLayer) return pose.stars > 0.01f;
    return pose.stars > 0.01f || pose.zzz > 0.01f || pose.hearts > 0.01f ||
           pose.woof > 0.01f || pose.impact > 0.01f || pose.spinAlpha > 0.01f;
}

void DogRenderer::drawDogFx(Canvas2D& canvas, const DogBreedSpec& spec, const SolvedDog& rig,
                            const DogPose& pose, bool frontLayer) const {
    if (pose.stars > 0.01f) {
        drawOrbiting3DStars(canvas, rig.head, pose.fxPhase, pose.stars, frontLayer);
    }
    if (!frontLayer) return;

    const ProjPt head2D = project22(rig.head);
    if (pose.zzz > 0.01f) drawStickerZzz(canvas, {head2D.x, head2D.y}, pose.fxPhase, pose.zzz);
    if (pose.hearts > 0.01f) drawStickerHearts(canvas, {head2D.x, head2D.y}, pose.fxPhase, pose.hearts, spec.fxColor);
    if (pose.woof > 0.01f) {
        drawSpeechBubble(canvas, {head2D.x, head2D.y}, rig.hz.x / kHeadScale * 1.5f,
                         "WOOF!", pose.woof, pose.woofLoud, pose.boilFrame);
    }
    if (pose.impact > 0.01f) {
        const Vec3 mid = lerp3(rig.legFoot[0], rig.legFoot[1], 0.5f);
        const ProjPt mf = project22({mid.x, 0.0f, mid.z}); // stay anchored to ground plane!
        drawPawImpactRays(canvas, {mf.x, mf.y}, pose.yaw, pose.impact);
    }
    if (pose.spinAlpha > 0.01f) {
        drawLoadingSpinner3D(canvas, spec, rig, pose.spinPhase, pose.spinAlpha);
    }
}

void DogRenderer::appendFxLayer(gpu::GpuFrameScene& outScene, Canvas2D& fxCanvas, uint64_t texKey,
                                uint8_t layerPass, const DogFxDrawCtx& ctx) const {
    if (!hasDogFx(ctx.pose, layerPass != 0)) return;
    if (fxCanvas.width() != ctx.pxW || fxCanvas.height() != ctx.pxH) fxCanvas.resize(ctx.pxW, ctx.pxH);
    else fxCanvas.clear();

    fxCanvas.setTransform(Mat2D::scale(ctx.opts.dpiScale, ctx.opts.dpiScale));
    fxCanvas.pushTransform();
    fxCanvas.concatTransform(Mat2D::translate(ctx.opts.origin.x, ctx.opts.origin.y));
    fxCanvas.concatTransform(Mat2D::scale(ctx.opts.scale, ctx.opts.scale));
    drawDogFx(fxCanvas, ctx.spec, ctx.rig, ctx.pose, layerPass != 0);
    fxCanvas.popTransform();

    addFullscreenFxQuad(outScene, fxCanvas, texKey, layerPass, ctx.pxW, ctx.pxH);
}

bool DogRenderer::buildDogGpuScene(gpu::GpuFrameScene& outScene, const DogBreedSpec& spec,
                                   const DogPose& pose, const DogRenderOptions& opts,
                                   int pxW, int pxH) {
    if (pxW <= 0 || pxH <= 0) return false;
    SolvedDog rig;
    solveDog(spec, pose, rig);

    DogSdfPackOptions packOpts{};
    packOpts.origin = {opts.origin.x * opts.dpiScale, opts.origin.y * opts.dpiScale};
    packOpts.scale = opts.scale;
    packOpts.dpiScale = opts.dpiScale;
    packOpts.viewW = pxW;
    packOpts.viewH = pxH;
    packOpts.globalAlpha = 1.0f;
    packOpts.stickerBorderW = 3.0f;

    outScene.hasDogSdf3D = true;
    packDogSdf3DCmd(spec, pose, rig, packOpts, outScene.dogSdf3D);

    const DogFxDrawCtx fxCtx{spec, rig, pose, opts, pxW, pxH};
    appendFxLayer(outScene, fxBackCanvas_, fxBackTexId_, 0, fxCtx);
    appendFxLayer(outScene, fxFrontCanvas_, fxFrontTexId_, 1, fxCtx);
    return true;
}

void DogRenderer::renderDog(Canvas2D& canvas, const DogBreedSpec& spec, const DogPose& pose,
                            const DogRenderOptions& opts) {
    SolvedDog rig;
    solveDog(spec, pose, rig);

    const bool hasRear = hasDogFx(pose, false);
    const bool hasFront = hasDogFx(pose, true);

    if (hasRear) {
        canvas.setTransform(Mat2D::scale(opts.dpiScale, opts.dpiScale));
        canvas.pushTransform();
        canvas.concatTransform(Mat2D::translate(opts.origin.x, opts.origin.y));
        canvas.concatTransform(Mat2D::scale(opts.scale, opts.scale));
        drawDogFx(canvas, spec, rig, pose, false);
        canvas.popTransform();
    }

    DogSdfPackOptions packOpts{};
    packOpts.origin = {opts.origin.x * opts.dpiScale, opts.origin.y * opts.dpiScale};
    packOpts.scale = opts.scale;
    packOpts.dpiScale = opts.dpiScale;
    packOpts.viewW = canvas.width();
    packOpts.viewH = canvas.height();
    packOpts.globalAlpha = 1.0f;
    packOpts.stickerBorderW = 3.0f;

    gpu::GpuDogSdf3DCmd cmd{};
    packDogSdf3DCmd(spec, pose, rig, packOpts, cmd);
    renderDogSdf3DCpu(canvas, cmd);

    if (hasFront) {
        canvas.setTransform(Mat2D::scale(opts.dpiScale, opts.dpiScale));
        canvas.pushTransform();
        canvas.concatTransform(Mat2D::translate(opts.origin.x, opts.origin.y));
        canvas.concatTransform(Mat2D::scale(opts.scale, opts.scale));
        drawDogFx(canvas, spec, rig, pose, true);
        canvas.popTransform();
    }
}

void DogRenderer::renderTennisBall(Canvas2D& canvas, Vec2 center, float scale, float dpiScale,
                                   const std::array<float, 9>& rotM) {
    ensureBallSeam();
    const float r = 16.5f * scale;

    canvas.setTransform(Mat2D::scale(dpiScale, dpiScale));
    canvas.pushTransform();
    canvas.concatTransform(Mat2D::translate(center.x, center.y));

    for (int i = 0; i < 6; ++i) {
        const float sr = r * (1.22f - i * 0.12f);
        canvas.fillEllipse({r * 0.45f, r * 0.12f}, sr, sr * kRigSE, ColorF{0.0f, 0.0f, 0.0f, 0.03f});
    }

    const Vec2 ballC{0.0f, -r * kRigCE};
    Path2D ballCircle;
    ballCircle.addCircle(ballC, r, 32);

    canvas.fillCircle(ballC, r + 3.2f * scale, stickerWhite());
    canvas.fillPathRadial(ballCircle, {{ballC.x - r * 0.25f, ballC.y - r * 0.25f}, r * 1.25f,
                                       ColorF::fromHex(0xE2FA4A), ColorF::fromHex(0xBDD824)});

    canvas.pushClip(ballCircle);
    Path2D seam;
    bool pen = false;
    for (const auto& p : ballSeam_) {
        const float vx = rotM[0] * p.x + rotM[1] * p.y + rotM[2] * p.z;
        const float vy = rotM[3] * p.x + rotM[4] * p.y + rotM[5] * p.z;
        const float vz = rotM[6] * p.x + rotM[7] * p.y + rotM[8] * p.z;
        if (vz * kRigCE + vy * kRigSE < 0.0f) {
            pen = false;
            continue;
        }
        const Vec2 sp{ballC.x + vx * r, ballC.y + (vz * kRigSE - vy * kRigCE) * r};
        if (pen) seam.lineTo(sp);
        else { seam.moveTo(sp); pen = true; }
    }
    canvas.strokePath(seam, std::max(1.4f, 2.2f * scale), ColorF{1.0f, 1.0f, 1.0f, 0.96f}, true, true);
    canvas.popClip();

    canvas.fillCircle({ballC.x - r * 0.28f, ballC.y - r * 0.28f}, r * 0.16f, ColorF{1.0f, 1.0f, 1.0f, 0.45f});
    canvas.popTransform();
}

} // namespace ac
