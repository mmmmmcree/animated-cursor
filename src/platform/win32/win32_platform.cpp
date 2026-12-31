#include "platform/platform.h"

#include "core/app_controller.h"
#include "core/cursor_visibility.h"
#include "core/math_utils.h"
#include "core/wheel_motion.h"
#include "gpu/gpu_device.h"
#include "themes/humanoid/humanoid_cosplay.h"
#include "themes/register_themes.h"
#include "win32_cursor_guard.h"
#include "win32_overlay.h"
#include "win32_settings_window.h"

#include <windows.h>
#include <dwmapi.h>
#include <mmsystem.h>
#include <shellapi.h>
#include <shellscalingapi.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <iostream>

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

double queryMonitorRefreshHz(HMONITOR mon) {
    DWM_TIMING_INFO dti{};
    dti.cbSize = sizeof(dti);
    if (SUCCEEDED(DwmGetCompositionTimingInfo(nullptr, &dti)) &&
        dti.rateRefresh.uiDenominator > 0 && dti.rateRefresh.uiNumerator > 0) {
        double hz = static_cast<double>(dti.rateRefresh.uiNumerator) / static_cast<double>(dti.rateRefresh.uiDenominator);
        if (hz >= 30.0 && hz <= 360.0) return hz;
    }
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (mon && GetMonitorInfoW(mon, &mi)) {
        DEVMODEW dm{};
        dm.dmSize = sizeof(dm);
        if (EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency >= 30) {
            return static_cast<double>(dm.dmDisplayFrequency);
        }
    }
    return 60.0;
}

bool isForegroundFullscreenOrBusy(HWND selfHwnd) {
    QUERY_USER_NOTIFICATION_STATE quns = QUNS_ACCEPTS_NOTIFICATIONS;
    if (SUCCEEDED(SHQueryUserNotificationState(&quns))) {
        if (quns == QUNS_RUNNING_D3D_FULL_SCREEN ||
            quns == QUNS_PRESENTATION_MODE ||
            quns == QUNS_BUSY) {
            return true;
        }
    }

    // Strict ClipCursor confinement (e.g. FPS mouse-look games).
    RECT clip{};
    if (GetClipCursor(&clip)) {
        int vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
        int vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
        int vw = GetSystemMetrics(SM_CXVIRTUALSCREEN);
        int vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
        if (vw > 0 && vh > 0) {
            bool confined = (clip.left > vx + 4 || clip.top > vy + 4 ||
                             clip.right < vx + vw - 4 || clip.bottom < vy + vh - 4);
            if (confined && (clip.right - clip.left) < vw - 16 && (clip.bottom - clip.top) < vh - 16) {
                return true;
            }
        }
    }

    // Borderless fullscreen window covering entire monitor (excluding desktop/shell & self).
    HWND fg = GetForegroundWindow();
    if (!fg || fg == selfHwnd || IsIconic(fg) || !IsWindowVisible(fg)) return false;
    wchar_t cls[64]{};
    GetClassNameW(fg, cls, ARRAYSIZE(cls));
    if (wcscmp(cls, L"Progman") == 0 || wcscmp(cls, L"WorkerW") == 0 || wcscmp(cls, L"Shell_TrayWnd") == 0) {
        return false;
    }
    LONG_PTR style = GetWindowLongPtrW(fg, GWL_STYLE);
    if ((style & WS_CAPTION) != 0) return false;
    RECT wr{};
    if (!GetWindowRect(fg, &wr)) return false;
    HMONITOR mon = MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (mon && GetMonitorInfoW(mon, &mi)) {
        const RECT& mr = mi.rcMonitor;
        if (wr.left <= mr.left && wr.top <= mr.top && wr.right >= mr.right && wr.bottom >= mr.bottom) {
            return true;
        }
    }
    return false;
}

void disableBackgroundTimerThrottling() {
    struct PowerThrottlingState {
        ULONG Version;
        ULONG ControlMask;
        ULONG StateMask;
    };
    using FnSetProcInfo = BOOL(WINAPI*)(HANDLE, PROCESS_INFORMATION_CLASS, LPVOID, DWORD);
    HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
    if (!k32) return;
    auto fn = reinterpret_cast<FnSetProcInfo>(GetProcAddress(k32, "SetProcessInformation"));
    if (!fn) return;
    constexpr ULONG kIgnoreTimerRes = 0x4u;
    PowerThrottlingState pts{1u, kIgnoreTimerRes, 0u};
    fn(GetCurrentProcess(), ProcessPowerThrottling, &pts, sizeof(pts));
}

constexpr UINT kTrayMsg = WM_APP + 10;
constexpr int kHotkeyPause = 1001;
constexpr int kHotkeySettings = 1002;
constexpr const wchar_t* kHostClass = L"AnimatedCursor.Win32Host";
constexpr const wchar_t* kOverlayClass = L"AnimatedCursor.Win32Overlay";

