#include "model3d_theme.h"

#include "core/sdf_rig.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <initializer_list>
#include <string_view>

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

// Classify once, treating separators, Blender suffixes and camel-case boundaries
// as words ("Chair" must not match "Hair", "Surface" must not match "Face").
gpu::ToonMaterial classifyMaterial(const GlbMaterial& material) {
    using enum gpu::ToonMaterial;
    if (material.faceSdfTexture >= 0) return Skin;
    std::string words = " ";
    bool lower = false;
    for (unsigned char c : material.name) {
        if (c >= 128) {
            words.push_back(static_cast<char>(c));
        } else if (std::isalpha(c)) {
            if (lower && std::isupper(c)) words += ' ';
            words.push_back(static_cast<char>(std::tolower(c)));
        } else {
            words += ' ';
        }
        lower = c >= 'a' && c <= 'z';
    }
    words += ' ';
    auto has = [&](std::initializer_list<std::string_view> names) {
        return std::any_of(names.begin(), names.end(), [&](auto name) {
            return words.find(name) != std::string::npos;
        });
    };
    if (has({" metal ", " steel ", " silver ", " gold ", "金属", "金屬"})) return Metal;
    if (has({" eye ", " eyes ", " iris ", " pupil ", " cornea ", "瞳", "眼球", "眼睛"})) return Eye;
    if (has({" hair ", " bangs ", " fringe ", " ponytail ", "头发", "頭髮", "刘海", "髪"})) return Hair;
    if (has({" skin ", " face ", " complexion ", "皮肤", "皮膚", "肌", "面部", "脸", "臉", "顔"})) return Skin;
    if (has({" cloth ", " clothes ", " fabric ", " dress ", " skirt ", " shirt ", " ribbon ",
              " cotton ", " silk ", " jacket ", "布料", "裙", "衣", "服"})) return Cloth;
    return material.metallicHint > 0.35f ? Metal : Generic;
}

// D3D12 samples the premultiplied texture with a linear clamp sampler.
ColorF sampleMeshTexture(const uint8_t* pixels, int w, int h, Vec2 uv) {
    if (!pixels || w <= 0 || h <= 0) return {};
    const float x = clampf(uv.x * w - 0.5f, 0.0f, float(w - 1));
    const float y = clampf(uv.y * h - 0.5f, 0.0f, float(h - 1));
    const int x0 = int(x), y0 = int(y);
    const int dx = x0 + 1 < w ? 4 : 0;
    const uint8_t* top = pixels + (size_t(y0) * w + x0) * 4;
    const uint8_t* bottom = y0 + 1 < h ? top + size_t(w) * 4 : top;
    auto sample = [&](int c) {
        return lerpf(lerpf(top[c], top[c + dx], x - x0),
                     lerpf(bottom[c], bottom[c + dx], x - x0), y - y0);
    };
    return {sample(2) / 255.0f, sample(1) / 255.0f, sample(0) / 255.0f, sample(3) / 255.0f};
}

// Keep the light bands and highlights in sync with kMesh3DToonPs.
struct ToonLighting {
    Vec3 light, view, halfDir, rim, cameraUp, modelUp;

