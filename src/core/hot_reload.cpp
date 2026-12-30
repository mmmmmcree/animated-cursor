#include "hot_reload.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <string>

namespace ac {

namespace {

void fnvMixByte(uint64_t& h, uint8_t b) {
    h ^= b;
    h *= 1099511628211ULL;
}

void fnvMixU64(uint64_t& h, uint64_t v) {
    for (int i = 0; i < 8; ++i) {
        fnvMixByte(h, static_cast<uint8_t>((v >> (i * 8)) & 0xFF));
    }
}

void fnvMixStr(uint64_t& h, const std::string& s) {
    for (unsigned char c : s) fnvMixByte(h, c);
    fnvMixByte(h, 0);
}

bool isWatchedExt(const std::filesystem::path& p) {
    std::string ext = p.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return ext == ".ini" || ext == ".ani" || ext == ".cur" || ext == ".png" ||
           ext == ".glb" || ext == ".vrm";
}

int64_t fileMtimeNs(const std::filesystem::path& p, std::error_code& ec) {
    auto ft = std::filesystem::last_write_time(p, ec);
    if (ec) return 0;
    return std::chrono::duration_cast<std::chrono::nanoseconds>(ft.time_since_epoch()).count();
}

double wallNowSec() {
    using namespace std::chrono;
    static const auto start = steady_clock::now();
    return duration<double>(steady_clock::now() - start).count();
}

} // namespace

HotReloadWatcher::~HotReloadWatcher() {
    stopWorker();
}

void HotReloadWatcher::setAsyncMode(bool enabled) {
    if (asyncMode_ == enabled) return;
    stopWorker();
    asyncMode_ = enabled;
    if (asyncMode_ && initialized_) {
        startWorker();
    }
}

void HotReloadWatcher::startWorker() {
    if (worker_.joinable() || !asyncMode_) return;
    stopFlag_.store(false, std::memory_order_release);
    worker_ = std::thread(&HotReloadWatcher::workerLoop, this);
}

void HotReloadWatcher::stopWorker() {
    stopFlag_.store(true, std::memory_order_release);
    cv_.notify_all();
    if (worker_.joinable()) worker_.join();
}

void HotReloadWatcher::configure(std::filesystem::path configPath, std::vector<std::filesystem::path> themeDirs) {
    stopWorker();
    {
        std::lock_guard<std::mutex> lk(mu_);
        configPath_ = std::move(configPath);
        themeDirs_ = std::move(themeDirs);
    }
    resetSnapshots();
    if (asyncMode_) startWorker();
}

bool HotReloadWatcher::snapshotConfig(int64_t& outMtimeNs, uint64_t& outSize) const {
    if (configPath_.empty()) return false;
    std::error_code ec;
    if (!std::filesystem::exists(configPath_, ec) || !std::filesystem::is_regular_file(configPath_, ec)) {
        return false;
    }
    outMtimeNs = fileMtimeNs(configPath_, ec);
    if (ec) return false;
    outSize = std::filesystem::file_size(configPath_, ec);
    return !ec;
}

void HotReloadWatcher::markSelfConfigWrite() {
    if (asyncMode_) {
        selfWriteFlag_.store(true, std::memory_order_release);
        asyncCfgChanged_.store(false, std::memory_order_release);
        return;
    }
    hasConfigSnap_ = snapshotConfig(lastCfgMtime_, lastCfgSize_);
    pendingConfig_ = false;
}

uint64_t HotReloadWatcher::computeThemesDigest() const {
    struct Entry {
        std::string key;
        uint64_t size = 0;
        int64_t mtime = 0;
    };
    std::vector<Entry> entries;
    std::error_code ec;

    for (const auto& root : themeDirs_) {
        if (root.empty()) continue;
        ec.clear();
        if (!std::filesystem::exists(root, ec) || !std::filesystem::is_directory(root, ec)) continue;
        std::filesystem::recursive_directory_iterator it(
            root, std::filesystem::directory_options::skip_permission_denied, ec);
        std::filesystem::recursive_directory_iterator end;
        for (; it != end; it.increment(ec)) {
            if (ec) { ec.clear(); continue; }
            if (it.depth() > 3) {
                it.disable_recursion_pending();
                continue;
            }
            if (!it->is_regular_file(ec)) { ec.clear(); continue; }
            const auto& p = it->path();
            if (!isWatchedExt(p)) continue;
            uint64_t sz = it->file_size(ec);
            if (ec) { ec.clear(); sz = 0; }
            int64_t mt = fileMtimeNs(p, ec);
            if (ec) { ec.clear(); mt = 0; }
            entries.push_back({p.generic_string(), sz, mt});
        }
    }

    std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
        return a.key < b.key;
    });

    uint64_t h = 14695981039346656037ULL;
    fnvMixU64(h, static_cast<uint64_t>(entries.size()));
    for (const auto& e : entries) {
        fnvMixStr(h, e.key);
        fnvMixU64(h, e.size);
        fnvMixU64(h, static_cast<uint64_t>(e.mtime));
    }
    return h;
}

