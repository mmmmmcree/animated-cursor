#include "config_store.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace ac {

namespace {

std::string trim(std::string_view sv) {
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.front()))) sv.remove_prefix(1);
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.back()))) sv.remove_suffix(1);
    return std::string(sv);
}

std::string toLowerAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

} // namespace

void IniFile::parse(std::string_view utf8Text) {
    sections_.clear();
    if (utf8Text.size() >= 3 &&
        static_cast<unsigned char>(utf8Text[0]) == 0xEF &&
        static_cast<unsigned char>(utf8Text[1]) == 0xBB &&
        static_cast<unsigned char>(utf8Text[2]) == 0xBF) {
        utf8Text.remove_prefix(3);
    }

    std::string currentSection;
    size_t pos = 0;
    while (pos < utf8Text.size()) {
        size_t eol = utf8Text.find('\n', pos);
        std::string_view rawLine = (eol == std::string_view::npos)
            ? utf8Text.substr(pos)
            : utf8Text.substr(pos, eol - pos);
        pos = (eol == std::string_view::npos) ? utf8Text.size() : eol + 1;

        if (!rawLine.empty() && rawLine.back() == '\r') rawLine.remove_suffix(1);
        std::string line = trim(rawLine);
        if (line.empty() || line[0] == '#' || line[0] == ';') continue;

        if (line.front() == '[' && line.back() == ']') {
            currentSection = toLowerAscii(trim(std::string_view(line).substr(1, line.size() - 2)));
            continue;
        }

        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = toLowerAscii(trim(std::string_view(line).substr(0, eq)));
        std::string val = trim(std::string_view(line).substr(eq + 1));
        if (!key.empty()) sections_[currentSection][key] = val;
    }
}

std::string IniFile::serialize() const {
    std::ostringstream oss;
    for (const auto& [sec, kvs] : sections_) {
        if (!sec.empty()) oss << "[" << sec << "]\n";
        for (const auto& [k, v] : kvs) oss << k << " = " << v << "\n";
        oss << "\n";
    }
    return oss.str();
}

bool IniFile::load(const std::filesystem::path& path) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs.is_open()) return false;
    std::ostringstream oss;
    oss << ifs.rdbuf();
    parse(oss.str());
    return true;
}

bool IniFile::save(const std::filesystem::path& path) const {
    std::error_code ec;
    if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) return false;
    std::string data = serialize();
    ofs.write(data.data(), static_cast<std::streamsize>(data.size()));
    return ofs.good();
}

bool IniFile::hasKey(const std::string& section, const std::string& key) const {
    auto sit = sections_.find(toLowerAscii(section));
    if (sit == sections_.end()) return false;
    return sit->second.find(toLowerAscii(key)) != sit->second.end();
}

std::string IniFile::getString(const std::string& section, const std::string& key, const std::string& fallback) const {
    auto sit = sections_.find(toLowerAscii(section));
    if (sit == sections_.end()) return fallback;
    auto kit = sit->second.find(toLowerAscii(key));
    if (kit == sit->second.end()) return fallback;
    return kit->second;
}

int IniFile::getInt(const std::string& section, const std::string& key, int fallback) const {
    if (!hasKey(section, key)) return fallback;
    try { return std::stoi(getString(section, key)); } catch (...) { return fallback; }
}

float IniFile::getFloat(const std::string& section, const std::string& key, float fallback) const {
    if (!hasKey(section, key)) return fallback;
    try { return std::stof(getString(section, key)); } catch (...) { return fallback; }
}

bool IniFile::getBool(const std::string& section, const std::string& key, bool fallback) const {
    if (!hasKey(section, key)) return fallback;
    std::string v = toLowerAscii(getString(section, key));
    if (v == "1" || v == "true" || v == "yes" || v == "on") return true;
    if (v == "0" || v == "false" || v == "no" || v == "off") return false;
    return fallback;
}

void IniFile::setString(const std::string& section, const std::string& key, std::string value) {
    sections_[toLowerAscii(section)][toLowerAscii(key)] = std::move(value);
}

void IniFile::setInt(const std::string& section, const std::string& key, int value) {
    setString(section, key, std::to_string(value));
}

