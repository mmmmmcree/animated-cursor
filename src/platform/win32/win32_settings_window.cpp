#include "win32_settings_window.h"

#include <shellscalingapi.h>
#include <windowsx.h>
#include <algorithm>
#include <chrono>
#include <cstring>

namespace ac::win32 {

namespace {
constexpr const wchar_t* kSettingsClass = L"AnimatedCursor.ImGuiSettings";
constexpr const wchar_t* kSettingsTitle = L"AnimatedCursor 设置面板";

double uiSteadySeconds() {
    using namespace std::chrono;
    static const auto start = steady_clock::now();
    return duration<double>(steady_clock::now() - start).count();
}

void queryMonitorMetrics(HMONITOR mon, RECT& outWork, UINT& outDpi) {
    outWork = RECT{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    outDpi = 96;
    if (!mon) return;
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(mon, &mi)) {
        outWork = mi.rcWork;
    }
    UINT dx = 96, dy = 96;
    if (SUCCEEDED(GetDpiForMonitor(mon, MDT_EFFECTIVE_DPI, &dx, &dy)) && dx > 0) {
        outDpi = dx;
    }
}

void adjustRectForDpi(RECT& rc, DWORD style, DWORD exStyle, UINT dpi) {
    using FnAdjust = BOOL(WINAPI*)(LPRECT, DWORD, BOOL, DWORD, UINT);
    static FnAdjust fn = []() -> FnAdjust {
        HMODULE u32 = GetModuleHandleW(L"user32.dll");
        return u32 ? reinterpret_cast<FnAdjust>(GetProcAddress(u32, "AdjustWindowRectExForDpi")) : nullptr;
    }();
    if (fn) fn(&rc, style, FALSE, exStyle, dpi);
    else AdjustWindowRectEx(&rc, style, FALSE, exStyle);
}
} // namespace

Win32SettingsWindow::~Win32SettingsWindow() {
    hide();
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
}

void Win32SettingsWindow::destroyBackBuffer() {
    if (memDc_ && oldBmp_) { SelectObject(memDc_, oldBmp_); oldBmp_ = nullptr; }
    if (dibBmp_) { DeleteObject(dibBmp_); dibBmp_ = nullptr; }
    if (memDc_) { DeleteDC(memDc_); memDc_ = nullptr; }
    dibBits_ = nullptr;
    dibW_ = 0;
    dibH_ = 0;
}

bool Win32SettingsWindow::ensureBackBuffer(int w, int h) {
    if (w <= 0 || h <= 0) return false;
    if (memDc_ && dibBmp_ && dibBits_ && dibW_ == w && dibH_ == h) return true;
    destroyBackBuffer();
    memDc_ = CreateCompatibleDC(nullptr);
    if (!memDc_) return false;
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    dibBmp_ = CreateDIBSection(memDc_, &bi, DIB_RGB_COLORS, &dibBits_, nullptr, 0);
    if (!dibBmp_ || !dibBits_) {
        destroyBackBuffer();
        return false;
    }
    oldBmp_ = SelectObject(memDc_, dibBmp_);
    dibW_ = w;
    dibH_ = h;
    return true;
}

void Win32SettingsWindow::markInputDirty() {
    lastUiInputSec_ = uiSteadySeconds();
    needsImmediatePresent_ = true;
}

double Win32SettingsWindow::desiredIntervalSec() const {
    if (!visible_) return 1.0;
    if (needsImmediatePresent_) return 0.0;
    double elapsed = uiSteadySeconds() - lastUiInputSec_;
    if (elapsed < 0.45) return 1.0 / 30.0;
    return 1.0 / 15.0;
}

bool Win32SettingsWindow::init(HINSTANCE instance, gpu::IGpuDevice* gpuDevice, bool gpuEnabled) {
    instance_ = instance;
    gpuDevice_ = gpuDevice;
    gpuEnabled_ = gpuEnabled;
    if (!classRegistered_) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = Win32SettingsWindow::wndProc;
        wc.hInstance = instance_;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = kSettingsClass;
        RegisterClassExW(&wc);
        classRegistered_ = true;
    }
    return true;
}

