#include "win32_cursor_guard.h"

#include "core/canvas2d.h"
#include <shellscalingapi.h>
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
    case 32516: return CursorSemantic::Arrow;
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
    POINT pt{};
    GetCursorPos(&pt);
    HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTOPRIMARY);
    RectI rect{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    float dpiScale = 1.0f;
    if (mon) {
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfoW(mon, &mi)) {
            rect = {mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right, mi.rcMonitor.bottom};
        }
        UINT dx = 96, dy = 96;
        if (SUCCEEDED(GetDpiForMonitor(mon, MDT_EFFECTIVE_DPI, &dx, &dy)) && dx > 0) {
            dpiScale = static_cast<float>(dx) / 96.0f;
        }
    }
    setDisplayMetrics(rect, dpiScale);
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
        if (h) semanticMap_.emplace(h, idToSemantic(id));
    }
}

void Win32CursorGuard::queryCursorStatus(CursorSemantic& outSemantic, bool& outRawVisible, bool& outSuppressed) const {
    outSemantic = CursorSemantic::Unknown;
    outRawVisible = false;
    outSuppressed = false;
    CURSORINFO ci{};
    ci.cbSize = sizeof(ci);
    if (!GetCursorInfo(&ci)) return;
    constexpr DWORD kCursorSuppressed = 0x00000002u;
    outSuppressed = (ci.flags & kCursorSuppressed) != 0;
    outRawVisible = ((ci.flags & CURSOR_SHOWING) != 0) && !outSuppressed && (ci.hCursor != nullptr);
    if (currentAppliedState_ != 3 && outRawVisible) {
        auto it = semanticMap_.find(ci.hCursor);
        if (it != semanticMap_.end()) outSemantic = it->second;
    }
}

CursorSemantic Win32CursorGuard::detectSemanticCursor() const {
    CursorSemantic sem = CursorSemantic::Unknown;
    bool vis = false, sup = false;
    queryCursorStatus(sem, vis, sup);
    return sem;
}

bool Win32CursorGuard::isSystemCursorVisible() const {
    CursorSemantic sem = CursorSemantic::Unknown;
    bool vis = false, sup = false;
    queryCursorStatus(sem, vis, sup);
    return vis;
}

void Win32CursorGuard::destroyCursors() {
    for (auto& c : dotCursors_) { if (c) { DestroyCursor(c); c = nullptr; } }
    for (auto& c : arrowCursors_) { if (c) { DestroyCursor(c); c = nullptr; } }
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

void Win32CursorGuard::setPointerScale(float scale) {
    float next = clampf(scale, 0.5f, 2.5f);
    if (std::abs(next - pointerScale_) <= 0.005f) return;
    pointerScale_ = next;
    setDisplayMetrics(lastMonitorRect_, lastDpiScale_);
}

void Win32CursorGuard::setDisplayMetrics(const RectI& monitorRect, float dpiScale) {
    lastMonitorRect_ = monitorRect;
    lastDpiScale_ = dpiScale;
    using FnGetSysMetricsForDpi = int(WINAPI*)(int, UINT);
    static FnGetSysMetricsForDpi fnSysMetricsDpi = []() -> FnGetSysMetricsForDpi {
        HMODULE u32 = GetModuleHandleW(L"user32.dll");
        return u32 ? reinterpret_cast<FnGetSysMetricsForDpi>(GetProcAddress(u32, "GetSystemMetricsForDpi")) : nullptr;
    }();
    UINT dpi = std::clamp(static_cast<UINT>(std::round(dpiScale * 96.0f)), 72u, 384u);
    int osMetric = fnSysMetricsDpi
        ? fnSysMetricsDpi(SM_CXCURSOR, dpi)
        : static_cast<int>(std::round(GetSystemMetrics(SM_CXCURSOR) * dpiScale));

    int baseLogical = 32;
    DWORD baseSize = 0;
    DWORD cb = sizeof(baseSize);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Control Panel\\Cursors", L"CursorBaseSize",
                     RRF_RT_REG_DWORD, nullptr, &baseSize, &cb) == ERROR_SUCCESS) {
        if (baseSize >= 24 && baseSize <= 128) {
            baseLogical = static_cast<int>(baseSize);
            osMetric = std::max(osMetric, baseLogical);
        }
    }
    nativeCursorLogicalPx_ = baseLogical;

    int nextSize = computeRecommendedCursorSize(
        monitorRect.right - monitorRect.left,
        monitorRect.bottom - monitorRect.top,
        dpiScale,
        osMetric,
        pointerScale_);
    if (nextSize != cursorSize_) {
        cursorSize_ = nextSize;
        if (initializedCursors_) {
            rebuildCursors();
            if (currentAppliedState_ == 1 || currentAppliedState_ == 2) {
                int prev = currentAppliedState_;
                currentAppliedState_ = -1;
                applyPointerMode(prev == 1 ? PointerMode::AccentDot : PointerMode::MiniArrow, false);
            }
        }
    }
}

HCURSOR Win32CursorGuard::makeBlankCursor() const {
    int n = std::max(24, cursorSize_);
    std::vector<uint8_t> andMask(static_cast<size_t>((n + 7) / 8) * n, 0xFF);
    std::vector<uint8_t> xorMask(static_cast<size_t>((n + 7) / 8) * n, 0x00);
    return CreateCursor(GetModuleHandleW(nullptr), 0, 0, n, n, andMask.data(), xorMask.data());
}

void Win32CursorGuard::rebuildCursors() {
    destroyCursors();
    int n = std::max(24, cursorSize_);
    for (size_t i = 0; i < kSlotCount; ++i) {
        auto slot = static_cast<SystemCursorSlot>(i);
        CursorSprite dotSpr = renderSemanticCursorSprite(slot, PointerMode::AccentDot, n, accent_);
        dotCursors_[i] = makeCursorFromPixels(dotSpr.size, dotSpr.hotX, dotSpr.hotY, dotSpr.pbgra);
        CursorSprite arrSpr = renderSemanticCursorSprite(slot, PointerMode::MiniArrow, n, accent_);
        arrowCursors_[i] = makeCursorFromPixels(arrSpr.size, arrSpr.hotX, arrSpr.hotY, arrSpr.pbgra);
    }
    blankCursor_ = makeBlankCursor();
    initializedCursors_ = true;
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

    if (activeEvent_) SetEvent(activeEvent_);
    systemCursorsCustomized_ = true;
    currentAppliedState_ = target;

    for (size_t i = 0; i < kSlotCount; ++i) {
        HCURSOR src = (target == 1) ? dotCursors_[i] : (target == 2) ? arrowCursors_[i] : blankCursor_;
        if (!src) continue;
        HCURSOR copy = CopyCursor(src);
        if (copy && !SetSystemCursor(copy, static_cast<DWORD>(kStandardCursorIds[i]))) {
            DestroyCursor(copy);
        }
    }
    refreshSystemCursorMap();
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
