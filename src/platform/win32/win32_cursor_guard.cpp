#include "win32_cursor_guard.h"

#include "core/canvas2d.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace ac::win32 {

namespace {

constexpr int kStandardCursorIds[] = {
    32512, 32513, 32514, 32515, 32516,
    32642, 32643, 32644, 32645, 32646,
    32648, 32649, 32650, 32651
};

CursorSemantic idToSemantic(int id) {
    switch (id) {
    case 32512: return CursorSemantic::Arrow;
    case 32513: return CursorSemantic::IBeam;
    case 32514: return CursorSemantic::Wait;
    case 32515: return CursorSemantic::Cross;
    case 32642:
    case 32643:
    case 32644:
    case 32645:
    case 32646: return CursorSemantic::Resize;
    case 32648: return CursorSemantic::No;
    case 32649: return CursorSemantic::Hand;
    case 32650: return CursorSemantic::AppStarting;
    case 32651: return CursorSemantic::Help;
    default: return CursorSemantic::Unknown;
    }
}

} // namespace

bool restoreSystemCursorsImpl() {
    return SystemParametersInfoW(SPI_SETCURSORS, 0, nullptr, 0) != FALSE;
}

int runCursorGuardProcess(const wchar_t* cmdLine) {
    unsigned long long pVal = 0;
    unsigned long long aVal = 0;
    if (swscanf_s(cmdLine, L"--guard %llx %llx", &pVal, &aVal) != 2) return 1;
    HANDLE parent = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(pVal));
    HANDLE active = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(aVal));
    if (!parent || !active) return 1;

    if (WaitForSingleObject(parent, INFINITE) == WAIT_OBJECT_0 &&
        WaitForSingleObject(active, 0) == WAIT_OBJECT_0) {
        restoreSystemCursorsImpl();
    }
    CloseHandle(parent);
    CloseHandle(active);
    return 0;
}

Win32CursorGuard::~Win32CursorGuard() {
    restore();
    destroyCursors();
    if (guardProcess_) { CloseHandle(guardProcess_); guardProcess_ = nullptr; }
    if (activeEvent_) { CloseHandle(activeEvent_); activeEvent_ = nullptr; }
}

bool Win32CursorGuard::init(bool enableWatchdog) {
    refreshSystemCursorMap();
    rebuildCursors();
    if (!enableWatchdog) return true;

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    activeEvent_ = CreateEventW(&sa, TRUE, FALSE, nullptr);
    HANDLE parent = OpenProcess(SYNCHRONIZE, TRUE, GetCurrentProcessId());
    if (!activeEvent_ || !parent) {
        if (parent) CloseHandle(parent);
        return false;
    }

    wchar_t exe[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    wchar_t cmd[2 * MAX_PATH + 64]{};
    swprintf_s(cmd, L"\"%s\" --guard %llx %llx",
        exe,
        static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(parent)),
        static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(activeEvent_)));

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    BOOL ok = CreateProcessW(exe, cmd, nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(parent);
    if (!ok) return false;
    CloseHandle(pi.hThread);
    guardProcess_ = pi.hProcess;
    return true;
}

void Win32CursorGuard::refreshSystemCursorMap() {
    semanticMap_.clear();
    for (int id : kStandardCursorIds) {
        HCURSOR h = static_cast<HCURSOR>(LoadImageW(nullptr, MAKEINTRESOURCEW(id), IMAGE_CURSOR, 0, 0, LR_SHARED));
        if (h) semanticMap_[h] = idToSemantic(id);
    }
}

CursorSemantic Win32CursorGuard::detectSemanticCursor() const {
    if (systemCursorsCustomized_) return CursorSemantic::Unknown;
    CURSORINFO ci{};
    ci.cbSize = sizeof(ci);
    if (!GetCursorInfo(&ci) || !(ci.flags & CURSOR_SHOWING) || !ci.hCursor) return CursorSemantic::Unknown;
    auto it = semanticMap_.find(ci.hCursor);
    return (it != semanticMap_.end()) ? it->second : CursorSemantic::Unknown;
}

void Win32CursorGuard::destroyCursors() {
    if (dotCursor_) { DestroyCursor(dotCursor_); dotCursor_ = nullptr; }
    if (arrowCursor_) { DestroyCursor(arrowCursor_); arrowCursor_ = nullptr; }
    if (blankCursor_) { DestroyCursor(blankCursor_); blankCursor_ = nullptr; }
}

