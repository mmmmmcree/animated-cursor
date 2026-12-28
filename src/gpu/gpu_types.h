#pragma once

#include "core/canvas2d.h"
#include "core/types.h"
#include <array>
#include <cstdint>
#include <vector>

namespace ac::gpu {

struct GpuSoftShadowCmd {
    float centerX = 0.0f;  // Physical px
    float centerY = 0.0f;
    float rx = 1.0f;       // Physical px
    float ry = 1.0f;
    float r = 0.0f;        // Straight RGB [0..1]
    float g = 0.0f;
    float b = 0.0f;
    float a = 0.0f;        // Alpha [0..1]
};

struct GpuVolumetricSpriteCmd {
    uint64_t colorTexId = 0;
    uint64_t surfaceTexId = 0;
    const uint8_t* colorPbgra = nullptr; // Source mip level 0 (premultiplied BGRA)
    int colorW = 0;
    int colorH = 0;
    const uint8_t* surfaceRgba = nullptr; // 64x64 [nx, ny, nz, depth]
    int surfaceDim = 64;

    // Affine transform mapping local DIP space -> physical pixel space:
    // px = a*lx + c*ly + tx, py = b*lx + d*ly + ty
    float matA = 1.0f, matB = 0.0f;
    float matC = 0.0f, matD = 1.0f;
    float matTx = 0.0f, matTy = 0.0f;
    float dstLeft = 0.0f, dstTop = 0.0f, dstRight = 0.0f, dstBottom = 0.0f;

    float alpha = 1.0f;
    float desaturate = 0.0f;
    float sharpBilinear = 0.0f; // 0 = bilinear, 1 = sharp bilinear
    float sharpPxPerSrcX = 1.0f;
    float sharpPxPerSrcY = 1.0f;

    float headYawRad = 0.0f;
    float bodyYawRad = 0.0f;
    float headPitchRad = 0.0f;
    float bodyPitchRad = 0.0f;
    float neckV = 0.54f;
    float parallaxStrength = 1.0f;
    float shadeStrength = 1.0f;
    float rimStrength = 1.0f;
    float groundAo = 1.0f;
    float flipSignX = 1.0f;
    float bodyMode = 0.0f;
    float bodyWidthPad = 1.0f;
    float rimR = 1.0f, rimG = 0.98f, rimB = 0.95f;

    bool useRowWarp = false;
    std::array<SpriteRowWarp, 32> rowWarps{};
};

enum class GpuParticleShape : uint8_t {
    SmokePuff = 0,
    Sparkle4 = 1,
    Ring = 2,
    SolidCircle = 3
};

struct GpuParticleCmd {
    GpuParticleShape shape = GpuParticleShape::SmokePuff;
    float centerX = 0.0f; // Physical px
    float centerY = 0.0f;
    float radius = 4.0f;  // Physical px
    float rotation = 0.0f;
    float r = 1.0f, g = 1.0f, b = 1.0f, a = 1.0f;
};

struct GpuFrameScene {
    int widthPx = 0;
    int heightPx = 0;
    uint8_t globalAlpha = 255;
    bool hasVolumetricScene = false;
    std::vector<GpuSoftShadowCmd> shadows;
    std::vector<GpuVolumetricSpriteCmd> sprites;
    std::vector<GpuParticleCmd> particles;

    void clear() {
        widthPx = 0;
        heightPx = 0;
        globalAlpha = 255;
        hasVolumetricScene = false;
        shadows.clear();
        sprites.clear();
        particles.clear();
    }
};

} // namespace ac::gpu
