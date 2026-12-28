#pragma once

#include "core/canvas2d.h"
#include "gpu/gpu_device.h"
#include <windows.h>
#include <cstdint>
#include <memory>

namespace ac::win32 {

class Win32Overlay {
public:
    Win32Overlay() = default;
    ~Win32Overlay();

    Win32Overlay(const Win32Overlay&) = delete;
    Win32Overlay& operator=(const Win32Overlay&) = delete;

    bool init(HINSTANCE instance, const wchar_t* className, bool releaseOnHide = false);
    bool setGpuMode(gpu::IGpuDevice* device, bool enable);
    bool isGpuActive() const { return gpuSurface_ != nullptr; }

    bool presentScene(const gpu::GpuFrameScene& scene, int screenX, int screenY, bool pixelsDirty = true);
    bool present(const Canvas2D& canvas, int screenX, int screenY, uint8_t globalAlpha, bool pixelsDirty = true);
    void hide();
    void ensureTopmost();

private:
    bool ensureCpuWindow();
    void destroyCpuWindow();
    bool ensureSurface(int w, int h);
    void destroySurface();

    HINSTANCE instance_ = nullptr;
    const wchar_t* className_ = nullptr;
    bool releaseOnHide_ = false;

    std::unique_ptr<gpu::IGpuOverlaySurface> gpuSurface_;

    HWND hwnd_ = nullptr;
    HDC memDC_ = nullptr;
    HBITMAP dib_ = nullptr;
    HGDIOBJ oldBmp_ = nullptr;
    uint8_t* bits_ = nullptr;
    int width_ = 0;
    int height_ = 0;
    int lastScreenX_ = 0;
    int lastScreenY_ = 0;
    uint8_t lastAlpha_ = 255;
    bool visible_ = false;
};

} // namespace ac::win32