void Win32SettingsWindow::setGpuMode(gpu::IGpuDevice* gpuDevice, bool gpuEnabled) {
    gpuDevice_ = gpuDevice;
    gpuEnabled_ = gpuEnabled;
    if (!visible_ || !hwnd_) {
        gpuSurface_.reset();
        return;
    }
    if (gpuEnabled_ && gpuDevice_ && gpuDevice_->isAvailable()) {
        if (!gpuSurface_) {
            destroyBackBuffer();
            panel_.invalidateRendererTextures();
            gpuSurface_ = gpuDevice_->createUiSurface(hwnd_);
            if (gpuSurface_) {
                hwndBoundToDxgi_ = true;
            } else if (hwndBoundToDxgi_) {
                recreateWindowPreservingRect();
            }
        }
    } else {
        const bool wasGpu = (gpuSurface_ != nullptr);
        gpuSurface_.reset();
        if (wasGpu || hwndBoundToDxgi_) {
            recreateWindowPreservingRect();
            panel_.invalidateRendererTextures();
        }
    }
    markInputDirty();
}

bool Win32SettingsWindow::ensureWindow() {
    if (hwnd_) return true;
    POINT pt{};
    GetCursorPos(&pt);
    HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTOPRIMARY);
    RECT work{};
    UINT dpi = 96;
    queryMonitorMetrics(mon, work, dpi);
    auto m = ui::computeSettingsWindowMetrics(work.right - work.left, work.bottom - work.top, dpi / 96.0f);

    RECT rc{0, 0, m.clientWidth, m.clientHeight};
    adjustRectForDpi(rc, WS_OVERLAPPEDWINDOW, 0, dpi);
    int winW = rc.right - rc.left;
    int winH = rc.bottom - rc.top;
    int sx = work.left + ((work.right - work.left) - winW) / 2;
    int sy = work.top + ((work.bottom - work.top) - winH) / 2;

    hwnd_ = CreateWindowExW(
        0, kSettingsClass, kSettingsTitle,
        WS_OVERLAPPEDWINDOW, sx, sy, winW, winH,
        nullptr, nullptr, instance_, this);
    if (!hwnd_) return false;
    hwndBoundToDxgi_ = false;
    lastMonitor_ = mon;
    lastDpi_ = dpi;
    return true;
}

bool Win32SettingsWindow::recreateWindowPreservingRect() {
    if (!hwnd_) {
        hwndBoundToDxgi_ = false;
        return ensureWindow();
    }
    RECT wr{};
    GetWindowRect(hwnd_, &wr);
    const bool wasVisible = visible_;
    DestroyWindow(hwnd_);
    hwnd_ = nullptr;
    hwndBoundToDxgi_ = false;
    destroyBackBuffer();

    const int winW = std::max(1, static_cast<int>(wr.right - wr.left));
    const int winH = std::max(1, static_cast<int>(wr.bottom - wr.top));
    hwnd_ = CreateWindowExW(
        0, kSettingsClass, kSettingsTitle,
        WS_OVERLAPPEDWINDOW, wr.left, wr.top, winW, winH,
        nullptr, nullptr, instance_, this);
    if (!hwnd_) return false;
    if (wasVisible) {
        ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    }
    return true;
}

void Win32SettingsWindow::presentCpuCanvas() {
    const Canvas2D& c = panel_.canvas();
    if (c.width() <= 0 || c.height() <= 0) return;
    if (!ensureBackBuffer(c.width(), c.height())) return;
    std::memcpy(dibBits_, c.data(), c.byteSize());
    HDC hdc = GetDC(hwnd_);
    if (hdc) {
        BitBlt(hdc, 0, 0, c.width(), c.height(), memDc_, 0, 0, SRCCOPY);
        ReleaseDC(hwnd_, hdc);
    }
}

void Win32SettingsWindow::show() {
    if (!ensureWindow()) return;
    POINT pt{};
    GetCursorPos(&pt);
    HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    RECT work{};
    UINT dpi = 96;
    queryMonitorMetrics(mon, work, dpi);
    auto m = ui::computeSettingsWindowMetrics(work.right - work.left, work.bottom - work.top, dpi / 96.0f);

    if (!panel_.isInitialized()) {
        panel_.init(m.clientWidth, m.clientHeight, m.uiScale);
    } else if (mon != lastMonitor_ || dpi != lastDpi_) {
        panel_.setUiScale(m.uiScale);
        panel_.onResize(m.clientWidth, m.clientHeight);
    }
    if (mon != lastMonitor_ || dpi != lastDpi_) {
        RECT rc{0, 0, m.clientWidth, m.clientHeight};
        adjustRectForDpi(rc, WS_OVERLAPPEDWINDOW, 0, dpi);
        int winW = rc.right - rc.left;
        int winH = rc.bottom - rc.top;
        int sx = work.left + ((work.right - work.left) - winW) / 2;
        int sy = work.top + ((work.bottom - work.top) - winH) / 2;
        SetWindowPos(hwnd_, nullptr, sx, sy, winW, winH, SWP_NOZORDER | SWP_NOACTIVATE);
        lastMonitor_ = mon;
        lastDpi_ = dpi;
    }

    if (gpuEnabled_ && gpuDevice_ && gpuDevice_->isAvailable()) {
        if (!gpuSurface_) {
            destroyBackBuffer();
            panel_.invalidateRendererTextures();
            gpuSurface_ = gpuDevice_->createUiSurface(hwnd_);
            if (gpuSurface_) {
                hwndBoundToDxgi_ = true;
            } else if (hwndBoundToDxgi_) {
                recreateWindowPreservingRect();
            }
        }
    } else {
        gpuSurface_.reset();
        if (hwndBoundToDxgi_) {
            recreateWindowPreservingRect();
            panel_.invalidateRendererTextures();
        }
    }

    if (!hwnd_) return;
    ShowWindow(hwnd_, SW_SHOWNORMAL);
    SetForegroundWindow(hwnd_);
    visible_ = true;
    markInputDirty();
}

