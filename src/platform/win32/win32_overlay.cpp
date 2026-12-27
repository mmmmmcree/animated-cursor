#include "win32_overlay.h"

#include <algorithm>
#include <cstring>

namespace ac::win32 {

Win32Overlay::~Win32Overlay() {
    destroySurface();
    if (memDC_) { DeleteDC(memDC_); memDC_ = nullptr; }
    if (hwnd_) { DestroyWindow(hwnd_); hwnd_ = nullptr; }
}

bool Win32Overlay::init(HINSTANCE instance, const wchar_t* className) {
    DWORD exStyle = WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
    hwnd_ = CreateWindowExW(exStyle, className, L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, instance, nullptr);
    if (!hwnd_) return false;
    memDC_ = CreateCompatibleDC(nullptr);
    return memDC_ != nullptr;
}

void Win32Overlay::destroySurface() {
    if (memDC_ && oldBmp_) { SelectObject(memDC_, oldBmp_); oldBmp_ = nullptr; }
    if (dib_) { DeleteObject(dib_); dib_ = nullptr; }
    bits_ = nullptr;
    width_ = height_ = 0;
}

bool Win32Overlay::ensureSurface(int w, int h) {
    w = std::max(1, w);
    h = std::max(1, h);
    if (dib_ && w == width_ && h == height_) return true;
    destroySurface();

    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void* ptr = nullptr;
    dib_ = CreateDIBSection(memDC_, &bi, DIB_RGB_COLORS, &ptr, nullptr, 0);
    if (!dib_ || !ptr) return false;
    bits_ = static_cast<uint8_t*>(ptr);
    oldBmp_ = SelectObject(memDC_, dib_);
    width_ = w;
    height_ = h;
    return true;
}

void Win32Overlay::present(const Canvas2D& canvas, int screenX, int screenY, uint8_t globalAlpha) {
    if (!hwnd_ || !memDC_ || canvas.width() <= 0 || canvas.height() <= 0) return;
    if (!ensureSurface(canvas.width(), canvas.height())) return;
    std::memcpy(bits_, canvas.data(), canvas.byteSize());

    POINT ptDst{screenX, screenY};
    SIZE sz{width_, height_};
    POINT ptSrc{0, 0};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, globalAlpha, AC_SRC_ALPHA};
    UpdateLayeredWindow(hwnd_, nullptr, &ptDst, &sz, memDC_, &ptSrc, 0, &blend, ULW_ALPHA);
    if (!visible_) {
        ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
        visible_ = true;
    }
}

void Win32Overlay::hide() {
    if (hwnd_ && visible_) {
        ShowWindow(hwnd_, SW_HIDE);
        visible_ = false;
    }
}

void Win32Overlay::ensureTopmost() {
    if (hwnd_ && visible_) {
        SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
    }
}

} // namespace ac::win32
