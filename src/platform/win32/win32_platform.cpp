#include "platform/platform.h"

#include "core/app_controller.h"
#include "core/math_utils.h"
#include "themes/register_themes.h"
#include "win32_cursor_guard.h"
#include "win32_overlay.h"
#include "win32_settings_window.h"

#include <windows.h>
#include <shellapi.h>
#include <shellscalingapi.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <chrono>
#include <cmath>
#include <cstdio>

namespace ac::platform {

namespace {

std::wstring utf8ToWideLocal(std::string_view utf8) {
    if (utf8.empty()) return {};
    int needed = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring res(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), res.data(), needed);
    return res;
}

std::string wideToUtf8Local(std::wstring_view wide) {
    if (wide.empty()) return {};
    int needed = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string res(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), res.data(), needed, nullptr, nullptr);
    return res;
}

double steadySeconds() {
    using namespace std::chrono;
    static const auto start = steady_clock::now();
    return duration<double>(steady_clock::now() - start).count();
}

constexpr UINT kTrayMsg = WM_APP + 10;
constexpr int kHotkeyPause = 1001;
constexpr int kHotkeySettings = 1002;
constexpr const wchar_t* kHostClass = L"AnimatedCursor.Win32Host";
constexpr UINT kCmdOpenSettings = 900;
constexpr UINT kCmdThemeBase = 1000;
constexpr UINT kCmdVariantBase = 2000;
constexpr UINT kCmdSizeSmall = 3001;
constexpr UINT kCmdSizeMedium = 3002;
constexpr UINT kCmdSizeLarge = 3003;
constexpr UINT kCmdPtrDot = 3101;
constexpr UINT kCmdPtrArrow = 3102;
constexpr UINT kCmdPtrSystem = 3103;
constexpr UINT kCmdFps60 = 3201;
constexpr UINT kCmdFps120 = 3202;
constexpr UINT kCmdStripBadge = 3301;
constexpr UINT kCmdReload = 3302;
constexpr UINT kCmdPause = 3303;
constexpr UINT kCmdExit = 3304;

struct Win32InputState {
    HMONITOR monitor = nullptr;
    RectI monRect{0, 0, 1920, 1080};
    float dpiScale = 1.0f;
    Vec2 lastPos{};
    bool hasLastPos = false;
    Vec2 smoothedVel{};
    double lastMoveTime = 0.0;
    bool leftHeld = false;
    bool dragging = false;
    Vec2 dragStart{};
    bool pendingDrop = false;
    double dropTime = -10.0;
    bool pendingL = false, pendingR = false, pendingM = false;
    int pendingWheel = 0;
    int clickCombo = 0;
    double lastClickTime = -10.0;
    int shakeDir = 0, shakeTurns = 0;
    double lastTurnTime = -10.0, lastShakeTime = -10.0;
    bool pendingShake = false;

    void reset() {
        leftHeld = dragging = pendingDrop = pendingL = pendingR = pendingM = pendingShake = false;
        pendingWheel = 0;
    }

    void handleRaw(HRAWINPUT h, double nowSec, bool& dirty) {
        RAWINPUT ri{};
        UINT len = sizeof(ri);
        if (GetRawInputData(h, RID_INPUT, &ri, &len, sizeof(RAWINPUTHEADER)) == static_cast<UINT>(-1)) return;
        if (ri.header.dwType != RIM_TYPEMOUSE) return;
        const auto& m = ri.data.mouse;
        USHORT f = m.usButtonFlags;
        if (!f && !m.lLastX && !m.lLastY) return;
        dirty = true;
        if (f & RI_MOUSE_LEFT_BUTTON_DOWN) {
            POINT p{}; GetCursorPos(&p);
            dragStart = {static_cast<float>(p.x), static_cast<float>(p.y)};
            leftHeld = true;
            pendingL = true;
            clickCombo = (nowSec - lastClickTime < 0.45) ? (clickCombo + 1) : 1;
            lastClickTime = nowSec;
            lastMoveTime = nowSec;
        }
        if (f & RI_MOUSE_LEFT_BUTTON_UP) {
            if (dragging) { dragging = false; pendingDrop = true; dropTime = nowSec; }
            leftHeld = false;
            lastMoveTime = nowSec;
        }
        if (f & RI_MOUSE_RIGHT_BUTTON_DOWN) { pendingR = true; lastMoveTime = nowSec; }
        if (f & RI_MOUSE_MIDDLE_BUTTON_DOWN) { pendingM = true; lastMoveTime = nowSec; }
        if (f & RI_MOUSE_WHEEL) { pendingWheel += static_cast<SHORT>(m.usButtonData); lastMoveTime = nowSec; }
    }

