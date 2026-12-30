#include "theme_registry.h"

#include <algorithm>
#include <cctype>

namespace ac {

void ThemeRegistry::setExternalPackLoader(ExternalPackLoader loader) {
    packLoader_ = std::move(loader);
}

void ThemeRegistry::setExternalModelLoader(ExternalModelLoader loader) {
    modelLoader_ = std::move(loader);
}

void ThemeRegistry::registerBuiltin(ThemeMetadata meta, std::function<std::unique_ptr<ITheme>()> factory) {
    for (auto& e : entries_) {
        if (e.meta.id == meta.id) {
            e.meta = std::move(meta);
            e.factory = std::move(factory);
            return;
        }
    }
    entries_.push_back(ThemeEntry{std::move(meta), {}, std::move(factory)});
}

void ThemeRegistry::clear() {
    entries_.clear();
}

void ThemeRegistry::scanExternalDirectory(const std::filesystem::path& themesDir) {
    if (!packLoader_ && !modelLoader_) return;
    std::error_code ec;
    if (!std::filesystem::exists(themesDir, ec) || !std::filesystem::is_directory(themesDir, ec)) {
        return;
    }

    std::vector<ThemeEntry> discovered;
    if (packLoader_) {
        std::vector<std::filesystem::path> iniFiles;
        std::error_code iterEc;
        for (std::filesystem::directory_iterator it(themesDir, iterEc), end; !iterEc && it != end; it.increment(iterEc)) {
            std::error_code entryEc;
            if (!it->is_directory(entryEc) || entryEc) continue;
            std::filesystem::path ini = it->path() / "theme.ini";
            if (std::filesystem::exists(ini, entryEc) && !entryEc && std::filesystem::is_regular_file(ini, entryEc) && !entryEc) {
                iniFiles.push_back(ini);
            }
        }
        std::sort(iniFiles.begin(), iniFiles.end());

        for (const auto& ini : iniFiles) {
            ThemeMetadata meta;
            auto probe = packLoader_(ini, meta);
            if (!probe || meta.id.empty()) continue;

            auto loaderCopy = packLoader_;
            ThemeEntry te;
            te.meta = meta;
            te.packDir = ini.parent_path();
            te.factory = [loaderCopy, ini]() -> std::unique_ptr<ITheme> {
                ThemeMetadata unused;
                return loaderCopy(ini, unused);
            };
            discovered.push_back(std::move(te));
        }
    }

    if (modelLoader_) {
        auto isModelExt = [](const std::filesystem::path& p) {
            std::string ext = p.extension().string();
            std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
                return static_cast<char>(std::tolower(c));
            });
            return ext == ".glb" || ext == ".vrm";
        };
        std::vector<std::filesystem::path> modelFiles;
        auto collectModelsIn = [&](const std::filesystem::path& dir) {
            std::error_code dirEc;
            if (!std::filesystem::is_directory(dir, dirEc) || dirEc) return;
            for (std::filesystem::directory_iterator it(dir, dirEc), end; !dirEc && it != end; it.increment(dirEc)) {
                std::error_code entryEc;
                if (it->is_regular_file(entryEc) && !entryEc && isModelExt(it->path())) {
                    modelFiles.push_back(it->path());
                }
            }
        };
        collectModelsIn(themesDir);
        collectModelsIn(themesDir / "models");
        std::error_code iterEc;
        for (std::filesystem::directory_iterator it(themesDir, iterEc), end; !iterEc && it != end; it.increment(iterEc)) {
            std::error_code entryEc;
            if (!it->is_directory(entryEc) || entryEc) continue;
            std::string dirName = it->path().filename().string();
            if (dirName == "agents" || dirName == "models") continue;
            for (const char* leaf : {"model.glb", "model.vrm"}) {
                std::filesystem::path candidate = it->path() / leaf;
                std::error_code fEc;
                if (std::filesystem::exists(candidate, fEc) && !fEc &&
                    std::filesystem::is_regular_file(candidate, fEc) && !fEc) {
                    modelFiles.push_back(candidate);
                    break;
                }
            }
        }
        std::sort(modelFiles.begin(), modelFiles.end());
        for (const auto& modelPath : modelFiles) {
            ThemeMetadata meta;
            auto probe = modelLoader_(modelPath, meta);
            if (!probe || meta.id.empty()) continue;

            auto loaderCopy = modelLoader_;
            ThemeEntry te;
            te.meta = meta;
            te.packDir = modelPath.parent_path();
            te.factory = [loaderCopy, modelPath]() -> std::unique_ptr<ITheme> {
                ThemeMetadata unused;
                return loaderCopy(modelPath, unused);
            };
            discovered.push_back(std::move(te));
        }
    }

    for (auto it = discovered.rbegin(); it != discovered.rend(); ++it) {
        entries_.erase(
            std::remove_if(entries_.begin(), entries_.end(),
                [&](const ThemeEntry& existing) { return existing.meta.id == it->meta.id; }),
            entries_.end());
        entries_.insert(entries_.begin(), std::move(*it));
    }
}

void ThemeRegistry::scanExternalDirectories(const std::vector<std::filesystem::path>& dirs) {
    // Scan lower-priority directories first so higher-priority directories win on ID conflict.
    for (auto it = dirs.rbegin(); it != dirs.rend(); ++it) {
        scanExternalDirectory(*it);
    }
}

const ThemeEntry* ThemeRegistry::findById(const std::string& id) const {
    for (const auto& e : entries_) {
        if (e.meta.id == id) return &e;
    }
    return nullptr;
}

std::unique_ptr<ITheme> ThemeRegistry::createTheme(const std::string& id, std::filesystem::path* outPackDir) const {
    const ThemeEntry* e = findById(id);
    if (!e && !entries_.empty()) e = &entries_.front();
    if (!e || !e->factory) return nullptr;
    if (outPackDir) *outPackDir = e->packDir;
    return e->factory();
}

std::string ThemeRegistry::defaultThemeId() const {
    if (findById("cat")) return "cat";
    if (!entries_.empty()) return entries_.front().meta.id;
    return {};
}

} // namespace ac
