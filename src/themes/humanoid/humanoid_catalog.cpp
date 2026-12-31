#include "humanoid_theme.h"

namespace ac {

HumanoidSpec makeDeepSeekSpec() {
    HumanoidSpec s;
    s.id = "deepseek";
    s.displayName = "DeepSeek · 大肥鱼";
    s.description = "大肥鱼默认戴白发带，可换上干饭铁盆，也可以单独隐藏鲸鱼尾巴。";
    s.assetSubpath = "agents/deepseek";
    s.accentColor = ColorF::fromHex(0x4968A8);
    s.inkColor = ColorF::fromHex(0x232B4A);
    s.sparkleColor = ColorF::fromHex(0x6CD4FF);
    s.propKind = HumanoidPropKind::DeepSeekBowl;
    s.chaseProfile = ChaseProfile::chibiAgent();
    s.chaseProfile.restYaw3D = 0.0f;
    HumanoidVariantDef animated{"大肥鱼 · 3D 动态", "figure"};
    animated.baseHeightDip = 100.0f;
    animated.isModel3D = true;
    animated.model3dRelPath = "figure/dafeiyu.glb";
    HumanoidVariantDef portrait{"大肥鱼 · 3D 静态", "figure"};
    portrait.baseHeightDip = animated.baseHeightDip;
    portrait.isStatic = true;
    s.variants = {
        animated,
        HumanoidVariantDef{"经典萌系贴纸 · 小肥鱼", "hd", false, false, 0, 92.0f},
        portrait
    };
    return s;
}

} // namespace ac
