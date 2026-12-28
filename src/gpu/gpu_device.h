#pragma once

#include "gpu_types.h"
#include <cstdint>
#include <memory>
#include <string>

struct ImDrawData;

namespace ac::gpu {

class IGpuOverlaySurface {
public:
    virtual ~IGpuOverlaySurface() = default;

    virtual bool presentScene(const GpuFrameScene& scene, int screenX, int screenY, bool pixelsDirty) = 0;
    virtual bool presentCanvas(const Canvas2D& canvas, int screenX, int screenY,
                               uint8_t globalAlpha, bool pixelsDirty) = 0;
    virtual void hide() = 0;
    virtual void ensureTopmost() = 0;
    virtual void releaseSurface() = 0;
    virtual void* nativeHandle() const { return nullptr; }
};

class IGpuUiSurface {
public:
    virtual ~IGpuUiSurface() = default;

    virtual void resize(int w, int h) = 0;
    virtual bool renderImGui(ImDrawData* drawData, const Canvas2D* previewCanvas,
                             uint64_t previewTexId, uint32_t clearColorBgra,
                             uint64_t previewRevision = 0) = 0;
    virtual void releaseSurface() = 0;
};

class IGpuDevice {
public:
    virtual ~IGpuDevice() = default;

    virtual bool isAvailable() const = 0;
    virtual std::string backendName() const = 0;
    virtual std::string adapterName() const { return {}; }

    virtual std::unique_ptr<IGpuOverlaySurface> createOverlaySurface(
        void* nativeInstance, const wchar_t* className, bool releaseOnHide) = 0;
    virtual std::unique_ptr<IGpuUiSurface> createUiSurface(void* nativeHwnd) = 0;

    virtual void trimUnusedTextures() = 0;
    virtual bool renderSceneToCanvasForTest(const GpuFrameScene& scene,
                                            Canvas2D& outCanvas,
                                            double* outGpuMs = nullptr) = 0;
    virtual bool renderImGuiToCanvasForTest(ImDrawData* drawData,
                                            const Canvas2D* previewCanvas,
                                            uint64_t previewTexId,
                                            uint32_t clearColorBgra,
                                            Canvas2D& outCanvas,
                                            double* outGpuMs = nullptr) {
        (void)drawData; (void)previewCanvas; (void)previewTexId;
        (void)clearColorBgra; (void)outCanvas; (void)outGpuMs;
        return false;
    }
};

std::unique_ptr<IGpuDevice> createPlatformGpuDevice();

} // namespace ac::gpu
