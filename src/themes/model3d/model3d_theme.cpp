#include "model3d_theme.h"

#include "core/sdf_rig.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>

namespace ac {

namespace {

using Mat4 = std::array<float, 16>;

inline Mat4 mat4Identity() {
    return {
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f
    };
}

// Standard glTF column-major matrix multiplication (translation at [12],[13],[14]).
inline Mat4 mat4Mul(const Mat4& a, const Mat4& b) {
    Mat4 r{};
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 4; ++row) {
            r[col * 4 + row] =
                a[0 * 4 + row] * b[col * 4 + 0] +
                a[1 * 4 + row] * b[col * 4 + 1] +
                a[2 * 4 + row] * b[col * 4 + 2] +
                a[3 * 4 + row] * b[col * 4 + 3];
        }
    }
    return r;
}

inline Mat4 mat4Translate(float x, float y, float z) {
    Mat4 m = mat4Identity();
    m[12] = x; m[13] = y; m[14] = z;
    return m;
}

inline Mat4 mat4Scale(float x, float y, float z) {
    Mat4 m{};
    m[0] = x; m[5] = y; m[10] = z; m[15] = 1.0f;
    return m;
}

inline Mat4 mat4FromQuat(const float q[4]) {
    float x = q[0], y = q[1], z = q[2], w = q[3];
    float len = std::sqrt(x * x + y * y + z * z + w * w);
    if (len > 1e-6f) { x /= len; y /= len; z /= len; w /= len; }
    else { return mat4Identity(); }
    float xx = x * x, yy = y * y, zz = z * z;
    float xy = x * y, xz = x * z, yz = y * z;
    float wx = w * x, wy = w * y, wz = w * z;
    return {
        1.0f - 2.0f * (yy + zz), 2.0f * (xy + wz),        2.0f * (xz - wy),        0.0f,
        2.0f * (xy - wz),        1.0f - 2.0f * (xx + zz), 2.0f * (yz + wx),        0.0f,
        2.0f * (xz + wy),        2.0f * (yz - wx),        1.0f - 2.0f * (xx + yy), 0.0f,
        0.0f,                    0.0f,                    0.0f,                    1.0f
    };
}

inline Mat4 mat4EulerYXZ(float rx, float ry, float rz) {
    float cx = std::cos(rx), sx = std::sin(rx);
    float cy = std::cos(ry), sy = std::sin(ry);
    float cz = std::cos(rz), sz = std::sin(rz);
    Mat4 mx = mat4Identity(); mx[5] = cx; mx[6] = sx; mx[9] = -sx; mx[10] = cx;
    Mat4 my = mat4Identity(); my[0] = cy; my[2] = -sy; my[8] = sy; my[10] = cy;
    Mat4 mz = mat4Identity(); mz[0] = cz; mz[1] = sz; mz[4] = -sz; mz[5] = cz;
    return mat4Mul(my, mat4Mul(mx, mz));
}

inline Vec3 mat4TransformPoint(const Mat4& m, const Vec3& p) {
    return {
        m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12],
        m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13],
        m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14]
    };
}

inline Vec3 mat4TransformDir(const Mat4& m, const Vec3& d) {
    return {
        m[0] * d.x + m[4] * d.y + m[8] * d.z,
        m[1] * d.x + m[5] * d.y + m[9] * d.z,
        m[2] * d.x + m[6] * d.y + m[10] * d.z
    };
}

inline std::pair<float, float> quinticBlendWeights(float dur, float t) {
    float u = std::min(1.0f, t / std::max(1e-4f, dur));
    float u3 = u * u * u;
    float u4 = u3 * u;
    float u5 = u4 * u;
    return {1.0f - 10.0f * u3 + 15.0f * u4 - 6.0f * u5,
            (u - 6.0f * u3 + 8.0f * u4 - 3.0f * u5) * dur};
}

inline std::string sanitizeThemeId(const std::filesystem::path& p) {
    std::string stem = p.stem().string();
    std::string out = "model3d_";
    for (unsigned char c : stem) {
        if (std::isalnum(c)) out.push_back(static_cast<char>(std::tolower(c)));
        else if (c == '_' || c == '-') out.push_back('_');
    }
    return out;
}

inline float sampleTexBgraAsStraightRgba(const GlbTexture& tex, float u, float v,
                                         float& r, float& g, float& b) {
    if (tex.width <= 0 || tex.height <= 0 || tex.pbgra.empty()) {
        r = g = b = 1.0f;
        return 1.0f;
    }
    float cu = clampf(u - std::floor(u), 0.0f, 0.9999f);
    float cv = clampf(v - std::floor(v), 0.0f, 0.9999f);
    int tx = std::clamp(static_cast<int>(cu * tex.width), 0, tex.width - 1);
    int ty = std::clamp(static_cast<int>(cv * tex.height), 0, tex.height - 1);
    const uint8_t* px = tex.pbgra.data() + (static_cast<size_t>(ty) * tex.width + tx) * 4;
    float a = px[3] * (1.0f / 255.0f);
    float invA = (a > 0.01f) ? (1.0f / a) : 0.0f;
    b = clampf(px[0] * (1.0f / 255.0f) * invA, 0.0f, 1.0f);
    g = clampf(px[1] * (1.0f / 255.0f) * invA, 0.0f, 1.0f);
    r = clampf(px[2] * (1.0f / 255.0f) * invA, 0.0f, 1.0f);
    return a;
}

} // namespace

Model3DTheme::Model3DTheme(std::filesystem::path modelPath,
                           std::string id,
                           std::string displayName,
                           ColorF accentColor,
                           bool managedByParent)
    : modelPath_(std::move(modelPath)),
      id_(id.empty() ? sanitizeThemeId(modelPath_) : std::move(id)),
      displayName_(displayName.empty() ? modelPath_.stem().string() : std::move(displayName)),
      accentColor_(accentColor),
      managedByParent_(managedByParent) {}

bool Model3DTheme::probeModelFile(const std::filesystem::path& path, ThemeMetadata& outMeta) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec) || !std::filesystem::is_regular_file(path, ec)) return false;
    auto sz = std::filesystem::file_size(path, ec);
    if (ec || sz < 20) return false;
    outMeta = {};
    outMeta.id = sanitizeThemeId(path);
    outMeta.displayName = "3D · " + path.stem().string();
    outMeta.description = "自定义 .glb / .vrm 3D 卡通模型桌宠（D3D12 硬件蒙皮 Toon 渲染 + 全 360° 骨架动作）";
    outMeta.variants = {ThemeVariantInfo{"3D 卡通模型"}};
    outMeta.accentColor = ColorF::fromHex(0x6CD4FF);
    return true;
}

ThemeMetadata Model3DTheme::metadata() const {
    ThemeMetadata m;
    m.id = id_;
    m.displayName = displayName_;
    m.description = "真 3D 骨骼蒙皮卡通桌宠（D3D12 Toon 着色器 + 反面外扩描边 + 全 360° 小猫级动作与锁地惯性）";
    m.variants = {ThemeVariantInfo{"3D 卡通模型"}};
    m.accentColor = accentColor_;
    return m;
}

