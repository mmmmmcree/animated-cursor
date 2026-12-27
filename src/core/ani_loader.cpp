#include "ani_loader.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>
#include <queue>
#include <sstream>

namespace ac {

namespace {

uint16_t readU16(const uint8_t* p) {
    uint16_t v = 0;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

uint32_t readU32(const uint8_t* p) {
    uint32_t v = 0;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

int32_t readI32(const uint8_t* p) {
    int32_t v = 0;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

std::string toLowerTrim(std::string_view sv) {
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.front()))) sv.remove_prefix(1);
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.back()))) sv.remove_suffix(1);
    std::string out(sv);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return out;
}

bool decodeIcoCursorFrame(
    const uint8_t* icon,
    size_t iconSize,
    const PngDecodeFn& pngDecoder,
    SpriteFrame& out) {
    if (iconSize < 22) return false;
    uint16_t reserved = readU16(icon);
    uint16_t type = readU16(icon + 2);
    uint16_t count = readU16(icon + 4);
    if (reserved != 0 || (type != 1 && type != 2) || count == 0) return false;

    int bestIdx = 0;
    int bestArea = -1;
    for (int i = 0; i < count; ++i) {
        size_t eo = 6 + static_cast<size_t>(i) * 16;
        if (eo + 16 > iconSize) break;
        int ew = icon[eo] ? icon[eo] : 256;
        int eh = icon[eo + 1] ? icon[eo + 1] : 256;
        int area = ew * eh;
        if (area > bestArea) {
            bestArea = area;
            bestIdx = i;
        }
    }

    size_t eo = 6 + static_cast<size_t>(bestIdx) * 16;
    if (eo + 16 > iconSize) return false;

    int w = icon[eo] ? icon[eo] : 256;
    int h = icon[eo + 1] ? icon[eo + 1] : 256;
    uint16_t hx = readU16(icon + eo + 4);
    uint16_t hy = readU16(icon + eo + 6);
    uint32_t bytesInRes = readU32(icon + eo + 8);
    uint32_t imgOffset = readU32(icon + eo + 12);
    if (imgOffset >= iconSize) return false;
    size_t resSize = std::min<size_t>(bytesInRes, iconSize - imgOffset);
    const uint8_t* img = icon + imgOffset;

    out.hotspotX = static_cast<int>(hx);
    out.hotspotY = static_cast<int>(hy);

    if (resSize >= 8 && img[0] == 0x89 && img[1] == 'P' && img[2] == 'N' && img[3] == 'G') {
        if (!pngDecoder) return false;
        return pngDecoder(img, resSize, out.width, out.height, out.pbgra);
    }

    if (resSize < 40) return false;
    uint32_t hdrSize = readU32(img);
    if (hdrSize < 40 || hdrSize > resSize) return false;
    int32_t biWidth = readI32(img + 4);
    int32_t biHeight = readI32(img + 8);
    uint16_t biBitCount = readU16(img + 14);
    uint32_t biCompression = readU32(img + 16);
    uint32_t biClrUsed = readU32(img + 32);

    if (biWidth > 0) w = biWidth;
    bool topDown = false;
    if (biHeight != 0) {
        if (biHeight < 0) {
            topDown = true;
            h = (-biHeight) / 2;
        } else {
            h = biHeight / 2;
        }
    }
    if (w <= 0 || h <= 0 || w > 1024 || h > 1024) return false;
    if (biCompression != 0 && biCompression != 3) return false;

    out.width = w;
    out.height = h;
    out.pbgra.assign(static_cast<size_t>(w) * h * 4, 0);

    size_t paletteOffset = hdrSize;
    uint32_t paletteEntries = 0;
    if (biBitCount <= 8) {
        paletteEntries = biClrUsed ? biClrUsed : (1u << biBitCount);
    } else if (biCompression == 3 && biBitCount == 32) {
        paletteEntries = 3;
    }
    size_t xorOffset = paletteOffset + static_cast<size_t>(paletteEntries) * 4;
    if (xorOffset > resSize) return false;

    size_t xorRowBytes = ((static_cast<size_t>(w) * biBitCount + 31) / 32) * 4;
    size_t xorTotalBytes = xorRowBytes * static_cast<size_t>(h);
    size_t andOffset = xorOffset + xorTotalBytes;
    size_t andRowBytes = ((static_cast<size_t>(w) + 31) / 32) * 4;
    bool hasAndMask = (andOffset + andRowBytes * static_cast<size_t>(h) <= resSize);

    auto isAndMasked = [&](int x, int dibY) -> bool {
        if (!hasAndMask) return false;
        uint8_t byte = img[andOffset + static_cast<size_t>(dibY) * andRowBytes + (x >> 3)];
        return ((byte >> (7 - (x & 7))) & 1) != 0;
    };

    bool anyAlphaNonZero = false;
    const uint8_t* palette = img + paletteOffset;

    for (int y = 0; y < h; ++y) {
        int dibY = topDown ? y : (h - 1 - y);
        if (xorOffset + static_cast<size_t>(dibY + 1) * xorRowBytes > resSize) return false;
        const uint8_t* srcRow = img + xorOffset + static_cast<size_t>(dibY) * xorRowBytes;
        uint8_t* dstRow = out.pbgra.data() + static_cast<size_t>(y) * w * 4;

        for (int x = 0; x < w; ++x) {
            uint8_t b = 0, g = 0, r = 0, a = 255;
            if (biBitCount == 32) {
                b = srcRow[x * 4 + 0];
                g = srcRow[x * 4 + 1];
                r = srcRow[x * 4 + 2];
                a = srcRow[x * 4 + 3];
                if (a != 0) anyAlphaNonZero = true;
            } else if (biBitCount == 24) {
                b = srcRow[x * 3 + 0];
                g = srcRow[x * 3 + 1];
                r = srcRow[x * 3 + 2];
                a = isAndMasked(x, dibY) ? 0 : 255;
                anyAlphaNonZero = true;
            } else if (biBitCount == 8) {
                uint8_t idx = srcRow[x];
                if (idx < paletteEntries) {
                    b = palette[idx * 4 + 0];
                    g = palette[idx * 4 + 1];
                    r = palette[idx * 4 + 2];
                }
                a = isAndMasked(x, dibY) ? 0 : 255;
                anyAlphaNonZero = true;
            } else if (biBitCount == 4) {
                uint8_t byte = srcRow[x >> 1];
                uint8_t idx = (x & 1) ? (byte & 0x0F) : (byte >> 4);
                if (idx < paletteEntries) {
                    b = palette[idx * 4 + 0];
                    g = palette[idx * 4 + 1];
                    r = palette[idx * 4 + 2];
                }
                a = isAndMasked(x, dibY) ? 0 : 255;
                anyAlphaNonZero = true;
            } else if (biBitCount == 1) {
                uint8_t byte = srcRow[x >> 3];
                uint8_t idx = (byte >> (7 - (x & 7))) & 1;
                if (idx < paletteEntries) {
                    b = palette[idx * 4 + 0];
                    g = palette[idx * 4 + 1];
                    r = palette[idx * 4 + 2];
                }
                a = isAndMasked(x, dibY) ? 0 : 255;
                anyAlphaNonZero = true;
            } else {
                return false;
            }

            dstRow[x * 4 + 0] = b;
            dstRow[x * 4 + 1] = g;
            dstRow[x * 4 + 2] = r;
            dstRow[x * 4 + 3] = a;
        }
    }

    if (biBitCount == 32 && !anyAlphaNonZero && hasAndMask) {
        for (int y = 0; y < h; ++y) {
            int dibY = topDown ? y : (h - 1 - y);
            uint8_t* dstRow = out.pbgra.data() + static_cast<size_t>(y) * w * 4;
            for (int x = 0; x < w; ++x) {
                dstRow[x * 4 + 3] = isAndMasked(x, dibY) ? 0 : 255;
            }
        }
    }
    return true;
}

} // namespace

