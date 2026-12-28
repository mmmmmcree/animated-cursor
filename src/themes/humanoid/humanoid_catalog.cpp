#include "humanoid_theme.h"

namespace ac {

HumanoidSpec makeAnyaSpec() {
    HumanoidSpec s;
    s.id = "anya";
    s.displayName = "阿尼亚 · 萌系贴纸";
    s.description = "Q 版高清贴纸与日系像素双风格（4 帧交替腿奔跑、哇库哇库星眼、「呵」得意笑、捧花生、吓呆、打盹），并保留可选 .ani 像素风格";
    s.assetSubpath = "anya";
    s.accentColor = ColorF::fromHex(0xFF8FAB);
    s.inkColor = ColorF::fromHex(0x4E3024);
    s.sparkleColor = ColorF::fromHex(0xFFD166);
    s.propKind = HumanoidPropKind::WafflePeanut;
    s.chaseProfile = ChaseProfile::anya();
    s.supportsCornerStripToggle = true;
    s.hasAnyaFx = true;
    s.hasAniFallback = true;
    s.variants = {
        HumanoidVariantDef{"Q版高清贴纸 · 伊甸校服", "hd", false, false, 0, 92.0f},
        HumanoidVariantDef{"日系像素风 · 伊甸校服", "pixel", true, false, 0, 86.0f},
        HumanoidVariantDef{"像素经典 (.ani 风格)", "", true, true, 0, 82.0f},
        HumanoidVariantDef{"像素兽耳 (.ani 风格)", "", true, true, 1, 82.0f},
        HumanoidVariantDef{"像素校服 (.ani 风格)", "", true, true, 2, 82.0f}
    };
    return s;
}

HumanoidSpec makeGeminiSpec() {
    HumanoidSpec s;
    s.id = "gemini";
    s.displayName = "Gemini · 星芒猫娘";
    s.description = "Q 版高清贴纸与日系像素双风格：蓝紫粉渐变波浪发、双丸子头、四角星水晶发卡、左粉右金异瞳、4 帧交替腿奔跑、飞扑与打盹";
    s.assetSubpath = "agents/gemini";
    s.accentColor = ColorF::fromHex(0x7A74FF);
    s.inkColor = ColorF::fromHex(0x2D2354);
    s.sparkleColor = ColorF::fromHex(0x76ECFF);
    s.propKind = HumanoidPropKind::GeminiStar;
    s.chaseProfile = ChaseProfile::chibiAgent();
    s.variants = {
        HumanoidVariantDef{"Q版高清贴纸 · 星芒猫娘", "hd", false, false, 0, 92.0f},
        HumanoidVariantDef{"日系像素风 · 星芒猫娘", "pixel", true, false, 0, 86.0f}
    };
    return s;
}

HumanoidSpec makeClaudeSpec() {
    HumanoidSpec s;
    s.id = "claude";
    s.displayName = "Claude · 琥珀大小姐";
    s.description = "Q 版高清贴纸与日系像素双风格：焦糖橙蓬松 S 卷长发、雏菊黑丝带发饰、米白束腰维多利亚裙、4 帧交替腿奔跑与飞扑";
    s.assetSubpath = "agents/claude";
    s.accentColor = ColorF::fromHex(0xDF6E3A);
    s.inkColor = ColorF::fromHex(0x47261C);
    s.sparkleColor = ColorF::fromHex(0xF4CA70);
    s.propKind = HumanoidPropKind::ClaudeCrab;
    s.chaseProfile = ChaseProfile::chibiAgent();
    s.variants = {
        HumanoidVariantDef{"Q版高清贴纸 · 琥珀大小姐", "hd", false, false, 0, 92.0f},
        HumanoidVariantDef{"日系像素风 · 琥珀大小姐", "pixel", true, false, 0, 86.0f}
    };
    return s;
}

HumanoidSpec makeCodexSpec() {
    HumanoidSpec s;
    s.id = "codex";
    s.displayName = "Codex · 雪角白龙娘";
    s.description = "Q 版高清贴纸与日系像素双风格：雪白多层次波浪发、分节白龙角、白结流苏、淡紫龙翼鳞尾、4 帧交替腿奔跑与滑翔";
    s.assetSubpath = "agents/codex";
    s.accentColor = ColorF::fromHex(0x10A37F);
    s.inkColor = ColorF::fromHex(0x3A345E);
    s.sparkleColor = ColorF::fromHex(0xA8A4E8);
    s.propKind = HumanoidPropKind::CodexBadge;
    s.chaseProfile = ChaseProfile::chibiAgent();
    s.variants = {
        HumanoidVariantDef{"Q版高清贴纸 · 雪角白龙娘", "hd", false, false, 0, 92.0f},
        HumanoidVariantDef{"日系像素风 · 雪角白龙娘", "pixel", true, false, 0, 86.0f}
    };
    return s;
}

HumanoidSpec makeDeepSeekSpec() {
    HumanoidSpec s;
    s.id = "deepseek";
    s.displayName = "DeepSeek · 大肥鱼鲸鱼娘";
    s.description = "集成 4 套 Live2D 大肥鱼形象（幼稚小肥鱼 / 小女孩肥鱼 / Q版肥鱼 / 成年肥鱼）及经典贴纸与日系像素双风，支持鲸鱼大尾巴组件拆分与摇摆物理";
    s.assetSubpath = "agents/deepseek";
    s.accentColor = ColorF::fromHex(0x4968A8);
    s.inkColor = ColorF::fromHex(0x232B4A);
    s.sparkleColor = ColorF::fromHex(0x6CD4FF);
    s.propKind = HumanoidPropKind::DeepSeekBowl;
    s.chaseProfile = ChaseProfile::chibiAgent();
    s.variants = {
        HumanoidVariantDef{"Live2D · 幼稚小肥鱼 (扣铁盆)", "live2d_small", false, false, 0, 92.0f},
        HumanoidVariantDef{"Live2D · 小女孩肥鱼", "live2d_medium", false, false, 0, 94.0f},
        HumanoidVariantDef{"Live2D · Q版肥鱼", "live2d_whale", false, false, 0, 82.0f},
        HumanoidVariantDef{"Live2D · 成年肥鱼", "live2d_adult", false, false, 0, 98.0f},
        HumanoidVariantDef{"经典萌系贴纸 · 扣铁盆鲸鱼娘", "hd", false, false, 0, 92.0f},
        HumanoidVariantDef{"日系像素风 · 扣铁盆鲸鱼娘", "pixel", true, false, 0, 86.0f}
    };
    return s;
}

} // namespace ac