void HotReloadWatcher::resetSnapshots() {
    hasConfigSnap_ = snapshotConfig(lastCfgMtime_, lastCfgSize_);
    lastThemesDigest_ = computeThemesDigest();
    candidateThemesDigest_ = lastThemesDigest_;
    pendingConfig_ = false;
    pendingThemes_ = false;
    lastScanTime_ = -1e9;
    asyncCfgChanged_.store(false, std::memory_order_release);
    asyncThemesChanged_.store(false, std::memory_order_release);
    selfWriteFlag_.store(false, std::memory_order_release);
    initialized_ = true;
}

void HotReloadWatcher::scanStep(double nowSec, bool& outCfgChanged, bool& outThemesChanged) {
    outCfgChanged = false;
    outThemesChanged = false;

    if (!configPath_.empty()) {
        int64_t mt = 0;
        uint64_t sz = 0;
        bool exists = snapshotConfig(mt, sz);
        if (exists && (!hasConfigSnap_ || mt != lastCfgMtime_ || sz != lastCfgSize_)) {
            if (!pendingConfig_) {
                pendingConfig_ = true;
                pendingConfigAt_ = nowSec;
            } else if (nowSec - pendingConfigAt_ >= debounceSec_) {
                hasConfigSnap_ = true;
                lastCfgMtime_ = mt;
                lastCfgSize_ = sz;
                pendingConfig_ = false;
                outCfgChanged = true;
            }
        } else {
            pendingConfig_ = false;
        }
    }

    if (!themeDirs_.empty()) {
        uint64_t digest = computeThemesDigest();
        if (digest != lastThemesDigest_) {
            if (!pendingThemes_ || digest != candidateThemesDigest_) {
                pendingThemes_ = true;
                candidateThemesDigest_ = digest;
                pendingThemesAt_ = nowSec;
            } else if (nowSec - pendingThemesAt_ >= debounceSec_) {
                lastThemesDigest_ = digest;
                pendingThemes_ = false;
                outThemesChanged = true;
            }
        } else {
            pendingThemes_ = false;
        }
    }
}

void HotReloadWatcher::workerLoop() {
    std::unique_lock<std::mutex> lk(mu_);
    while (!stopFlag_.load(std::memory_order_acquire)) {
        cv_.wait_for(lk, std::chrono::milliseconds(750), [&]() {
            return stopFlag_.load(std::memory_order_acquire);
        });
        if (stopFlag_.load(std::memory_order_acquire)) break;

        if (selfWriteFlag_.exchange(false, std::memory_order_acq_rel)) {
            hasConfigSnap_ = snapshotConfig(lastCfgMtime_, lastCfgSize_);
            pendingConfig_ = false;
        }
        bool cfgChg = false, thChg = false;
        scanStep(wallNowSec(), cfgChg, thChg);
        if (cfgChg) asyncCfgChanged_.store(true, std::memory_order_release);
        if (thChg) asyncThemesChanged_.store(true, std::memory_order_release);
    }
}

HotReloadEvents HotReloadWatcher::poll(double nowSec) {
    HotReloadEvents ev{};
    if (!initialized_) resetSnapshots();
    if (asyncMode_) {
        ev.configChanged = asyncCfgChanged_.exchange(false, std::memory_order_acq_rel);
        ev.themesChanged = asyncThemesChanged_.exchange(false, std::memory_order_acq_rel);
        return ev;
    }
    if (nowSec - lastScanTime_ < scanIntervalSec_) return ev;
    lastScanTime_ = nowSec;
    scanStep(nowSec, ev.configChanged, ev.themesChanged);
    return ev;
}

} // namespace ac