    InputSnapshot snapshot(double nowSec, double dt, const win32::Win32CursorGuard& guard, bool& outMonChanged) {
        outMonChanged = false;
        POINT pt{}; GetCursorPos(&pt);
        HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
        if (mon != monitor) {
            monitor = mon;
            outMonChanged = true;
            MONITORINFO mi{}; mi.cbSize = sizeof(mi);
            if (GetMonitorInfoW(mon, &mi)) {
                monRect = {mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right, mi.rcMonitor.bottom};
            }
            UINT dx = 96, dy = 96;
            dpiScale = SUCCEEDED(GetDpiForMonitor(mon, MDT_EFFECTIVE_DPI, &dx, &dy)) ? (dx / 96.0f) : 1.0f;
        }

        Vec2 cur{static_cast<float>(pt.x), static_cast<float>(pt.y)};
        if (!hasLastPos) { lastPos = cur; hasLastPos = true; lastMoveTime = nowSec; }
        Vec2 delta = cur - lastPos;
        lastPos = cur;
        float fdt = clampf(static_cast<float>(dt), 0.001f, 0.1f);
        smoothedVel = lerp2(smoothedVel, delta / fdt, expSmoothing(18.0f, dt));

        if (std::abs(delta.x) > 0.1f || std::abs(delta.y) > 0.1f) {
            lastMoveTime = nowSec;
            if (!dragging && std::abs(delta.x) > 6.0f * dpiScale) {
                int dir = delta.x > 0 ? 1 : -1;
                if (dir != shakeDir) {
                    shakeTurns = (nowSec - lastTurnTime < 0.22) ? (shakeTurns + 1) : 1;
                    shakeDir = dir;
                    lastTurnTime = nowSec;
                    if (shakeTurns >= 5 && nowSec - lastShakeTime > 1.8) {
                        pendingShake = true; lastShakeTime = nowSec; shakeTurns = 0;
                    }
                }
            }
        }
        if (leftHeld && !(GetAsyncKeyState(VK_LBUTTON) & 0x8000)) {
            leftHeld = false;
            if (dragging) { dragging = false; pendingDrop = true; dropTime = nowSec; }
        }
        if (leftHeld && !dragging && length2(cur - dragStart) >= 4.0f * dpiScale) {
            dragging = true;
            lastMoveTime = nowSec;
        }

        InputSnapshot s{};
        s.cursorPos = cur; s.delta = delta; s.velocity = smoothedVel; s.speed = length2(smoothedVel);
        s.monitorRect = monRect; s.dpiScale = dpiScale; s.time = nowSec;
        s.quietSeconds = std::max(0.0, nowSec - lastMoveTime);
        s.leftHeld = leftHeld; s.dragging = dragging; s.dragStartPos = dragStart;
        s.dragReleasedJustNow = pendingDrop; s.dragReleaseTime = dropTime;
        s.leftClicked = pendingL; s.rightClicked = pendingR; s.middleClicked = pendingM;
        s.clickCombo = clickCombo; s.wheelDelta = pendingWheel; s.shakeTriggered = pendingShake;
        s.semanticCursor = guard.detectSemanticCursor();

        pendingDrop = pendingL = pendingR = pendingM = pendingShake = false;
        pendingWheel = 0;
        return s;
    }
};

struct Win32App {
    AppController ctrl;
    win32::Win32Overlay charOverlay;
    win32::Win32Overlay propOverlay;
    win32::Win32CursorGuard guard;
    win32::Win32SettingsWindow settingsWin;
    Win32InputState input;
    HWND hwnd = nullptr;
    HANDLE timer = nullptr;
    NOTIFYICONDATAW tray{};
    HICON trayIcon = nullptr;
    UINT taskbarMsg = RegisterWindowMessageW(L"TaskbarCreated");
    bool dirty = true;
    bool quit = false;
    double lastTopmost = 0.0;