    Vec3 shade(Vec3 base, Vec3 n, const gpu::GpuMesh3DSubmesh& sm, float metallic, Vec2 uv) const {
        using enum gpu::ToonMaterial;
        const auto role = sm.toonMaterial;
        const float ndl = dot3(n, light);
        const float ndh = dot3(n, halfDir);
        const float ndv = dot3(n, view);
        const float edge = 1.0f - clampf(std::abs(ndv), 0.0f, 1.0f);
        const float fresnel = edge * edge * edge;
        const Vec3 white{1, 1, 1};
        if (role == Skin) {
            // Wide, warm penumbra keeps fine facial features readable.
            float wrap = smoothstep(-0.54f, 0.24f, ndl);
            if (sm.faceSdfPixels) {
                if (sm.faceSdfMirrorU) uv.x = 1.0f - uv.x;
                const float mask = sampleMeshTexture(sm.faceSdfPixels, sm.faceSdfW, sm.faceSdfH, uv).r;
                wrap = smoothstep(-0.03f, 0.03f, mask - lerpf(-0.03f, 1.03f, sm.faceSdfThreshold));
            }
            const Vec3 shadow{base.x * 0.92f, base.y * 0.78f, base.z * 0.80f};
            return lerp3(shadow, base * 1.02f, wrap) + rim * (0.07f * fresnel);
        }
        if (role == Eye) {
            const float glint = smoothstep(0.982f, 0.999f, ndh);
            return base * (0.92f + 0.12f * smoothstep(-0.30f, 0.62f, ndl))
                 + white * (0.58f * glint) + rim * (0.09f * fresnel);
        }
        if (role == Cloth) {
            const float mid = smoothstep(-0.22f, 0.02f, ndl);
            const float key = smoothstep(0.48f, 0.65f, ndl);
            const Vec3 shadow{base.x * 0.61f, base.y * 0.64f, base.z * 0.73f};
            return lerp3(shadow, base * 0.86f, mid) + base * (0.16f * key) + rim * (0.10f * fresnel);
        }
        if (role == Metal || (role == Generic && metallic > 0.35f)) {
            // Analytic studio reflection from the camera-space reflection vector.
            const float rx = 2.0f * ndv * dot3(n, cross3(cameraUp, view));
            const float ry = 2.0f * ndv * dot3(n, cameraUp);
            const float sky = smoothstep(-0.19f, 0.04f, ry);
            const float panels = (1.0f - smoothstep(0.03f, 0.32f, std::abs(std::abs(rx) - 0.46f)))
                               * smoothstep(0.48f, 0.82f, ndv);
            const float strip = smoothstep(0.60f, 0.94f, ry);
            const float broad = smoothstep(0.50f, 0.91f, ndh);
            const float strength = std::max(0.62f, metallic);
            const Vec3 reflected = base * (0.51f + 0.34f * sky + 0.09f * broad)
                                 + white * (0.38f * panels + 0.30f * strip + 0.08f * broad)
                                 + rim * (0.32f * edge * edge);
            return lerp3(base, reflected, strength);
        }
        const float cel = smoothstep(-0.08f, 0.08f, ndl);
        const Vec3 shadow{base.x * 0.68f, base.y * 0.70f, base.z * 0.78f};
        const Vec3 lit = lerp3(shadow, base * 1.04f, cel);
        if (role == Hair) {
            // Project model up onto the surface for a strand direction even on
            // meshes without tangents. Fade out before the pole becomes singular.
            const Vec3 t = modelUp - n * dot3(modelUp, n);
            const float th = dot3(t, halfDir);
            const float tt = dot3(t, t);
            const float band = 1.0f - smoothstep(0.002f, 0.052f, th * th / std::max(0.01f, tt));
            const float shine = band * smoothstep(0.02f, 0.16f, tt) * smoothstep(0.30f, 0.84f, ndh);
            return lit + lerp3(base, rim, 0.65f) * (0.31f * shine) + rim * (0.19f * fresnel);
        }
        const float sheen = smoothstep(0.86f, 0.93f, ndh) * 0.18f;
        return lit + rim * (0.28f * fresnel) + lerp3(white, rim, 0.4f) * sheen;
    }
};

struct CpuMeshVertex {
    Vec3 screen, outline, normal;
    Vec2 uv;
};

CpuMeshVertex projectVertex(const gpu::GpuVertex3D& v, const gpu::GpuMesh3DCmd& cmd,
                            float width, float height, float outlineWidth) {
    Vec3 p{v.px, v.py, v.pz}, n{v.nx, v.ny, v.nz};
    const float sum = v.w[0] + v.w[1] + v.w[2] + v.w[3];
    if (sum > 1e-5f) {
        Mat4 skin{};
        for (int i = 0; i < 4; ++i) {
            if (v.w[i] == 0.0f) continue;
            const float weight = v.w[i] / sum;
            const float* joint = cmd.boneMatrices.data() + 16 * std::min<int>(63, v.j[i]);
            for (int k = 0; k < 16; ++k) skin[k] += weight * joint[k];
        }
        p = mat4TransformPoint(skin, p);
        n = mat4TransformDir(skin, n);
    }
    const Vec3 world = mat4TransformPoint(cmd.model, p);
    n = norm3(mat4TransformDir(cmd.model, n), {0, 1, 0});
    auto project = [&](Vec3 pos) -> Vec3 {
        const Vec3 clip = mat4TransformPoint(cmd.viewProj, pos);
        return {(1.0f + clip.x) * width * 0.5f, (1.0f - clip.y) * height * 0.5f, clip.z};
    };
    return {project(world), project(world + n * outlineWidth), n, {v.u, v.v}};
}

