#include "platform/platform.h"

#include "core/app_controller.h"
#include "core/math_utils.h"
#include "themes/register_themes.h"
#include "ui/settings_panel.h"
#include "x11_loader.h"

#include <chrono>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <iostream>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

namespace ac::platform {

namespace {

volatile sig_atomic_t g_quit = 0;
volatile sig_atomic_t g_togglePause = 0;
volatile sig_atomic_t g_cycleTheme = 0;
int g_x11ErrorCount = 0;

int onX11Error(linux_x11::Display*, linux_x11::XErrorEvent*) {
    ++g_x11ErrorCount;
    return 0;
}

void onSignal(int sig) {
    if (sig == SIGINT || sig == SIGTERM) g_quit = 1;
    else if (sig == SIGUSR1) g_cycleTheme = 1;
    else if (sig == SIGUSR2) g_togglePause = 1;
}

double steadySeconds() {
    using namespace std::chrono;
    static const auto start = steady_clock::now();
    return duration<double>(steady_clock::now() - start).count();
}

struct X11OverlayWindow {
    linux_x11::X11Api* x = nullptr;
    linux_x11::Display* dpy = nullptr;
    linux_x11::Window win = 0;
    linux_x11::GC gc = nullptr;
    linux_x11::Visual* visual = nullptr;
    int depth = 32;
    int width = 1;
    int height = 1;
    int lastX = -99999, lastY = -99999;
    bool mapped = false;

    bool create(linux_x11::X11Api& api, linux_x11::Display* display, int screen,
                const linux_x11::XVisualInfo& vi, linux_x11::Colormap cmap) {
        x = &api;
        dpy = display;
        visual = vi.visual;
        depth = vi.depth;
        linux_x11::Window root = x->XRootWindow(dpy, screen);

        linux_x11::XSetWindowAttributes attrs{};
        attrs.background_pixel = 0;
        attrs.border_pixel = 0;
        attrs.override_redirect = 1;
        attrs.save_under = 1;
        attrs.colormap = cmap;
        unsigned long mask = linux_x11::kCWBackPixel | linux_x11::kCWBorderPixel |
                             linux_x11::kCWOverrideRedirect | linux_x11::kCWSaveUnder |
                             linux_x11::kCWColormap;

        win = x->XCreateWindow(dpy, root, 0, 0, 1, 1, 0, depth, linux_x11::kInputOutput, visual, mask, &attrs);
        if (!win) return false;

        gc = x->XCreateGC(dpy, win, 0, nullptr);
        if (!gc) return false;

        // Make window click-through using empty Xfixes input shape region!
        if (x->hasXfixes()) {
            linux_x11::XserverRegion region = x->XFixesCreateRegion(dpy, nullptr, 0);
            if (region) {
                x->XFixesSetWindowShapeRegion(dpy, win, linux_x11::kShapeInput, 0, 0, region);
                x->XFixesDestroyRegion(dpy, region);
            }
        }

        if (x->XInternAtom && x->XChangeProperty) {
            auto setAtomProp = [&](const char* prop, const char* val) {
                linux_x11::Atom p = x->XInternAtom(dpy, prop, 0);
                linux_x11::Atom v = x->XInternAtom(dpy, val, 0);
                if (p && v) {
                    x->XChangeProperty(dpy, win, p, linux_x11::kXA_ATOM, 32, linux_x11::kPropModeReplace,
                                       reinterpret_cast<const unsigned char*>(&v), 1);
                }
            };
            setAtomProp("_NET_WM_WINDOW_TYPE", "_NET_WM_WINDOW_TYPE_TOOLTIP");
            setAtomProp("_NET_WM_STATE", "_NET_WM_STATE_ABOVE");
        }
        return true;
    }

