#pragma once

#include "core/types.h"
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#ifndef AC_APP_VERSION
#define AC_APP_VERSION "1.1.0"
#endif

namespace ac::platform {

struct LaunchOptions {
    bool benchmark = false;
    bool selfTest = false;
    bool restore = false;
    bool listThemes = false;
    bool x11Smoke = false;
    bool openSettings = false;
    bool installStartup = false;
    bool uninstallStartup = false;
    bool startupStatus = false;
    std::string updateFromPath;
    bool applyUpdate = false;
    uint32_t updateParentPid = 0;
    std::string updateTargetExe;
    std::string updateStagedExe;
    std::string updateStagedThemes;
    bool updateRelaunchSettings = false;
    std::string themeOverride;
    std::string outfitOverride;
    std::string headwearOverride;
    std::string appendageOverride;
    int bodyTypeOverride = -1;
    int variantOverride = -1;
    float sizeOverride = -1.0f;
    int fpsOverride = -1;
    int pointerModeOverride = -1;
    std::string rawGuardArgs;
    bool isGuard = false;
};

struct StartupStatus {
    bool supported = false;
    bool enabled = false;
    std::string method;
    std::string target;
};

struct StagedUpdateInfo {
    bool available = false;
    std::filesystem::path stagedExe;
    std::filesystem::path stagedThemesDir;
};

std::string platformKey(); // "windows", "linux", or "macos"
std::filesystem::path executablePath();
std::filesystem::path executableDir();
std::filesystem::path defaultConfigPath();
std::filesystem::path updateStagingDir();
std::vector<std::filesystem::path> themeSearchDirs();
std::string getEnvUtf8(const char* name);

bool decodePngBytes(const uint8_t* data, size_t size, int& w, int& h, std::vector<uint8_t>& outPbgra);
bool restoreSystemCursors();

StartupStatus queryStartupStatus();
bool setStartupEnabled(bool enabled, std::string* errOut = nullptr);

StagedUpdateInfo detectStagedUpdate();
bool launchHotUpdate(const std::filesystem::path& stagedExe,
                     const std::filesystem::path& stagedThemesDir = {},
                     bool relaunchSettings = false,
                     std::string* errOut = nullptr);
int runApplyUpdateWorker(uint32_t parentPid,
                         const std::filesystem::path& targetExe,
                         const std::filesystem::path& stagedExe,
                         const std::filesystem::path& stagedThemesDir,
                         bool relaunchSettings);

int runPlatformApp(const LaunchOptions& opts, int argc, char** argv);

} // namespace ac::platform
