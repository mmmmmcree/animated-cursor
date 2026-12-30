#pragma once

#include "core/canvas2d.h"
#include "core/types.h"
#include "gpu/gpu_types.h"
#include "humanoid_sprite_pack.h"

#include <cstdint>
#include <string_view>
#include <vector>

namespace ac {

enum class FacialLidMode : uint8_t {
    Normal = 0,
    HappyArc,
    Drowsy,
    ClosedSleep,
    WideShock
};

struct FacialAnimState {
    float eyeLookX = 0.0f;
    float eyeLookY = 0.0f;
    float blinkClose = 0.0f;
    FacialLidMode lidMode = FacialLidMode::Normal;
    float blushAlpha = 0.0f;
    bool blushOnly = false;
};

// Scans the head region of a main sprite (premultiplied BGRA mip-0) for symmetric
// left/right eye clusters and samples adjacent skin tone and upper-lash ink.
// Returns valid = false gracefully when no clear symmetric pair is found.
HumanoidFaceRig detectHumanoidFaceRig(const uint8_t* pbgra, int w, int h,
                                      float pivotX, float pivotY,
                                      std::string_view charId);

// Emits layerPass = 1 solid tinted triangle meshes (colorTexId = 0) aligned with
// the main sprite's BodyType warp and affine transform.
void emitFacialOverlaysGpu(std::vector<gpu::GpuMesh2DCmd>& outMeshes,
                           const HumanoidFaceRig& rig,
                           const FacialAnimState& face,
                           const Mat2D& layerXf,
                           float pivotX, float pivotY,
                           float ds,
                           float bodyWidthPad,
                           float bodyMode,
                           float alpha,
                           float srcW = 0.0f,
                           float srcH = 0.0f);

// Matching CPU Canvas2D fallback renderer so CPU and GPU overlays remain aligned.
void drawFacialOverlaysCpu(Canvas2D& canvas,
                           const HumanoidFaceRig& rig,
                           const FacialAnimState& face,
                           const Mat2D& layerXf,
                           float pivotX, float pivotY,
                           float ds,
                           float bodyWidthPad,
                           float bodyMode,
                           float alpha,
                           float srcW = 0.0f,
                           float srcH = 0.0f);

} // namespace ac