void Win32SettingsWindow::hide() {
    if (hwnd_ && visible_) {
        ShowWindow(hwnd_, SW_HIDE);
    }
    visible_ = false;
    // Immediately reclaim ImGui context, CJK font atlas, preview theme, DIB, and GPU swapchain!
    gpuSurface_.reset();
    destroyBackBuffer();
    panel_.shutdown();
}

void Win32SettingsWindow::toggle() {
    if (visible_) hide();
    else show();
}

ui::SettingsActionFlags Win32SettingsWindow::updateAndPresent(AppController& ctrl, double dt) {
    ui::SettingsActionFlags flags{};
    if (!hwnd_ || !visible_ || IsIconic(hwnd_)) return flags;

    RECT rc{};
    if (!GetClientRect(hwnd_, &rc)) return flags;
    const int cw = static_cast<int>(rc.right - rc.left);
    const int ch = static_cast<int>(rc.bottom - rc.top);
    if (cw <= 0 || ch <= 0) return flags;
    panel_.onResize(cw, ch);

    if (gpuSurface_) {
        ImDrawData* drawData = nullptr;
        flags = panel_.buildFrame(ctrl, dt, drawData);
        needsImmediatePresent_ = false;
        if (flags.closeRequested) {
            hide();
            return flags;
        }
        if (!drawData) return flags;
        gpuSurface_->resize(cw, ch);
        if (gpuSurface_->renderImGui(drawData, &panel_.previewCanvas(),
                                     ui::SettingsPanel::previewTextureId(),
                                     0xFF1C1923u, panel_.previewRevision())) {
            hwndBoundToDxgi_ = true;
            return flags;
        }
        // Seamless CPU fallback: tear down swapchain, recreate non-DXGI HWND, re-register textures,
        // and rebuild a fresh frame on CPU so baked ImDrawCmd texture IDs match ImguiSwRenderer!
        gpuSurface_.reset();
        if (!recreateWindowPreservingRect()) return flags;
        panel_.invalidateRendererTextures();
        auto cpuFlags = panel_.renderFrame(ctrl, 0.001);
        flags.themeChanged |= cpuFlags.themeChanged;
        flags.variantChanged |= cpuFlags.variantChanged;
        flags.cosplayChanged |= cpuFlags.cosplayChanged;
        flags.pointerModeChanged |= cpuFlags.pointerModeChanged;
        flags.pointerSizeChanged |= cpuFlags.pointerSizeChanged;
        flags.gpuModeToggled |= cpuFlags.gpuModeToggled;
        flags.pauseToggled |= cpuFlags.pauseToggled;
        flags.reloadedThemes |= cpuFlags.reloadedThemes;
        flags.hotUpdateRequested |= cpuFlags.hotUpdateRequested;
        flags.startupToggled |= cpuFlags.startupToggled;
        flags.closeRequested |= cpuFlags.closeRequested;
        presentCpuCanvas();
        return flags;
    }

    flags = panel_.renderFrame(ctrl, dt);
    needsImmediatePresent_ = false;
    if (flags.closeRequested) {
        hide();
        return flags;
    }

    presentCpuCanvas();
    return flags;
}