StripOptions parseStripSpec(const std::string& spec) {
    StripOptions opts;
    std::string s = toLowerTrim(spec);
    if (s.empty() || s == "none" || s == "off") {
        opts.mode = StripMode::None;
        return opts;
    }
    if (s == "disconnected_top_left" || s == "auto") {
        opts.mode = StripMode::DisconnectedTopLeft;
        return opts;
    }
    const std::string prefix = "clear_rect:";
    if (s.rfind(prefix, 0) == 0) {
        std::string list = s.substr(prefix.size());
        size_t pos = 0;
        while (pos < list.size()) {
            size_t semi = list.find(';', pos);
            std::string part = list.substr(pos, semi == std::string::npos ? std::string::npos : semi - pos);
            std::replace(part.begin(), part.end(), ',', ' ');
            std::istringstream iss(part);
            int x = 0, y = 0, w = 0, h = 0;
            if (iss >> x >> y >> w >> h && w > 0 && h > 0) {
                opts.clearRects.push_back(IntRect{x, y, w, h});
            }
            if (semi == std::string::npos) break;
            pos = semi + 1;
        }
        if (!opts.clearRects.empty()) {
            opts.mode = StripMode::ClearRect;
        }
    }
    return opts;
}

const SpriteFrame* SpriteClip::sampleAt(double timeSec) const {
    if (empty()) return nullptr;
    if (sequence.size() == 1 || totalDuration <= 0.0f) {
        int idx = std::clamp(sequence[0], 0, static_cast<int>(frames.size()) - 1);
        return &frames[idx];
    }
    float t = static_cast<float>(std::fmod(std::max(0.0, timeSec), static_cast<double>(totalDuration)));
    float acc = 0.0f;
    for (size_t i = 0; i < sequence.size(); ++i) {
        acc += durations[i];
        if (t < acc) {
            int idx = std::clamp(sequence[i], 0, static_cast<int>(frames.size()) - 1);
            return &frames[idx];
        }
    }
    int idx = std::clamp(sequence.back(), 0, static_cast<int>(frames.size()) - 1);
    return &frames[idx];
}

