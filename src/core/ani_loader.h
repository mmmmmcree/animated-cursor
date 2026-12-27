#pragma once

#include "types.h"
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace ac {

enum class StripMode {
    None,
    DisconnectedTopLeft,
    ClearRect
};

struct StripOptions {
    StripMode mode = StripMode::None;
    std::vector<IntRect> clearRects;
};

StripOptions parseStripSpec(const std::string& spec);

using PngDecodeFn = std::function<bool(const uint8_t* data, size_t size, int& w, int& h, std::vector<uint8_t>& outPbgra)>;

struct SpriteFrame {
    int width = 0;
    int height = 0;
    int hotspotX = 0;
    int hotspotY = 0;
    float durationSec = 0.1f;
    // Premultiplied BGRA pixels, top-down row order (stride = width * 4).
    std::vector<uint8_t> pbgra;
};

struct SpriteClip {
    std::vector<SpriteFrame> frames;
    std::vector<int> sequence;
    std::vector<float> durations; // Parallel to sequence
    float totalDuration = 0.0f;

    int minX = 0;
    int minY = 0;
    int maxX = 0;
    int maxY = 0;
    float pivotX = 0.0f;
    float pivotY = 0.0f;
    float contentWidth = 0.0f;
    float contentHeight = 0.0f;

    bool empty() const { return frames.empty() || sequence.empty(); }
    const SpriteFrame* sampleAt(double timeSec) const;
};

class AniLoader {
public:
    static bool loadAni(
        const std::filesystem::path& path,
        const StripOptions& strip,
        SpriteClip& outClip,
        const PngDecodeFn& pngDecoder = nullptr);

    static bool loadPngFrame(
        const std::filesystem::path& path,
        const StripOptions& strip,
        SpriteFrame& outFrame,
        const PngDecodeFn& pngDecoder);

    static bool loadPngFolder(
        const std::filesystem::path& dirPath,
        const StripOptions& strip,
        float defaultFrameSec,
        SpriteClip& outClip,
        const PngDecodeFn& pngDecoder);

    static void applyStrip(SpriteFrame& frame, const StripOptions& strip);
    static void premultiplyAndFinalize(SpriteFrame& frame);
    static void recomputeBounds(SpriteClip& clip);
};

} // namespace ac