bool Model3DTheme::loadModelNow(const PngDecodeFn& decoder, std::string* outError) {
    if (loaded_) return true;
    loadAttempted_ = true;
    GlbModel parsed;
    if (!loadGlbFromFile(modelPath_, decoder, parsed, outError)) {
        return false;
    }
    model_ = std::move(parsed);
    loaded_ = !model_.submeshes.empty();
    restGlobalsValid_ = false;
    const size_t nBones = std::min<size_t>(64, model_.bones.size());
    std::array<uint8_t, 64> done{};
    auto computeRest = [&](auto&& self, size_t i) -> void {
        if (done[i]) return;
        const GlbBone& b = model_.bones[i];
        Mat4 local = mat4Mul(mat4Translate(b.restTranslation[0], b.restTranslation[1], b.restTranslation[2]),
                     mat4Mul(mat4FromQuat(b.restRotation),
                             mat4Scale(b.restScale[0], b.restScale[1], b.restScale[2])));
        if (b.parentIndex >= 0 && static_cast<size_t>(b.parentIndex) < nBones && b.parentIndex != static_cast<int>(i)) {
            self(self, static_cast<size_t>(b.parentIndex));
            restGlobals_[i] = mat4Mul(restGlobals_[static_cast<size_t>(b.parentIndex)], local);
        } else {
            restGlobals_[i] = local;
        }
        done[i] = 1;
    };
    for (size_t i = 0; i < nBones; ++i) computeRest(computeRest, i);
    // Cache orthonormalized column-major 3x3 rest basis matrices for world-space conjugated bone deltas.
    for (size_t i = 0; i < nBones; ++i) {
        const Mat4& g = restGlobals_[i];
        auto& r = restRot3_[i];
        for (int col = 0; col < 3; ++col) {
            const float x = g[col * 4 + 0];
            const float y = g[col * 4 + 1];
            const float z = g[col * 4 + 2];
            const float len = std::sqrt(x * x + y * y + z * z);
            const float inv = (len > 1e-6f) ? (1.0f / len) : 1.0f;
            r[col * 3 + 0] = x * inv;
            r[col * 3 + 1] = y * inv;
            r[col * 3 + 2] = z * inv;
        }
    }
    // Auto-detect rest arm abduction angle relative to hanging -Y (lowers A-pose/T-pose arms naturally!).
    auto detectArmRest = [&](int upperIdx, int lowerIdx, float fallbackSign,
                             float& outSideSign, float& outDropRad) {
        outSideSign = fallbackSign;
        outDropRad = 0.0f;
        if (upperIdx < 0 || static_cast<size_t>(upperIdx) >= nBones) return;
        const Mat4& ug = restGlobals_[static_cast<size_t>(upperIdx)];
        float dx = ug[4], dy = ug[5]; // fallback bone +Y axis
        if (lowerIdx >= 0 && static_cast<size_t>(lowerIdx) < nBones) {
            const Mat4& lg = restGlobals_[static_cast<size_t>(lowerIdx)];
            const float tx = lg[12] - ug[12];
            const float ty = lg[13] - ug[13];
            if (std::hypot(tx, ty) > 1e-4f) {
                dx = tx;
                dy = ty;
            }
        }
        outSideSign = (std::abs(dx) > 1e-4f) ? ((dx >= 0.0f) ? 1.0f : -1.0f) : fallbackSign;
        const float len = std::hypot(dx, dy);
        if (len <= 1e-4f) return;
        const float abduct = std::atan2(std::abs(dx), -dy);
        // Keep ~0.19 rad (~11 deg) clearance from skirt/waist; leaves already-hanging chibi arms untouched.
        outDropRad = clampf(abduct - 0.19f, 0.0f, 1.40f);
    };
    detectArmRest(model_.humanoid.upperArmL, model_.humanoid.lowerArmL, 1.0f, armSideSignL_, restArmDropL_);
    detectArmRest(model_.humanoid.upperArmR, model_.humanoid.lowerArmR, -1.0f, armSideSignR_, restArmDropR_);
    restGlobalsValid_ = (nBones > 0);
    return loaded_;
}

bool Model3DTheme::initialize(const ThemeRuntimeOptions& opts) {
    pngDecoder_ = opts.pngDecoder;
    scale_ = clampf(opts.scale, 0.25f, 4.5f);
    chaseSpeed_ = clampf(opts.chaseSpeed, 0.40f, 2.50f);
    followMode_ = opts.followMode;
    offset_ = opts.offset;
    loadModelNow(pngDecoder_);
    currentPose_ = evalPose(Model3DState::Idle, 0.0f, yaw_, 0.0f, 0.5f, -1.0f, -1.0f, -1.0f);
    return true;
}

void Model3DTheme::setScale(float scale) {
    scale_ = clampf(scale, 0.25f, 4.5f);
}

void Model3DTheme::onMonitorChanged(const RectI& area, float dpiScale, Vec2 cursorPos) {
    float newDpi = std::max(0.5f, dpiScale);
    bool isMonitorSwitch = initializedPos_ &&
        (area.left != monitorRect_.left || area.top != monitorRect_.top ||
         area.right != monitorRect_.right || area.bottom != monitorRect_.bottom ||
         std::abs(newDpi - dpiScale_) > 0.01f);
    monitorRect_ = area;
    dpiScale_ = newDpi;
    cursorPos_ = cursorPos;
    if (isMonitorSwitch) {
        chase_.onMonitorSwitched(area, dpiScale_);
        return;
    }
    chase_.reset(cursorPos, area, scale_, dpiScale_, offset_);
    chaseOut_ = chase_.lastOutput();
    charWorldPos_ = chaseOut_.position;
    yaw_ = chaseOut_.facingYaw3D;
    yawVel_ = 0.0f;
    poseHistInit_ = false;
    blend_ = {};
    idleQuietSec_ = 0.0f;
    petFocusActive_ = false;
    initializedPos_ = true;
}

void Model3DTheme::startState(Model3DState next, float dur) {
    if (state_ == next) return;
    state_ = next;
    blend_ = {true, dur, 0.0f, true};
}

bool Model3DTheme::isBusy() const {
    return blend_.active || flipDrive_.isActive() || twirlDrive_.isActive() ||
           particles_.hasAlive() || chaseOut_.speed > 20.0f * dpiScale_ ||
           state_ == Model3DState::Walk || state_ == Model3DState::Run ||
           state_ == Model3DState::PouncePrep || state_ == Model3DState::PounceAir ||
           state_ == Model3DState::PounceLand || state_ == Model3DState::SkidTurn ||
           state_ == Model3DState::SoftPetDance || state_ == Model3DState::SpinFall ||
           state_ == Model3DState::ClickWave || state_ == Model3DState::Wake;
}

void Model3DTheme::packPose(const AnimPose3D& p, std::array<float, kBlendFields>& o) {
    o[0] = p.yaw; o[1] = p.pitch; o[2] = p.roll; o[3] = p.squash;
    o[4] = p.airLift; o[5] = p.hipDrop;
    o[6] = p.headYaw; o[7] = p.headPitch; o[8] = p.headRoll;
    o[9] = p.spinePitch; o[10] = p.spineRoll;
    o[11] = p.armSwingL; o[12] = p.armRaiseL;
    o[13] = p.armSwingR; o[14] = p.armRaiseR;
    o[15] = p.elbowBendL; o[16] = p.elbowBendR;
    o[17] = p.legSwingL; o[18] = p.kneeBendL;
    o[19] = p.legSwingR; o[20] = p.kneeBendR;
    o[21] = p.tailWagY; o[22] = p.tailCurlX;
    o[23] = p.hairSwayX; o[24] = p.hairSwayZ;
    o[25] = p.skirtFlare; o[26] = p.shadowScale; o[27] = p.shadowAlpha;
}

