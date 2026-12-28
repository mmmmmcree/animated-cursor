#pragma once

namespace ac {

struct CursorVisibilitySample {
    bool rawCursorVisible = true;
    bool cursorSuppressed = false;          // Touch/pen CURSOR_SUPPRESSED
    bool foregroundFullscreenOrBusy = false; // D3D fullscreen, presentation, borderless fullscreen, or ClipCursor lock
    bool recentNonMouseInput = false;       // Keystroke occurred at vanish edge without recent mouse click/move
};

// Distinguishes non-fullscreen mouse-vanish while typing (e.g. Windows SPI_GETMOUSEVANISH
// or editor hide-on-type) from genuine fullscreen game, video, or touch cursor hiding.
class CursorVisibilityFilter {
public:
    bool evaluate(const CursorVisibilitySample& s) {
        if (s.rawCursorVisible) {
            hiddenByTyping_ = false;
            wasRawVisible_ = true;
            return true;
        }
        if (s.cursorSuppressed || s.foregroundFullscreenOrBusy) {
            hiddenByTyping_ = false;
            wasRawVisible_ = false;
            return false;
        }
        if (wasRawVisible_ && s.recentNonMouseInput) {
            hiddenByTyping_ = true;
        }
        wasRawVisible_ = false;
        return hiddenByTyping_;
    }

    bool isHiddenByTyping() const { return hiddenByTyping_; }

    void reset() {
        wasRawVisible_ = true;
        hiddenByTyping_ = false;
    }

private:
    bool wasRawVisible_ = true;
    bool hiddenByTyping_ = false;
};

} // namespace ac
