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

struct GlbSubmesh {
    uint64_t meshId = 0;
    int materialIndex = 0;
    std::vector<gpu::GpuVertex3D> vertices;
    std::vector<uint32_t> indices;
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
};

bool loadGlbFromMemory(const uint8_t* data, size_t size, const PngDecodeFn& decodeFn,
                       GlbModel& outModel, std::string* outError = nullptr);

bool loadGlbFromFile(const std::filesystem::path& path, const PngDecodeFn& decodeFn,
                     GlbModel& outModel, std::string* outError = nullptr);

// Builds a valid skinned 2-bone animated box-character GLB v2 for deterministic tests.
bool buildProceduralTestGlb(std::vector<uint8_t>& outGlb);

} // namespace ac
