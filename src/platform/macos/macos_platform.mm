#import <Cocoa/Cocoa.h>
#import <CoreGraphics/CoreGraphics.h>
#import <ImageIO/ImageIO.h>
#import <QuartzCore/QuartzCore.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <libproc.h>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>

#include "core/app_controller.h"
#include "core/canvas2d.h"
#include "core/cursor_sprites.h"
#include "core/math_utils.h"
#include "platform/platform.h"
#include "themes/register_themes.h"
#include "ui/settings_panel.h"

namespace ac::platform {

namespace {

double steadySeconds() {
    using namespace std::chrono;
    static const auto start = steady_clock::now();
    return duration<double>(steady_clock::now() - start).count();
}

bool enableBackgroundCursor() {
    void* handle = dlopen(nullptr, 0);
    auto getFn = reinterpret_cast<int32_t (*)()>(dlsym(handle, "CGSMainConnectionID"));
    auto setFn = reinterpret_cast<int32_t (*)(int32_t, int32_t, CFStringRef, CFTypeRef)>(
        dlsym(handle, "CGSSetConnectionProperty"));
    if (!getFn || !setFn) return false;
    int32_t cid = getFn();
    return setFn(cid, cid, CFSTR("SetsCursorInBackground"), kCFBooleanTrue) == 0;
}

bool isRemoteProcessName(const std::string& raw) {
    std::string s = raw;
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    static const char* kRemote[] = {
        "uuremote", "sunlogin", "rustdesk", "todesk", "teamviewer", "anydesk",
        "screensharing", "ardagent", "remoting_host", "parsecd", "splashtop", "jumpdesktopconnect"
    };
    for (const char* name : kRemote) {
        if (s.rfind(name, 0) == 0) return true;
    }
    return false;
}

NSImage* nsImageFromPbgra(const std::vector<uint8_t>& pbgra, int w, int h, NSSize logicalSize) {
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGDataProviderRef prov = CGDataProviderCreateWithData(nullptr, pbgra.data(), pbgra.size(), nullptr);
    CGBitmapInfo info = static_cast<CGBitmapInfo>(kCGBitmapByteOrder32Little | kCGImageAlphaPremultipliedFirst);
    CGImageRef cg = CGImageCreate(w, h, 8, 32, static_cast<size_t>(w) * 4, cs, info, prov, nullptr, false, kCGRenderingIntentDefault);
    NSImage* img = nil;
    if (cg) {
        img = [[NSImage alloc] initWithCGImage:cg size:logicalSize];
        CGImageRelease(cg);
    }
    if (prov) CGDataProviderRelease(prov);
    if (cs) CGColorSpaceRelease(cs);
    return img;
}

NSPanel* createOverlayPanel(NSInteger levelOffset) {
    NSPanel* panel = [[NSPanel alloc]
        initWithContentRect:NSMakeRect(0, 0, 1, 1)
                  styleMask:NSWindowStyleMaskBorderless | NSWindowStyleMaskNonactivatingPanel
                    backing:NSBackingStoreBuffered
                      defer:NO];
    panel.backgroundColor = [NSColor clearColor];
    panel.opaque = NO;
    panel.hasShadow = NO;
    panel.hidesOnDeactivate = NO;
    panel.ignoresMouseEvents = YES;
    panel.animationBehavior = NSWindowAnimationBehaviorNone;
    panel.collectionBehavior =
        NSWindowCollectionBehaviorCanJoinAllSpaces |
        NSWindowCollectionBehaviorFullScreenAuxiliary |
        NSWindowCollectionBehaviorStationary |
        NSWindowCollectionBehaviorIgnoresCycle;
    panel.level = CGWindowLevelForKey(kCGCursorWindowLevelKey) + levelOffset;
    panel.contentView.wantsLayer = YES;
    panel.contentView.layer.contentsGravity = kCAGravityResize;
    return panel;
}

void presentCanvasOnPanel(NSPanel* panel, const ac::Canvas2D& canvas, int topLeftX, int topLeftY,
                          uint8_t globalAlpha, CGFloat primaryHeight, CGFloat scaleFactor) {
    if (!panel || canvas.width() <= 0 || canvas.height() <= 0) return;
    CGFloat logicalW = canvas.width() / scaleFactor;
    CGFloat logicalH = canvas.height() / scaleFactor;
    CGFloat cocoaX = topLeftX;
    CGFloat cocoaY = primaryHeight - topLeftY - logicalH;

    NSData* copy = [NSData dataWithBytes:canvas.data() length:canvas.byteSize()];
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGDataProviderRef prov = CGDataProviderCreateWithCFData((__bridge CFDataRef)copy);
    CGBitmapInfo info = static_cast<CGBitmapInfo>(kCGBitmapByteOrder32Little | kCGImageAlphaPremultipliedFirst);
    CGImageRef cg = CGImageCreate(canvas.width(), canvas.height(), 8, 32,
                                  static_cast<size_t>(canvas.width()) * 4,
                                  cs, info, prov, nullptr, false, kCGRenderingIntentDefault);

    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    [panel setFrame:NSMakeRect(cocoaX, cocoaY, logicalW, logicalH) display:NO];
    panel.alphaValue = globalAlpha / 255.0;
    panel.contentView.layer.contents = (__bridge id)cg;
    [CATransaction commit];

    if (!panel.isVisible) [panel orderFrontRegardless];
    if (cg) CGImageRelease(cg);
    if (prov) CGDataProviderRelease(prov);
    if (cs) CGColorSpaceRelease(cs);
}

} // namespace

std::string platformKey() { return "macos"; }

std::string getEnvUtf8(const char* name) {
    const char* v = std::getenv(name);
    return v ? std::string(v) : std::string{};
}

std::filesystem::path executablePath() {
    uint32_t sz = 0;
    _NSGetExecutablePath(nullptr, &sz);
    std::string buf(sz, '\0');
    if (_NSGetExecutablePath(buf.data(), &sz) == 0) {
        return std::filesystem::path(buf.c_str());
    }
    return std::filesystem::current_path() / "AnimatedCursor";
}

std::filesystem::path executableDir() {
    return executablePath().parent_path();
}

std::filesystem::path updateStagingDir() {
    return executableDir() / "update";
}

StartupStatus queryStartupStatus() {
    StartupStatus st{};
    st.supported = true;
    st.method = "LaunchAgent";
    std::string home = getEnvUtf8("HOME");
    if (home.empty()) return st;
    std::filesystem::path plist = pathFromUtf8(home) / "Library" / "LaunchAgents" / "com.animatedcursor.agent.plist";
    std::error_code ec;
    st.enabled = std::filesystem::exists(plist, ec);
    st.target = pathToUtf8(plist);
    return st;
}

bool setStartupEnabled(bool enabled, std::string* errOut) {
    std::string home = getEnvUtf8("HOME");
    if (home.empty()) {
        if (errOut) *errOut = "HOME not set";
        return false;
    }
    std::filesystem::path dir = pathFromUtf8(home) / "Library" / "LaunchAgents";
    std::filesystem::path plist = dir / "com.animatedcursor.agent.plist";
    std::error_code ec;
    if (!enabled) {
        std::filesystem::remove(plist, ec);
        return true;
    }
    std::filesystem::create_directories(dir, ec);
    std::ofstream ofs(plist, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) {
        if (errOut) *errOut = "Cannot write LaunchAgent plist";
        return false;
    }
    std::string exe = pathToUtf8(executablePath());
    ofs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        << "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
        << "<plist version=\"1.0\"><dict>\n"
        << "<key>Label</key><string>com.animatedcursor.agent</string>\n"
        << "<key>ProgramArguments</key><array><string>" << exe << "</string></array>\n"
        << "<key>RunAtLoad</key><true/>\n"
        << "<key>KeepAlive</key><dict><key>SuccessfulExit</key><false/></dict>\n"
        << "<key>LimitLoadToSessionType</key><string>Aqua</string>\n"
        << "</dict></plist>\n";
    return ofs.good();
}

StagedUpdateInfo detectStagedUpdate() {
    StagedUpdateInfo info{};
    std::error_code ec;
    std::filesystem::path cur = executablePath();
    std::filesystem::path cand = updateStagingDir() / "AnimatedCursor";
    if (std::filesystem::exists(cand, ec) && std::filesystem::is_regular_file(cand, ec) &&
        !std::filesystem::equivalent(cand, cur, ec)) {
        info.available = true;
        info.stagedExe = cand;
        if (std::filesystem::is_directory(updateStagingDir() / "themes", ec)) info.stagedThemesDir = updateStagingDir() / "themes";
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
        for (int i = 0; i < 100 && kill(static_cast<pid_t>(parentPid), 0) == 0; ++i) usleep(50000);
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

std::filesystem::path defaultConfigPath() {
    std::string home = getEnvUtf8("HOME");
    if (!home.empty()) {
        return pathFromUtf8(home) / "Library" / "Application Support" / "AnimatedCursor" / "config.ini";
    }
    return std::filesystem::temp_directory_path() / "AnimatedCursor" / "config.ini";
}

std::vector<std::filesystem::path> themeSearchDirs() {
    std::vector<std::filesystem::path> dirs;
    std::string home = getEnvUtf8("HOME");
    if (!home.empty()) {
        dirs.push_back(pathFromUtf8(home) / "Library" / "Application Support" / "AnimatedCursor" / "themes");
    }
    auto exeD = executableDir();
    // Inside .app/Contents/MacOS -> ../Resources/themes
    dirs.push_back(exeD.parent_path() / "Resources" / "themes");
    dirs.push_back(exeD / "themes");
    std::error_code ec;
    dirs.push_back(std::filesystem::current_path(ec) / "themes");
    return dirs;
}

bool decodePngBytes(const uint8_t* data, size_t size, int& w, int& h, std::vector<uint8_t>& outPbgra) {
    if (!data || size < 8) return false;
    CFDataRef cf = CFDataCreateWithBytesNoCopy(kCFAllocatorDefault, data, static_cast<CFIndex>(size), kCFAllocatorNull);
    if (!cf) return false;
    CGImageSourceRef src = CGImageSourceCreateWithData(cf, nullptr);
    CFRelease(cf);
    if (!src) return false;
    CGImageRef cg = CGImageSourceCreateImageAtIndex(src, 0, nullptr);
    CFRelease(src);
    if (!cg) return false;

    w = static_cast<int>(CGImageGetWidth(cg));
    h = static_cast<int>(CGImageGetHeight(cg));
    if (w <= 0 || h <= 0) { CGImageRelease(cg); return false; }

    outPbgra.assign(static_cast<size_t>(w) * h * 4, 0);
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGBitmapInfo info = static_cast<CGBitmapInfo>(kCGBitmapByteOrder32Little | kCGImageAlphaPremultipliedFirst);
    CGContextRef ctx = CGBitmapContextCreate(outPbgra.data(), w, h, 8, static_cast<size_t>(w) * 4, cs, info);
    CGColorSpaceRelease(cs);
    if (!ctx) { CGImageRelease(cg); return false; }
    CGContextDrawImage(ctx, CGRectMake(0, 0, w, h), cg);
    CGContextRelease(ctx);
    CGImageRelease(cg);
    return true;
}

bool restoreSystemCursors() {
    CGDisplayShowCursor(CGMainDisplayID());
    return true;
}

} // namespace ac::platform

@interface ACAppDelegate : NSObject <NSApplicationDelegate> {
@public
    ac::AppController ctrl;
    ac::ui::SettingsPanel settingsPanel;
    NSWindow* settingsWin;
    NSStatusItem* statusItem;
    NSPanel* charPanel;
    NSPanel* propPanel;
    NSPanel* dotPanel;
    dispatch_source_t timer;
    id globalMon;
    id localMon;

    bool cursorHidden;
    bool bgSupported;
    bool remoteActive;
    double lastRemoteTime;
    bool awaitingLocalInput;

    ac::Vec2 lastPos;
    bool hasLastPos;
    ac::Vec2 smoothedVel;
    ac::Vec2 dragStart;
    bool dragging;
    bool pendingL, pendingR, pendingM, pendingDrop;
    int pendingWheelY, pendingWheelX;
    int clickCombo;
    double lastClickTime, lastMoveTime, dropTime;
    double lastTick, reportTime;
    int fpsFrames;
}
@end

@implementation ACAppDelegate

- (CGFloat)primaryScreenHeight {
    NSScreen* primary = NSScreen.screens.firstObject;
    return primary ? primary.frame.size.height : 1080.0;
}

- (void)releaseCursor {
    if (cursorHidden) {
        CGDisplayShowCursor(CGMainDisplayID());
        cursorHidden = false;
    }
    [dotPanel orderOut:nil];
}

- (void)updateStatusIcon {
    auto px = ac::Canvas2D::renderIconPixels(36, ctrl.activeMeta().accentColor);
    statusItem.button.image = ac::platform::nsImageFromPbgra(px, 36, 36, NSMakeSize(18, 18));
    statusItem.button.image.templateImage = NO;
}

- (void)rebuildMenu {
    NSMenu* m = [[NSMenu alloc] init];

    NSMenuItem* openCfg = [[NSMenuItem alloc] initWithTitle:@"打开设置面板..." action:@selector(openSettingsPanel) keyEquivalent:@","];
    openCfg.target = self;
    [m addItem:openCfg];
    [m addItem:[NSMenuItem separatorItem]];

    NSMenuItem* themeRoot = [[NSMenuItem alloc] initWithTitle:@"主题切换" action:nil keyEquivalent:@""];
    NSMenu* tSub = [[NSMenu alloc] init];
    const auto& entries = ctrl.registry().entries();
    for (size_t i = 0; i < entries.size(); ++i) {
        NSString* title = [NSString stringWithUTF8String:entries[i].meta.displayName.c_str()];
        NSMenuItem* item = [[NSMenuItem alloc] initWithTitle:title action:@selector(pickTheme:) keyEquivalent:@""];
        item.target = self;
        item.tag = static_cast<NSInteger>(i);
        item.state = (entries[i].meta.id == ctrl.activeMeta().id) ? NSControlStateValueOn : NSControlStateValueOff;
        [tSub addItem:item];
    }
    themeRoot.submenu = tSub;
    [m addItem:themeRoot];

    if (!ctrl.activeMeta().variants.empty()) {
        NSMenuItem* vRoot = [[NSMenuItem alloc] initWithTitle:@"外观 / 变体" action:nil keyEquivalent:@""];
        NSMenu* vSub = [[NSMenu alloc] init];
        for (size_t i = 0; i < ctrl.activeMeta().variants.size(); ++i) {
            NSString* title = [NSString stringWithUTF8String:ctrl.activeMeta().variants[i].name.c_str()];
            NSMenuItem* item = [[NSMenuItem alloc] initWithTitle:title action:@selector(pickVariant:) keyEquivalent:@""];
            item.target = self;
            item.tag = static_cast<NSInteger>(i);
            item.state = (static_cast<int>(i) == ctrl.config().variantIndex) ? NSControlStateValueOn : NSControlStateValueOff;
            [vSub addItem:item];
        }
        vRoot.submenu = vSub;
        [m addItem:vRoot];
    }

    NSMenuItem* sRoot = [[NSMenuItem alloc] initWithTitle:@"角色尺寸" action:nil keyEquivalent:@""];
    NSMenu* sSub = [[NSMenu alloc] init];
    struct { NSString* title; int pct; } sizes[] = {{@"小 (75%)", 75}, {@"中 (100%)", 100}, {@"大 (135%)", 135}};
    for (auto& s : sizes) {
        NSMenuItem* item = [[NSMenuItem alloc] initWithTitle:s.title action:@selector(pickSize:) keyEquivalent:@""];
        item.target = self;
        item.tag = s.pct;
        item.state = (std::abs(ctrl.config().sizeScale - s.pct / 100.0f) < 0.05f) ? NSControlStateValueOn : NSControlStateValueOff;
        [sSub addItem:item];
    }
    sRoot.submenu = sSub;
    [m addItem:sRoot];

    NSMenuItem* pRoot = [[NSMenuItem alloc] initWithTitle:@"系统指针模式" action:nil keyEquivalent:@""];
    NSMenu* pSub = [[NSMenu alloc] init];
    struct { NSString* title; int mode; } modes[] = {
        {@"主题光点指针 (推荐)", 0}, {@"迷你主题箭头", 1}, {@"始终保留系统指针 (远程兼容)", 2}
    };
    for (auto& pm : modes) {
        NSMenuItem* item = [[NSMenuItem alloc] initWithTitle:pm.title action:@selector(pickPointer:) keyEquivalent:@""];
        item.target = self;
        item.tag = pm.mode;
        item.state = (static_cast<int>(ctrl.config().pointerMode) == pm.mode) ? NSControlStateValueOn : NSControlStateValueOff;
        [pSub addItem:item];
    }
    pRoot.submenu = pSub;
    [m addItem:pRoot];

    NSMenuItem* fRoot = [[NSMenuItem alloc] initWithTitle:@"刷新率上限" action:nil keyEquivalent:@""];
    NSMenu* fSub = [[NSMenu alloc] init];
    for (int fps : {60, 120}) {
        NSString* title = fps == 60 ? @"60 FPS (节能)" : @"120 FPS (极致丝滑)";
        NSMenuItem* item = [[NSMenuItem alloc] initWithTitle:title action:@selector(pickFps:) keyEquivalent:@""];
        item.target = self;
        item.tag = fps;
        item.state = ((fps == 60 && ctrl.config().targetFps <= 60) || (fps == 120 && ctrl.config().targetFps > 60))
            ? NSControlStateValueOn : NSControlStateValueOff;
        [fSub addItem:item];
    }
    fRoot.submenu = fSub;
    [m addItem:fRoot];

    [m addItem:[NSMenuItem separatorItem]];
    if (ctrl.activeMeta().supportsCornerStripToggle) {
        NSMenuItem* strip = [[NSMenuItem alloc] initWithTitle:@"自动去除原光标角标" action:@selector(toggleStrip) keyEquivalent:@""];
        strip.target = self;
        strip.state = ctrl.config().stripCornerBadge ? NSControlStateValueOn : NSControlStateValueOff;
        [m addItem:strip];
    }
    NSMenuItem* reload = [[NSMenuItem alloc] initWithTitle:@"重新加载主题目录" action:@selector(reloadThemes) keyEquivalent:@""];
    reload.target = self;
    [m addItem:reload];

    NSMenuItem* startup = [[NSMenuItem alloc] initWithTitle:@"开机自启服务" action:@selector(toggleStartup) keyEquivalent:@""];
    startup.target = self;
    startup.state = ac::platform::queryStartupStatus().enabled ? NSControlStateValueOn : NSControlStateValueOff;
    [m addItem:startup];

    NSMenuItem* autoReload = [[NSMenuItem alloc] initWithTitle:@"自动热重载主题与配置" action:@selector(toggleHotReload) keyEquivalent:@""];
    autoReload.target = self;
    autoReload.state = ctrl.config().hotReload ? NSControlStateValueOn : NSControlStateValueOff;
    [m addItem:autoReload];

    ac::platform::StagedUpdateInfo upd = ac::platform::detectStagedUpdate();
    NSMenuItem* hotUpd = [[NSMenuItem alloc] initWithTitle:(upd.available ? @"发现新版 · 一键热更新" : @"热重启程序") action:@selector(doHotUpdate) keyEquivalent:@""];
    hotUpd.target = self;
    [m addItem:hotUpd];

    [m addItem:[NSMenuItem separatorItem]];
    NSMenuItem* pause = [[NSMenuItem alloc] initWithTitle:(ctrl.config().paused ? @"恢复动画光标" : @"暂停并恢复系统指针") action:@selector(togglePause) keyEquivalent:@""];
    pause.target = self;
    [m addItem:pause];

    NSMenuItem* quit = [[NSMenuItem alloc] initWithTitle:@"退出 AnimatedCursor" action:@selector(quitApp) keyEquivalent:@"q"];
    quit.target = self;
    [m addItem:quit];

    statusItem.menu = m;
}

- (void)pickTheme:(NSMenuItem*)sender {
    const auto& entries = ctrl.registry().entries();
    if (sender.tag >= 0 && static_cast<size_t>(sender.tag) < entries.size()) {
        ctrl.activateTheme(entries[sender.tag].meta.id, 0);
        [self updateStatusIcon];
        [self rebuildMenu];
    }
}
- (void)pickVariant:(NSMenuItem*)sender { ctrl.setVariant(static_cast<int>(sender.tag)); [self rebuildMenu]; }
- (void)pickSize:(NSMenuItem*)sender { ctrl.setScale(sender.tag / 100.0f); [self rebuildMenu]; }
- (void)pickPointer:(NSMenuItem*)sender {
    ctrl.setPointerMode(static_cast<ac::PointerMode>(sender.tag));
    if (ctrl.config().pointerMode == ac::PointerMode::KeepSystem) [self releaseCursor];
    [self rebuildMenu];
}
- (void)pickFps:(NSMenuItem*)sender { ctrl.setTargetFps(static_cast<int>(sender.tag)); [self rebuildMenu]; }
- (void)toggleStrip { ctrl.setStripCornerBadge(!ctrl.config().stripCornerBadge); [self rebuildMenu]; }
- (void)reloadThemes { ctrl.reloadThemes(); [self updateStatusIcon]; [self rebuildMenu]; }
- (void)toggleStartup { ac::platform::setStartupEnabled(!ac::platform::queryStartupStatus().enabled); [self rebuildMenu]; }
- (void)toggleHotReload { ctrl.setHotReloadEnabled(!ctrl.config().hotReload); [self rebuildMenu]; }
- (void)doHotUpdate {
    ac::platform::StagedUpdateInfo upd = ac::platform::detectStagedUpdate();
    if (ac::platform::launchHotUpdate(upd.available ? upd.stagedExe : ac::platform::executablePath(),
                                      upd.available ? upd.stagedThemesDir : std::filesystem::path{},
                                      settingsWin && settingsWin.isVisible)) {
        [NSApp terminate:nil];
    }
}
- (void)togglePause {
    ctrl.togglePause();
    if (ctrl.config().paused) {
        [self releaseCursor];
        [charPanel orderOut:nil];
        [propPanel orderOut:nil];
    }
    [self rebuildMenu];
}
- (void)openSettingsPanel {
    if (!settingsWin) {
        NSScreen* scr = [NSScreen mainScreen];
        NSRect vf = scr ? scr.visibleFrame : NSMakeRect(0, 0, 1920, 1040);
        CGFloat sf = scr ? scr.backingScaleFactor : 1.0;
        auto m = ac::ui::computeSettingsWindowMetrics(
            static_cast<int>(vf.size.width),
            static_cast<int>(vf.size.height),
            1.0f);
        settingsPanel.init(static_cast<int>(std::round(m.clientWidth * sf)),
                           static_cast<int>(std::round(m.clientHeight * sf)),
                           static_cast<float>(m.uiScale * sf));
        NSRect wr = NSMakeRect(
            vf.origin.x + (vf.size.width - m.clientWidth) * 0.5,
            vf.origin.y + (vf.size.height - m.clientHeight) * 0.5,
            m.clientWidth, m.clientHeight);
        settingsWin = [[NSWindow alloc]
            initWithContentRect:wr
                      styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable
                        backing:NSBackingStoreBuffered
                          defer:NO];
        settingsWin.title = @"AnimatedCursor 设置面板";
        settingsWin.releasedWhenClosed = NO;
        settingsWin.contentView.wantsLayer = YES;
        settingsWin.contentView.layer.contentsGravity = kCAGravityResize;
    }
    [settingsWin makeKeyAndOrderFront:nil];
    [NSApp activateIgnoringOtherApps:YES];
}

- (void)quitApp { [NSApp terminate:nil]; }

- (void)handleEvent:(NSEvent*)e {
    CGEventRef cg = e.CGEvent;
    if (cg) {
        pid_t pid = static_cast<pid_t>(CGEventGetIntegerValueField(cg, kCGEventSourceUnixProcessID));
        if (pid > 0) {
            char buf[1024]{};
            if (proc_name(pid, buf, sizeof(buf)) > 0 && ac::platform::isRemoteProcessName(buf)) {
                remoteActive = true;
                lastRemoteTime = ac::platform::steadySeconds();
                awaitingLocalInput = false;
                [self releaseCursor];
            }
        } else if (e.type == NSEventTypeMouseMoved || e.type == NSEventTypeLeftMouseDragged) {
            awaitingLocalInput = false;
            if (remoteActive && ac::platform::steadySeconds() - lastRemoteTime > 0.5) remoteActive = false;
        }
    }
    if (settingsWin && settingsWin.isVisible) {
        CGFloat sf = settingsWin.backingScaleFactor > 0.0 ? settingsWin.backingScaleFactor : 1.0;
        NSPoint wp = settingsWin.mouseLocationOutsideOfEventStream;
        NSRect cb = settingsWin.contentView.bounds;
        settingsPanel.onMouseMove(static_cast<float>(wp.x * sf), static_cast<float>((cb.size.height - wp.y) * sf));
        settingsPanel.onMouseButton(0, (NSEvent.pressedMouseButtons & 1) != 0);
    }

    if (ctrl.config().paused) return;
    double now = ac::platform::steadySeconds();
    switch (e.type) {
    case NSEventTypeLeftMouseDown:
        pendingL = true;
        clickCombo = (now - lastClickTime < 0.45) ? (clickCombo + 1) : 1;
        lastClickTime = now;
        lastMoveTime = now;
        break;
    case NSEventTypeRightMouseDown: pendingR = true; lastMoveTime = now; break;
    case NSEventTypeOtherMouseDown: pendingM = true; lastMoveTime = now; break;
    case NSEventTypeScrollWheel:
        pendingWheelY += static_cast<int>(std::lround(e.scrollingDeltaY * 10.0));
        pendingWheelX += static_cast<int>(std::lround(-e.scrollingDeltaX * 10.0));
        lastMoveTime = now;
        break;
    default: break;
    }
}

- (void)tick {
    double now = ac::platform::steadySeconds();
    double dt = ac::clampf(static_cast<float>(now - lastTick), 0.001f, 0.1f);
    lastTick = now;

    if (settingsWin && settingsWin.isVisible) {
        CGFloat sf = settingsWin.backingScaleFactor > 0.0 ? settingsWin.backingScaleFactor : 1.0;
        NSPoint wp = settingsWin.mouseLocationOutsideOfEventStream;
        NSRect cb = settingsWin.contentView.bounds;
        settingsPanel.onMouseMove(static_cast<float>(wp.x * sf), static_cast<float>((cb.size.height - wp.y) * sf));
        settingsPanel.onMouseButton(0, (NSEvent.pressedMouseButtons & 1) != 0);
        auto uFlags = settingsPanel.renderFrame(ctrl, dt);
        if (uFlags.closeRequested) [settingsWin orderOut:nil];
        if (uFlags.themeChanged || uFlags.reloadedThemes) { [self updateStatusIcon]; [self rebuildMenu]; }
        if (uFlags.pointerModeChanged && ctrl.config().pointerMode == ac::PointerMode::KeepSystem) [self releaseCursor];
        const auto& uc = settingsPanel.canvas();
        NSData* copy = [NSData dataWithBytes:uc.data() length:uc.byteSize()];
        CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
        CGDataProviderRef prov = CGDataProviderCreateWithCFData((__bridge CFDataRef)copy);
        CGBitmapInfo info = static_cast<CGBitmapInfo>(kCGBitmapByteOrder32Little | kCGImageAlphaPremultipliedFirst);
        CGImageRef cg = CGImageCreate(uc.width(), uc.height(), 8, 32, static_cast<size_t>(uc.width()) * 4, cs, info, prov, nullptr, false, kCGRenderingIntentDefault);
        [CATransaction begin];
        [CATransaction setDisableActions:YES];
        settingsWin.contentView.layer.contents = (__bridge id)cg;
        [CATransaction commit];
        if (cg) CGImageRelease(cg);
        if (prov) CGDataProviderRelease(prov);
        if (cs) CGColorSpaceRelease(cs);
    }

    if (ctrl.config().paused) return;

    CGFloat ph = [self primaryScreenHeight];
    NSPoint ml = NSEvent.mouseLocation;
    ac::Vec2 cur{static_cast<float>(ml.x), static_cast<float>(ph - ml.y)};

    if (!hasLastPos) { lastPos = cur; hasLastPos = true; lastMoveTime = now; }
    ac::Vec2 delta = cur - lastPos;
    lastPos = cur;
    smoothedVel = ac::lerp2(smoothedVel, delta / static_cast<float>(dt), ac::expSmoothing(18.0f, dt));
    if (std::abs(delta.x) > 0.1f || std::abs(delta.y) > 0.1f) lastMoveTime = now;

    bool leftNow = (NSEvent.pressedMouseButtons & 1) != 0;
    if (leftNow && !dragging) {
        if (ac::length2(dragStart) < 0.1f) dragStart = cur;
        if (ac::length2(cur - dragStart) >= 3.0f) dragging = true;
    } else if (!leftNow) {
        if (dragging) { dragging = false; pendingDrop = true; dropTime = now; }
        dragStart = {};
    }

    ac::RectI monRect{0, 0, 1920, 1080};
    CGFloat sf = 1.0;
    for (NSScreen* scr in NSScreen.screens) {
        if (NSPointInRect(ml, scr.frame)) {
            monRect = {
                static_cast<int>(scr.frame.origin.x),
                static_cast<int>(ph - NSMaxY(scr.frame)),
                static_cast<int>(NSMaxX(scr.frame)),
                static_cast<int>(ph - NSMinY(scr.frame))
            };
            sf = scr.backingScaleFactor;
            break;
        }
    }

    ac::InputSnapshot snap{};
    snap.cursorPos = cur; snap.delta = delta; snap.velocity = smoothedVel; snap.speed = ac::length2(smoothedVel);
    snap.monitorRect = monRect; snap.dpiScale = static_cast<float>(sf); snap.time = now;
    snap.quietSeconds = std::max(0.0, now - lastMoveTime);
    snap.leftHeld = leftNow; snap.dragging = dragging; snap.dragStartPos = dragStart;
    snap.dragReleasedJustNow = pendingDrop; snap.dragReleaseTime = dropTime;
    snap.leftClicked = pendingL; snap.rightClicked = pendingR; snap.middleClicked = pendingM;
    snap.clickCombo = clickCombo;
    snap.wheelDelta = pendingWheelY;
    snap.wheelDeltaY = pendingWheelY;
    snap.wheelDeltaX = pendingWheelX;
    // Note: CoreGraphics CGCursorIsVisible() reflects our own CGDisplayHideCursor call when active;
    // external cursor hiding is detected in KeepSystem mode.
    snap.systemCursorVisible = cursorHidden ? true : (CGCursorIsVisible() != 0);
    pendingL = pendingR = pendingM = pendingDrop = false;
    pendingWheelY = pendingWheelX = 0;

    ac::FrameOutput fo = ctrl.stepAndRender(snap, dt);
    if (fo.propReq.visible) ac::platform::presentCanvasOnPanel(propPanel, ctrl.propCanvas(), fo.propReq.screenX, fo.propReq.screenY, fo.propReq.alpha, ph, sf);
    else [propPanel orderOut:nil];
    if (fo.charReq.visible) ac::platform::presentCanvasOnPanel(charPanel, ctrl.charCanvas(), fo.charReq.screenX, fo.charReq.screenY, fo.charReq.alpha, ph, sf);
    else [charPanel orderOut:nil];

    bool shouldKeepSystem = (ctrl.config().pointerMode == ac::PointerMode::KeepSystem) || remoteActive || awaitingLocalInput || !bgSupported;
    if (!shouldKeepSystem) {
        if (!cursorHidden) { cursorHidden = (CGDisplayHideCursor(CGMainDisplayID()) == kCGErrorSuccess); }
        if (!snap.systemCursorVisible) {
            [dotPanel orderOut:nil];
        } else {
            int dotSz = ac::computeRecommendedCursorSize(
                static_cast<int>(std::round((monRect.right - monRect.left) * sf)),
                static_cast<int>(std::round((monRect.bottom - monRect.top) * sf)),
                static_cast<float>(sf), 0, ctrl.config().pointerScale);
            ac::CursorSprite spr = ac::renderSemanticCursorSprite(
                ac::SystemCursorSlot::Normal, ctrl.config().pointerMode, dotSz, ctrl.activeMeta().accentColor);
            ac::Canvas2D dotCanvas(dotSz, dotSz);
            std::memcpy(dotCanvas.data(), spr.pbgra.data(), spr.pbgra.size());
            ac::platform::presentCanvasOnPanel(dotPanel, dotCanvas,
                                               static_cast<int>(std::round(cur.x - spr.hotX / sf)),
                                               static_cast<int>(std::round(cur.y - spr.hotY / sf)),
                                               255, ph, sf);
        }
    } else {
        [self releaseCursor];
    }

    ++fpsFrames;
    if (now - reportTime >= 2.0) {
        double fps = fpsFrames / (now - reportTime);
        fpsFrames = 0; reportTime = now;
        NSString* tip = [NSString stringWithFormat:@"AnimatedCursor · %s · %.0f FPS",
                         ctrl.activeMeta().displayName.c_str(), fps];
        statusItem.button.toolTip = tip;
    }
}

- (void)applicationDidFinishLaunching:(NSNotification*)note {
    (void)note;
    bgSupported = ac::platform::enableBackgroundCursor();
    awaitingLocalInput = true;
    lastTick = reportTime = lastMoveTime = ac::platform::steadySeconds();

    statusItem = [NSStatusBar.systemStatusBar statusItemWithLength:NSStatusItemSquareLength];
    [self updateStatusIcon];
    [self rebuildMenu];

    charPanel = ac::platform::createOverlayPanel(-1);
    propPanel = ac::platform::createOverlayPanel(-1);
    dotPanel = ac::platform::createOverlayPanel(0);

    NSEventMask mask = NSEventMaskMouseMoved | NSEventMaskLeftMouseDown | NSEventMaskLeftMouseDragged |
                       NSEventMaskLeftMouseUp | NSEventMaskRightMouseDown | NSEventMaskOtherMouseDown |
                       NSEventMaskScrollWheel;
    globalMon = [NSEvent addGlobalMonitorForEventsMatchingMask:mask handler:^(NSEvent* e) { [self handleEvent:e]; }];
    localMon = [NSEvent addLocalMonitorForEventsMatchingMask:mask handler:^NSEvent*(NSEvent* e) { [self handleEvent:e]; return e; }];

    timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_main_queue());
    dispatch_source_set_timer(timer, DISPATCH_TIME_NOW, NSEC_PER_SEC / 120, NSEC_PER_MSEC * 2);
    dispatch_source_set_event_handler(timer, ^{ [self tick]; });
    dispatch_resume(timer);
}

- (void)applicationWillTerminate:(NSNotification*)note {
    (void)note;
    if (timer) { dispatch_source_cancel(timer); timer = nil; }
    if (globalMon) { [NSEvent removeMonitor:globalMon]; globalMon = nil; }
    if (localMon) { [NSEvent removeMonitor:localMon]; localMon = nil; }
    settingsPanel.shutdown();
    [self releaseCursor];
}

@end

namespace ac::platform {

int runPlatformApp(const LaunchOptions& opts, int, char**) {
    if (opts.applyUpdate) {
        return runApplyUpdateWorker(opts.updateParentPid,
                                    pathFromUtf8(opts.updateTargetExe),
                                    pathFromUtf8(opts.updateStagedExe),
                                    pathFromUtf8(opts.updateStagedThemes),
                                    opts.updateRelaunchSettings);
    }
    if (opts.restore) return restoreSystemCursors() ? 0 : 1;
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

    ControllerOptions cOpts{};
    cOpts.themeOverride = opts.themeOverride;
    cOpts.variantOverride = opts.variantOverride;
    cOpts.sizeOverride = opts.sizeOverride;
    cOpts.fpsOverride = opts.fpsOverride;
    cOpts.pointerModeOverride = opts.pointerModeOverride;
    cOpts.configPath = (opts.benchmark || opts.selfTest || opts.listThemes) ? std::filesystem::path{} : defaultConfigPath();
    cOpts.watchThemeDirs = (opts.benchmark || opts.selfTest || opts.listThemes) ? std::vector<std::filesystem::path>{} : themeSearchDirs();
    cOpts.pngDecoder = decodePngBytes;
    cOpts.registerThemesFn = registerAllThemes;

    // Headless modes never instantiate NSApplication so CI runners work cleanly!
    if (opts.selfTest || opts.benchmark || opts.listThemes) {
        AppController ctrl;
        if (!ctrl.init(cOpts)) return 1;
        if (opts.listThemes) { ctrl.printThemes(); return 0; }
        if (opts.selfTest) return ctrl.runSelfTest();
        return ctrl.runBenchmark(opts.themeOverride);
    }

    @autoreleasepool {
        NSApplication* app = NSApplication.sharedApplication;
        app.activationPolicy = NSApplicationActivationPolicyAccessory;
        ACAppDelegate* del = [[ACAppDelegate alloc] init];
        if (!del->ctrl.init(cOpts)) return 1;
        app.delegate = del;
        if (opts.openSettings) {
            dispatch_async(dispatch_get_main_queue(), ^{ [del openSettingsPanel]; });
        }
        [app run];
    }
    return 0;
}

} // namespace ac::platform
