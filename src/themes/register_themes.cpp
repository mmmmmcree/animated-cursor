#include "register_themes.h"

#include "agents/agent_theme.h"
#include "ani_anime/ani_anime_theme.h"
#include "anya/anya_theme.h"
#include "cat/cat_theme.h"
#include "platform/platform.h"
#include "slime/slime_theme.h"
#include "toothless/toothless_theme.h"
#include <memory>

namespace ac {

void registerAllThemes(ThemeRegistry& registry) {
    registry.setExternalPackLoader(
        [](const std::filesystem::path& iniPath, ThemeMetadata& outMeta) -> std::unique_ptr<ITheme> {
            AniPackSpec spec;
            if (!AniAnimeTheme::parsePackIni(iniPath, spec)) {
                return nullptr;
            }
            outMeta = spec.meta;
            return std::make_unique<AniAnimeTheme>(std::move(spec));
        });

    {
        AnyaTheme probe;
        registry.registerBuiltin(probe.metadata(), []() {
            return std::make_unique<AnyaTheme>();
        });
    }
    {
        ToothlessTheme probe;
        registry.registerBuiltin(probe.metadata(), []() {
            return std::make_unique<ToothlessTheme>();
        });
    }
    {
        CatTheme probe;
        registry.registerBuiltin(probe.metadata(), []() {
            return std::make_unique<CatTheme>();
        });
    }
    {
        SlimeTheme probe;
        registry.registerBuiltin(probe.metadata(), []() {
            return std::make_unique<SlimeTheme>();
        });
    }
    for (AgentKind k : {AgentKind::Gemini, AgentKind::Claude, AgentKind::Codex, AgentKind::DeepSeek}) {
        AgentTheme probe(k);
        registry.registerBuiltin(probe.metadata(), [k]() {
            return std::make_unique<AgentTheme>(k);
        });
    }

    auto dirs = platform::themeSearchDirs();
    registry.scanExternalDirectories(dirs);
}

} // namespace ac
