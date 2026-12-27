#include "theme_registry.h"

#include <algorithm>

namespace ac {

void ThemeRegistry::setExternalPackLoader(ExternalPackLoader loader) {
    packLoader_ = std::move(loader);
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
    if (!packLoader_) return;
    std::error_code ec;
    if (!std::filesystem::exists(themesDir, ec) || !std::filesystem::is_directory(themesDir, ec)) {
        return;
    }

    std::vector<std::filesystem::path> iniFiles;
    for (const auto& entry : std::filesystem::directory_iterator(themesDir, ec)) {
        if (!entry.is_directory(ec)) continue;
        std::filesystem::path ini = entry.path() / "theme.ini";
        if (std::filesystem::exists(ini, ec) && std::filesystem::is_regular_file(ini, ec)) {
            iniFiles.push_back(ini);
        }
    }
    std::sort(iniFiles.begin(), iniFiles.end());

    std::vector<ThemeEntry> discovered;
    for (const auto& ini : iniFiles) {
        ThemeMetadata meta;
        auto probe = packLoader_(ini, meta);
        if (!probe || meta.id.empty() || meta.id == "anya") continue;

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
    if (findById("anya")) return "anya";
    if (!entries_.empty()) return entries_.front().meta.id;
    return {};
}

} // namespace ac
