#pragma once

#include "core/app_controller.h"
#include "gpu/gpu_device.h"
#include "ui/settings_panel.h"
#include <windows.h>
#include <memory>

namespace ac::win32 {

class Win32SettingsWindow {
public:
    Win32SettingsWindow() = default;
    ~Win32SettingsWindow();

    Win32SettingsWindow(const Win32SettingsWindow&) = delete;
    Win32SettingsWindow& operator=(const Win32SettingsWindow&) = delete;

    // Lazy init: only registers window class & stores GPU config (zero RAM allocated until show()!).
    bool init(HINSTANCE instance, gpu::IGpuDevice* gpuDevice = nullptr, bool gpuEnabled = true);
    void setGpuMode(gpu::IGpuDevice* gpuDevice, bool gpuEnabled);
    void show();
    void hide();
    void toggle();
    bool isVisible() const { return visible_; }
    double desiredIntervalSec() const;
    void requestImmediateRedraw() { markInputDirty(); }

    ui::SettingsActionFlags updateAndPresent(AppController& ctrl, double dt);

private:
    static LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT handleMsg(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    bool ensureWindow();
    bool recreateWindowPreservingRect();
    bool ensureBackBuffer(int w, int h);
    void destroyBackBuffer();
    void presentCpuCanvas();
    void markInputDirty();

    HINSTANCE instance_ = nullptr;
    gpu::IGpuDevice* gpuDevice_ = nullptr;
    bool gpuEnabled_ = true;
    std::unique_ptr<gpu::IGpuUiSurface> gpuSurface_;

    HWND hwnd_ = nullptr;
    HDC memDc_ = nullptr;
    HBITMAP dibBmp_ = nullptr;
    HGDIOBJ oldBmp_ = nullptr;
    void* dibBits_ = nullptr;
    int dibW_ = 0;
    int dibH_ = 0;
    HMONITOR lastMonitor_ = nullptr;
    UINT lastDpi_ = 96;
    double lastUiInputSec_ = -10.0;
    bool needsImmediatePresent_ = true;
    bool visible_ = false;
    bool classRegistered_ = false;
    bool hwndBoundToDxgi_ = false;
    ui::SettingsPanel panel_;
};

} // namespace ac::win32
