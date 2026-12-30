#pragma once

#include "core/canvas2d.h"
#include "dog_breed.h"
#include "dog_pose.h"
#include "gpu/gpu_types.h"

namespace ac {

struct DogSdfPackOptions {
    Vec2 origin{};
    float scale = 1.0f;
    float dpiScale = 1.0f;
    int viewW = 1;
    int viewH = 1;
    float globalAlpha = 1.0f;
    float stickerBorderW = 3.0f;
};

void packDogSdf3DCmd(const DogBreedSpec& spec, const DogPose& pose, const SolvedDog& rig,
                     const DogSdfPackOptions& opts, gpu::GpuDogSdf3DCmd& out);

void renderDogSdf3DCpu(Canvas2D& canvas, const gpu::GpuDogSdf3DCmd& cmd);

} // namespace ac
