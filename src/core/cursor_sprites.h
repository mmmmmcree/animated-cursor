#pragma once

#include "types.h"
#include <cstdint>
#include <vector>

namespace ac {

enum class SystemCursorSlot : uint8_t {
    Normal = 0,      // 32512 OCR_NORMAL
    IBeam,           // 32513 OCR_IBEAM
    Wait,            // 32514 OCR_WAIT
    Cross,           // 32515 OCR_CROSS
    UpArrow,         // 32516 OCR_UP
    SizeNWSE,        // 32642 OCR_SIZENWSE
    SizeNESW,        // 32643 OCR_SIZENESW
    SizeWE,          // 32644 OCR_SIZEWE
    SizeNS,          // 32645 OCR_SIZENS
    SizeAll,         // 32646 OCR_SIZEALL
    No,              // 32648 OCR_NO
    Hand,            // 32649 OCR_HAND
    AppStarting,     // 32650 OCR_APPSTARTING
    Help,            // 32651 OCR_HELP
    Count
};

struct CursorSprite {
    int size = 32;
    int hotX = 0;
    int hotY = 0;
    std::vector<uint8_t> pbgra;
};

int computeRecommendedCursorSize(int monitorWidthPx, int monitorHeightPx, float dpiScale, int osCursorMetricPx = 0, float pointerScale = 1.0f);
CursorSprite renderSemanticCursorSprite(SystemCursorSlot slot, PointerMode baseMode, int size, ColorF accent);
const char* cursorSlotName(SystemCursorSlot slot);

} // namespace ac