LRESULT CALLBACK Win32SettingsWindow::wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    Win32SettingsWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        self = reinterpret_cast<Win32SettingsWindow*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    } else {
        self = reinterpret_cast<Win32SettingsWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) return self->handleMsg(hwnd, msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT Win32SettingsWindow::handleMsg(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_MOUSEMOVE:
        panel_.onMouseMove(static_cast<float>(GET_X_LPARAM(lp)), static_cast<float>(GET_Y_LPARAM(lp)));
        markInputDirty();
        return 0;
    case WM_LBUTTONDOWN: SetCapture(hwnd); panel_.onMouseButton(0, true); markInputDirty(); return 0;
    case WM_LBUTTONUP:
        if (GetCapture() == hwnd) ReleaseCapture();
        panel_.onMouseButton(0, false);
        markInputDirty();
        return 0;
    case WM_CAPTURECHANGED:
        panel_.onMouseButton(0, false);
        markInputDirty();
        return 0;
    case WM_RBUTTONDOWN: panel_.onMouseButton(1, true); markInputDirty(); return 0;
    case WM_RBUTTONUP: panel_.onMouseButton(1, false); markInputDirty(); return 0;
    case WM_MBUTTONDOWN: panel_.onMouseButton(2, true); markInputDirty(); return 0;
    case WM_MBUTTONUP: panel_.onMouseButton(2, false); markInputDirty(); return 0;
    case WM_MOUSEWHEEL:
        panel_.onMouseWheel(0.0f, static_cast<float>(GET_WHEEL_DELTA_WPARAM(wp)) / WHEEL_DELTA);
        markInputDirty();
        return 0;
    case WM_MOUSEHWHEEL:
        panel_.onMouseWheel(static_cast<float>(GET_WHEEL_DELTA_WPARAM(wp)) / WHEEL_DELTA, 0.0f);
        markInputDirty();
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        BeginPaint(hwnd, &ps);
        EndPaint(hwnd, &ps);
        markInputDirty();
        return 0;
    }
    case WM_GETMINMAXINFO: {
        auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
        if (mmi) {
            UINT dpi = lastDpi_ > 0 ? lastDpi_ : 96;
            RECT minRc{0, 0, 540, 460};
            adjustRectForDpi(minRc, WS_OVERLAPPEDWINDOW, 0, dpi);
            int minW = std::max(320, static_cast<int>(minRc.right - minRc.left));
            int minH = std::max(280, static_cast<int>(minRc.bottom - minRc.top));
            if (lastMonitor_) {
                RECT work{};
                UINT monDpi = dpi;
                queryMonitorMetrics(lastMonitor_, work, monDpi);
                minW = std::min(minW, std::max(320, static_cast<int>(work.right - work.left)));
                minH = std::min(minH, std::max(280, static_cast<int>(work.bottom - work.top)));
            }
            mmi->ptMinTrackSize.x = minW;
            mmi->ptMinTrackSize.y = minH;
        }
        return 0;
    }
    case WM_SIZE:
        if (wp != SIZE_MINIMIZED) {
            panel_.onResize(LOWORD(lp), HIWORD(lp));
            markInputDirty();
        }
        return 0;
    case WM_DPICHANGED: {
        UINT newDpi = HIWORD(wp);
        if (newDpi == 0) newDpi = 96;
        const RECT* suggested = reinterpret_cast<const RECT*>(lp);
        HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
        RECT work{};
        UINT monDpi = newDpi;
        queryMonitorMetrics(mon, work, monDpi);
        auto m = ui::computeSettingsWindowMetrics(work.right - work.left, work.bottom - work.top, newDpi / 96.0f);
        panel_.setUiScale(m.uiScale);
        panel_.onResize(m.clientWidth, m.clientHeight);
        RECT rc{0, 0, m.clientWidth, m.clientHeight};
        adjustRectForDpi(rc, WS_OVERLAPPEDWINDOW, 0, newDpi);
        int winW = rc.right - rc.left;
        int winH = rc.bottom - rc.top;
        int nx = suggested ? suggested->left : (work.left + ((work.right - work.left) - winW) / 2);
        int ny = suggested ? suggested->top : (work.top + ((work.bottom - work.top) - winH) / 2);
        nx = std::clamp(nx, static_cast<int>(work.left), std::max(static_cast<int>(work.left), static_cast<int>(work.right) - winW));
        ny = std::clamp(ny, static_cast<int>(work.top), std::max(static_cast<int>(work.top), static_cast<int>(work.bottom) - winH));
        SetWindowPos(hwnd, nullptr, nx, ny, winW, winH, SWP_NOZORDER | SWP_NOACTIVATE);
        lastMonitor_ = mon;
        lastDpi_ = newDpi;
        markInputDirty();
        return 0;
    }
    case WM_CLOSE:
        hide();
        return 0;
    default:
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

} // namespace ac::win32
