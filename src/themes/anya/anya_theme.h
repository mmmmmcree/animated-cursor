#pragma once

#include "themes/humanoid/humanoid_theme.h"

namespace ac {

class AnyaTheme : public HumanoidTheme {
public:
    enum class ExprState {
        Normal,
        WakuWaku,
        SmugHeh,
        HappyPet,
        Peanut,
        Shock,
        Petrified,
        Peek,
        Drowsy,
        Sleep
    };

    AnyaTheme() : HumanoidTheme(makeAnyaSpec()) {}

    void renderStateSample(Canvas2D& canvas, ExprState st, int variant, Vec2 pivot,
                           float scale, float timeSec, float yawShift = 0.0f, float dpiScale = 1.0f,
                           ChaseState locoOverride = ChaseState::Idle, float locoProg = 0.0f, float airH = 0.0f,
                           int faceStyle = 0, float sideBlendOverride = -1.0f, float strideOverride = -1.0f) {
        (void)yawShift;
        (void)locoProg;
        (void)faceStyle;
        (void)sideBlendOverride;
        HumanoidTheme::renderStateSample(canvas, toHumanoidExpr(st), variant, pivot,
                                         scale, timeSec, dpiScale, locoOverride,
                                         strideOverride >= 0.0f ? strideOverride : 0.0f, airH, 1.0f);
    }

    void renderPeanutSample(Canvas2D& canvas, Vec2 center, float radius, float rot, float dpiScale = 1.0f) const {
        HumanoidTheme::renderPropSample(canvas, center, radius, rot, 0.45f, dpiScale);
    }

private:
    static HumanoidExpr toHumanoidExpr(ExprState st) {
        switch (st) {
        case ExprState::WakuWaku:  return HumanoidExpr::Excited;
        case ExprState::SmugHeh:   return HumanoidExpr::Smug;
        case ExprState::HappyPet:  return HumanoidExpr::HappyPet;
        case ExprState::Peanut:    return HumanoidExpr::HoldProp;
        case ExprState::Shock:     return HumanoidExpr::Shock;
        case ExprState::Petrified: return HumanoidExpr::Petrified;
        case ExprState::Peek:      return HumanoidExpr::Peek;
        case ExprState::Drowsy:    return HumanoidExpr::Drowsy;
        case ExprState::Sleep:     return HumanoidExpr::Sleep;
        case ExprState::Normal:
        default:                   return HumanoidExpr::Normal;
        }
    }
};

} // namespace ac