void Model3DTheme::unpackPose(const std::array<float, kBlendFields>& v, AnimPose3D& p) {
    p.yaw = v[0]; p.pitch = v[1]; p.roll = v[2]; p.squash = clampf(v[3], 0.5f, 1.5f);
    p.airLift = v[4]; p.hipDrop = v[5];
    p.headYaw = v[6]; p.headPitch = v[7]; p.headRoll = v[8];
    p.spinePitch = v[9]; p.spineRoll = v[10];
    p.armSwingL = v[11]; p.armRaiseL = v[12];
    p.armSwingR = v[13]; p.armRaiseR = v[14];
    p.elbowBendL = v[15]; p.elbowBendR = v[16];
    p.legSwingL = v[17]; p.kneeBendL = v[18];
    p.legSwingR = v[19]; p.kneeBendR = v[20];
    p.tailWagY = v[21]; p.tailCurlX = v[22];
    p.hairSwayX = v[23]; p.hairSwayZ = v[24];
    p.skirtFlare = v[25]; p.shadowScale = clampf(v[26], 0.4f, 1.3f); p.shadowAlpha = clampf(v[27], 0.2f, 1.2f);
}

bool Model3DTheme::isSlowChannel(size_t idx) {
    return (idx >= 21 && idx <= 25); // Tail, hair, skirt lag organically (1.6x).
}

void Model3DTheme::applyPoseBlend(AnimPose3D& pose, float dt) {
    std::array<float, kBlendFields> cur{};
    packPose(pose, cur);
    if (!poseHistInit_) {
        prevPose_ = prevPrevPose_ = cur;
        blendDelta_.fill(0.0f);
        blendVel_.fill(0.0f);
        poseHistInit_ = true;
        return;
    }
    if (blend_.fresh) {
        blend_.fresh = false;
        const float invDt = 1.0f / std::max(0.004f, lastDt_);
        for (size_t i = 0; i < kBlendFields; ++i) {
            bool isYaw = (i == 0 || i == 6);
            float d = isYaw ? angleWrap(prevPose_[i] - cur[i]) : (prevPose_[i] - cur[i]);
            float v = isYaw ? angleWrap(prevPose_[i] - prevPrevPose_[i]) : (prevPose_[i] - prevPrevPose_[i]);
            blendDelta_[i] = d;
            blendVel_[i] = clampf(v * invDt, -18.0f, 18.0f);
        }
    }
    if (blend_.active) {
        blend_.t += dt;
        const float maxDur = blend_.dur * 1.6f;
        for (size_t i = 0; i < kBlendFields; ++i) {
            const float dur = isSlowChannel(i) ? maxDur : blend_.dur;
            if (blend_.t < dur) {
                auto [h00, h10] = quinticBlendWeights(dur, blend_.t);
                float off = blendDelta_[i] * h00 + blendVel_[i] * h10;
                cur[i] = (i == 0 || i == 6) ? angleWrap(cur[i] + off) : (cur[i] + off);
            }
        }
        if (blend_.t >= maxDur) blend_.active = false;
    }
    prevPrevPose_ = prevPose_;
    prevPose_ = cur;
    lastDt_ = dt;
    unpackPose(cur, pose);
}

void Model3DTheme::updateInertiaAndGaze(AnimPose3D& pose, float dt) {
    const float h = dt * 0.25f;
    for (int i = 0; i < 4; ++i) {
        const float lv = 1.0f - std::exp(-h / 0.04f);
        lagVx_ = lerpf(lagVx_, chaseOut_.velocity.x, lv);
        lagVy_ = lerpf(lagVy_, chaseOut_.velocity.y, lv);
        tailSwingV_ += ((clampf(yawVel_, -8.0f, 8.0f) * 0.14f - tailSwingX_) * 180.0f - tailSwingV_ * 12.0f) * h;
        tailSwingX_ += tailSwingV_ * h;
        hairSwingV_ += ((clampf(yawVel_, -8.0f, 8.0f) * 0.09f - hairSwingX_) * 170.0f - hairSwingV_ * 11.0f) * h;
        hairSwingX_ += hairSwingV_ * h;
        const float speedArmDrive = clampf(std::hypot(lagVx_, lagVy_) * 0.00018f + std::abs(yawVel_) * 0.025f, 0.0f, 0.16f);
        armInertiaV_ += ((speedArmDrive - armInertiaX_) * 130.0f - armInertiaV_ * 10.5f) * h;
        armInertiaX_ += armInertiaV_ * h;
    }

    const float ax = cursorPos_.x - charWorldPos_.x;
    const float ay = cursorPos_.y - (charWorldPos_.y - 48.0f * scale_ * dpiScale_);
    float tyaw = 0.0f, tpitch = 0.0f;
    if (state_ == Model3DState::Idle || state_ == Model3DState::Sit || state_ == Model3DState::ClickWave) {
        float dist = std::hypot(ax, ay);
        if (dist > 18.0f * dpiScale_) {
            tyaw = clampf(angleWrap(std::atan2(ax, std::max(40.0f * dpiScale_, 120.0f * dpiScale_)) - yaw_) * 0.5f, -0.58f, 0.58f);
            tpitch = clampf(ay / (260.0f * dpiScale_), -0.26f, 0.26f);
        }
    }
    const float lk = 1.0f - std::exp(-dt / 0.06f);
    lookYaw_ = lerpf(lookYaw_, tyaw, lk);
    lookPitch_ = lerpf(lookPitch_, tpitch, lk);

    pose.headYaw += lookYaw_;
    pose.headPitch += lookPitch_;
    pose.armRaiseL += clampf(armInertiaX_, 0.0f, 0.18f);
    pose.armRaiseR += clampf(armInertiaX_, 0.0f, 0.18f);
    pose.tailWagY += clampf(-tailSwingX_, -0.55f, 0.55f);
    pose.hairSwayZ += clampf(-hairSwingX_, -0.35f, 0.35f);
    pose.hairSwayX += clampf(std::hypot(chaseOut_.velocity.x, chaseOut_.velocity.y) * 0.00028f, 0.0f, 0.32f);
}

