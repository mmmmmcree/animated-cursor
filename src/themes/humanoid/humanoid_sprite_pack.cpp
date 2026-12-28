#include "humanoid_sprite_pack.h"

#include "core/config_store.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <fstream>
#include <queue>
#include <string>
#include <vector>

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

void repairSmallInteriorHeadHoles(int w, int h, std::vector<uint8_t>& pbgra) {
    if (w <= 0 || h <= 0) return;
    const size_t n = static_cast<size_t>(w) * static_cast<size_t>(h);
    if (pbgra.size() != n * 4u) return;

    int minX = w, minY = h, maxX = -1, maxY = -1;
    for (int y = 0; y < h; ++y) {
        const uint8_t* row = pbgra.data() + static_cast<size_t>(y) * w * 4;
        for (int x = 0; x < w; ++x) {
            if (row[x * 4 + 3] >= 24u) {
                minX = std::min(minX, x);
                maxX = std::max(maxX, x);
                minY = std::min(minY, y);
                maxY = std::max(maxY, y);
            }
        }
    }
    if (maxX < minX || maxY < minY) return;
    const int contentW = maxX - minX + 1;
    const int contentH = maxY - minY + 1;

    std::vector<uint8_t> exterior(n, 0u);
    std::queue<int> q;
    auto pushExt = [&](int x, int y) {
        if (x < 0 || x >= w || y < 0 || y >= h) return;
        const int idx = y * w + x;
        if (exterior[idx] || pbgra[static_cast<size_t>(idx) * 4 + 3] >= 32u) return;
        exterior[idx] = 1u;
        q.push(idx);
    };
    for (int x = 0; x < w; ++x) {
        pushExt(x, 0);
        pushExt(x, h - 1);
    }
    for (int y = 0; y < h; ++y) {
        pushExt(0, y);
        pushExt(w - 1, y);
    }
    while (!q.empty()) {
        const int cur = q.front();
        q.pop();
        const int x = cur % w;
        const int y = cur / w;
        pushExt(x - 1, y);
        pushExt(x + 1, y);
        pushExt(x, y - 1);
        pushExt(x, y + 1);
    }

    const float headMinY = static_cast<float>(minY) + 0.16f * static_cast<float>(contentH);
    const float headMaxY = static_cast<float>(minY) + 0.64f * static_cast<float>(contentH);
    const float headMinX = static_cast<float>(minX) + 0.14f * static_cast<float>(contentW);
    const float headMaxX = static_cast<float>(maxX) - 0.14f * static_cast<float>(contentW);

    std::vector<uint8_t> solid(n, 0u);
    for (size_t i = 0; i < n; ++i) {
        if (pbgra[i * 4 + 3] >= 32u) solid[i] = 1u;
    }

    std::vector<uint8_t> visited(n, 0u);
    std::vector<int> comp;
    struct WaveWrite {
        int idx;
        uint8_t b, g, r;
    };

    for (int i = 0; i < w * h; ++i) {
        if (exterior[i] || solid[i] || visited[i]) continue;
        comp.clear();
        visited[i] = 1u;
        q.push(i);
        double sumX = 0.0, sumY = 0.0;
        while (!q.empty()) {
            const int cur = q.front();
            q.pop();
            comp.push_back(cur);
            const int x = cur % w;
            const int y = cur / w;
            sumX += static_cast<double>(x) + 0.5;
            sumY += static_cast<double>(y) + 0.5;
            constexpr int dxs[4] = {-1, 1, 0, 0};
            constexpr int dys[4] = {0, 0, -1, 1};
            for (int k = 0; k < 4; ++k) {
                const int nx = x + dxs[k];
                const int ny = y + dys[k];
                if (nx < 0 || nx >= w || ny < 0 || ny >= h) continue;
                const int ni = ny * w + nx;
                if (!exterior[ni] && !solid[ni] && !visited[ni]) {
                    visited[ni] = 1u;
                    q.push(ni);
                }
            }
        }
        // Intentionally excludes high top ahoge loops (e.g. Codex y < 0.14*contentH) and large cutouts.
        const size_t maxHoleArea = static_cast<size_t>(std::clamp((contentW * contentH) / 180, 96, 220));
        if (comp.size() > maxHoleArea) continue;
        const float cx = static_cast<float>(sumX / static_cast<double>(comp.size()));
        const float cy = static_cast<float>(sumY / static_cast<double>(comp.size()));
        if (cy < headMinY || cy > headMaxY || cx < headMinX || cx > headMaxX) continue;

        std::vector<int> pending = comp;
        while (!pending.empty()) {
            std::vector<WaveWrite> writes;
            std::vector<int> nextPending;
            for (int idx : pending) {
                const int x = idx % w;
                const int y = idx / w;
                float sumB = 0.0f, sumG = 0.0f, sumR = 0.0f, sumA = 0.0f;
                for (int dy = -1; dy <= 1; ++dy) {
                    const int ny = y + dy;
                    if (ny < 0 || ny >= h) continue;
                    for (int dx = -1; dx <= 1; ++dx) {
                        if (dx == 0 && dy == 0) continue;
                        const int nx = x + dx;
                        if (nx < 0 || nx >= w) continue;
                        const int ni = ny * w + nx;
                        if (!solid[ni]) continue;
                        const uint8_t* np = pbgra.data() + static_cast<size_t>(ni) * 4;
                        sumB += static_cast<float>(np[0]);
                        sumG += static_cast<float>(np[1]);
                        sumR += static_cast<float>(np[2]);
                        sumA += static_cast<float>(np[3]);
                    }
                }
                if (sumA > 0.0f) {
                    const float scale = 255.0f / sumA;
                    auto toByte = [&](float v) -> uint8_t {
                        return static_cast<uint8_t>(std::clamp(v * scale, 0.0f, 255.0f) + 0.5f);
                    };
                    writes.push_back({idx, toByte(sumB), toByte(sumG), toByte(sumR)});
                } else {
                    nextPending.push_back(idx);
                }
            }
            if (writes.empty()) break;
            for (const auto& ww : writes) {
                uint8_t* dst = pbgra.data() + static_cast<size_t>(ww.idx) * 4;
                dst[0] = ww.b;
                dst[1] = ww.g;
                dst[2] = ww.r;
                dst[3] = 255u;
                solid[ww.idx] = 1u;
            }
            pending.swap(nextPending);
        }
    }
}

