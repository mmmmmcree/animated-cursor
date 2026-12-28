#pragma once

#include "core/cursor_sprites.h"
#include "core/types.h"
#include <array>
#include <windows.h>
#include <unordered_map>

namespace ac::win32 {

bool restoreSystemCursorsImpl();
int runCursorGuardProcess(const wchar_t* cmdLine);

class Win32CursorGuard {
public:
    Win32CursorGuard() = default;
    ~Win32CursorGuard();

    Win32CursorGuard(const Win32CursorGuard&) = delete;
    Win32CursorGuard& operator=(const Win32CursorGuard&) = delete;

    bool init(bool enableWatchdog = true);
    void setDisplayMetrics(const RectI& monitorRect, float dpiScale);
    void setPointerScale(float scale);
    int nativeCursorLogicalPx() const { return nativeCursorLogicalPx_; }
    int cursorSize() const { return cursorSize_; }
    void setAccentColor(ColorF color);
    void applyPointerMode(PointerMode mode, bool hideTemporarilyForDrag);
    void restore();

    HANDLE guardProcessHandle() const { return guardProcess_; }
    void queryCursorStatus(CursorSemantic& outSemantic, bool& outRawVisible, bool& outSuppressed) const;
    CursorSemantic detectSemanticCursor() const;
    bool isSystemCursorVisible() const;

    static HICON createThemedTrayIcon(ColorF accent);

private:
    void rebuildCursors();
    void destroyCursors();
    void refreshSystemCursorMap();

    HCURSOR makeCursorFromPixels(int size, int hotX, int hotY, const std::vector<uint8_t>& pbgra) const;
    HCURSOR makeBlankCursor() const;

    HANDLE activeEvent_ = nullptr;
    HANDLE guardProcess_ = nullptr;

    ColorF accent_ = ColorF::fromHex(0xFF8FAB);
    static constexpr size_t kSlotCount = static_cast<size_t>(SystemCursorSlot::Count);
    std::array<HCURSOR, kSlotCount> dotCursors_{};
    std::array<HCURSOR, kSlotCount> arrowCursors_{};
    HCURSOR blankCursor_ = nullptr;

    int cursorSize_ = 32;
    int nativeCursorLogicalPx_ = 32;
    float pointerScale_ = 1.0f;
    RectI lastMonitorRect_{0, 0, 1920, 1080};
    float lastDpiScale_ = 1.0f;
    bool initializedCursors_ = false;
    int currentAppliedState_ = 0; // 0=system, 1=dot, 2=arrow, 3=blank
    bool systemCursorsCustomized_ = false;
    std::unordered_map<HCURSOR, CursorSemantic> semanticMap_;
};

} // namespace ac::win32