void Model3DTheme::update(const InputSnapshot& input, double dtRaw) {
    float dt = clampf(static_cast<float>(dtRaw), 0.001f, 0.05f);
    animTime_ += dt;
    dpiScale_ = std::max(0.5f, input.dpiScale);
    monitorRect_ = input.monitorRect;
    cursorPos_ = input.cursorPos;

    if (!loadAttempted_) loadModelNow(pngDecoder_);
    if (!initializedPos_) onMonitorChanged(monitorRect_, dpiScale_, cursorPos_);

    double nowMs = animTime_ * 1000.0;
    bool moved = (length2(input.delta) > 3.5f * dpiScale_ || input.speed > 55.0f * dpiScale_);
    if (gesture_.add(cursorPos_, nowMs)) {
        auto gr = gesture_.read(nowMs);
        if (gr.kind == GestureKind::HardShake && animTime_ >= gestureCooldown_) {
            activeAction_ = Model3DState::SpinFall;
            actionStart_ = animTime_;
            actionUntil_ = animTime_ + 2.1;
            gestureCooldown_ = animTime_ + 2.3;
            idleQuietSec_ = 0.0f;
            petFocusActive_ = false;
        } else if (gr.kind == GestureKind::SoftPet && animTime_ >= gestureCooldown_ && state_ != Model3DState::SpinFall) {
            activeAction_ = Model3DState::SoftPetDance;
            actionStart_ = animTime_;
            actionUntil_ = animTime_ + 2.1;
            gestureCooldown_ = animTime_ + 2.3;
            petFocusScreen_ = chaseOut_.position;
            petFocusActive_ = true;
            idleQuietSec_ = 0.0f;
        }
    }

    if (input.shakeTriggered) {
        activeAction_ = Model3DState::SpinFall;
        actionStart_ = animTime_;
        actionUntil_ = animTime_ + 2.1;
        idleQuietSec_ = 0.0f;
        petFocusActive_ = false;
    } else if (input.leftClicked) {
        activeAction_ = Model3DState::ClickWave;
        actionStart_ = animTime_;
        actionUntil_ = animTime_ + 0.95;
        idleQuietSec_ = 0.0f;
        petFocusActive_ = false;
    } else if (input.rightClicked || input.middleClicked) {
        activeAction_ = Model3DState::SoftPetDance;
        actionStart_ = animTime_;
        actionUntil_ = animTime_ + 1.5;
        idleQuietSec_ = 0.0f;
    }

    const WheelDominantAxis wheelAxis = resolveWheelAxis(input.effectiveWheelY(), input.effectiveWheelX());
    if (wheelAxis == WheelDominantAxis::Vertical) {
        twirlDrive_.reset();
        flipDrive_.impulse(somersaultDeltaFromWheelY(input.effectiveWheelY()), 9.8f, 0.22f);
        activeAction_ = Model3DState::Roll;
        actionStart_ = animTime_;
        actionUntil_ = animTime_ + 0.85;
        idleQuietSec_ = 0.0f;
    } else if (wheelAxis == WheelDominantAxis::Horizontal) {
        flipDrive_.reset();
        twirlDrive_.impulse(input.effectiveWheelX(), 10.6f, 0.22f);
        activeAction_ = Model3DState::WheelSpin;
        actionStart_ = animTime_;
        actionUntil_ = animTime_ + 0.85;
        idleQuietSec_ = 0.0f;
    }

    flipDrive_.step(dt);
    twirlDrive_.step(dt);
    if (activeAction_ == Model3DState::Roll) {
        actionUntil_ = flipDrive_.isActive() ? (animTime_ + 0.12) : animTime_;
    } else if (activeAction_ == Model3DState::WheelSpin) {
        actionUntil_ = twirlDrive_.isActive() ? (animTime_ + 0.12) : animTime_;
    }

    bool actionActive = (animTime_ < actionUntil_);
    if (!actionActive) petFocusActive_ = false;
    if (moved || input.dragging || actionActive) {
        idleQuietSec_ = 0.0f;
    } else if (chaseOut_.atHome) {
        idleQuietSec_ += dt;
    }

    const bool wasAsleep = (state_ == Model3DState::Sleep);
    if (wasAsleep && (moved || input.dragging || actionActive)) wakeTimer_ = 0.34f;
    else if (wakeTimer_ > 0.0f) wakeTimer_ = std::max(0.0f, wakeTimer_ - dt);

    const bool isWaitCursor = (input.semanticCursor == CursorSemantic::Wait);
    const bool lockMove = (wasAsleep && !moved && !input.dragging && !actionActive) ||
                          (!moved && !input.dragging && !actionActive && chaseOut_.atHome && idleQuietSec_ >= 1.4f) ||
                          (actionActive && (activeAction_ == Model3DState::SpinFall ||
                                            activeAction_ == Model3DState::Roll ||
                                            activeAction_ == Model3DState::WheelSpin));

    if (!managedByParent_) {
        ChaseInput cin{};
        cin.cursorPos = cursorPos_;
        cin.cursorDelta = input.delta;
        cin.cursorSpeed = input.speed;
        cin.quietSeconds = idleQuietSec_;
        cin.monitorRect = monitorRect_;
        cin.scale = scale_;
        cin.dpiScale = dpiScale_;
        cin.speedScale = chaseSpeed_;
        cin.userOffset = offset_;
        cin.movementLocked = lockMove;
        cin.dragging = input.dragging;
        cin.directFollow = (followMode_ == FollowMode::Direct);
        cin.allowPounce = (!input.dragging && !actionActive);
        if (petFocusActive_ && activeAction_ == Model3DState::SoftPetDance && !input.dragging) {
            cin.hasOverrideTarget = true;
            cin.overrideTarget = petFocusScreen_;
        }
        chaseOut_ = chase_.step(cin, dt);
    }

    charWorldPos_ = chaseOut_.position;

    Model3DState next = Model3DState::Idle;
    if (actionActive) next = activeAction_;
    else if (wakeTimer_ > 0.0f) next = Model3DState::Wake;
    else if (chaseOut_.state == ChaseState::PouncePrep) next = Model3DState::PouncePrep;
    else if (chaseOut_.state == ChaseState::PounceAir) next = Model3DState::PounceAir;
    else if (chaseOut_.state == ChaseState::PounceLand) next = Model3DState::PounceLand;
    else if (chaseOut_.state == ChaseState::SkidTurn) next = Model3DState::SkidTurn;
    else if (chaseOut_.state == ChaseState::AccelerateRun) next = Model3DState::Run;
    else if (chaseOut_.state == ChaseState::Walk) next = Model3DState::Walk;
    else if (wasAsleep && !moved && !input.dragging) next = Model3DState::Sleep;
    else if (chaseOut_.atHome && idleQuietSec_ >= 3.4f) next = Model3DState::Sleep;
    else if (isWaitCursor && chaseOut_.atHome && chaseOut_.speed < 40.0f) next = Model3DState::Loading;
    else if (chaseOut_.atHome && idleQuietSec_ >= 1.4f) next = Model3DState::Sit;

    if (next != state_) {
        float dur = (next == Model3DState::Sleep) ? 0.28f
                  : (next == Model3DState::Sit) ? 0.22f
                  : (next == Model3DState::Wake) ? 0.14f
                  : (next == Model3DState::PouncePrep || next == Model3DState::PounceAir) ? 0.08f
                  : 0.15f;
        startState(next, dur);
    }

    if (state_ == Model3DState::SoftPetDance || state_ == Model3DState::ClickWave) {
        float err = angleWrap(0.0f - yaw_);
        yawVel_ = clampf(yawVel_ + (220.0f * err - 26.0f * yawVel_) * dt, -12.0f, 12.0f);
        yaw_ = angleWrap(yaw_ + yawVel_ * dt);
    } else {
        yaw_ = chaseOut_.facingYaw3D;
        yawVel_ = chaseOut_.yawVel3D;
    }

    float airNorm = chaseOut_.airHeight / 92.0f;
    AnimPose3D live = evalPose(state_, animTime_, yaw_, chaseOut_.stridePhase,
                               chaseOut_.stateProgress, airNorm,
                               chaseOut_.shadowScale, chaseOut_.shadowAlpha);
    applyPoseBlend(live, dt);
    updateInertiaAndGaze(live, dt);
    currentPose_ = live;
    particles_.update(dt);
}

