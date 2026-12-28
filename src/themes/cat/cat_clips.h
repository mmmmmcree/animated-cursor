#pragma once

#include "cat_pose.h"

namespace ac {

enum class CatClipId : int {
    Idle = 0,
    Walk,
    Run,
    Sit,
    Loading,
    LieDown,
    Sleep,
    Wake,
    PawLeft,
    PawRight,
    PawBoth,
    SpinFall,
    Purr360,
    Stretch,
    Meow,
    Roll,
    PouncePrep,
    PounceAir,
    PounceLand
};

struct CatClipMeta {
    float duration = 4.0f;
    bool loop = true;
    float strideLength = 0.0f;
};

namespace cat_clips {

constexpr float kWalkStride = 40.0f;
constexpr float kRunStride = 100.0f;
constexpr float kPawHitFrac = 0.40f;
constexpr float kPawReachX = 5.0f;
constexpr float kPawReachZ = 40.0f;

CatClipMeta meta(CatClipId id);
CatPose sample(CatClipId id, float progress, float yawRad = -45.0f * kDeg);
CatPose sampleStretch(float progress, float frontLiftHeight);
float meowEnvelope(float progress);
void applyMeow(CatPose& pose, float amount, float loud, float clockSec);

// Pre-computed curve calibration parameters (matches CatController._facts).
float sitMatchFracInLieDown();
float wakeRiseFrac();

} // namespace cat_clips

} // namespace ac
