#pragma once

#include "core/types.h"
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace ac::platform {

struct LaunchOptions {
    bool benchmark = false;
    bool selfTest = false;
    bool restore = false;
    bool listThemes = false;
    bool x11Smoke = false;
    bool openSettings = false;
    std::string themeOverride;
    int variantOverride = -1;
    float sizeOverride = -1.0f;
    int fpsOverride = -1;
    int pointerModeOverride = -1;
    std::string rawGuardArgs;
    bool isGuard = false;
};

std::string platformKey(); // "windows", "linux", or "macos"
std::filesystem::path executableDir();
std::filesystem::path defaultConfigPath();
std::vector<std::filesystem::path> themeSearchDirs();
std::string getEnvUtf8(const char* name);

bool decodePngBytes(const uint8_t* data, size_t size, int& w, int& h, std::vector<uint8_t>& outPbgra);
bool restoreSystemCursors();

int runPlatformApp(const LaunchOptions& opts, int argc, char** argv);

} // namespace ac::platform