Model3DTheme::AnimPose3D Model3DTheme::evalPose(Model3DState st, float t, float yawRad,
                                                float stridePhase, float locoProg, float airNorm,
                                                float shScale, float shAlpha,
                                                double actionStartOverride) const {
    const double effStart = (actionStartOverride >= 0.0) ? actionStartOverride : actionStart_;
    AnimPose3D p;
    p.yaw = yawRad;
    float breath = 0.5f - 0.5f * std::cos(t * 2.8f);
    p.spinePitch = breath * 0.032f;
    // Unified world-space limb conventions (applied in evalDelta via worldDeltaToBoneLocal):
    //   armRaise = 0 -> relaxed downward hang (~11 deg skirt clearance)
    //   armSwing > 0 -> swing forward (+Z);  legSwing > 0 -> swing backward (-Z)
    //   elbowBend > 0 -> bend forearm forward (+Z) with slight inward curl
    p.armRaiseL = 0.02f + breath * 0.03f;
    p.armRaiseR = 0.02f + breath * 0.025f;
    p.armSwingL = 0.05f + 0.04f * std::sin(t * 1.4f);
    p.armSwingR = 0.05f + 0.04f * std::sin(t * 1.4f + 0.9f);
    p.elbowBendL = 0.24f + 0.04f * breath;
    p.elbowBendR = 0.22f + 0.04f * std::sin(t * 2.1f);
    p.tailWagY = 0.20f * std::sin(t * 2.2f);
    p.hairSwayZ = 0.05f * std::sin(t * 1.7f);
    p.shadowScale = (shScale >= 0.0f) ? shScale : 1.0f;
    p.shadowAlpha = (shAlpha >= 0.0f) ? shAlpha : 1.0f;

    switch (st) {
    case Model3DState::Idle:
        break;
    case Model3DState::Walk: {
        float s = std::sin(stridePhase);
        p.airLift = std::abs(s) * 0.03f;
        p.pitch = 0.06f;
        p.legSwingL = s * 0.45f; p.legSwingR = -s * 0.45f;
        p.kneeBendL = std::max(0.0f, -std::cos(stridePhase)) * 0.35f;
        p.kneeBendR = std::max(0.0f, std::cos(stridePhase)) * 0.35f;
        p.armRaiseL = 0.04f; p.armRaiseR = 0.04f;
        p.armSwingL = s * 0.44f; p.armSwingR = -s * 0.44f;
        p.elbowBendL = 0.26f + std::max(0.0f, p.armSwingL) * 0.45f;
        p.elbowBendR = 0.26f + std::max(0.0f, p.armSwingR) * 0.45f;
        p.tailWagY = s * 0.28f;
        p.skirtFlare = 0.06f;
        break;
    }
    case Model3DState::Run: {
        float w = stridePhase * 1.15f;
        float s = std::sin(w);
        p.airLift = std::abs(s) * 0.07f;
        p.pitch = 0.16f;
        p.headPitch = -0.10f;
        p.legSwingL = s * 0.72f; p.legSwingR = -s * 0.72f;
        p.kneeBendL = std::max(0.0f, -std::cos(w)) * 0.65f;
        p.kneeBendR = std::max(0.0f, std::cos(w)) * 0.65f;
        p.armRaiseL = 0.08f; p.armRaiseR = 0.08f;
        p.armSwingL = s * 0.72f; p.armSwingR = -s * 0.72f;
        p.elbowBendL = 0.72f; p.elbowBendR = 0.72f;
        p.tailWagY = s * 0.36f;
        p.hairSwayX = 0.24f;
        p.skirtFlare = 0.16f;
        p.shadowScale = 0.88f;
        break;
    }
    case Model3DState::PouncePrep: {
        float e = smoothstep(0.0f, 1.0f, locoProg);
        p.squash = lerpf(1.0f, 0.80f, e);
        p.pitch = 0.18f;
        p.hipDrop = 0.08f * e;
        p.armRaiseL = 0.12f; p.armRaiseR = 0.12f;
        p.armSwingL = -0.35f; p.armSwingR = -0.35f;
        p.elbowBendL = 0.55f; p.elbowBendR = 0.55f;
        p.shadowScale = lerpf(1.0f, 1.12f, e);
        break;
    }
    case Model3DState::PounceAir: {
        float u = clampf(locoProg, 0.0f, 1.0f);
        p.airLift = (airNorm >= 0.0f) ? clampf(airNorm, 0.0f, 0.65f) : 0.30f;
        p.pitch = lerpf(-0.14f, 0.18f, u);
        p.armRaiseL = 0.48f; p.armRaiseR = 0.48f;
        p.armSwingL = 0.35f; p.armSwingR = 0.35f;
        p.elbowBendL = 0.42f; p.elbowBendR = 0.42f;
        p.legSwingL = -0.35f; p.legSwingR = 0.42f;
        p.kneeBendL = 0.45f; p.kneeBendR = 0.30f;
        p.hairSwayX = 0.34f;
        p.skirtFlare = 0.22f;
        break;
    }
    case Model3DState::PounceLand: {
        float rec = smoothstep(0.2f, 1.0f, locoProg);
        p.squash = lerpf(0.78f, 1.0f, rec);
        p.hipDrop = 0.08f * (1.0f - rec);
        p.armRaiseL = 0.14f * (1.0f - rec);
        p.armRaiseR = 0.14f * (1.0f - rec);
        p.shadowScale = lerpf(1.12f, 1.0f, rec);
        break;
    }
    case Model3DState::SkidTurn:
        p.pitch = -0.16f;
        p.armRaiseL = 0.42f; p.armRaiseR = 0.42f;
        p.armSwingL = 0.18f; p.armSwingR = 0.18f;
        p.elbowBendL = 0.40f; p.elbowBendR = 0.40f;
        p.hairSwayZ = 0.30f;
        p.skirtFlare = 0.20f;
        break;
    case Model3DState::Sit:
        p.hipDrop = 0.13f;
        p.legSwingL = -1.05f; p.legSwingR = -1.05f;
        p.kneeBendL = 1.12f; p.kneeBendR = 1.12f;
        p.armRaiseL = -0.02f; p.armRaiseR = -0.02f;
        p.armSwingL = 0.32f; p.armSwingR = 0.32f;
        p.elbowBendL = 0.46f; p.elbowBendR = 0.46f;
        p.headRoll = 0.10f * std::sin(t * 1.4f);
        p.tailWagY = 0.35f;
        p.shadowScale = 1.08f;
        break;
    case Model3DState::Sleep:
        p.hipDrop = 0.15f;
        p.pitch = 0.16f;
        p.roll = 0.08f;
        p.headRoll = 0.22f;
        p.headPitch = 0.28f;
        p.legSwingL = -1.18f; p.legSwingR = -1.18f;
        p.kneeBendL = 1.32f; p.kneeBendR = 1.32f;
        p.armRaiseL = -0.04f; p.armRaiseR = -0.04f;
        p.armSwingL = 0.38f; p.armSwingR = 0.38f;
        p.elbowBendL = 0.58f; p.elbowBendR = 0.58f;
        p.tailCurlX = -0.35f;
        p.shadowScale = 1.16f;
        break;
    case Model3DState::Wake: {
        float u = clampf(1.0f - wakeTimer_ / 0.34f, 0.0f, 1.0f);
        float s = std::sin(u * kPi);
        p.airLift = 0.05f * s;
        p.armRaiseL = 0.02f + 0.95f * s;
        p.armRaiseR = 0.02f + 0.95f * s;
        p.armSwingL = 0.30f * s;
        p.armSwingR = 0.30f * s;
        p.elbowBendL = 0.32f;
        p.elbowBendR = 0.32f;
        break;
    }
    case Model3DState::Loading:
        p.hipDrop = 0.14f;
        p.legSwingL = -1.05f; p.legSwingR = -1.05f;
        p.kneeBendL = 1.15f; p.kneeBendR = 1.15f;
        p.armRaiseL = -0.02f; p.armRaiseR = -0.02f;
        p.armSwingL = 0.32f; p.armSwingR = 0.32f;
        p.elbowBendL = 0.46f; p.elbowBendR = 0.46f;
        p.headRoll = 0.16f * std::sin(t * 2.2f);
        break;
    case Model3DState::SoftPetDance: {
        float beat = t * 9.5f;
        float sway = std::sin(beat * 0.5f);
        p.yaw = 0.0f;
        p.airLift = std::abs(std::sin(beat)) * 0.07f;
        p.roll = sway * 0.10f;
        p.headRoll = -sway * 0.18f;
        p.armRaiseL = 0.52f + sway * 0.32f;
        p.armRaiseR = 0.52f - sway * 0.32f;
        p.armSwingL = 0.28f; p.armSwingR = 0.28f;
        p.elbowBendL = 0.50f + sway * 0.20f;
        p.elbowBendR = 0.50f - sway * 0.20f;
        p.tailWagY = sway * 0.55f;
        break;
    }
    case Model3DState::SpinFall: {
        float u = clampf(static_cast<float>((t - effStart) / 2.1), 0.0f, 1.0f);
        p.yaw += u * kTau * 2.2f * (1.0f - smoothstep(0.35f, 0.55f, u));
        float flop = smoothstep(0.45f, 0.60f, u) * (1.0f - smoothstep(0.84f, 0.96f, u));
        p.roll = flop * 1.35f;
        p.airLift = flop * 0.14f;
        p.armRaiseL = 0.55f * flop; p.armRaiseR = 0.55f * flop;
        break;
    }
    case Model3DState::ClickWave:
        p.yaw = 0.0f;
        p.airLift = std::abs(std::sin(t * 7.0f)) * 0.05f;
        p.armRaiseL = 0.02f;
        p.armSwingL = 0.08f;
        p.elbowBendL = 0.28f;
        p.armRaiseR = 1.65f + 0.26f * std::sin(t * 14.0f);
        p.armSwingR = 0.25f;
        p.elbowBendR = 0.62f;
        p.headRoll = -0.14f;
        break;
    case Model3DState::Roll: {
        const float arc = flipDrive_.hopArc();
        p.pitch = flipDrive_.angle;
        p.airLift = 0.10f + 0.28f * arc;
        p.shadowScale = 1.0f - 0.26f * arc;
        p.shadowAlpha = 1.0f - 0.30f * arc;
        break;
    }
    case Model3DState::WheelSpin: {
        const float arc = twirlDrive_.hopArc();
        p.yaw += twirlDrive_.angle;
        p.roll = -twirlDrive_.dir * 0.18f * arc;
        p.airLift = 0.10f * arc;
        p.tailWagY = -twirlDrive_.dir * 0.55f * arc;
        break;
    }
    }
    return p;
}