    void refreshIconAndTip(double fps = 0.0) {
        HICON ico = win32::Win32CursorGuard::createThemedTrayIcon(ctrl.activeMeta().accentColor);
        if (ico) {
            if (trayIcon) DestroyIcon(trayIcon);
            trayIcon = ico;
            tray.hIcon = trayIcon;
        }
        std::wstring name = utf8ToWideLocal(ctrl.activeMeta().displayName);
        if (ctrl.config().paused) swprintf_s(tray.szTip, L"AnimatedCursor · %s · 已暂停", name.c_str());
        else if (fps > 0.1) swprintf_s(tray.szTip, L"AnimatedCursor · %s · %.0f FPS", name.c_str(), fps);
        else swprintf_s(tray.szTip, L"AnimatedCursor · %s", name.c_str());
        tray.szTip[ARRAYSIZE(tray.szTip) - 1] = L'\0';
        if (tray.hWnd) Shell_NotifyIconW(NIM_MODIFY, &tray);
    }

    void togglePause() {
        ctrl.togglePause();
        input.reset();
        if (ctrl.config().paused) {
            guard.restore();
            charOverlay.hide();
            propOverlay.hide();
            if (timer) CancelWaitableTimer(timer);
        } else {
            guard.applyPointerMode(ctrl.config().pointerMode, false);
            dirty = true;
        }
        refreshIconAndTip();
    }

    void showMenu() {
        HMENU menu = CreatePopupMenu();
        auto add = [&](HMENU m, UINT id, const std::wstring& s, bool chk = false) {
            AppendMenuW(m, MF_STRING | (chk ? MF_CHECKED : 0), id, s.c_str());
        };
        add(menu, kCmdOpenSettings, L"打开设置面板 (ImGui)...");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        const auto& entries = ctrl.registry().entries();
        HMENU tSub = CreatePopupMenu();
        for (size_t i = 0; i < entries.size(); ++i) {
            add(tSub, static_cast<UINT>(kCmdThemeBase + i), utf8ToWideLocal(entries[i].meta.displayName),
                entries[i].meta.id == ctrl.activeMeta().id);
        }
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(tSub), L"主题切换");