HCURSOR Win32CursorGuard::makeCursorFromPixels(int size, int hotX, int hotY, const std::vector<uint8_t>& pbgra) const {
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = size;
    bi.bmiHeader.biHeight = -size;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void* data = nullptr;
    HBITMAP colorBmp = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &data, nullptr, 0);
    HBITMAP maskBmp = CreateBitmap(size, size, 1, 1, nullptr);
    if (!colorBmp || !maskBmp || !data) {
        if (colorBmp) DeleteObject(colorBmp);
        if (maskBmp) DeleteObject(maskBmp);
        return nullptr;
    }
    std::memcpy(data, pbgra.data(), std::min(pbgra.size(), static_cast<size_t>(size) * size * 4));
    HDC dc = CreateCompatibleDC(nullptr);
    HGDIOBJ old = SelectObject(dc, maskBmp);
    PatBlt(dc, 0, 0, size, size, BLACKNESS);
    SelectObject(dc, old);
    DeleteDC(dc);

    ICONINFO ii{};
    ii.fIcon = FALSE;
    ii.xHotspot = static_cast<DWORD>(std::clamp(hotX, 0, size - 1));
    ii.yHotspot = static_cast<DWORD>(std::clamp(hotY, 0, size - 1));
    ii.hbmMask = maskBmp;
    ii.hbmColor = colorBmp;
    HCURSOR c = CreateIconIndirect(&ii);
    DeleteObject(colorBmp);
    DeleteObject(maskBmp);
    return c;
}

HCURSOR Win32CursorGuard::makeBlankCursor() const {
    int n = std::max(32, GetSystemMetrics(SM_CXCURSOR));
    std::vector<uint8_t> andMask(static_cast<size_t>((n + 7) / 8) * n, 0xFF);
    std::vector<uint8_t> xorMask(static_cast<size_t>((n + 7) / 8) * n, 0x00);
    return CreateCursor(GetModuleHandleW(nullptr), 0, 0, n, n, andMask.data(), xorMask.data());
}

void Win32CursorGuard::rebuildCursors() {
    destroyCursors();
    int n = std::max(32, GetSystemMetrics(SM_CXCURSOR));
    auto dotPx = Canvas2D::renderAccentDotPixels(n, accent_);
    auto arrowPx = Canvas2D::renderMiniArrowPixels(n, accent_);
    dotCursor_ = makeCursorFromPixels(n, n / 2, n / 2, dotPx);
    int tip = std::max(0, static_cast<int>(std::round(n / 32.0f)));
    arrowCursor_ = makeCursorFromPixels(n, tip, tip, arrowPx);
    blankCursor_ = makeBlankCursor();
}

void Win32CursorGuard::setAccentColor(ColorF color) {
    accent_ = color;
    rebuildCursors();
    if (currentAppliedState_ == 1 || currentAppliedState_ == 2) {
        int prev = currentAppliedState_;
        currentAppliedState_ = -1;
        applyPointerMode(prev == 1 ? PointerMode::AccentDot : PointerMode::MiniArrow, false);
    }
}

void Win32CursorGuard::applyPointerMode(PointerMode mode, bool hideTemporarilyForDrag) {
    int target = 0;
    if (mode == PointerMode::KeepSystem) target = 0;
    else if (hideTemporarilyForDrag) target = 3;
    else if (mode == PointerMode::AccentDot) target = 1;
    else target = 2;

    if (target == currentAppliedState_) return;
    if (target == 0) { restore(); return; }

    HCURSOR src = (target == 1) ? dotCursor_ : (target == 2) ? arrowCursor_ : blankCursor_;
    if (!src) return;
    if (activeEvent_) SetEvent(activeEvent_);
    systemCursorsCustomized_ = true;
    currentAppliedState_ = target;

    for (int id : kStandardCursorIds) {
        HCURSOR copy = CopyCursor(src);
        if (copy) SetSystemCursor(copy, static_cast<DWORD>(id));
    }
}

void Win32CursorGuard::restore() {
    if (!systemCursorsCustomized_ && currentAppliedState_ == 0) return;
    if (restoreSystemCursorsImpl()) {
        if (activeEvent_) ResetEvent(activeEvent_);
        systemCursorsCustomized_ = false;
        currentAppliedState_ = 0;
        refreshSystemCursorMap();
    }
}

HICON Win32CursorGuard::createThemedTrayIcon(ColorF accent) {
    constexpr int n = 32;
    auto px = Canvas2D::renderIconPixels(n, accent);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = n;
    bi.bmiHeader.biHeight = -n;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void* data = nullptr;
    HBITMAP colorBmp = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &data, nullptr, 0);
    HBITMAP maskBmp = CreateBitmap(n, n, 1, 1, nullptr);
    if (!colorBmp || !maskBmp || !data) {
        if (colorBmp) DeleteObject(colorBmp);
        if (maskBmp) DeleteObject(maskBmp);
        return nullptr;
    }
    std::memcpy(data, px.data(), px.size());
    ICONINFO ii{};
    ii.fIcon = TRUE;
    ii.hbmMask = maskBmp;
    ii.hbmColor = colorBmp;
    HICON icon = CreateIconIndirect(&ii);
    DeleteObject(colorBmp);
    DeleteObject(maskBmp);
    return icon;
}

} // namespace ac::win32
