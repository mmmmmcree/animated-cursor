#pragma once

#include "theme.h"
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace ac {

struct ThemeEntry {
    ThemeMetadata meta;
    std::filesystem::path packDir;
    std::function<std::unique_ptr<ITheme>()> factory;
};

class ThemeRegistry {
public:
    using ExternalPackLoader = std::function<std::unique_ptr<ITheme>(const std::filesystem::path& iniPath, ThemeMetadata& outMeta)>;
    using ExternalModelLoader = std::function<std::unique_ptr<ITheme>(const std::filesystem::path& modelPath, ThemeMetadata& outMeta)>;

    void setExternalPackLoader(ExternalPackLoader loader);
    void setExternalModelLoader(ExternalModelLoader loader);
    void registerBuiltin(ThemeMetadata meta, std::function<std::unique_ptr<ITheme>()> factory);

    void clear();
    void scanExternalDirectory(const std::filesystem::path& themesDir);
    void scanExternalDirectories(const std::vector<std::filesystem::path>& dirs);

    const std::vector<ThemeEntry>& entries() const { return entries_; }
    const ThemeEntry* findById(const std::string& id) const;
    std::unique_ptr<ITheme> createTheme(const std::string& id, std::filesystem::path* outPackDir = nullptr) const;
    std::string defaultThemeId() const;

private:
    ExternalPackLoader packLoader_;
    ExternalModelLoader modelLoader_;
    std::vector<ThemeEntry> entries_;
};

} // namespace ac