void Model3DTheme::buildBonePalette(const AnimPose3D& pose, std::array<float, 64 * 16>& outBones,
                                    uint32_t& outCount) const {
    const size_t n = std::min<size_t>(64, model_.bones.size());
    outCount = static_cast<uint32_t>(std::max<size_t>(1, n));
    for (uint32_t i = 0; i < 64; ++i) {
        Mat4 id = mat4Identity();
        std::memcpy(outBones.data() + static_cast<size_t>(i) * 16, id.data(), 16 * sizeof(float));
    }
    if (n == 0) return;

    const auto& hm = model_.humanoid;
    auto containsBone = [](const std::vector<int>& vec, int idx) {
        return std::find(vec.begin(), vec.end(), idx) != vec.end();
    };

    std::array<Mat4, 64> globals{};
    std::array<uint8_t, 64> computed{};

    // Conjugate a character-world-space rotation (+X left, +Y up, +Z forward) into bone-local space:
    //   delta = R_rest^T * R_world * R_rest
    // Eliminates T-pose/A-pose/Blender-axis/VRM-axis quirks across arbitrary rigs.
    auto worldDeltaToBoneLocal = [&](int idx, float wx, float wy, float wz) -> Mat4 {
        Mat4 rWorld = mat4EulerYXZ(wx, wy, wz);
        if (!restGlobalsValid_ || idx < 0 || static_cast<size_t>(idx) >= n) return rWorld;
        const auto& r = restRot3_[static_cast<size_t>(idx)];
        Mat4 rRest{
            r[0], r[1], r[2], 0.0f,
            r[3], r[4], r[5], 0.0f,
            r[6], r[7], r[8], 0.0f,
            0.0f, 0.0f, 0.0f, 1.0f
        };
        Mat4 rRestT{
            r[0], r[3], r[6], 0.0f,
            r[1], r[4], r[7], 0.0f,
            r[2], r[5], r[8], 0.0f,
            0.0f, 0.0f, 0.0f, 1.0f
        };
        return mat4Mul(rRestT, mat4Mul(rWorld, rRest));
    };

    auto evalDelta = [&](int idx) -> Mat4 {
        if (idx == hm.hips) return mat4Translate(0.0f, -pose.hipDrop / std::max(0.01f, model_.scaleNorm), 0.0f);
        if (idx == hm.spine || idx == hm.chest) return worldDeltaToBoneLocal(idx, pose.spinePitch * 0.5f, 0.0f, pose.spineRoll * 0.5f);
        if (idx == hm.neck) return worldDeltaToBoneLocal(idx, pose.headPitch * 0.35f, pose.headYaw * 0.35f, pose.headRoll * 0.35f);
        if (idx == hm.head) return worldDeltaToBoneLocal(idx, pose.headPitch * 0.65f, pose.headYaw * 0.65f, pose.headRoll * 0.65f);
        if (idx == hm.upperArmL) {
            return worldDeltaToBoneLocal(idx, -pose.armSwingL, 0.0f, armSideSignL_ * (pose.armRaiseL - restArmDropL_));
        }
        if (idx == hm.upperArmR) {
            return worldDeltaToBoneLocal(idx, -pose.armSwingR, 0.0f, armSideSignR_ * (pose.armRaiseR - restArmDropR_));
        }
        if (idx == hm.lowerArmL) {
            return worldDeltaToBoneLocal(idx, -pose.elbowBendL, 0.0f, -armSideSignL_ * pose.elbowBendL * 0.18f);
        }
        if (idx == hm.lowerArmR) {
            return worldDeltaToBoneLocal(idx, -pose.elbowBendR, 0.0f, -armSideSignR_ * pose.elbowBendR * 0.18f);
        }
        if (idx == hm.upperLegL) return worldDeltaToBoneLocal(idx, pose.legSwingL, 0.0f, 0.0f);
        if (idx == hm.upperLegR) return worldDeltaToBoneLocal(idx, pose.legSwingR, 0.0f, 0.0f);
        if (idx == hm.lowerLegL) return worldDeltaToBoneLocal(idx, pose.kneeBendL, 0.0f, 0.0f);
        if (idx == hm.lowerLegR) return worldDeltaToBoneLocal(idx, pose.kneeBendR, 0.0f, 0.0f);
        if (containsBone(hm.tailBones, idx)) return mat4EulerYXZ(pose.tailCurlX * 0.5f, pose.tailWagY * 0.55f, 0.0f);
        if (containsBone(hm.hairBones, idx)) return mat4EulerYXZ(pose.hairSwayX * 0.45f, 0.0f, pose.hairSwayZ * 0.45f);
        if (containsBone(hm.skirtBones, idx)) return mat4EulerYXZ(pose.skirtFlare * 0.4f, 0.0f, 0.0f);
        return mat4Identity();
    };

    auto computeGlobal = [&](auto&& self, size_t i) -> void {
        if (computed[i]) return;
        const GlbBone& b = model_.bones[i];
        Mat4 localT = mat4Translate(b.restTranslation[0], b.restTranslation[1], b.restTranslation[2]);
        Mat4 localR = mat4FromQuat(b.restRotation);
        Mat4 localS = mat4Scale(b.restScale[0], b.restScale[1], b.restScale[2]);
        Mat4 delta = evalDelta(static_cast<int>(i));
        Mat4 local = mat4Mul(localT, mat4Mul(mat4Mul(localR, delta), localS));
        if (b.parentIndex >= 0 && static_cast<size_t>(b.parentIndex) < n && b.parentIndex != static_cast<int>(i)) {
            self(self, static_cast<size_t>(b.parentIndex));
            globals[i] = mat4Mul(globals[static_cast<size_t>(b.parentIndex)], local);
        } else {
            globals[i] = local;
        }
        computed[i] = 1;
    };

    for (size_t i = 0; i < n; ++i) {
        computeGlobal(computeGlobal, i);
        Mat4 skin = mat4Mul(globals[i], model_.bones[i].inverseBind);
        std::memcpy(outBones.data() + i * 16, skin.data(), 16 * sizeof(float));
    }
}