        if (!ctrl.activeMeta().variants.empty()) {
            HMENU vSub = CreatePopupMenu();
            for (size_t i = 0; i < ctrl.activeMeta().variants.size(); ++i) {
                add(vSub, static_cast<UINT>(kCmdVariantBase + i), utf8ToWideLocal(ctrl.activeMeta().variants[i].name),
                    static_cast<int>(i) == ctrl.config().variantIndex);
            }
            AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(vSub), L"外观 / 变体");
        }
        HMENU sSub = CreatePopupMenu();
        add(sSub, kCmdSizeSmall, L"小 (75%)", std::abs(ctrl.config().sizeScale - 0.75f) < 0.05f);
        add(sSub, kCmdSizeMedium, L"中 (100%)", std::abs(ctrl.config().sizeScale - 1.0f) < 0.05f);
        add(sSub, kCmdSizeLarge, L"大 (135%)", std::abs(ctrl.config().sizeScale - 1.35f) < 0.05f);
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(sSub), L"角色尺寸");

        HMENU pSub = CreatePopupMenu();
        add(pSub, kCmdPtrDot, L"主题光点指针 (推荐)", ctrl.config().pointerMode == PointerMode::AccentDot);
        add(pSub, kCmdPtrArrow, L"迷你主题箭头", ctrl.config().pointerMode == PointerMode::MiniArrow);
        add(pSub, kCmdPtrSystem, L"始终保留系统指针 (远程桌面兼容)", ctrl.config().pointerMode == PointerMode::KeepSystem);
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(pSub), L"系统指针模式");

        HMENU fSub = CreatePopupMenu();
        add(fSub, kCmdFps60, L"60 FPS (节能)", ctrl.config().targetFps <= 60);
        add(fSub, kCmdFps120, L"120 FPS (极致丝滑)", ctrl.config().targetFps > 60);
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(fSub), L"刷新率上限");

        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        if (ctrl.activeMeta().supportsCornerStripToggle) {
            add(menu, kCmdStripBadge, L"自动去除原光标角标", ctrl.config().stripCornerBadge);
        }
        add(menu, kCmdReload, L"重新加载主题目录");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        add(menu, kCmdPause, ctrl.config().paused ? L"恢复动画光标 (Ctrl+Alt+P)" : L"暂停并恢复系统指针 (Ctrl+Alt+P)");
        add(menu, kCmdExit, L"退出");

        POINT p{}; GetCursorPos(&p);
        SetForegroundWindow(hwnd);
        UINT cmd = static_cast<UINT>(TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, p.x, p.y, 0, hwnd, nullptr));
        DestroyMenu(menu);
        PostMessageW(hwnd, WM_NULL, 0, 0);

        if (cmd == kCmdOpenSettings) {
            settingsWin.show();
        } else if (cmd >= kCmdThemeBase && cmd < kCmdThemeBase + entries.size()) {
            ctrl.activateTheme(entries[cmd - kCmdThemeBase].meta.id, 0);
            guard.setAccentColor(ctrl.activeMeta().accentColor);
            if (!ctrl.config().paused) guard.applyPointerMode(ctrl.config().pointerMode, false);
            input.monitor = nullptr;
            refreshIconAndTip();
            dirty = true;
        } else if (cmd >= kCmdVariantBase && cmd < kCmdVariantBase + ctrl.activeMeta().variants.size()) {
            ctrl.setVariant(static_cast<int>(cmd - kCmdVariantBase));
            dirty = true;
        } else if (cmd == kCmdSizeSmall || cmd == kCmdSizeMedium || cmd == kCmdSizeLarge) {
            ctrl.setScale(cmd == kCmdSizeSmall ? 0.75f : cmd == kCmdSizeLarge ? 1.35f : 1.0f);
            dirty = true;
        } else if (cmd == kCmdPtrDot || cmd == kCmdPtrArrow || cmd == kCmdPtrSystem) {
            ctrl.setPointerMode(cmd == kCmdPtrDot ? PointerMode::AccentDot : cmd == kCmdPtrArrow ? PointerMode::MiniArrow : PointerMode::KeepSystem);
            if (!ctrl.config().paused) guard.applyPointerMode(ctrl.config().pointerMode, false);
            dirty = true;
        } else if (cmd == kCmdFps60 || cmd == kCmdFps120) {
            ctrl.setTargetFps(cmd == kCmdFps60 ? 60 : 120);
            dirty = true;
        } else if (cmd == kCmdStripBadge) {
            ctrl.setStripCornerBadge(!ctrl.config().stripCornerBadge);
            dirty = true;
        } else if (cmd == kCmdReload) {
            ctrl.reloadThemes();
            guard.setAccentColor(ctrl.activeMeta().accentColor);
            refreshIconAndTip();
            dirty = true;
        } else if (cmd == kCmdPause) {
            togglePause();
        } else if (cmd == kCmdExit) {
            quit = true;
        }
    }

    static LRESULT CALLBACK wndProc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
        Win32App* self = nullptr;
        if (msg == WM_NCCREATE) {
            self = reinterpret_cast<Win32App*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
            SetWindowLongPtrW(w, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        } else {
            self = reinterpret_cast<Win32App*>(GetWindowLongPtrW(w, GWLP_USERDATA));
        }
        if (self && w == self->hwnd) {
            if (msg == WM_INPUT && !self->ctrl.config().paused) {
                self->input.handleRaw(reinterpret_cast<HRAWINPUT>(lp), steadySeconds(), self->dirty);
                return 0;
            }
            if (msg == WM_HOTKEY && wp == kHotkeyPause) { self->togglePause(); return 0; }
            if (msg == WM_HOTKEY && wp == kHotkeySettings) { self->settingsWin.toggle(); return 0; }
            if (msg == kTrayMsg) {
                if (lp == WM_RBUTTONUP) self->showMenu();
                else if (lp == WM_LBUTTONUP) self->settingsWin.show();
                else if (lp == WM_LBUTTONDBLCLK) self->togglePause();
                return 0;
            }
            if (msg == WM_DISPLAYCHANGE || msg == WM_DPICHANGED) { self->input.monitor = nullptr; self->dirty = true; return 0; }
            if (msg == self->taskbarMsg) { Shell_NotifyIconW(NIM_ADD, &self->tray); return 0; }
            if (msg == WM_CLOSE || msg == WM_ENDSESSION || msg == WM_QUERYENDSESSION) {
                self->guard.restore();
                self->quit = true;
                return (msg == WM_QUERYENDSESSION) ? TRUE : 0;
            }
        }
        return DefWindowProcW(w, msg, wp, lp);
    }

    ~Win32App() {
        guard.restore();
        if (hwnd) {
            UnregisterHotKey(hwnd, kHotkeyPause);
            UnregisterHotKey(hwnd, kHotkeySettings);
        }
        if (tray.hWnd) Shell_NotifyIconW(NIM_DELETE, &tray);
        if (trayIcon) DestroyIcon(trayIcon);
        if (timer) CloseHandle(timer);
        if (hwnd) DestroyWindow(hwnd);
    }
};

} // namespace

