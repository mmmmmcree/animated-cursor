#pragma once

#include "core/canvas2d.h"
#include "core/types.h"
#include "gpu/gpu_types.h"
#include "humanoid_sprite_pack.h"

#include <array>

namespace ac {

// 4-node damped angular spring chain driving hair curtains, tails, and wings.
struct SpringChain2D {
    std::array<float, 4> theta{};
    std::array<float, 4> omega{};

    void reset();
    void step(float rootImpulse, float breezePhase, float dt, float stiffness, float damping);
};

// Matches the BodyType vertical/horizontal warp in the D3D12 volumetric sprite shader.
float warpBodyVExact(float vIn, float bodyMode);

Vec2 bodyWarpedLocalPoint(float srcX, float srcY, float srcW, float srcH,
                          float pivotX, float pivotY, float ds,
                          float bodyWidthPad, float bodyMode);

// Builds an indexed deformable triangle grid (6x8 for backHair/tail, 5x4 for wings)
// in physical screen pixel coordinates for GPU layerPass = 0 rendering.
bool buildDeformedSubLayerMesh(gpu::GpuMesh2DCmd& outCmd,
                               const HumanoidSubLayer& sub,
                               const HumanoidMipSprite& mainSpr,
                               const Mat2D& mainXf,
                               float ds,
                               float bodyWidthPad,
                               float bodyMode,
                               const SpringChain2D& chain,
                               bool isTail,
                               bool isWing,
                               float wingSign,
                               float alpha,
                               float desaturate);

} // namespace ac