void rasterizeTriangle(Canvas2D& canvas, std::vector<float>& depth,
                       const CpuMeshVertex& a, const CpuMeshVertex& b, const CpuMeshVertex& c,
                       const gpu::GpuMesh3DSubmesh& sm, const ToonLighting& lighting,
                       float globalAlpha, bool outline) {
    const int width = canvas.width(), height = canvas.height();
    const float metallic = clampf(sm.metallicHint, 0.0f, 1.0f);
    const Vec3 p = outline ? a.outline : a.screen;
    const Vec3 q = outline ? b.outline : b.screen;
    const Vec3 r = outline ? c.outline : c.screen;
    const Vec3 u = q - p, v = r - p;
    const float area = u.x * v.y - u.y * v.x;
    const bool front = area < 0.0f; // CCW in glTF, screen Y increases downwards.
    if (std::abs(area) < 1e-8f || !std::isfinite(area)) return;
    if (outline ? front : (!front && !sm.doubleSided)) return;

    const int x0 = int(clampf(std::min({p.x, q.x, r.x}), 0.0f, float(width)));
    const int y0 = int(clampf(std::min({p.y, q.y, r.y}), 0.0f, float(height)));
    const int x1 = int(clampf(std::max({p.x, q.x, r.x}), -1.0f, float(width - 1)));
    const int y1 = int(clampf(std::max({p.y, q.y, r.y}), -1.0f, float(height - 1)));
    const float inv = 1.0f / area;
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            const float dx = x + 0.5f - p.x, dy = y + 0.5f - p.y;
            const float wb = (dx * v.y - dy * v.x) * inv;
            const float wc = (u.x * dy - u.y * dx) * inv;
            const float wa = 1.0f - wb - wc;
            if (std::min({wa, wb, wc}) < -1e-6f) continue;
            const float z = p.z + u.z * wb + v.z * wc;
            const size_t pixel = size_t(y) * width + x;
            if (!(z >= 0.0f && z <= depth[pixel])) continue;

            const Vec2 uv = a.uv * wa + b.uv * wb + c.uv * wc;
            const ColorF tex = sampleMeshTexture(sm.texRgba, sm.texW, sm.texH, uv);
            const float alpha = tex.a * sm.baseColor[3];
            const float opacity = clampf(alpha * globalAlpha, 0.0f, 1.0f);
            if ((sm.alphaMask && alpha < sm.alphaCutoff) || opacity <= 0.002f) continue;
            depth[pixel] = z;
            const Vec3 base = Vec3{tex.r * sm.baseColor[0], tex.g * sm.baseColor[1], tex.b * sm.baseColor[2]} / tex.a;
            Vec3 rgb;
            if (outline) {
                rgb = lerp3({0.10f, 0.08f, 0.13f}, base * 0.28f, 0.45f);
            } else {
                const Vec3 n = norm3(a.normal * wa + b.normal * wb + c.normal * wc, {0, 1, 0});
                rgb = lighting.shade(base, front ? n : n * -1.0f, sm, metallic, uv);
            }
            uint8_t* dst = canvas.data() + pixel * 4;
            auto blend = [&](float src, uint8_t old) {
                return uint8_t(lerpf(float(old), clampf(src, 0.0f, 1.0f) * 255.0f, opacity) + 0.5f);
            };
            dst[0] = blend(rgb.z, dst[0]);
            dst[1] = blend(rgb.y, dst[1]);
            dst[2] = blend(rgb.x, dst[2]);
            dst[3] = blend(1.0f, dst[3]);
        }
    }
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
      managedByParent_(managedByParent),
      dafeiyu_(managedByParent && id_ == "deepseek_3d") {}

bool Model3DTheme::probeModelFile(const std::filesystem::path& path, ThemeMetadata& outMeta) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec) || !std::filesystem::is_regular_file(path, ec)) return false;
    auto sz = std::filesystem::file_size(path, ec);
    if (ec || sz < 20) return false;
    outMeta = {};
    outMeta.id = sanitizeThemeId(path);
    outMeta.displayName = "3D · " + path.stem().string();
    outMeta.description = "GLB / VRM 模型，支持内置动作、表情和分材质卡通渲染。";
    outMeta.variants = {ThemeVariantInfo{"3D 卡通模型", false, true}};
    outMeta.accentColor = ColorF::fromHex(0x6CD4FF);
    return true;
}

