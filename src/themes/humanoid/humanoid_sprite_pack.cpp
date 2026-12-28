#include "humanoid_sprite_pack.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <fstream>
#include <string>

namespace ac {

namespace {

std::atomic<uint64_t> g_nextSpriteTexId{1};

bool readFileBytes(const std::filesystem::path& path, std::vector<uint8_t>& outBytes) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs.is_open()) return false;
    std::streamsize sz = ifs.tellg();
    if (sz <= 0 || sz > 16 * 1024 * 1024) return false;
    outBytes.resize(static_cast<size_t>(sz));
    ifs.seekg(0, std::ios::beg);
    return static_cast<bool>(ifs.read(reinterpret_cast<char*>(outBytes.data()), sz));
}

bool loadSingleMipSprite(const std::filesystem::path& fp, const PngDecodeFn& pngDecoder,
                         std::vector<uint8_t>& scratchBytes, HumanoidMipSprite& out) {
    out = {};
    std::error_code ec;
    if (!std::filesystem::exists(fp, ec) || !std::filesystem::is_regular_file(fp, ec)) return false;
    if (!readFileBytes(fp, scratchBytes)) return false;
    int w = 0, h = 0;
    std::vector<uint8_t> pbgra;
    if (!pngDecoder(scratchBytes.data(), scratchBytes.size(), w, h, pbgra) || w <= 0 || h <= 0) return false;
    if (!computeStableHumanoidPivot(pbgra.data(), w, h, out.pivotX, out.pivotY, out.contentH)) return false;
    out.surface.buildFromPbgra(w, h, pbgra.data());
    out.mips.build(w, h, std::move(pbgra));
    out.colorTexId = g_nextSpriteTexId.fetch_add(1, std::memory_order_relaxed);
    out.surfaceTexId = g_nextSpriteTexId.fetch_add(1, std::memory_order_relaxed);
    return out.valid();
}

} // namespace

bool computeStableHumanoidPivot(const uint8_t* pbgra, int w, int h,
                                float& outPivotX, float& outPivotY, float& outContentH) {
    if (!pbgra || w <= 0 || h <= 0) return false;
    int minX = w, minY = h, maxX = -1, maxY = -1;
    for (int y = 0; y < h; ++y) {
        const uint8_t* row = pbgra + static_cast<size_t>(y) * w * 4;
        for (int x = 0; x < w; ++x) {
            if (row[x * 4 + 3] >= 24) {
                if (x < minX) minX = x;
                if (x > maxX) maxX = x;
                if (y < minY) minY = y;
                if (y > maxY) maxY = y;
            }
        }
    }
    if (maxX < minX || maxY < minY) return false;

    const int contentH = maxY - minY + 1;
    const int upperLimitY = minY + std::max(1, static_cast<int>(std::round(contentH * 0.55f)));
    double sumX = 0.0;
    double sumW = 0.0;
    for (int y = minY; y <= std::min(maxY, upperLimitY); ++y) {
        const uint8_t* row = pbgra + static_cast<size_t>(y) * w * 4;
        for (int x = minX; x <= maxX; ++x) {
            uint8_t a = row[x * 4 + 3];
            if (a >= 24) {
                double wt = static_cast<double>(a);
                sumX += (static_cast<double>(x) + 0.5) * wt;
                sumW += wt;
            }
        }
    }
    outPivotX = (sumW > 1.0) ? static_cast<float>(sumX / sumW) : static_cast<float>(minX + maxX + 1) * 0.5f;
    outPivotY = static_cast<float>(maxY + 1);
    outContentH = static_cast<float>(contentH);
    return true;
}

bool loadHumanoidPngPack(const std::filesystem::path& styleDir, bool isPixel,
                         const PngDecodeFn& pngDecoder, HumanoidStylePack& outPack) {
    outPack = {};
    outPack.isPixel = isPixel;
    if (!pngDecoder) return false;
    std::error_code ec;
    if (!std::filesystem::is_directory(styleDir, ec)) return false;

    std::vector<uint8_t> bytes;
    bool loadedAny = false;

    auto loadSingle = [&](HumanoidPose slot, std::initializer_list<const char*> candidates) {
        HumanoidPoseClip& clip = outPack.poses[static_cast<size_t>(slot)];
        clip.frames.clear();
        for (const char* fname : candidates) {
            HumanoidMipSprite sp;
            if (loadSingleMipSprite(styleDir / fname, pngDecoder, bytes, sp)) {
                clip.frames.push_back(std::move(sp));
                loadedAny = true;
                return;
            }
        }
    };

    loadSingle(HumanoidPose::Idle,     {"idle.png"});
    loadSingle(HumanoidPose::Pounce,   {"pounce.png"});
    loadSingle(HumanoidPose::Action,   {"action.png"});
    loadSingle(HumanoidPose::Sleep,    {"sleep.png"});
    loadSingle(HumanoidPose::Smug,     {"smug.png"});
    loadSingle(HumanoidPose::HoldProp, {"peanut.png", "hold.png"});
    loadSingle(HumanoidPose::Shock,    {"shock.png"});
    loadSingle(HumanoidPose::Peek,     {"peek.png"});

    // Auto-discover multi-frame run cycle (run_0..run_3), falling back to single run.png!
    HumanoidPoseClip& runClip = outPack.poses[static_cast<size_t>(HumanoidPose::Run)];
    runClip.frames.clear();
    for (int i = 0; i < 6; ++i) {
        HumanoidMipSprite sp;
        std::string fname = "run_" + std::to_string(i) + ".png";
        if (loadSingleMipSprite(styleDir / fname, pngDecoder, bytes, sp)) {
            runClip.frames.push_back(std::move(sp));
            loadedAny = true;
        } else if (i == 0) {
            break;
        } else {
            break;
        }
    }
    if (runClip.frames.empty()) {
        HumanoidMipSprite sp;
        if (loadSingleMipSprite(styleDir / "run.png", pngDecoder, bytes, sp)) {
            runClip.frames.push_back(std::move(sp));
            loadedAny = true;
        }
    }

    return loadedAny;
}

} // namespace ac