    void present(const Canvas2D& canvas, int sx, int sy, uint8_t globalAlpha) {
        if (!win || !gc || canvas.width() <= 0 || canvas.height() <= 0) return;
        int w = canvas.width();
        int h = canvas.height();
        if (w != width || h != height || sx != lastX || sy != lastY) {
            x->XMoveResizeWindow(dpy, win, sx, sy, static_cast<unsigned int>(w), static_cast<unsigned int>(h));
            width = w; height = h; lastX = sx; lastY = sy;
        }
        if (!mapped) {
            x->XMapWindow(dpy, win);
            mapped = true;
        }
        if (x->XRaiseWindow) x->XRaiseWindow(dpy, win);

        std::vector<uint8_t> scaled;
        const uint8_t* src = canvas.data();
        if (globalAlpha < 255) {
            scaled.resize(canvas.byteSize());
            for (size_t i = 0; i < canvas.byteSize(); ++i) {
                scaled[i] = static_cast<uint8_t>((static_cast<uint32_t>(src[i]) * globalAlpha + 127) / 255);
            }
            src = scaled.data();
        }

        // XCreateImage takes ownership of data pointer if XDestroyImage is called;
        // we clear img->data before calling destroy_image so no invalid free occurs.
        linux_x11::XImage* img = x->XCreateImage(
            dpy, visual, static_cast<unsigned int>(depth), linux_x11::kZPixmap, 0,
            const_cast<char*>(reinterpret_cast<const char*>(src)),
            static_cast<unsigned int>(w), static_cast<unsigned int>(h), 32, w * 4);
        if (img) {
            x->XPutImage(dpy, win, gc, img, 0, 0, 0, 0, static_cast<unsigned int>(w), static_cast<unsigned int>(h));
            img->data = nullptr;
            if (img->f.destroy_image) img->f.destroy_image(img);
        }
    }

    void hide() {
        if (mapped && win) {
            x->XUnmapWindow(dpy, win);
            mapped = false;
        }
    }

    void destroy() {
        if (x && dpy) {
            if (gc) { x->XFreeGC(dpy, gc); gc = nullptr; }
            if (win) { x->XDestroyWindow(dpy, win); win = 0; }
        }
        mapped = false;
    }
};

} // namespace

std::string platformKey() { return "linux"; }

std::string getEnvUtf8(const char* name) {
    const char* v = std::getenv(name);
    return v ? std::string(v) : std::string{};
}

std::filesystem::path executablePath() {
    char buf[4096]{};
    ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n > 0) {
        buf[n] = '\0';
        return std::filesystem::path(buf);
    }
    return std::filesystem::current_path() / "AnimatedCursor";
}

std::filesystem::path executableDir() {
    return executablePath().parent_path();
}

std::filesystem::path updateStagingDir() {
    return executableDir() / "update";
}

std::filesystem::path defaultConfigPath() {
    std::string xdg = getEnvUtf8("XDG_CONFIG_HOME");
    if (!xdg.empty()) return pathFromUtf8(xdg) / "animated-cursor" / "config.ini";
    std::string home = getEnvUtf8("HOME");
    if (!home.empty()) return pathFromUtf8(home) / ".config" / "animated-cursor" / "config.ini";
    return std::filesystem::temp_directory_path() / "animated-cursor" / "config.ini";
}

std::vector<std::filesystem::path> themeSearchDirs() {
    std::vector<std::filesystem::path> dirs;
    std::string xdg = getEnvUtf8("XDG_CONFIG_HOME");
    if (!xdg.empty()) dirs.push_back(pathFromUtf8(xdg) / "animated-cursor" / "themes");
    std::string home = getEnvUtf8("HOME");
    if (!home.empty()) dirs.push_back(pathFromUtf8(home) / ".config" / "animated-cursor" / "themes");
    auto exeD = executableDir();
    dirs.push_back(exeD / "themes");
    dirs.push_back(exeD.parent_path() / "share" / "animated-cursor" / "themes");
    dirs.push_back("/usr/share/animated-cursor/themes");
    std::error_code ec;
    dirs.push_back(std::filesystem::current_path(ec) / "themes");
    return dirs;
}

bool decodePngBytes(const uint8_t* data, size_t size, int& w, int& h, std::vector<uint8_t>& outPbgra) {
    return linux_x11::decodePngWithLibPng(data, size, w, h, outPbgra);
}

bool restoreSystemCursors() {
    return true; // Linux backend uses click-through overlay dot rather than mutating global cursor theme.
}

StartupStatus queryStartupStatus() {
    StartupStatus st{};
    st.supported = true;
    st.method = "systemd-user";
    std::string home = getEnvUtf8("HOME");
    if (home.empty()) return st;
    std::filesystem::path unit = pathFromUtf8(home) / ".config" / "systemd" / "user" / "animated-cursor.service";
    std::filesystem::path autoDesk = pathFromUtf8(home) / ".config" / "autostart" / "animated-cursor.desktop";
    std::error_code ec;
    st.enabled = std::filesystem::exists(unit, ec) || std::filesystem::exists(autoDesk, ec);
    st.target = pathToUtf8(std::filesystem::exists(unit, ec) ? unit : autoDesk);
    return st;
}

