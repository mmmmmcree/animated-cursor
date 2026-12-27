#include "win32_settings_window.h"

#include <windowsx.h>
#include <algorithm>

namespace ac::win32 {

namespace {
constexpr const wchar_t* kSettingsClass = L"AnimatedCursor.ImGuiSettings";
}

Win32SettingsWindow::~Win32SettingsWindow() {
    panel_.shutdown();
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
}

bool Win32SettingsWindow::init(HINSTANCE instance) {
    if (initialized_) return true;
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = Win32SettingsWindow::wndProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kSettingsClass;
    RegisterClassExW(&wc);

    RECT rc{0, 0, 790, 590};
    AdjustWindowRectEx(&rc, WS_OVERLAPPEDWINDOW, FALSE, 0);
    int winW = rc.right - rc.left;
    int winH = rc.bottom - rc.top;
    int sx = (GetSystemMetrics(SM_CXSCREEN) - winW) / 2;
    int sy = (GetSystemMetrics(SM_CYSCREEN) - winH) / 2;

    hwnd_ = CreateWindowExW(
        0, kSettingsClass, L"AnimatedCursor 设置面板 (Dear ImGui)",
        WS_OVERLAPPEDWINDOW, sx, sy, winW, winH,
        nullptr, nullptr, instance, this);
    if (!hwnd_) return false;

    panel_.init(790, 590);
    initialized_ = true;
    return true;
}

void Win32SettingsWindow::show() {
    if (!hwnd_) return;
    ShowWindow(hwnd_, SW_SHOWNORMAL);
    SetForegroundWindow(hwnd_);
    visible_ = true;
}

void Win32SettingsWindow::hide() {
    if (!hwnd_) return;
    ShowWindow(hwnd_, SW_HIDE);
    visible_ = false;
}

void Win32SettingsWindow::toggle() {
    if (visible_) hide();
    else show();
}

ui::SettingsActionFlags Win32SettingsWindow::updateAndPresent(AppController& ctrl, double dt) {
    ui::SettingsActionFlags flags{};
    if (!hwnd_ || !visible_) return flags;

    RECT rc{};
    GetClientRect(hwnd_, &rc);
    int cw = std::max(480, static_cast<int>(rc.right - rc.left));
    int ch = std::max(360, static_cast<int>(rc.bottom - rc.top));
    panel_.onResize(cw, ch);

    flags = panel_.renderFrame(ctrl, dt);
    if (flags.closeRequested) {
        hide();
        return flags;
    }

    const Canvas2D& c = panel_.canvas();
    HDC hdc = GetDC(hwnd_);
    if (hdc) {
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = c.width();
        bi.bmiHeader.biHeight = -c.height();
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        SetDIBitsToDevice(hdc, 0, 0, c.width(), c.height(), 0, 0, 0, c.height(), c.data(), &bi, DIB_RGB_COLORS);
        ReleaseDC(hwnd_, hdc);
    }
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
        return 0;
    case WM_LBUTTONDOWN: SetCapture(hwnd); panel_.onMouseButton(0, true); return 0;
    case WM_LBUTTONUP: ReleaseCapture(); panel_.onMouseButton(0, false); return 0;
    case WM_RBUTTONDOWN: panel_.onMouseButton(1, true); return 0;
    case WM_RBUTTONUP: panel_.onMouseButton(1, false); return 0;
    case WM_MBUTTONDOWN: panel_.onMouseButton(2, true); return 0;
    case WM_MBUTTONUP: panel_.onMouseButton(2, false); return 0;
    case WM_MOUSEWHEEL:
        panel_.onMouseWheel(0.0f, static_cast<float>(GET_WHEEL_DELTA_WPARAM(wp)) / WHEEL_DELTA);
        return 0;
    case WM_SIZE:
        if (wp != SIZE_MINIMIZED) {
            panel_.onResize(LOWORD(lp), HIWORD(lp));
        }
        return 0;
    case WM_CLOSE:
        hide();
        return 0;
    default:
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

} // namespace ac::win32
