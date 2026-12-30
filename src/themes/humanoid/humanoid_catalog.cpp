#include "humanoid_theme.h"

namespace ac {

HumanoidSpec makeDeepSeekSpec() {
    HumanoidSpec s;
    s.id = "deepseek";
    s.displayName = "DeepSeek · 小肥鱼";
    s.description = "经典萌系贴纸小肥鱼（含头发与尾巴物理摆动、铁盆与尾巴配饰开关）";
    s.assetSubpath = "agents/deepseek";
    s.accentColor = ColorF::fromHex(0x4968A8);
    s.inkColor = ColorF::fromHex(0x232B4A);
    s.sparkleColor = ColorF::fromHex(0x6CD4FF);
    s.propKind = HumanoidPropKind::DeepSeekBowl;
    s.chaseProfile = ChaseProfile::chibiAgent();
    s.variants = {
        HumanoidVariantDef{"经典萌系贴纸 · 小肥鱼", "hd", false, false, 0, 92.0f}
    };
    return s;
}

} // namespace ac
