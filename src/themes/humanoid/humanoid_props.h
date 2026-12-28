#pragma once

#include "core/canvas2d.h"
#include "humanoid_sprite_pack.h"

namespace ac {

void drawHumanoidProp(Canvas2D& canvas, HumanoidPropKind kind, Vec2 center,
                      float radius, float rotation, ColorF inkColor,
                      float timeSec, float alpha, bool withHalo, bool showSteam = true);

} // namespace ac