bool loadDecodedPng(const std::filesystem::path& fp, const PngDecodeFn& pngDecoder,
                    std::vector<uint8_t>& scratchBytes, int& outW, int& outH,
                    std::vector<uint8_t>& outPbgra) {
    outW = outH = 0;
    outPbgra.clear();
    std::error_code ec;
    if (!std::filesystem::exists(fp, ec) || !std::filesystem::is_regular_file(fp, ec)) return false;
    if (!readFileBytes(fp, scratchBytes)) return false;
    return pngDecoder(scratchBytes.data(), scratchBytes.size(), outW, outH, outPbgra) && outW > 0 && outH > 0;
}

bool hasOpaqueBytes(const std::vector<uint8_t>& pbgra, uint8_t thresh = 24u) {
    for (size_t i = 3; i < pbgra.size(); i += 4) {
        if (pbgra[i] >= thresh) return true;
    }
    return false;
}

AppendageKind resolvePreSplitAppendageKind(const std::filesystem::path& layersDir, const IniFile* anchorsIni) {
    if (anchorsIni) {
        const std::string kind = anchorsIni->getString("anchors", "appendage_kind", "");
        if (kind == "whale_tail")        return AppendageKind::WhaleTail;
        if (kind == "dragon_wings_tail") return AppendageKind::DragonWingsTail;
        if (kind == "cat_tail")          return AppendageKind::CatTail;
        if (kind == "none")              return AppendageKind::None;
    }
    const std::string charDir = layersDir.parent_path().parent_path().filename().string();
    if (charDir == "codex")    return AppendageKind::DragonWingsTail;
    if (charDir == "gemini")   return AppendageKind::CatTail;
    if (charDir == "deepseek") return AppendageKind::WhaleTail;
    return AppendageKind::WhaleTail;
}

