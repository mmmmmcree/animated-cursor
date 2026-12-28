#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <thread>
#include <vector>

namespace ac {

struct HotReloadEvents {
    bool themesChanged = false;
    bool configChanged = false;
};

class HotReloadWatcher {
public:
    HotReloadWatcher() = default;
    ~HotReloadWatcher();

    HotReloadWatcher(const HotReloadWatcher&) = delete;
    HotReloadWatcher& operator=(const HotReloadWatcher&) = delete;

    // Async mode moves directory stat scanning off the animation thread (0.000 ms poll).
    // Default is false so deterministic unit tests using synthetic timestamps stay synchronous.
    void setAsyncMode(bool enabled);
    void configure(std::filesystem::path configPath, std::vector<std::filesystem::path> themeDirs);
    void markSelfConfigWrite();
    void resetSnapshots();
    HotReloadEvents poll(double nowSec);

private:
    void startWorker();
    void stopWorker();
    void workerLoop();
    void scanStep(double nowSec, bool& outCfgChanged, bool& outThemesChanged);

    uint64_t computeThemesDigest() const;
    bool snapshotConfig(int64_t& outMtimeNs, uint64_t& outSize) const;

    std::filesystem::path configPath_;
    std::vector<std::filesystem::path> themeDirs_;

    bool asyncMode_ = false;
    bool initialized_ = false;
    double lastScanTime_ = -1e9;
    double scanIntervalSec_ = 0.75;
    double debounceSec_ = 0.25;

    bool hasConfigSnap_ = false;
    int64_t lastCfgMtime_ = 0;
    uint64_t lastCfgSize_ = 0;
    bool pendingConfig_ = false;
    double pendingConfigAt_ = 0.0;

    uint64_t lastThemesDigest_ = 0;
    uint64_t candidateThemesDigest_ = 0;
    bool pendingThemes_ = false;
    double pendingThemesAt_ = 0.0;

    std::atomic<bool> stopFlag_{false};
    std::atomic<bool> asyncCfgChanged_{false};
    std::atomic<bool> asyncThemesChanged_{false};
    std::atomic<bool> selfWriteFlag_{false};
    std::mutex mu_;
    std::condition_variable cv_;
    std::thread worker_;
};

} // namespace ac
