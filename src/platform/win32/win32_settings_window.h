#pragma once

#include "core/app_controller.h"
#include "ui/settings_panel.h"
#include <windows.h>

namespace ac::win32 {

class Win32SettingsWindow {
public:
    Win32SettingsWindow() = default;
    ~Win32SettingsWindow();

    Win32SettingsWindow(const Win32SettingsWindow&) = delete;
    Win32SettingsWindow& operator=(const Win32SettingsWindow&) = delete;

    bool init(HINSTANCE instance);
    void show();
    void hide();
    void toggle();
    bool isVisible() const { return visible_; }

    ui::SettingsActionFlags updateAndPresent(AppController& ctrl, double dt);

private:
    static LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT handleMsg(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

    HWND hwnd_ = nullptr;
    bool visible_ = false;
    bool initialized_ = false;
    ui::SettingsPanel panel_;
};

} // namespace ac::win32