bool setStartupEnabled(bool enabled, std::string* errOut) {
    std::string home = getEnvUtf8("HOME");
    if (home.empty()) {
        if (errOut) *errOut = "HOME not set";
        return false;
    }
    std::filesystem::path unitDir = pathFromUtf8(home) / ".config" / "systemd" / "user";
    std::filesystem::path autoDir = pathFromUtf8(home) / ".config" / "autostart";
    std::filesystem::path unit = unitDir / "animated-cursor.service";
    std::filesystem::path desk = autoDir / "animated-cursor.desktop";
    std::error_code ec;
    if (enabled) {
        std::filesystem::create_directories(unitDir, ec);
        std::filesystem::create_directories(autoDir, ec);
        std::string exe = pathToUtf8(executablePath());
        {
            std::ofstream ofs(unit, std::ios::binary | std::ios::trunc);
            if (!ofs.is_open()) { if (errOut) *errOut = "Cannot write systemd unit"; return false; }
            ofs << "[Unit]\nDescription=AnimatedCursor Desktop Companion\nAfter=graphical-session.target\n\n"
                << "[Service]\nExecStart=" << exe << "\nRestart=on-failure\nRestartSec=2\n\n"
                << "[Install]\nWantedBy=graphical-session.target\n";
        }
        {
            std::ofstream ofs(desk, std::ios::binary | std::ios::trunc);
            if (ofs.is_open()) {
                ofs << "[Desktop Entry]\nType=Application\nName=AnimatedCursor\nExec=" << exe
                    << "\nX-GNOME-Autostart-enabled=true\n";
            }
        }
        return true;
    }
    std::filesystem::remove(unit, ec);
    std::filesystem::remove(desk, ec);
    return true;
}

StagedUpdateInfo detectStagedUpdate() {
    StagedUpdateInfo info{};
    std::error_code ec;
    std::filesystem::path cur = executablePath();
    std::vector<std::filesystem::path> roots{updateStagingDir()};
    std::string xdg = getEnvUtf8("XDG_DATA_HOME");
    if (!xdg.empty()) roots.push_back(pathFromUtf8(xdg) / "animated-cursor" / "update");
    for (const auto& dir : roots) {
        std::filesystem::path cand = dir / "AnimatedCursor";
        if (!std::filesystem::exists(cand, ec) || !std::filesystem::is_regular_file(cand, ec)) continue;
        if (std::filesystem::equivalent(cand, cur, ec)) continue;
        info.available = true;
        info.stagedExe = cand;
        if (std::filesystem::is_directory(dir / "themes", ec)) info.stagedThemesDir = dir / "themes";
        return info;
    }
    return info;
}

bool launchHotUpdate(const std::filesystem::path& stagedExe,
                     const std::filesystem::path& stagedThemesDir,
                     bool relaunchSettings,
                     std::string* errOut) {
    std::error_code ec;
    std::filesystem::path targetExe = executablePath();
    std::filesystem::path srcExe = stagedExe.empty() ? targetExe : stagedExe;
    if (!std::filesystem::exists(srcExe, ec)) {
        if (errOut) *errOut = "Staged executable not found";
        return false;
    }
    std::filesystem::path worker = std::filesystem::temp_directory_path(ec) / "animated_cursor_hotupdate";
    std::filesystem::copy_file(srcExe, worker, std::filesystem::copy_options::overwrite_existing, ec);
    if (ec) {
        if (errOut) *errOut = "Failed staging POSIX hot update worker";
        return false;
    }
    chmod(worker.c_str(), 0755);
    pid_t pid = fork();
    if (pid < 0) {
        if (errOut) *errOut = "fork failed";
        return false;
    }
    if (pid == 0) {
        setsid();
        std::string ppid = std::to_string(getppid());
        std::vector<std::string> args = {worker.string(), "--apply-update", ppid, targetExe.string(), srcExe.string()};
        if (!stagedThemesDir.empty()) { args.push_back("--themes"); args.push_back(stagedThemesDir.string()); }
        if (relaunchSettings) args.push_back("--relaunch-settings");
        std::vector<char*> argv;
        for (auto& s : args) argv.push_back(s.data());
        argv.push_back(nullptr);
        execv(worker.c_str(), argv.data());
        _exit(127);
    }
    return true;
}

