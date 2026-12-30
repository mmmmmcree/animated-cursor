#pragma once

#include "gpu/gpu_types.h"

namespace ac::gpu::d3d12_detail {

// Mirrors HLSL `cbuffer DogSdfCB : register(b0)` in shaders/dog_sdf3d.hlsl byte-for-byte.
using DogSdf3DCb = GpuDogSdf3DCmd;
static_assert(sizeof(DogSdf3DCb) == sizeof(GpuDogSdf3DCmd), "DogSdf3DCb layout mismatch");

inline void packDogSdf3DCb(const GpuDogSdf3DCmd& cmd, float viewW, float viewH,
                           float globalAlpha, DogSdf3DCb& out) {
    out = cmd;
    out.viewInfo.x = viewW;
    out.viewInfo.y = viewH;
    out.miscInfo.y = cmd.miscInfo.y * globalAlpha;
}

} // namespace ac::gpu::d3d12_detail
