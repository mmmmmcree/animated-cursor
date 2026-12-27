#pragma once

#include "core/canvas2d.h"
#include <windows.h>
#include <cstdint>

namespace ac::win32 {

class Win32Overlay {
public:
    Win32Overlay() = default;
    ~Win32Overlay();

    Win32Overlay(const Win32Overlay&) = delete;
    Win32Overlay& operator=(const Win32Overlay&) = delete;

    bool init(HINSTANCE instance, const wchar_t* className);
    void present(const Canvas2D& canvas, int screenX, int screenY, uint8_t globalAlpha);
    void hide();
    void ensureTopmost();

private:
    bool ensureSurface(int w, int h);
    void destroySurface();

    HWND hwnd_ = nullptr;
    HDC memDC_ = nullptr;
    HBITMAP dib_ = nullptr;
    HGDIOBJ oldBmp_ = nullptr;
    uint8_t* bits_ = nullptr;
    int width_ = 0;
    int height_ = 0;
    bool visible_ = false;
};

} // namespace ac::win32