ThemeMetadata Model3DTheme::metadata() const {
    ThemeMetadata m;
    m.id = id_;
    m.displayName = displayName_;
    m.description = loaded_ && !model_.animations.empty()
        ? "已加载 " + std::to_string(model_.animations.size()) + " 个动画片段。根据指针状态切换动作。"
        : "3D 骨骼模型，使用程序生成的动作和分材质卡通渲染。";
    m.variants = {ThemeVariantInfo{"3D 卡通模型", false, true}};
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
    bindClips();
    materialRoles_.clear();
    materialRoles_.reserve(model_.materials.size());
    for (const auto& material : model_.materials) materialRoles_.push_back(classifyMaterial(material));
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
    setCosplay(opts.cosplayOutfit, opts.cosplayHeadwear, opts.cosplayAppendage);
    if (dafeiyu_) yaw_ = 0.0f;
    loadModelNow(pngDecoder_);
    currentPose_ = evalPose(Model3DState::Idle, 0.0f, yaw_, 0.0f, 0.5f, -1.0f, -1.0f, -1.0f);
    return true;
}

void Model3DTheme::setScale(float scale) {
    scale_ = clampf(scale, 0.25f, 4.5f);
}

void Model3DTheme::setCosplay(const std::string&, const std::string& headwearId,
                              const std::string& appendageId) {
    if (!dafeiyu_) return;
    basin_ = headwearId == "basin";
    showTail_ = appendageId != "none";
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
    yaw_ = dafeiyu_ ? 0.0f : chaseOut_.facingYaw3D;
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

    const double previousActionStart = actionStart_;
    double nowMs = animTime_ * 1000.0;
    bool moved = (length2(input.delta) > 3.5f * dpiScale_ || input.speed > 55.0f * dpiScale_);
    if (gesture_.add(cursorPos_, nowMs)) {
        auto gr = gesture_.read(nowMs);
        if (gr.kind == GestureKind::HardShake && animTime_ >= gestureCooldown_) {
            activeAction_ = Model3DState::SpinFall;
            actionStart_ = animTime_;
            actionUntil_ = animTime_ + actionDuration(activeAction_, 2.1f);
            gestureCooldown_ = animTime_ + 2.3;
            idleQuietSec_ = 0.0f;
            petFocusActive_ = false;
        } else if (gr.kind == GestureKind::SoftPet && animTime_ >= gestureCooldown_ && state_ != Model3DState::SpinFall) {
            activeAction_ = Model3DState::SoftPetDance;
            actionStart_ = animTime_;
            actionUntil_ = animTime_ + actionDuration(activeAction_, 2.1f);
            gestureCooldown_ = animTime_ + 2.3;
            petFocusScreen_ = chaseOut_.position;
            petFocusActive_ = true;
            idleQuietSec_ = 0.0f;
        }
    }

    if (input.shakeTriggered) {
        activeAction_ = Model3DState::SpinFall;
        actionStart_ = animTime_;
        actionUntil_ = animTime_ + actionDuration(activeAction_, 2.1f);
        idleQuietSec_ = 0.0f;
        petFocusActive_ = false;
    } else if (input.leftClicked) {
        activeAction_ = Model3DState::ClickWave;
        actionStart_ = animTime_;
        actionUntil_ = animTime_ + actionDuration(activeAction_, 0.95f);
        idleQuietSec_ = 0.0f;
        petFocusActive_ = false;
    } else if (input.rightClicked || input.middleClicked) {
        activeAction_ = Model3DState::SoftPetDance;
        actionStart_ = animTime_;
        actionUntil_ = animTime_ + actionDuration(activeAction_, 1.5f);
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

    advanceClip(dt, actionStart_ != previousActionStart);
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
    case Model3DState::Count:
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

// glTF morphs are additive in mesh space, before skinning. Preserve the original
// mesh and its device cache entry whenever all weights on this primitive are zero.
static void applyMorphTargets(const GlbSubmesh& mesh, const std::vector<float>& weights,
                              gpu::GpuMesh3DSubmesh& draw) {
    for (size_t k = 0; k < mesh.morphTargets.size(); ++k) {
        const size_t offset = mesh.morphWeightOffset + k;
        if (offset >= weights.size()) break;
        const float w = weights[offset];
        if (std::abs(w) < 1e-6f || !std::isfinite(w)) continue;
        const auto& target = mesh.morphTargets[k];
        if (target.positions.empty() && target.normals.empty()) continue;
        if (!draw.morphedVertices) {
            draw.morphedVertices = std::make_shared_for_overwrite<gpu::GpuVertex3D[]>(draw.vertCount);
            std::copy(mesh.vertices.begin(), mesh.vertices.end(), draw.morphedVertices.get());
            draw.verts = draw.morphedVertices.get();
            draw.meshId = 0; // Use the transient upload path, never replace a cached bind pose.
        }
        if (target.positions.size() == draw.vertCount) {
            for (size_t i = 0; i < draw.vertCount; ++i) {
                auto& v = draw.morphedVertices[i];
                const auto& d = target.positions[i];
                v.px += w * d[0]; v.py += w * d[1]; v.pz += w * d[2];
            }
        }
        if (target.normals.size() == draw.vertCount) {
            for (size_t i = 0; i < draw.vertCount; ++i) {
                auto& v = draw.morphedVertices[i];
                const auto& d = target.normals[i];
                v.nx += w * d[0]; v.ny += w * d[1]; v.nz += w * d[2];
            }
        }
    }
}

void Model3DTheme::populateGpuScene(gpu::GpuFrameScene& outScene, const AnimPose3D& pose,
                                    int widthDip, int heightDip, Vec2 pivotDip,
                                    float scale, float dpiScale, ClipFrame clip,
                                    const GlbBlendFrom* outgoing) const {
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

    // A shallow view keeps the figure's eyes visible below both headpieces.
    const float charHeightDip = 104.0f * scale;
    const float pxPerUnit = charHeightDip * dpiScale;
    const float sx = (2.0f * pxPerUnit) / static_cast<float>(wPx);
    const float sy = (2.0f * pxPerUnit) / static_cast<float>(hPx);
    const float sz = 1.0f / 6.0f; // Maps viewZ in [-3..+3] -> NDC z in [0..1] (closer = smaller Z).
    const float tx = (pivotDip.x * dpiScale / static_cast<float>(wPx)) * 2.0f - 1.0f;
    const float ty = 1.0f - (pivotDip.y * dpiScale / static_cast<float>(hPx)) * 2.0f;

    constexpr float figureElevation = 7.0f * (kPi / 180.0f);
    const float ce = dafeiyu_ ? std::cos(figureElevation) : kRigCE;
    const float se = dafeiyu_ ? std::sin(figureElevation) : kRigSE;
    Mat4 view{
        1.0f,  0.0f,    0.0f,    0.0f,
        0.0f,  ce,      se,      0.0f,
        0.0f, -se,      ce,      0.0f,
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
    // Fine hair and lace overlap in this sculpt. Keep the hull inside those gaps.
    cmd.outlineScale = dafeiyu_ ? 0.48f : 1.0f;
    const bool sampled = clip.index >= 0 &&
        sampleGlbAnimation(model_, static_cast<size_t>(clip.index), clip.seconds, clip.loop,
                           cmd.boneMatrices, cmd.boneCount, &morphWeights_, outgoing);
    if (!sampled) buildBonePalette(pose, cmd.boneMatrices, cmd.boneCount);

    // Vertices have already been normalized to unit height before hull expansion.
    // Limit the stroke in physical pixels, independent of the GLB's source units.
    const float stroke = clampf(0.0036f * pxPerUnit, 0.65f, 1.65f) / std::max(1.0f, pxPerUnit);
    float faceThreshold = -1.0f;
    bool mirrorU = false;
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
            // Only the bundled figure reserves these prefixes. Keep a single
            // skeleton and animation clock when switching visible primitives.
            if (dafeiyu_ && (mat.name.starts_with(basin_ ? "Ribbon|" : "Basin|") ||
                             (!showTail_ && mat.name.starts_with("Tail|")))) continue;
            std::memcpy(outSm.baseColor, mat.baseColor, sizeof(outSm.baseColor));
            outSm.metallicHint = mat.metallicHint;
            outSm.toonMaterial = materialRoles_[static_cast<size_t>(sm.materialIndex)];
            outSm.doubleSided = mat.doubleSided;
            outSm.alphaMask = mat.alphaMask;
            outSm.alphaCutoff = clampf(mat.alphaCutoff, 0.0f, 1.0f);
            const bool skipOutline = mat.baseColor[3] < 0.95f || outSm.toonMaterial == gpu::ToonMaterial::Eye;
            outSm.outlineWidth = skipOutline ? 0.0f : stroke * (outSm.toonMaterial == gpu::ToonMaterial::Skin ? 0.75f : 1.0f);
            if (mat.textureIndex >= 0 && static_cast<size_t>(mat.textureIndex) < model_.textures.size()) {
                const GlbTexture& tex = model_.textures[static_cast<size_t>(mat.textureIndex)];
                outSm.baseColorTexId = tex.texId;
                outSm.texRgba = tex.pbgra.data();
                outSm.texW = tex.width;
                outSm.texH = tex.height;
            }
            if (mat.faceSdfTexture >= 0 && static_cast<size_t>(mat.faceSdfTexture) < model_.textures.size()) {
                if (faceThreshold < 0.0f) {
                    // The X and Z columns share a scale. Project onto them once for
                    // both renderers. The authored mask assumes +Z front, +X light.
                    const Vec3 light{cmd.lightDir[0], cmd.lightDir[1], cmd.lightDir[2]};
                    const float lx = dot3(light, {cmd.model[0], cmd.model[1], cmd.model[2]});
                    const float lz = dot3(light, {cmd.model[8], cmd.model[9], cmd.model[10]});
                    faceThreshold = std::atan2(std::abs(lx), lz) / kPi;
                    mirrorU = lx < 0.0f;
                }
                const auto& mask = model_.textures[static_cast<size_t>(mat.faceSdfTexture)];
                outSm.faceSdfTexId = mask.texId;
                outSm.faceSdfPixels = mask.pbgra.data();
                outSm.faceSdfW = mask.width;
                outSm.faceSdfH = mask.height;
                outSm.faceSdfThreshold = faceThreshold;
                outSm.faceSdfMirrorU = mirrorU;
            }
        }
        applyMorphTargets(sm, sampled ? morphWeights_ : model_.defaultWeights, outSm);
        cmd.submeshes.push_back(std::move(outSm));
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

    const int width = canvas.width(), height = canvas.height();
    if (width <= 0 || height <= 0) return;

    // Use the live, blended pose (including gaze and inertia) and the same orthographic
    // projection, material bindings and joint palette as the hardware path.
    gpu::GpuFrameScene scene;
    populateGpuScene(scene, pose, width, height, pivotDip * dpiScale, scale * dpiScale, 1.0f,
                     clip_, outgoing_.weight > 0 ? &outgoing_ : nullptr);
    for (const auto& sh : scene.shadows) {
        canvas.fillSoftShadowEllipse({sh.centerX / dpiScale, sh.centerY / dpiScale},
                                     sh.rx / dpiScale, sh.ry / dpiScale, {sh.r, sh.g, sh.b, sh.a});
    }

    const bool supersample = gpu::supersampleMesh(width, height);
    Canvas2D scratch;
    if (supersample) scratch.resize(width * 2, height * 2);
    Canvas2D& target = supersample ? scratch : canvas;
    std::vector<float> depth(size_t(target.width()) * target.height(), 1.0f);
    std::vector<CpuMeshVertex> vertices;
    for (const auto& cmd : scene.meshes3D) {
        const auto& vp = cmd.viewProj;
        const Vec3 view = norm3(cross3({vp[0], vp[4], vp[8]}, {vp[1], vp[5], vp[9]}));
        const Vec3 light = norm3({cmd.lightDir[0], cmd.lightDir[1], cmd.lightDir[2]});
        const Vec3 cameraUp = norm3({vp[1], vp[5], vp[9]}, {0, 1, 0});
        const Vec3 modelUp = norm3({cmd.model[4], cmd.model[5], cmd.model[6]}, {0, 1, 0});
        const ToonLighting lighting{light, view, norm3(view + light, light),
                                    {cmd.rimColor[0], cmd.rimColor[1], cmd.rimColor[2]}, cameraUp, modelUp};
        for (const auto& sm : cmd.submeshes) {
            const float outlineWidth = sm.outlineWidth * cmd.outlineScale;
            vertices.resize(sm.vertCount);
            for (uint32_t i = 0; i < sm.vertCount; ++i) {
                vertices[i] = projectVertex(sm.verts[i], cmd, float(target.width()), float(target.height()), outlineWidth);
            }

            // Inverted back-face hull, then toon fill, sharing depth across submeshes.
            for (bool outline : {true, false}) {
                if (outline && outlineWidth <= 1e-5f) continue;
                for (size_t i = 0; i + 2 < sm.indexCount; i += 3) {
                    const uint32_t* idx = sm.indices + i;
                    if (idx[0] >= sm.vertCount || idx[1] >= sm.vertCount || idx[2] >= sm.vertCount) continue;
                    const auto& a = vertices[idx[0]];
                    const auto& b = vertices[idx[1]];
                    const auto& c = vertices[idx[2]];
                    rasterizeTriangle(target, depth, a, b, c, sm, lighting, cmd.globalAlpha, outline);
                }
            }
        }
    }
    if (supersample) {
        canvas.pushTransform();
        canvas.setTransform(Mat2D::identity());
        canvas.drawPbgra(scratch.data(), scratch.width(), scratch.height(), {0, 0, float(width), float(height)});
        canvas.popTransform();
    }
}

double Model3DTheme::recommendedHz(int maxFps) const {
    if (isSleeping() && !flipDrive_.isActive() && !twirlDrive_.isActive() && !blend_.active) {
        return 15.0;
    }
    if (isBusy()) return static_cast<double>(std::min(maxFps, 120));
    return std::min(maxFps, 45);
}

int Model3DTheme::layerSideDip() const {
    // Leave room for the headpiece at the apex of a 0.65-unit pounce.
    const int side = dafeiyu_ ? 212 : 196;
    return std::clamp(static_cast<int>(std::ceil(side * scale_)), 128, 960);
}

LayerRequest Model3DTheme::characterLayerRequest() const {
    LayerRequest req{};
    req.visible = initializedPos_;
    const int side = layerSideDip();
    req.width = side;
    req.height = side;
    req.screenX = static_cast<int>(std::floor(charWorldPos_.x - side * 0.50f * dpiScale_));
    req.screenY = static_cast<int>(std::floor(charWorldPos_.y - side * 0.87f * dpiScale_));
    req.alpha = 255;
    req.pixelsDirty = true;
    return req;
}

void Model3DTheme::renderCharacter(Canvas2D& canvas, float dpiScale) {
    const int side = layerSideDip();
    const AnimPose3D& pose = poseHistInit_ ? currentPose_ : evalPose(state_, animTime_, yaw_, 0.0f, 0.5f, -1.0f, -1.0f, -1.0f);
    renderCpuFallback(canvas, pose, {side * 0.50f, side * 0.87f}, scale_, dpiScale);
}

bool Model3DTheme::buildGpuScene(gpu::GpuFrameScene& outScene, float dpiScale) {
    outScene.clear();
    if (!loaded_ || !initializedPos_) return false;
    const int side = layerSideDip();
    const AnimPose3D& pose = poseHistInit_ ? currentPose_ : evalPose(state_, animTime_, yaw_, 0.0f, 0.5f, -1.0f, -1.0f, -1.0f);
    populateGpuScene(outScene, pose, side, side, {side * 0.50f, side * 0.87f}, scale_, dpiScale,
                     clip_, outgoing_.weight > 0 ? &outgoing_ : nullptr);
    return !outScene.meshes3D.empty();
}

bool Model3DTheme::buildSampleScene(gpu::GpuFrameScene& outScene, Model3DState st, float yawRad,
                                    float timeSec, int sizeDip, float scale, float dpiScale) const {
    outScene.clear();
    if (!loaded_) return false;
    AnimPose3D pose = evalPose(st, timeSec, yawRad, timeSec * 10.0f, 0.5f, (st == Model3DState::PounceAir) ? 0.28f : -1.0f, -1.0f, -1.0f, 0.0);
    populateGpuScene(outScene, pose, sizeDip, sizeDip, {sizeDip * 0.50f, sizeDip * 0.86f}, scale, dpiScale,
                     clipFor(st, timeSec));
    return !outScene.meshes3D.empty();
}

} // namespace ac