int runApplyUpdateWorker(uint32_t parentPid,
                         const std::filesystem::path& targetExe,
                         const std::filesystem::path& stagedExe,
                         const std::filesystem::path& stagedThemesDir,
                         bool relaunchSettings) {
    if (parentPid > 0) {
        for (int i = 0; i < 100 && kill(static_cast<pid_t>(parentPid), 0) == 0; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
    }
    std::error_code ec;
    bool sameFile = std::filesystem::exists(targetExe, ec) && std::filesystem::exists(stagedExe, ec) &&
                    std::filesystem::equivalent(targetExe, stagedExe, ec);
    ec.clear();
    if (!sameFile && std::filesystem::exists(stagedExe, ec)) {
        std::filesystem::path tmpDst = targetExe;
        tmpDst += ".new";
        std::filesystem::copy_file(stagedExe, tmpDst, std::filesystem::copy_options::overwrite_existing, ec);
        chmod(tmpDst.c_str(), 0755);
        if (!ec) std::filesystem::rename(tmpDst, targetExe, ec);
    }
    if (!stagedThemesDir.empty() && std::filesystem::is_directory(stagedThemesDir, ec)) {
        std::filesystem::copy(stagedThemesDir, targetExe.parent_path() / "themes",
                              std::filesystem::copy_options::recursive |
                              std::filesystem::copy_options::overwrite_existing, ec);
    }
    if (relaunchSettings) execl(targetExe.c_str(), targetExe.c_str(), "--settings", static_cast<char*>(nullptr));
    else execl(targetExe.c_str(), targetExe.c_str(), static_cast<char*>(nullptr));
    return 1;
}

int runPlatformApp(const LaunchOptions& opts, int, char**) {
    if (opts.applyUpdate) {
        return runApplyUpdateWorker(opts.updateParentPid,
                                    pathFromUtf8(opts.updateTargetExe),
                                    pathFromUtf8(opts.updateStagedExe),
                                    pathFromUtf8(opts.updateStagedThemes),
                                    opts.updateRelaunchSettings);
    }
    if (opts.restore) return 0;
    if (opts.installStartup) {
        std::string err;
        bool ok = setStartupEnabled(true, &err);
        std::cout << (ok ? "[SERVICE OK] startup enabled\n" : ("[SERVICE FAIL] " + err + "\n"));
        return ok ? 0 : 1;
    }
    if (opts.uninstallStartup) {
        std::string err;
        bool ok = setStartupEnabled(false, &err);
        std::cout << (ok ? "[SERVICE OK] startup disabled\n" : ("[SERVICE FAIL] " + err + "\n"));
        return ok ? 0 : 1;
    }
    if (opts.startupStatus) {
        StartupStatus st = queryStartupStatus();
        std::cout << "[SERVICE STATUS] supported=" << (st.supported ? "yes" : "no")
                  << " enabled=" << (st.enabled ? "yes" : "no")
                  << " method=" << st.method
                  << " target=" << st.target << "\n";
        return 0;
    }
    if (!opts.updateFromPath.empty()) {
        std::error_code ec;
        std::filesystem::path src = pathFromUtf8(opts.updateFromPath);
        std::filesystem::path stagedExe = std::filesystem::is_directory(src, ec) ? (src / "AnimatedCursor") : src;
        std::filesystem::path stagedThemes = (std::filesystem::is_directory(src, ec) && std::filesystem::is_directory(src / "themes", ec))
            ? (src / "themes") : std::filesystem::path{};
        std::string err;
        bool ok = launchHotUpdate(stagedExe, stagedThemes, opts.openSettings, &err);
        std::cout << (ok ? "[UPDATE OK] launched hot update worker\n" : ("[UPDATE FAIL] " + err + "\n"));
        return ok ? 0 : 1;
    }

    ControllerOptions cOpts{};
    cOpts.themeOverride = opts.themeOverride;
    cOpts.variantOverride = opts.variantOverride;
    cOpts.sizeOverride = opts.sizeOverride;
    cOpts.fpsOverride = opts.fpsOverride;
    cOpts.pointerModeOverride = opts.pointerModeOverride;
    cOpts.configPath = (opts.benchmark || opts.selfTest || opts.listThemes || opts.x11Smoke)
        ? std::filesystem::path{} : defaultConfigPath();
    cOpts.watchThemeDirs = (opts.benchmark || opts.selfTest || opts.listThemes || opts.x11Smoke)
        ? std::vector<std::filesystem::path>{} : themeSearchDirs();
    cOpts.pngDecoder = decodePngBytes;
    cOpts.registerThemesFn = registerAllThemes;

    AppController ctrl;
    if (!ctrl.init(cOpts)) {
        std::cerr << "Failed to initialize AppController\n";
        return 1;
    }

    if (opts.listThemes) { ctrl.printThemes(); return 0; }
    if (opts.selfTest) return ctrl.runSelfTest();
    if (opts.benchmark) return ctrl.runBenchmark(opts.themeOverride);

    int lockFd = -1;
    if (!opts.x11Smoke) {
        std::string runDir = getEnvUtf8("XDG_RUNTIME_DIR");
        std::string lockPath = runDir.empty()
            ? ("/tmp/animated-cursor-" + std::to_string(getuid()) + ".lock")
            : (runDir + "/animated-cursor.lock");
        lockFd = open(lockPath.c_str(), O_CREAT | O_RDWR, 0600);
        if (lockFd >= 0 && flock(lockFd, LOCK_EX | LOCK_NB) != 0) {
            close(lockFd);
            return 2;
        }
    }

    linux_x11::X11Api x;
    if (!x.load()) {
        std::cerr << "libX11.so.6 could not be loaded\n";
        if (lockFd >= 0) close(lockFd);
        return 1;
    }

    g_x11ErrorCount = 0;
    if (x.XSetErrorHandler) x.XSetErrorHandler(onX11Error);

    linux_x11::Display* dpy = x.XOpenDisplay(nullptr);
    if (!dpy) {
        std::cerr << "Failed to open X11 display (check DISPLAY)\n";
        x.unload();
        if (lockFd >= 0) close(lockFd);
        return 1;
    }

    int screen = x.XDefaultScreen(dpy);
    linux_x11::Window root = x.XRootWindow(dpy, screen);
    int screenW = x.XDisplayWidth(dpy, screen);
    int screenH = x.XDisplayHeight(dpy, screen);

    linux_x11::XVisualInfo vi{};
    if (!x.XMatchVisualInfo(dpy, screen, 32, linux_x11::kTrueColor, &vi)) {
        std::cerr << "32-bit ARGB TrueColor visual not available on this X11 display\n";
        x.XCloseDisplay(dpy);
        x.unload();
        if (lockFd >= 0) close(lockFd);
        return 1;
    }

    linux_x11::Colormap cmap = x.XCreateColormap(dpy, root, vi.visual, linux_x11::kAllocNone);
    X11OverlayWindow charWin, propWin;
    if (!charWin.create(x, dpy, screen, vi, cmap) || !propWin.create(x, dpy, screen, vi, cmap)) {
        std::cerr << "Failed to create X11 ARGB overlay windows\n";
        charWin.destroy(); propWin.destroy();
        if (x.XFreeColormap) x.XFreeColormap(dpy, cmap);
        x.XCloseDisplay(dpy);
        x.unload();
        if (lockFd >= 0) close(lockFd);
        return 1;
    }

    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);
    std::signal(SIGUSR1, onSignal);
    std::signal(SIGUSR2, onSignal);

    // Optional global hotkeys: Ctrl+Alt+P (pause), Ctrl+Alt+T (theme), Ctrl+Alt+V (variant), Ctrl+Alt+S (settings)
    unsigned char keyP = 0, keyT = 0, keyV = 0, keyS = 0;
    if (!opts.x11Smoke && x.XKeysymToKeycode && x.XGrabKey) {
        keyP = x.XKeysymToKeycode(dpy, 'p');
        keyT = x.XKeysymToKeycode(dpy, 't');
        keyV = x.XKeysymToKeycode(dpy, 'v');
        keyS = x.XKeysymToKeycode(dpy, 's');
        unsigned int mods = linux_x11::kControlMask | linux_x11::kMod1Mask;
        if (keyP) x.XGrabKey(dpy, keyP, mods, root, 0, linux_x11::kGrabModeAsync, linux_x11::kGrabModeAsync);
        if (keyT) x.XGrabKey(dpy, keyT, mods, root, 0, linux_x11::kGrabModeAsync, linux_x11::kGrabModeAsync);
        if (keyV) x.XGrabKey(dpy, keyV, mods, root, 0, linux_x11::kGrabModeAsync, linux_x11::kGrabModeAsync);
        if (keyS) x.XGrabKey(dpy, keyS, mods, root, 0, linux_x11::kGrabModeAsync, linux_x11::kGrabModeAsync);
    }

    ctrl.onMonitorChanged(RectI{0, 0, screenW, screenH}, 1.0f, {screenW * 0.5f, screenH * 0.5f});

    if (opts.x11Smoke) {
        double t = 0.0;
        for (int i = 0; i < 10; ++i) {
            t += 1.0 / 60.0;
            InputSnapshot snap{};
            snap.cursorPos = {300.0f + i * 16.0f, 300.0f};
            snap.delta = {16.0f, 0.0f};
            snap.velocity = {960.0f, 0.0f};
            snap.speed = 960.0f;
            snap.monitorRect = RectI{0, 0, screenW, screenH};
            snap.dpiScale = 1.0f;
            snap.time = t;
            snap.leftClicked = (i == 3);
            snap.dragging = (i >= 5);
            FrameOutput fo = ctrl.stepAndRender(snap, 1.0 / 60.0);
            if (fo.propReq.visible) propWin.present(ctrl.propCanvas(), fo.propReq.screenX, fo.propReq.screenY, fo.propReq.alpha);
            if (fo.charReq.visible) charWin.present(ctrl.charCanvas(), fo.charReq.screenX, fo.charReq.screenY, fo.charReq.alpha);
            x.XFlush(dpy);
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
        }
        x.XSync(dpy, 0);
        charWin.destroy();
        propWin.destroy();
        if (x.XFreeColormap) x.XFreeColormap(dpy, cmap);
        x.XCloseDisplay(dpy);
        x.unload();
        std::cout << "[X11-SMOKE OK] screen=" << screenW << "x" << screenH
                  << " xfixes=" << (x.hasXfixes() ? "yes" : "no")
                  << " errors=" << g_x11ErrorCount
                  << " hash=0x" << std::hex << ctrl.charCanvas().pixelHash() << std::dec << "\n";
        return (g_x11ErrorCount == 0) ? 0 : 1;
    }

    // Optional native X11 Dear ImGui settings window
    ui::SettingsPanel settingsPanel;
    linux_x11::Window settingsWin = 0;
    linux_x11::GC settingsGc = nullptr;
    linux_x11::Atom wmDelete = x.XInternAtom ? x.XInternAtom(dpy, "WM_DELETE_WINDOW", 0) : 0;
    bool settingsVisible = false;
    auto toggleSettingsWin = [&]() {
        if (!x.XCreateSimpleWindow || !x.XSelectInput) return;
        if (!settingsWin) {
            int monW = 1920, monH = 1080;
            linux_x11::XWindowAttributes attr{};
            if (x.XGetWindowAttributes && x.XGetWindowAttributes(dpy, root, &attr)) {
                monW = attr.width;
                monH = attr.height;
            }
            float dpiScale = 1.0f;
            if (const char* gs = std::getenv("GDK_SCALE")) {
                float v = static_cast<float>(std::atof(gs));
                if (v >= 0.75f && v <= 3.5f) dpiScale = v;
            } else if (const char* qs = std::getenv("QT_SCALE_FACTOR")) {
                float v = static_cast<float>(std::atof(qs));
                if (v >= 0.75f && v <= 3.5f) dpiScale = v;
            }
            auto m = ui::computeSettingsWindowMetrics(monW, monH, dpiScale);
            int sx = std::max(0, (monW - m.clientWidth) / 2);
            int sy = std::max(0, (monH - m.clientHeight) / 2);
            settingsWin = x.XCreateSimpleWindow(dpy, root, sx, sy,
                                                static_cast<unsigned int>(m.clientWidth),
                                                static_cast<unsigned int>(m.clientHeight),
                                                0, 0, 0xFF1C1923UL);
            if (!settingsWin) return;
            if (x.XStoreName) x.XStoreName(dpy, settingsWin, "AnimatedCursor Settings");
            x.XSelectInput(dpy, settingsWin,
                linux_x11::kButtonPressMask | linux_x11::kButtonReleaseMask |
                linux_x11::kPointerMotionMask | linux_x11::kStructureNotifyMask);
            if (x.XSetWMProtocols && wmDelete) x.XSetWMProtocols(dpy, settingsWin, &wmDelete, 1);
            settingsGc = x.XCreateGC(dpy, settingsWin, 0, nullptr);
            settingsPanel.init(m.clientWidth, m.clientHeight, m.uiScale);
        }
        settingsVisible = !settingsVisible;
        if (settingsVisible) x.XMapWindow(dpy, settingsWin);
        else x.XUnmapWindow(dpy, settingsWin);
        x.XFlush(dpy);
    };
    if (opts.openSettings) toggleSettingsWin();

    // Live desktop event loop
    Vec2 lastPos{};
    bool hasPos = false;
    Vec2 smoothedVel{};
    Vec2 dragStart{};
    bool prevLeft = false, prevRight = false, prevMid = false;
    bool dragging = false;
    double lastMove = steadySeconds();
    double lastClick = -10.0;
    double dropTime = -10.0;
    int clickCombo = 0;
    double lastTick = steadySeconds() - 1.0 / 60.0;

    while (!g_quit) {
        if (g_togglePause) { g_togglePause = 0; ctrl.togglePause(); if (ctrl.config().paused) { charWin.hide(); propWin.hide(); } }
        if (g_cycleTheme) { g_cycleTheme = 0; ctrl.cycleTheme(); }

        if (x.XPending && x.XNextEvent) {
            while (x.XPending(dpy) > 0) {
                linux_x11::XEvent ev{};
                x.XNextEvent(dpy, &ev);
                if (ev.type == linux_x11::kKeyPress) {
                    if (ev.xkey.keycode == keyP) { ctrl.togglePause(); if (ctrl.config().paused) { charWin.hide(); propWin.hide(); } }
                    else if (ev.xkey.keycode == keyT) ctrl.cycleTheme();
                    else if (ev.xkey.keycode == keyV) ctrl.cycleVariant();
                    else if (ev.xkey.keycode == keyS) toggleSettingsWin();
                } else if (settingsWin && ev.xbutton.window == settingsWin) {
                    if (ev.type == linux_x11::kMotionNotify) {
                        settingsPanel.onMouseMove(static_cast<float>(ev.xmotion.x), static_cast<float>(ev.xmotion.y));
                    } else if (ev.type == linux_x11::kButtonPress || ev.type == linux_x11::kButtonRelease) {
                        bool down = (ev.type == linux_x11::kButtonPress);
                        if (ev.xbutton.button == 1) settingsPanel.onMouseButton(0, down);
                        else if (ev.xbutton.button == 3) settingsPanel.onMouseButton(1, down);
                        else if (ev.xbutton.button == 2) settingsPanel.onMouseButton(2, down);
                        else if (down && ev.xbutton.button == 4) settingsPanel.onMouseWheel(0.0f, 1.0f);
                        else if (down && ev.xbutton.button == 5) settingsPanel.onMouseWheel(0.0f, -1.0f);
                        else if (down && ev.xbutton.button == 6) settingsPanel.onMouseWheel(-1.0f, 0.0f);
                        else if (down && ev.xbutton.button == 7) settingsPanel.onMouseWheel(1.0f, 0.0f);
                    } else if (ev.type == linux_x11::kConfigureNotify) {
                        settingsPanel.onResize(ev.xconfigure.width, ev.xconfigure.height);
                    } else if (ev.type == linux_x11::kClientMessage) {
                        settingsVisible = false;
                        x.XUnmapWindow(dpy, settingsWin);
                    }
                }
            }
        }

        double now = steadySeconds();
        double dt = clampf(static_cast<float>(now - lastTick), 0.001f, 0.1f);
        lastTick = now;

        ctrl.pollHotReload(now);

        if (settingsVisible && settingsWin && settingsGc) {
            auto uFlags = settingsPanel.renderFrame(ctrl, dt);
            if (uFlags.hotUpdateRequested) {
                StagedUpdateInfo upd = detectStagedUpdate();
                std::string err;
                if (launchHotUpdate(upd.available ? upd.stagedExe : executablePath(),
                                    upd.available ? upd.stagedThemesDir : std::filesystem::path{}, true, &err)) {
                    g_quit = 1;
                }
            }
            if (uFlags.closeRequested) {
                settingsVisible = false;
                x.XUnmapWindow(dpy, settingsWin);
            } else {
                const Canvas2D& uc = settingsPanel.canvas();
                linux_x11::XImage* img = x.XCreateImage(
                    dpy, vi.visual, 24, linux_x11::kZPixmap, 0,
                    const_cast<char*>(reinterpret_cast<const char*>(uc.data())),
                    static_cast<unsigned int>(uc.width()), static_cast<unsigned int>(uc.height()), 32, uc.stride());
                if (img) {
                    x.XPutImage(dpy, settingsWin, settingsGc, img, 0, 0, 0, 0,
                                static_cast<unsigned int>(uc.width()), static_cast<unsigned int>(uc.height()));
                    img->data = nullptr;
                    if (img->f.destroy_image) img->f.destroy_image(img);
                }
            }
        }

        double nextSleepSec = 0.03;
        if (!ctrl.config().paused) {
            linux_x11::Window rw = 0, cw = 0;
            int rx = 0, ry = 0, wx = 0, wy = 0;
            unsigned int mask = 0;
            int onRoot = x.XQueryPointer(dpy, root, &rw, &cw, &rx, &ry, &wx, &wy, &mask);

            Vec2 cur{static_cast<float>(rx), static_cast<float>(ry)};
            if (!hasPos) { lastPos = cur; hasPos = true; lastMove = now; }
            Vec2 delta = cur - lastPos;
            lastPos = cur;
            smoothedVel = lerp2(smoothedVel, delta / static_cast<float>(dt), expSmoothing(18.0f, dt));
            if (std::abs(delta.x) > 0.1f || std::abs(delta.y) > 0.1f) lastMove = now;

            bool leftNow = (mask & linux_x11::kButton1Mask) != 0;
            bool rightNow = (mask & linux_x11::kButton3Mask) != 0;
            bool midNow = (mask & linux_x11::kButton2Mask) != 0;

            bool leftClick = leftNow && !prevLeft;
            bool rightClick = rightNow && !prevRight;
            bool midClick = midNow && !prevMid;
            bool dropped = false;

            if (leftClick) {
                dragStart = cur;
                clickCombo = (now - lastClick < 0.45) ? (clickCombo + 1) : 1;
                lastClick = now;
                lastMove = now;
            }
            if (leftNow && !dragging && length2(cur - dragStart) >= 4.0f) {
                dragging = true;
                lastMove = now;
            }
            if (!leftNow && dragging) {
                dragging = false;
                dropped = true;
                dropTime = now;
            }
            prevLeft = leftNow; prevRight = rightNow; prevMid = midNow;

            InputSnapshot snap{};
            snap.cursorPos = cur; snap.delta = delta; snap.velocity = smoothedVel; snap.speed = length2(smoothedVel);
            snap.monitorRect = RectI{0, 0, screenW, screenH}; snap.dpiScale = 1.0f; snap.time = now;
            snap.quietSeconds = std::max(0.0, now - lastMove);
            snap.leftHeld = leftNow; snap.dragging = dragging; snap.dragStartPos = dragStart;
            snap.dragReleasedJustNow = dropped; snap.dragReleaseTime = dropTime;
            snap.leftClicked = leftClick; snap.rightClicked = rightClick; snap.middleClicked = midClick;
            snap.clickCombo = clickCombo;
            bool cursorVis = true;
            if (x.XFixesGetCursorImage && x.XFree) {
                linux_x11::XFixesCursorImage* ci = x.XFixesGetCursorImage(dpy);
                if (!ci) {
                    cursorVis = false;
                } else {
                    bool anyOpaque = false;
                    size_t cnt = static_cast<size_t>(ci->width) * ci->height;
                    if (ci->pixels && cnt > 0) {
                        for (size_t i = 0; i < cnt; ++i) {
                            if ((ci->pixels[i] >> 24) != 0) { anyOpaque = true; break; }
                        }
                    }
                    cursorVis = anyOpaque;
                    x.XFree(ci);
                }
            }
            (void)onRoot;
            snap.systemCursorVisible = cursorVis;

            FrameOutput fo = ctrl.stepAndRender(snap, dt);
            if (fo.propReq.visible) propWin.present(ctrl.propCanvas(), fo.propReq.screenX, fo.propReq.screenY, fo.propReq.alpha);
            else propWin.hide();
            if (fo.charReq.visible) charWin.present(ctrl.charCanvas(), fo.charReq.screenX, fo.charReq.screenY, fo.charReq.alpha);
            else charWin.hide();
            x.XFlush(dpy);
            nextSleepSec = fo.nextIntervalSec;
        }

        std::this_thread::sleep_for(std::chrono::microseconds(
            static_cast<int64_t>(clampf(static_cast<float>(nextSleepSec), 0.005f, 0.066f) * 1e6)));
    }

    if (x.XUngrabKey) {
        unsigned int mods = linux_x11::kControlMask | linux_x11::kMod1Mask;
        if (keyP) x.XUngrabKey(dpy, keyP, mods, root);
        if (keyT) x.XUngrabKey(dpy, keyT, mods, root);
        if (keyV) x.XUngrabKey(dpy, keyV, mods, root);
        if (keyS) x.XUngrabKey(dpy, keyS, mods, root);
    }
    if (settingsGc) x.XFreeGC(dpy, settingsGc);
    if (settingsWin) x.XDestroyWindow(dpy, settingsWin);
    settingsPanel.shutdown();
    charWin.destroy();
    propWin.destroy();
    if (x.XFreeColormap) x.XFreeColormap(dpy, cmap);
    x.XCloseDisplay(dpy);
    x.unload();
    if (lockFd >= 0) close(lockFd);
    return 0;
}

} // namespace ac::platform
