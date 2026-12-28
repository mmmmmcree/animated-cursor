#include "vulkan_backend.h"

#if defined(__linux__) && !defined(__ANDROID__)

#include <dlfcn.h>

namespace ac::gpu {

namespace {

class VulkanGpuDevice final : public IGpuDevice {
public:
    ~VulkanGpuDevice() override {
        if (lib_) {
            dlclose(lib_);
            lib_ = nullptr;
        }
    }

    bool init() {
        lib_ = dlopen("libvulkan.so.1", RTLD_LAZY);
        if (!lib_) return false;
        void* sym = dlsym(lib_, "vkGetInstanceProcAddr");
        if (!sym) {
            dlclose(lib_);
            lib_ = nullptr;
            return false;
        }
        return true;
    }

    bool isAvailable() const override { return lib_ != nullptr; }
    std::string backendName() const override { return "Vulkan"; }

    std::unique_ptr<IGpuOverlaySurface> createOverlaySurface(void*, const wchar_t*, bool) override {
        // Falls back cleanly to X11 ARGB CPU presentation until full SPIR-V pipeline is wired on Linux.
        return nullptr;
    }

    std::unique_ptr<IGpuUiSurface> createUiSurface(void*) override {
        return nullptr;
    }

    void trimUnusedTextures() override {}

    bool renderSceneToCanvasForTest(const GpuFrameScene&, Canvas2D&, double*) override {
        return false;
    }

private:
    void* lib_ = nullptr;
};

} // namespace

std::unique_ptr<IGpuDevice> createVulkanGpuDevice() {
    auto dev = std::make_unique<VulkanGpuDevice>();
    if (!dev->init()) return nullptr;
    return dev;
}

std::unique_ptr<IGpuDevice> createPlatformGpuDevice() {
    return createVulkanGpuDevice();
}

} // namespace ac::gpu

#endif // __linux__