void Model3DTheme::populateGpuScene(gpu::GpuFrameScene& outScene, const AnimPose3D& pose,
                                    int widthDip, int heightDip, Vec2 pivotDip,
                                    float scale, float dpiScale) const {
    outScene.clear();
    if (!loaded_) return;

    const int wPx = std::max(1, static_cast<int>(std::ceil(widthDip * dpiScale)));
    const int hPx = std::max(1, static_cast<int>(std::ceil(heightDip * dpiScale)));
    outScene.widthPx = wPx;
    outScene.heightPx = hPx;
    outScene.globalAlpha = 255;
    outScene.hasVolumetricScene = true;

    // 2-layer ground shadow matching Cat/Humanoid visual style.
    const float liftPx = pose.airLift * 96.0f * scale;
    const float umbraFade = clampf(1.0f - liftPx / std::max(1.0f, 36.0f * scale), 0.0f, 1.0f);
    outScene.shadows.push_back(gpu::GpuSoftShadowCmd{
        (pivotDip.x + 2.0f * scale) * dpiScale,
        (pivotDip.y + 1.5f * scale) * dpiScale,
        28.0f * scale * pose.shadowScale * dpiScale,
        6.5f * scale * pose.shadowScale * dpiScale,
        0.12f, 0.12f, 0.20f, 0.20f * pose.shadowAlpha
    });
    outScene.shadows.push_back(gpu::GpuSoftShadowCmd{
        pivotDip.x * dpiScale,
        (pivotDip.y + 1.0f * scale) * dpiScale,
        15.0f * scale * pose.shadowScale * dpiScale,
        3.5f * scale * pose.shadowScale * dpiScale,
        0.10f, 0.10f, 0.18f, 0.22f * pose.shadowAlpha * umbraFade
    });

    // Build RH elevated 22-degree orthographic viewProj matrix (matches Cat/Toothless!).
    const float charHeightDip = 104.0f * scale;
    const float pxPerUnit = charHeightDip * dpiScale;
    const float sx = (2.0f * pxPerUnit) / static_cast<float>(wPx);
    const float sy = (2.0f * pxPerUnit) / static_cast<float>(hPx);
    const float sz = 1.0f / 6.0f; // Maps viewZ in [-3..+3] -> NDC z in [0..1] (closer = smaller Z).
    const float tx = (pivotDip.x * dpiScale / static_cast<float>(wPx)) * 2.0f - 1.0f;
    const float ty = 1.0f - (pivotDip.y * dpiScale / static_cast<float>(hPx)) * 2.0f;

    // Camera basis: right=(1,0,0), up=(0,cos22,-sin22), camZ=(0,sin22,cos22).
    Mat4 view{
        1.0f,  0.0f,    0.0f,    0.0f,
        0.0f,  kRigCE,  kRigSE,  0.0f,
        0.0f, -kRigSE,  kRigCE,  0.0f,
        0.0f,  0.0f,    0.0f,    1.0f
    };
    Mat4 proj{
        sx,   0.0f, 0.0f, 0.0f,
        0.0f, sy,   0.0f, 0.0f,
        0.0f, 0.0f, -sz,  0.0f,
        tx,   ty,   0.5f, 1.0f
    };

    const float sq = clampf(pose.squash, 0.55f, 1.50f);
    const float sqXZ = 1.0f / std::sqrt(sq);
    Mat4 normT = mat4Translate(model_.centerOffsetX, model_.groundOffsetY, model_.centerOffsetZ);
    Mat4 normS = mat4Scale(model_.scaleNorm, model_.scaleNorm, model_.scaleNorm);
    Mat4 pivotUp = mat4Translate(0.0f, 0.48f, 0.0f);
    Mat4 pivotDn = mat4Translate(0.0f, -0.48f, 0.0f);
    Mat4 rot = mat4EulerYXZ(pose.pitch, pose.yaw, pose.roll);
    Mat4 worldM = mat4Mul(mat4Translate(0.0f, pose.airLift, 0.0f),
                  mat4Mul(pivotUp,
                  mat4Mul(rot,
                  mat4Mul(pivotDn,
                  mat4Mul(mat4Scale(sqXZ, sq, sqXZ),
                  mat4Mul(normS, normT))))));

    gpu::GpuMesh3DCmd cmd{};
    cmd.viewProj = mat4Mul(proj, view);
    cmd.model = worldM;
    cmd.lightDir[0] = 0.35f; cmd.lightDir[1] = 0.68f; cmd.lightDir[2] = 0.64f;
    cmd.rimColor[0] = lerpf(1.0f, accentColor_.r, 0.35f);
    cmd.rimColor[1] = lerpf(1.0f, accentColor_.g, 0.35f);
    cmd.rimColor[2] = lerpf(1.0f, accentColor_.b, 0.35f);
    cmd.globalAlpha = 1.0f;
    cmd.outlineScale = 1.0f;
    buildBonePalette(pose, cmd.boneMatrices, cmd.boneCount);

    cmd.submeshes.reserve(model_.submeshes.size());
    for (const auto& sm : model_.submeshes) {
        if (sm.vertices.empty() || sm.indices.empty()) continue;
        gpu::GpuMesh3DSubmesh outSm{};
        outSm.meshId = sm.meshId;
        outSm.verts = sm.vertices.data();
        outSm.vertCount = static_cast<uint32_t>(sm.vertices.size());
        outSm.indices = sm.indices.data();
        outSm.indexCount = static_cast<uint32_t>(sm.indices.size());
        if (sm.materialIndex >= 0 && static_cast<size_t>(sm.materialIndex) < model_.materials.size()) {
            const GlbMaterial& mat = model_.materials[static_cast<size_t>(sm.materialIndex)];
            std::memcpy(outSm.baseColor, mat.baseColor, sizeof(outSm.baseColor));
            outSm.metallicHint = mat.metallicHint;
            outSm.doubleSided = mat.doubleSided;
            outSm.alphaMask = mat.alphaMask;
            outSm.outlineWidth = (mat.baseColor[3] < 0.95f) ? 0.0f : (0.0036f / std::max(0.01f, model_.scaleNorm));
            if (mat.textureIndex >= 0 && static_cast<size_t>(mat.textureIndex) < model_.textures.size()) {
                const GlbTexture& tex = model_.textures[static_cast<size_t>(mat.textureIndex)];
                outSm.baseColorTexId = tex.texId;
                outSm.texRgba = tex.pbgra.data();
                outSm.texW = tex.width;
                outSm.texH = tex.height;
            }
        }
        cmd.submeshes.push_back(outSm);
    }
    outScene.meshes3D.push_back(std::move(cmd));
}