std::string platformKey() { return "windows"; }

std::filesystem::path executableDir() {
    wchar_t buf[MAX_PATH]{};
    DWORD len = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (len > 0 && len < MAX_PATH) return std::filesystem::path(buf).parent_path();
    return std::filesystem::current_path();
}

std::string getEnvUtf8(const char* name) {
    std::wstring wname = utf8ToWideLocal(name);
    DWORD needed = GetEnvironmentVariableW(wname.c_str(), nullptr, 0);
    if (needed == 0) return {};
    std::wstring buf(needed, L'\0');
    DWORD got = GetEnvironmentVariableW(wname.c_str(), buf.data(), needed);
    if (got == 0) return {};
    buf.resize(got);
    return wideToUtf8Local(buf);
}

std::filesystem::path defaultConfigPath() {
    std::string local = getEnvUtf8("LOCALAPPDATA");
    std::filesystem::path base = local.empty() ? std::filesystem::temp_directory_path() : pathFromUtf8(local);
    return base / "AnimatedCursor" / "config.ini";
}

std::vector<std::filesystem::path> themeSearchDirs() {
    std::vector<std::filesystem::path> dirs;
    std::string local = getEnvUtf8("LOCALAPPDATA");
    if (!local.empty()) dirs.push_back(pathFromUtf8(local) / "AnimatedCursor" / "themes");
    auto exeD = executableDir();
    dirs.push_back(exeD / "themes");
    dirs.push_back(exeD.parent_path() / "themes");
    std::error_code ec;
    dirs.push_back(std::filesystem::current_path(ec) / "themes");
    return dirs;
}

bool decodePngBytes(const uint8_t* data, size_t size, int& w, int& h, std::vector<uint8_t>& outPbgra) {
    if (!data || size < 8) return false;
    Microsoft::WRL::ComPtr<IWICImagingFactory> wic;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)))) return false;
    Microsoft::WRL::ComPtr<IWICStream> stream;
    if (FAILED(wic->CreateStream(&stream))) return false;
    if (FAILED(stream->InitializeFromMemory(const_cast<BYTE*>(data), static_cast<DWORD>(size)))) return false;
    Microsoft::WRL::ComPtr<IWICBitmapDecoder> dec;
    if (FAILED(wic->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &dec))) return false;
    Microsoft::WRL::ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(dec->GetFrame(0, &frame))) return false;
    Microsoft::WRL::ComPtr<IWICFormatConverter> conv;
    if (FAILED(wic->CreateFormatConverter(&conv))) return false;
    if (FAILED(conv->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA,
        WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) return false;
    UINT uw = 0, uh = 0;
    if (FAILED(conv->GetSize(&uw, &uh)) || !uw || !uh) return false;
    w = static_cast<int>(uw); h = static_cast<int>(uh);
    outPbgra.resize(static_cast<size_t>(uw) * uh * 4);
    return SUCCEEDED(conv->CopyPixels(nullptr, uw * 4, static_cast<UINT>(outPbgra.size()), outPbgra.data()));
}

bool restoreSystemCursors() {
    return win32::restoreSystemCursorsImpl();
}

