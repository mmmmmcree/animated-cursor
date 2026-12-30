#pragma once

#include "core/math_utils.h"
#include "core/sdf_rig.h"
#include <cstdint>
#include <vector>

namespace ac {

enum class DogState : uint8_t {
    Idle,
    Walk,
    Run,
    Sit,
    Loading,
    Sleep,
    Wake,
    Bark,
    HappyPet,
    DragBall,
    Somersault,
    WheelSpin,
    SpinFall,
    PouncePrep,
    PounceAir,
    PounceLand,
    SkidTurn
};

struct DogPose {
    Vec3 root{};
    float yaw = -45.0f * (kPi / 180.0f);
    float pitch = 0.0f;
    float roll = 0.0f;
    float squash = 1.0f;
    Vec3 pelvis{0.0f, 22.0f, -15.5f};
    Vec3 chest{0.0f, 25.0f, 12.5f};
    Vec3 head{0.0f, 45.0f, 23.5f};
    float headYaw = 0.0f;
    float headPitch = 0.0f;
    float headRoll = 0.0f;
    float earPitch = 0.14f;
    float earSplay = 0.18f;
    float earFlop = 0.0f;
    Vec3 legFL{10.5f, 0.0f, 15.0f};
    Vec3 legFR{-10.5f, 0.0f, 15.0f};
    Vec3 legBL{10.8f, 0.0f, -15.5f};
    Vec3 legBR{-10.8f, 0.0f, -15.5f};
    float tailLift = 0.0f;      // additive over spec.tailBaseLift
    float tailSide = 0.0f;
    float tailCurlUp = 0.0f;    // additive over spec.tailCurlUp
    float tailCurlSide = 0.0f;
    float tailWave = 0.24f;
    float tailPhase = 0.0f;
    float eyeOpen = 1.0f;
    float eyeHappy = 0.0f;
    float eyeDizzy = 0.0f;
    float mouthOpen = 0.0f;
    float tongueOut = 0.0f;
    float woof = 0.0f;
    float woofLoud = 0.0f;
    int boilFrame = 0;
    float spinAlpha = 0.0f;
    float spinPhase = 0.0f;
    float zzz = 0.0f;
    float hearts = 0.0f;
    float stars = 0.0f;
    float impact = 0.0f;
    float fxPhase = 0.0f;
    float shadowScale = 1.0f;
    float shadowAlpha = 1.0f;
};

struct SolvedDog {
    Vec3 root{};
    Vec3 pelvis{}, chest{}, mid{}, back{}, neckCtl{}, head{};
    Vec3 bx{1.0f, 0.0f, 0.0f}, by{0.0f, 1.0f, 0.0f}, bz{0.0f, 0.0f, 1.0f};
    Vec3 hx{1.0f, 0.0f, 0.0f}, hy{0.0f, 1.0f, 0.0f}, hz{0.0f, 0.0f, 1.0f};
    Vec3 snoutPos{};
    Vec3 sx{1.0f, 0.0f, 0.0f}, sy{0.0f, 1.0f, 0.0f}, sz{0.0f, 0.0f, 1.0f};
    Vec3 earLTip{}, earRTip{};
    Vec3 earLBase{}, earRBase{};
    Vec3 earLMid{}, earRMid{};
    Vec3 legHip[4]{}, legKnee[4]{}, legPaw[4]{}, legFoot[4]{};
    std::vector<Vec3> tail;
    float up = 0.0f;
    float kx = 1.0f, sq = 1.0f;
};

} // namespace ac