LRESULT CALLBACK overlayWndProc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCHITTEST) return HTTRANSPARENT;
    if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATEANDEAT;
    if (msg == WM_ERASEBKGND) return 1;
    return DefWindowProcW(w, msg, wp, lp);
}
constexpr UINT kCmdOpenSettings = 900;
constexpr UINT kCmdThemeBase = 1000;
constexpr UINT kCmdVariantBase = 2000;
constexpr UINT kCmdSizeSmall = 3001;
constexpr UINT kCmdSizeMedium = 3002;
constexpr UINT kCmdSizeLarge = 3003;
constexpr UINT kCmdSizeXLarge = 3004;
constexpr UINT kCmdBodyStandard = 3006;
constexpr UINT kCmdBodyChibi = 3007;
constexpr UINT kCmdBodyMini = 3008;
constexpr UINT kCmdSpeedSlow = 3011;
constexpr UINT kCmdSpeedNormal = 3012;
constexpr UINT kCmdSpeedFast = 3013;
constexpr UINT kCmdSpeedTurbo = 3014;
constexpr UINT kCmdFollowChase = 3021;
constexpr UINT kCmdFollowDirect = 3022;
constexpr UINT kCmdPtrDot = 3101;
constexpr UINT kCmdPtrArrow = 3102;
constexpr UINT kCmdPtrSystem = 3103;
constexpr UINT kCmdFps60 = 3201;
constexpr UINT kCmdFps120 = 3202;
constexpr UINT kCmdGpuRender = 3205;
constexpr UINT kCmdStripBadge = 3301;
constexpr UINT kCmdReload = 3302;
constexpr UINT kCmdPause = 3303;
constexpr UINT kCmdExit = 3304;
constexpr UINT kCmdStartup = 3305;
constexpr UINT kCmdHotReload = 3306;
constexpr UINT kCmdHotUpdate = 3307;
constexpr UINT kCmdCosplayReset = 3400;
constexpr UINT kCmdOutfitBase = 3410;
constexpr UINT kCmdHeadwearBase = 3450;
constexpr UINT kCmdAppendageBase = 3490;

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
    int pendingWheelY = 0;
    int pendingWheelX = 0;
    HorizontalWheelDedup wheelXDedup;
    int clickCombo = 0;
    double lastClickTime = -10.0;
    int shakeDir = 0, shakeTurns = 0;
    double lastTurnTime = -10.0, lastShakeTime = -10.0;
    bool pendingShake = false;
    DWORD lastMouseMoveTick = GetTickCount();
    DWORD lastMouseClickTick = GetTickCount() - 1000;
    CursorVisibilityFilter visFilter;
    CursorSemantic lastValidSemantic = CursorSemantic::Arrow;
    struct PosSample { double t = 0.0; Vec2 pos{}; };
    std::array<PosSample, 8> posHist{};
    size_t posHistCount = 0;
    size_t posHistHead = 0;
    double lastSemanticQuerySec = -1.0;
    double monitorHz = 60.0;

    void reset() {
        leftHeld = dragging = pendingDrop = pendingL = pendingR = pendingM = pendingShake = false;
        pendingWheelY = 0;
        pendingWheelX = 0;
        wheelXDedup.reset();
        visFilter.reset();
        posHistCount = 0;
        posHistHead = 0;
        lastSemanticQuerySec = -1.0;
    }

    void handleRaw(HRAWINPUT h, double nowSec, bool& inputWake) {
        RAWINPUT ri{};
        UINT len = sizeof(ri);
        if (GetRawInputData(h, RID_INPUT, &ri, &len, sizeof(RAWINPUTHEADER)) == static_cast<UINT>(-1)) return;
        if (ri.header.dwType != RIM_TYPEMOUSE) return;
        const auto& m = ri.data.mouse;
        USHORT f = m.usButtonFlags;
        if (!f && !m.lLastX && !m.lLastY) return;
        DWORD tick = GetTickCount();
        inputWake = true;
        if (m.lLastX || m.lLastY) lastMouseMoveTick = tick;
        if (f & RI_MOUSE_LEFT_BUTTON_DOWN) {
            POINT p{}; GetCursorPos(&p);
            dragStart = {static_cast<float>(p.x), static_cast<float>(p.y)};
            leftHeld = true;
            pendingL = true;
            clickCombo = (nowSec - lastClickTime < 0.45) ? (clickCombo + 1) : 1;
            lastClickTime = nowSec;
            lastMoveTime = nowSec;
            lastMouseClickTick = tick;
            lastMouseMoveTick = tick;
        }
        if (f & RI_MOUSE_LEFT_BUTTON_UP) {
            if (dragging) { dragging = false; pendingDrop = true; dropTime = nowSec; }
            leftHeld = false;
            lastMoveTime = nowSec;
            lastMouseClickTick = tick;
        }
        if (f & RI_MOUSE_RIGHT_BUTTON_DOWN) { pendingR = true; lastMoveTime = nowSec; lastMouseClickTick = tick; }
        if (f & RI_MOUSE_MIDDLE_BUTTON_DOWN) { pendingM = true; lastMoveTime = nowSec; lastMouseClickTick = tick; }
        if (f & RI_MOUSE_WHEEL) { pendingWheelY += static_cast<SHORT>(m.usButtonData); lastMoveTime = nowSec; lastMouseMoveTick = tick; }
        if (f & RI_MOUSE_HWHEEL) {
            const int rawDx = wheelXDedup.acceptFromRaw(static_cast<int>(static_cast<SHORT>(m.usButtonData)), nowSec);
            if (rawDx != 0) {
                pendingWheelX += rawDx;
                lastMoveTime = nowSec;
                lastMouseMoveTick = tick;
            }
        }
    }

    bool handleHookHWheel(int delta, bool injected, double nowSec, bool& inputWake) {
        const int accepted = wheelXDedup.acceptFromHook(delta, injected, nowSec);
        if (accepted == 0) return false;
        pendingWheelX += accepted;
        lastMoveTime = nowSec;
        lastMouseMoveTick = GetTickCount();
        inputWake = true;
        return true;
    }

    InputSnapshot snapshot(double nowSec, double dt, HWND selfHwnd, const win32::Win32CursorGuard& guard, bool& outMonChanged) {
        outMonChanged = false;
        DWORD nowTick = GetTickCount();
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
            monitorHz = queryMonitorRefreshHz(mon);
        }

        Vec2 cur{static_cast<float>(pt.x), static_cast<float>(pt.y)};
        if (!hasLastPos) { lastPos = cur; hasLastPos = true; lastMoveTime = nowSec; }
        Vec2 delta = cur - lastPos;
        lastPos = cur;

        // Windowed 22ms timestamped ring buffer for cleaner cursor velocity estimate.
        posHist[posHistHead] = PosSample{nowSec, cur};
        posHistHead = (posHistHead + 1) % posHist.size();
        posHistCount = std::min(posHistCount + 1, posHist.size());
        Vec2 velEst{};
        for (size_t i = 0; i < posHistCount; ++i) {
            size_t idx = (posHistHead + posHist.size() - 1 - i) % posHist.size();
            double age = nowSec - posHist[idx].t;
            if (age >= 0.008 && age <= 0.032) {
                velEst = (cur - posHist[idx].pos) / static_cast<float>(age);
                break;
            }
        }
        if (velEst.x == 0.0f && velEst.y == 0.0f && dt > 0.0005) {
            velEst = delta / clampf(static_cast<float>(dt), 0.001f, 0.1f);
        }
        smoothedVel = lerp2(smoothedVel, velEst, expSmoothing(32.0f, dt));

        if (std::abs(delta.x) > 0.1f || std::abs(delta.y) > 0.1f) {
            lastMoveTime = nowSec;
            lastMouseMoveTick = nowTick;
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

        // Single GetCursorInfo call + English-typing vanish filter.
        CursorSemantic rawSem = lastValidSemantic;
        bool rawVisible = true;
        bool suppressed = false;
        guard.queryCursorStatus(rawSem, rawVisible, suppressed);
        if (rawVisible) {
            if (nowSec - lastSemanticQuerySec >= 0.033 || lastSemanticQuerySec < 0.0) {
                lastValidSemantic = rawSem;
                lastSemanticQuerySec = nowSec;
            }
        }

        CursorVisibilitySample vs{};
        vs.rawCursorVisible = rawVisible;
        vs.cursorSuppressed = suppressed;
        if (!rawVisible && !suppressed) {
            vs.foregroundFullscreenOrBusy = isForegroundFullscreenOrBusy(selfHwnd);
            LASTINPUTINFO lii{sizeof(lii), 0};
            if (GetLastInputInfo(&lii)) {
                int32_t kbAfterMouse = static_cast<int32_t>(lii.dwTime - lastMouseMoveTick);
                int32_t sinceLastInput = static_cast<int32_t>(nowTick - lii.dwTime);
                int32_t sinceClick = static_cast<int32_t>(nowTick - lastMouseClickTick);
                int32_t sinceMove = static_cast<int32_t>(nowTick - lastMouseMoveTick);
                vs.recentNonMouseInput = (sinceLastInput >= 0 && sinceLastInput <= 350) &&
                    (kbAfterMouse > 0 || (kbAfterMouse >= -16 && sinceClick > 150 && sinceMove > 30));
            }
        }
        bool effVisible = visFilter.evaluate(vs);
        CursorSemantic effSemantic = visFilter.isHiddenByTyping() ? lastValidSemantic : (rawVisible ? lastValidSemantic : CursorSemantic::Unknown);

        InputSnapshot s{};
        s.cursorPos = cur; s.delta = delta; s.velocity = smoothedVel; s.speed = length2(smoothedVel);
        s.monitorRect = monRect; s.dpiScale = dpiScale; s.time = nowSec;
        s.quietSeconds = std::max(0.0, nowSec - lastMoveTime);
        s.leftHeld = leftHeld; s.dragging = dragging; s.dragStartPos = dragStart;
        s.dragReleasedJustNow = pendingDrop; s.dragReleaseTime = dropTime;
        s.leftClicked = pendingL; s.rightClicked = pendingR; s.middleClicked = pendingM;
        s.clickCombo = clickCombo; s.wheelDelta = pendingWheelY; s.wheelDeltaY = pendingWheelY; s.wheelDeltaX = pendingWheelX; s.shakeTriggered = pendingShake;
        s.systemCursorVisible = effVisible;
        s.semanticCursor = effSemantic;

        pendingDrop = pendingL = pendingR = pendingM = pendingShake = false;
        pendingWheelY = 0;
        pendingWheelX = 0;
        return s;
    }
};

