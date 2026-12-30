#pragma once

#include "core/canvas2d.h"
#include "dog_breed.h"
#include "dog_pose.h"
#include "gpu/gpu_types.h"
#include <array>
#include <vector>

namespace ac {

struct DogRenderOptions {
    Vec2 origin{};
    float scale = 1.0f;
    float dpiScale = 1.0f;
};

class DogRenderer {
public:
    DogRenderer();

    void solveDog(const DogBreedSpec& spec, const DogPose& pose, SolvedDog& out) const;

    void renderDog(Canvas2D& canvas, const DogBreedSpec& spec, const DogPose& pose,
                   const DogRenderOptions& opts);

    bool buildDogGpuScene(gpu::GpuFrameScene& outScene, const DogBreedSpec& spec,
                          const DogPose& pose, const DogRenderOptions& opts,
                          int pxW, int pxH);

    void renderTennisBall(Canvas2D& canvas, Vec2 center, float scale, float dpiScale,
                          const std::array<float, 9>& rotM);

private:
    struct DogFxDrawCtx {
        const DogBreedSpec& spec;
        const SolvedDog& rig;
        const DogPose& pose;
        const DogRenderOptions& opts;
        int pxW = 0;
        int pxH = 0;
    };

    void ensureBallSeam();
    bool hasDogFx(const DogPose& pose, bool frontLayer) const;
    void drawDogFx(Canvas2D& canvas, const DogBreedSpec& spec, const SolvedDog& rig,
                   const DogPose& pose, bool frontLayer) const;
    void appendFxLayer(gpu::GpuFrameScene& outScene, Canvas2D& fxCanvas, uint64_t texKey,
                       uint8_t layerPass, const DogFxDrawCtx& ctx) const;

    uint64_t fxBackTexId_ = 0;
    uint64_t fxFrontTexId_ = 0;
    Canvas2D fxBackCanvas_;
    Canvas2D fxFrontCanvas_;
    std::vector<Vec3> ballSeam_;
    bool hasBallSeam_ = false;
};

} // namespace ac
