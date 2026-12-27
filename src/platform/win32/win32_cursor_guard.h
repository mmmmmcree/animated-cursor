#pragma once

#include "core/types.h"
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
    void setAccentColor(ColorF color);
    void applyPointerMode(PointerMode mode, bool hideTemporarilyForDrag);
    void restore();

    HANDLE guardProcessHandle() const { return guardProcess_; }
    CursorSemantic detectSemanticCursor() const;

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
    HCURSOR dotCursor_ = nullptr;
    HCURSOR arrowCursor_ = nullptr;
    HCURSOR blankCursor_ = nullptr;

    int currentAppliedState_ = 0; // 0=system, 1=dot, 2=arrow, 3=blank
    bool systemCursorsCustomized_ = false;
    std::unordered_map<HCURSOR, CursorSemantic> semanticMap_;
};

} // namespace ac::win32