struct Win32App;
Win32App* g_activeHookApp = nullptr;

struct Win32App {
    AppController ctrl;
    std::unique_ptr<gpu::IGpuDevice> gpuDevice;
    win32::Win32Overlay charOverlay;
    win32::Win32Overlay propOverlay;
    win32::Win32CursorGuard guard;
    win32::Win32SettingsWindow settingsWin;
    Win32InputState input;
    HWND hwnd = nullptr;
    HHOOK mouseHook = nullptr;
    HANDLE timer = nullptr;
    NOTIFYICONDATAW tray{};
    HICON trayIcon = nullptr;
    UINT taskbarMsg = RegisterWindowMessageW(L"TaskbarCreated");
    bool inputWake = false;
    bool forcePresent = true;
    bool quit = false;
    bool highResTimerActive = false;
    std::string lastTrayThemeId;
    double lastTopmost = 0.0;

    bool gpuHardwareProbed = false;
    bool gpuHardwareSupported = false;

    void probeGpuHardware(bool keepDevice) {
        if (!gpuDevice) {
            gpuDevice = gpu::createPlatformGpuDevice();
        }
        gpuHardwareProbed = true;
        gpuHardwareSupported = (gpuDevice && gpuDevice->isAvailable());
        ctrl.setGpuHardwareInfo(gpuHardwareSupported,
                                gpuHardwareSupported ? gpuDevice->adapterName() : std::string{});
        if (!keepDevice || !gpuHardwareSupported) {
            gpuDevice.reset();
        }
    }

    void applyGpuMode(bool wantGpu) {
        if (!gpuHardwareProbed) {
            probeGpuHardware(wantGpu);
        }
        if (wantGpu && gpuHardwareSupported) {
            if (!gpuDevice) {
                gpuDevice = gpu::createPlatformGpuDevice();
            }
            const bool devReady = (gpuDevice && gpuDevice->isAvailable());
            bool charOk = charOverlay.setGpuMode(gpuDevice.get(), devReady);
            propOverlay.setGpuMode(gpuDevice.get(), charOk);
            settingsWin.setGpuMode(gpuDevice.get(), charOk);
            ctrl.setGpuHardwareInfo(devReady, devReady ? gpuDevice->adapterName() : std::string{});
            ctrl.setGpuBackendActive(charOk, (charOk && gpuDevice) ? gpuDevice->backendName() : "CPU");
            if (!charOk) gpuDevice.reset();
        } else {
            charOverlay.setGpuMode(nullptr, false);
            propOverlay.setGpuMode(nullptr, false);
            settingsWin.setGpuMode(nullptr, false);
            gpuDevice.reset();
            ctrl.setGpuBackendActive(false, "CPU");
        }
        forcePresent = true;
    }

    void setTimerPeriodActive(bool active) {
        if (active == highResTimerActive) return;
        if (active) timeBeginPeriod(1);
        else timeEndPeriod(1);
        highResTimerActive = active;
    }