int runPlatformApp(const LaunchOptions& opts, int, char**) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (opts.isGuard) return win32::runCursorGuardProcess(utf8ToWideLocal(opts.rawGuardArgs).c_str());
    if (opts.restore) return restoreSystemCursors() ? 0 : 1;

    HRESULT hrCo = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(hrCo)) return 1;

    ControllerOptions cOpts{};
    cOpts.themeOverride = opts.themeOverride;
    cOpts.variantOverride = opts.variantOverride;
    cOpts.sizeOverride = opts.sizeOverride;
    cOpts.fpsOverride = opts.fpsOverride;
    cOpts.pointerModeOverride = opts.pointerModeOverride;
    cOpts.configPath = (opts.benchmark || opts.selfTest || opts.listThemes) ? std::filesystem::path{} : defaultConfigPath();
    cOpts.pngDecoder = decodePngBytes;
    cOpts.registerThemesFn = registerAllThemes;

    if (opts.selfTest || opts.benchmark || opts.listThemes) {
        AppController ctrl;
        int rc = 1;
        if (ctrl.init(cOpts)) {
            if (opts.listThemes) { ctrl.printThemes(); rc = 0; }
            else if (opts.selfTest) rc = ctrl.runSelfTest();
            else rc = ctrl.runBenchmark(opts.themeOverride);
        }
        CoUninitialize();
        return rc;
    }

    HANDLE singleMutex = CreateMutexW(nullptr, FALSE, L"Local\\AnimatedCursor.Instance");
    if (!singleMutex || GetLastError() == ERROR_ALREADY_EXISTS) {
        if (singleMutex) CloseHandle(singleMutex);
        CoUninitialize();
        return 2;
    }

    int code = 0;
    try {
        Win32App app;
        if (!app.ctrl.init(cOpts)) throw 1;

        HINSTANCE inst = GetModuleHandleW(nullptr);
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = Win32App::wndProc;
        wc.hInstance = inst;
        wc.lpszClassName = kHostClass;
        RegisterClassExW(&wc);

        app.hwnd = CreateWindowExW(WS_EX_TOOLWINDOW, kHostClass, L"AnimatedCursor", WS_POPUP,
            0, 0, 1, 1, nullptr, nullptr, inst, &app);
        if (!app.hwnd || !app.charOverlay.init(inst, kHostClass) || !app.propOverlay.init(inst, kHostClass)) throw 2;

        app.timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
        if (!app.timer) app.timer = CreateWaitableTimerW(nullptr, FALSE, nullptr);
        if (!app.timer) throw 3;

        app.guard.init(true);
        app.guard.setAccentColor(app.ctrl.activeMeta().accentColor);
        if (!app.ctrl.config().paused) app.guard.applyPointerMode(app.ctrl.config().pointerMode, false);

        RAWINPUTDEVICE dev{0x01, 0x02, RIDEV_INPUTSINK, app.hwnd};
        RegisterRawInputDevices(&dev, 1, sizeof(dev));
        RegisterHotKey(app.hwnd, kHotkeyPause, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'P');
        RegisterHotKey(app.hwnd, kHotkeySettings, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'S');
        app.settingsWin.init(inst);
        if (opts.openSettings) app.settingsWin.show();

        app.tray.cbSize = sizeof(app.tray);
        app.tray.hWnd = app.hwnd;
        app.tray.uID = 1;
        app.tray.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
        app.tray.uCallbackMessage = kTrayMsg;
        app.refreshIconAndTip();
        Shell_NotifyIconW(NIM_ADD, &app.tray);

        double lastTick = steadySeconds() - 1.0 / 60.0;
        double deadline = steadySeconds();
        double armed = -1.0;
        double report = steadySeconds();
        int frames = 0;

        HANDLE waits[2]{app.timer, app.guard.guardProcessHandle()};
        DWORD waitCount = waits[1] ? 2 : 1;

        while (!app.quit) {
            MSG msg;
            for (int i = 0; i < 64 && PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE); ++i) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            if (app.quit) break;

            double now = steadySeconds();
            if (app.settingsWin.isVisible()) {
                static double lastUiTick = steadySeconds() - 1.0 / 60.0;
                double udt = clampf(static_cast<float>(now - lastUiTick), 0.008f, 0.05f);
                if (now - lastUiTick >= 1.0 / 60.0) {
                    auto uFlags = app.settingsWin.updateAndPresent(app.ctrl, udt);
                    lastUiTick = now;
                    if (uFlags.themeChanged || uFlags.reloadedThemes) {
                        app.guard.setAccentColor(app.ctrl.activeMeta().accentColor);
                        app.refreshIconAndTip();
                        app.dirty = true;
                    }
                    if (uFlags.pointerModeChanged && !app.ctrl.config().paused) {
                        app.guard.applyPointerMode(app.ctrl.config().pointerMode, false);
                    }
                    if (uFlags.pauseToggled) {
                        app.input.reset();
                        if (app.ctrl.config().paused) {
                            app.guard.restore();
                            app.charOverlay.hide();
                            app.propOverlay.hide();
                        } else {
                            app.guard.applyPointerMode(app.ctrl.config().pointerMode, false);
                            app.dirty = true;
                        }
                        app.refreshIconAndTip();
                    }
                }
            }
            if (!app.ctrl.config().paused) {
                double minInt = 1.0 / static_cast<double>(std::max(30, app.ctrl.config().targetFps));
                if (app.dirty) { deadline = std::min(deadline, lastTick + minInt); app.dirty = false; }
                if (now >= deadline && now - lastTick >= minInt * 0.90) {
                    double dt = clampf(static_cast<float>(now - lastTick), 0.001f, 0.1f);
                    bool monChanged = false;
                    InputSnapshot snap = app.input.snapshot(now, dt, app.guard, monChanged);
                    if (monChanged) app.ctrl.onMonitorChanged(snap.monitorRect, snap.dpiScale, snap.cursorPos);
                    app.guard.applyPointerMode(app.ctrl.config().pointerMode, snap.dragging);

                    FrameOutput fo = app.ctrl.stepAndRender(snap, dt);
                    if (fo.propReq.visible) app.propOverlay.present(app.ctrl.propCanvas(), fo.propReq.screenX, fo.propReq.screenY, fo.propReq.alpha);
                    else app.propOverlay.hide();
                    if (fo.charReq.visible) app.charOverlay.present(app.ctrl.charCanvas(), fo.charReq.screenX, fo.charReq.screenY, fo.charReq.alpha);
                    else app.charOverlay.hide();

                    if (now - app.lastTopmost >= 2.0) {
                        app.propOverlay.ensureTopmost();
                        app.charOverlay.ensureTopmost();
                        app.lastTopmost = now;
                    }
                    ++frames;
                    lastTick = now;
                    deadline = now + std::max(minInt, fo.nextIntervalSec);
                    if (now - report >= 2.0) {
                        app.refreshIconAndTip(frames / (now - report));
                        frames = 0; report = now;
                    }
                }
                if (armed != deadline) {
                    double waitSec = app.settingsWin.isVisible()
                        ? std::min(1.0 / 60.0, std::max(0.0005, deadline - steadySeconds()))
                        : std::max(0.0005, deadline - steadySeconds());
                    LARGE_INTEGER due{};
                    due.QuadPart = -static_cast<LONGLONG>(std::ceil(waitSec * 1e7));
                    SetWaitableTimer(app.timer, &due, 0, nullptr, nullptr, FALSE);
                    armed = deadline;
                }
            } else {
                armed = -1.0;
                if (app.settingsWin.isVisible()) {
                    LARGE_INTEGER due{};
                    due.QuadPart = -static_cast<LONGLONG>(166667);
                    SetWaitableTimer(app.timer, &due, 0, nullptr, nullptr, FALSE);
                }
            }
            DWORD res = MsgWaitForMultipleObjectsEx(waitCount, waits, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
            if (res == WAIT_OBJECT_0) armed = -1.0;
            else if (res == WAIT_FAILED || (waitCount == 2 && res == WAIT_OBJECT_0 + 1)) { code = 1; break; }
        }
    } catch (...) {
        restoreSystemCursors();
        code = 1;
    }

    CloseHandle(singleMutex);
    CoUninitialize();
    return code;
}

} // namespace ac::platform
