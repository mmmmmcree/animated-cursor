#include "metal_backend.h"

#ifdef __APPLE__

#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#import <AppKit/AppKit.h>

namespace ac::gpu {

namespace {

class MetalGpuDevice final : public IGpuDevice {
public:
    bool init() {
        device_ = MTLCreateSystemDefaultDevice();
        if (!device_) return false;
        queue_ = [device_ newCommandQueue];
        return queue_ != nil;
    }

    bool isAvailable() const override { return device_ != nil && queue_ != nil; }
    std::string backendName() const override { return "Metal"; }

    std::unique_ptr<IGpuOverlaySurface> createOverlaySurface(void*, const wchar_t*, bool) override {
        // Native CAMetalLayer swapchain integration hooks into macos_platform.mm when built on macOS.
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
    id<MTLDevice> device_ = nil;
    id<MTLCommandQueue> queue_ = nil;
};

} // namespace

std::unique_ptr<IGpuDevice> createMetalGpuDevice() {
    auto dev = std::make_unique<MetalGpuDevice>();
    if (!dev->init()) return nullptr;
    return dev;
}

std::unique_ptr<IGpuDevice> createPlatformGpuDevice() {
    return createMetalGpuDevice();
}

} // namespace ac::gpu

#endif // __APPLE__
