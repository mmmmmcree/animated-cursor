#pragma once

#include "themes/humanoid/humanoid_theme.h"

namespace ac {

enum class AgentKind : uint8_t {
    DeepSeek = 0
};

class AgentTheme : public HumanoidTheme {
public:
    enum class ExprState {
        Normal,
        Excited,
        Smug,
        HappyPet,
        HoldingProp,
        Shock,
        Sleep
    };

    explicit AgentTheme(AgentKind kind) : HumanoidTheme(specForKind(kind)), kind_(kind) {}

    using HumanoidTheme::renderStateSample;

    void renderStateSample(Canvas2D& canvas, ExprState st, int variant, Vec2 pivot,
                           float scale, float timeSec, float dpiScale = 1.0f,
                           ChaseState locoOverride = ChaseState::Idle,
                           float strideOverride = 0.0f, float sideBlendOverride = -1.0f,
                           float airH = 0.0f, float locoProg = 0.45f) {
        (void)sideBlendOverride;
        (void)locoProg;
        HumanoidTheme::renderStateSample(canvas, toHumanoidExpr(st), variant, pivot,
                                         scale, timeSec, dpiScale, locoOverride,
                                         strideOverride, airH, 1.0f);
    }

    void renderPropSample(Canvas2D& canvas, Vec2 center, float scale, float timeSec, float dpiScale = 1.0f) const {
        HumanoidTheme::renderPropSample(canvas, center, 21.0f * scale, 0.0f, timeSec, dpiScale);
    }

    AgentKind kind() const { return kind_; }

private:
    static HumanoidSpec specForKind(AgentKind kind) {
        (void)kind;
        return makeDeepSeekSpec();
    }

    static HumanoidExpr toHumanoidExpr(ExprState st) {
        switch (st) {
        case ExprState::Excited:     return HumanoidExpr::Excited;
        case ExprState::Smug:        return HumanoidExpr::Smug;
        case ExprState::HappyPet:    return HumanoidExpr::HappyPet;
        case ExprState::HoldingProp: return HumanoidExpr::HoldProp;
        case ExprState::Shock:       return HumanoidExpr::Shock;
        case ExprState::Sleep:       return HumanoidExpr::Sleep;
        case ExprState::Normal:
        default:                     return HumanoidExpr::Normal;
        }
    }

    AgentKind kind_;
};

} // namespace ac