void AniLoader::applyStrip(SpriteFrame& frame, const StripOptions& strip) {
    const int w = frame.width;
    const int h = frame.height;
    if (w <= 0 || h <= 0 || frame.pbgra.empty()) return;

    if (strip.mode == StripMode::ClearRect) {
        for (const auto& rc : strip.clearRects) {
            int x0 = std::max(0, rc.x);
            int y0 = std::max(0, rc.y);
            int x1 = std::min(w, rc.x + rc.w);
            int y1 = std::min(h, rc.y + rc.h);
            for (int y = y0; y < y1; ++y) {
                uint8_t* row = frame.pbgra.data() + static_cast<size_t>(y) * w * 4;
                for (int x = x0; x < x1; ++x) {
                    row[x * 4 + 0] = row[x * 4 + 1] = row[x * 4 + 2] = row[x * 4 + 3] = 0;
                }
            }
        }
        return;
    }

    if (strip.mode != StripMode::DisconnectedTopLeft) return;

    std::vector<int> label(static_cast<size_t>(w) * h, -1);
    struct Comp { int area = 0, x0 = 0, y0 = 0, x1 = 0, y1 = 0; };
    std::vector<Comp> comps;
    std::queue<std::pair<int, int>> q;

    int largestIdx = -1;
    int largestArea = 0;

    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            size_t idx = static_cast<size_t>(y) * w + x;
            if (label[idx] != -1 || frame.pbgra[idx * 4 + 3] <= 10) continue;

            int cid = static_cast<int>(comps.size());
            Comp c{0, x, y, x, y};
            label[idx] = cid;
            q.push({x, y});

            while (!q.empty()) {
                auto [cx, cy] = q.front();
                q.pop();
                ++c.area;
                c.x0 = std::min(c.x0, cx);
                c.y0 = std::min(c.y0, cy);
                c.x1 = std::max(c.x1, cx);
                c.y1 = std::max(c.y1, cy);

                constexpr int dx[4] = {-1, 1, 0, 0};
                constexpr int dy[4] = {0, 0, -1, 1};
                for (int d = 0; d < 4; ++d) {
                    int nx = cx + dx[d];
                    int ny = cy + dy[d];
                    if (nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
                    size_t nidx = static_cast<size_t>(ny) * w + nx;
                    if (label[nidx] != -1 || frame.pbgra[nidx * 4 + 3] <= 10) continue;
                    label[nidx] = cid;
                    q.push({nx, ny});
                }
            }

            if (c.area > largestArea) {
                largestArea = c.area;
                largestIdx = cid;
            }
            comps.push_back(c);
        }
    }

    if (largestIdx < 0) return;
    std::vector<uint8_t> removeMask(comps.size(), 0);
    const int limitX = static_cast<int>(w * 0.45f);
    const int limitY = static_cast<int>(h * 0.50f);
    const float maxBadgeArea = largestArea * 0.35f;

    for (size_t i = 0; i < comps.size(); ++i) {
        if (static_cast<int>(i) == largestIdx) continue;
        const Comp& c = comps[i];
        if (c.x1 <= limitX && c.y1 <= limitY && static_cast<float>(c.area) < maxBadgeArea) {
            removeMask[i] = 1;
        }
    }

    for (size_t i = 0; i < label.size(); ++i) {
        int cid = label[i];
        if (cid >= 0 && removeMask[cid]) {
            frame.pbgra[i * 4 + 0] = frame.pbgra[i * 4 + 1] =
            frame.pbgra[i * 4 + 2] = frame.pbgra[i * 4 + 3] = 0;
        }
    }
}

