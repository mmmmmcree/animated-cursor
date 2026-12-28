#include "win32_overlay.h"

#include <algorithm>
#include <cstring>

namespace ac::win32 {

Win32Overlay::~Win32Overlay() {
    gpuSurface_.reset();
    destroyCpuWindow();
}

bool Win32Overlay::init(HINSTANCE instance, const wchar_t* className, bool releaseOnHide) {
    instance_ = instance;
    className_ = className;
    releaseOnHide_ = releaseOnHide;
    return instance_ != nullptr && className_ != nullptr;
}

bool Win32Overlay::ensureCpuWindow() {
    if (hwnd_ && memDC_) return true;
    destroyCpuWindow();
    DWORD exStyle = WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
    hwnd_ = CreateWindowExW(exStyle, className_, L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, instance_, nullptr);
    if (!hwnd_) return false;
    memDC_ = CreateCompatibleDC(nullptr);
    if (!memDC_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
        return false;
    }
    return true;
}

void Win32Overlay::destroyCpuWindow() {
    destroySurface();
    if (memDC_) { DeleteDC(memDC_); memDC_ = nullptr; }
    if (hwnd_) { DestroyWindow(hwnd_); hwnd_ = nullptr; }
    visible_ = false;
}

bool Win32Overlay::setGpuMode(gpu::IGpuDevice* device, bool enable) {
    if (enable && device && device->isAvailable()) {
        if (gpuSurface_) return true;
        auto next = device->createOverlaySurface(instance_, className_, releaseOnHide_);
        if (next) {
            destroyCpuWindow();
            gpuSurface_ = std::move(next);
            return true;
        }
    }
    gpuSurface_.reset();
    return false;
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

bool Win32Overlay::presentScene(const gpu::GpuFrameScene& scene, int screenX, int screenY, bool pixelsDirty) {
    if (!gpuSurface_) return false;
    return gpuSurface_->presentScene(scene, screenX, screenY, pixelsDirty);
}

bool Win32Overlay::present(const Canvas2D& canvas, int screenX, int screenY, uint8_t globalAlpha, bool pixelsDirty) {
    if (canvas.width() <= 0 || canvas.height() <= 0) return true;
    if (gpuSurface_) {
        return gpuSurface_->presentCanvas(canvas, screenX, screenY, globalAlpha, pixelsDirty);
    }
    if (!ensureCpuWindow()) return false;
    const bool sizeChanged = (!dib_ || canvas.width() != width_ || canvas.height() != height_);
    if (!sizeChanged && visible_ && !pixelsDirty) {
        if (screenX == lastScreenX_ && screenY == lastScreenY_ && globalAlpha == lastAlpha_) {
            return true;
        }
        if (globalAlpha == lastAlpha_) {
            POINT ptDst{screenX, screenY};
            UpdateLayeredWindow(hwnd_, nullptr, &ptDst, nullptr, nullptr, nullptr, 0, nullptr, 0);
            lastScreenX_ = screenX;
            lastScreenY_ = screenY;
            return true;
        }
    }
    if (!ensureSurface(canvas.width(), canvas.height())) return false;
    if (pixelsDirty || sizeChanged) {
        std::memcpy(bits_, canvas.data(), canvas.byteSize());
    }

    POINT ptDst{screenX, screenY};
    SIZE sz{width_, height_};
    POINT ptSrc{0, 0};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, globalAlpha, AC_SRC_ALPHA};
    UpdateLayeredWindow(hwnd_, nullptr, &ptDst, &sz, memDC_, &ptSrc, 0, &blend, ULW_ALPHA);
    lastScreenX_ = screenX;
    lastScreenY_ = screenY;
    lastAlpha_ = globalAlpha;
    if (!visible_) {
        ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
        visible_ = true;
    }
    return true;
}

void Win32Overlay::hide() {
    if (gpuSurface_) {
        gpuSurface_->hide();
        return;
    }
    if (hwnd_ && visible_) {
        ShowWindow(hwnd_, SW_HIDE);
        visible_ = false;
    }
    if (releaseOnHide_) {
        destroySurface();
    }
}

void Win32Overlay::ensureTopmost() {
    if (gpuSurface_) {
        gpuSurface_->ensureTopmost();
        return;
    }
    if (!hwnd_ || !visible_) return;
    HWND prev = GetWindow(hwnd_, GW_HWNDPREV);
    if (!prev) return;
    if ((GetWindowLongPtrW(prev, GWL_EXSTYLE) & WS_EX_TOPMOST) == 0) return;
    SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}

} // namespace ac::win32
