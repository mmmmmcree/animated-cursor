#include "register_themes.h"

#include "agents/agent_theme.h"
#include "ani_anime/ani_anime_theme.h"
#include "cat/cat_theme.h"
#include "dog/dog_theme.h"
#include "model3d/model3d_theme.h"
#include "platform/platform.h"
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
    registry.setExternalModelLoader(
        [](const std::filesystem::path& modelPath, ThemeMetadata& outMeta) -> std::unique_ptr<ITheme> {
            if (!Model3DTheme::probeModelFile(modelPath, outMeta)) {
                return nullptr;
            }
            return std::make_unique<Model3DTheme>(modelPath, outMeta.id, outMeta.displayName, outMeta.accentColor, false);
        });

    {
        CatTheme probe;
        registry.registerBuiltin(probe.metadata(), []() {
            return std::make_unique<CatTheme>();
        });
    }
    {
        DogTheme probe;
        registry.registerBuiltin(probe.metadata(), []() {
            return std::make_unique<DogTheme>();
        });
    }
    {
        ToothlessTheme probe;
        registry.registerBuiltin(probe.metadata(), []() {
            return std::make_unique<ToothlessTheme>();
        });
    }
    {
        AgentTheme probe(AgentKind::DeepSeek);
        registry.registerBuiltin(probe.metadata(), []() {
            return std::make_unique<AgentTheme>(AgentKind::DeepSeek);
        });
    }

    auto dirs = platform::themeSearchDirs();
    registry.scanExternalDirectories(dirs);
}

} // namespace ac