void AniLoader::premultiplyAndFinalize(SpriteFrame& frame) {
    const size_t pixels = static_cast<size_t>(frame.width) * frame.height;
    for (size_t i = 0; i < pixels; ++i) {
        uint8_t* p = frame.pbgra.data() + i * 4;
        uint32_t a = p[3];
        if (a == 0) {
            p[0] = p[1] = p[2] = 0;
        } else if (a < 255) {
            p[0] = static_cast<uint8_t>((static_cast<uint32_t>(p[0]) * a + 127) / 255);
            p[1] = static_cast<uint8_t>((static_cast<uint32_t>(p[1]) * a + 127) / 255);
            p[2] = static_cast<uint8_t>((static_cast<uint32_t>(p[2]) * a + 127) / 255);
        }
    }
}

void AniLoader::recomputeBounds(SpriteClip& clip) {
    if (clip.frames.empty()) return;
    int minX = clip.frames[0].width;
    int minY = clip.frames[0].height;
    int maxX = 0;
    int maxY = 0;
    bool found = false;

    for (const auto& f : clip.frames) {
        for (int y = 0; y < f.height; ++y) {
            const uint8_t* row = f.pbgra.data() + static_cast<size_t>(y) * f.width * 4;
            for (int x = 0; x < f.width; ++x) {
                if (row[x * 4 + 3] > 10) {
                    minX = std::min(minX, x);
                    minY = std::min(minY, y);
                    maxX = std::max(maxX, x);
                    maxY = std::max(maxY, y);
                    found = true;
                }
            }
        }
    }

    if (!found) {
        clip.minX = clip.minY = 0;
        clip.maxX = clip.frames[0].width - 1;
        clip.maxY = clip.frames[0].height - 1;
    } else {
        clip.minX = minX;
        clip.minY = minY;
        clip.maxX = maxX;
        clip.maxY = maxY;
    }
    clip.pivotX = (clip.minX + clip.maxX) * 0.5f;
    clip.pivotY = static_cast<float>(clip.maxY);
    clip.contentWidth = static_cast<float>(clip.maxX - clip.minX + 1);
    clip.contentHeight = static_cast<float>(clip.maxY - clip.minY + 1);
}