void Model3DTheme::renderCpuFallback(Canvas2D& canvas, const AnimPose3D& pose,
                                     Vec2 pivotDip, float scale, float dpiScale) const {
    canvas.setTransform(Mat2D::scale(dpiScale, dpiScale));
    if (!loaded_) {
        canvas.fillCircle({pivotDip.x, pivotDip.y - 44.0f * scale}, 26.0f * scale, ColorF::fromHex(0xF6F6F3));
        canvas.fillCircle({pivotDip.x, pivotDip.y - 44.0f * scale}, 22.0f * scale, accentColor_);
        return;
    }

    const float pxPerUnit = 104.0f * scale;
    canvas.fillSoftShadowEllipse({pivotDip.x + 2.0f * scale, pivotDip.y + 1.5f * scale},
                                 26.0f * scale * pose.shadowScale, 6.0f * scale * pose.shadowScale,
                                 ColorF{0.12f, 0.12f, 0.20f, 0.20f * pose.shadowAlpha});

    const float sq = clampf(pose.squash, 0.55f, 1.50f);
    const float sqXZ = 1.0f / std::sqrt(sq);
    Mat4 normT = mat4Translate(model_.centerOffsetX, model_.groundOffsetY, model_.centerOffsetZ);
    Mat4 normS = mat4Scale(model_.scaleNorm, model_.scaleNorm, model_.scaleNorm);
    Mat4 worldM = mat4Mul(mat4Translate(0.0f, pose.airLift, 0.0f),
                  mat4Mul(mat4Translate(0.0f, 0.48f, 0.0f),
                  mat4Mul(mat4EulerYXZ(pose.pitch, pose.yaw, pose.roll),
                  mat4Mul(mat4Translate(0.0f, -0.48f, 0.0f),
                  mat4Mul(mat4Scale(sqXZ, sq, sqXZ),
                  mat4Mul(normS, normT))))));

    struct Tri2D { float depth; Vec2 p[3]; ColorF col; };
    std::vector<Tri2D> tris;
    const Vec3 light = norm3({0.35f, 0.68f, 0.64f});

    // Lightweight subsampled painter's fallback so CPU mode & self-test render real 3D form fast.
    for (const auto& sm : model_.submeshes) {
        const GlbMaterial* mat = (sm.materialIndex >= 0 && static_cast<size_t>(sm.materialIndex) < model_.materials.size())
            ? &model_.materials[static_cast<size_t>(sm.materialIndex)] : nullptr;
        const GlbTexture* tex = (mat && mat->textureIndex >= 0 && static_cast<size_t>(mat->textureIndex) < model_.textures.size())
            ? &model_.textures[static_cast<size_t>(mat->textureIndex)] : nullptr;
        const size_t triCount = sm.indices.size() / 3;
        const size_t step = (triCount > 2400) ? (triCount / 1800) : 1;
        for (size_t ti = 0; ti < triCount; ti += step) {
            const uint32_t i0 = sm.indices[ti * 3 + 0];
            const uint32_t i1 = sm.indices[ti * 3 + 1];
            const uint32_t i2 = sm.indices[ti * 3 + 2];
            if (i0 >= sm.vertices.size() || i1 >= sm.vertices.size() || i2 >= sm.vertices.size()) continue;
            const auto& v0 = sm.vertices[i0];
            const auto& v1 = sm.vertices[i1];
            const auto& v2 = sm.vertices[i2];
            Vec3 w0 = mat4TransformPoint(worldM, {v0.px, v0.py, v0.pz});
            Vec3 w1 = mat4TransformPoint(worldM, {v1.px, v1.py, v1.pz});
            Vec3 w2 = mat4TransformPoint(worldM, {v2.px, v2.py, v2.pz});
            Vec3 n = norm3(cross3(w1 - w0, w2 - w0), {0, 0, 1});
            if (mat && !mat->doubleSided && (n.y * kRigSE + n.z * kRigCE) < -0.05f) continue;

            float tr = mat ? mat->baseColor[0] : 1.0f;
            float tg = mat ? mat->baseColor[1] : 1.0f;
            float tb = mat ? mat->baseColor[2] : 1.0f;
            float ta = mat ? mat->baseColor[3] : 1.0f;
            if (tex) {
                float r, g, b;
                float u = (v0.u + v1.u + v2.u) * (1.0f / 3.0f);
                float v = (v0.v + v1.v + v2.v) * (1.0f / 3.0f);
                float a = sampleTexBgraAsStraightRgba(*tex, u, v, r, g, b);
                if (a < 0.35f) continue;
                tr *= r; tg *= g; tb *= b; ta *= a;
            }
            float shade = lerpf(0.72f, 1.05f, smoothstep(-0.08f, 0.12f, dot3(n, light)));
            auto projPt = [&](Vec3 w) -> ProjPt {
                return {pivotDip.x + w.x * pxPerUnit,
                        pivotDip.y - (w.y * kRigCE - w.z * kRigSE) * pxPerUnit,
                        w.z * kRigCE + w.y * kRigSE};
            };
            ProjPt q0 = projPt(w0), q1 = projPt(w1), q2 = projPt(w2);
            tris.push_back({(q0.depth + q1.depth + q2.depth) * (1.0f / 3.0f),
                            {{q0.x, q0.y}, {q1.x, q1.y}, {q2.x, q2.y}},
                            ColorF{clampf(tr * shade, 0.0f, 1.0f),
                                   clampf(tg * shade, 0.0f, 1.0f),
                                   clampf(tb * shade, 0.0f, 1.0f), ta}});
        }
    }
    std::sort(tris.begin(), tris.end(), [](const Tri2D& a, const Tri2D& b) { return a.depth < b.depth; });
    for (const auto& t : tris) {
        Path2D p;
        p.moveTo(t.p[0]); p.lineTo(t.p[1]); p.lineTo(t.p[2]); p.closePath();
        canvas.fillPath(p, t.col);
    }
}

double Model3DTheme::recommendedHz(int maxFps) const {
    if (isSleeping() && !flipDrive_.isActive() && !twirlDrive_.isActive() && !blend_.active) {
        return 15.0;
    }
    if (isBusy()) return static_cast<double>(std::min(maxFps, 120));
    return std::min(maxFps, 45);
}

LayerRequest Model3DTheme::characterLayerRequest() const {
    LayerRequest req{};
    req.visible = initializedPos_;
    int side = std::clamp(static_cast<int>(std::ceil(196.0f * scale_)), 128, 896);
    req.width = side;
    req.height = side;
    req.screenX = static_cast<int>(std::floor(charWorldPos_.x - side * 0.50f * dpiScale_));
    req.screenY = static_cast<int>(std::floor(charWorldPos_.y - side * 0.87f * dpiScale_));
    req.alpha = 255;
    req.pixelsDirty = true;
    return req;
}

void Model3DTheme::renderCharacter(Canvas2D& canvas, float dpiScale) {
    int side = std::clamp(static_cast<int>(std::ceil(196.0f * scale_)), 128, 896);
    const AnimPose3D& pose = poseHistInit_ ? currentPose_ : evalPose(state_, animTime_, yaw_, 0.0f, 0.5f, -1.0f, -1.0f, -1.0f);
    renderCpuFallback(canvas, pose, {side * 0.50f, side * 0.87f}, scale_, dpiScale);
}

bool Model3DTheme::buildGpuScene(gpu::GpuFrameScene& outScene, float dpiScale) {
    outScene.clear();
    if (!loaded_ || !initializedPos_) return false;
    int side = std::clamp(static_cast<int>(std::ceil(196.0f * scale_)), 128, 896);
    const AnimPose3D& pose = poseHistInit_ ? currentPose_ : evalPose(state_, animTime_, yaw_, 0.0f, 0.5f, -1.0f, -1.0f, -1.0f);
    populateGpuScene(outScene, pose, side, side, {side * 0.50f, side * 0.87f}, scale_, dpiScale);
    return !outScene.meshes3D.empty();
}

bool Model3DTheme::buildSampleScene(gpu::GpuFrameScene& outScene, Model3DState st, float yawRad,
                                    float timeSec, int sizeDip, float scale, float dpiScale) const {
    outScene.clear();
    if (!loaded_) return false;
    AnimPose3D pose = evalPose(st, timeSec, yawRad, timeSec * 10.0f, 0.5f, (st == Model3DState::PounceAir) ? 0.28f : -1.0f, -1.0f, -1.0f, 0.0);
    populateGpuScene(outScene, pose, sizeDip, sizeDip, {sizeDip * 0.50f, sizeDip * 0.86f}, scale, dpiScale);
    return !outScene.meshes3D.empty();
}

} // namespace ac
