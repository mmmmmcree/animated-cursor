#pragma once

#include "core/ani_loader.h"
#include "gpu/gpu_types.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace ac {

struct GlbBone {
    std::string name;
    int parentIndex = -1;
    int nodeIndex = -1;
    // Standard glTF column-major 4x4 matrix (translation at indices [12], [13], [14]).
    std::array<float, 16> inverseBind{
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f
    };
    float restTranslation[3]{0.0f, 0.0f, 0.0f};
    float restRotation[4]{0.0f, 0.0f, 0.0f, 1.0f}; // x, y, z, w
    float restScale[3]{1.0f, 1.0f, 1.0f};
};

struct GlbMaterial {
    std::string name;
    float baseColor[4]{1.0f, 1.0f, 1.0f, 1.0f};
    int textureIndex = -1;
    int faceSdfTexture = -1; // Optional extras.faceSdfTexture, opaque red channel on UV0.
    bool alphaMask = false;
    float alphaCutoff = 0.45f;
    bool doubleSided = false;
    float metallicHint = 0.0f;
};

struct GlbTexture {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> pbgra; // Premultiplied BGRA8888 (DXGI_FORMAT_B8G8R8A8_UNORM)
    uint64_t texId = 0;
};

struct GlbMorphTarget {
    // Deltas in the same space as the base vertices. Missing attributes are empty.
    std::vector<std::array<float, 3>> positions;
    std::vector<std::array<float, 3>> normals;
};

struct GlbSubmesh {
    uint64_t meshId = 0;
    int materialIndex = 0;
    std::vector<gpu::GpuVertex3D> vertices;
    std::vector<uint32_t> indices;
    size_t morphWeightOffset = 0;
    std::vector<GlbMorphTarget> morphTargets;
};

enum class GlbAnimationPath : uint8_t { Translation, Rotation, Scale, Weights };
enum class GlbInterpolation : uint8_t { Step, Linear, CubicSpline };

struct GlbAnimationChannel {
    int nodeIndex = -1;  // Original glTF node, not the skin joint ordinal.
    GlbAnimationPath path = GlbAnimationPath::Translation;
    GlbInterpolation interpolation = GlbInterpolation::Linear;
    std::vector<float> times;
    // CUBICSPLINE stores [in tangent, value, out tangent] per key.
    std::vector<float> values;
};

struct GlbAnimation {
    std::string name;
    float durationSec = 0.0f;
    std::vector<GlbAnimationChannel> channels;
};

// Depth-first order, including non-joint ancestors such as Blender's Armature.
struct GlbAnimationNode {
    int nodeIndex = -1;
    int boneIndex = -1;
    int rigidBoneIndex = -1;
    size_t depth = 0;
    size_t morphWeightOffset = 0;
    size_t morphWeightCount = 0;
    std::array<float, 3> translation{};
    std::array<float, 4> rotation{0, 0, 0, 1};
    std::array<float, 3> scale{1, 1, 1};
    std::array<float, 16> localMatrix{};
};

struct GlbHumanoidMap {
    int hips = -1;
    int spine = -1;
    int chest = -1;
    int neck = -1;
    int head = -1;
    int upperArmL = -1;
    int lowerArmL = -1;
    int handL = -1;
    int upperArmR = -1;
    int lowerArmR = -1;
    int handR = -1;
    int upperLegL = -1;
    int lowerLegL = -1;
    int footL = -1;
    int upperLegR = -1;
    int lowerLegR = -1;
    int footR = -1;
    std::vector<int> tailBones;
    std::vector<int> hairBones;
    std::vector<int> skirtBones;
};

struct GlbModel {
    std::string name;
    std::vector<GlbBone> bones;
    std::vector<GlbSubmesh> submeshes;
    std::vector<GlbMaterial> materials;
    std::vector<GlbTexture> textures;
    GlbHumanoidMap humanoid;
    float boundsMin[3]{0.0f, 0.0f, 0.0f};
    float boundsMax[3]{0.0f, 0.0f, 0.0f};
    // Normalization to unit height [0..1] with feet at Y=0 and centered on X/Z:
    // p_norm = (p_raw + (centerOffsetX, groundOffsetY, centerOffsetZ)) * scaleNorm
    float scaleNorm = 1.0f;
    float groundOffsetY = 0.0f;
    float centerOffsetX = 0.0f;
    float centerOffsetZ = 0.0f;
    bool hasSkin = false;
    std::vector<GlbAnimation> animations;
    std::vector<GlbAnimationNode> animationNodes;
    std::vector<float> defaultWeights;
};

struct GlbBlendFrom {
    size_t clipIndex = 0;
    float timeSec = 0;
    bool loop = false;
    float weight = 0; // 1 selects this outgoing clip, 0 selects the incoming clip.
};

// Samples authored local TRS, returning column-major world * inverse bind matrices.
// Optional weights share GlbModel::defaultWeights' layout and reuse caller storage.
bool sampleGlbAnimation(const GlbModel& model, size_t clipIndex, float timeSec, bool loop,
                        std::array<float, 64 * 16>& outBones, uint32_t& outCount,
                        std::vector<float>* outWeights = nullptr, const GlbBlendFrom* blendFrom = nullptr);

bool loadGlbFromMemory(const uint8_t* data, size_t size, const PngDecodeFn& decodeFn,
                       GlbModel& outModel, std::string* outError = nullptr);

bool loadGlbFromFile(const std::filesystem::path& path, const PngDecodeFn& decodeFn,
                     GlbModel& outModel, std::string* outError = nullptr);

// Builds a valid skinned 2-bone animated box-character GLB v2 for deterministic tests.
bool buildProceduralTestGlb(std::vector<uint8_t>& outGlb);

} // namespace ac