bool AniLoader::loadAni(
    const std::filesystem::path& path,
    const StripOptions& strip,
    SpriteClip& outClip,
    const PngDecodeFn& pngDecoder) {
    outClip = {};
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs.is_open()) return false;
    std::streamsize sz = ifs.tellg();
    if (sz < 12) return false;
    ifs.seekg(0, std::ios::beg);
    std::vector<uint8_t> data(static_cast<size_t>(sz));
    if (!ifs.read(reinterpret_cast<char*>(data.data()), sz)) return false;

    if (std::memcmp(data.data(), "RIFF", 4) != 0 || std::memcmp(data.data() + 8, "ACON", 4) != 0) {
        return false;
    }

    uint32_t defaultJiffies = 6;
    std::vector<uint32_t> rates;
    std::vector<uint32_t> seq;

    size_t off = 12;
    while (off + 8 <= data.size()) {
        const uint8_t* chunkId = data.data() + off;
        uint32_t chunkSize = readU32(data.data() + off + 4);
        off += 8;
        if (off + chunkSize > data.size()) break;
        const uint8_t* chunk = data.data() + off;

        if (std::memcmp(chunkId, "anih", 4) == 0 && chunkSize >= 36) {
            defaultJiffies = std::max(1u, readU32(chunk + 28));
        } else if (std::memcmp(chunkId, "rate", 4) == 0) {
            size_t count = chunkSize / 4;
            rates.resize(count);
            for (size_t i = 0; i < count; ++i) rates[i] = std::max(1u, readU32(chunk + i * 4));
        } else if (std::memcmp(chunkId, "seq ", 4) == 0) {
            size_t count = chunkSize / 4;
            seq.resize(count);
            for (size_t i = 0; i < count; ++i) seq[i] = readU32(chunk + i * 4);
        } else if (std::memcmp(chunkId, "LIST", 4) == 0 && chunkSize >= 4 && std::memcmp(chunk, "fram", 4) == 0) {
            size_t fo = 4;
            while (fo + 8 <= chunkSize) {
                const uint8_t* fId = chunk + fo;
                uint32_t fSize = readU32(chunk + fo + 4);
                fo += 8;
                if (fo + fSize > chunkSize) break;
                if (std::memcmp(fId, "icon", 4) == 0) {
                    SpriteFrame frame;
                    if (decodeIcoCursorFrame(chunk + fo, fSize, pngDecoder, frame)) {
                        applyStrip(frame, strip);
                        premultiplyAndFinalize(frame);
                        frame.durationSec = static_cast<float>(defaultJiffies) / 60.0f;
                        outClip.frames.push_back(std::move(frame));
                    }
                }
                fo += fSize + (fSize & 1);
            }
        }
        off += chunkSize + (chunkSize & 1);
    }

    if (outClip.frames.empty()) return false;

    if (seq.empty()) {
        outClip.sequence.resize(outClip.frames.size());
        for (size_t i = 0; i < outClip.frames.size(); ++i) outClip.sequence[i] = static_cast<int>(i);
    } else {
        for (uint32_t idx : seq) {
            if (idx < outClip.frames.size()) outClip.sequence.push_back(static_cast<int>(idx));
        }
        if (outClip.sequence.empty()) outClip.sequence.push_back(0);
    }

    outClip.durations.resize(outClip.sequence.size());
    outClip.totalDuration = 0.0f;
    for (size_t i = 0; i < outClip.sequence.size(); ++i) {
        uint32_t jiffies = (i < rates.size()) ? rates[i] : defaultJiffies;
        float sec = std::max(1.0f / 60.0f, static_cast<float>(jiffies) / 60.0f);
        outClip.durations[i] = sec;
        outClip.totalDuration += sec;
    }

    recomputeBounds(outClip);
    return true;
}

bool AniLoader::loadPngFrame(
    const std::filesystem::path& path,
    const StripOptions& strip,
    SpriteFrame& outFrame,
    const PngDecodeFn& pngDecoder) {
    if (!pngDecoder) return false;
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs.is_open()) return false;
    std::streamsize sz = ifs.tellg();
    if (sz <= 0) return false;
    ifs.seekg(0, std::ios::beg);
    std::vector<uint8_t> data(static_cast<size_t>(sz));
    if (!ifs.read(reinterpret_cast<char*>(data.data()), sz)) return false;

    if (!pngDecoder(data.data(), data.size(), outFrame.width, outFrame.height, outFrame.pbgra)) {
        return false;
    }
    applyStrip(outFrame, strip);
    return true;
}

bool AniLoader::loadPngFolder(
    const std::filesystem::path& dirPath,
    const StripOptions& strip,
    float defaultFrameSec,
    SpriteClip& outClip,
    const PngDecodeFn& pngDecoder) {
    outClip = {};
    if (!pngDecoder) return false;
    std::error_code ec;
    if (!std::filesystem::exists(dirPath, ec) || !std::filesystem::is_directory(dirPath, ec)) return false;

    std::vector<std::filesystem::path> files;
    for (const auto& entry : std::filesystem::directory_iterator(dirPath, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        std::string ext = entry.path().extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        if (ext == ".png") files.push_back(entry.path());
    }
    std::sort(files.begin(), files.end());
    for (const auto& f : files) {
        SpriteFrame frame;
        if (loadPngFrame(f, strip, frame, pngDecoder)) {
            frame.durationSec = defaultFrameSec;
            outClip.frames.push_back(std::move(frame));
        }
    }
    if (outClip.frames.empty()) return false;
    outClip.sequence.resize(outClip.frames.size());
    outClip.durations.assign(outClip.frames.size(), defaultFrameSec);
    outClip.totalDuration = defaultFrameSec * static_cast<float>(outClip.frames.size());
    for (size_t i = 0; i < outClip.frames.size(); ++i) outClip.sequence[i] = static_cast<int>(i);
    recomputeBounds(outClip);
    return true;
}

} // namespace ac