void IniFile::setFloat(const std::string& section, const std::string& key, float value) {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(3) << value;
    setString(section, key, oss.str());
}

void IniFile::setBool(const std::string& section, const std::string& key, bool value) {
    setString(section, key, value ? "true" : "false");
}

bool AppConfig::load(const std::filesystem::path& path) {
    IniFile ini;
    if (!ini.load(path)) return false;
    themeId = ini.getString("app", "theme_id", themeId);
    variantIndex = std::max(0, ini.getInt("app", "variant_index", variantIndex));
    cosplayOutfit = ini.getString("app", "cosplay_outfit", cosplayOutfit);
    cosplayHeadwear = ini.getString("app", "cosplay_headwear", cosplayHeadwear);
    cosplayAppendage = ini.getString("app", "cosplay_appendage", cosplayAppendage);
    int bt = ini.getInt("app", "body_type", static_cast<int>(bodyType));
    if (bt >= 0 && bt <= 2) bodyType = static_cast<BodyType>(bt);
    float s = ini.getFloat("app", "size_scale", sizeScale);
    if (s >= 0.25f && s <= 4.0f) sizeScale = s;
    float cs = ini.getFloat("app", "chase_speed", chaseSpeed);
    if (cs >= 0.4f && cs <= 2.5f) chaseSpeed = cs;
    float ps = ini.getFloat("app", "pointer_scale", pointerScale);
    if (ps >= 0.5f && ps <= 2.5f) pointerScale = ps;
    float ox = ini.getFloat("app", "offset_x", offsetX);
    float oy = ini.getFloat("app", "offset_y", offsetY);
    if (ox >= -240.0f && ox <= 240.0f) offsetX = ox;
    if (oy >= -240.0f && oy <= 240.0f) offsetY = oy;
    int pm = ini.getInt("app", "pointer_mode", static_cast<int>(pointerMode));
    if (pm >= 0 && pm <= 2) pointerMode = static_cast<PointerMode>(pm);
    int fm = ini.getInt("app", "follow_mode", static_cast<int>(followMode));
    if (fm == 0 || fm == 1) followMode = static_cast<FollowMode>(fm);
    int fps = ini.getInt("app", "target_fps", targetFps);
    targetFps = (fps <= 60) ? 60 : 120;
    gpuRendering = ini.getBool("app", "gpu_rendering", gpuRendering);
    keepSystemCursor = ini.getBool("app", "keep_system_cursor", keepSystemCursor);
    stripCornerBadge = ini.getBool("app", "strip_corner_badge", stripCornerBadge);
    hotReload = ini.getBool("app", "hot_reload", hotReload);
    paused = ini.getBool("app", "paused", false);
    if (keepSystemCursor) pointerMode = PointerMode::KeepSystem;
    return true;
}

bool AppConfig::save(const std::filesystem::path& path) const {
    IniFile ini;
    ini.setString("app", "theme_id", themeId);
    ini.setInt("app", "variant_index", variantIndex);
    ini.setString("app", "cosplay_outfit", cosplayOutfit);
    ini.setString("app", "cosplay_headwear", cosplayHeadwear);
    ini.setString("app", "cosplay_appendage", cosplayAppendage);
    ini.setInt("app", "body_type", static_cast<int>(bodyType));
    ini.setFloat("app", "size_scale", sizeScale);
    ini.setFloat("app", "chase_speed", chaseSpeed);
    ini.setFloat("app", "pointer_scale", pointerScale);
    ini.setFloat("app", "offset_x", offsetX);
    ini.setFloat("app", "offset_y", offsetY);
    ini.setInt("app", "pointer_mode", static_cast<int>(pointerMode));
    ini.setInt("app", "follow_mode", static_cast<int>(followMode));
    ini.setInt("app", "target_fps", targetFps);
    ini.setBool("app", "gpu_rendering", gpuRendering);
    ini.setBool("app", "keep_system_cursor", pointerMode == PointerMode::KeepSystem);
    ini.setBool("app", "strip_corner_badge", stripCornerBadge);
    ini.setBool("app", "hot_reload", hotReload);
    ini.setBool("app", "paused", paused);
    return ini.save(path);
}

} // namespace ac
