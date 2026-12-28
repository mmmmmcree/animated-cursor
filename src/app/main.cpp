#include "platform/platform.h"
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif

namespace {

ac::platform::LaunchOptions parseArgs(const std::vector<std::string>& args) {
    ac::platform::LaunchOptions opts;
    for (size_t i = 1; i < args.size(); ++i) {
        const std::string& a = args[i];
        if (a == "--benchmark") opts.benchmark = true;
        else if (a == "--self-test") opts.selfTest = true;
        else if (a == "--restore") opts.restore = true;
        else if (a == "--list-themes") opts.listThemes = true;
        else if (a == "--x11-smoke") opts.x11Smoke = true;
        else if (a == "--open-settings" || a == "--settings") opts.openSettings = true;
        else if (a == "--install-service" || a == "--install-startup") opts.installStartup = true;
        else if (a == "--uninstall-service" || a == "--uninstall-startup") opts.uninstallStartup = true;
        else if (a == "--service-status" || a == "--startup-status") opts.startupStatus = true;
        else if (a == "--update-from" && i + 1 < args.size()) opts.updateFromPath = args[++i];
        else if (a == "--apply-update" && i + 3 < args.size()) {
            opts.applyUpdate = true;
            opts.updateParentPid = static_cast<uint32_t>(std::strtoul(args[++i].c_str(), nullptr, 10));
            opts.updateTargetExe = args[++i];
            opts.updateStagedExe = args[++i];
        } else if (a == "--themes" && i + 1 < args.size()) opts.updateStagedThemes = args[++i];
        else if (a == "--relaunch-settings") opts.updateRelaunchSettings = true;
        else if (a == "--theme" && i + 1 < args.size()) opts.themeOverride = args[++i];
        else if (a == "--outfit" && i + 1 < args.size()) opts.outfitOverride = args[++i];
        else if (a == "--headwear" && i + 1 < args.size()) opts.headwearOverride = args[++i];
        else if (a == "--appendage" && i + 1 < args.size()) opts.appendageOverride = args[++i];
        else if (a == "--body-type" && i + 1 < args.size()) {
            const std::string& bv = args[++i];
            if (bv == "standard" || bv == "0") opts.bodyTypeOverride = 0;
            else if (bv == "chibi" || bv == "1") opts.bodyTypeOverride = 1;
            else if (bv == "mini" || bv == "2") opts.bodyTypeOverride = 2;
        }
        else if (a == "--variant" && i + 1 < args.size()) opts.variantOverride = std::atoi(args[++i].c_str());
        else if (a == "--fps" && i + 1 < args.size()) opts.fpsOverride = std::atoi(args[++i].c_str());
        else if (a == "--size" && i + 1 < args.size()) {
            const std::string& sv = args[++i];
            if (sv == "small") opts.sizeOverride = 0.60f;
            else if (sv == "medium") opts.sizeOverride = 1.0f;
            else if (sv == "large") opts.sizeOverride = 1.60f;
            else if (sv == "xlarge") opts.sizeOverride = 2.40f;
            else opts.sizeOverride = static_cast<float>(std::atof(sv.c_str()));
        } else if (a == "--pointer" && i + 1 < args.size()) {
            const std::string& pv = args[++i];
            if (pv == "dot") opts.pointerModeOverride = 0;
            else if (pv == "arrow") opts.pointerModeOverride = 1;
            else if (pv == "system") opts.pointerModeOverride = 2;
        }
    }
    return opts;
}

} // namespace

#ifdef _WIN32
int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR cmdLine, int) {
    if (cmdLine && std::wcsncmp(cmdLine, L"--guard ", 8) == 0) {
        int needed = WideCharToMultiByte(CP_UTF8, 0, cmdLine, -1, nullptr, 0, nullptr, nullptr);
        std::string utf8(needed > 0 ? needed - 1 : 0, '\0');
        if (needed > 1) WideCharToMultiByte(CP_UTF8, 0, cmdLine, -1, utf8.data(), needed, nullptr, nullptr);
        ac::platform::LaunchOptions opts;
        opts.isGuard = true;
        opts.rawGuardArgs = utf8;
        return ac::platform::runPlatformApp(opts, 0, nullptr);
    }

    int argc = 0;
    LPWSTR* wargv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::vector<std::string> args;
    std::vector<char*> argv;
    if (wargv) {
        for (int i = 0; i < argc; ++i) {
            int n = WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, nullptr, 0, nullptr, nullptr);
            std::string s(n > 0 ? n - 1 : 0, '\0');
            if (n > 1) WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, s.data(), n, nullptr, nullptr);
            args.push_back(std::move(s));
        }
        LocalFree(wargv);
    }
    for (auto& s : args) argv.push_back(s.data());
    auto opts = parseArgs(args);
    return ac::platform::runPlatformApp(opts, static_cast<int>(argv.size()), argv.data());
}
#else
int main(int argc, char** argv) {
    std::vector<std::string> args;
    args.reserve(static_cast<size_t>(argc));
    for (int i = 0; i < argc; ++i) args.emplace_back(argv[i]);
    auto opts = parseArgs(args);
    return ac::platform::runPlatformApp(opts, argc, argv);
}
#endif