bool loadPreSplitPoseLayers(const std::filesystem::path& layersDir, const std::string& stem,
                            const IniFile* anchorsIni, const PngDecodeFn& pngDecoder,
                            std::vector<uint8_t>& scratchBytes, HumanoidMipSprite& out) {
    int bw = 0, bh = 0;
    std::vector<uint8_t> bodyPbgra;
    if (!loadDecodedPng(layersDir / (stem + "_body.png"), pngDecoder, scratchBytes, bw, bh, bodyPbgra)) {
        return false;
    }
    if (bw != out.mips.levels[0].width || bh != out.mips.levels[0].height) return false;

    int tw = 0, th = 0, hw = 0, hh = 0;
    std::vector<uint8_t> tailPbgra, bhPbgra;
    const bool hasTail = loadDecodedPng(layersDir / (stem + "_tail.png"), pngDecoder, scratchBytes, tw, th, tailPbgra) &&
                         tw == bw && th == bh && hasOpaqueBytes(tailPbgra);
    const bool hasBh = loadDecodedPng(layersDir / (stem + "_backhair.png"), pngDecoder, scratchBytes, hw, hh, bhPbgra) &&
                       hw == bw && hh == bh && hasOpaqueBytes(bhPbgra);
    if (!hasTail && !hasBh) return false;

    repairSmallInteriorHeadHoles(bw, bh, bodyPbgra);
    if (hasTail) {
        tuckSubLayerIntoBody(tailPbgra, bodyPbgra, bw, bh, 3);
        const float rx = (anchorsIni ? anchorsIni->getFloat("anchors", stem + "_tail_root_x", 0.56f) : 0.56f) * bw;
        const float ry = (anchorsIni ? anchorsIni->getFloat("anchors", stem + "_tail_root_y", 0.68f) : 0.68f) * bh;
        populateHumanoidSubLayer(bw, bh, std::move(tailPbgra), rx, ry, out.tailLayer);
        out.appendageKind = resolvePreSplitAppendageKind(layersDir, anchorsIni);
    }
    if (hasBh) {
        tuckSubLayerIntoBody(bhPbgra, bodyPbgra, bw, bh, 3);
        const float rx = (anchorsIni ? anchorsIni->getFloat("anchors", stem + "_backhair_root_x", 0.50f) : 0.50f) * bw;
        const float ry = (anchorsIni ? anchorsIni->getFloat("anchors", stem + "_backhair_root_y", 0.36f) : 0.36f) * bh;
        populateHumanoidSubLayer(bw, bh, std::move(bhPbgra), rx, ry, out.backHairLayer);
    }

    out.surface.buildFromPbgra(bw, bh, bodyPbgra.data());
    out.mips.build(bw, bh, std::move(bodyPbgra));
    out.colorTexId = allocHumanoidSpriteTexId();
    out.surfaceTexId = allocHumanoidSpriteTexId();
    out.hasComponentLayers = true;
    return true;
}

bool loadSingleMipSprite(const std::filesystem::path& fp, const std::filesystem::path& layersDir,
                         const IniFile* anchorsIni, const PngDecodeFn& pngDecoder,
                         std::vector<uint8_t>& scratchBytes, HumanoidMipSprite& out) {
    out = {};
    int w = 0, h = 0;
    std::vector<uint8_t> pbgra;
    if (!loadDecodedPng(fp, pngDecoder, scratchBytes, w, h, pbgra)) return false;
    repairSmallInteriorHeadHoles(w, h, pbgra);
    if (!computeStableHumanoidPivot(pbgra.data(), w, h, out.pivotX, out.pivotY, out.contentH)) return false;
    out.surface.buildFromPbgra(w, h, pbgra.data());
    out.mips.build(w, h, std::move(pbgra));
    out.colorTexId = allocHumanoidSpriteTexId();
    out.surfaceTexId = allocHumanoidSpriteTexId();

    if (!layersDir.empty()) {
        const std::string stem = fp.stem().string();
        loadPreSplitPoseLayers(layersDir, stem, anchorsIni, pngDecoder, scratchBytes, out);
    }
    return out.valid();
}

} // namespace

uint64_t allocHumanoidSpriteTexId() {
    return g_nextSpriteTexId.fetch_add(1, std::memory_order_relaxed);
}

void populateHumanoidSubLayer(int w, int h, std::vector<uint8_t> pbgra,
                              float rootX, float rootY, HumanoidSubLayer& out) {
    out.clear();
    if (w <= 0 || h <= 0 || pbgra.size() != static_cast<size_t>(w) * static_cast<size_t>(h) * 4u) return;

    int minX = w, minY = h, maxX = -1, maxY = -1;
    for (int y = 0; y < h; ++y) {
        const uint8_t* row = pbgra.data() + static_cast<size_t>(y) * w * 4;
        for (int x = 0; x < w; ++x) {
            if (row[x * 4 + 3] >= 8u) {
                if (x < minX) minX = x;
                if (x > maxX) maxX = x;
                if (y < minY) minY = y;
                if (y > maxY) maxY = y;
            }
        }
    }
    if (maxX < minX || maxY < minY) return;

    // Crop tight with 2px safety border so CPU & GPU skip empty transparent regions.
    minX = std::max(0, minX - 2);
    minY = std::max(0, minY - 2);
    maxX = std::min(w - 1, maxX + 2);
    maxY = std::min(h - 1, maxY + 2);
    const int cw = maxX - minX + 1;
    const int ch = maxY - minY + 1;

    std::vector<uint8_t> cropped;
    if (cw == w && ch == h) {
        cropped = std::move(pbgra);
    } else {
        cropped.assign(static_cast<size_t>(cw) * static_cast<size_t>(ch) * 4u, 0u);
        for (int y = 0; y < ch; ++y) {
            std::copy_n(pbgra.data() + (static_cast<size_t>(minY + y) * w + minX) * 4,
                        static_cast<size_t>(cw) * 4,
                        cropped.data() + static_cast<size_t>(y) * cw * 4);
        }
    }

    out.surface.buildFromPbgra(cw, ch, cropped.data());
    out.mips.build(cw, ch, std::move(cropped));
    out.colorTexId = allocHumanoidSpriteTexId();
    out.surfaceTexId = allocHumanoidSpriteTexId();
    out.offsetX = static_cast<float>(minX);
    out.offsetY = static_cast<float>(minY);
    out.rootX = rootX;
    out.rootY = rootY;
}