    void refreshIconAndTip() {
        if (lastTrayThemeId != ctrl.activeMeta().id) {
            HICON ico = win32::Win32CursorGuard::createThemedTrayIcon(ctrl.activeMeta().accentColor);
            if (ico) {
                if (trayIcon) DestroyIcon(trayIcon);
                trayIcon = ico;
                tray.hIcon = trayIcon;
            }
            lastTrayThemeId = ctrl.activeMeta().id;
        }
        std::wstring name = utf8ToWideLocal(ctrl.activeMeta().displayName);
        if (ctrl.config().paused) swprintf_s(tray.szTip, L"AnimatedCursor · %s · 已暂停", name.c_str());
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
            forcePresent = true;
        }
        refreshIconAndTip();
    }

    void showMenu() {
        HMENU menu = CreatePopupMenu();
        auto add = [&](HMENU m, UINT id, const std::wstring& s, bool chk = false) {
            AppendMenuW(m, MF_STRING | (chk ? MF_CHECKED : 0), id, s.c_str());
        };
        add(menu, kCmdOpenSettings, L"打开设置面板...");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        const auto& entries = ctrl.registry().entries();
        HMENU tSub = CreatePopupMenu();
        for (size_t i = 0; i < entries.size(); ++i) {
            add(tSub, static_cast<UINT>(kCmdThemeBase + i), utf8ToWideLocal(entries[i].meta.displayName),
                entries[i].meta.id == ctrl.activeMeta().id);
        }
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(tSub), L"主题切换");

        if (ctrl.activeMeta().variants.size() > 1) {
            HMENU vSub = CreatePopupMenu();
            for (size_t i = 0; i < ctrl.activeMeta().variants.size(); ++i) {
                add(vSub, static_cast<UINT>(kCmdVariantBase + i), utf8ToWideLocal(ctrl.activeMeta().variants[i].name),
                    static_cast<int>(i) == ctrl.config().variantIndex);
            }
            AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(vSub), L"外观 / 变体");
        }
        HMENU sSub = CreatePopupMenu();
        add(sSub, kCmdSizeSmall, L"小 (60%)", std::abs(ctrl.config().sizeScale - 0.60f) < 0.05f);
        add(sSub, kCmdSizeMedium, L"默认 (100%)", std::abs(ctrl.config().sizeScale - 1.0f) < 0.05f);
        add(sSub, kCmdSizeLarge, L"大 (160%)", std::abs(ctrl.config().sizeScale - 1.60f) < 0.05f);
        add(sSub, kCmdSizeXLarge, L"超大 (240%)", std::abs(ctrl.config().sizeScale - 2.40f) < 0.08f);
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(sSub), L"角色尺寸");

        if (!ctrl.activeVariant().isModel3D && !ctrl.activeVariant().isStatic) {
            HMENU btSub = CreatePopupMenu();
            add(btSub, kCmdBodyStandard, L"标准比例", ctrl.config().bodyType == BodyType::Standard);
            add(btSub, kCmdBodyChibi, L"幼态小短腿 (推荐)", ctrl.config().bodyType == BodyType::Chibi);
            add(btSub, kCmdBodyMini, L"超Q豆丁", ctrl.config().bodyType == BodyType::Mini);
            AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(btSub), L"体型比例");
        }

        const auto& catalog = cosplayCatalog();
        const std::string baseId = ctrl.activeMeta().id;
        const bool showCosplayMenu = ctrl.activeMeta().supportsCosplay;
        if (showCosplayMenu) {
            const bool hasOtherOutfits = std::any_of(catalog.begin(), catalog.end(),
                [&](const WardrobeItemInfo& it) { return it.id != baseId; });
            auto formatOriginalLabel = [&](bool onlyAppendages, auto partNameFn) -> std::wstring {
                if (const auto* baseItem = findWardrobeItem(baseId);
                    baseItem && (!onlyAppendages || baseItem->hasAppendage)) {
                    const std::string& ownName = partNameFn(*baseItem);
                    if (!ownName.empty()) {
                        return utf8ToWideLocal("角色原装（" + ownName + "）");
                    }
                }
                return L"角色原装";
            };
            auto buildPartSubmenu = [&](const std::string& curId, UINT baseCmd,
                                        const wchar_t* noneLabel, bool onlyAppendages,
                                        auto partNameFn) -> HMENU {
                HMENU sub = CreatePopupMenu();
                add(sub, baseCmd, formatOriginalLabel(onlyAppendages, partNameFn),
                    curId.empty() || curId == baseId);
                UINT idxOffset = 1;
                if (noneLabel) {
                    add(sub, baseCmd + 1, noneLabel, curId == "none");
                    idxOffset = 2;
                }
                for (size_t i = 0; i < catalog.size() && i < 38u; ++i) {
                    const auto& item = catalog[i];
                    if (item.id == baseId || (onlyAppendages && !item.hasAppendage)) continue;
                    const std::wstring label = utf8ToWideLocal(item.displayName + " · " + partNameFn(item));
                    add(sub, baseCmd + idxOffset + static_cast<UINT>(i), label, curId == item.id);
                }
                return sub;
            };

            HMENU cosSub = CreatePopupMenu();
            if (hasOtherOutfits) {
                HMENU outfitSub = buildPartSubmenu(
                    ctrl.config().cosplayOutfit, kCmdOutfitBase, nullptr, false,
                    [](const WardrobeItemInfo& it) -> const std::string& { return it.outfitName; });
                AppendMenuW(cosSub, MF_POPUP, reinterpret_cast<UINT_PTR>(outfitSub), L"换装服装");
            }

            HMENU hwSub;
            if (baseId == "deepseek") {
                const bool basin = ctrl.config().cosplayHeadwear == "basin";
                hwSub = CreatePopupMenu();
                add(hwSub, kCmdHeadwearBase, L"白发带和呆毛（默认）", !basin);
                add(hwSub, kCmdHeadwearBase + 1, L"干饭（铁盆）", basin);
            } else {
                hwSub = buildPartSubmenu(
                    ctrl.config().cosplayHeadwear, kCmdHeadwearBase, L"无头饰（摘下）", false,
                    [](const WardrobeItemInfo& it) -> const std::string& { return it.headwearName; });
            }
            AppendMenuW(cosSub, MF_POPUP, reinterpret_cast<UINT_PTR>(hwSub), L"头饰");

            HMENU appSub = buildPartSubmenu(
                ctrl.config().cosplayAppendage, kCmdAppendageBase, L"无特殊部位（隐藏）", true,
                [](const WardrobeItemInfo& it) -> const std::string& { return it.appendageName; });
            AppendMenuW(cosSub, MF_POPUP, reinterpret_cast<UINT_PTR>(appSub), L"特殊部位（尾巴）");

            AppendMenuW(cosSub, MF_SEPARATOR, 0, nullptr);
            add(cosSub, kCmdCosplayReset, L"还原原装", false);
            AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(cosSub), L"装扮与配饰");
        }

        HMENU fmSub = CreatePopupMenu();
        add(fmSub, kCmdFollowChase, L"物理追逐模式 (加速/跳扑)", ctrl.config().followMode == FollowMode::Chase);
        add(fmSub, kCmdFollowDirect, L"跟手模式 (随方向紧随 · 自动绕行)", ctrl.config().followMode == FollowMode::Direct);
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(fmSub), L"跟随模式");

        HMENU spSub = CreatePopupMenu();
        add(spSub, kCmdSpeedSlow, L"悠闲 0.6x · 约1.5s", std::abs(ctrl.config().chaseSpeed - 0.60f) < 0.08f);
        add(spSub, kCmdSpeedNormal, L"标准 1.0x · 约0.9s", std::abs(ctrl.config().chaseSpeed - 1.00f) < 0.08f);
        add(spSub, kCmdSpeedFast, L"敏捷 1.5x · 约0.6s", std::abs(ctrl.config().chaseSpeed - 1.50f) < 0.08f);
        add(spSub, kCmdSpeedTurbo, L"极速 2.0x · 约0.45s", std::abs(ctrl.config().chaseSpeed - 2.00f) < 0.08f);
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(spSub), L"追踪速度");

        HMENU pSub = CreatePopupMenu();
        add(pSub, kCmdPtrArrow, L"迷你主题箭头 (推荐)", ctrl.config().pointerMode == PointerMode::MiniArrow);
        add(pSub, kCmdPtrDot, L"主题光点指针", ctrl.config().pointerMode == PointerMode::AccentDot);
        add(pSub, kCmdPtrSystem, L"始终保留系统指针 (远程桌面兼容)", ctrl.config().pointerMode == PointerMode::KeepSystem);
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(pSub), L"系统指针模式");

        HMENU fSub = CreatePopupMenu();
        add(fSub, kCmdFps60, L"60 FPS (节能)", ctrl.config().targetFps <= 60);
        add(fSub, kCmdFps120, L"120 FPS (极致丝滑)", ctrl.config().targetFps > 60);
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(fSub), L"刷新率上限");
        std::wstring gpuLabel;
        if (!ctrl.gpuHardwareSupported()) {
            gpuLabel = L"GPU 硬件加速 (未检测到可用设备)";
        } else if (ctrl.gpuBackendActive()) {
            std::wstring ad = utf8ToWideLocal(ctrl.gpuAdapterName());
            gpuLabel = ad.empty()
                ? L"GPU 硬件加速 (D3D12 运行中)"
                : (L"GPU 硬件加速 (D3D12 · " + ad + L")");
        } else {
            gpuLabel = L"GPU 硬件加速 (可选 · 当前已关闭)";
        }
        AppendMenuW(menu, MF_STRING | (ctrl.gpuBackendActive() ? MF_CHECKED : 0) |
                          (ctrl.gpuHardwareSupported() ? 0 : MF_GRAYED),
                    kCmdGpuRender, gpuLabel.c_str());

        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        if (ctrl.activeMeta().supportsCornerStripToggle) {
            add(menu, kCmdStripBadge, L"自动去除原光标角标", ctrl.config().stripCornerBadge);
        }
        add(menu, kCmdReload, L"重新加载主题目录");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        StartupStatus ss = queryStartupStatus();
        StagedUpdateInfo upd = detectStagedUpdate();
        add(menu, kCmdStartup, L"开机自启服务", ss.enabled);
        add(menu, kCmdHotReload, L"自动热重载主题与配置", ctrl.config().hotReload);
        add(menu, kCmdHotUpdate, upd.available ? L"发现新版 · 一键热更新" : L"热重启程序");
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
            if (gpuDevice) gpuDevice->trimUnusedTextures();
            guard.setAccentColor(ctrl.activeMeta().accentColor);
            if (!ctrl.config().paused) guard.applyPointerMode(ctrl.config().pointerMode, false);
            input.monitor = nullptr;
            refreshIconAndTip();
            forcePresent = true;
        } else if (cmd >= kCmdVariantBase && cmd < kCmdVariantBase + ctrl.activeMeta().variants.size()) {
            ctrl.setVariant(static_cast<int>(cmd - kCmdVariantBase));
            if (gpuDevice) gpuDevice->trimUnusedTextures();
            forcePresent = true;
        } else if (showCosplayMenu && cmd == kCmdCosplayReset) {
            ctrl.resetCosplay();
            if (gpuDevice) gpuDevice->trimUnusedTextures();
            forcePresent = true;
        } else if (showCosplayMenu && cmd >= kCmdOutfitBase && cmd < kCmdOutfitBase + 1 + std::min<size_t>(catalog.size(), 38u)) {
            const UINT off = cmd - kCmdOutfitBase;
            ctrl.setCosplayOutfit(off == 0 ? std::string{} : catalog[off - 1].id);
            if (gpuDevice) gpuDevice->trimUnusedTextures();
            forcePresent = true;
        } else if (showCosplayMenu && cmd >= kCmdHeadwearBase && cmd < kCmdHeadwearBase + 2 + std::min<size_t>(catalog.size(), 38u)) {
            const UINT off = cmd - kCmdHeadwearBase;
            if (baseId == "deepseek") {
                ctrl.setCosplayHeadwear(off == 1 ? "basin" : "");
            } else {
                ctrl.setCosplayHeadwear(off == 0 ? std::string{} : (off == 1 ? std::string("none") : catalog[off - 2].id));
            }
            if (gpuDevice) gpuDevice->trimUnusedTextures();
            forcePresent = true;
        } else if (showCosplayMenu && cmd >= kCmdAppendageBase && cmd < kCmdAppendageBase + 2 + std::min<size_t>(catalog.size(), 38u)) {
            const UINT off = cmd - kCmdAppendageBase;
            ctrl.setCosplayAppendage(off == 0 ? std::string{} : (off == 1 ? std::string("none") : catalog[off - 2].id));
            if (gpuDevice) gpuDevice->trimUnusedTextures();
            forcePresent = true;
        } else if (cmd == kCmdSizeSmall || cmd == kCmdSizeMedium || cmd == kCmdSizeLarge || cmd == kCmdSizeXLarge) {
            ctrl.setScale(cmd == kCmdSizeSmall ? 0.60f
                          : cmd == kCmdSizeLarge ? 1.60f
                          : cmd == kCmdSizeXLarge ? 2.40f : 1.0f);
            forcePresent = true;
        } else if (cmd == kCmdBodyStandard || cmd == kCmdBodyChibi || cmd == kCmdBodyMini) {
            ctrl.setBodyType(cmd == kCmdBodyStandard ? BodyType::Standard
                             : cmd == kCmdBodyMini ? BodyType::Mini : BodyType::Chibi);
            forcePresent = true;
        } else if (cmd == kCmdFollowChase || cmd == kCmdFollowDirect) {
            ctrl.setFollowMode(cmd == kCmdFollowDirect ? FollowMode::Direct : FollowMode::Chase);
            forcePresent = true;
        } else if (cmd == kCmdSpeedSlow || cmd == kCmdSpeedNormal || cmd == kCmdSpeedFast || cmd == kCmdSpeedTurbo) {
            ctrl.setChaseSpeed(cmd == kCmdSpeedSlow ? 0.60f : cmd == kCmdSpeedFast ? 1.50f : cmd == kCmdSpeedTurbo ? 2.00f : 1.00f);
            forcePresent = true;
        } else if (cmd == kCmdPtrDot || cmd == kCmdPtrArrow || cmd == kCmdPtrSystem) {
            ctrl.setPointerMode(cmd == kCmdPtrDot ? PointerMode::AccentDot : cmd == kCmdPtrArrow ? PointerMode::MiniArrow : PointerMode::KeepSystem);
            if (!ctrl.config().paused) guard.applyPointerMode(ctrl.config().pointerMode, false);
            forcePresent = true;
        } else if (cmd == kCmdFps60 || cmd == kCmdFps120) {
            ctrl.setTargetFps(cmd == kCmdFps60 ? 60 : 120);
            forcePresent = true;
        } else if (cmd == kCmdGpuRender) {
            bool nextGpu = !ctrl.config().gpuRendering;
            ctrl.setGpuRendering(nextGpu);
            applyGpuMode(nextGpu);
        } else if (cmd == kCmdStripBadge) {
            ctrl.setStripCornerBadge(!ctrl.config().stripCornerBadge);
            forcePresent = true;
        } else if (cmd == kCmdReload) {
            ctrl.reloadThemes();
            guard.setAccentColor(ctrl.activeMeta().accentColor);
            refreshIconAndTip();
            forcePresent = true;
        } else if (cmd == kCmdStartup) {
            std::string err;
            setStartupEnabled(!ss.enabled, &err);
        } else if (cmd == kCmdHotReload) {
            ctrl.setHotReloadEnabled(!ctrl.config().hotReload);
        } else if (cmd == kCmdHotUpdate) {
            std::filesystem::path staged = upd.available ? upd.stagedExe : executablePath();
            std::filesystem::path themes = upd.available ? upd.stagedThemesDir : std::filesystem::path{};
            std::string err;
            guard.restore();
            if (launchHotUpdate(staged, themes, settingsWin.isVisible(), &err)) {
                quit = true;
            } else if (!ctrl.config().paused) {
                guard.applyPointerMode(ctrl.config().pointerMode, false);
            }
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
                self->input.handleRaw(reinterpret_cast<HRAWINPUT>(lp), steadySeconds(), self->inputWake);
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
            if (msg == WM_DISPLAYCHANGE || msg == WM_DPICHANGED) { self->input.monitor = nullptr; self->forcePresent = true; return 0; }
            if (msg == self->taskbarMsg) { Shell_NotifyIconW(NIM_ADD, &self->tray); return 0; }
            if (msg == WM_CLOSE || msg == WM_ENDSESSION || msg == WM_QUERYENDSESSION) {
                self->guard.restore();
                self->quit = true;
                return (msg == WM_QUERYENDSESSION) ? TRUE : 0;
            }
        }
        return DefWindowProcW(w, msg, wp, lp);
    }

    static LRESULT CALLBACK lowLevelMouseProc(int nCode, WPARAM wp, LPARAM lp) {
        if (nCode != HC_ACTION || wp != WM_MOUSEHWHEEL || lp == 0) {
            return CallNextHookEx(nullptr, nCode, wp, lp);
        }
        Win32App* self = g_activeHookApp;
        if (!self || self->ctrl.config().paused) {
            return CallNextHookEx(nullptr, nCode, wp, lp);
        }
        const auto* ms = reinterpret_cast<const MSLLHOOKSTRUCT*>(lp);
        const int delta = static_cast<int>(static_cast<SHORT>(HIWORD(ms->mouseData)));
        const bool injected = ((ms->flags & LLMHF_INJECTED) != 0);
        const bool wasWake = self->inputWake;
        if (self->input.handleHookHWheel(delta, injected, steadySeconds(), self->inputWake) &&
            !wasWake && self->hwnd) {
            PostMessageW(self->hwnd, WM_NULL, 0, 0);
        }
        return CallNextHookEx(nullptr, nCode, wp, lp);
    }

    ~Win32App() {
        if (g_activeHookApp == this) g_activeHookApp = nullptr;
        if (mouseHook) {
            UnhookWindowsHookEx(mouseHook);
            mouseHook = nullptr;
        }
        setTimerPeriodActive(false);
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

std::filesystem::path executablePath() {
    wchar_t buf[MAX_PATH]{};
    DWORD len = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (len > 0 && len < MAX_PATH) return std::filesystem::path(buf);
    return std::filesystem::current_path() / "AnimatedCursor.exe";
}

std::filesystem::path executableDir() {
    return executablePath().parent_path();
}

std::filesystem::path updateStagingDir() {
    return executableDir() / "update";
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
    struct ComScope {
        bool initialized = false;
        ComScope() {
            HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            initialized = (hr == S_OK || hr == S_FALSE);
        }
        ~ComScope() {
            if (initialized) CoUninitialize();
        }
    } comScope;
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

StartupStatus queryStartupStatus() {
    StartupStatus st{};
    st.supported = true;
    st.method = "HKCU\\Run";
    st.target = pathToUtf8(executablePath());

    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_READ, &key) == ERROR_SUCCESS) {
        DWORD type = 0;
        DWORD size = 0;
        LONG rc = RegQueryValueExW(key, L"AnimatedCursor", nullptr, &type, nullptr, &size);
        if (rc == ERROR_SUCCESS && (type == REG_SZ || type == REG_EXPAND_SZ) && size > sizeof(wchar_t)) {
            std::wstring buf(size / sizeof(wchar_t), L'\0');
            if (RegQueryValueExW(key, L"AnimatedCursor", nullptr, &type, reinterpret_cast<LPBYTE>(buf.data()), &size) == ERROR_SUCCESS) {
                st.enabled = true;
                while (!buf.empty() && buf.back() == L'\0') buf.pop_back();
                st.target = wideToUtf8Local(buf);
            }
        }
        RegCloseKey(key);
    }
    return st;
}

