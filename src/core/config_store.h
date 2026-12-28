#pragma once

#include "types.h"
#include <filesystem>
#include <map>
#include <string>
#include <string_view>

namespace ac {

class IniFile {
public:
    bool load(const std::filesystem::path& path);
    bool save(const std::filesystem::path& path) const;
    void parse(std::string_view utf8Text);
    std::string serialize() const;

    bool hasKey(const std::string& section, const std::string& key) const;
    std::string getString(const std::string& section, const std::string& key, const std::string& fallback = "") const;
    int getInt(const std::string& section, const std::string& key, int fallback = 0) const;
    float getFloat(const std::string& section, const std::string& key, float fallback = 0.0f) const;
    bool getBool(const std::string& section, const std::string& key, bool fallback = false) const;

    void setString(const std::string& section, const std::string& key, std::string value);
    void setInt(const std::string& section, const std::string& key, int value);
    void setFloat(const std::string& section, const std::string& key, float value);
    void setBool(const std::string& section, const std::string& key, bool value);

private:
    std::map<std::string, std::map<std::string, std::string>> sections_;
};

struct AppConfig {
    std::string themeId = "anya";
    int variantIndex = 0;
    std::string cosplayOutfit;
    std::string cosplayHeadwear;
    std::string cosplayAppendage;
    BodyType bodyType = BodyType::Chibi;
    float sizeScale = 1.0f;
    float chaseSpeed = 1.0f;
    float pointerScale = 1.0f;
    float offsetX = 0.0f;
    float offsetY = 0.0f;
    PointerMode pointerMode = PointerMode::MiniArrow;
    FollowMode followMode = FollowMode::Chase;
    int targetFps = 120;
    bool gpuRendering = true;
    bool keepSystemCursor = false;
    bool stripCornerBadge = true;
    bool hotReload = true;
    bool paused = false;

    bool load(const std::filesystem::path& path);
    bool save(const std::filesystem::path& path) const;
};

} // namespace ac