void tuckSubLayerIntoBody(std::vector<uint8_t>& subPbgra, const std::vector<uint8_t>& bodyPbgra,
                          int w, int h, int tuckPx) {
    const size_t n = static_cast<size_t>(w) * static_cast<size_t>(h);
    if (w <= 0 || h <= 0 || tuckPx <= 0 || subPbgra.size() != n * 4u || bodyPbgra.size() != n * 4u) return;

    struct Write { int idx; uint8_t px[4]; };
    std::vector<Write> writes;
    for (int pass = 0; pass < tuckPx; ++pass) {
        writes.clear();
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const int idx = y * w + x;
                const size_t off = static_cast<size_t>(idx) * 4;
                if (subPbgra[off + 3] >= 24u || bodyPbgra[off + 3] < 24u) continue;
                int sumB = 0, sumG = 0, sumR = 0, sumA = 0, cnt = 0;
                for (int dy = -1; dy <= 1; ++dy) {
                    const int ny = y + dy;
                    if (ny < 0 || ny >= h) continue;
                    for (int dx = -1; dx <= 1; ++dx) {
                        if (dx == 0 && dy == 0) continue;
                        const int nx = x + dx;
                        if (nx < 0 || nx >= w) continue;
                        const size_t nOff = (static_cast<size_t>(ny) * w + nx) * 4;
                        if (subPbgra[nOff + 3] < 24u) continue;
                        sumB += subPbgra[nOff + 0];
                        sumG += subPbgra[nOff + 1];
                        sumR += subPbgra[nOff + 2];
                        sumA += subPbgra[nOff + 3];
                        ++cnt;
                    }
                }
                if (cnt > 0) {
                    Write wr{};
                    wr.idx = idx;
                    wr.px[0] = static_cast<uint8_t>(std::clamp(sumB / cnt, 0, 255));
                    wr.px[1] = static_cast<uint8_t>(std::clamp(sumG / cnt, 0, 255));
                    wr.px[2] = static_cast<uint8_t>(std::clamp(sumR / cnt, 0, 255));
                    wr.px[3] = static_cast<uint8_t>(std::clamp(sumA / cnt, 0, 255));
                    writes.push_back(wr);
                }
            }
        }
        if (writes.empty()) break;
        for (const auto& wr : writes) {
            uint8_t* dst = subPbgra.data() + static_cast<size_t>(wr.idx) * 4;
            dst[0] = wr.px[0];
            dst[1] = wr.px[1];
            dst[2] = wr.px[2];
            dst[3] = wr.px[3];
        }
    }
}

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

    std::filesystem::path layersDir = styleDir / "layers";
    IniFile anchorsIni;
    const IniFile* anchorsPtr = nullptr;
    if (std::filesystem::is_directory(layersDir, ec)) {
        if (anchorsIni.load(layersDir / "anchors.ini")) {
            anchorsPtr = &anchorsIni;
        }
    } else {
        layersDir.clear();
    }

    auto loadSingle = [&](HumanoidPose slot, std::initializer_list<const char*> candidates) {
        HumanoidPoseClip& clip = outPack.poses[static_cast<size_t>(slot)];
        clip.frames.clear();
        for (const char* fname : candidates) {
            HumanoidMipSprite sp;
            if (loadSingleMipSprite(styleDir / fname, layersDir, anchorsPtr, pngDecoder, bytes, sp)) {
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
        if (loadSingleMipSprite(styleDir / fname, layersDir, anchorsPtr, pngDecoder, bytes, sp)) {
            runClip.frames.push_back(std::move(sp));
            loadedAny = true;
        } else {
            break;
        }
    }
    if (runClip.frames.empty()) {
        HumanoidMipSprite sp;
        if (loadSingleMipSprite(styleDir / "run.png", layersDir, anchorsPtr, pngDecoder, bytes, sp)) {
            runClip.frames.push_back(std::move(sp));
            loadedAny = true;
        }
    }

    return loadedAny;
}

} // namespace ac