bool setStartupEnabled(bool enabled, std::string* errOut) {
    HKEY key = nullptr;
    LONG rc = RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                              0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr);
    if (rc != ERROR_SUCCESS || !key) {
        if (errOut) *errOut = "Cannot open HKCU Run key";
        return false;
    }
    if (enabled) {
        std::wstring cmd = L"\"" + executablePath().wstring() + L"\"";
        rc = RegSetValueExW(key, L"AnimatedCursor", 0, REG_SZ,
                            reinterpret_cast<const BYTE*>(cmd.c_str()),
                            static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t)));
    } else {
        rc = RegDeleteValueW(key, L"AnimatedCursor");
        if (rc == ERROR_FILE_NOT_FOUND) rc = ERROR_SUCCESS;
    }
    RegCloseKey(key);
    if (rc != ERROR_SUCCESS) {
        if (errOut) *errOut = "Failed updating HKCU Run value";
        return false;
    }
    return true;
}

StagedUpdateInfo detectStagedUpdate() {
    StagedUpdateInfo info{};
    std::error_code ec;
    std::filesystem::path curExe = executablePath();
    std::vector<std::filesystem::path> roots;
    roots.push_back(updateStagingDir());
    std::string local = getEnvUtf8("LOCALAPPDATA");
    if (!local.empty()) roots.push_back(pathFromUtf8(local) / "AnimatedCursor" / "update");

    for (const auto& dir : roots) {
        std::filesystem::path cand = dir / "AnimatedCursor.exe";
        if (!std::filesystem::exists(cand, ec) || !std::filesystem::is_regular_file(cand, ec)) continue;
        if (std::filesystem::equivalent(cand, curExe, ec)) continue;
        ec.clear();
        auto sz = std::filesystem::file_size(cand, ec);
        if (ec || sz < 65536) continue;
        info.available = true;
        info.stagedExe = cand;
        std::filesystem::path tDir = dir / "themes";
        if (std::filesystem::exists(tDir, ec) && std::filesystem::is_directory(tDir, ec)) {
            info.stagedThemesDir = tDir;
        }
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
    if (!std::filesystem::exists(srcExe, ec) || !std::filesystem::is_regular_file(srcExe, ec)) {
        if (errOut) *errOut = "Staged executable not found";
        return false;
    }

    std::filesystem::path workerExe = std::filesystem::temp_directory_path(ec) / "AnimatedCursor_hotupdate.exe";
    std::filesystem::copy_file(srcExe, workerExe, std::filesystem::copy_options::overwrite_existing, ec);
    if (ec) {
        if (errOut) *errOut = "Failed staging update worker";
        return false;
    }

    DWORD pid = GetCurrentProcessId();
    std::wstring cmd = L"\"" + workerExe.wstring() + L"\" --apply-update " +
                       std::to_wstring(pid) + L" \"" + targetExe.wstring() + L"\" \"" +
                       srcExe.wstring() + L"\"";
    if (!stagedThemesDir.empty()) {
        cmd += L" --themes \"" + stagedThemesDir.wstring() + L"\"";
    }
    if (relaunchSettings) {
        cmd += L" --relaunch-settings";
    }

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(workerExe.c_str(), cmd.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW | DETACHED_PROCESS, nullptr, nullptr, &si, &pi)) {
        if (errOut) *errOut = "CreateProcessW failed for update worker";
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

int runApplyUpdateWorker(uint32_t parentPid,
                         const std::filesystem::path& targetExe,
                         const std::filesystem::path& stagedExe,
                         const std::filesystem::path& stagedThemesDir,
                         bool relaunchSettings) {
    if (parentPid > 0) {
        HANDLE hParent = OpenProcess(SYNCHRONIZE, FALSE, parentPid);
        if (hParent) {
            WaitForSingleObject(hParent, 10000);
            CloseHandle(hParent);
        }
    }

    std::error_code ec;
    std::filesystem::path targetDir = targetExe.parent_path();
    std::filesystem::path bakExe = targetExe;
    bakExe += L".bak";

    bool sameFile = false;
    if (std::filesystem::exists(targetExe, ec) && std::filesystem::exists(stagedExe, ec)) {
        sameFile = std::filesystem::equivalent(targetExe, stagedExe, ec);
        ec.clear();
    }

    bool replaced = false;
    if (!sameFile && std::filesystem::exists(stagedExe, ec)) {
        for (int attempt = 0; attempt < 20; ++attempt) {
            ec.clear();
            if (std::filesystem::exists(targetExe, ec)) {
                MoveFileExW(targetExe.c_str(), bakExe.c_str(), MOVEFILE_REPLACE_EXISTING);
            }
            if (CopyFileW(stagedExe.c_str(), targetExe.c_str(), FALSE)) {
                replaced = true;
                break;
            }
            Sleep(100);
        }
        if (!replaced && std::filesystem::exists(bakExe, ec)) {
            MoveFileExW(bakExe.c_str(), targetExe.c_str(), MOVEFILE_REPLACE_EXISTING);
        }
    }

    if (!stagedThemesDir.empty() && std::filesystem::exists(stagedThemesDir, ec) &&
        std::filesystem::is_directory(stagedThemesDir, ec)) {
        std::filesystem::path dstThemes = targetDir / "themes";
        std::filesystem::copy(stagedThemesDir, dstThemes,
                              std::filesystem::copy_options::recursive |
                              std::filesystem::copy_options::overwrite_existing, ec);
    }

    if (replaced && stagedExe.parent_path().filename() == "update") {
        std::filesystem::remove(stagedExe, ec);
    }

    std::wstring cmd = L"\"" + targetExe.wstring() + L"\"";
    if (relaunchSettings) cmd += L" --settings";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(targetExe.c_str(), cmd.data(), nullptr, nullptr, FALSE,
                       0, nullptr, targetDir.empty() ? nullptr : targetDir.c_str(), &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return 0;
    }
    if (replaced && std::filesystem::exists(bakExe, ec)) {
        MoveFileExW(bakExe.c_str(), targetExe.c_str(), MOVEFILE_REPLACE_EXISTING);
        CreateProcessW(targetExe.c_str(), cmd.data(), nullptr, nullptr, FALSE,
                       0, nullptr, targetDir.empty() ? nullptr : targetDir.c_str(), &si, &pi);
        if (pi.hThread) CloseHandle(pi.hThread);
        if (pi.hProcess) CloseHandle(pi.hProcess);
    }
    return 1;
}

int runPlatformApp(const LaunchOptions& opts, int, char**) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (opts.applyUpdate) {
        return runApplyUpdateWorker(opts.updateParentPid,
                                    pathFromUtf8(opts.updateTargetExe),
                                    pathFromUtf8(opts.updateStagedExe),
                                    pathFromUtf8(opts.updateStagedThemes),
                                    opts.updateRelaunchSettings);
    }
    if (opts.isGuard) return win32::runCursorGuardProcess(utf8ToWideLocal(opts.rawGuardArgs).c_str());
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
    if (!opts.updateFromPath.empty()) {
        std::error_code ec;
        std::filesystem::path src = pathFromUtf8(opts.updateFromPath);
        std::filesystem::path stagedExe = src;
        std::filesystem::path stagedThemes;
        if (std::filesystem::is_directory(src, ec)) {
            stagedExe = src / "AnimatedCursor.exe";
            if (std::filesystem::is_directory(src / "themes", ec)) stagedThemes = src / "themes";
        }
        std::string err;
        bool ok = launchHotUpdate(stagedExe, stagedThemes, opts.openSettings, &err);
        std::cout << (ok ? "[UPDATE OK] launched hot update worker\n" : ("[UPDATE FAIL] " + err + "\n"));
        return ok ? 0 : 1;
    }

    HRESULT hrCo = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(hrCo)) return 1;

    ControllerOptions cOpts{};
    cOpts.themeOverride = opts.themeOverride;
    cOpts.outfitOverride = opts.outfitOverride;
    cOpts.headwearOverride = opts.headwearOverride;
    cOpts.appendageOverride = opts.appendageOverride;
    cOpts.bodyTypeOverride = opts.bodyTypeOverride;
    cOpts.variantOverride = opts.variantOverride;
    cOpts.sizeOverride = opts.sizeOverride;
    cOpts.fpsOverride = opts.fpsOverride;
    cOpts.pointerModeOverride = opts.pointerModeOverride;
    cOpts.configPath = (opts.benchmark || opts.selfTest || opts.listThemes) ? std::filesystem::path{} : defaultConfigPath();
    cOpts.watchThemeDirs = (opts.benchmark || opts.selfTest || opts.listThemes) ? std::vector<std::filesystem::path>{} : themeSearchDirs();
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

        WNDCLASSEXW wcOv{};
        wcOv.cbSize = sizeof(wcOv);
        wcOv.lpfnWndProc = overlayWndProc;
        wcOv.hInstance = inst;
        wcOv.lpszClassName = kOverlayClass;
        RegisterClassExW(&wcOv);

        app.hwnd = CreateWindowExW(WS_EX_TOOLWINDOW, kHostClass, L"AnimatedCursor", WS_POPUP,
            0, 0, 1, 1, nullptr, nullptr, inst, &app);
        if (!app.hwnd || !app.charOverlay.init(inst, kOverlayClass, false) || !app.propOverlay.init(inst, kOverlayClass, true)) throw 2;

        app.timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
        if (!app.timer) app.timer = CreateWaitableTimerW(nullptr, FALSE, nullptr);
        if (!app.timer) throw 3;

        app.guard.init(true);
        app.ctrl.setNativeCursorBaselinePx(app.guard.nativeCursorLogicalPx());
        app.guard.setPointerScale(app.ctrl.config().pointerScale);
        app.guard.setAccentColor(app.ctrl.activeMeta().accentColor);
        if (!app.ctrl.config().paused) app.guard.applyPointerMode(app.ctrl.config().pointerMode, false);
        disableBackgroundTimerThrottling();
        app.setTimerPeriodActive(!app.ctrl.config().paused);

        RAWINPUTDEVICE dev{0x01, 0x02, RIDEV_INPUTSINK, app.hwnd};
        RegisterRawInputDevices(&dev, 1, sizeof(dev));
        g_activeHookApp = &app;
        app.mouseHook = SetWindowsHookExW(WH_MOUSE_LL, Win32App::lowLevelMouseProc, inst, 0);
        if (!app.mouseHook) {
            g_activeHookApp = nullptr;
        }
        RegisterHotKey(app.hwnd, kHotkeyPause, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'P');
        RegisterHotKey(app.hwnd, kHotkeySettings, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'S');
        app.settingsWin.init(inst, nullptr, app.ctrl.config().gpuRendering);
        app.applyGpuMode(app.ctrl.config().gpuRendering);
        if (opts.openSettings) app.settingsWin.show();

        app.tray.cbSize = sizeof(app.tray);
        app.tray.hWnd = app.hwnd;
        app.tray.uID = 1;
        app.tray.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
        app.tray.uCallbackMessage = kTrayMsg;
        app.refreshIconAndTip();
        Shell_NotifyIconW(NIM_ADD, &app.tray);

        double lastTick = steadySeconds() - 1.0 / 60.0;
        double lastUiTick = steadySeconds() - 1.0 / 60.0;
        double deadline = steadySeconds();
        double armed = -1.0;

        HANDLE waits[2]{app.timer, app.guard.guardProcessHandle()};
        DWORD waitCount = waits[1] ? 2 : 1;

        while (!app.quit) {
            MSG msg;
            for (int i = 0; i < 256 && PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE); ++i) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            if (app.quit) break;

            double now = steadySeconds();
            HotReloadEvents hrEvents = app.ctrl.pollHotReload(now);
            if (hrEvents.themesChanged || hrEvents.configChanged) {
                app.applyGpuMode(app.ctrl.config().gpuRendering);
                if (app.gpuDevice) app.gpuDevice->trimUnusedTextures();
                app.guard.setAccentColor(app.ctrl.activeMeta().accentColor);
                app.guard.setPointerScale(app.ctrl.config().pointerScale);
                if (app.ctrl.config().paused) {
                    app.guard.restore();
                    app.charOverlay.hide();
                    app.propOverlay.hide();
                } else {
                    app.guard.applyPointerMode(app.ctrl.config().pointerMode, false);
                }
                app.input.monitor = nullptr;
                app.refreshIconAndTip();
                app.forcePresent = true;
            }
            if (!app.ctrl.config().paused) {
                const double effMaxFps = std::max(30.0, std::min(static_cast<double>(app.ctrl.config().targetFps), app.input.monitorHz));
                const double minInt = 1.0 / effMaxFps;
                if (app.forcePresent) {
                    deadline = std::min(deadline, now);
                    app.forcePresent = false;
                    app.inputWake = false;
                } else if (app.inputWake) {
                    deadline = std::min(deadline, lastTick + minInt);
                    app.inputWake = false;
                }
                if (now >= deadline) {
                    double dt = clampf(static_cast<float>(now - lastTick), 0.001f, 0.1f);
                    bool monChanged = false;
                    InputSnapshot snap = app.input.snapshot(now, dt, app.hwnd, app.guard, monChanged);
                    if (monChanged) {
                        app.guard.setDisplayMetrics(snap.monitorRect, snap.dpiScale);
                        app.ctrl.setNativeCursorBaselinePx(app.guard.nativeCursorLogicalPx());
                        app.ctrl.setDisplayRefreshHz(app.input.monitorHz);
                        app.ctrl.onMonitorChanged(snap.monitorRect, snap.dpiScale, snap.cursorPos);
                    }
                    app.guard.applyPointerMode(app.ctrl.config().pointerMode, false);

                    FrameOutput fo = app.ctrl.stepFrame(snap, dt, app.charOverlay.isGpuActive());
                    bool gpuFailed = (app.charOverlay.isGpuActive() && app.gpuDevice && !app.gpuDevice->isAvailable());
                    if (!gpuFailed) {
                        if (fo.propReq.visible) {
                            if (!app.propOverlay.present(app.ctrl.propCanvas(), fo.propReq.screenX, fo.propReq.screenY, fo.propReq.alpha, fo.propReq.pixelsDirty) &&
                                app.propOverlay.isGpuActive()) {
                                gpuFailed = true;
                            }
                        } else {
                            app.propOverlay.hide();
                        }
                    }
                    if (!gpuFailed) {
                        if (fo.charReq.visible) {
                            if (app.charOverlay.isGpuActive() && app.ctrl.hasCharGpuScene()) {
                                if (!app.charOverlay.presentScene(app.ctrl.charGpuScene(), fo.charReq.screenX, fo.charReq.screenY, fo.charReq.pixelsDirty)) {
                                    gpuFailed = true;
                                }
                            } else if (!app.charOverlay.present(app.ctrl.charCanvas(), fo.charReq.screenX, fo.charReq.screenY, fo.charReq.alpha, fo.charReq.pixelsDirty) &&
                                       app.charOverlay.isGpuActive()) {
                                gpuFailed = true;
                            }
                        } else {
                            app.charOverlay.hide();
                        }
                    }
                    if (gpuFailed) {
                        app.applyGpuMode(false);
                        FrameOutput fb = app.ctrl.stepFrame(snap, 0.001, false);
                        if (fb.propReq.visible) app.propOverlay.present(app.ctrl.propCanvas(), fb.propReq.screenX, fb.propReq.screenY, fb.propReq.alpha, true);
                        else app.propOverlay.hide();
                        if (fb.charReq.visible) app.charOverlay.present(app.ctrl.charCanvas(), fb.charReq.screenX, fb.charReq.screenY, fb.charReq.alpha, true);
                        else app.charOverlay.hide();
                    }

                    if (now - app.lastTopmost >= 2.0) {
                        app.propOverlay.ensureTopmost();
                        app.charOverlay.ensureTopmost();
                        app.lastTopmost = now;
                    }
                    lastTick = now;
                    // Phase-locked deadline pacing (prevents beat-frequency drift against VSync).
                    double interval = std::max(minInt, fo.nextIntervalSec);
                    deadline += interval;
                    if (now - deadline > interval * 0.5) deadline = now + interval;
                    app.setTimerPeriodActive(interval <= 0.030);
                }
            } else {
                app.setTimerPeriodActive(false);
            }
            // Present ImGui settings AFTER the cursor companion frame so cursor smoothness always wins.
            double uiRemaining = 1.0;
            if (app.settingsWin.isVisible()) {
                double nowUi = steadySeconds();
                double uiElapsed = nowUi - lastUiTick;
                double uiTargetInt = std::max(1.0 / 60.0, app.settingsWin.desiredIntervalSec());
                if (uiElapsed >= uiTargetInt) {
                    double udt = clampf(static_cast<float>(uiElapsed), 0.008f, 0.05f);
                    auto uFlags = app.settingsWin.updateAndPresent(app.ctrl, udt);
                    lastUiTick = nowUi;
                    if (uFlags.hotUpdateRequested) {
                        StagedUpdateInfo upd = detectStagedUpdate();
                        std::filesystem::path staged = upd.available ? upd.stagedExe : executablePath();
                        std::filesystem::path themes = upd.available ? upd.stagedThemesDir : std::filesystem::path{};
                        std::string err;
                        app.guard.restore();
                        if (launchHotUpdate(staged, themes, true, &err)) {
                            app.quit = true;
                        } else if (!app.ctrl.config().paused) {
                            app.guard.applyPointerMode(app.ctrl.config().pointerMode, false);
                        }
                    }
                    if (uFlags.themeChanged || uFlags.variantChanged || uFlags.cosplayChanged || uFlags.reloadedThemes) {
                        if (app.gpuDevice) app.gpuDevice->trimUnusedTextures();
                        app.forcePresent = true;
                    }
                    if (uFlags.gpuModeToggled) {
                        app.applyGpuMode(app.ctrl.config().gpuRendering);
                        app.settingsWin.requestImmediateRedraw();
                        lastUiTick = 0.0;
                    }
                    if (uFlags.themeChanged || uFlags.reloadedThemes) {
                        app.guard.setAccentColor(app.ctrl.activeMeta().accentColor);
                        app.refreshIconAndTip();
                        app.forcePresent = true;
                    }
                    if (uFlags.pointerSizeChanged) {
                        app.guard.setPointerScale(app.ctrl.config().pointerScale);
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
                            app.forcePresent = true;
                        }
                        app.refreshIconAndTip();
                    }
                }
                double nextUiInt = std::max(1.0 / 60.0, app.settingsWin.desiredIntervalSec());
                uiRemaining = std::max(0.001, nextUiInt - (steadySeconds() - lastUiTick));
            }
            if (!app.ctrl.config().paused) {
                double cursorRemaining = std::max(0.0005, deadline - steadySeconds());
                double waitSec = app.settingsWin.isVisible()
                    ? std::min(uiRemaining, cursorRemaining)
                    : cursorRemaining;
                if (armed != deadline || app.settingsWin.isVisible()) {
                    LARGE_INTEGER due{};
                    due.QuadPart = -static_cast<LONGLONG>(std::ceil(waitSec * 1e7));
                    SetWaitableTimer(app.timer, &due, 0, nullptr, nullptr, FALSE);
                    armed = deadline;
                }
            } else {
                armed = -1.0;
                if (app.settingsWin.isVisible()) {
                    LARGE_INTEGER due{};
                    due.QuadPart = -static_cast<LONGLONG>(std::ceil(uiRemaining * 1e7));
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
